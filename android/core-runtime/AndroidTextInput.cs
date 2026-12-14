using S2A.Services;
using System;
using System.Collections.Concurrent;
using System.Collections.Generic;
using System.Runtime.InteropServices;
using System.Text;
using System.Text.Json;
using System.Threading;

namespace S2A.Android.Aot
{
    // 游戏软键盘（前台小程序 / 内嵌键盘，起名、输入文字）接安卓系统输入框，和 iOS ios/textinput.m 走同一条路：
    //   在公用分发 runtime/src/text_input.c 登记 begin / cancel（约定见 runtime/include/s2a_text_input.h），服务层 TextInput 只发起、
    //   不等玩家（游戏 / 服务线程照常跑），玩家确定 / 取消后回调交回；开着期间算「小程序开着」（停帧看门暂停计时）。
    //   等玩家的是这里每个输入框自己起的线程：经 HostApi 有界 broker（ExchangeUi）弹 HostKeyboard 的输入框。
    //   原先安卓没登记、服务层退回同步应答：服务线程攥着键盘小程序的锁等玩家、停帧看门照常计时，且只认 Switch 键盘模式 0–3、5，
    //   字母 / 繁中 / 韩文等其余模式抛异常 → 交回取消 → 游戏反复重开键盘，输入框始终弹不出来。现在模式只分数字 / 半角 / 其余（同 iOS）
    internal static unsafe class AndroidTextInput
    {
        [DllImport("s2a_native")]
        private static extern void s2a_text_input_provide(nint begin, nint cancel);

        // 单测替身：设了就代替原生登记（拿到的就是生产 begin / cancel 两个入口）
        internal static Action<nint, nint> RegisterHook;

        private static Func<string, Func<bool>, string> _exchange;
        private static readonly ConcurrentDictionary<long, Live> Pending = new();

        private sealed class Live
        {
            internal volatile bool Cancelled;
        }

        internal static void Provide(AndroidHostApi host)
        {
            _exchange = host.ExchangeUi;
            nint begin = (nint)(delegate* unmanaged<long, byte*, nint, int>)&Begin;
            nint cancel = (nint)(delegate* unmanaged<long, void>)&Cancel;
            if (RegisterHook != null) RegisterHook(begin, cancel); else s2a_text_input_provide(begin, cancel);
        }

        // 弹不弹：玩家的局弹；无人值守局不弹、服务层退回自动应答（同 runtime/include/s2a_text_input_rules.h、s2a_unattended.h）
        private static bool Interactive()
        {
            if (Environment.GetEnvironmentVariable("S2A_TEXT_INPUT_UI") == "1") return true;
            if (Environment.GetEnvironmentVariable("S2A_UNATTENDED") == "1") return false;
            string autoplay = Environment.GetEnvironmentVariable("S2A_AUTOPLAY");
            return string.IsNullOrEmpty(autoplay) || autoplay == "0";
        }

        [UnmanagedCallersOnly]
        private static int Begin(long id, byte* json, nint cb)
        {
            try
            {
                if (json == null || cb == 0 || _exchange == null || !Interactive()) return 0;
                string request = Marshal.PtrToStringUTF8((nint)json);
                // 选用户（localPlayers）在安卓没有名单界面：回 0，服务层照旧自己应答
                if (!Parse(request, out uint mode, out string header, out string subtitle, out string guide,
                        out string initial, out string submit, out int min, out int max)) return 0;
                Live live = new();
                Pending[id] = live;
                Thread waiter = new(() => Run(id, live, mode, header, subtitle, guide, initial, submit, min, max, cb))
                {
                    IsBackground = true,
                    Name = "S2A text input",
                };
                waiter.Start();
                return 1;
            }
            catch (Exception error)
            {
                Pending.TryRemove(id, out _);
                Red.Report("Android 软键盘应答失败", error.Message);
                return 0;
            }
        }

        // 收起：这个框不再回调（服务层自己按取消处理）；等着的线程在下一次 broker 等待超时（≤ 500 ms）时撤回请求
        [UnmanagedCallersOnly]
        private static void Cancel(long id)
        {
            if (Pending.TryRemove(id, out Live live)) live.Cancelled = true;
        }

        private static void Run(long id, Live live, uint mode, string header, string subtitle, string guide,
            string initial, string submit, int min, int max, nint cb)
        {
            bool ok = false;
            string text = null;
            try
            {
                AndroidKeyboard.Outcome outcome = AndroidKeyboard.Show(request => _exchange(request, () => live.Cancelled),
                    mode, header, subtitle, guide, initial, submit, min, max, out text);
                Console.Error.WriteLine("[Android keyboard] outcome=" + outcome);
                ok = outcome == AndroidKeyboard.Outcome.Accepted;
            }
            catch (Exception error)
            {
                Red.Report("Android 软键盘应答失败", error.Message);
            }

            // 恰好一次：已被收起的不回调；回调与收起抢同一条登记
            if (!Pending.TryRemove(new KeyValuePair<long, Live>(id, live))) return;
            var answer = (delegate* unmanaged<long, int, byte*, void>)cb;
            if (!ok)
            {
                answer(id, 0, null);
                return;
            }
            byte[] bytes = Encoding.UTF8.GetBytes((text ?? string.Empty) + "\0");
            fixed (byte* p = bytes) answer(id, 1, p);
        }

        // 服务层 TextInput.Json 的约定：mode = numeric | ascii | full；min / max 按 UTF-16 码元（max 0 = 不限，安卓输入框上限 1024）
        internal static bool Parse(string json, out uint mode, out string header, out string subtitle, out string guide,
            out string initial, out string submit, out int min, out int max)
        {
            using JsonDocument document = JsonDocument.Parse(json);
            JsonElement root = document.RootElement;
            mode = 0; header = subtitle = guide = initial = submit = null; min = max = 0;
            if (root.TryGetProperty("localPlayers", out _)) return false;
            string Text(string name) => root.TryGetProperty(name, out JsonElement value) && value.ValueKind == JsonValueKind.String
                ? value.GetString() : string.Empty;
            mode = Text("mode") switch { "numeric" => 1u, "ascii" => 2u, _ => 0u };
            header = Text("header"); subtitle = Text("subtitle"); guide = Text("guide");
            initial = Text("initial"); submit = Text("submit");
            int Number(string name) => root.TryGetProperty(name, out JsonElement value) && value.TryGetInt32(out int n) ? n : 0;
            max = Number("max");
            max = max <= 0 || max > 1024 ? 1024 : max;
            min = Math.Clamp(Number("min"), 0, max);
            return true;
        }
    }
}
