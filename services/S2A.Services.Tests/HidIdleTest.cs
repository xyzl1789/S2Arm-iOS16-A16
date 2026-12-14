// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 S2Arm contributors
using System;

namespace S2A.Services.Tests
{
    // S2A.HID 静默降频（200 Hz → 60 Hz）与事件即时唤醒单测：
    //   期望值手算：活跃与 < 500 ms 静默保持 5000 µs（200 Hz）；满 500 ms 对齐 nextHeartbeat 切入 16000 µs（60 Hz）；
    //   任意新活动 0 ms 立即切回 5000 µs；连续静默 1 s 唤醒次数从 200 次降至 62–63 次。纯逻辑，不 boot 真机。
    public static partial class Program
    {
        [SoloTest("--hid-idle")]
        private static int HidIdle()
        {
            int bad = 0;
            void Row(string what, string expect, string actual)
            {
                bool ok = expect == actual; if (!ok) bad++;
                Console.WriteLine($"{(ok ? "✓" : "✗")} HID 静默降频 {what}：{expect} → {actual}");
            }

            Row("静默周期等于 16 ms 心跳", "16000", InputPump.HidIdleSamplePeriodUs.ToString());
            Row("静默阈值等于 500 ms", "500000", InputPump.HidIdleThresholdUs.ToString());

            ulong lastAct = 0;
            bool wasIdle = false;
            ulong next = 0;

            // 首轮（lastActivityUs == 0）：即使无按键也按 200 Hz 起算，记录首轮活动时刻
            next = InputPump.NextAdaptiveSample(next, 116_000, 100_000, active: false, motionActive: false, ref lastAct, ref wasIdle);
            Row("首轮按 200 Hz 起算", "105000 / False / 100000", $"{next} / {wasIdle} / {lastAct}");

            // 静默 499_999 µs（未满 500 ms 阈值）：仍保持 200 Hz（5 ms）
            next = InputPump.NextAdaptiveSample(595_000, 608_000, 599_999, active: false, motionActive: false, ref lastAct, ref wasIdle);
            Row("静默 499.999 ms 仍保持 200 Hz", "600000 / False", $"{next} / {wasIdle}");

            // 静默正好满 500 ms：切入 60 Hz，格点与 nextHeartbeat（608_000）同相防拍频
            next = InputPump.NextAdaptiveSample(next, 608_000, 600_000, active: false, motionActive: false, ref lastAct, ref wasIdle);
            Row("静默满 500 ms 对齐心跳切入 60 Hz", "608000 / True", $"{next} / {wasIdle}");

            // 静默稳态下一拍：按 16 ms 推进
            next = InputPump.NextAdaptiveSample(next, 624_000, 608_000, active: false, motionActive: false, ref lastAct, ref wasIdle);
            Row("静默稳态按 16 ms 推进", "624000 / True", $"{next} / {wasIdle}");

            // 静默稳态晚醒 1.5 ms：不漂移，落在心跳相位的下一个 16 ms 格点
            next = InputPump.NextAdaptiveSample(next, 640_000, 625_500, active: false, motionActive: false, ref lastAct, ref wasIdle);
            Row("静默晚醒不漂移原心跳格点", "640000 / True", $"{next} / {wasIdle}");

            // 任意新活动到来（629_000）：0 ms 立即切回 200 Hz，从当前时刻起算 +5 ms
            next = InputPump.NextAdaptiveSample(next, 640_000, 629_000, active: true, motionActive: false, ref lastAct, ref wasIdle);
            Row("新活动即时切回 200 Hz", "634000 / False / 629000", $"{next} / {wasIdle} / {lastAct}");

            // 连续静默 1 s 模拟：先在 t=2_000_000 处于稳态静默，推进到 t=3_000_000 统计唤醒次数（期望 62 次，远低于 200 次）
            ulong simLast = 1_000_000, simNow = 2_000_000, simHb = 2_016_000, simNext = 2_000_000;
            bool simIdle = false;
            int wakes = 0;
            while (simNow < 3_000_000)
            {
                simNext = InputPump.NextAdaptiveSample(simNext, simHb, simNow, active: false, motionActive: false, ref simLast, ref simIdle);
                if (simNext > 3_000_000) break;
                wakes++;
                simNow = simNext;
                if (simNow >= simHb) simHb += 16_000;
            }
            Row("连续静默 1 秒唤醒次数（60 Hz）", "62", wakes.ToString());

            // 六轴 / Npad IMU 在用 + 无按键/摇杆：静默满 500 ms 仍保持 200 Hz（5000 µs），不降频以免单笔 5 ms DeltaTime 积分缩水
            ulong motionLast = 100_000;
            bool motionIdle = false;
            ulong motionNext = InputPump.NextAdaptiveSample(600_000, 608_000, 600_000, active: false, motionActive: true, ref motionLast, ref motionIdle);
            Row("六轴在用+无按键/摇杆静默满 500 ms 仍为 5000 µs", "5000 / False", $"{motionNext - 600_000} / {motionIdle}");

            // 已处于 60 Hz 静默时六轴开启：立即切回 200 Hz（5000 µs）
            ulong wakeMotionLast = 100_000;
            bool wakeMotionIdle = true;
            ulong wakeMotionNext = InputPump.NextAdaptiveSample(624_000, 624_000, 610_000, active: false, motionActive: true, ref wakeMotionLast, ref wakeMotionIdle);
            Row("60 Hz 静默中六轴开启即时切回 200 Hz", "5000 / False / 610000", $"{wakeMotionNext - 610_000} / {wakeMotionIdle} / {wakeMotionLast}");

            Console.WriteLine($"{(bad == 0 ? "🟢" : "🔴")} HID 静默降频单测：11 项，不符 {bad}");
            return bad == 0 ? 0 : 1;
        }
    }
}
