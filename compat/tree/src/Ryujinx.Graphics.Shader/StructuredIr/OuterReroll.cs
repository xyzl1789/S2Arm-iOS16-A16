using Ryujinx.Graphics.Shader.IntermediateRepresentation;
using Ryujinx.Graphics.Shader.Translation;
using System.Collections.Generic;
using System.Text;

using static Ryujinx.Graphics.Shader.StructuredIr.AstHelper;

namespace Ryujinx.Graphics.Shader.StructuredIr
{
    // S2A：外层重卷计数（直连出库汇总读它；单测读 LastReject 核负对照的拒收原因）。
    public static class OuterRerollStats
    {
        [System.ThreadStatic] internal static int Rolled;
        [System.ThreadStatic] internal static int SegmentsRemoved;
        [System.ThreadStatic] internal static string LastReject;

        /// <summary>取出并清零（收卷段落数, 删掉的段数）。</summary>
        public static (int Rolled, int SegmentsRemoved) Take()
        {
            (int, int) result = (Rolled, SegmentsRemoved);
            Rolled = 0;
            SegmentsRemoved = 0;
            return result;
        }

        public static string TakeLastReject()
        {
            string reason = LastReject;
            LastReject = null;
            return reason;
        }
    }

    // S2A：外层重卷。把函数顶层「同构段 × K」收回一个运行时循环。
    // 客体编译器把一段循环完全展开后，主函数是 开头 + K 个同构段 + 结尾，段之间是 if (c) return（每段末尾的提前退出判断）。
    // 驱动编译时间随函数规模超线性增长（计算着色器 a7e735ebdd1075b2：11 段 × 3159 条顶层语句，Adreno 驱动单条编 136 秒），收回循环后规模按段数降。
    //
    // 段：以顶层 if (c) { return; } 为段尾切分；连续 K（≥ MinRepeat）段结构逐节点相同（指令 / 存储种类 / 操作数种类与类型）才尝试。
    // 操作数逐位置对齐分类，任何一处分类不了就整组不收、原样输出（宁可不收）：
    //   1. 各段相同的值（段外变量 / 相同常量 / 参数）：不动。
    //   2. 段内定义的变量：各段一一对应（同一位置的定义在各段里是同一个变量的副本），循环里复用第 0 段那一份。
    //   3. 承接：第 j 段读第 j-1 段定义的变量（第 0 段读段外初值）：循环里读承接变量 Vin，每轮末 Vin = 本轮值，循环前 Vin = 初值。
    //   4. 各段不同的常量：必须恰好是段号的线性函数 a + b·j，且所在位置是整数运算 / 赋值（不能是资源号、函数号这类必须为常量的位置）：换成 a + b·i。
    //   最后一段定义、段后还读的变量：段后改读第 0 段那一份（循环跑满 K 轮后它就是最后一轮的值）。
    // 承接 / 段后还读的变量要求定义都在段的顶层（每轮必定执行），段内定义不许在段外再定义、段外不许读（最后一段除外）。
    // 语义：循环第 j 轮执行的语句、读到的值与原第 j 段逐条相同；提前 return 仍在原位置；只有段内私有变量的存储位置被复用（原来各段各一份，段间不再互读）。
    // 只收够大的段落：小循环展开本来就快，字节不动、缓存键不变。
    static class OuterReroll
    {
        /// <summary>同构段至少连续这么多段才收。</summary>
        public const int MinRepeat = 4;

        /// <summary>每段至少这么多个节点（语句 + 表达式节点）才收。</summary>
        public const int MinSegmentNodes = 256;

        public static void Reroll(StructuredProgramContext context)
        {
            AstBlock block = context.CurrentFunction.MainBlock;

            List<List<IAstNode>> segments = Split(block);

            int index = 0;
            bool previousSingle = false;

            while (index < segments.Count)
            {
                // 从 index 起找签名相同的最长连续段。
                Walk first = Walk.Of(segments[index]);

                int end = index + 1;

                List<Walk> walks = [first];

                while (end < segments.Count)
                {
                    Walk next = Walk.Of(segments[end]);

                    if (next.Signature != first.Signature)
                    {
                        break;
                    }

                    walks.Add(next);
                    end++;
                }

                // 段落前面那一段（开头部分没有自己的退出判断，会和第 1 个同构段切在一起）：尾部若恰好是同构段，剥出来并入段落。
                if (walks.Count > 1 && previousSingle)
                {
                    List<IAstNode> suffix = Suffix(segments[index - 1], first.StatementCount);

                    if (suffix != null)
                    {
                        Walk peeled = Walk.Of(suffix);

                        if (peeled.Signature == first.Signature)
                        {
                            walks.Insert(0, peeled);
                            first = peeled;
                        }
                    }
                }

                previousSingle = walks.Count == 1;

                if (walks.Count >= MinRepeat && first.NodeCount >= MinSegmentNodes && !first.Unsupported)
                {
                    if (TryRoll(context, block, walks))
                    {
                        OuterRerollStats.Rolled++;
                        OuterRerollStats.SegmentsRemoved += walks.Count - 1;
                    }
                }

                index = end;
            }
        }

        // 段尾部含 count 条非注释语句的那一截（不够长返回 null）。
        private static List<IAstNode> Suffix(List<IAstNode> segment, int count)
        {
            int start = segment.Count;
            int seen = 0;

            while (seen < count)
            {
                if (--start < 0)
                {
                    return null;
                }

                if (segment[start] is not AstComment)
                {
                    seen++;
                }
            }

            return segment.GetRange(start, segment.Count - start);
        }

        // 顶层切段：每段以 if (c) { return; } 结尾（最后一个段尾之后的结尾部分不成段）。
        private static List<List<IAstNode>> Split(AstBlock block)
        {
            List<List<IAstNode>> segments = [];
            List<IAstNode> current = [];

            for (IAstNode node = block.First; node != null; node = Next(node))
            {
                current.Add(node);

                if (IsExitCheck(node))
                {
                    segments.Add(current);
                    current = [];
                }
            }

            return segments;
        }

        private static bool IsExitCheck(IAstNode node)
        {
            return node is AstBlock { Type: AstBlockType.If } b &&
                b.Count == 1 &&
                b.First is AstOperation { Inst: Instruction.Return, SourcesCount: 0 } &&
                !(Next(b) is AstBlock { Type: AstBlockType.Else or AstBlockType.ElseIf });
        }

        // 一个操作数出现的位置。Index：≥0 运算的第几个源，-1 赋值的源，-2 块条件，-3 赋值的目标。
        // Value：比较用的常量值；左移位置（Shift）存移位量，x * 2^n 的乘数也换算成 n。
        private readonly record struct Slot(AstOperand Operand, IAstNode Parent, int Index, bool IsDef, int Value, bool Shift);

        // x << n（0 ≤ n < 32）与 x * 2^n 是同一个 32 位整数运算（回绕结果逐位相同），对齐时视为同一种节点；循环体保留第 0 段的写法。
        private static bool IsShift(AstOperation o, out int amount)
        {
            amount = 0;

            if (o is AstTextureOperation || o.StorageKind != StorageKind.None || o.SourcesCount != 2 || o.GetSource(1) is not AstOperand { Type: OperandType.Constant } c)
            {
                return false;
            }

            if (o.Inst == Instruction.ShiftLeft)
            {
                amount = c.Value;
                return c.Value >= 0 && c.Value < 32;
            }

            if (o.Inst == Instruction.Multiply && c.Value != 0 && System.Numerics.BitOperations.IsPow2((uint)c.Value))
            {
                amount = System.Numerics.BitOperations.Log2((uint)c.Value);
                return true;
            }

            return false;
        }

        // 段的前序遍历：结构签名 + 操作数位置表 + 段内全部非操作数节点。
        private sealed class Walk
        {
            public readonly List<IAstNode> Statements = [];
            public readonly List<Slot> Slots = [];
            public readonly HashSet<IAstNode> Nodes = [];
            public string Signature;
            public int NodeCount;
            public int StatementCount;
            public bool Unsupported;

            private readonly StringBuilder _sig = new();

            public static Walk Of(List<IAstNode> statements)
            {
                Walk walk = new();

                foreach (IAstNode node in statements)
                {
                    walk.Statements.Add(node);
                    walk.Statement(node);

                    if (node is not AstComment)
                    {
                        walk.StatementCount++;
                    }
                }

                walk.Signature = walk._sig.ToString();

                return walk;
            }

            private void Statement(IAstNode node)
            {
                switch (node)
                {
                    case AstComment:
                        return;
                    case AstBlock b:
                        Nodes.Add(b);
                        NodeCount++;
                        _sig.Append('B').Append((int)b.Type).Append('(');
                        if (b.Condition != null)
                        {
                            Expr(b.Condition, b, -2);
                        }
                        _sig.Append(':');
                        foreach (IAstNode child in b)
                        {
                            Statement(child);
                        }
                        _sig.Append(')');
                        return;
                    case AstAssignment a:
                        Nodes.Add(a);
                        NodeCount++;
                        _sig.Append('A');
                        Expr(a.Destination, a, -3);
                        Expr(a.Source, a, -1);
                        return;
                    case AstOperation o:
                        Expr(o, null, 0);
                        return;
                    default:
                        Unsupported = true;
                        _sig.Append('?');
                        return;
                }
            }

            private void Expr(IAstNode node, IAstNode parent, int index)
            {
                NodeCount++;

                switch (node)
                {
                    case AstOperand p:
                        bool isDef = index == -3 || (parent is AstOperation && p.Defs.Contains(parent));
                        _sig.Append(isDef ? 'D' : 'U').Append((int)p.Type).Append(',').Append((int)p.VarType).Append(';');
                        Slots.Add(new Slot(p, parent, index, isDef, p.Value, false));
                        return;
                    case AstOperation o when IsShift(o, out int amount):
                        Nodes.Add(o);
                        _sig.Append("S(");
                        Expr(o.GetSource(0), o, 0);
                        NodeCount++;
                        Slots.Add(new Slot((AstOperand)o.GetSource(1), o, 1, false, amount, true));
                        _sig.Append(')');
                        return;
                    case AstOperation o:
                        Nodes.Add(o);
                        _sig.Append('P').Append((int)o.Inst).Append(',').Append((int)o.StorageKind).Append(',')
                            .Append(o.ForcePrecise ? 1 : 0).Append(',').Append(o.Index).Append(',').Append(o.SourcesCount);
                        if (o is AstTextureOperation t)
                        {
                            _sig.Append('T').Append((int)t.Type).Append(',').Append((int)t.Format).Append(',').Append((int)t.Flags).Append(',')
                                .Append(t.Set).Append(',').Append(t.Binding).Append(',').Append(t.SamplerSet).Append(',').Append(t.SamplerBinding);
                        }
                        _sig.Append('(');
                        for (int i = 0; i < o.SourcesCount; i++)
                        {
                            Expr(o.GetSource(i), o, i);
                        }
                        _sig.Append(')');
                        return;
                    default:
                        Unsupported = true;
                        _sig.Append('?');
                        return;
                }
            }
        }

        private enum UseKind
        {
            Same,
            Own,
            Carried,
            Linear,
        }

        private static bool Reject(string reason)
        {
            OuterRerollStats.LastReject = reason;
            return false;
        }

        private static bool SameValue(Slot a, Slot b)
        {
            if (a.Shift)
            {
                return a.Value == b.Value;
            }

            return SameValue(a.Operand, b.Operand);
        }

        private static bool SameValue(AstOperand a, AstOperand b)
        {
            if (ReferenceEquals(a, b))
            {
                return true;
            }

            // 局部变量按对象区分；其余（常量 / 参数 / 未定义）按种类 + 值 + 类型。
            return a.Type != OperandType.LocalVariable && a.Type == b.Type && a.Value == b.Value && a.VarType == b.VarType;
        }

        private static bool TryRoll(StructuredProgramContext context, AstBlock block, List<Walk> walks)
        {
            int k = walks.Count;
            int slotCount = walks[0].Slots.Count;

            // 节点 → 所在段。
            Dictionary<IAstNode, int> segmentOf = [];

            for (int j = 0; j < k; j++)
            {
                if (walks[j].Slots.Count != slotCount)
                {
                    return Reject("slot count differs");
                }

                foreach (IAstNode node in walks[j].Nodes)
                {
                    segmentOf[node] = j;
                }
            }

            // 1. 定义：同一位置各段定义的变量一一对应。owner：变量 → (段号, 第 0 段的对应变量)。
            Dictionary<AstOperand, AstOperand[]> copies = [];
            Dictionary<AstOperand, (int Segment, AstOperand Template)> owner = [];

            for (int s = 0; s < slotCount; s++)
            {
                if (!walks[0].Slots[s].IsDef)
                {
                    continue;
                }

                AstOperand template = walks[0].Slots[s].Operand;

                if (template.Type != OperandType.LocalVariable)
                {
                    return Reject("definition of a non-local");
                }

                if (!copies.TryGetValue(template, out AstOperand[] tuple))
                {
                    tuple = new AstOperand[k];
                    copies.Add(template, tuple);
                }

                for (int j = 0; j < k; j++)
                {
                    AstOperand def = walks[j].Slots[s].Operand;

                    if (def.Type != OperandType.LocalVariable)
                    {
                        return Reject("definition of a non-local");
                    }

                    if (tuple[j] == null)
                    {
                        tuple[j] = def;
                    }
                    else if (!ReferenceEquals(tuple[j], def))
                    {
                        return Reject("inconsistent definition mapping");
                    }

                    if (owner.TryGetValue(def, out (int Segment, AstOperand Template) prev))
                    {
                        if (prev.Segment != j || !ReferenceEquals(prev.Template, template))
                        {
                            return Reject("variable defined in two segments or two roles");
                        }
                    }
                    else
                    {
                        owner.Add(def, (j, template));
                    }
                }
            }

            // 段内定义的变量不许在段外（含别的段）再定义。
            foreach ((AstOperand variable, (int segment, AstOperand _)) in owner)
            {
                foreach (IAstNode def in variable.Defs)
                {
                    if (!segmentOf.TryGetValue(def, out int defSegment) || defSegment != segment)
                    {
                        return Reject("segment variable also defined elsewhere");
                    }
                }
            }

            // 2. 使用：逐位置分类。
            UseKind[] kinds = new UseKind[slotCount];
            AstOperand[] carriedClass = new AstOperand[slotCount];
            (int A, int B)[] linear = new (int, int)[slotCount];
            Dictionary<AstOperand, AstOperand> carriedInit = [];

            for (int s = 0; s < slotCount; s++)
            {
                Slot slot0 = walks[0].Slots[s];

                if (slot0.IsDef)
                {
                    continue;
                }

                AstOperand u0 = slot0.Operand;

                if (owner.TryGetValue(u0, out (int Segment, AstOperand Template) own))
                {
                    if (own.Segment != 0)
                    {
                        return Reject("first segment reads a later segment's variable");
                    }

                    for (int j = 1; j < k; j++)
                    {
                        if (!ReferenceEquals(walks[j].Slots[s].Operand, copies[own.Template][j]))
                        {
                            return Reject("own-segment read does not map");
                        }
                    }

                    kinds[s] = UseKind.Own;
                    continue;
                }

                bool allSame = true;

                for (int j = 1; j < k && allSame; j++)
                {
                    allSame = SameValue(slot0, walks[j].Slots[s]);
                }

                // 各段读各自一个从未赋值的变量（客体寄存器读前没写过）：读到的都是未定义值，循环里统一读第 0 段那个（同样从未赋值）。
                bool allUndefined = true;

                for (int j = 0; j < k && allUndefined; j++)
                {
                    AstOperand u = walks[j].Slots[s].Operand;
                    allUndefined = u.Type == OperandType.LocalVariable && u.Defs.Count == 0 && u.VarType == u0.VarType;
                }

                if (allSame || allUndefined)
                {
                    kinds[s] = UseKind.Same;
                    continue;
                }

                // 承接：第 j 段读第 j-1 段的同一类变量。
                if (owner.TryGetValue(walks[1].Slots[s].Operand, out (int Segment, AstOperand Template) prevOwn) && prevOwn.Segment == 0)
                {
                    AstOperand cls = prevOwn.Template;
                    bool carried = true;

                    for (int j = 1; j < k && carried; j++)
                    {
                        carried = ReferenceEquals(walks[j].Slots[s].Operand, copies[cls][j - 1]);
                    }

                    if (!carried)
                    {
                        return Reject("carried read does not map");
                    }

                    if (u0.VarType != cls.VarType)
                    {
                        return Reject("carried initial value type differs");
                    }

                    if (carriedInit.TryGetValue(cls, out AstOperand init))
                    {
                        if (!SameValue(init, u0))
                        {
                            return Reject("carried variable has two initial values");
                        }
                    }
                    else
                    {
                        carriedInit.Add(cls, u0);
                    }

                    kinds[s] = UseKind.Carried;
                    carriedClass[s] = cls;
                    continue;
                }

                // 常量随段号线性变化。
                bool allConst = u0.Type == OperandType.Constant;

                for (int j = 1; j < k && allConst; j++)
                {
                    AstOperand u = walks[j].Slots[s].Operand;
                    allConst = u.Type == OperandType.Constant && (slot0.Shift || u.VarType == u0.VarType);
                }

                if (!allConst)
                {
                    return Reject($"operand varies across segments at slot {s} ({Describe(slot0.Parent, slot0.Index)}): {Show(walks, s, owner)}");
                }

                int a = slot0.Value;
                int b = unchecked(walks[1].Slots[s].Value - a);

                for (int j = 2; j < k; j++)
                {
                    if (walks[j].Slots[s].Value != unchecked(a + b * j))
                    {
                        return Reject("constant is not linear in the segment index");
                    }
                }

                // 移位量随段变化：只在第 0 段本来就是 x << n 时收（乘法写法换成运行时移位量要改指令，不做）。
                if (slot0.Shift && ((AstOperation)slot0.Parent).Inst != Instruction.ShiftLeft)
                {
                    return Reject("varying shift amount written as a multiply in the first segment");
                }

                if (!AcceptsComputedInteger(slot0.Parent, slot0.Index))
                {
                    return Reject($"varying constant in a constant-only position ({Describe(slot0.Parent, slot0.Index)})");
                }

                kinds[s] = UseKind.Linear;
                linear[s] = (a, b);
            }

            // 3. 段内变量在段外的读：只许最后一段的（段后改读第 0 段那一份）。
            List<(IAstNode Parent, AstOperand From, AstOperand To)> liveOut = [];
            HashSet<AstOperand> needTopLevel = [.. carriedInit.Keys];

            foreach ((AstOperand variable, (int segment, AstOperand template)) in owner)
            {
                foreach (IAstNode use in variable.Uses)
                {
                    if (segmentOf.ContainsKey(use))
                    {
                        continue;
                    }

                    if (segment != k - 1)
                    {
                        return Reject("segment variable read outside the run");
                    }

                    liveOut.Add((use, variable, template));
                    needTopLevel.Add(template);
                }
            }

            // 承接 / 段后还读的变量：每段里的定义都在段顶层（每轮必定执行到）。
            foreach (AstOperand template in needTopLevel)
            {
                foreach (AstOperand copy in copies[template])
                {
                    foreach (IAstNode def in copy.Defs)
                    {
                        if (def.Parent != block)
                        {
                            return Reject("carried or live-out variable defined conditionally");
                        }
                    }
                }
            }

            // ---- 分类全部通过，开始改树 ----
            AstOperand counter = context.NewTemp(AggregateType.S32);
            Dictionary<AstOperand, AstOperand> vin = [];

            IAstNode anchor = walks[0].Statements[0];

            foreach ((AstOperand cls, AstOperand init) in carriedInit)
            {
                AstOperand v = context.NewTemp(cls.VarType);
                vin.Add(cls, v);
                block.AddBefore(anchor, Assign(v, init.Type == OperandType.LocalVariable ? init : Clone(init)));
            }

            block.AddBefore(anchor, Assign(counter, Const(0)));

            AstBlock loop = new(AstBlockType.DoWhile, new AstOperation(Instruction.CompareLess, counter, Const(k)));

            block.AddBefore(anchor, loop);

            // 第 0 段改写成循环体。
            for (int s = 0; s < slotCount; s++)
            {
                Slot slot = walks[0].Slots[s];

                switch (kinds[s])
                {
                    case UseKind.Carried:
                        Replace(slot, vin[carriedClass[s]]);
                        break;
                    case UseKind.Linear:
                        Replace(slot, LinearOf(counter, linear[s].A, linear[s].B));
                        break;
                }
            }

            foreach (IAstNode node in walks[0].Statements)
            {
                block.Remove(node);
                loop.Add(node);
            }

            foreach ((AstOperand cls, AstOperand v) in vin)
            {
                loop.Add(Assign(v, cls));
            }

            loop.Add(Assign(counter, new AstOperation(Instruction.Add, counter, Const(1))));

            // 删掉第 1..K-1 段（解除其中的定义 / 使用登记）。
            for (int j = 1; j < k; j++)
            {
                foreach (IAstNode node in walks[j].Statements)
                {
                    Detach(node);
                    block.Remove(node);
                }
            }

            foreach ((IAstNode parent, AstOperand from, AstOperand to) in liveOut)
            {
                ReplaceIn(parent, from, to);
            }

            // 只在被删段里出现过的局部变量（段内定义的副本、各段自己的未赋值变量）已无定义无使用：从函数局部变量表删掉，不再声明。
            for (int j = 1; j < k; j++)
            {
                foreach (Slot slot in walks[j].Slots)
                {
                    if (slot.Operand.Type == OperandType.LocalVariable && slot.Operand.Defs.Count == 0 && slot.Operand.Uses.Count == 0)
                    {
                        context.CurrentFunction.Locals.Remove(slot.Operand);
                    }
                }
            }

            return true;
        }

        // 能放「运行时算出的整数」的位置：赋值的源、纯整数运算 / 比较的操作数。资源号、函数号、存储种类的固定前缀等只认常量的位置一律不收。
        private static bool AcceptsComputedInteger(IAstNode parent, int index)
        {
            if (parent is AstAssignment)
            {
                return index == -1;
            }

            if (parent is not AstOperation op || op is AstTextureOperation || op.StorageKind != StorageKind.None)
            {
                return false;
            }

            if ((op.Inst & ~Instruction.Mask) != 0)
            {
                return false;
            }

            return op.Inst switch
            {
                Instruction.Add or
                Instruction.Subtract or
                Instruction.Multiply or
                Instruction.BitwiseAnd or
                Instruction.BitwiseOr or
                Instruction.BitwiseExclusiveOr or
                Instruction.ShiftLeft or
                Instruction.ShiftRightS32 or
                Instruction.ShiftRightU32 or
                Instruction.CompareEqual or
                Instruction.CompareNotEqual or
                Instruction.CompareLess or
                Instruction.CompareLessU32 or
                Instruction.CompareLessOrEqual or
                Instruction.CompareLessOrEqualU32 or
                Instruction.CompareGreater or
                Instruction.CompareGreaterU32 or
                Instruction.CompareGreaterOrEqual or
                Instruction.CompareGreaterOrEqualU32 or
                Instruction.Minimum or
                Instruction.MinimumU32 or
                Instruction.Maximum or
                Instruction.MaximumU32 => true,
                _ => false,
            };
        }

        private static string Show(List<Walk> walks, int s, Dictionary<AstOperand, (int Segment, AstOperand Template)> owner)
        {
            StringBuilder text = new();

            for (int j = 0; j < walks.Count && j < 4; j++)
            {
                AstOperand u = walks[j].Slots[s].Operand;
                text.Append(j == 0 ? "" : " | ").Append(u.Type).Append(' ').Append(u.Type == OperandType.Constant ? u.Value.ToString() : "");
                text.Append(owner.TryGetValue(u, out (int Segment, AstOperand Template) o) ? $"seg{o.Segment}" : (u.Type == OperandType.LocalVariable ? $"outside defs={u.Defs.Count} uses={u.Uses.Count}" : ""));
            }

            return text.ToString();
        }

        private static string Describe(IAstNode parent, int index)
        {
            return parent switch
            {
                AstOperation op => $"{op.Inst}/{op.StorageKind} source {index}",
                AstBlock => "block condition",
                _ => parent?.GetType().Name ?? "statement",
            };
        }

        private static IAstNode LinearOf(AstOperand counter, int a, int b)
        {
            IAstNode scaled = b == 1 ? counter : new AstOperation(Instruction.Multiply, counter, Const(b));

            return a == 0 ? scaled : new AstOperation(Instruction.Add, Const(a), scaled);
        }

        private static AstOperand Clone(AstOperand operand)
        {
            return new AstOperand(operand.Type, operand.Value) { VarType = operand.VarType };
        }

        private static void Replace(Slot slot, IAstNode value)
        {
            switch (slot.Parent)
            {
                case AstOperation op:
                    op.SetSource(slot.Index, value);
                    break;
                case AstAssignment a when slot.Index == -1:
                    a.Source = value;
                    break;
                case AstBlock b when slot.Index == -2:
                    b.Condition = value;
                    break;
                default:
                    throw new System.InvalidOperationException("Outer reroll: unexpected operand position.");
            }
        }

        private static void ReplaceIn(IAstNode parent, AstOperand from, AstOperand to)
        {
            switch (parent)
            {
                case AstOperation op:
                    for (int i = 0; i < op.SourcesCount; i++)
                    {
                        if (ReferenceEquals(op.GetSource(i), from))
                        {
                            op.SetSource(i, to);
                        }
                    }
                    break;
                case AstAssignment a:
                    if (ReferenceEquals(a.Source, from))
                    {
                        a.Source = to;
                    }
                    break;
                case AstBlock b:
                    if (ReferenceEquals(b.Condition, from))
                    {
                        b.Condition = to;
                    }
                    break;
            }
        }

        // 解除一棵将被删除的子树里的定义 / 使用登记。
        private static void Detach(IAstNode node)
        {
            switch (node)
            {
                case AstBlock b:
                    if (b.Condition != null)
                    {
                        DetachExpr(b.Condition, b);
                    }
                    foreach (IAstNode child in b)
                    {
                        Detach(child);
                    }
                    break;
                case AstAssignment a:
                    RemoveDef(a.Destination, a);
                    DetachExpr(a.Source, a);
                    break;
                case AstOperation o:
                    DetachExpr(o, null);
                    break;
            }
        }

        private static void DetachExpr(IAstNode node, IAstNode parent)
        {
            if (node is AstOperand p)
            {
                if (parent != null)
                {
                    RemoveUse(p, parent);
                    RemoveDef(p, parent);
                }
            }
            else if (node is AstOperation o)
            {
                for (int i = 0; i < o.SourcesCount; i++)
                {
                    DetachExpr(o.GetSource(i), o);
                }
            }
        }
    }
}
