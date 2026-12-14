// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 S2Arm contributors
using Ryujinx.Audio.Integration;
using Ryujinx.Audio.Renderer.Common;
using Ryujinx.Audio.Renderer.Parameter;
using Ryujinx.Audio.Renderer.Parameter.Effect;
using Ryujinx.Audio.Renderer.Parameter.Performance;
using Ryujinx.Audio.Renderer.Server;
using Ryujinx.Audio.Renderer.Server.Types;
using Ryujinx.Memory;
using System;
using System.Buffers;
using System.Collections.Generic;
using Ryujinx.Memory.Range;
using System.Runtime.InteropServices;

namespace S2A.Services.Tests
{
    // 影子更新（锁1 快照 + 锁外解析 + 锁2a 落账）在每个音频渲染器修订下都跑得通（D-2BR5：老修订 live 的邻接矩阵没初始化，快照空引用）。
    //   做法：REV1..REV16 每个修订 × 4 种配置（子混音 0 / 2 × 效果 0 / 2；声部 24、汇 1、分路 0），真建 AudioRenderSystem（Initialize 用真实
    //   AudioRendererConfiguration 与工作缓冲），连发两次最小合法 Update（各段按本渲染器的数目填零参数，同 Program.cs 服务层用例的造法）。
    //   期望手算：每个组合两次 Update 都返回 0、不抛（16 × 4 = 64 组）。修前（release/v0.6.12 原头）老修订组合在快照里抛空引用
    static unsafe class AudioRendererRevisionsShadowTest
    {
        sealed class Ev : IWritableEvent { public void Signal() { } public void Clear() { } }

        sealed class Mem : IVirtualMemoryManager   // 零参数的输入不碰客体内存
        {
            public bool UsesPrivateAllocations => false;
            public ReadOnlySpan<byte> GetSpan(ulong va, int size, bool tracked = false) => throw new NotSupportedException();
            public void Map(ulong va, ulong pa, ulong size, MemoryMapFlags flags) => throw new NotSupportedException();
            public void MapForeign(ulong va, nuint hostPointer, ulong size) => throw new NotSupportedException();
            public void Unmap(ulong va, ulong size) => throw new NotSupportedException();
            public T Read<T>(ulong va) where T : unmanaged => throw new NotSupportedException();
            public void Read(ulong va, Span<byte> data) => throw new NotSupportedException();
            public bool TryReadUnsafe(ulong va, int length, out Span<byte> data) => throw new NotSupportedException();
            public void Write<T>(ulong va, T value) where T : unmanaged => throw new NotSupportedException();
            public void Write(ulong va, ReadOnlySpan<byte> data) => throw new NotSupportedException();
            public bool WriteWithRedundancyCheck(ulong va, ReadOnlySpan<byte> data) => throw new NotSupportedException();
            public ReadOnlySequence<byte> GetReadOnlySequence(ulong va, int size, bool tracked = false) => throw new NotSupportedException();
            public WritableRegion GetWritableRegion(ulong va, int size, bool tracked = false) => throw new NotSupportedException();
            public ref T GetRef<T>(ulong va) where T : unmanaged => throw new NotSupportedException();
            public IEnumerable<HostMemoryRange> GetHostRegions(ulong va, ulong size) => throw new NotSupportedException();
            public IEnumerable<MemoryRange> GetPhysicalRegions(ulong va, ulong size) => throw new NotSupportedException();
            public bool IsMapped(ulong va) => throw new NotSupportedException();
            public bool IsRangeMapped(ulong va, ulong size) => throw new NotSupportedException();
            public void SignalMemoryTracking(ulong va, ulong size, bool write, bool precise = false, int? exemptId = null) => throw new NotSupportedException();
            public void Reprotect(ulong va, ulong size, MemoryPermission protection) => throw new NotSupportedException();
            public void TrackingReprotect(ulong va, ulong size, MemoryPermission protection, bool guest) => throw new NotSupportedException();
        }

        static uint SizeOf<T>() where T : unmanaged => (uint)sizeof(T);

        static byte[] Input(int revision, AudioRendererConfiguration cfg, bool newEffects)
        {
            var bi = new BehaviourInfo(); bi.SetUserRevision(revision);
            uint mixes = cfg.SubMixBufferCount + 1;
            uint voice = bi.IsBiquadFilterParameterFloatSupported() ? SizeOf<VoiceInParameter2>() : SizeOf<VoiceInParameter1>();
            uint effect = bi.IsEffectInfoVersion2Supported() ? SizeOf<EffectInParameterVersion2>() : SizeOf<EffectInParameterVersion1>();
            var h = new UpdateDataHeader
            {
                Revision = revision,
                BehaviourSize = SizeOf<BehaviourParameter>(),
                MemoryPoolsSize = (cfg.EffectCount + cfg.VoiceCount * 4) * SizeOf<MemoryPoolInParameter>(),
                VoiceResourcesSize = cfg.VoiceCount * SizeOf<VoiceChannelResourceInParameter>(),
                VoicesSize = cfg.VoiceCount * voice,
                EffectsSize = cfg.EffectCount * effect,
                MixesSize = bi.IsMixInParameterDirtyOnlyUpdateSupported() ? SizeOf<MixInParameterDirtyOnlyUpdate>() : mixes * SizeOf<MixParameter>(),
                SinksSize = cfg.SinkCount * SizeOf<SinkInParameter>(),
                PerformanceBufferSize = SizeOf<PerformanceInParameter>(),
            };
            h.TotalSize = SizeOf<UpdateDataHeader>() + h.BehaviourSize + h.MemoryPoolsSize + h.VoiceResourcesSize + h.VoicesSize + h.EffectsSize + h.MixesSize + h.SinksSize + h.PerformanceBufferSize;
            byte[] b = new byte[h.TotalSize];
            MemoryMarshal.Write(b, in h);
            MemoryMarshal.Write(b.AsSpan(sizeof(UpdateDataHeader)), in revision);   // BehaviourParameter.UserRevision
            if (newEffects && cfg.EffectCount > 0)   // 效果段每条 IsNew 置 1（游戏第一次提交效果的样子；类型 Invalid、不启用）
            {
                int at = (int)(SizeOf<UpdateDataHeader>() + h.BehaviourSize + h.MemoryPoolsSize + h.VoiceResourcesSize + h.VoicesSize);
                for (int i = 0; i < cfg.EffectCount; i++)
                {
                    Span<byte> e = b.AsSpan(at + i * (int)effect, (int)effect);
                    if (bi.IsEffectInfoVersion2Supported()) { var p2 = new EffectInParameterVersion2 { IsNew = true }; MemoryMarshal.Write(e, in p2); }
                    else { var p1 = new EffectInParameterVersion1 { IsNew = true }; MemoryMarshal.Write(e, in p1); }
                }
            }
            return b;
        }

        [SoloTest("--audio-renderer-revisions-shadow")]
        private static int Run()
        {
            int bad = 0, total = 0;
            var manager = new AudioRendererManager(new Ryujinx.Cpu.TickSource(19200000));
            foreach ((uint sub, uint eff, bool fresh) in new[] { (0u, 0u, false), (0u, 2u, false), (2u, 0u, false), (2u, 2u, false), (0u, 2u, true), (2u, 2u, true) })
            {
                for (int n = 1; n <= BehaviourInfo.GetRevisionNumber(BehaviourInfo.ProcessRevision); n++)
                {
                    int revision = BehaviourInfo.BaseRevisionMagic + (n << 24);
                    var cfg = new AudioRendererConfiguration
                    {
                        SampleRate = 48000, SampleCount = 240, MixBufferCount = 24, SubMixBufferCount = sub, VoiceCount = 24, SinkCount = 1, EffectCount = eff,
                        PerformanceMetricFramesCount = 0, VoiceDropEnabled = false, RenderingDevice = AudioRendererRenderingDevice.Dsp,
                        ExecutionMode = AudioRendererExecutionMode.Auto, SplitterCount = 0, SplitterDestinationCount = 0, ExternalContextSize = 0, Revision = revision,
                    };
                    string what = $"REV{n} 子混音 {sub} 效果 {eff}{(fresh ? "（IsNew）" : "")}";
                    total++;
                    try
                    {
                        var ars = new AudioRenderSystem(manager, new Ev());
                        ulong size = AudioRenderSystem.GetWorkBufferSize(ref cfg);
                        byte[] work = GC.AllocateArray<byte>((int)size, pinned: true);
                        ulong addr = (ulong)(nuint)System.Runtime.CompilerServices.Unsafe.AsPointer(ref work[0]);
                        var init = ars.Initialize(ref cfg, 1, work, addr, size, 0, 0, new Mem());
                        if (init != Ryujinx.Audio.ResultCode.Success) { bad++; Console.WriteLine($"✗ {what}：Initialize 结果 {init}（期望 Success）"); continue; }
                        byte[] input = Input(revision, cfg, fresh);
                        var r1 = ars.Update(new byte[0x4000], new byte[0x100], new ReadOnlySequence<byte>(input));
                        var r2 = ars.Update(new byte[0x4000], new byte[0x100], new ReadOnlySequence<byte>(input));
                        bool ok = r1 == Ryujinx.Audio.ResultCode.Success && r2 == Ryujinx.Audio.ResultCode.Success;
                        if (!ok) { bad++; Console.WriteLine($"✗ {what}：两次 Update 结果 {r1} / {r2}（期望 Success / Success）"); }
                        GC.KeepAlive(work);
                    }
                    catch (Exception e)
                    {
                        bad++;
                        Console.WriteLine($"✗ {what}：抛 {e.GetType().Name}（{e.Message.Split('\n')[0]}）@ {e.StackTrace?.Split('\n')[0].Trim()}");
                    }
                }
            }
            Console.WriteLine($"{(bad == 0 ? "✓" : "✗")} 音频渲染器 REV1–REV{BehaviourInfo.GetRevisionNumber(BehaviourInfo.ProcessRevision)} × 6 种配置真建 + 两次最小合法 Update：{total} 组，不通 {bad} 组（期望 0）");
            return bad == 0 ? 0 : 1;
        }
    }
}
