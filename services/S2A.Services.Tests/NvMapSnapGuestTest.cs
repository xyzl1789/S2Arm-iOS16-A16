// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 S2Arm contributors
using Ryujinx.HLE.HOS.Services.Nv.NvDrvServices.NvMap;
using System;
using System.Collections.Generic;
using System.IO;

namespace S2A.Services.Tests
{
    public static partial class Program
    {
        // 即时存档恢复后 nvmap 句柄号与存档时一致（#29347a）：句柄号从 4 起按 +4 顺序分配，期望按下面的剧本手算——
        //   存档局：游戏 Create → 4；直连层 S2AFromGuest(A) → 8；Create → 12；Create → 16；S2AFromGuest(B) → 20；游戏 Free 8（计数 1 → 0，删掉）；存表
        //   恢复局：会话重置 → 读表 → 按序重放 3 个 Create 和 Free 8（直连层不重放，它在请求日志之外）
        //   ① 三个 Create 得到 4 / 12 / 16（与存档局相同） ② 20 在、地址 B ③ 8 被重放的 Free 删掉（与存档局相同）
        //   ④ 恢复后直连层再开一个得到 24（不撞号） ⑤ 恢复局再存档，表里仍是 8、20 两个（接着存不丢）
        //   ⑥ 旧快照（没有号表）按直连层池里读到的号表放回，结果同 ①②③
        //   负对照：恢复局不读表（旧行为）→ 三个 Create 得到 4 / 8 / 12，红
        [SoloTest("--nvmap-snap-guest")]
        private static int NvMapSnapGuest()
        {
            const ulong A = 0x7d_1230_0000UL, B = 0x7d_4560_0000UL; const uint Size = 0x12345;
            int bad = 0;
            void Ck(bool ok, string what) { Console.WriteLine($"{(ok ? "✓" : "✗")} {what}"); if (!ok) bad++; }
            int Create() => NvMapDeviceFile.CreateHandleFromMap(new NvMapHandle(0x1000));

            NvMapDeviceFile.S2AReset();
            int[] a = { Create(), NvMapDeviceFile.S2AFromGuest(A, Size), Create(), Create(), NvMapDeviceFile.S2AFromGuest(B, Size) };
            NvMapDeviceFile.DecrementMapRefCount(0, a[1]);
            var ms = new MemoryStream(); NvMapDeviceFile.S2AGuestSave(new BinaryWriter(ms)); byte[] saved = ms.ToArray();
            Ck(string.Join(",", a) == "4,8,12,16,20", $"存档局编号 4,8,12,16,20 → {string.Join(",", a)}");

            int[] Restore(bool readTable)
            {
                NvMapDeviceFile.S2AReset();
                if (readTable) NvMapDeviceFile.S2AGuestBegin(new BinaryReader(new MemoryStream(saved)));
                int[] c = { Create(), Create(), Create() };
                NvMapDeviceFile.DecrementMapRefCount(0, 8);
                if (readTable) NvMapDeviceFile.S2AGuestEnd();
                return c;
            }
            int[] b = Restore(true);
            Ck(string.Join(",", b) == "4,12,16", $"① 恢复局三个 Create 4,12,16 → {string.Join(",", b)}");
            Ck(NvMapDeviceFile.GetMapFromHandle(0, 20) is NvMapHandle m20 && m20.Address == B && m20.Size == 0x13000, "② 20 在、地址 B、尺寸 0x13000");
            Ck(NvMapDeviceFile.GetMapFromHandle(0, 8) == null, "③ 8 被重放的 Free 删掉");
            int h = NvMapDeviceFile.S2AFromGuest(A, Size);
            Ck(h == 24, $"④ 恢复后直连层再开 24 → {h}");
            var ms2 = new MemoryStream(); int n2 = NvMapDeviceFile.S2AGuestSave(new BinaryWriter(ms2));
            Ck(n2 == 3, $"⑤ 恢复局再存档：8、20 加新开的 24 共 3 个 → {n2}");
            // ⑥ 修复之前存的快照没有号表：从直连层池里读到同样的 {8: A, 20: B}（按列表放回，尺寸未对齐也按页对齐），结果与 ① ② ③ 相同
            NvMapDeviceFile.S2AReset();
            NvMapDeviceFile.S2AGuestBegin(new List<(int, ulong, uint)> { (20, B, Size), (8, A, Size) });
            int[] o = { Create(), Create(), Create() };
            NvMapDeviceFile.DecrementMapRefCount(0, 8);
            NvMapDeviceFile.S2AGuestEnd();
            Ck(string.Join(",", o) == "4,12,16" && NvMapDeviceFile.GetMapFromHandle(0, 20) is NvMapHandle o20 && o20.Address == B && o20.Size == 0x13000 && NvMapDeviceFile.GetMapFromHandle(0, 8) == null,
                $"⑥ 旧快照按池里读到的号放回：Create 4,12,16、20 地址 B 尺寸 0x13000、8 已删 → {string.Join(",", o)}");
            int[] neg = Restore(false);
            Ck(string.Join(",", neg) == "4,8,12", $"负对照：不读表 → 4,8,12（错位）→ {string.Join(",", neg)}");
            NvMapDeviceFile.S2AReset();
            return bad == 0 ? 0 : 1;
        }
    }
}
