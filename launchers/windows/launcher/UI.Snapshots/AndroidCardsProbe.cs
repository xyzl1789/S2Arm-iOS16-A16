// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 S2Arm contributors
// 出包页安卓卡（0.7.0 开放、标 Beta）六语截图：全新窗口、一款游戏，安卓开关当作已开（androidEnabled，作业层 androidDevices 回报）、
// 不起 adb 探测（androidProbed）、勾上安卓（exportAndroid：出「推到哪台安卓手机（可选）」那行，没连手机）。每门语言存一张整页 PNG（win-export-cards-<语言>.png）。
// 判据：安卓卡的「Beta」小标和备注 TextBlock 都在画面里；备注全文等于这门语言的 export.note.android（不截断、不回退成键名）；
// Beta 和平台名在同一行（两者纵向中心相差不超过平台名的行高）；推送行的标题与没连手机的提示整句在画面里、提示框右边不出窗口。调用方核退出码 0 和末行「✓」。
using System.Reflection;
using Avalonia;
using Avalonia.Controls;
using Avalonia.Threading;
using Avalonia.VisualTree;
using Avalonia.Headless;
using S2Arm.Launcher;
using S2Arm.Launcher.Protocol;

static class AndroidCardsProbe
{
    public static int Run(string outDir)
    {
        Directory.CreateDirectory(outDir);
        var game = new LibraryGame("0100AAAA00000000", "Alpha", "v1.0.0", "", false, [], true, null, true,
            [new("base", "0100AAAA00000000", 917504, "v1.0.0", 1_000_000_000L, "")]);
        int fails = 0;
        var langs = new[] { "zh-Hans", "en", "es", "fr", "ja", "zh-Hant" };
        foreach (var lang in langs)
        {
            var w = new EnvironmentWindow { Width = 1280, Height = 900 };
            try
            {
                w.Show(); Dispatcher.UIThread.RunJobs();
                SetW(w, "language", lang);
                SetW(w, "catalog", new LibraryCatalog([game], true, "密钥已就绪"));
                SetW(w, "connectedFolder", Path.Combine(outDir, "library")); SetW(w, "libraryId", "probe-library");
                SetW(w, "androidEnabled", true); SetW(w, "androidProbed", true); SetW(w, "exportAndroid", true);
                SetW(w, "selectedGame", game.Id);
                CallW(w, "Navigate", "build"); Dispatcher.UIThread.RunJobs();
                var until = DateTime.UtcNow.AddMilliseconds(400);
                while (DateTime.UtcNow < until) { AvaloniaHeadlessPlatform.ForceRenderTimerTick(); Dispatcher.UIThread.RunJobs(); Thread.Sleep(20); }
                var note = (string)CallW(w, "T", "export.note.android")!;
                var name = (string)CallW(w, "T", "export.platform.android")!;
                var texts = w.GetVisualDescendants().OfType<TextBlock>().ToList();
                var noteBlock = texts.FirstOrDefault(t => t.Text == note) ?? throw new InvalidOperationException("找不到整句备注（截断或没出）：" + note);
                var beta = texts.FirstOrDefault(t => t.Text == "Beta") ?? throw new InvalidOperationException("找不到 Beta 小标");
                var title = texts.FirstOrDefault(t => t.Text == name) ?? throw new InvalidOperationException("找不到平台名 " + name);
                if (note.StartsWith("export.")) throw new InvalidOperationException("备注回退成键名");
                Point Center(Control c) => c.TranslatePoint(new Point(c.Bounds.Width / 2, c.Bounds.Height / 2), w) ?? default;
                var dy = Math.Abs(Center(beta).Y - Center(title).Y);
                if (dy > title.Bounds.Height) throw new InvalidOperationException($"Beta 不在平台名那一行（纵向差 {dy:0.#}，行高 {title.Bounds.Height:0.#}）");
                if (noteBlock.Bounds.Width <= 0 || noteBlock.Bounds.Height <= 0) throw new InvalidOperationException("备注没画出来");
                var device = (string)CallW(w, "T", "export.android.device")!;
                var none = (string)CallW(w, "T", "export.android.none")!;
                if (texts.FirstOrDefault(t => t.Text == device) is null) throw new InvalidOperationException("找不到推送行标题：" + device);
                var noneBlock = texts.FirstOrDefault(t => t.Text == none) ?? throw new InvalidOperationException("找不到没连手机的提示整句：" + none);
                var noneRight = noneBlock.TranslatePoint(new Point(noneBlock.Bounds.Width, 0), w)?.X ?? double.MaxValue;
                if (noneRight > w.Bounds.Width) throw new InvalidOperationException($"没连手机的提示出了窗口（右边 {noneRight:0}，窗宽 {w.Bounds.Width:0}）");
                var bmp = w.CaptureRenderedFrame();
                if (bmp is not null) { using var s = File.Create(Path.Combine(outDir, $"win-export-cards-{lang}.png")); bmp.Save(s); }
                Console.WriteLine($"通 {lang}：Beta 同行（纵向差 {dy:0.#}），备注整句 {note.Length} 字，备注框 {noteBlock.Bounds.Width:0}×{noteBlock.Bounds.Height:0}");
            }
            catch (Exception e) { fails++; var x = e is TargetInvocationException { InnerException: { } inner } ? inner : e; Console.WriteLine($"不通 {lang}：{x.GetType().Name}: {x.Message}"); }
            finally { try { w.Close(); Dispatcher.UIThread.RunJobs(); } catch (Exception) { } }
        }
        Console.WriteLine($"{(fails == 0 ? "✓" : "✗")} 出包页安卓卡六语：{langs.Length} 例，不通 {fails}");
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

    static object? CallW(object target, string method, params object?[] args) =>
        (target.GetType().GetMethod(method, BindingFlags.NonPublic | BindingFlags.Instance, null, args.Select(a => a!.GetType()).ToArray(), null)
            ?? throw new InvalidOperationException("missing method " + method)).Invoke(target, args);
}
