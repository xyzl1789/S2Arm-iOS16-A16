// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 S2Arm contributors
using Ryujinx.Audio.Backends.Apple;   // 平台例外：苹果音频后端单测（真 AudioQueue），只在 macOS 跑
using Ryujinx.Audio.Backends.Common;
using Ryujinx.Audio.Common;
using Ryujinx.Audio.Integration;
using System;
using System.Diagnostics;
using System.Threading;

namespace S2A.Services.Tests
{
    // 看门狗（S2A.AudioHeal，全进程一条）不读游戏内存，也不无限等读游戏内存的线程（11-30 门禁满载偶发：卡死隔离 ②「被闸住的线程 = S2A.AudioHeal」、
    //   ③ 关会话 3 秒没返回）。不靠负载：钩子让设备在开播后第 1 秒悄悄停播，150 ms 后看门狗进无设备播放，正好去补交缓冲。
    //   期望手算（上闸在钩子之前，第 1 秒之前排的 1.6 秒已读满，之后要读的都读不动）：
    // ① 看门狗没被闸住：被闸住的线程只能是 S2A.AudioPace（或没人被闸住）
    // ② 闸着时关会话 3 秒内返回
    // ③ ④ 开播（Start）也不在持会话锁的游戏线程上读游戏内存：被闸住的只能是 S2A.AudioPace，关会话 3 秒内返回
    static class AppleAudioHealGuestStallTest
    {
        private sealed class StallReader : HardwareDeviceSessionOutputBase
        {
            public volatile bool Armed;
            public readonly ManualResetEventSlim Blocked = new(false), Release = new(false);
            public string BlockedThread;

            public StallReader() : base(null, SampleFormat.PcmInt16, 48000, 2) { }

            public override void ReadSamples(AudioBuffer buffer, ulong offset, Span<byte> destination)
            {
                if (Armed)
                {
                    BlockedThread ??= Thread.CurrentThread.Name ?? $"（无名线程 {Environment.CurrentManagedThreadId}）";
                    Blocked.Set();
                    Release.Wait();
                }

                destination.Clear();
            }

            public override void Dispose() { }
            public override void PrepareToClose() { }
            public override void QueueBuffer(AudioBuffer buffer) => throw new NotSupportedException();
            public override void SetVolume(float volume) { }
            public override float GetVolume() => 1f;
            public override void Start() { }
            public override void Stop() { }
            public override ulong GetPlayedSampleCount() => 0;
            public override bool WasBufferFullyConsumed(AudioBuffer buffer) => false;
        }

        // 先排数、上闸、再开播：开播要读的第一块就读不动
        private static void StartStalled(AppleHardwareDeviceDriver driver, Action<string, string, string, bool> row)   // 平台例外：苹果音频后端单测
        {
            var reader = new StallReader();
            IHardwareDeviceSession session = driver.OpenDeviceSession(IHardwareDeviceDriver.Direction.Output, null, SampleFormat.PcmInt16, 48000, 2);
            const ulong Bytes = 4800 * 4;   // 100 ms
            for (int i = 0; i < 10; i++)
            {
                var b = new AudioBuffer { DataPointer = 0x100000UL + (ulong)i * Bytes, DataSize = Bytes, BufferTag = (ulong)i, SampleReader = reader };
                session.RegisterBuffer(b);
                session.QueueBuffer(b);
            }

            reader.Armed = true;
            var starter = new Thread(session.Start) { IsBackground = true, Name = "游戏线程" };
            starter.Start();
            bool blocked = reader.Blocked.Wait(3000);
            row("③ 开播时被闸住的线程", "S2A.AudioPace", blocked ? reader.BlockedThread : "没有（用例没走到读内存）", blocked && reader.BlockedThread == "S2A.AudioPace");
            var closer = new Thread(session.Dispose) { IsBackground = true };
            var sw = Stopwatch.StartNew();
            closer.Start();
            bool closed = closer.Join(3000);
            row("④ 开播卡在读内存时关会话", "3 秒内返回", closed ? $"{sw.ElapsedMilliseconds} ms" : "3 秒没返回", closed);
            reader.Release.Set();
        }

        [SoloTest("--apple-audio-heal-guest-stall")]
        private static int Check()
        {
            if (!AppleHardwareDeviceDriver.IsSupported) { Console.WriteLine("✗ 本机没有可用的苹果音频后端"); return 1; }   // 平台例外：只在 macOS 跑

            Environment.SetEnvironmentVariable("S2A_AUDIO_TEST_STALL_AT", "1");
            int bad = 0;
            void Row(string name, string expect, string actual, bool ok) { bad += ok ? 0 : 1; Console.WriteLine($"{(ok ? "✓" : "✗")} 苹果音频看门狗不读游戏内存 {name}：{expect} → {actual}"); }

            var reader = new StallReader();
            var driver = new AppleHardwareDeviceDriver();   // 平台例外：苹果音频后端单测
            IHardwareDeviceSession session = driver.OpenDeviceSession(IHardwareDeviceDriver.Direction.Output, null, SampleFormat.PcmInt16, 48000, 2);
            session.Start();
            const ulong Bytes = 4800 * 4;   // 100 ms
            for (int i = 0; i < 40; i++)
            {
                var b = new AudioBuffer { DataPointer = 0x100000UL + (ulong)i * Bytes, DataSize = Bytes, BufferTag = (ulong)i, SampleReader = reader };
                session.RegisterBuffer(b);
                session.QueueBuffer(b);
            }

            reader.Armed = true;
            Thread.Sleep(3000);   // 钩子第 1 秒停播 + 看门狗 150 ms 判停（满载晚到也够）
            string who = reader.BlockedThread;
            Row("① 被闸住的线程", "S2A.AudioPace 或没有", who ?? "没有", who == null || who == "S2A.AudioPace");
            bool done = false;
            var closer = new Thread(() => { session.Dispose(); done = true; }) { IsBackground = true };
            var sw = Stopwatch.StartNew();
            closer.Start();
            bool closed = closer.Join(3000);
            Row("② 闸着时关会话", "3 秒内返回", closed && done ? $"{sw.ElapsedMilliseconds} ms" : "3 秒没返回", closed);
            reader.Release.Set();
            StartStalled(driver, Row);
            return bad == 0 ? 0 : 1;
        }
    }
}
