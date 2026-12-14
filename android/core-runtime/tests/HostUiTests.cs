using Ryujinx.HLE.HOS.Applets;
using Ryujinx.HLE.HOS.Applets.SoftwareKeyboard;
using Ryujinx.HLE.UI;
using S2A.Android.Aot;
using S2A.Services;
using System;
using System.Collections.Generic;
using System.Runtime.InteropServices;
using System.Text;

// Android 宿主界面 = 生产装配（AndroidHostUi.Create）原样跑。断言「不停局（不抛、不走 fatal owner）、
//   按共用实现口径报红、返回值与 iOS 共用 HostUi 一致」；夹具不建 HLE / 小程序会话，Red 计数经 Red.Total。
//   - 错误小程序 / 消息框 / 截图：共用零配置或报红继续（本文件）
//   - 游戏软键盘：装配在原生分发登记 begin / cancel（AndroidTextInput，与 iOS 同一条异步路），用拿到的生产入口经
//     HostFixture(ui: true) 的 broker 回调走通 AndroidKeyboard → ExchangeUi 全程：确认（含原先被拒的繁中模式）/ 数字 /
//     用户取消 / 游戏收起不回调且撤回请求 / 应答异常 / 选用户与无人值守不接逐条断言（负控模式 hostui-nohook 必红在登记断言）
//   - 手柄设置 / 选用户：要活会话（Host.Device + HID 共享内存），由共用侧 --hostui-applets 用例覆盖；
//     双人手柄由共用侧 TwoPadsTest 覆盖。本套件断言「登记的就是 HostUi 本体」——同一实现，结论直接搬用
internal static unsafe class HostUiTests
{
    private static int _uiMode;           // 0 应答 Accepted、1 应答 cancel、2 宿主撤销（Wait 回 -4）、3 Begin 拒收、4 一直没答（Wait 超时）
    private static string _uiReply = "";
    internal static string UiRequest;     // 最近一次发给 broker 的 JSON（只判协议字段）
    internal static int UiBegins, UiWaits, UiCancels;

    private static bool NoThrow(Action call)
    {
        try { call(); return true; }
        catch { return false; }
    }

    private static void CheckAsyncTextInput(Action<bool, string> check)
    {
        // 模拟 Android 未登记 native 文本框的返回值，以及 Apple 已登记的异步路径；
        // 这是宿主夹具，不等同于在两类设备上打开系统键盘。
        Type type = typeof(HostUi).Assembly.GetType("S2A.Services.TextInput", throwOnError: true);
        var flags = System.Reflection.BindingFlags.Static | System.Reflection.BindingFlags.NonPublic;
        var begin = type.GetField("BeginHook", flags);
        var cancel = type.GetField("CancelHook", flags);
        object oldBegin = begin.GetValue(null), oldCancel = cancel.GetValue(null);
        try
        {
            begin.SetValue(null, (Func<long, string, int>)((_, _) => 1));
            cancel.SetValue(null, (Action<long>)(_ => { }));
            using var answered = new System.Threading.ManualResetEventSlim();
            bool? accepted = null;
            var apple = (IAsyncTextInput)new HostUi();
            IDisposable handle = apple.BeginTextInput(default, (ok, _) => { accepted = ok; answered.Set(); });
            check(handle != null, "Apple 默认 HostUi：异步输入已登记时获得句柄");
            handle.Dispose();
            check(answered.Wait(TimeSpan.FromSeconds(2)) && accepted == false, "Apple 默认 HostUi：取消异步输入后回调 false");
        }
        finally { begin.SetValue(null, oldBegin); cancel.SetValue(null, oldCancel); }
    }

    // HostFixture(ui: true) 的三条 broker 回调：Begin 收请求发单号、Wait 按 _uiMode 给应答、Cancel 记收回。
    //   应答体即生产约定 {"version":1,"type":"software-keyboard","status":"ok|cancel","text":…}
    [UnmanagedCallersOnly] internal static int UiBegin(nint host, byte* data, ulong* id)
    {
        if (_uiMode == 3) return -7;
        UiBegins++;
        UiRequest = Marshal.PtrToStringUTF8((nint)data);
        *id = 42;
        return 0;
    }

    [UnmanagedCallersOnly] internal static int UiWait(nint host, ulong id, int timeout, byte* output, nuint cap, nuint* length)
    {
        UiWaits++;
        if (_uiMode == 2) return -4;
        if (_uiMode == 4) { System.Threading.Thread.Sleep(20); return -6; }
        byte[] reply = Encoding.UTF8.GetBytes(_uiReply + "\0");
        reply.AsSpan().CopyTo(new Span<byte>(output, (int)cap));
        *length = (nuint)(reply.Length - 1);
        return 0;
    }

    [UnmanagedCallersOnly] internal static int UiCancel(nint host, ulong id)
    {
        UiCancels++;
        return 0;
    }

    // ---- 游戏软键盘：安卓输入框登记进原生分发（AndroidTextInput），用登记到的生产 begin / cancel 直接调 ----
    private static int _registers;
    private static nint _begin, _cancel;
    private static readonly System.Threading.ManualResetEventSlim Answered = new();
    private static int _answers, _answerStatus;
    private static long _answerId;
    private static string _answerText;

    [UnmanagedCallersOnly] internal static void TextAnswer(long id, int status, byte* text)
    {
        _answerId = id; _answerStatus = status;
        _answerText = text == null ? null : Marshal.PtrToStringUTF8((nint)text);
        System.Threading.Interlocked.Increment(ref _answers);
        Answered.Set();
    }

    private static string Json(SoftwareKeyboardUIArgs args)
    {
        Type type = typeof(HostUi).Assembly.GetType("S2A.Services.TextInput", throwOnError: true);
        var json = type.GetMethod("Json", System.Reflection.BindingFlags.Static | System.Reflection.BindingFlags.NonPublic);
        return (string)json.Invoke(null, new object[] { args });
    }

    private static int Begin(long id, string json)
    {
        Answered.Reset();
        byte[] bytes = Encoding.UTF8.GetBytes(json + "\0");
        nint cb = (nint)(delegate* unmanaged<long, int, byte*, void>)&TextAnswer;
        fixed (byte* p = bytes) return ((delegate* unmanaged<long, byte*, nint, int>)_begin)(id, p, cb);
    }

    private static void CheckTextInput(Action<bool, string> check, IHostUIHandler ui, List<string> red)
    {
        check(_registers == 1 && _begin != 0 && _cancel != 0, "安卓装配在原生分发登记输入框（begin / cancel）");
        if (_begin == 0) return;
        _uiMode = 0;
        UiBegins = UiWaits = UiCancels = 0;

        // 繁中键盘（Switch 模式 6）：原先同步路只认 0–3、5，抛异常交回取消、游戏反复重开键盘；现在按系统键盘（mode 0）弹
        _uiReply = "{\"version\":1,\"type\":\"software-keyboard\",\"status\":\"ok\",\"text\":\"玩家名\"}";
        var name = new SoftwareKeyboardUIArgs { KeyboardMode = KeyboardMode.TraditionalChinese, HeaderText = "标题", InitialText = "初字", StringLengthMax = 32 };
        check(Begin(7, Json(name)) == 1, "输入框：发起即回 1（不等玩家）");
        check(Answered.Wait(TimeSpan.FromSeconds(5)) && _answerId == 7 && _answerStatus == 1 && _answerText == "玩家名",
            "输入框：玩家确定 → 回调确定 + 玩家输入（繁中模式也弹）");
        using (var sent = System.Text.Json.JsonDocument.Parse(UiRequest))
            check(UiBegins == 1 && UiCancels == 1 && sent.RootElement.GetProperty("type").GetString() == "software-keyboard"
                    && sent.RootElement.GetProperty("mode").GetInt32() == 0 && sent.RootElement.GetProperty("max").GetInt32() == 32
                    && sent.RootElement.GetProperty("header").GetString() == "标题" && sent.RootElement.GetProperty("initial").GetString() == "初字",
                "输入框：请求按 HostKeyboard 协议进 broker（模式 0、上限 32、标题、初字）、答完收回");

        _uiReply = "{\"version\":1,\"type\":\"software-keyboard\",\"status\":\"ok\",\"text\":\"12\"}";
        check(Begin(8, Json(new SoftwareKeyboardUIArgs { KeyboardMode = KeyboardMode.Numeric, StringLengthMax = 3 })) == 1
                && Answered.Wait(TimeSpan.FromSeconds(5)) && _answerStatus == 1 && _answerText == "12" && UiRequest.Contains("\"mode\":1"),
            "输入框：数字键盘按数字模式（mode 1）弹");

        // 长度越界（#2551 黑暗之魂 D-B4J3：原先同步路报「Invalid Android keyboard length bounds」×5、回取消、无法输入）：
        //   上限 > 1024 收到 1024，下限 > 上限收到上限，照常弹
        _uiReply = "{\"version\":1,\"type\":\"software-keyboard\",\"status\":\"ok\",\"text\":\"名\"}";
        check(Begin(14, "{\"mode\":\"full\",\"min\":0,\"max\":2000}") == 1 && Answered.Wait(TimeSpan.FromSeconds(5))
                && _answerStatus == 1 && _answerText == "名" && UiRequest.Contains("\"max\":1024"),
            "输入框：上限超 1024 收到 1024 照常弹");
        check(Begin(15, "{\"mode\":\"full\",\"min\":40,\"max\":16}") == 1 && Answered.Wait(TimeSpan.FromSeconds(5))
                && UiRequest.Contains("\"min\":16") && UiRequest.Contains("\"max\":16"),
            "输入框：下限大于上限收到上限照常弹");

        _uiMode = 1;
        _uiReply = "{\"version\":1,\"type\":\"software-keyboard\",\"status\":\"cancel\"}";
        check(Begin(9, Json(name)) == 1 && Answered.Wait(TimeSpan.FromSeconds(5)) && _answerStatus == 0 && _answerText == null,
            "输入框：玩家取消 → 回调取消");

        // 游戏收起键盘（Finalize / 会话停）：cancel 之后不再回调，等待线程撤回 broker 请求
        _uiMode = 4;
        int answers = _answers, cancels = UiCancels;
        check(Begin(10, Json(name)) == 1, "输入框（一直没答）：发起回 1");
        ((delegate* unmanaged<long, void>)_cancel)(10);
        bool late = Answered.Wait(TimeSpan.FromMilliseconds(1500));
        check(!late && _answers == answers && UiCancels == cancels + 1, "输入框：游戏收起后不回调、broker 请求撤回");

        long total = Red.Total;
        _uiMode = 3;
        check(Begin(11, Json(name)) == 1 && Answered.Wait(TimeSpan.FromSeconds(5)) && _answerStatus == 0
                && Red.Total == total + 1 && red[^1].Contains("软键盘应答失败"),
            "输入框：broker 拒收 → 报红一次、回调取消（不抛、不卡）");
        _uiMode = 0;

        int begins = UiBegins;
        check(Begin(12, "{\"localPlayers\":[\"甲\"],\"mode\":\"full\",\"min\":0,\"max\":10}") == 0 && UiBegins == begins,
            "选用户（localPlayers）不接：回 0，服务层照旧应答");
        string autoplay = Environment.GetEnvironmentVariable("S2A_AUTOPLAY");
        Environment.SetEnvironmentVariable("S2A_AUTOPLAY", "1");
        try { check(Begin(13, Json(name)) == 0 && UiBegins == begins, "无人值守局（S2A_AUTOPLAY=1）不弹：回 0"); }
        finally { Environment.SetEnvironmentVariable("S2A_AUTOPLAY", autoplay); }

        // 同步挂点已撤：服务层回落时是共用零配置应答（交回游戏初字），不进 broker
        check(ui.DisplayInputDialog(name, out string fallback) && fallback == "初字" && UiBegins == begins,
            "软键盘同步回落 = 共用零配置应答、不进 broker");
    }

    internal static void Run(Action<bool, string> check, Func<IHostUIHandler> create)
    {
        var red = new List<string>();
        bool strict = Red.Strict;
        Action<string> log = Red.Log;
        Red.Strict = false;
        Red.Reset();
        Red.Log = red.Add;
        _registers = 0; _begin = _cancel = 0;
        AndroidTextInput.RegisterHook = (b, c) => { _registers++; _begin = b; _cancel = c; };
        try
        {
            IHostUIHandler ui = create();
            long total = Red.Total;
            bool result = true;
            int before = red.Count;

            // 错误小程序（游戏 nn::err::ShowError）：共用实现自动按确定 → false（没按「详情」），不报红、不停局
            check(NoThrow(() => result = ui.DisplayErrorAppletDialog("2168-0002", "游戏发生错误", new[] { "确定" }, null)),
                "错误小程序：应答不抛、不停局");
            check(!result && Red.Total == total && red.Count == before, "错误小程序：自动按确定（false）、不报红");

            // 消息框：宿主界面未接 → 报红一次 + false，不停局（回包语义同 iOS）
            check(NoThrow(() => result = ui.DisplayMessageDialog("标题", "内容")), "消息框：应答不抛、不停局");
            check(!result && Red.Total == total + 1 && red.Count == before + 1, "消息框：报红一次、返回 false");

            // 截图（am SaveCurrentScreenshot）：宿主界面未接 → 报红一次（void），不停局
            check(NoThrow(ui.TakeScreenshot), "截图：应答不抛、不停局");
            check(Red.Total == total + 2 && red.Count == before + 2, "截图：报红一次");

            // 装配与返回值都和 iOS 共用实现一致：登记的就是 HostUi 本体，逐条对照返回值
            check(ui.GetType() == typeof(HostUi), "Android 登记的宿主界面 = 共用 HostUi（与 iOS 同一实现）");
            var shared = new HostUi();
            check(ui.DisplayErrorAppletDialog("2168-0002", "游戏发生错误", new[] { "确定" }, null)
                    == shared.DisplayErrorAppletDialog("2168-0002", "游戏发生错误", new[] { "确定" }, null)
                && ui.DisplayMessageDialog("标题", "内容") == shared.DisplayMessageDialog("标题", "内容"),
                "返回值与 iOS 共用实现一致");

            CheckAsyncTextInput(check);

            CheckTextInput(check, ui, red);
        }
        finally
        {
            Red.Strict = strict;
            Red.Log = log;
            AndroidTextInput.RegisterHook = null;
        }
    }
}
