using System;
using System.Collections.Generic;

namespace S2A.Services.Tests
{
    public static partial class Program
    {
        // 即时存档请求日志：音频渲染器的纯查询（取采样率 0 / 每帧采样数 1 / 混音缓冲数 2 / 状态 3 / 渲染时限 9）不进日志
        //   （D-3SJ2：一款策略 RPG 每帧查 0 / 1，7530 秒 340 万条、1024 MB，托管堆到 2 GB 上限中止）。期望按剧本手算：
        //   ① 每帧查 0、1，60 帧 × 28 分钟 = 100800 帧 → 0 条；② 每帧查 2、3、9 同样 100800 帧 → 0 条；
        //   ③ 开始 5 / 停止 6 / 取系统事件 7 / 设渲染时限 8 各 1 次 → 4 条；④ 管理器开渲染器（AudioRendererManager 0）1 次 → 1 条（管理器不按渲染器规则丢）
        [SoloTest("--snap-audren-query-log")]
        private static int SnapAudioRendererQueryLog()
        {
            const string R = "Ryujinx.Horizon.Sdk.Audio.Detail.AudioRenderer", M = "Ryujinx.Horizon.Sdk.Audio.Detail.AudioRendererManager";
            int Logged(string n, IEnumerable<long> cmds) { int k = 0; foreach (long c in cmds) if (!SnapLog.Drop(n, c)) k++; return k; }
            IEnumerable<long> PerFrame(int frames, params long[] cs) { for (int i = 0; i < frames; i++) foreach (long c in cs) yield return c; }
            const int Frames = 60 * 60 * 28;
            var rows = new List<(string N, string E, string A)>
            {
                ("① 每帧取采样率（0）/ 采样数（1）、100800 帧，进日志条数", "0", Logged(R, PerFrame(Frames, 0, 1)).ToString()),
                ("② 每帧取混音缓冲数（2）/ 状态（3）/ 渲染时限（9）、100800 帧，进日志条数", "0", Logged(R, PerFrame(Frames, 2, 3, 9)).ToString()),
                ("③ 开始 / 停止 / 取系统事件 / 设渲染时限（5 / 6 / 7 / 8）各 1 次，进日志条数", "4", Logged(R, new long[] { 5, 6, 7, 8 }).ToString()),
                ("④ 管理器开渲染器（AudioRendererManager 0）1 次，进日志条数", "1", Logged(M, new long[] { 0 }).ToString()),
            };
            int failures = 0;
            foreach ((string n, string ex, string a) in rows) { bool ok = ex == a; if (!ok) failures++; Console.WriteLine($"{(ok ? "✓" : "✗")} {n}：{ex} → {a}"); }
            return failures == 0 ? 0 : 1;
        }
    }
}
