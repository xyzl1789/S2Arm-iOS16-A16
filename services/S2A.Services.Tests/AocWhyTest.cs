using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;

namespace S2A.Services.Tests
{
    public static partial class Program
    {
        // 仅授权 DLC 分两类写进登记日志（D-V5BM：同一句「仅授权」分不出清单写没有数据，还是写了文件数、数据目录不在）。期望手写。
        //   1 有目录 / 2 清单写 -1 / 3 清单写 4 个文件而目录和镜像都不在 / 4 只有标准镜像 / 5 文件数读不出。负对照：把第三类算成「清单写没有数据」→ 第 3 项红
        [SoloTest("--aoc-why")]
        private static int AocWhy()
        {
            string d = Path.Combine(Path.GetTempPath(), $"s2a_aoc_why_{Environment.ProcessId}");
            if (Directory.Exists(d)) Directory.Delete(d, true);
            Directory.CreateDirectory(Path.Combine(d, "aoc", "1"));
            File.WriteAllText(Path.Combine(d, "aoc", "4.std"), "x");
            string[] lines = { "idx\ttitle_id\tversion\tfiles\tbytes", "1\t0100000000001001\t0\t1\t7", "2\t0100000000001002\t0\t-1\t0", "3\t0100000000001003\t0\t4\t9", "4\t0100000000001004\t0\t2\t9", "5\t0100000000001005\t0\tx\t0" };
            var rows = Aoc.Rows(d, lines, 0, 1, 3).Select(Aoc.Describe).ToList();
            var want = new List<(string N, string E)>
            {
                ("有数据", "0100000000001001（有数据 1 个文件）"),
                ("清单写没有数据", "0100000000001002（仅授权：清单写没有数据）"),
                ("清单写有、目录和镜像都不在", "0100000000001003（仅授权：清单写 4 个文件、数据目录和镜像都不在）"),
                ("只有标准镜像", "0100000000001004（有数据 2 个文件）"),
                ("文件数读不出", "0100000000001005（仅授权：清单的文件数读不出「x」）"),
            };
            int bad = rows.Count == want.Count ? 0 : 1;
            for (int i = 0; i < want.Count; i++)
            {
                string got = i < rows.Count ? rows[i] : "没有这一行";
                bool ok = got == want[i].E; if (!ok) bad++;
                Console.WriteLine($"{(ok ? "✓" : "✗")} {want[i].N}：{want[i].E} → {got}");
            }
            try { Directory.Delete(d, true); } catch (IOException) { }
            return bad == 0 ? 0 : 1;
        }
    }
}
