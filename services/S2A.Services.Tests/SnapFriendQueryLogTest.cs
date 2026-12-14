// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 S2Arm contributors
using System;
using System.Collections.Generic;

namespace S2A.Services.Tests
{
    public static partial class Program
    {
        // 即时存档请求日志：好友服务（FriendService）的纯查询不进日志，避免联机高频轮询撑大请求日志并触发句柄检查（实测 01000BF0152FA000 几分钟内调用数千次 CheckFriendListAvailability）。
        //   ① 高频调 CheckFriendListAvailability（10120）7200 次（子对象会话与域对象两类名字）→ 进日志 0 条；
        //   ② 7 个纯查询（10100 10101 10120 10400 10420 20100 20101）各 1 次 → 0 条；
        //   ③ 建句柄 / 改状态命令（0 1 10600 10601 10700）各 1 次 → 5 条；
        //   ④ 负对照：规则关掉，① 的 7200 次全进日志
        [SoloTest("--snap-friend-query-log")]
        private static int SnapFriendQueryLog()
        {
            const string SubObj = "子对象 FriendService", DomainObj = "friend:u→FriendService";
            int Logged(string n, IEnumerable<long> cmds) { int k = 0; foreach (long c in cmds) if (!SnapLog.Drop(n, c)) k++; return k; }
            IEnumerable<long> PollAvail(int n) { for (int i = 0; i < n; i++) yield return 10120; }
            long[] queries = { 10100, 10101, 10120, 10400, 10420, 20100, 20101 }, keep = { 0, 1, 10600, 10601, 10700 };
            const int Polls = 3600;
            int got = Logged(SubObj, PollAvail(Polls)) + Logged(DomainObj, PollAvail(Polls));
            var rows = new List<(string N, string E, string A)>
            {
                ("① 轮询 CheckFriendListAvailability（10120）7200 次，进日志条数", "0", got.ToString()),
                ("② 7 个纯查询各 1 次，进日志条数", "0", Logged(SubObj, queries).ToString()),
                ("③ 建句柄 / 改状态 5 个命令各 1 次，进日志条数", "5", Logged(SubObj, keep).ToString()),
            };
            SnapLog.FriendQueryRulesOn = false;
            try
            {
                int neg = Logged(SubObj, PollAvail(Polls)) + Logged(DomainObj, PollAvail(Polls));
                rows.Add(("④ 负对照：规则关掉，① 的 7200 次进日志条数", (Polls * 2).ToString(), neg.ToString()));
            }
            finally { SnapLog.FriendQueryRulesOn = true; }
            int failures = 0;
            foreach ((string n, string ex, string a) in rows) { bool ok = ex == a; if (!ok) failures++; Console.WriteLine($"{(ok ? "✓" : "✗")} {n}：{ex} → {a}"); }
            return failures == 0 ? 0 : 1;
        }
    }
}
