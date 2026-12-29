using NotificationPoc.Model;

namespace NotificationPoc.Simulation;

public sealed record ListenerStep(ListenerStepKind Kind, int CardsPosted = 0, int Withdrawn = 0, string? Detail = null);

/// <summary>停止监听的实测结果。RestoreObservedAtStopEntry 在“开始等监听线程退出”的那一刻采样。</summary>
public sealed record ListenerStop(long WaitedMs, bool Joined, bool RestoreObservedAtStopEntry);

/// <summary>
/// 照 native/core/shell/notification_listener.cpp 的行为写的离线镜像：
/// 首轮（以及失权恢复后）只记录现状、不补卡片；失权后每 30 秒复查一次；
/// 读失败按 1s、2s、4s…60s 退避；中心里的消息消失时只撤销“已出过卡”的那几条。
/// 它只做“读中心 → 出卡片”，与横幅无关：横幅由 Windows 按来源开关决定。
/// </summary>
public sealed class ListenerSim(WpnStore store, VirtualClock clock)
{
    public const long AccessRecheckMs = 30_000;
    public const long MaxBackoffMs = 60_000;

    /// <summary>工作线程响应停止信号并退出所需的时间（模型值，非实测）。</summary>
    public const long ExitLatencyMs = 150;

    readonly record struct Seen(string Title, bool Posted);
    readonly Dictionary<int, Seen> _seen = [];
    bool _first = true;
    bool _deniedReported;
    bool _stopped;
    int _failures;
    long _lastPollAt;
    long _lastAccessCheckAt;

    public NotificationAccess Access { get; private set; } = NotificationAccess.Allowed;

    public bool Stopped => _stopped;

    /// <summary>累计发出的卡片数；用于验证“首轮不补卡”和“失败不重复”。</summary>
    public int CardsPosted { get; private set; }

    /// <summary>累计撤销的卡片数；用于区分“消息被清掉”和“退出”。</summary>
    public int CardsWithdrawn { get; private set; }

    /// <summary>接下来几次读通知中心失败（模拟通知平台不可用）。</summary>
    public int FailReads { get; set; }

    public IReadOnlyCollection<int> CardIds => _seen.Where(kv => kv.Value.Posted).Select(kv => kv.Key).ToList();

    /// <summary>模拟用户在设置里授予/撤销通知访问权限。系统设置变化，工具不写这里。</summary>
    public void SimulateAccess(NotificationAccess access)
    {
        if (Access != access)
            _deniedReported = false;
        Access = access;
    }

    /// <summary>模拟监听线程在 join 时卡住：停止信号送不到，只能等到 join 超时。</summary>
    public bool HangOnJoin { get; set; }

    /// <summary>已发出停止请求（线程可能还在跑）。</summary>
    public bool StopRequested { get; private set; }

    /// <summary>
    /// 停止监听并等待工作线程退出：先发停止信号，再按虚拟时钟等 join。
    /// 正常时等 ExitLatencyMs；卡住时等满 joinTimeoutMs 并如实报告没等到。
    /// probe 在“开始等”的那一刻采样，用来证明调用方在等之前是否已经完成任务。
    /// </summary>
    public ListenerStop StopWaiting(Func<bool> probe, long joinTimeoutMs)
    {
        ArgumentNullException.ThrowIfNull(probe);
        ArgumentOutOfRangeException.ThrowIfNegativeOrZero(joinTimeoutMs);

        StopRequested = true;
        var restoreObserved = probe(); // 停止入口快照：调用方此刻本应已经恢复完

        if (HangOnJoin)
        {
            clock.Advance(joinTimeoutMs);
            return new ListenerStop(joinTimeoutMs, Joined: false, restoreObserved);
        }

        clock.Advance(ExitLatencyMs);
        _stopped = true;
        return new ListenerStop(ExitLatencyMs, Joined: true, restoreObserved);
    }

    public ListenerStep Poll()
    {
        if (_stopped)
            return new ListenerStep(ListenerStepKind.Stopped, Detail: "监听已退出");

        var now = clock.NowMs;

        if (Access != NotificationAccess.Allowed)
        {
            if (_deniedReported && now - _lastAccessCheckAt < AccessRecheckMs)
                return new ListenerStep(ListenerStepKind.AccessDeniedWaiting, Detail: $"{AccessRecheckMs / 1000} 秒节流内，不重复查权限");
            _lastAccessCheckAt = now;
            _deniedReported = true;
            MirrorStopped();
            return new ListenerStep(ListenerStepKind.AccessDenied, Detail: "撤销可用状态并停止镜像");
        }

        if (_failures > 0 && now - _lastPollAt < BackoffMs(_failures))
            return new ListenerStep(ListenerStepKind.BackoffWaiting, Detail: $"第 {_failures} 次失败后退避 {BackoffMs(_failures)} ms");

        _lastPollAt = now;

        if (FailReads > 0)
        {
            --FailReads;
            ++_failures;
            return new ListenerStep(ListenerStepKind.ReadFailed, Detail: $"第 {_failures} 次连续失败");
        }
        _failures = 0;

        var toasts = store.Center.ToList();
        if (_first)
        {
            _seen.Clear();
            foreach (var t in toasts)
                _seen[t.Id] = new Seen(t.Title, false);
            _first = false;
            _lastAccessCheckAt = now;
            return new ListenerStep(ListenerStepKind.Baseline, Detail: $"既有 {toasts.Count} 条只记录，不补卡");
        }

        var current = new Dictionary<int, Seen>(toasts.Count);
        var posted = 0;
        foreach (var t in toasts)
        {
            if (_seen.TryGetValue(t.Id, out var old) && old.Title == t.Title)
            {
                current[t.Id] = old;
                continue;
            }
            current[t.Id] = new Seen(t.Title, true);
            ++posted;
            ++CardsPosted;
        }

        var withdrawn = _seen.Count(kv => kv.Value.Posted && !current.ContainsKey(kv.Key));
        CardsWithdrawn += withdrawn;
        _seen.Clear();
        foreach (var kv in current)
            _seen[kv.Key] = kv.Value;
        _lastAccessCheckAt = now;

        if (posted == 0 && withdrawn == 0)
            return new ListenerStep(ListenerStepKind.Idle);
        return new ListenerStep(posted > 0 ? ListenerStepKind.Posted : ListenerStepKind.Withdrawn, posted, withdrawn);
    }

    /// <summary>Atrium 失权时清空 seen、回到“首轮”，恢复后不补历史卡片。</summary>
    void MirrorStopped()
    {
        _seen.Clear();
        _first = true;
        _failures = 0;
    }

    public static long BackoffMs(int failures) => failures <= 0 ? 0 : Math.Min(1000L << Math.Min(failures - 1, 6), MaxBackoffMs);
}
