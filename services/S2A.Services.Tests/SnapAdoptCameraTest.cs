// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 S2Arm contributors
using System;
using System.Collections.Generic;
using System.Reflection;
using System.Runtime.CompilerServices;

namespace S2A.Services.Tests
{
    // #2476 D-RZAW：摄像头会话是原生层直接建的（CameraNoDevice.Open，不经服务请求），即时存档请求日志里没有建它的那条；恢复重放发给它的请求时
    //   服务层会话表里没有它（回 0xE401、少建事件句柄、句柄核对不过、恢复中途失败）。Dispatcher.SnapAdoptCamera 按原 cookie 补一个同样的会话（不建原生句柄）。
    // 期望值按规则手写：① 表空、cookie 5 → 成功，第 5 格是摄像头会话  ② 第 5 格已被别的会话占 → 失败，原会话不动、表里不多出会话
    //   ③ 调用前后这条请求自己的强制 cookie 队列（SnapForceCookies）原样保留  ④ 补出来的会话按「没插摄像头」答命令 3（打开设备）= 成功
    static unsafe class SnapAdoptCameraTest
    {
        sealed class Other : SessionTarget { public override string Name => "other"; public override uint Process(Dispatcher d, byte* m, int n) => 0; }
        static Dispatcher NewDispatcher()
        {
            var d = (Dispatcher)RuntimeHelpers.GetUninitializedObject(typeof(Dispatcher));
            var bf = BindingFlags.NonPublic | BindingFlags.Instance;
            typeof(Dispatcher).GetField("_sessions", bf)!.SetValue(d, new SessionTarget[8]);
            typeof(Dispatcher).GetField("_sessionLock", bf)!.SetValue(d, new object());
            return d;
        }
        static int Count(Dispatcher d) { int n = 0; for (ulong c = 1; c <= 16; c++) if (d.GetSession(c) != null) n++; return n; }

        [SoloTest("--snap-adopt-camera")]
        public static int Run()
        {
            var rows = new List<(string N, string E, string A)>();
            var d = NewDispatcher();
            bool ok1 = d.SnapAdoptCamera(5);
            rows.Add(("① 表空、cookie 5：补建结果 / 第 5 格 / 会话数", "成功 / camera(gsv) / 1", $"{(ok1 ? "成功" : "失败")} / {d.GetSession(5)?.Name ?? "空"} / {Count(d)}"));

            var d2 = NewDispatcher(); d2.SnapForceCookies = new Queue<ulong>(new ulong[] { 5 }); d2.AddSession(new Other()); d2.SnapForceCookies = null;
            bool ok2 = d2.SnapAdoptCamera(5);
            rows.Add(("② 第 5 格已被占：补建结果 / 第 5 格 / 会话数", "失败 / other / 1", $"{(ok2 ? "成功" : "失败")} / {d2.GetSession(5)?.Name ?? "空"} / {Count(d2)}"));

            var d3 = NewDispatcher(); var q = new Queue<ulong>(new ulong[] { 7, 9 }); d3.SnapForceCookies = q;
            d3.SnapAdoptCamera(3);
            rows.Add(("③ 这条请求自己的强制 cookie 队列：同一对象 / 剩余", "是 / 7,9", $"{(ReferenceEquals(d3.SnapForceCookies, q) ? "是" : "否")} / {string.Join(",", q)}"));

            byte* buffer = stackalloc byte[0x100];
            Msg.Cmif(3).Write(buffer);
            uint kr = d.GetSession(5)!.Process(d, buffer, 0x100);
            Reply r = Reply.Parse(buffer);
            rows.Add(("④ 补出来的会话答命令 3（打开设备）：内核 / 结果", "0x0 / 0x0", $"0x{kr:x} / 0x{r.Result:x}"));

            int failures = 0;
            foreach (var (n, e, a) in rows) { bool same = e == a; if (!same) failures++; Console.WriteLine($"{(same ? "✓" : "✗")} {n}：期望 {e} → 实际 {a}"); }
            Console.WriteLine($"{(failures == 0 ? "✓" : "✗")} --snap-adopt-camera：{rows.Count} 项，{failures} 项不符");
            return failures == 0 ? 0 : 1;
        }
    }
}
