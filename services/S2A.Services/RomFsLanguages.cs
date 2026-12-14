using System;
using System.Collections.Generic;
using System.Numerics;
using System.Text.RegularExpressions;
using System.Threading;

namespace S2A.Services
{
    // 控制数据是导入时合成的（Switch 2 的 NUP / 主机导出目录都不带控制分区，合成件只声明美式英语）时，从 RomFS 文件路径推游戏支持哪些语言（D-7FZ6）。
    //   起因：支持表未知时 GetDesiredLanguage 原样交宿主主语言（#465）；0400486024DEC000 不支持泰语，泰语系统下拿到泰语码，首帧前读空指针崩。
    //   推出的表交 Ryujinx.HLE.S2AHooks.RomFsTitleLanguages，GetDesiredLanguage 照真表走「不支持就按退路选」；推不出（-1）照旧 #465。
    //
    // 规则（只认「语言槽」，防文件名里碰巧出现的字母组合）：
    //   ① 只认完整的「区域码 + 语言码」形状（下表 Codes），两侧不能紧挨字母或数字（路径分隔、_ . - 才算边界）；
    //   ② 一个路径里某个码换成占位得到模板；区域目录中性化：同一路径里紧跟小写字母 / 分隔符之后、单独成词的两字母区域码（regionCN/CNch 的 CN）也换成占位；
    //   ③ 同一模板下有 ≥ MinCodesPerSlot 种不同语言码，这个模板才是语言槽；只有落在语言槽里的码算支持；
    //   ④ Excluded 下的路径不看：游戏内嵌软键盘（nn::swkbd）的资源随 SDK 带全部语言，与游戏本身支持哪些语言无关（01006F8002326000 只在这里有 EUpt，NACP 不声明葡语）。
    // 11-26 对账（维护者 Mac 游戏库完整 RomFS 清单 × 原件 NACP）：01006F8002326000 / 0100000000010000 / 0100152000022000 / 01006BB00C6F0000 / 01007EF00011E000 / 010015100B514000 六款逐位一致；
    //   第三方款与归档打包的款一个语言槽都没有（不出表，照旧 #465）。
    internal static class RomFsLanguages
    {
        // 区域码 + 语言码 → 支持语言位（= Ryujinx TitleLanguage 枚举值：美式英语 0 … 波兰语 16、泰语 17）
        internal static readonly (string Code, int Bit)[] Codes =
        {
            ("USen", 0), ("EUen", 1), ("JPja", 2), ("EUfr", 3), ("EUde", 4), ("USes", 5), ("EUes", 6), ("EUit", 7), ("EUnl", 8), ("USfr", 9),
            ("EUpt", 10), ("EUru", 11), ("KRko", 12), ("TWzh", 13), ("CNzh", 14), ("USpt", 15), ("EUpl", 16), ("THth", 17),
            // 变体写法：01006BB00C6F0000 的 RomFS（regionKR/KRkr、regionTW/TWch、regionCN/CNch，原件 NACP 声明韩 / 繁 / 简）
            ("KRkr", 12), ("TWch", 13), ("CNch", 14),
        };

        internal const int MinCodesPerSlot = 3;

        internal static readonly string[] Excluded = { "Swkbd/" };

        private static readonly Regex Token = new(@"(?<![A-Za-z0-9])(" + string.Join("|", Array.ConvertAll(Codes, c => c.Code)) + @")(?![A-Za-z0-9])", RegexOptions.CultureInvariant);

        private static readonly Dictionary<string, int> Index = BuildIndex();

        private static readonly Regex[] CodeAt = Array.ConvertAll(Codes, c => new Regex(@"(?<![A-Za-z0-9])" + c.Code + @"(?![A-Za-z0-9])", RegexOptions.CultureInvariant));

        private static readonly Regex[] RegionAt = Array.ConvertAll(Codes, c => new Regex(@"(?:(?<=[a-z/_.\-])|^)" + c.Code.Substring(0, 2) + @"(?![A-Za-z0-9])", RegexOptions.CultureInvariant));

        private static Dictionary<string, int> BuildIndex()
        {
            Dictionary<string, int> d = new(StringComparer.Ordinal);
            for (int i = 0; i < Codes.Length; i++) d[Codes[i].Code] = i;
            return d;
        }

        /// <summary>RomFS 里的文件相对路径（/ 分隔）→ 支持语言位（TitleLanguage 位）；认不出返回 0。slots = 语言槽个数</summary>
        internal static int Detect(IEnumerable<string> paths, out int slots)
        {
            Dictionary<string, ulong> templates = new(StringComparer.Ordinal);   // 模板 → 出现过的码（Codes 下标位图）
            foreach (string raw in paths)
            {
                string p = raw.TrimStart('/');
                if (Array.Exists(Excluded, e => p.StartsWith(e, StringComparison.Ordinal))) continue;
                ulong seen = 0;
                foreach (Match m in Token.Matches(p)) seen |= 1ul << Index[m.Groups[1].Value];
                for (ulong rest = seen; rest != 0; rest &= rest - 1)
                {
                    int i = BitOperations.TrailingZeroCount(rest);
                    string t = RegionAt[i].Replace(CodeAt[i].Replace(p, "\0"), "\u0001");
                    templates[t] = templates.GetValueOrDefault(t) | (1ul << i);
                }
            }
            ulong lang = 0;
            slots = 0;
            foreach (ulong v in templates.Values)
            {
                if (BitOperations.PopCount(v) < MinCodesPerSlot) continue;
                lang |= v;
                slots++;
            }
            int bits = 0;
            for (ulong rest = lang; rest != 0; rest &= rest - 1) bits |= 1 << Codes[BitOperations.TrailingZeroCount(rest)].Bit;
            return bits;
        }

        /// <summary>支持语言位 → 「美式英语、日语…」（日志用）</summary>
        internal static string Names(int bits)
        {
            List<string> n = new();
            for (int b = 0; b <= (int)Ryujinx.HLE.HOS.SystemState.TitleLanguage.Thai; b++)
                if ((bits >> b & 1) != 0) n.Add(((Ryujinx.HLE.HOS.SystemState.TitleLanguage)b).ToString());
            return string.Join(" ", n);
        }

        /// <summary>RomFS 内路径里的语言码（Codes 里的写法，如 JPja / USen）；不是语言资源返回 null。Excluded 下的不算</summary>
        internal static string CodeOf(string path)
        {
            string p = path.TrimStart('/');
            if (Array.Exists(Excluded, e => p.StartsWith(e, StringComparison.Ordinal))) return null;
            Match m = Token.Match(p);
            return m.Success ? m.Groups[1].Value : null;
        }

        // #2289（奥德赛玩家：交给游戏的语言是英语 / 简中，游戏内仍是日文；同原件我方 Mac / Windows 出包、main / 0.6.13 都是英文）：
        //   诊断要看得出游戏自己最后读的是哪种语言的资源。交给游戏的本体 RomFS 包一层：每种语言码的资源第一次被读时记一行
        //   「[S2A 语言] 游戏第一次读 <码> 的语言资源：<路径>（起局后 N ms）」。只记首读，之后每次读只做一次二分查找；RomFS 里没有语言资源的款原对象返回
        internal static LibHac.Fs.IStorage ReadProbe(LibHac.Fs.IStorage s)
        {
            // 只在诊断码开了 DM_LANG_PROBE=1 时记：起局要先列一遍 RomFS（王国之泪 30 万个文件、Mac 上 156 ms），不让每个玩家每局为一个诊断付开局时间
            if (s == null || Environment.GetEnvironmentVariable("DM_LANG_PROBE") != "1") return s;
            System.Diagnostics.Stopwatch sw = System.Diagnostics.Stopwatch.StartNew();
            List<(long Start, long Len, string Path, string Code)> spans = new();
            int total = 0;
            try
            {
                LibHac.Tools.FsSystem.RomFs.RomFsFileSystem fs = new(s);
                List<string> files = new();
                RomFsIndex.ListFiles(fs.FileTable, "", files);
                total = files.Count;
                foreach (string rel in files)
                {
                    string code = CodeOf(rel);
                    if (code != null && fs.FileTable.TryOpenFile("/" + rel, out LibHac.Tools.FsSystem.RomFs.RomFileInfo info) && info.Length > 0)
                        spans.Add((fs.Header.DataOffset + info.Offset, info.Length, rel, code));
                }
            }
            catch (Exception e) { Console.Error.WriteLine($"[S2A 语言] 【黄】语言资源首读记录没开（列 RomFS 失败：{e.Message}）"); return s; }
            if (spans.Count == 0) return s;
            spans.Sort((a, b) => a.Start.CompareTo(b.Start));
            Console.Error.WriteLine($"[S2A 语言] 语言资源首读记录已开：RomFS {total} 个文件里 {spans.Count} 个带语言码（{sw.ElapsedMilliseconds} ms）");
            return new ProbeStorage(s, spans);
        }

        private sealed class ProbeStorage : LibHac.Fs.IStorage
        {
            private static readonly long T0 = System.Diagnostics.Stopwatch.GetTimestamp();
            private readonly LibHac.Fs.IStorage _s;
            private readonly long[] _start, _len;
            private readonly string[] _path, _code;
            private readonly HashSet<string> _said = new(StringComparer.Ordinal);
            private int _left;   // 还没读过的语言码种数：0 之后读不再查表

            public ProbeStorage(LibHac.Fs.IStorage s, List<(long Start, long Len, string Path, string Code)> spans)
            {
                _s = s;
                _start = spans.ConvertAll(x => x.Start).ToArray(); _len = spans.ConvertAll(x => x.Len).ToArray();
                _path = spans.ConvertAll(x => x.Path).ToArray(); _code = spans.ConvertAll(x => x.Code).ToArray();
                _left = new HashSet<string>(_code, StringComparer.Ordinal).Count;
            }

            public override LibHac.Result Read(long offset, Span<byte> destination)
            {
                LibHac.Result r = _s.Read(offset, destination);
                if (Volatile.Read(ref _left) == 0 || destination.IsEmpty) return r;
                long end = offset + destination.Length;
                int i = Array.BinarySearch(_start, offset);
                if (i < 0) i = Math.Max(0, ~i - 1);
                for (; i < _start.Length && _start[i] < end; i++)
                {
                    if (_start[i] + _len[i] <= offset) continue;
                    lock (_said)
                    {
                        if (!_said.Add(_code[i])) continue;
                        _left--;
                    }
                    Console.Error.WriteLine($"[S2A 语言] 游戏第一次读 {_code[i]} 的语言资源：{_path[i]}（起局后 {(long)System.Diagnostics.Stopwatch.GetElapsedTime(T0).TotalMilliseconds} ms）");
                }
                return r;
            }

            public override LibHac.Result GetSize(out long size) => _s.GetSize(out size);
            public override LibHac.Result Write(long offset, ReadOnlySpan<byte> source) => _s.Write(offset, source);
            public override LibHac.Result Flush() => _s.Flush();
            public override LibHac.Result SetSize(long size) => _s.SetSize(size);
            public override LibHac.Result OperateRange(Span<byte> outBuffer, LibHac.Fs.OperationId operationId, long offset, long size, ReadOnlySpan<byte> inBuffer) =>
                _s.OperateRange(outBuffer, operationId, offset, size, inBuffer);
            public override void Dispose() { _s.Dispose(); base.Dispose(); }
        }
    }
}
