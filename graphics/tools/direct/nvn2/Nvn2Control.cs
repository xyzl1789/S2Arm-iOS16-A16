// Switch 2（NVN2）着色器控制段的读法，C# 侧共用一份：安卓 / 鸿蒙现编器 S2A.DirectCompiler 用它收 NVN2 程序（Ampere 机器码）。
//   字段与出库链 graphics/tools/direct/dsh/Dsh.cs Nvn2Job 逐项同口径（那份在翻译器指纹 xfp 里，改它 = 冷窗口；下一个冷窗口 Dsh 改调本文件，两边收成一份）；
//   C 侧同一组字段在 graphics/nvn/gfx/nvn/nvn_ctl.h / nvn2.h（宿主、安卓原生层用）。字段来源 translator/ns2_shaders.py。
//   控制段：魔数 0x98761234、+4 版本 0xc9，0xd8 / 0xe0 字节（Switch 1 的 NVN1 是版本 1、≥ 0x760 字节，不会认成 NVN2）。
//   代码区 = 图形阶段 0x80 字节 SPH v4 + 指令（共 +0x38 字节；计算阶段没有 SPH）+ c1 常量段 [+0x40, +0x44)，+0x44 = 代码区长。
using System;

namespace S2A.Direct
{
    internal static class Nvn2Control
    {
        public const int MinBytes = 0xd8;   // 最短的 NVN2 控制段（nvn2.h NVN2_CTL_MIN）

        public static bool Is(byte[] ctl) => ctl != null && ctl.Length >= 0x48 && U(ctl, 0) == 0x98761234u && U(ctl, 4) == 0xc9u;

        /// <summary>指令区字节数（图形阶段含 0x80 字节 SPH）：+0x38。翻译器只吃这一段，c1 常量段在它后面</summary>
        public static uint InstructionBytes(byte[] ctl) => U(ctl, 0x38);

        /// <summary>c1 常量段 [起, 止)，偏移相对代码区起点：+0x40 / +0x44（+0x44 同时是代码区长）</summary>
        public static (uint Start, uint End) C1(byte[] ctl) => (U(ctl, 0x40), U(ctl, 0x44));

        /// <summary>计算阶段的线程组 +0x58 / +0x5c / +0x60、共享内存字节 +0x64（ns2_shaders.py compute_facts）</summary>
        public static (uint X, uint Y, uint Z, uint Shared) Compute(byte[] ctl) => (U(ctl, 0x58), U(ctl, 0x5c), U(ctl, 0x60), U(ctl, 0x64));

        /// <summary>计算阶段 c[0] 里驱动常量的排法（翻译器 IGpuAccessor.QueryAmpereComputeC0Layout，InstEmitAmpere.cs 按它映射）：
        ///   uniform / storage / 纹理项数 +0xb1..+0xb3、c[0] 大小 +0xba（u16）、推常量块 0 字节 +0xa9 × 4、分离纹理 / 分离采样器项数 +0xb4 / +0xb5、推常量块 1 字节 +0xaa × 4。
        ///   控制段不足 0xbc 字节读不到 +0xba，回 null（调用方报缺事实，不猜）</summary>
        public static int[] ComputeC0Layout(byte[] ctl) => ctl.Length < 0xbc ? null :
            new int[] { ctl[0xb1], ctl[0xb2], ctl[0xb3], BitConverter.ToUInt16(ctl, 0xba), ctl[0xa9] * 4, ctl[0xb4], ctl[0xb5], ctl[0xaa] * 4 };

        /// <summary>阶段字节 +0x56（0 顶点 1 片元 2 几何 3 外壳 4 域 5 计算 6 任务 7 网格）</summary>
        public static int Stage(byte[] ctl) => ctl.Length > 0x56 ? ctl[0x56] : -1;

        private static uint U(byte[] b, int at) => BitConverter.ToUInt32(b, at);
    }
}
