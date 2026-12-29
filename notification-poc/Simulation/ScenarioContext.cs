using NotificationPoc.Model;

namespace NotificationPoc.Simulation;

/// <summary>一个场景独占一套离线环境，场景之间不共享状态。</summary>
public sealed class ScenarioContext
{
    public SettingsStore Settings { get; } = new();

    public WpnStore Store { get; } = new();

    public VirtualClock Clock { get; } = new();

    /// <summary>投递一条合成通知。suppressPopup 仅用于反面案例。</summary>
    public StoredToast Send(SyntheticSource source, string title, bool suppressPopup = false)
        => Store.Deliver(source, Settings, title, suppressPopup);

    /// <summary>该来源自己的历史计数（按 AUMID 过滤，不是全量）。</summary>
    public int History(SyntheticSource source) => Store.CountHistory(source, Settings);

    public bool BannersShown(SyntheticSource source) => Settings.Find(source).BannersEnabled;
}
