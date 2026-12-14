// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 S2Arm contributors
using System;
using System.Text;

namespace S2A.Services.Tests
{
    public static unsafe partial class Program
    {
        // btm:u IBtmUserCore 36 RegisterBleGattDataPath / 37 UnregisterBleGattDataPath：入 PID、BleDataPath（0x18 字节）、AppletResourceUserId（u64），无出参。
        //   期望按协议手写、不跑实现：宿主不接 BLE 外设，两条都回 0；未实现时回未知命令 0x1BA0A，紧接着游戏一条线程等待拿到无效句柄中止整局（D-H4H9）
        [SvcCase]
        private static void BtmGattDataPath()
        {
            Encoding.ASCII.GetBytes("sm:\0").CopyTo(new Span<byte>(_game, 4));
            uint sm = (uint)Svc(0x1F, 0, 0, (ulong)_game).Item2[1];
            Reply gb = Call(sm, Msg.Cmif(1, Name8("btm:u")));
            uint btm = gb.Move.Count == 1 ? gb.Move[0] : 0;
            Reply gc = btm != 0 ? Call(btm, Msg.Cmif(0)) : default;                // GetCore
            uint core = gc.Move?.Count == 1 ? gc.Move[0] : 0;
            byte[] input = new byte[0x20];                                          // BleDataPath 0x18（@0 u8 + 3 填充 + 0x14 UUID）+ ARUID u64
            input[0] = 1; input[4] = 0x10;
            uint Path(uint cmd)
            {
                if (core == 0) return 0xFFFFFFFF;
                Msg m = Msg.Cmif(cmd, input); m.SendPid = true;
                return Call(core, m).Result;
            }
            uint r36 = Path(36), r37 = Path(37);
            Check("btm:u IBtmUserCore 36 RegisterBleGattDataPath / 37 UnregisterBleGattDataPath", "0x0 / 0x0", $"0x{r36:X} / 0x{r37:X}");
            if (core != 0) FakeNative.HandleClose(core);
            if (btm != 0) FakeNative.HandleClose(btm);
            FakeNative.HandleClose(sm);
        }
    }
}
