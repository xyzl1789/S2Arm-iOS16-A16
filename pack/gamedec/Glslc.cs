// GLSLC 模式（出包期离线编着色器，Windows / Linux 出包机与 Mac 同一条路）：用 ARMeilleure 执行游戏自带的 glslcCompile，把 GLSL 源码编成 NVN 程序二进制。
//   为什么：直连库的键 = 控制段 + 代码区的哈希，只有游戏自己的编译器、同样的源码与选项才编得出同样的字节。Mac 上 runtime/src/glslc_tool.c 在 Apple 芯片上原生执行它
//   （要起 C# 服务层做 SDK 初始化）；这里不起 SDK、不起服务层，按游戏真实的装载顺序把 ExeFS 的模块（main、subsdk*、sdk）一起装进来、按动态链接器的规则互相解析符号，
//   编译器调到的 C 库（字符串、数学、snprintf、qsort、setjmp……）跑游戏 sdk 里的真代码，只有碰系统服务的几类接到宿主实现（Host 表）：
//     分配（malloc / new / glslcSetAllocator 的回调）→ 本工具的堆；NvOs 互斥量 → 单线程空操作；NvOs 文件 → 打不开；printf / fputs 一类往控制台写 → 吞掉；
//     getenv → 没有；exit / abort → 报红；__nnmusl_init_dso（模块初始化时向 SDK 登记自己）→ 不登记，模块的全局构造照常由它自己的 _init 跑。
//   这些都只决定东西放在哪、日志去哪，不改编译器输出字节；对拍判据是同一游戏、同一份源码，Mac 宿主与本工具的输出逐字节相同。
// 用法（与 Mac 宿主工具模式同一协议，translator/glslc_offline.py 用 DM_GLSLC_HOST 直接起它）：DM_GLSLC_JOB=<作业文件> gamedec <产物根>
//   作业文件："DMGJ" u32 条数，每条 u32 候选阶段数 k、u32 阶段 ×k（NVNshaderStage：0 顶点 1 片元 2 几何 3 曲面控制 4 曲面求值 5 计算）、u32 源码长度 + 源码（不含结尾 NUL）
//   输出 <作业文件>.out："DMGR" u32 条数，每条 u32 编成的阶段（0xffffffff = 候选阶段全编不过）、u32 输出长度 + GLSLC 输出（从魔数 0x19866891 起整份，长度取输出 +0x44）；退出 0。
//   候选阶段按顺序试，第一个编过的就是这条的结果；编不过的条目只记数、打前几条的编译日志，不算工具失败。
// 编译对象（GLSLCcompileObject，偏移同 glslc_tool.c）：+0x00 lastCompiledResults、+0xa8 input.sources、+0xb0 input.stages、+0xb8 input.count（u8）、+0xd8 初始化状态；
//   结果 +0x00 编译状态（+0x00 infoLog）、+0x08 GLSLC 输出。对象按 0x400 字节清零给，比真结构大。
using Ryujinx.Cpu;
using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.IO;
using System.Linq;
using System.Text;

namespace S2Arm.GameDec
{
    static class GlslcTool
    {
        // 宿主实现的符号（其余跑游戏模块里的真代码）
        static readonly string[] HostNames = {
            "NvOsMutexCreate", "NvOsMutexLock", "NvOsMutexUnlock", "NvOsMutexDestroy",
            "NvOsFopen", "NvOsFclose", "NvOsFread", "NvOsFwrite", "NvOsFseek", "NvOsFtell", "NvOsFflush",
            "getenv", "exit", "_exit", "abort", "__nnmusl_init_dso" };
        static readonly string[] StdOut = { "printf", "vprintf", "puts", "putchar", "fprintf", "vfprintf", "fputs", "fputc", "putc", "fwrite", "fflush", "fseek", "ftell", "feof" };

        // ExeFS 模块按游戏真实的装载顺序：main、subsdk0…subsdk9、sdk（rtld 与 .npdm 不装）
        static List<(string, Nso)> Modules(string exefs)
        {
            var order = new List<string> { "main" };
            for (int i = 0; i < 10; i++) order.Add($"subsdk{i}");
            order.Add("sdk");
            var mods = new List<(string, Nso)>();
            foreach (var n in order)
            {
                var p = Path.Combine(exefs, n);
                if (File.Exists(p)) mods.Add((n, Nso.Load(p)));
            }
            return mods;
        }

        public static int Run(string root, string job)
        {
            var mods = Modules(Path.Combine(root, "exefs"));
            int gi = mods.FindIndex(m => m.Item1 != "main" && m.Item2.Globals.ContainsKey("glslcCompile"));
            if (gi < 0) throw new InvalidOperationException($"DM_GLSLC_JOB：{root}/exefs 里没有模块定义游戏自带的 GLSLC（glslcCompile）");
            var (gname, gm) = mods[gi];
            var hostSet = new HashSet<string>(HostNames.Concat(StdOut).Concat(Guest.AllocNames), StringComparer.Ordinal);
            using var g = new Guest(mods, 2ul << 30, hostSet, StdOut) { Trace = Environment.GetEnvironmentVariable("GAMEDEC_TRACE") == "1" };
            int quiet = 0, files = 0;
            void H(string n, Action<IExecutionContext> f) => g.Host[n] = f;
            H("NvOsMutexCreate", c => { ulong h = g.Malloc(16); g.Write(c.GetX(0), BitConverter.GetBytes(h)); c.SetX(0, 0); });   // NvError NvOsMutexCreate(NvOsMutexHandle *)：单线程，句柄只要非空
            H("NvOsMutexLock", c => { }); H("NvOsMutexUnlock", c => { }); H("NvOsMutexDestroy", c => g.Free(c.GetX(0)));
            H("NvOsFopen", c => { if (files++ < 4) Console.Error.WriteLine($"DM_GLSLC_JOB：编译器要打开文件 {g.ReadCString(c.GetX(0), 260)}，本工具不给文件（回打不开）"); c.SetX(0, 4); });   // 非 0 NvError
            foreach (var fn in new[] { "NvOsFclose", "NvOsFread", "NvOsFwrite", "NvOsFseek", "NvOsFtell", "NvOsFflush" }) H(fn, c => c.SetX(0, 4));
            // 往 FILE 写 / 定位的函数：FILE 是 stdin / stdout / stderr（往控制台）就吞掉；别的 FILE 交还游戏 sdk 的真实现——编译器会把预处理后的文本 fprintf 进
            //   自己开的内存流再读回来（以撒 忏悔 subsdk0：一支源码约 30 次「%0.*s」），吞了就一支都编不过
            ulong[] std = new[] { "stdin", "stdout", "stderr" }.Select(n => g.Real(n)).Where(a => a != 0).Select(a => g.ReadU64(a)).ToArray();
            bool echo = Environment.GetEnvironmentVariable("GAMEDEC_GLSLC_ECHO") == "1";   // 调试：把编译器往控制台写的格式串 / 字符串打出来（前 40 条）
            foreach (var fn in StdOut)
            {
                var nm = fn; ulong real = g.Real(fn);
                int fa = nm is "fputs" or "fprintf" or "vfprintf" or "fseek" or "fputc" or "putc" ? (nm is "fputs" or "fputc" or "putc" ? 1 : 0) : nm == "fwrite" ? 3 : nm is "ftell" or "feof" or "fflush" ? 0 : -1;   // FILE * 在第几个参数（-1 = 固定往 stdout）
                H(fn, c =>
                {
                    ulong f = fa < 0 ? 0 : c.GetX(fa);
                    if (fa >= 0 && f != 0 && Array.IndexOf(std, f) < 0)
                    {
                        if (real == 0) throw new InvalidOperationException($"编译器对自己的 FILE 调 {nm}，游戏模块里没有它的实现");
                        c.SetX(16, real); return;   // 交给游戏实现
                    }
                    if (nm == "fflush" && f == 0) { c.SetX(16, real != 0 ? real : g.RetPad); return; }   // fflush(NULL) = 冲所有流，交给游戏实现
                    if (echo && quiet < 40) { ulong sp0 = nm is "fprintf" or "vfprintf" ? c.GetX(1) : nm is "printf" or "vprintf" or "puts" or "fputs" ? c.GetX(0) : 0; Console.Error.WriteLine($"  [编译器 {nm}] {(sp0 != 0 ? g.ReadCString(sp0, 200) : $"x0={c.GetX(0):x}")} 自 {g.Where(c.GetX(30))}"); }
                    quiet++;
                    c.SetX(0, nm == "fwrite" ? c.GetX(2) : nm is "fseek" or "ftell" ? unchecked((ulong)-1L) : nm == "feof" ? 1ul : nm is "fputc" or "putc" or "putchar" ? c.GetX(0) & 0xff : 0ul);
                });
            }
            H("getenv", c => c.SetX(0, 0));
            foreach (var fn in new[] { "exit", "_exit", "abort" }) { var nn = fn; H(fn, c => throw new InvalidOperationException($"编译器调了 {nn}({(long)c.GetX(0)})")); }
            H("__nnmusl_init_dso", c => c.SetX(0, 0));   // 0 = 没登记，模块 _init 接着自己跑全局构造（init_array）
            H("gc_alloc", c => c.SetX(0, g.Malloc(c.GetX(0), c.GetX(1))));   // GLSLCallocateFunction(size, alignment, userData)
            H("gc_free", c => g.Free(c.GetX(0)));                             // GLSLCfreeFunction(addr, userData)
            H("gc_realloc", c => c.SetX(0, g.Realloc(c.GetX(0), c.GetX(1))));  // GLSLCreallocateFunction(addr, size, userData)

            ulong B = g.Bases[gi];
            ulong Sym(string n, bool need = true) => gm.Globals.TryGetValue(n, out ulong v) ? B + v : need ? throw new InvalidOperationException($"DM_GLSLC_JOB：{gname} 没有 {n}") : 0ul;
            ulong init = Sym("glslcInitialize"), compile = Sym("glslcCompile"), setalloc = Sym("glslcSetAllocator"), fini = Sym("glslcFinalize", false);
            if (gm.Init != 0) g.Call(B + gm.Init);   // 模块初始化（全局构造）：Mac 在 nninitStartup 与各模块 DT_INIT 之后才调编译器
            Console.Error.WriteLine($"GLSLC 工具模式：游戏的 glslcCompile 在 {gname}+{compile - B:x}（ARMeilleure 执行；装 {string.Join(" / ", mods.Select(m => m.Item1))}，宿主接管 {hostSet.Count} 个符号）");

            var t0 = Stopwatch.StartNew();
            using var input = new BinaryReader(File.OpenRead(job));
            uint Rd() { try { return input.ReadUInt32(); } catch (EndOfStreamException) { throw new InvalidDataException("DM_GLSLC_JOB：作业文件提前结束"); } }
            if (Rd() != 0x4a474d44) throw new InvalidDataException($"DM_GLSLC_JOB：{job} 不是作业文件（魔数不是 DMGJ）");
            uint n = Rd();
            string outp = job + ".out";
            using var output = new BinaryWriter(File.Create(outp));
            output.Write(0x52474d44u); output.Write(n);
            if ((g.Call(setalloc, g.HostFn("gc_alloc"), g.HostFn("gc_free"), g.HostFn("gc_realloc"), 0) & 0xff) == 0) throw new InvalidOperationException("DM_GLSLC_JOB：glslcSetAllocator 返回失败");
            ulong obj = g.Malloc(0x400); g.Write(obj, new byte[0x400]);
            if ((g.Call(init, obj) & 0xff) == 0) throw new InvalidOperationException($"DM_GLSLC_JOB：glslcInitialize 失败（初始化状态 {g.ReadU32(obj + 0xd8)}）");
            ulong sv = g.Malloc(8), sp = g.Malloc(8);
            uint ok = 0, bad = 0; ulong bytes = 0;
            for (uint i = 0; i < n; i++)
            {
                uint k = Rd(); if (k == 0 || k > 8) throw new InvalidDataException($"DM_GLSLC_JOB：第 {i} 条候选阶段数 {k}");
                var st = new uint[k];
                for (int j = 0; j < k; j++) { st[j] = Rd(); if (st[j] > 5) throw new InvalidDataException($"DM_GLSLC_JOB：第 {i} 条阶段 {st[j]} 不认识"); }
                uint len = Rd(); var src = input.ReadBytes((int)len);
                if (src.Length != len) throw new InvalidDataException($"DM_GLSLC_JOB：第 {i} 条提前结束");
                ulong s = g.Malloc(len + 1); g.Write(s, src); g.Write(s + len, new byte[1]);
                g.Write(sv, BitConverter.GetBytes(s));
                uint used = 0xffffffffu, olen = 0; ulong o = 0; string? why = null;
                for (int j = 0; j < k && used == 0xffffffffu; j++)
                {
                    g.Write(sp, BitConverter.GetBytes(st[j]));
                    g.Write(obj + 0xa8, BitConverter.GetBytes(sv)); g.Write(obj + 0xb0, BitConverter.GetBytes(sp)); g.Write(obj + 0xb8, new byte[] { 1 });
                    ulong r = g.Call(compile, obj) & 0xff, res = g.ReadU64(obj);
                    if (r != 0 && res != 0 && (o = g.ReadU64(res + 8)) != 0)
                    {
                        olen = g.ReadU32(o + 0x44);
                        if (g.ReadU32(o) == 0x19866891 && olen >= 0x90) used = st[j];
                    }
                    if (used == 0xffffffffu && res != 0) { ulong cs = g.ReadU64(res); if (cs != 0) { ulong lg = g.ReadU64(cs); if (lg != 0) why = g.ReadCString(lg, 300); } }
                }
                output.Write(used); output.Write(used == 0xffffffffu ? 0u : olen);
                if (used != 0xffffffffu) { var buf = new byte[olen]; g.Read(o, buf); output.Write(buf); ok++; bytes += olen; }
                else if (bad++ < 4) Console.Error.WriteLine($"【黄】DM_GLSLC_JOB：第 {i} 条（{len} 字节，候选阶段 {k} 个）编不过：{why ?? "（没有编译日志）"}");
                g.Free(s);
            }
            if (fini != 0) g.Call(fini, obj);
            output.Flush();
            Console.Error.WriteLine($"DM_GLSLC_JOB：用游戏 {gname} 的 glslcCompile 编成 {ok} 条、编不过 {bad} 条（共 {bytes / 1048576.0:F1} MB，{t0.Elapsed.TotalSeconds:F1} 秒；编译器往控制台写 {quiet} 次已吞掉）→ {outp}");
            return 0;
        }
    }
}
