// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 S2Arm contributors
using Ryujinx.Graphics.Shader;
using Ryujinx.Graphics.Shader.IntermediateRepresentation;
using Ryujinx.Graphics.Shader.StructuredIr;
using Ryujinx.Graphics.Shader.Translation;
using System.Text;

// OuterReroll (compat/tree/.../StructuredIr/OuterReroll.cs) on real AST nodes.
// Positive controls: the same program is built twice, one copy goes through the pass, both are executed by the small
//   interpreter below (independent of the pass) and must produce identical store traces, including early-return inputs.
// Negative controls: a shape the pass must refuse leaves the tree byte-for-byte unchanged and names the reason.
static class Program
{
    private static int _passed;
    private static int _failed;

    private static void Check(bool condition, string message)
    {
        if (!condition) throw new Exception(message);
    }

    private static void Run(string name, Action test)
    {
        try { test(); _passed++; Console.WriteLine($"PASS {name}"); }
        catch (Exception error) { _failed++; Console.Error.WriteLine($"FAIL {name}: {error.Message}"); }
    }

    private static AstOperand C(int value) => new(OperandType.Constant, value);
    private static AstOperation Op(Instruction inst, params IAstNode[] args) => new(inst, args);
    private static AstOperation Load(int index) => new(Instruction.Load, StorageKind.StorageBuffer, false, [C(0), C(0), C(index)], 3);
    private static AstOperation Store(IAstNode binding, IAstNode index, IAstNode value) =>
        new(Instruction.Store, StorageKind.StorageBuffer, false, [binding, C(0), index, value], 4);

    // ---- program shapes ----
    private sealed record Spec
    {
        public int K { get; init; } = 6;
        public int Pad { get; init; } = 60;
        public Func<int, int> Step { get; init; } = j => 10 + 3 * j;
        public bool AlternateShift { get; init; }
        public bool UndefinedPerSegment { get; init; }
        public bool CarriedConditional { get; init; }
        public bool VaryBinding { get; init; }
        public bool VaryOutside { get; init; }
        public int ExtraTailRead { get; init; } = -1;
    }

    private sealed class Built
    {
        public StructuredProgramContext Context;
        public AstBlock Main => Context.CurrentFunction.MainBlock;
    }

    // head: x = in[0]; m = in[1]; (VaryOutside: o_j = in[2 + j])
    // segment j: t = x_{j-1} + step(j); p_0 = t + 1; p_i = p_{i-1} ^ i (Pad); s = p << 3 (or p * 8 on odd segments);
    //            store(0, s & 63, s); x_j = s; if (x_j == m) return;
    // tail: store(0, 99, x_{K-1})
    private static Built Build(Spec spec)
    {
        StructuredProgramContext context = new(null, new ShaderDefinitions(ShaderStage.Compute, 1, 1, 1), null, false);
        context.EnterFunction(1, "test", AggregateType.Void, [], []);
        AstBlock main = context.CurrentFunction.MainBlock;

        AstOperand Def(IAstNode source, AstBlock block = null)
        {
            AstOperand local = context.NewTemp(AggregateType.S32);
            (block ?? main).Add(new AstAssignment(local, source));
            return local;
        }

        AstOperand x = Def(Load(0));
        AstOperand magic = Def(Load(1));
        List<AstOperand> outside = [];
        if (spec.VaryOutside)
        {
            for (int j = 0; j < spec.K; j++) outside.Add(Def(Load(2 + j)));
        }

        List<AstOperand> xs = [];
        for (int j = 0; j < spec.K; j++)
        {
            main.Add(new AstComment($"segment {j}"));
            AstOperand t = Def(Op(Instruction.Add, x, C(spec.Step(j))));
            AstOperand p = Def(Op(Instruction.Add, t, C(1)));
            for (int i = 1; i < spec.Pad; i++) p = Def(Op(Instruction.BitwiseExclusiveOr, p, C(i)));
            IAstNode shifted = spec.AlternateShift && j % 2 == 1 ? Op(Instruction.Multiply, p, C(8)) : Op(Instruction.ShiftLeft, p, C(3));
            AstOperand s = Def(shifted);
            if (spec.UndefinedPerSegment) s = Def(Op(Instruction.Add, s, context.NewTemp(AggregateType.S32)));
            if (spec.VaryOutside) s = Def(Op(Instruction.Add, s, outside[j]));
            main.Add(Store(spec.VaryBinding ? C(j) : C(0), Op(Instruction.BitwiseAnd, s, C(63)), s));
            AstOperand next = context.NewTemp(AggregateType.S32);
            if (spec.CarriedConditional)
            {
                AstBlock guard = new(AstBlockType.If, Op(Instruction.CompareNotEqual, s, C(-7)));
                main.Add(guard);
                guard.Add(new AstAssignment(next, s));
            }
            else
            {
                main.Add(new AstAssignment(next, s));
            }
            AstBlock exit = new(AstBlockType.If, Op(Instruction.CompareEqual, next, magic));
            main.Add(exit);
            exit.Add(new AstOperation(Instruction.Return));
            xs.Add(next);
            x = next;
        }

        main.Add(Store(C(0), C(99), x));
        if (spec.ExtraTailRead >= 0) main.Add(Store(C(0), C(98), xs[spec.ExtraTailRead]));

        return new Built { Context = context };
    }

    // ---- interpreter (independent of the pass) ----
    private sealed class ReturnSignal : Exception;

    private sealed class Machine(int[] input)
    {
        private readonly Dictionary<AstOperand, int> _locals = [];
        public readonly List<string> Trace = [];
        private int _steps;

        public void Execute(AstBlock main)
        {
            try { Block(main); } catch (ReturnSignal) { Trace.Add("return"); }
        }

        private void Block(AstBlock block)
        {
            foreach (IAstNode node in block) Statement(node);
        }

        private void Statement(IAstNode node)
        {
            Check(++_steps < 1_000_000, "interpreter step limit");
            switch (node)
            {
                case AstComment:
                    return;
                case AstAssignment a:
                    _locals[(AstOperand)a.Destination] = Eval(a.Source);
                    return;
                case AstBlock { Type: AstBlockType.If } b:
                    if (Eval(b.Condition) != 0) Block(b);
                    return;
                case AstBlock { Type: AstBlockType.DoWhile } b:
                    do { Block(b); } while (Eval(b.Condition) != 0);
                    return;
                case AstOperation { Inst: Instruction.Return }:
                    throw new ReturnSignal();
                case AstOperation { Inst: Instruction.Store } o:
                    Trace.Add($"store b{ConstantOnly(o.GetSource(0))} f{ConstantOnly(o.GetSource(1))} [{Eval(o.GetSource(2))}] = {Eval(o.GetSource(3))}");
                    return;
                default:
                    throw new Exception($"interpreter: unsupported statement {node.GetType().Name}");
            }
        }

        // 资源号 / 字段号：码生成只认常量，解释器同样只认常量。
        private static int ConstantOnly(IAstNode node) =>
            node is AstOperand { Type: OperandType.Constant } c ? c.Value : throw new Exception("non-constant binding / field operand");

        private int Eval(IAstNode node)
        {
            switch (node)
            {
                case AstOperand { Type: OperandType.Constant } c:
                    return c.Value;
                case AstOperand { Type: OperandType.LocalVariable } v:
                    return _locals.TryGetValue(v, out int value) ? value : 0;
                case AstOperation o:
                    int A(int i) => Eval(o.GetSource(i));
                    return o.Inst switch
                    {
                        Instruction.Add => unchecked(A(0) + A(1)),
                        Instruction.Multiply => unchecked(A(0) * A(1)),
                        Instruction.ShiftLeft => A(0) << (A(1) & 31),
                        Instruction.BitwiseAnd => A(0) & A(1),
                        Instruction.BitwiseExclusiveOr => A(0) ^ A(1),
                        Instruction.CompareEqual => A(0) == A(1) ? 1 : 0,
                        Instruction.CompareNotEqual => A(0) != A(1) ? 1 : 0,
                        Instruction.CompareLess => A(0) < A(1) ? 1 : 0,
                        Instruction.Load => input[ConstantOnly(o.GetSource(2))],
                        _ => throw new Exception($"interpreter: unsupported op {o.Inst}"),
                    };
                default:
                    throw new Exception($"interpreter: unsupported operand {node}");
            }
        }
    }

    // ---- tree printer: operand identity by first-visit order ----
    private static string Print(AstBlock main)
    {
        StringBuilder text = new();
        Dictionary<AstOperand, int> ids = [];
        void Node(IAstNode node, int depth)
        {
            text.Append(' ', depth * 2);
            switch (node)
            {
                case AstBlock b:
                    text.Append($"block {b.Type} ");
                    if (b.Condition != null) Expr(b.Condition);
                    text.Append('\n');
                    foreach (IAstNode child in b) Node(child, depth + 1);
                    return;
                case AstAssignment a:
                    Expr(a.Destination); text.Append(" = "); Expr(a.Source); text.Append('\n');
                    return;
                case AstComment c:
                    text.Append("// ").Append(c.Comment).Append('\n');
                    return;
                default:
                    Expr(node); text.Append('\n');
                    return;
            }
        }
        void Expr(IAstNode node)
        {
            switch (node)
            {
                case AstOperand { Type: OperandType.Constant } c: text.Append('#').Append(c.Value); return;
                case AstOperand v:
                    if (!ids.TryGetValue(v, out int id)) ids.Add(v, id = ids.Count);
                    text.Append($"v{id}:{v.Type}:{v.VarType}");
                    return;
                case AstOperation o:
                    text.Append($"{o.Inst}/{o.StorageKind}(");
                    for (int i = 0; i < o.SourcesCount; i++) { if (i > 0) text.Append(','); Expr(o.GetSource(i)); }
                    text.Append(')');
                    return;
            }
        }
        foreach (IAstNode node in main) Node(node, 0);
        return text.ToString();
    }

    private static int Count<T>(AstBlock block, Func<T, bool> match = null) where T : class, IAstNode
    {
        int n = 0;
        foreach (IAstNode node in block)
        {
            if (node is T t && (match == null || match(t))) n++;
            if (node is AstBlock child) n += Count(child, match);
        }
        return n;
    }

    private static int[] Inputs(int x, int magic, int k) => [x, magic, .. Enumerable.Range(0, k).Select(i => 1000 + 37 * i)];

    // 正对照：收成 1 个循环、删 K-1 段，且对多组输入（含第 3 段提前 return 的）两份程序的写入轨迹逐条相同。
    private static void Positive(Spec spec)
    {
        Built original = Build(spec);
        Built rolled = Build(spec);
        OuterRerollStats.Take();
        OuterRerollStats.TakeLastReject();
        OuterReroll.Reroll(rolled.Context);
        (int r, int removed) = OuterRerollStats.Take();
        Check(r == 1 && removed == spec.K - 1, $"expected 1 run / {spec.K - 1} segments removed, got {r} / {removed} ({OuterRerollStats.TakeLastReject()})");
        Check(Count<AstBlock>(rolled.Main, b => b.Type == AstBlockType.DoWhile) == 1, "expected exactly one loop");
        Check(Count<AstOperation>(rolled.Main, o => o.Inst == Instruction.Store) == 2, "rolled program should keep one store in the loop body + the tail store");
        // 局部变量表只留仍被引用的（删掉的段的副本不再声明）；每个留下的变量都在树里出现。
        HashSet<AstOperand> referenced = [];
        void Collect(IAstNode node)
        {
            switch (node)
            {
                case AstOperand { Type: OperandType.LocalVariable } v: referenced.Add(v); break;
                case AstOperation o: for (int i = 0; i < o.SourcesCount; i++) Collect(o.GetSource(i)); break;
                case AstAssignment a: Collect(a.Destination); Collect(a.Source); break;
                case AstBlock b: if (b.Condition != null) Collect(b.Condition); foreach (IAstNode c in b) Collect(c); break;
            }
        }
        Collect(rolled.Main);
        int stale = rolled.Context.CurrentFunction.Locals.Count(l => !referenced.Contains(l));
        Check(stale == 0, $"{stale} locals declared but no longer referenced");
        Check(rolled.Context.CurrentFunction.Locals.Count < original.Context.CurrentFunction.Locals.Count, "removed segments' locals should be dropped");

        // 不触发提前 return 的输入：先取第 3 段写入的值，再用它当 magic，让原程序在第 3 段 return。
        Machine probe = new(Inputs(5, int.MinValue, spec.K));
        probe.Execute(original.Main);
        string thirdStore = probe.Trace.Where(t => t.StartsWith("store b")).ElementAt(3);
        int earlyMagic = int.Parse(thirdStore[(thirdStore.LastIndexOf('=') + 2)..]);

        foreach (int[] input in new[] { Inputs(5, int.MinValue, spec.K), Inputs(-123456, 77, spec.K), Inputs(5, earlyMagic, spec.K) })
        {
            Machine a = new(input), b = new(input);
            a.Execute(original.Main);
            b.Execute(rolled.Main);
            Check(a.Trace.SequenceEqual(b.Trace), $"trace differs for input [{string.Join(',', input.Take(2))}]:\n  original {string.Join(" | ", a.Trace.Take(8))}\n  rolled   {string.Join(" | ", b.Trace.Take(8))}");
        }

        Machine early = new(Inputs(5, earlyMagic, spec.K));
        early.Execute(original.Main);
        Check(early.Trace[^1] == "return" && early.Trace.Count == 5, $"early-return input should stop after segment 3, trace {early.Trace.Count}");
    }

    // 负对照：不收、树逐字节不变，拒收原因含 reason（reason 为 null 时要求连尝试都没有）。
    private static void Negative(Spec spec, string reason)
    {
        Built built = Build(spec);
        string before = Print(built.Main);
        OuterRerollStats.Take();
        OuterRerollStats.TakeLastReject();
        OuterReroll.Reroll(built.Context);
        (int r, int removed) = OuterRerollStats.Take();
        string why = OuterRerollStats.TakeLastReject();
        Check(r == 0 && removed == 0, $"must not roll, got {r} / {removed}");
        Check(Print(built.Main) == before, "tree changed although nothing was rolled");
        if (reason == null) Check(why == null, $"expected no attempt, got reject '{why}'");
        else Check(why != null && why.Contains(reason), $"expected reject containing '{reason}', got '{why}'");
    }

    public static int Main()
    {
        // 同一段程序反向核：负对照的那一处改回去就收（确认负对照只差这一个因素）。
        Run("positive: carried value + linear constant", () => Positive(new Spec()));
        Run("positive: x << 3 and x * 8 on alternate segments", () => Positive(new Spec { AlternateShift = true }));
        Run("positive: per-segment never-assigned reads", () => Positive(new Spec { UndefinedPerSegment = true }));
        Run("positive: minimum repeat", () => Positive(new Spec { K = OuterReroll.MinRepeat }));

        Console.WriteLine("【负对照开始】");
        Run("negative: constant not linear in the segment index", () => Negative(new Spec { Step = j => j < 4 ? 10 + 3 * j : 11 + 3 * j }, "not linear"));
        Run("negative: varying binding (constant-only position)", () => Negative(new Spec { VaryBinding = true }, "constant-only position"));
        Run("negative: middle segment value read after the run", () => Negative(new Spec { ExtraTailRead = 2 }, "read outside the run"));
        Run("negative: carried value defined conditionally", () => Negative(new Spec { CarriedConditional = true }, "defined conditionally"));
        Run("negative: each segment reads a different outside value", () => Negative(new Spec { VaryOutside = true }, "operand varies across segments"));
        Run("negative: fewer than MinRepeat segments", () => Negative(new Spec { K = OuterReroll.MinRepeat - 1 }, null));
        Run("negative: segments below MinSegmentNodes", () => Negative(new Spec { Pad = 10 }, null));
        Console.WriteLine("【负对照结束】");

        Console.WriteLine($"outer reroll: {_passed} passed, {_failed} failed");
        return _failed == 0 ? 0 : 1;
    }
}
