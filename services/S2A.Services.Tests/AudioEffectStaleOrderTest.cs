// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 S2Arm contributors
using Ryujinx.Audio;
using Ryujinx.Audio.Renderer.Common;
using Ryujinx.Audio.Renderer.Server;
using Ryujinx.Audio.Renderer.Server.Effect;
using Ryujinx.Audio.Renderer.Server.Mix;
using System;
using System.Reflection;
using System.Runtime.CompilerServices;

namespace S2A.Services.Tests
{
    // 混音的效果处理顺序表留着失效的槽（D-82F6 / D-NN9N：0.6.11 上起局 / 局内 SIGABRT「Unsupported effect type Invalid」）。
    //   顺序表只在本混音更新时重建（MixInfo.Update）；同一帧里游戏把效果撤掉（槽回到 Invalid）或改挂别的混音、本混音没更新，表里还是旧槽号。
    //   CommandGenerator.GenerateEffects 碰到这种槽应跳过、不出指令、不抛。期望手算（2 个效果槽、本混音号 0）：
    //   ① 顺序表 [0, -1]，槽 0 是 Invalid（撤掉后的默认对象）→ 不抛；修前落 GenerateEffect 的 default 抛 NotImplementedException
    //   ② 顺序表 [1, -1]，槽 1 是启用的 BufferMix（一路非零音量）、挂在混音 5 → 不属于本混音，跳过：不抛（生成器没有指令缓冲，真去生成会空引用；修前空引用）
    //   ③ 负对照：顺序表 [1, -1]，同一槽改挂本混音 0 → 真去生成（证明 ②的不抛来自跳过，而不是这条路走不到）：抛（空引用，期望如此）
    static class AudioEffectStaleOrderTest
    {
        static readonly MethodInfo GenerateEffects = typeof(CommandGenerator).GetMethod("GenerateEffects", BindingFlags.NonPublic | BindingFlags.Instance)!;

        // 只给 GenerateEffects 用到的效果上下文；跳过的路径不碰指令缓冲 / 性能统计 / 渲染器上下文
        static CommandGenerator Generator(EffectContext effects)
        {
            var gen = (CommandGenerator)RuntimeHelpers.GetUninitializedObject(typeof(CommandGenerator));
            typeof(CommandGenerator).GetField("_effectContext", BindingFlags.NonPublic | BindingFlags.Instance)!.SetValue(gen, effects);
            return gen;
        }

        static Exception Run(CommandGenerator gen, int[] order)
        {
            var behaviour = new BehaviourInfo();
            int[] pinned = GC.AllocateArray<int>(order.Length, pinned: true);
            var mix = new MixInfo(pinned.AsMemory(), ref behaviour) { MixId = 0 };
            order.AsSpan().CopyTo(mix.EffectProcessingOrderArray);
            try { GenerateEffects.Invoke(gen, [mix]); return null; }
            catch (TargetInvocationException e) { return e.InnerException; }
        }

        [SoloTest("--audio-effect-stale-order")]
        private static int Run()
        {
            int bad = 0;
            void Check(bool ok, string what) { if (!ok) bad++; Console.WriteLine($"{(ok ? "✓" : "✗")} {what}"); }

            var effects = new EffectContext();
            effects.Initialize(2, 2);
            CommandGenerator gen = Generator(effects);

            Exception e1 = Run(gen, [0, Constants.InvalidProcessingOrder]);
            Check(e1 == null, $"① 顺序表指向 Invalid 槽 → 跳过、不抛（实得 {e1?.GetType().Name ?? "不抛"}；修前 NotImplementedException）");

            var mixer = new BufferMixEffect { Type = EffectType.BufferMix, MixId = 5, IsEnabled = true };
            mixer.Parameter.MixesCount = 1; mixer.Parameter.Volumes.AsSpan()[0] = 1f;   // 启用、一路非零音量：真生成会往指令缓冲写混音指令（本测没有指令缓冲 → 空引用）
            effects.GetEffect(1) = mixer;
            Exception e2 = Run(gen, [1, Constants.InvalidProcessingOrder]);
            Check(e2 == null, $"② 顺序表指向挂在别的混音（5）的槽 → 跳过、不抛（实得 {e2?.GetType().Name ?? "不抛"}）");

            mixer.MixId = 0;
            Exception e3 = Run(gen, [1, Constants.InvalidProcessingOrder]);
            Check(e3 != null, $"③ 负对照：同一槽改挂本混音 → 真去生成（没有指令缓冲，期望抛；实得 {e3?.GetType().Name ?? "不抛"}）");

            return bad == 0 ? 0 : 1;
        }
    }
}
