using NotificationPoc.Model;

namespace NotificationPoc.Simulation;

/// <summary>来源横幅的原值与接管时间，等同 system.json 里 quiet / quietRestore 的来源级版本。</summary>
public sealed record BannerHold(string AppUserModelId, bool PreviousBannersEnabled);

/// <summary>
/// 模拟 Windows 设置的存储。它只认 PoC 自己的合成来源：任何真实 AUMID 都被拒绝，
/// 因此工具即使被误用也碰不到真实来源。所有“写设置”都经过这里，便于注入失败。
/// </summary>
public sealed class SettingsStore
{
    readonly Dictionary<string, SourceSettings> _sources = new(StringComparer.Ordinal);

    public SettingsStore()
    {
        foreach (var source in SyntheticSource.All)
            _sources[source.AppUserModelId] = new SourceSettings(source.AppUserModelId, source.DisplayName);
    }

    /// <summary>通知/设置服务可用。false 时写横幅与写记录都失败。</summary>
    public bool ServiceAvailable { get; set; } = true;

    /// <summary>下一次写恢复记录失败。</summary>
    public bool FailNextHoldSave { get; set; }

    /// <summary>下一次写来源横幅失败。</summary>
    public bool FailNextBannerWrite { get; set; }

    /// <summary>当前持有的恢复记录；工具同时只持有一个来源，避免误碰其他来源。</summary>
    public BannerHold? Hold { get; private set; }

    /// <summary>工具真实写入来源横幅的次数。</summary>
    public int BannerWritesByTool { get; private set; }

    public int HoldSaves { get; private set; }

    /// <summary>用户/系统层面的全局勿扰（设置 → 系统 → 通知）。</summary>
    public bool GlobalDoNotDisturb { get; private set; }

    public SourceSettings Find(SyntheticSource source) => Find(source.AppUserModelId);

    public SourceSettings Find(string appUserModelId)
    {
        if (!SyntheticSource.IsSynthetic(appUserModelId))
            throw new InvalidOperationException($"拒绝访问非 PoC 来源: {appUserModelId}");
        return _sources[appUserModelId];
    }

    /// <summary>
    /// 模拟用户自己在 Windows 设置里打开了全局勿扰，只用来构造“条件不成立”的现场并验证工具会拒绝，
    /// 工具没有任何打开它的路径。
    /// </summary>
    public void SimulateUserGlobalQuiet(bool on) => GlobalDoNotDisturb = on;

    /// <summary>模拟用户自己在设置里改某个来源的横幅开关。不经过工具的写入计数。</summary>
    public void SimulateUserSetsBanners(SyntheticSource source, bool enabled) => Find(source).WriteBanners(enabled);

    /// <summary>模拟系统崩溃/强杀后残留在磁盘上的记录（下次启动应先恢复）。</summary>
    public void SimulateLeftoverHold(SyntheticSource source, bool previousBannersEnabled)
        => Hold = new BannerHold(source.AppUserModelId, previousBannersEnabled);

    internal bool TrySaveHold(BannerHold hold)
    {
        if (!ServiceAvailable || FailNextHoldSave)
        {
            FailNextHoldSave = false;
            return false;
        }
        Hold = hold;
        ++HoldSaves;
        return true;
    }

    internal bool TryClearHold()
    {
        if (Hold is null)
            return true;
        if (!ServiceAvailable)
            return false;
        Hold = null;
        return true;
    }

    internal bool TryWriteBanners(SourceSettings source, bool enabled)
    {
        if (!ServiceAvailable || FailNextBannerWrite)
        {
            FailNextBannerWrite = false;
            return false;
        }
        if (source.BannersEnabled == enabled)
            return true;
        source.WriteBanners(enabled);
        ++BannerWritesByTool;
        return true;
    }
}
