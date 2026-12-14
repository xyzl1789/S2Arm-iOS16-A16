// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 S2Arm contributors
using S2A.Services;
using System;
using System.IO;
using System.Text;

namespace S2A.Services.Tests
{
    // pl:u 2020 GetBuiltInFontDataSet（Switch 2；D-8MBV 04004D300C5AE001 起局调它）。线上格式取自 0400486024DEC000 sdk（与 IFontService 1 共用发送助手）：
    //   (u64 语言码, b8 选项, 缓冲 5 类型, 缓冲 6 描述) -> (b8 有无 @0, s32 条数 @4)，描述 12 字节 {u8 类型, u8 标志, u16, u32 偏移, u32 长度}。
    //   挑选 / 排序未经一手核实（社区实现的做法）：按请求顺序逐个回、越界跳过、放不下截断。
    //   期望值不跑被测实现：偏移 / 长度按本机 .bfttf 文件长度手算（共享内存里每个字体占「8 字节头 + 正文」，依次排）
    public static unsafe partial class Program
    {
        [SoloTest("--pl-2020", Booted = true)]
        private static void PlBuiltInSet()
        {
            if (Ryujinx.HLE.S2AHooks.SharedFontDir == null)
            {
                Check("pl:u 2020", "已测", "未测（没有字体目录）");
                return;
            }

            Host.Device.System.ServiceTable.WaitServicesReady();
            Encoding.ASCII.GetBytes("sm:\0").CopyTo(new Span<byte>(_game, 4));
            uint sm = (uint)Svc(0x1F, 0, 0, (ulong)_game).Item2[1];
            Msg init = Msg.Cmif(0, Bytes(0L)); init.SendPid = true; Call(sm, init);
            Reply gp = Call(sm, Msg.Cmif(1, Name8("pl:u")));
            uint pl = gp.Move.Count == 1 ? gp.Move[0] : 0;
            if (pl == 0)
            {
                Check("pl:u 2020：拿到 pl:u", "1", "0");
                return;
            }

            string[] files = ["nintendo_udsg-r_std_003.bfttf", "nintendo_udsg-r_org_zh-cn_003.bfttf", "nintendo_udsg-r_ext_zh-cn_003.bfttf",
                              "nintendo_udjxh-db_zh-tw_003.bfttf", "nintendo_udsg-r_ko_003.bfttf", "nintendo_ext_003.bfttf"];
            long[] off = new long[files.Length], len = new long[files.Length];
            long next = 0;
            for (int t = 0; t < files.Length; t++)
            {
                long n = new FileInfo(Path.Combine(Ryujinx.HLE.S2AHooks.SharedFontDir, files[t])).Length;
                off[t] = next + 8; len[t] = n - 8; next += n;
            }

            string Run(byte[] want, int outEntries, int outAlloc, out string tail)
            {
                byte* types = FakeNative.Alloc(Math.Max(want.Length, 1));
                for (int i = 0; i < want.Length; i++) types[i] = want[i];
                byte* outs = FakeNative.Alloc(outAlloc);
                new Span<byte>(outs, outAlloc).Fill(0xCC);
                Msg m = Msg.Cmif(2020, Bytes(0x7a682d48616e73UL, 0UL));   // 语言码（zh-Hans）+ 选项 0
                m.A.Add(((ulong)types, (ulong)want.Length)); m.B.Add(((ulong)outs, (ulong)(outEntries * 12)));
                Reply r = Call(pl, m);
                byte* d = r.Data;
                int cnt = *(int*)(d + 4);
                StringBuilder sb = new($"{r.Result}、有{d[0]}、{cnt} 条");
                for (int i = 0; i < Math.Min(cnt, outEntries); i++)
                {
                    byte* e = outs + i * 12;
                    sb.Append($"；类型{e[0]} 标志{e[1]} 偏移{*(uint*)(e + 4)} 长{*(uint*)(e + 8)}");
                }
                tail = outAlloc > outEntries * 12 ? $"0x{outs[outEntries * 12]:X2}" : "-";
                return sb.ToString();
            }

            string Want(params int[] ts)
            {
                StringBuilder sb = new($"0、有{(ts.Length > 0 ? 1 : 0)}、{ts.Length} 条");
                foreach (int t in ts) sb.Append($"；类型{t} 标志0 偏移{off[t]} 长{len[t]}");
                return sb.ToString();
            }

            long red0 = Red.Total;
            Check("pl:u 2020 请求 [2, 0, 5]、给 6 条：按请求顺序回 3 条，偏移 / 长按文件长手算、不报红", Want(2, 0, 5) + "、红 +0",
                Run(new byte[] { 2, 0, 5 }, 6, 72, out _) + $"、红 +{Red.Total - red0}");
            Check("pl:u 2020 请求 [0, 9, 1]：越界的 9 跳过、回 2 条", Want(0, 1), Run(new byte[] { 0, 9, 1 }, 6, 72, out _));
            string a3 = Run(new byte[] { 0, 1, 2 }, 2, 36, out string tail);
            Check("pl:u 2020 输出缓冲只给 2 条、请求 3 种：截断成 2 条、缓冲之外一字节不被写（仍 0xCC）", Want(0, 1) + "、0xCC", a3 + "、" + tail);
            Check("pl:u 2020 不请求任何类型：有 0、0 条", "0、有0、0 条", Run(Array.Empty<byte>(), 6, 72, out _));
        }
    }
}
