// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 S2Arm contributors
using Ryujinx.Audio.Backends.Common;
using System;
using System.Diagnostics;

namespace S2A.Services.Tests
{
    // 交还额度在设备停回调时不停（PlaybackCredit 的 stallTicks，D-VTR4 宝可梦剑 / 盾中止：设备停回调约四分之一秒，游戏关掉音频输出重开，
    //   重开路径在 SDK 里中止）。48 kHz 双声道 16 位：每帧 4 B，每毫秒 192 B；提前量上限 0（只看停回调这一层），停回调阈值 40 ms。
    //   时刻以 B（任意非 0 起点）加毫秒计。期望按语义手算（额度上限 = 交还 + 提前量 0 + 停回调超过 40 ms 后按每毫秒 192 B 增长，且不超过已交设备）：
    // ① 设备停回调：B 交设备 20480 B（5120 帧，106.7 ms，同 5 单的在途）后设备一块不交还。B+39 ms 放回 0 B（没到 40 ms 不动）；
    //    B+50 ms 放回 (50 − 40) × 192 = 1920 B；此时问「再要 1920 B 还要多久」= 10 ms（头与上限同速走）；B+200 ms 累计放回 20480 B
    //    （上限 30720 B 被已交设备 20480 B 截住），累计永不超过已交设备；再要 1 B → 等交设备（long.MaxValue）。
    //    负控（改前：上限只到交还 + 提前量）：① 的 B+50 / B+200 都放回 0 B
    // ② 空闲后续播不算停回调：设备 B 交还全部 20480 B 后空闲 1 秒，B+1000 ms 交设备 4096 B：B+1000 / B+1030 ms 放回 0 B，
    //    B+1050 ms 放回 1920 B（起算点是「又有在途」的那一刻，不是 1 秒前的交还；否则 B+1000 ms 一次放回 4096 B）
    // ③ 设备恢复后等它追上：接 ①，B+210 ms 设备交还 4096 B、游戏再交 4096 B（已交 24576 B）：放回 0 B；
    //    再要 4096 B（到 24576 B）要等：头被压回交还处 4096 B，到 24576 B 差 20480 B = 106.67 ms；上限从 B+210 起算 40 ms 后才长，
    //    还得 20480 B = 106.67 ms → 146.67 ms（146 666 667 ns 按 Stopwatch 刻度取上整）
    static class PlaybackCreditStallTest
    {
        private const int Bpf = 4, Rate = 48000;

        private static long Tk(double ms) => (long)Math.Round(ms * Stopwatch.Frequency / 1000);

        [SoloTest("--audio-playback-credit-stall")]
        private static int Run()
        {
            int bad = 0;
            void Row(string name, string expect, string actual, bool ok)
            {
                bad += ok ? 0 : 1;
                Console.WriteLine($"{(ok ? "✓" : "✗")} 交还额度停回调不停 {name}：{expect} → {actual}");
            }

            long b = Tk(5000);
            PlaybackCredit New() => new(Bpf, (long)Bpf * Rate, 0, Tk(2), Tk(40));

            // ①
            var c = New();
            long sub = 20480, got = 0;
            got += c.Take(sub, b);
            int t39 = c.Take(sub, b + Tk(39));
            got += t39;
            int t50 = c.Take(sub, b + Tk(50));
            got += t50;
            long more = c.TicksUntil(1920, sub, b + Tk(50));
            int t200 = c.Take(sub, b + Tk(200));
            got += t200;
            long tail = c.TicksUntil(1, sub, b + Tk(200));
            Row("① 设备停回调", "B+39 放回 0 B / B+50 放回 1920 B / 再要 1920 B 等 10 ms / B+200 累计 20480 B / 再要 1 B 等交设备",
                $"{t39} B / {t50} B / {more * 1000.0 / Stopwatch.Frequency:0.###} ms / {got} B / {(tail == long.MaxValue ? "等交设备" : tail.ToString())}",
                t39 == 0 && t50 == 1920 && more == Tk(10) && got == 20480 && tail == long.MaxValue);

            // ③（接 ①）
            c.Returned(4096, b + Tk(210));
            sub += 4096;
            int t210 = c.Take(sub, b + Tk(210));
            long wait = c.TicksUntil(4096, sub, b + Tk(210));
            long want = (long)Math.Ceiling(146.666_666_67 * Stopwatch.Frequency / 1000 - 1e-6);
            Row("③ 设备恢复后等它追上", $"放回 0 B / 再要 4096 B 等 146.67 ms（{want} 刻）", $"{t210} B / {wait} 刻",
                t210 == 0 && Math.Abs(wait - want) <= 1);

            // ②
            var d = New();
            d.Take(20480, b);
            d.Returned(20480, b);
            d.Take(20480, b + Tk(1));
            int r1000 = d.Take(24576, b + Tk(1000));
            int r1030 = d.Take(24576, b + Tk(1030));
            int r1050 = d.Take(24576, b + Tk(1050));
            Row("② 空闲后续播不算停回调", "B+1000 放回 0 B / B+1030 放回 0 B / B+1050 放回 1920 B", $"{r1000} B / {r1030} B / {r1050} B",
                r1000 == 0 && r1030 == 0 && r1050 == 1920);

            return bad == 0 ? 0 : 1;
        }
    }
}
