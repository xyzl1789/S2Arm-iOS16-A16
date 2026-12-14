using System;
using System.Text;

namespace S2A.Services.Tests
{
    // ro LoadNro 遇到包里没有的 NRO（IRoInterface.cs S2AMapNro）：NroMap 回 1 → 游戏解开的字节交 NroKeep。
    //   安卓现场改写（android/native/nro_rewrite.c）回 3 → ro 服务再调一次 NroMap，装上、LoadNro 成功并回映射地址；
    //   Mac / iOS 存给电脑收回 0（或安卓去掉现场改写那一步）→ 不再映射，LoadNro 照旧 InvalidNro。原生一侧换成计数的假实现，只核服务路径的这段分派
    public static unsafe partial class Program
    {
        private const ulong RoRewriteBase = 0x7_7000_0000;
        private static int s_roRwKeepRc, s_roRwMaps, s_roRwKeeps;
        private static bool s_roRwDone;

        static int RoRwMap(byte* sha256, ulong size, ulong bss, ulong* mapped)
        {
            s_roRwMaps++;
            if (!s_roRwDone) return 1;   // 包里没有（第一次）
            *mapped = RoRewriteBase;
            return 0;
        }

        static int RoRwKeep(byte* sha256, byte* nro, ulong size)
        {
            s_roRwKeeps++;
            if (s_roRwKeepRc == 3) s_roRwDone = true;   // 现场改写好：之后 NroMap 能装
            return s_roRwKeepRc;
        }

        private static (uint Result, ulong Address, int Maps, int Keeps) RoRwLoad(uint ros, ulong nro, int size, int keepRc)
        {
            s_roRwKeepRc = keepRc; s_roRwDone = false; s_roRwMaps = s_roRwKeeps = 0;
            Msg m = Msg.Cmif(0, Bytes(0UL, nro, (ulong)size, 0UL, 0UL)); m.SendPid = true;
            Reply r = Call(ros, m);
            return (r.Result, *(ulong*)r.Data, s_roRwMaps, s_roRwKeeps);
        }

        private const uint RoInvalidNro = (4 << 9) | 22;

        [SoloTest("--ro-rewrite-here", Booted = true)]
        private static void RoRewriteHere()
        {
            Host.Device.System.ServiceTable.WaitServicesReady();
            Encoding.ASCII.GetBytes("sm:\0").CopyTo(new Span<byte>(_game, 4));
            uint sm = (uint)Svc(0x1F, 0, 0, (ulong)_game).Item2[1];
            Msg init = Msg.Cmif(0, Bytes(0L)); init.SendPid = true; Call(sm, init);
            (uint ros, uint ir, uint nr, ulong _, ulong warm) = RoSetup(sm);
            delegate*<byte*, ulong, ulong, ulong*, int> wasMap = Ryujinx.HLE.S2AHooks.NroMap;
            delegate*<byte*, byte*, ulong, int> wasKeep = Ryujinx.HLE.S2AHooks.NroKeep;
            Ryujinx.HLE.S2AHooks.NroMap = &RoRwMap;
            Ryujinx.HLE.S2AHooks.NroKeep = &RoRwKeep;
            try
            {
                // 负对照先跑：NroKeep 回 0（存给电脑收 / 去掉现场改写）→ NroMap 只调 1 次，LoadNro 失败（失败不进已加载表，同一支下面还能再装）
                (uint res0, ulong _, int maps0, int keeps0) = RoRwLoad(ros, warm, RoWarmSz, 0);
                Check("ro LoadNro 包里没有的 NRO、NroKeep 回 0（负对照）：初始化、登记 NRR、结果、NroMap 次数、NroKeep 次数",
                    $"0、0、{RoInvalidNro:x}、1、1", $"{ir}、{nr}、{res0:x}、{maps0}、{keeps0}");
                (uint res3, ulong addr3, int maps3, int keeps3) = RoRwLoad(ros, warm, RoWarmSz, 3);
                Check("ro LoadNro 包里没有的 NRO、NroKeep 回 3（安卓现场改写好）：结果、回的映射地址、NroMap 次数、NroKeep 次数",
                    $"0、{RoRewriteBase:x}、2、1", $"{res3:x}、{addr3:x}、{maps3}、{keeps3}");
            }
            finally
            {
                Ryujinx.HLE.S2AHooks.NroMap = wasMap;
                Ryujinx.HLE.S2AHooks.NroKeep = wasKeep;
            }
        }
    }
}
