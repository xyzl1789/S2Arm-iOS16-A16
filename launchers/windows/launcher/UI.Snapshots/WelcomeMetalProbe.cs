// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 S2Arm contributors
// 欢迎页缺 Metal 不堵门：作业层 winenv 把 Metal 记成只提示（blocking=false、ready=true，IPA_ONLY），欢迎页第一步照常打勾，
//   放密钥按钮和「下一步」照常出；Metal 那一项留在第一步下面当提示（名字按界面语言、说明句首写「只在出 iPhone / iPad 包时需要」、
//   「打开官方页面」照给），不写「检查全部通过」。期望手写（中文界面）：
//   ① 选了游戏、没密钥 → 当前步是第 3 步，有「放入密钥」按钮；② 导入好一款 → 有「下一步」按钮；两例都有 Metal 提示行。
// 负对照：WelcomePage.MetalHint 恒为 null（不列提示行）→ ①② 的「Metal 提示行」不通；EnvironmentWindow 不认 blocking=false（PcReady 只看
//   Metal 是否 ok）→ ① 当前步停在第 1 步、②「下一步」不出。调用方核退出码 0 和末行「✓」。
using System.Reflection;
using Avalonia.Controls;
using Avalonia.Headless;
using Avalonia.Threading;
using Avalonia.VisualTree;
using S2Arm.Launcher;
using S2Arm.Launcher.Protocol;

static class WelcomeMetalProbe
{
    // 作业层 winenv.check 在「只缺 Metal」时的形状（pack/jobs/tests/test_winenv.py test_metal_missing_is_hint_not_gate 证同一形状）
    const string Report = "{\"schema\":1,\"ready\":true,\"checks\":[" +
        "{\"id\":\"host\",\"name\":\"Windows 64位宿主\",\"status\":\"ok\",\"ok\":true,\"message\":\"就绪\",\"code\":null,\"action\":null,\"blocking\":false}," +
        "{\"id\":\"metal\",\"name\":\"Metal 编译器（出 iPhone / iPad 包用）\",\"status\":\"missing\",\"ok\":false,\"message\":\"没装\",\"code\":\"metal_missing\",\"action\":\"install\",\"blocking\":false," +
        "\"url\":\"https://developer.apple.com/download/all/?q=metal%20developer%20tools%20for%20windows\"}]}";

    static LibraryGame Game() => new("0100AAAA00000000", "Alpha Probe Game", "v1.0.0", "", false, [], true, null, true,
        [new("base", "0100AAAA00000000", 917504, "v1.0.0", 1_000_000_000L, "")]);

    public static int Run(string outDir)
    {
        Directory.CreateDirectory(outDir);
        int fails = 0;
        var cases = new (string Name, bool Imported)[] { ("选了游戏、还没密钥", false), ("导入好一款", true) };
        foreach (var (name, imported) in cases)
        {
            Exception? error = null;
            DispatcherUnhandledExceptionEventHandler trap = (_, e) => { error ??= e.Exception; e.Handled = true; };
            Dispatcher.UIThread.UnhandledException += trap;
            var w = new EnvironmentWindow { Width = 1280, Height = 900 };
            try
            {
                w.Show(); Dispatcher.UIThread.RunJobs();
                SetW(w, "language", "zh-Hans");
                SetW(w, "report", EnvironmentReport.Parse(Report, 0));
                if (imported)
                {
                    var game = Game();
                    SetW(w, "catalog", new LibraryCatalog([game], true, "密钥已就绪"));
                    SetW(w, "welcomeGameId", game.Id);
                }
                else
                {
                    SetW(w, "catalog", null);
                    SetW(w, "pendingImportPaths", new[] { Path.Combine(outDir, "probe.nsz") });
                }
                SetW(w, "page", "library");
                CallW(w, "Render"); Dispatcher.UIThread.RunJobs();
                string T(string key) => (string)CallW(w, "T", key)!;
                string B(string value) => (string)CallW(w, "B", value)!;
                var texts = w.GetVisualDescendants().OfType<TextBlock>().Select(t => t.Text ?? "").ToList();
                var buttons = w.GetVisualDescendants().OfType<Button>().Select(b => b.Content is TextBlock tb ? tb.Text ?? "" : b.Content?.ToString() ?? "").ToList();
                var problems = new List<string>();
                var current = GetW(w, "WelcomeCurrent")!.ToString();
                if (current == "Pc") problems.Add("当前步停在第 1 步（准备这台电脑）");
                if (!texts.Contains(T("welcome.win.step.pc.done"))) problems.Add("第 1 步标题不是「" + T("welcome.win.step.pc.done") + "」");
                if (!texts.Contains(B("Metal 编译器（出 iPhone / iPad 包用）"))) problems.Add("Metal 提示行：没有检查项名");
                if (!texts.Contains(T("welcome.win.metal.detail"))) problems.Add("Metal 提示行：没有「只在出 iPhone / iPad 包时需要」的说明");
                if (!T("welcome.win.metal.detail").StartsWith("只在出 iPhone / iPad 包时需要")) problems.Add("Metal 说明句首不是「只在出 iPhone / iPad 包时需要」");
                if (!buttons.Contains(T("action.open_official"))) problems.Add("Metal 提示行：没有「打开官方页面」");
                if (texts.Contains(T("welcome.win.step.pc.doneDetail"))) problems.Add("还缺 Metal 却写了「检查全部通过」");
                if (!imported && !buttons.Contains(T("welcome.step.keys.action"))) problems.Add("没有「放入密钥」按钮");
                if (imported && !buttons.Contains(T("welcome.export"))) problems.Add("没有「下一步」按钮");
                if (problems.Count > 0) throw new InvalidOperationException(string.Join("；", problems));
                var bmp = w.CaptureRenderedFrame();
                if (bmp is not null) { using var s = File.OpenWrite(Path.Combine(outDir, "welcome_metal_hint_" + (imported ? "next" : "keys") + ".png")); bmp.Save(s); }
            }
            catch (Exception e) { error ??= e is TargetInvocationException { InnerException: { } inner } ? inner : e; }
            finally { Dispatcher.UIThread.UnhandledException -= trap; try { w.Close(); Dispatcher.UIThread.RunJobs(); } catch (Exception) { } }
            if (error is null) Console.WriteLine($"通 {name}：第 1 步打勾、Metal 只提示，" + (imported ? "「下一步」照出" : "「放入密钥」照出"));
            else { fails++; Console.WriteLine($"不通 {name}：{error.GetType().Name}: {error.Message}"); }
        }
        Console.WriteLine($"{(fails == 0 ? "✓" : "✗")} 欢迎页缺 Metal 不堵门：{cases.Length} 例，不通 {fails}");
        return fails == 0 ? 0 : 1;
    }

    static void SetW(object obj, string field, object? value)
    {
        var fi = obj.GetType().GetField(field, BindingFlags.NonPublic | BindingFlags.Instance);
        if (fi is not null) { fi.SetValue(obj, value); return; }
        var pi = obj.GetType().GetProperty(field, BindingFlags.NonPublic | BindingFlags.Instance | BindingFlags.Public)
            ?? throw new MissingMemberException(field);
        pi.SetValue(obj, value);
    }

    static object? GetW(object obj, string field)
    {
        var fi = obj.GetType().GetField(field, BindingFlags.NonPublic | BindingFlags.Instance);
        if (fi is not null) return fi.GetValue(obj);
        return (obj.GetType().GetProperty(field, BindingFlags.NonPublic | BindingFlags.Instance | BindingFlags.Public)
            ?? throw new MissingMemberException(field)).GetValue(obj);
    }

    static object? CallW(object obj, string method, params object[] args)
        => (obj.GetType().GetMethod(method, BindingFlags.NonPublic | BindingFlags.Instance | BindingFlags.Public, args.Select(x => x.GetType()).ToArray())
            ?? throw new MissingMethodException(method)).Invoke(obj, args);
}
