// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 S2Arm contributors
using Ryujinx.Audio.Backends.Common;
using Ryujinx.Audio.Backends.Dummy;
using Ryujinx.Audio.Common;
using Ryujinx.Audio.Integration;
using Ryujinx.Memory;
using System;
using System.Collections.Concurrent;
using System.Diagnostics;
using System.Threading;

namespace S2A.Services
{
    // 声音输出起不来 / 中途没了 → 无声输出、打一条红行，游戏照常跑（11-18 维护者，#1301 选项 a：只有物理上做不下去才停）。
    // 包在平台声音驱动外（Exports.CreateAudioDriver，苹果 / 安卓 / 鸿蒙共用）：
    //   建驱动抛异常 → 整个换成 Ryujinx 哑驱动；开输出会话、Start / QueueBuffer 等会话调用抛异常，或平台报「输出线程死了」（ReportOutputFailure）
    //   → 该驱动下所有输出会话改走无声：缓冲按交来即播完计数、照常唤醒音频系统，不再碰真实设备。
    // 每个驱动只打第一条红行（之后的失败只换无声、不再报），不走严格模式中止。输入方向（麦克风）不包：照旧抛给调用方。
    // 无声不是永久的（12-04 D-2MP8：iPhone 回前台时系统媒体服务正在重置，重开输出会话报会话已失效 → 整个驱动改无声，
    //   重置完成后设备早已能用，这一局之后却一直没声）：无声会话在游戏交声音时每 RetryMs 试一次重开真实会话，开得了就换回去
    public sealed class AudioFallbackDriver : IHardwareDeviceDriver
    {
        internal const string RedLine = "声音输出起不来，改无声输出（游戏照常跑）";

        private readonly IHardwareDeviceDriver _real;
        private readonly ConcurrentDictionary<Session, byte> _sessions = new();
        private static AudioFallbackDriver _active;
        private int _silent;
        private int _reported;

        // 无声会话试回真实设备的间隔（单测置 0 立即重试）
        internal static long RetryTicks = 2L * Stopwatch.Frequency;

        public AudioFallbackDriver(IHardwareDeviceDriver real)
        {
            _real = real ?? throw new ArgumentNullException(nameof(real));
            Volatile.Write(ref _active, this);
        }

        internal IHardwareDeviceDriver Real => _real;
        public static bool IsSupported => true;

        // IHardwareDeviceDriver 带静态抽象成员，不能当 Func<> 的类型参数
        public delegate IHardwareDeviceDriver DriverFactory();

        // 已经整体换成无声（之后新开的输出会话直接无声，不再去碰真实设备）
        public bool Silent => Volatile.Read(ref _silent) != 0;

        // 建平台驱动本身就失败：报红一次，换哑驱动（还是包一层，便于之后统一）
        public static IHardwareDeviceDriver Create(DriverFactory factory)
        {
            IHardwareDeviceDriver real;
            try { real = factory(); }
            catch (Exception error)
            {
                Red.Report(RedLine, "建声音驱动失败：" + error.Message, allowFailFast: false);
                var dummy = new AudioFallbackDriver(new DummyHardwareDeviceDriver());
                dummy._reported = 1;
                return dummy;
            }
            return new AudioFallbackDriver(real);
        }

        // 平台输出线程报错（鸿蒙 OHAudio 喂数线程、设备被拔 / 被抢占）：当前驱动整体改无声。回 false = 没有在用的驱动，调用方照旧处理
        public static bool ReportOutputFailure(Exception error)
        {
            AudioFallbackDriver active = Volatile.Read(ref _active);
            if (active == null) return false;
            active.GoSilent(error, "输出中途失败");
            return true;
        }

        private void GoSilent(Exception error, string where)
        {
            Interlocked.Exchange(ref _silent, 1);
            foreach (Session session in _sessions.Keys) session.Fail();
            if (Interlocked.Exchange(ref _reported, 1) == 0)
            {
                Red.Report(RedLine, $"{where}：{error.GetType().Name}: {error.Message}", allowFailFast: false);
            }
        }

        // 有会话试回设备成功：设备能用了，之后新开的输出会话直接走真实设备（红行仍只报一次）
        private void Rearmed() => Interlocked.Exchange(ref _silent, 0);

        public float Volume { get => _real.Volume; set => _real.Volume = value; }

        public IHardwareDeviceSession OpenDeviceSession(IHardwareDeviceDriver.Direction direction, IVirtualMemoryManager memoryManager,
            SampleFormat sampleFormat, uint sampleRate, uint channelCount)
        {
            if (direction != IHardwareDeviceDriver.Direction.Output)
            {
                return _real.OpenDeviceSession(direction, memoryManager, sampleFormat, sampleRate, channelCount);
            }

            HardwareDeviceSessionOutputBase real = null;
            if (!Silent)
            {
                try
                {
                    IHardwareDeviceSession opened = _real.OpenDeviceSession(direction, memoryManager, sampleFormat, sampleRate, channelCount);
                    real = opened as HardwareDeviceSessionOutputBase;
                    if (real == null)
                    {
                        // 包不了（不是输出基类）：原样交回，不做回退（各平台驱动都是这个基类，这里只防将来）
                        return opened;
                    }
                }
                catch (Exception error)
                {
                    GoSilent(error, "开输出会话失败");
                }
            }

            var session = new Session(this, real, memoryManager, sampleFormat, sampleRate == 0 ? Ryujinx.Audio.Constants.TargetSampleRate : sampleRate,
                channelCount == 0 ? 2 : channelCount);
            _sessions.TryAdd(session, 0);
            if (Silent) session.Fail();   // GoSilent 发生在本会话登记之前也要覆盖到
            return session;
        }

        public ManualResetEvent GetUpdateRequiredEvent() => _real.GetUpdateRequiredEvent();
        public ManualResetEvent GetPauseEvent() => _real.GetPauseEvent();
        public bool SupportsDirection(IHardwareDeviceDriver.Direction direction) => _real.SupportsDirection(direction);
        public bool SupportsSampleRate(uint sampleRate) => _real.SupportsSampleRate(sampleRate);
        public bool SupportsSampleFormat(SampleFormat sampleFormat) => _real.SupportsSampleFormat(sampleFormat);
        public bool SupportsChannelCount(uint channelCount) => _real.SupportsChannelCount(channelCount);
        public IHardwareDeviceDriver GetRealDeviceDriver() => _real.GetRealDeviceDriver();

        public void Dispose()
        {
            Interlocked.CompareExchange(ref _active, null, this);
            foreach (Session session in _sessions.Keys) session.Dispose();
            try { _real.Dispose(); }
            catch (Exception error) when (Silent)
            {
                Console.Error.WriteLine("[声] 无声输出后释放声音驱动失败（已忽略）：" + error.Message);
            }
        }

        // 继承 HardwareDeviceSessionOutputBase：Ryujinx 兼容层与 AudioPeakDriver 都要求真实会话是这个基类
        private sealed class Session : HardwareDeviceSessionOutputBase, IS2AOutputDepth
        {
            private readonly AudioFallbackDriver _owner;
            private readonly object _lock = new();
            private HardwareDeviceSessionOutputBase _real;   // null = 无声
            private HardwareDeviceSessionOutputBase _orphan; // 改无声时摘下的真实会话：不再调用，试回设备或 Dispose 时释放
            private ulong _acc;                                // 当前真实会话之前的已播样本数：历任真实会话的最后读数 + 无声期间交来即播完的
            private float _volume = 1f;
            private bool _started;                             // 游戏 Start 了、还没 Stop：换回真实会话时照样开播
            private bool _closing;                             // PrepareToClose 之后不再试回设备
            private long _lastRetry;
            private int _retries;
            private int _disposed;

            public Session(AudioFallbackDriver owner, HardwareDeviceSessionOutputBase real, IVirtualMemoryManager memoryManager,
                SampleFormat sampleFormat, uint sampleRate, uint channelCount)
                : base(real?.MemoryManager ?? memoryManager, real?.RequestedSampleFormat ?? sampleFormat,
                       real?.RequestedSampleRate ?? sampleRate, real?.RequestedChannelCount ?? channelCount)
            {
                _owner = owner;
                _real = real;
                _lastRetry = Stopwatch.GetTimestamp();   // 开成无声的会话：设备刚失败过，隔 RetryTicks 再试
            }

            public long S2ABufferedFrames
            {
                get
                {
                    HardwareDeviceSessionOutputBase real = Volatile.Read(ref _real);
                    return real is IS2AOutputDepth depth ? depth.S2ABufferedFrames : -1;
                }
            }

            public long S2ADropQueuedBeyond(long keepFrames) => Volatile.Read(ref _real) is IS2AOutputDepth depth ? depth.S2ADropQueuedBeyond(keepFrames) : 0;

            // 改无声：记下真实会话最后的已播样本数，之后不再调真实会话（它留到试回设备或 Dispose 时再释放：可能正是它的线程在报错）
            internal void Fail()
            {
                lock (_lock)
                {
                    HardwareDeviceSessionOutputBase real = _real;
                    if (real == null) return;
                    try { _acc += real.GetPlayedSampleCount(); } catch { }
                    _orphan = real;
                    _lastRetry = Stopwatch.GetTimestamp();
                    Volatile.Write(ref _real, null);
                }
            }

            // 无声中试回真实设备：先放掉摘下的旧会话（不再两个会话占同一路输出），再开新会话、补音量与开播；开不了 / 开播失败照旧无声，RetryTicks 后再试。
            //   换回后新会话的已播样本从 0 起，接在 _acc 之后；无声期间交来的缓冲已按播完交还，新会话查不到它们，WasBufferFullyConsumed 照样回「播完」
            private void TryRearm()
            {
                long now = Stopwatch.GetTimestamp();
                if (now - Volatile.Read(ref _lastRetry) < RetryTicks) return;
                HardwareDeviceSessionOutputBase fresh = null;
                int tries;
                lock (_lock)
                {
                    if (_real != null || _closing || _disposed != 0 || now - _lastRetry < RetryTicks) return;
                    _lastRetry = now;
                    tries = ++_retries;
                    HardwareDeviceSessionOutputBase orphan = _orphan;
                    _orphan = null;
                    if (orphan != null)
                    {
                        try { orphan.Dispose(); }
                        catch (Exception error) { Console.Error.WriteLine("[声] 试回设备：释放摘下的真实会话失败（已忽略）：" + error.Message); }
                    }
                    try
                    {
                        IHardwareDeviceSession opened = _owner._real.OpenDeviceSession(IHardwareDeviceDriver.Direction.Output, MemoryManager,
                            RequestedSampleFormat, RequestedSampleRate, RequestedChannelCount);
                        fresh = opened as HardwareDeviceSessionOutputBase;
                        if (fresh == null) { opened?.Dispose(); return; }
                        fresh.SetVolume(_volume);
                        if (_started) fresh.Start();
                    }
                    catch (Exception error)
                    {
                        if (fresh != null) { try { fresh.Dispose(); } catch { } }
                        if (tries == 1) Console.Error.WriteLine($"[声] 无声输出试回设备失败（每 {RetryTicks * 1000 / Stopwatch.Frequency} ms 再试，成功前不再逐次打）：{error.GetType().Name}: {error.Message}");
                        return;
                    }
                    Volatile.Write(ref _real, fresh);
                    _retries = 0;
                }
                _owner.Rearmed();
                Console.Error.WriteLine($"[声] 无声输出试回设备成功（第 {tries} 次试），改回真实输出{(_started ? "、已开播" : "（游戏停着，等它开播）")}");
            }

            // 真实会话上的一次调用；抛异常 = 整个驱动改无声，本次按无声处理（回 false 由调用方走无声分支）
            private bool Try(Action<HardwareDeviceSessionOutputBase> call, string what)
            {
                HardwareDeviceSessionOutputBase real = Volatile.Read(ref _real);
                if (real == null) return false;
                try { call(real); return true; }
                catch (Exception error)
                {
                    _owner.GoSilent(error, what);
                    return false;
                }
            }

            // 每帧都走的几样（送 / 登记 / 撤回 / 查缓冲）带参数：参数走泛型、委托用静态 lambda，不为每次调用建闭包（D-GCAL：Mac 稳态 15% 托管分配在这里）
            private bool Try<TA>(TA arg, Action<HardwareDeviceSessionOutputBase, TA> call, string what)
            {
                HardwareDeviceSessionOutputBase real = Volatile.Read(ref _real);
                if (real == null) return false;
                try { call(real, arg); return true; }
                catch (Exception error)
                {
                    _owner.GoSilent(error, what);
                    return false;
                }
            }

            private bool Try<TA, TR>(TA arg, Func<HardwareDeviceSessionOutputBase, TA, TR> call, string what, out TR result)
            {
                result = default;
                HardwareDeviceSessionOutputBase real = Volatile.Read(ref _real);
                if (real == null) return false;
                try { result = call(real, arg); return true; }
                catch (Exception error)
                {
                    _owner.GoSilent(error, what);
                    return false;
                }
            }

            public override void Start() { lock (_lock) _started = true; Try(s => s.Start(), "开始播放失败"); }
            public override void Stop() { lock (_lock) _started = false; Try(s => s.Stop(), "暂停失败"); }
            public override void PrepareToClose() { lock (_lock) _closing = true; Try(s => s.PrepareToClose(), "关闭前准备失败"); }

            public override void QueueBuffer(AudioBuffer buffer)
            {
                if (Volatile.Read(ref _real) == null) TryRearm();
                if (Try(buffer, static (s, b) => s.QueueBuffer(b), "送缓冲失败")) return;
                lock (_lock) _acc += GetSampleCount(buffer);
                _owner.GetUpdateRequiredEvent().Set();   // 同 Ryujinx 哑会话：交来即播完，叫醒音频系统回收
            }

            public override bool RegisterBuffer(AudioBuffer buffer)
            {
                if (Try(buffer, static (s, b) => s.RegisterBuffer(b), "登记缓冲失败", out bool ok)) return ok;
                return base.RegisterBuffer(buffer);
            }

            public override void UnregisterBuffer(AudioBuffer buffer)
            {
                if (Try(buffer, static (s, b) => s.UnregisterBuffer(b), "撤回缓冲失败")) return;
                HardwareDeviceSessionOutputBase orphan = _orphan;   // 改无声前登记在真实会话里的缓冲：照样还给它的样本队列
                if (orphan != null) { try { orphan.UnregisterBuffer(buffer); } catch { } }
            }

            public override bool WasBufferFullyConsumed(AudioBuffer buffer)
            {
                if (Try(buffer, static (s, b) => s.WasBufferFullyConsumed(b), "查缓冲失败", out bool consumed)) return consumed;
                return true;
            }

            public override void SetVolume(float volume)
            {
                _volume = volume;
                Try(s => s.SetVolume(volume), "设音量失败");
            }

            public override float GetVolume()
            {
                float volume = _volume;
                Try(s => volume = s.GetVolume(), "读音量失败");
                return volume;
            }

            public override ulong GetPlayedSampleCount()
            {
                HardwareDeviceSessionOutputBase real;
                ulong acc;
                lock (_lock) { real = _real; acc = _acc; }
                if (real == null) return acc;
                try { return acc + real.GetPlayedSampleCount(); }
                catch (Exception error)
                {
                    _owner.GoSilent(error, "读播放进度失败");
                    lock (_lock) return _acc;
                }
            }

            public override void Dispose()
            {
                if (Interlocked.Exchange(ref _disposed, 1) != 0) return;
                _owner._sessions.TryRemove(this, out _);
                HardwareDeviceSessionOutputBase real;
                lock (_lock) { real = _real ?? _orphan; _real = null; _orphan = null; }
                if (real == null) return;
                try { real.Dispose(); }
                catch (Exception error)
                {
                    // 正常路径的释放失败照旧往上报；已经无声的会话（设备已经没了）释放失败只记一行
                    if (!_owner.Silent) throw;
                    Console.Error.WriteLine("[声] 无声输出后释放真实会话失败（已忽略）：" + error.Message);
                }
            }
        }
    }
}
