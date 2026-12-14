// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 S2Arm contributors
using S2Arm.Launcher.Protocol;

// 更新途中启动器被拉起时要不要让位（12-06 D-ZMSG）：Inno 写 installer.log 时以「只允许别人读」打开，这里用同样的方式占住日志模拟「安装程序还在装」。
// 期望（按规则手写）：标记 1 分钟前写 + 日志被写者占着 → 让位；标记 11 分钟前（超出 10 分钟窗口）→ 不让位；写者关掉 → 不让位；
//   日志不存在 → 不让位；标记时间在未来（钟被调过）→ 不让位。共享冲突是 Windows 语义，别的系统只跑不依赖锁的几条
public static class InstallerYieldCases
{
    public static void Run(Action<bool, string> check)
    {
        var root = Directory.CreateTempSubdirectory("s2a-installer-yield").FullName;
        try
        {
            var log = Path.Combine(root, "installer.log");
            var now = new DateTime(2026, 12, 6, 12, 44, 51, DateTimeKind.Utc);
            check(!UpdateClient.InstallerStillRunning(now.AddMinutes(-1), now, log), "installer yield: no log → not running");
            File.WriteAllText(log, "Starting the installation process.\n");
            check(!UpdateClient.InstallerStillRunning(now.AddMinutes(-1), now, log), "installer yield: log closed → not running");
            check(!UpdateClient.InstallerStillRunning(now.AddMinutes(5), now, log), "installer yield: marker in the future → not running");
            if (!OperatingSystem.IsWindows()) { Console.WriteLine("installer yield: 共享冲突只在 Windows 上测，这几条没跑"); return; }
            using (var writer = new FileStream(log, FileMode.Append, FileAccess.Write, FileShare.Read))
            {
                check(UpdateClient.InstallerStillRunning(now.AddMinutes(-1), now, log), "installer yield: log held by a writer, marker 1 min old → yield");
                check(!UpdateClient.InstallerStillRunning(now.AddMinutes(-11), now, log), "installer yield: marker 11 min old → judge as usual (no endless yield)");
            }
            check(!UpdateClient.InstallerStillRunning(now.AddMinutes(-1), now, log), "installer yield: writer gone → not running");
        }
        finally { Directory.Delete(root, true); }
    }
}
