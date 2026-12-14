using System;
using System.Collections.Generic;
using System.Globalization;
using System.IO;
using System.Runtime.InteropServices;
using System.Text.Json;
using System.Threading;

namespace S2A.Services
{
    // FPSLocker 帧率配置的运行时部分（11-12 维护者：帧率补丁能打的都打上）：出包时 pack/fpslocker.py 把每构建号一份的 FPSLocker YAML 拆成
    //   静态部分（汇编 / 字节写入，编进包、跟「60 帧」开关）与这里的 fpslocker.json（ALL_FPS：按目标帧率定期写的地址与值）。
    //   本线程每秒按份问原生层这份补丁此刻是否被选中开着（s2a_cpatch_fps_unit → 选中档的目标帧率）：选中就按选中档求值写一遍；
    //   从选中变成没选中时按 30 帧写一遍（多数配置是帧时间 / 帧率上限公式，写回原帧率）。没选中的那几份不写
    //   （审计 P1-184：原先跟「60 帧」开关一律按 60 写进每一份，选 120 档时和已开的 120 补丁抢同一处）。
    //   地址 [MAIN|HEAP|ALIAS, 偏移, 偏移…]：区基址 + 第一个偏移，之后每级先读 8 字节指针再加下一个偏移（FPSLocker 同义；VARIABLE 出包时已换成 MAIN 偏移）。
    //   读写复用金手指的内存适配（只读已映射页、只写可写页）；地址没就绪（堆还没分配）跳过这一条、下一秒再试。
    //   表达式按 FPSLocker FORMAT.md：FPS_TARGET / FRAMETIME_TARGET / VSYNC_TARGET / FPS_LOCK_TARGET、四则与括号、TruncDec 与常用数学函数
    public static unsafe class FpsLocker
    {
        private static Thread _thread;
        private static CancellationTokenSource _stop;
        private static bool _loadFailed;

        public static void Start()
        {
            if (_thread != null) return;
            try { _ = Imports.s2a_cpatch_tables_dir(); }
            catch (Exception e) when (e is DllNotFoundException or EntryPointNotFoundException) { return; }   // 没有原生核心（单测 / 工具宿主）
            var stop = _stop = new CancellationTokenSource();
            _thread = new Thread(() => Wait(stop.Token)) { Name = "S2A.FpsLocker", IsBackground = true, Priority = ThreadPriority.BelowNormal };
            _thread.Start();
        }

        // 收局（Exports.ShutdownManaged）：停线程，下一局 Start 重新找表、按新一局的选档写（同 Cheats.Stop，审计 P1-185）
        public static void Stop()
        {
            Thread t = _thread; if (t == null) return;
            _stop.Cancel();
            if (!t.Join(3000)) Console.Error.WriteLine("【红】FPSLocker：线程 3 秒内没停下");
            _thread = null; _stop = null; _loadFailed = false;
        }

        // 服务起来时主程序可能还没装载（表目录还没登记）：每秒找一次 fpslocker.json，找到才加载；这款没有就一直闲着（每秒一次 stat）
        private static void Wait(CancellationToken stop)
        {
            for (; !stop.WaitHandle.WaitOne(1000);)
            {
                string dir = Marshal.PtrToStringUTF8((IntPtr)Imports.s2a_cpatch_tables_dir());
                if (string.IsNullOrEmpty(dir)) continue;
                string path = Path.Combine(dir, "fpslocker.json");
                if (!File.Exists(path)) continue;
                List<Entry> entries;
                try { entries = Load(File.ReadAllText(path)); }
                catch (Exception e)   // 读不了（还在写 / 一时打不开）：下一秒再试，不让线程退出（审计 P1-184 附带）
                {
                    if (!_loadFailed) Console.Error.WriteLine($"【红】FPSLocker：读不了 {path}：{e.Message}（每秒重试）");
                    _loadFailed = true; continue;
                }
                if (entries.Count == 0) return;
                Console.Error.WriteLine($"FPSLocker：{entries.Count} 条帧率写入，跟所选帧率档（只写选中的那份）");
                Run(entries, stop);
                return;
            }
        }

        public sealed class Entry
        {
            public string Unit = "", Type = "", ValueType = "", CompareType = "", CompareValueType = "";   // Unit：所属那份帧率补丁的编号（cpatch.tsv 第一列）
            public List<JsonElement> Address = new(), CompareAddress;
            public JsonElement Value, CompareValue;
            public double Fps;   // present_cap（#2580）：条件成立时交帧的帧率
        }

        public static List<Entry> Load(string json)
        {
            var list = new List<Entry>();
            using var doc = JsonDocument.Parse(json);
            foreach (var unit in doc.RootElement.GetProperty("units").EnumerateArray())
            {
                string uid = unit.TryGetProperty("id", out var id) ? id.GetString() ?? "" : "";
                foreach (var e in unit.GetProperty("all_fps").EnumerateArray())
                {
                    var x = new Entry { Unit = uid, Type = e.GetProperty("type").GetString() ?? "" };
                    if (e.TryGetProperty("value_type", out var vt)) x.ValueType = vt.GetString() ?? "";
                    if (e.TryGetProperty("address", out var a)) foreach (var v in a.EnumerateArray()) x.Address.Add(v.Clone());
                    if (e.TryGetProperty("value", out var val)) x.Value = val.Clone();
                    if (e.TryGetProperty("compare_address", out var ca)) { x.CompareAddress = new(); foreach (var v in ca.EnumerateArray()) x.CompareAddress.Add(v.Clone()); }
                    if (e.TryGetProperty("compare_type", out var ct)) x.CompareType = ct.GetString() ?? "";
                    if (e.TryGetProperty("compare_value_type", out var cvt)) x.CompareValueType = cvt.GetString() ?? "";
                    if (e.TryGetProperty("compare_value", out var cv)) x.CompareValue = cv.Clone();
                    if (e.TryGetProperty("fps", out var fp) && fp.ValueKind == JsonValueKind.Number) x.Fps = fp.GetDouble();
                    list.Add(x);
                }
            }
            return list;
        }

        private static void Run(List<Entry> entries, CancellationToken stop)
        {
            var units = new Dictionary<string, List<Entry>>();
            foreach (var e in entries) { if (!units.TryGetValue(e.Unit, out var l)) units[e.Unit] = l = new(); l.Add(e); }
            var was = new Dictionary<string, int>();
            var process = new Cheats.GameProcess();
            string capsFor = null;   // 已登记条件锁帧的那几份（选中集合变了才重登）
            int gen = 0;   // 从 0 起：冷起恢复局的写回发生在本线程进 Run 之前，起来时代数已是 1，也要按当前选档重写一遍
            while (!stop.WaitHandle.WaitOne(1000))
            {
                // 即时存档恢复后游戏内存是存档那一刻的（存时开着 = 里面是 60 帧的值）：各份当作状态未知，按当前选档重写一遍（没选中 = 按 30 帧写回）
                int g = Imports.s2a_cpatch_snap_gen();
                if (g != gen) { gen = g; foreach (var u in units.Keys) was[u] = -1; }
                var chosen = new List<string>();
                foreach (var (unit, list) in units)
                {
                    int pick;
                    try { pick = Imports.s2a_cpatch_fps_unit(unit); } catch (Exception) { return; }
                    if (pick > 0) chosen.Add(unit);
                    was.TryGetValue(unit, out int last);
                    if (pick == 0 && last == 0) continue;
                    double target = Target(pick);
                    int ok = 0, skip = 0;
                    foreach (var e in list)
                    {
                        if (e.Type == "present_cap") continue;   // 条件锁帧不写内存，下面按选中的份登记给原生层
                        try { if (Apply(process, e, target)) ok++; else skip++; }
                        catch (Exception) { skip++; }   // 地址没就绪 / 读写落空：这一条下一秒再试
                    }
                    if (pick != last) Console.Error.WriteLine($"FPSLocker：{unit} 按 {target} 帧写 {ok} 条（{skip} 条地址未就绪）");
                    was[unit] = pick;
                }
                string key = string.Join(",", chosen);
                if (key != capsFor) { capsFor = key; RegisterCaps(entries, chosen); }
            }
        }

        // 条件锁帧（#2580 01007EF00011E000 1.9.0 过场 30 帧影片）：选中那几份的 present_cap 登记给原生层（runtime/src/cpatch.c s2a_cpatch_fps_cond_add），
        //   直连层每帧判条件、成立时按条件帧率交帧。条件地址只认 [MAIN, 偏移]（出包时 VARIABLE 已换成这个），别的写法记红一次、不登记
        private static void RegisterCaps(List<Entry> entries, List<string> chosen)
        {
            try { Imports.s2a_cpatch_fps_cond_clear(); } catch (Exception) { return; }   // 旧原生核心没有这个入口：不做
            foreach (var e in entries)
            {
                if (e.Type != "present_cap" || !chosen.Contains(e.Unit)) continue;
                var ca = e.CompareAddress;
                int op = e.CompareType switch { "==" => 0, "!=" => 1, "<" => 2, "<=" => 3, ">" => 4, ">=" => 5, _ => -1 };
                (int size, int sgn) = e.CompareValueType switch { "uint8" => (1, 0), "int8" => (1, 1), "uint16" => (2, 0), "int16" => (2, 1), "uint32" => (4, 0), "int32" => (4, 1), _ => (0, 0) };
                if (ca == null || ca.Count != 2 || ca[0].GetString() != "MAIN" || op < 0 || size == 0)
                {
                    Console.Error.WriteLine($"【红】FPSLocker：{e.Unit} 的条件锁帧写法不认（地址 {(ca == null ? "无" : string.Join(",", ca))}、比较 {e.CompareType}、类型 {e.CompareValueType}），不登记");
                    continue;
                }
                int rc = Imports.s2a_cpatch_fps_cond_add((ulong)ca[1].GetInt64(), size, sgn, op, (long)Num(e.CompareValue), (int)e.Fps);
                Console.Error.WriteLine(rc == 0 ? $"FPSLocker：{e.Unit} 条件锁帧已登记（主程序 +{ca[1].GetInt64():x} {e.CompareType} {Num(e.CompareValue)} 时 {e.Fps} 帧）"
                                                : $"【红】FPSLocker：{e.Unit} 条件锁帧原生层不收（rc {rc}）");
            }
        }

        // 这份选中 → 选中档的目标帧率；刚从选中变成没选中 → 30（写回原帧率，见类说明）
        internal static double Target(int pick) => pick > 0 ? pick : 30;

        internal static bool Apply(Cheats.GameProcess p, Entry e, double target)
        {
            if (e.Type is "compare" or "evaluate_compare")
            {
                ulong ca = Resolve(p, e.CompareAddress);
                double cur = ReadAs(p, ca, e.CompareValueType);
                double want = e.Type == "evaluate_compare" ? Eval(Str(e.CompareValue), target) : Num(e.CompareValue);
                bool hit = e.CompareType switch { "<" => cur < want, "<=" => cur <= want, ">" => cur > want, ">=" => cur >= want, "==" => cur == want, "!=" => cur != want, _ => false };
                if (!hit) return true;
            }
            ulong a = Resolve(p, e.Address);
            var values = new List<double>();
            if (e.Value.ValueKind == JsonValueKind.Array) foreach (var v in e.Value.EnumerateArray()) values.Add(e.Type.StartsWith("evaluate") ? Eval(Str(v), target) : Num(v));
            else values.Add(e.Type.StartsWith("evaluate") ? Eval(Str(e.Value), target) : Num(e.Value));
            int size = Size(e.ValueType);
            for (int i = 0; i < values.Count; i++) WriteAs(p, a + (ulong)(i * size), e.ValueType, values[i]);
            return true;
        }

        private static string Str(JsonElement v) => v.ValueKind == JsonValueKind.String ? v.GetString() : v.GetRawText();
        private static double Num(JsonElement v) => v.ValueKind == JsonValueKind.Number ? v.GetDouble() : double.Parse(v.GetString() ?? "0", CultureInfo.InvariantCulture);

        internal static ulong Resolve(Cheats.GameProcess p, List<JsonElement> addr)
        {
            Cheats.Layout* l = Cheats.Imports.s2a_layout_get();
            string region = addr[0].GetString();
            ulong a = region switch
            {
                "MAIN" => Cheats.Imports.s2a_main_base(),
                "HEAP" => l->HeapBase,
                "ALIAS" => l->AliasBase,
                _ => throw new InvalidDataException("地址区 " + region),
            };
            if (a == 0) throw new InvalidOperationException("区基址未就绪");
            for (int i = 1; i < addr.Count; i++)
            {
                if (i > 1) a = p.ReadMemory<ulong>(a);
                a += (ulong)addr[i].GetInt64();
            }
            return a;
        }

        private static int Size(string t) => t switch { "int8" or "uint8" => 1, "int16" or "uint16" => 2, "int32" or "uint32" or "float" => 4, _ => 8 };

        private static double ReadAs(Cheats.GameProcess p, ulong a, string t) => t switch
        {
            "int8" => p.ReadMemory<sbyte>(a), "uint8" => p.ReadMemory<byte>(a), "int16" => p.ReadMemory<short>(a), "uint16" => p.ReadMemory<ushort>(a),
            "int32" => p.ReadMemory<int>(a), "uint32" => p.ReadMemory<uint>(a), "int64" => p.ReadMemory<long>(a), "uint64" => p.ReadMemory<ulong>(a),
            "float" => p.ReadMemory<float>(a), "double" => p.ReadMemory<double>(a), _ => throw new InvalidDataException("类型 " + t),
        };

        private static void WriteAs(Cheats.GameProcess p, ulong a, string t, double v)
        {
            switch (t)
            {
                case "int8": p.WriteMemory(a, (sbyte)v); break;
                case "uint8": p.WriteMemory(a, (byte)v); break;
                case "int16": p.WriteMemory(a, (short)v); break;
                case "uint16": p.WriteMemory(a, (ushort)v); break;
                case "int32": p.WriteMemory(a, (int)v); break;
                case "uint32": p.WriteMemory(a, (uint)v); break;
                case "int64": p.WriteMemory(a, (long)v); break;
                case "uint64": p.WriteMemory(a, (ulong)v); break;
                case "float": p.WriteMemory(a, (float)v); break;
                case "double": p.WriteMemory(a, v); break;
                default: throw new InvalidDataException("类型 " + t);
            }
        }

        // ---- 表达式（FPSLocker 用 TinyExpr：数字、全局量、+ - * / ^、括号、函数）----
        public static double Eval(string s, double fpsTarget)
        {
            var g = new Dictionary<string, double>(StringComparer.Ordinal)
            {
                ["FPS_TARGET"] = fpsTarget,
                ["FRAMETIME_TARGET"] = 1000 / fpsTarget,
                ["VSYNC_TARGET"] = Math.Max(1, Math.Floor(60 / fpsTarget)),
                ["FPS_LOCK_TARGET"] = fpsTarget == 60 ? fpsTarget + 2 : fpsTarget,   // 目标等于刷新率时 +2（FORMAT.md：避免人为限帧抖动）
            };
            int i = 0;
            double v = Expr(s, ref i, g);
            Skip(s, ref i);
            if (i != s.Length) throw new FormatException("表达式多余内容：" + s[i..]);
            return v;
        }

        private static void Skip(string s, ref int i) { while (i < s.Length && char.IsWhiteSpace(s[i])) i++; }

        private static double Expr(string s, ref int i, Dictionary<string, double> g)
        {
            double v = Term(s, ref i, g);
            for (; ; )
            {
                Skip(s, ref i);
                if (i < s.Length && (s[i] == '+' || s[i] == '-')) { char op = s[i++]; double r = Term(s, ref i, g); v = op == '+' ? v + r : v - r; }
                else return v;
            }
        }

        private static double Term(string s, ref int i, Dictionary<string, double> g)
        {
            double v = Power(s, ref i, g);
            for (; ; )
            {
                Skip(s, ref i);
                if (i < s.Length && (s[i] == '*' || s[i] == '/' || s[i] == '%')) { char op = s[i++]; double r = Power(s, ref i, g); v = op == '*' ? v * r : op == '/' ? v / r : v % r; }
                else return v;
            }
        }

        private static double Power(string s, ref int i, Dictionary<string, double> g)
        {
            double v = Unary(s, ref i, g);
            Skip(s, ref i);
            if (i < s.Length && s[i] == '^') { i++; return Math.Pow(v, Power(s, ref i, g)); }
            return v;
        }

        private static double Unary(string s, ref int i, Dictionary<string, double> g)
        {
            Skip(s, ref i);
            if (i < s.Length && s[i] == '-') { i++; return -Unary(s, ref i, g); }
            if (i < s.Length && s[i] == '+') { i++; return Unary(s, ref i, g); }
            return Atom(s, ref i, g);
        }

        private static double Atom(string s, ref int i, Dictionary<string, double> g)
        {
            Skip(s, ref i);
            if (i >= s.Length) throw new FormatException("表达式不完整");
            if (s[i] == '(') { i++; double v = Expr(s, ref i, g); Skip(s, ref i); if (i >= s.Length || s[i] != ')') throw new FormatException("缺右括号"); i++; return v; }
            if (char.IsDigit(s[i]) || s[i] == '.')
            {
                int j = i;
                if (s[i] == '0' && i + 1 < s.Length && (s[i + 1] == 'x' || s[i + 1] == 'X')) { j = i + 2; while (j < s.Length && Uri.IsHexDigit(s[j])) j++; double h = Convert.ToInt64(s[(i + 2)..j], 16); i = j; return h; }
                while (j < s.Length && (char.IsDigit(s[j]) || s[j] == '.' || s[j] == 'e' || s[j] == 'E' || ((s[j] == '-' || s[j] == '+') && (s[j - 1] == 'e' || s[j - 1] == 'E')))) j++;
                double n = double.Parse(s[i..j], CultureInfo.InvariantCulture); i = j; return n;
            }
            if (char.IsLetter(s[i]) || s[i] == '_')
            {
                int j = i; while (j < s.Length && (char.IsLetterOrDigit(s[j]) || s[j] == '_')) j++;
                string name = s[i..j]; i = j; Skip(s, ref i);
                if (i < s.Length && s[i] == '(')
                {
                    i++; var args = new List<double>();
                    Skip(s, ref i);
                    if (i < s.Length && s[i] == ')') i++;
                    else for (; ; ) { args.Add(Expr(s, ref i, g)); Skip(s, ref i); if (i < s.Length && s[i] == ',') { i++; continue; } if (i < s.Length && s[i] == ')') { i++; break; } throw new FormatException("函数参数没闭合"); }
                    return name switch
                    {
                        "TruncDec" => Math.Truncate(args[0] * Math.Pow(10, args[1])) / Math.Pow(10, args[1]),
                        "floor" => Math.Floor(args[0]), "ceil" => Math.Ceiling(args[0]), "round" => Math.Round(args[0], MidpointRounding.AwayFromZero),
                        "abs" => Math.Abs(args[0]), "sqrt" => Math.Sqrt(args[0]), "pow" => Math.Pow(args[0], args[1]),
                        "min" => Math.Min(args[0], args[1]), "max" => Math.Max(args[0], args[1]), "log" or "ln" => Math.Log(args[0]), "log10" => Math.Log10(args[0]),
                        "exp" => Math.Exp(args[0]), "fac" => throw new FormatException("不支持 fac"),
                        _ => throw new FormatException("函数 " + name),
                    };
                }
                if (g.TryGetValue(name, out var gv)) return gv;
                if (name == "pi") return Math.PI;
                if (name == "e") return Math.E;
                throw new FormatException("变量 " + name);
            }
            throw new FormatException("表达式看不懂：" + s[i..]);
        }

        internal static class Imports
        {
            private const string Lib = "s2a_native";
            [DllImport(Lib)] public static extern byte* s2a_cpatch_tables_dir();
            [DllImport(Lib)] public static extern int s2a_cpatch_fps_unit([MarshalAs(UnmanagedType.LPUTF8Str)] string id);
            [DllImport(Lib)] public static extern void s2a_cpatch_fps_cond_clear();   // runtime/src/cpatch.c：清掉已登记的条件锁帧（#2580）
            [DllImport(Lib)] public static extern int s2a_cpatch_fps_cond_add(ulong mainOffset, int size, int signedValue, int op, long value, int fps);   // runtime/src/cpatch.c：这份选中档的目标帧率，没选中 0
            [DllImport(Lib)] public static extern int s2a_cpatch_snap_gen();   // runtime/src/cpatch.c：即时存档恢复次数
        }
    }
}
