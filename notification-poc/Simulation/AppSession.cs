using NotificationPoc.Model;

namespace NotificationPoc.Simulation;

/// <summary>
/// Atrium 侧的最小用法：启动时先处理上次残留的恢复记录；退出时先恢复横幅，再停监听。
/// 没有全局勿扰、AutoPlay、任务栏等路径，只有“单来源横幅 + 监听”。
///
/// 退出顺序是有意的：真实实现在退出时 join 监听线程，一旦它卡住，把恢复排在 join 之后
/// 就永远走不到恢复。这里的 StopWaiting 也按真实语义等 join，不是立即返回，
/// 并在“开始等”的一刻采样横幅是否已经还原。
/// </summary>
public sealed class AppSession(SettingsStore settings, WpnStore store, VirtualClock clock)
{
    /// <summary>退出时等监听线程的上限；超过就放弃等待但继续退出。</summary>
    public const long JoinTimeoutMs = 5_000;

    public BannerGuard Guard { get; } = new(settings);

    public ListenerSim Listener { get; } = new(store, clock);

    /// <summary>启动时处理残留记录的结果；null 表示没有残留。</summary>
    public RestoreOutcome? RecoveredOnStart { get; private set; }

    /// <summary>退出时的恢复结果。</summary>
    public RestoreOutcome? RestoredOnExit { get; private set; }

    public bool Exited { get; private set; }

    /// <summary>退出时监听线程是否真的停了。false 表示等超时，线程可能还在跑。</summary>
    public bool ListenerStoppedOnExit { get; private set; }

    /// <summary>正常退出路径的停止结果（含停止入口快照）。</summary>
    public ListenerStop? StopResult { get; private set; }

    /// <summary>逆序负例的停止结果，只用于证明 L 的断言能识别错误顺序。</summary>
    public ListenerStop? ReversedStopResult { get; private set; }

    /// <summary>逆序负例的恢复结果。</summary>
    public RestoreOutcome? ReversedRestore { get; private set; }

    public void Start()
    {
        if (settings.Hold is not null)
            RecoveredOnStart = Guard.RestoreBanners();
    }

    /// <summary>正常顺序：先恢复横幅，再等监听线程退出。</summary>
    public void Exit()
    {
        if (Exited)
            return;
        Exited = true;

        var held = Guard.Hold;
        RestoredOnExit = Guard.RestoreBanners();

        StopResult = Listener.StopWaiting(() => BannerMatchesHold(held), JoinTimeoutMs);
        ListenerStoppedOnExit = Listener.Stopped;
    }

    /// <summary>
    /// 逆序负例：先等监听退出，再恢复。只用于验证 L 的判据确实能分辨顺序，不是可用路径。
    /// 这里等满超时后仍会继续恢复；真实实现若是不带超时的 join，监听卡住就永远走不到恢复。
    /// </summary>
    public void ExitReversedForProbe()
    {
        if (Exited)
            return;
        Exited = true;

        var held = Guard.Hold;
        ReversedStopResult = Listener.StopWaiting(() => BannerMatchesHold(held), JoinTimeoutMs);
        ReversedRestore = Guard.RestoreBanners();
        ListenerStoppedOnExit = Listener.Stopped;
    }

    /// <summary>停止入口快照的判据：被接管的来源已经回到记录里的原值（或本来就不需要恢复）。</summary>
    bool BannerMatchesHold(BannerHold? held)
        => held is null || settings.Find(held.AppUserModelId).BannersEnabled == held.PreviousBannersEnabled;
}
