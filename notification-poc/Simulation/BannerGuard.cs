using NotificationPoc.Model;

namespace NotificationPoc.Simulation;

/// <summary>
/// 只关“一个合成来源”的横幅，并记录原值以便退出时恢复。
///
/// 与 Atrium 现有 hideBanners 的差别是有意的：hideBanners 把系统勿扰切到 AlarmsOnly，
/// 会压掉所有应用的横幅（还给 AutoPlay 单独关横幅）。这里只写单个来源的横幅开关：
/// 不碰全局勿扰、不碰其它来源，也不用逐条 SuppressPopup 冒充“来源横幅关闭”。
/// </summary>
public sealed class BannerGuard(SettingsStore settings)
{
    public BannerHold? Hold => settings.Hold;

    public BannerApplyOutcome HideBanners(SyntheticSource source)
    {
        if (!SyntheticSource.IsSynthetic(source.AppUserModelId))
            return BannerApplyOutcome.ForeignSource;

        if (settings.Hold is { } held)
            return held.AppUserModelId == source.AppUserModelId ? BannerApplyOutcome.AlreadyOwned : BannerApplyOutcome.AnotherHoldActive;

        var target = settings.Find(source);
        if (!target.BannersEnabled)
            return BannerApplyOutcome.AlreadyOff; // 本来就是关的：不接管，退出时也不该替用户打开

        if (!settings.ServiceAvailable)
            return BannerApplyOutcome.ServiceUnavailable;

        var hold = new BannerHold(source.AppUserModelId, target.BannersEnabled);
        if (!settings.TrySaveHold(hold))
            return BannerApplyOutcome.RecordSaveFailed;

        if (settings.TryWriteBanners(target, false))
            return BannerApplyOutcome.Applied;

        _ = settings.TryClearHold(); // 记录已成但未生效：回滚，避免下次误恢复
        return BannerApplyOutcome.WriteFailed;
    }

    /// <summary>按记录恢复。用户在我们持有期间自己改过时，保留用户的选择。</summary>
    public RestoreOutcome RestoreBanners()
    {
        if (settings.Hold is not { } hold)
            return RestoreOutcome.NothingRecorded;

        if (!SyntheticSource.IsSynthetic(hold.AppUserModelId))
            return RestoreOutcome.ForeignSourceIgnored;

        var source = settings.Find(hold.AppUserModelId);
        if (source.BannersEnabled)
        {
            // 用户已经自己打开了横幅（或写入从未生效）：记录作废，不再写任何东西。
            _ = settings.TryClearHold();
            return RestoreOutcome.LeftUserChoice;
        }

        if (!settings.TryWriteBanners(source, hold.PreviousBannersEnabled))
            return RestoreOutcome.Deferred;

        _ = settings.TryClearHold();
        return RestoreOutcome.Restored;
    }
}
