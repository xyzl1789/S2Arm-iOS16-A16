// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 S2Arm contributors
using Ryujinx.HLE.HOS.SystemState;
using S2A.Android.Aot;
using S2A.Services;
using System;
using System.Collections.Generic;
using System.IO;
using System.Reflection;

// 游戏语言（#528 清单外，按款选）在带配置的会话里怎么落到宿主：真跑 Host.Boot（S2A.Services/Host.cs BootCore）到两个语言挂点为止。
//   BootCore 先读一次 Host.Language 算 S2AHooks.TitleLanguageFallback，再按 S2A_SYSTEM_LANGUAGE 有没有设写 S2AHooks.ExplicitSystemLanguage，
//   然后为 HleConfiguration 再读一次 Host.Language。夹具的语言标签委托在第二次读时抛 Stop：两个挂点都已写好，Horizon / Switch 还没建。
//   安卓库页选了语言：标签换成选的那种（Host.Language 只认标签），环境变量设成宿主枚举名，只当「玩家明确选了」的标记；
//   跟随系统：两样都不设（标签是手机第一个系统语言），ExplicitSystemLanguage 必须是 false。
internal static class GameLanguageBootTests
{
    private sealed class Stop : Exception { }

    // S2AHooks 是 Ryujinx.HLE 的 internal 类（只对 S2A.Services 可见）：按名字读写那两个静态字段
    private static readonly Type Hooks = typeof(Ryujinx.HLE.Switch).Assembly.GetType("Ryujinx.HLE.S2AHooks", true);
    private static FieldInfo Field(string name) => Hooks.GetField(name, BindingFlags.Public | BindingFlags.Static)
        ?? throw new MissingFieldException("Ryujinx.HLE.S2AHooks", name);
    private static readonly FieldInfo Fallback = Field("TitleLanguageFallback"), Explicit = Field("ExplicitSystemLanguage");
    private static TitleLanguage[] TitleLanguageFallback => (TitleLanguage[])Fallback.GetValue(null);

    // 测试宿主没登记平台的存档目录原语（安卓在 AndroidSaveCommit 里登记），BootCore 挂系统存档时按设计报一条红。
    // 夹具把服务层的红收下来核：只许这一条，别的红照样让这一步红；不再以【红】打到输出里，免得门禁红因摘要取到这行
    private const string ExpectedRed = "存档事务：平台没登记宿主目录原语";

    private static (bool chosen, TitleLanguage first) Boot(string root, string tag, string environment, bool before)
    {
        var reds = new List<string>();
        Red.Log = line => { lock (reds) reds.Add(line); };
        string game = Path.Combine(root, "game"), state = Path.Combine(root, "state-" + Guid.NewGuid().ToString("N"));
        Environment.SetEnvironmentVariable("S2A_SYSTEM_LANGUAGE", environment);
        Fallback.SetValue(null, null);
        Explicit.SetValue(null, before);   // 先放成期望的反面：读到期望值就说明这一局真写过
        var configuration = new HostConfiguration(game, state, SystemLanguage.AmericanEnglish, RegionCode.USA, "UTC", false, AndroidHostUi.Create(),
            saveDirectory: state, systemLanguageTag: () => TitleLanguageFallback == null ? tag : throw new Stop());
        try
        {
            Host.Boot(null, null, state, configuration);
            throw new Exception("Host.Boot passed the second Host.Language read");
        }
        catch (Stop) { }
        finally { Environment.SetEnvironmentVariable("S2A_SYSTEM_LANGUAGE", null); }
        if (Host.Device != null) throw new Exception("the fixture must stop before the Switch is built");
        lock (reds)
        {
            if (reds.Count != 1 || !reds[0].Contains(ExpectedRed))
                throw new Exception("unexpected service reds before the language hooks: " + (reds.Count == 0 ? "none" : string.Join(" | ", reds)));
            Console.WriteLine($"fixture: the expected service red only (test host has no platform save primitive: {ExpectedRed}), captured, not printed as red");
        }
        return ((bool)Explicit.GetValue(null), TitleLanguageFallback[0]);
    }

    // VirtualFileSystem 一个进程只能建一次：一个进程跑一种情形（run_services.sh 逐个起）
    internal static readonly string[] Scenarios = { "follow", "chosen", "marker" };

    internal static void Run(Action<bool, string> check, string scenario)
    {
        string root = Path.Combine(Path.GetTempPath(), "s2a-game-language-" + Guid.NewGuid().ToString("N"));
        string game = Path.Combine(root, "game");
        Directory.CreateDirectory(Path.Combine(game, "exefs"));
        Directory.CreateDirectory(Path.Combine(game, "ctl"));
        Directory.CreateDirectory(Path.Combine(game, "romfs"));
        File.WriteAllBytes(Path.Combine(game, "exefs/main.npdm"), new byte[1]);
        File.WriteAllBytes(Path.Combine(game, "ctl/control.nacp"), new byte[0x4000]);
        try
        {
            switch (scenario)
            {
                case "follow":   // 跟随系统：标签 = 手机第一个系统语言，环境变量不设
                    var follow = Boot(root, "zh-Hans-CN", null, true);
                    check(!follow.chosen, "follow system: ExplicitSystemLanguage is false");
                    check(follow.first == TitleLanguage.SimplifiedChinese, "follow system: Host.Language comes from the device tag");
                    break;
                case "chosen":   // 选了日语（手机仍是简体中文）：标签 ja、环境变量 Japanese
                    var japanese = Boot(root, "ja", "Japanese", false);
                    check(japanese.chosen, "chosen language: ExplicitSystemLanguage is true");
                    check(japanese.first == TitleLanguage.Japanese, "chosen language: Host.Language follows the tag");
                    break;
                case "marker":   // 带配置那支语言只认标签（android/core-runtime/README.md）：环境变量是别的语言也不改语言，只当标记
                    var marker = Boot(root, "ja", "French", false);
                    check(marker.chosen && marker.first == TitleLanguage.Japanese, "typed session: the environment value only marks the choice");
                    break;
                case "negative-follow-marked":   // 负对照（run_services.sh 要它红）：跟随系统却设了环境变量，「跟随系统」那条断言必须抓到
                    check(!Boot(root, "zh-Hans-CN", "SimplifiedChinese", true).chosen, "follow system: ExplicitSystemLanguage is false");
                    break;
                default:
                    throw new ArgumentException("unknown game-language-boot scenario " + scenario);
            }
        }
        finally { Directory.Delete(root, true); }
    }
}
