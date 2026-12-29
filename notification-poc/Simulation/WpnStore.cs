using NotificationPoc.Model;

namespace NotificationPoc.Simulation;

/// <summary>通知中心里的一条合成消息。Banner 记录投递当时屏幕上的结果。</summary>
public sealed record StoredToast(int Id, string AppUserModelId, string Title, BannerOutcome Banner);

/// <summary>
/// Windows 通知平台与通知中心的最小模型。
///
/// 两件事必须分开：
///   1. 横幅是否出现 —— 由“来源横幅开关 / 全局勿扰 / 单条 SuppressPopup”决定，属显示层；
///   2. 消息是否留存 —— 由来源总开关决定，关闭单个来源的横幅不会影响这里。
/// </summary>
public sealed class WpnStore
{
    readonly List<StoredToast> _center = [];
    int _nextId = 1;

    public IReadOnlyList<StoredToast> Center => _center;

    public StoredToast Deliver(SyntheticSource source, SettingsStore settings, string title, bool suppressPopup = false)
    {
        var own = settings.Find(source);
        var banner =
            settings.GlobalDoNotDisturb ? BannerOutcome.SuppressedByGlobalQuiet
            : suppressPopup ? BannerOutcome.SuppressedBySuppressPopup
            : own.BannersEnabled ? BannerOutcome.Shown
            : BannerOutcome.SuppressedBySourceToggle;

        var toast = new StoredToast(_nextId++, source.AppUserModelId, title, banner);
        _center.Add(toast);
        return toast;
    }

    /// <summary>读取该来源自己的历史计数。查询非合成来源直接失败，避免把全量历史当成本来源的证据。</summary>
    public int CountHistory(SyntheticSource source, SettingsStore settings)
    {
        _ = settings.Find(source);
        return _center.Count(t => string.Equals(t.AppUserModelId, source.AppUserModelId, StringComparison.Ordinal));
    }

    public IReadOnlyList<StoredToast> HistoryOf(SyntheticSource source, SettingsStore settings)
    {
        _ = settings.Find(source);
        return _center.Where(t => string.Equals(t.AppUserModelId, source.AppUserModelId, StringComparison.Ordinal)).ToList();
    }

    /// <summary>用户在中心里清掉某来源的消息，或系统按容量淘汰。</summary>
    public void ClearSource(SyntheticSource source, SettingsStore settings)
    {
        _ = settings.Find(source);
        _center.RemoveAll(t => string.Equals(t.AppUserModelId, source.AppUserModelId, StringComparison.Ordinal));
    }

}
