// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 S2Arm contributors
using System;
using Ryujinx.Graphics.Nvdec.Apple;   // 平台例外：本用例只验苹果 VideoToolbox 解码器按驱动参考表定参考帧数（platform/apple/cs/video，#2605）；服务层单测只在 macOS 上跑

namespace S2A.Services.Tests
{
    // #2605：重建 SPS 的 max_num_ref_frames 必须恰好等于真实值（片段真值 4：写 3 / 5 / 16 分别错 212 / 188 / 221 帧，共 249）。
    //   期望（手写，按滑窗语义）：IDR 帧不下结论；参考数超过当前值 → 16；上一帧是参考帧、这一帧参考数没涨 → 到顶，取最大值；
    //   参考表全空 → 一直不下结论（沿用 slice 估计）；非参考帧后参考数不涨不算到顶；到顶后参考数又超过当前值 → 重回 16
    public static partial class Program
    {
        private static int[] DpbRun(int start, (uint dpb, bool reference)[] frames)
        {
            var p = default(VideoToolboxH264Decoder.DpbProbe);   // 平台例外：同上（#2605）
            int current = start;
            var got = new int[frames.Length];

            for (int i = 0; i < frames.Length; i++)
            {
                got[i] = VideoToolboxH264Decoder.DpbStep(ref p, frames[i].dpb, frames[i].reference, current);   // 平台例外：同上（#2605）

                if (got[i] != 0)
                {
                    current = got[i];
                }
            }

            return got;
        }

        private static string Seq(int[] v) => string.Join(",", v);

        [SvcCase]
        private static void VtDpbRefFramesFromDriverTable()
        {
            // 真值 4、slice 估计 3：第 4 个 P（参考数 4）超过 3 → 16；下一帧参考数仍 4 → 到顶定 4；之后不变
            Check("真值 4、起始估计 3：IDR,1,2,3,4,4,4 → 0,0,0,0,16,4,0", "0,0,0,0,16,4,0",
                Seq(DpbRun(3, new[] { (0u, true), (1u, true), (2u, true), (3u, true), (4u, true), (4u, true), (4u, true) })));
            // 驱动没填参考表：一直不下结论
            Check("参考表全空：0,0,0,0 → 不下结论", "0,0,0,0",
                Seq(DpbRun(3, new[] { (0u, true), (0u, true), (0u, true), (0u, true) })));
            // 上一帧不是参考帧，参考数不涨不算到顶；参考帧后不涨才到顶
            Check("非参考帧后不涨不算到顶：当前 16，1,2(非参考),2,2 → 0,0,0,0,2", "0,0,0,0,2",
                Seq(DpbRun(16, new[] { (0u, true), (1u, true), (2u, false), (2u, true), (2u, true) })));
            // 到顶定 2 后参考数涨到 3（先前被自适应标记提前淘汰造成的低估）：重回 16 再到顶定 3
            Check("低估后重回 16：当前 16，1,2,2,3,3 → 0,0,0,2,16,3", "0,0,0,2,16,3",
                Seq(DpbRun(16, new[] { (0u, true), (1u, true), (2u, true), (2u, true), (3u, true), (3u, true) })));
            // 真值 1（每帧只留一张参考）：起始 3，第 2 帧参考数仍 1 → 定 1
            Check("真值 1、起始 3：IDR,1,1 → 0,0,1", "0,0,1",
                Seq(DpbRun(3, new[] { (0u, true), (1u, true), (1u, true) })));

            Check("slice nal_ref_idc=2（0x41）：参考帧", true, VideoToolboxH264Decoder.IsReference(new byte[] { 0, 0, 1, 0x41, 0x9a }));   // 平台例外：同上（#2605）
            Check("slice nal_ref_idc=0（0x01）：非参考帧", false, VideoToolboxH264Decoder.IsReference(new byte[] { 0, 0, 1, 0x01, 0x9e }));   // 平台例外：同上（#2605）
            Check("IDR（0x65）：参考帧", true, VideoToolboxH264Decoder.IsReference(new byte[] { 0, 0, 1, 0x65, 0x88 }));   // 平台例外：同上（#2605）
            Check("前置 SPS（0x67，ref_idc 3）不算，按后面的非参考 slice：非参考帧", false,
                VideoToolboxH264Decoder.IsReference(new byte[] { 0, 0, 1, 0x67, 0x42, 0, 0, 1, 0x01, 0x9e }));   // 平台例外：同上（#2605）
        }
    }
}
