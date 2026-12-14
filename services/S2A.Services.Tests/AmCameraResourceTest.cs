// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 S2Arm contributors
using System;
using System.Text;

namespace S2A.Services.Tests
{
    public static unsafe partial class Program
    {
        // ICommonStateGetter 650 / 651（Switch 2 SDK nn::applet::Begin / EndUsingCameraResource）：sdk 代理两条都只发命令号、不带参数、只看结果码
        //   （0400380020056000 sdk 0x1c8e64 / 0x1c8e70 同走无参组包）。期望不跑实现即可写出：都回 0；未实现时回未知命令 0x1BA0A，游戏 Abort（D-JZE3）
        [SvcCase]
        private static void AmCameraResource()
        {
            Encoding.ASCII.GetBytes("sm:\0").CopyTo(new Span<byte>(_game, 4));
            uint sm = (uint)Svc(0x1F, 0, 0, (ulong)_game).Item2[1];
            Reply goe = Call(sm, Msg.Cmif(1, Name8("appletOE")));
            uint oe = goe.Move.Count == 1 ? goe.Move[0] : 0;
            Msg opx = Msg.Cmif(0, Bytes(0UL)); opx.SendPid = true;
            Reply pr = oe != 0 ? Call(oe, opx) : default;
            uint proxy = pr.Move?.Count == 1 ? pr.Move[0] : 0;
            Reply cr = proxy != 0 ? Call(proxy, Msg.Cmif(0)) : default;
            uint sg = cr.Move?.Count == 1 ? cr.Move[0] : 0;
            uint b650 = sg != 0 ? Call(sg, Msg.Cmif(650)).Result : 0xFFFFFFFF, e651 = sg != 0 ? Call(sg, Msg.Cmif(651)).Result : 0xFFFFFFFF;
            Check("ICommonStateGetter 650 BeginUsingCameraResource / 651 EndUsingCameraResource", "0x0 / 0x0", $"0x{b650:X} / 0x{e651:X}");
        }
    }
}
