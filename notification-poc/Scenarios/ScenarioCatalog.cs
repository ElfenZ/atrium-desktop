using NotificationPoc.Model;
using NotificationPoc.Simulation;

namespace NotificationPoc.Scenarios;

/// <summary>
/// 全部离线场景。只使用合成来源、内存中的设置与通知中心；
/// 不发送通知、不注册 AUMID、不写注册表、不读用户通知，也没有在线模式。
/// </summary>
public static class ScenarioCatalog
{
    public static IReadOnlyList<Scenario> All { get; } =
    [
        ControlBannerShows(),
        TargetBannerOffKeepsCenter(),
        SuppressPopupIsNotEquivalent(),
        ExitRestoresBanner(),
        UserSettingWinsOnExit(),
        ListenerAccessDenied(),
        ListenerReadFailureBackoff(),
        GlobalQuietBlocksConclusion(),
        ForeignSourceRefused(),
        CrashLeftoverRecovered(),
        SourcesStayIsolated(),
        ExitRestoreIndependentOfListener(),
    ];

    /// <summary>自测的期望状态：除“条件不成立”的 H 外都应 PASS。</summary>
    public static IReadOnlyDictionary<string, ScenarioStatus> ExpectedStatuses { get; } =
        new Dictionary<string, ScenarioStatus>(StringComparer.Ordinal)
        {
            ["A-control-toast"] = ScenarioStatus.Pass,
            ["B-target-banner-off"] = ScenarioStatus.Pass,
            ["C-suppresspopup-insufficient"] = ScenarioStatus.Pass,
            ["D-exit-restore"] = ScenarioStatus.Pass,
            ["E-user-setting-wins"] = ScenarioStatus.Pass,
            ["F-access-denied"] = ScenarioStatus.Pass,
            ["G-read-failure-backoff"] = ScenarioStatus.Pass,
            ["H-global-quiet-blocked"] = ScenarioStatus.Blocked,
            ["I-foreign-source-refused"] = ScenarioStatus.Pass,
            ["J-crash-leftover"] = ScenarioStatus.Pass,
            ["K-source-isolation"] = ScenarioStatus.Pass,
            ["L-exit-independent-of-join"] = ScenarioStatus.Pass,
        };

    /// <summary>A. 对照：普通 Toast 出横幅、进中心、监听出卡，首轮不补历史。</summary>
    static Scenario ControlBannerShows() => new(
        "A-control-toast",
        "对照组：普通 Toast",
        "环境本身能把合成来源的消息显示成横幅，并留在通知中心吗？",
        ctx =>
        {
            var b = new ScenarioBuilder("A-control-toast", "对照组：普通 Toast", "环境本身能把合成来源的消息显示成横幅，并留在通知中心吗？");
            var session = new AppSession(ctx.Settings, ctx.Store, ctx.Clock);
            session.Start();
            var first = session.Listener.Poll();

            var toast = ctx.Send(SyntheticSource.Control, "control banner 1");

            b.Condition("合成来源横幅开关", "开", ctx.BannersShown(SyntheticSource.Control) ? "开" : "关", ctx.BannersShown(SyntheticSource.Control));
            b.Condition("全局勿扰", "关", ctx.Settings.GlobalDoNotDisturb ? "开" : "关", !ctx.Settings.GlobalDoNotDisturb);
            b.Expect("首轮读取", ListenerStepKind.Baseline, first.Kind);
            b.Expect("横幅", BannerOutcome.Shown, toast.Banner);
            b.Expect("该来源历史计数", 1, ctx.History(SyntheticSource.Control));

            var second = session.Listener.Poll();
            b.Expect("第二次读取", ListenerStepKind.Posted, second.Kind);
            b.Expect("新出卡片数", 1, second.CardsPosted);
            b.Expect("累计卡片数（首轮不补历史）", 1, session.Listener.CardsPosted);

            session.Exit();
            b.Note("对照成立：横幅和中心留存是两个独立层，后面只改来源横幅开关这一项。");
            return b.Build();
        });

    /// <summary>B. 只关该来源横幅：无横幅、仍在中心、监听照常出卡，别的来源不受影响。</summary>
    static Scenario TargetBannerOffKeepsCenter() => new(
        "B-target-banner-off",
        "实验组：仅关闭该来源横幅",
        "关闭单个来源的横幅后，消息是否仍进通知中心并被监听读到？",
        ctx =>
        {
            var b = new ScenarioBuilder("B-target-banner-off", "实验组：仅关闭该来源横幅", "关闭单个来源的横幅后，消息是否仍进通知中心并被监听读到？");
            var session = new AppSession(ctx.Settings, ctx.Store, ctx.Clock);

            // 先放两个对照来源的基线消息，首轮只记录，避免被算成新卡。
            var controlBefore = ctx.Send(SyntheticSource.Control, "control before");
            var bystanderBefore = ctx.Send(SyntheticSource.Bystander, "bystander before");
            session.Start();
            var baseline = session.Listener.Poll();

            var applied = session.Guard.HideBanners(SyntheticSource.Target);
            var target = ctx.Send(SyntheticSource.Target, "target 1");
            var controlAfter = ctx.Send(SyntheticSource.Control, "control after");
            var bystanderAfter = ctx.Send(SyntheticSource.Bystander, "bystander after");

            b.Condition("全局勿扰", "关", ctx.Settings.GlobalDoNotDisturb ? "开" : "关", !ctx.Settings.GlobalDoNotDisturb);
            b.Expect("首轮读取", ListenerStepKind.Baseline, baseline.Kind);
            b.Expect("关闭横幅的结果", BannerApplyOutcome.Applied, applied);
            b.Expect("该来源横幅开关", false, ctx.BannersShown(SyntheticSource.Target));
            b.Expect("target 横幅", BannerOutcome.SuppressedBySourceToggle, target.Banner);
            b.Expect("target 历史计数", 1, ctx.History(SyntheticSource.Target));
            b.Expect("control 横幅（改动前后）", $"{controlBefore.Banner},{controlAfter.Banner}", $"{BannerOutcome.Shown},{BannerOutcome.Shown}");
            b.Expect("bystander 横幅（改动前后）", $"{bystanderBefore.Banner},{bystanderAfter.Banner}", $"{BannerOutcome.Shown},{BannerOutcome.Shown}");
            b.Expect("control 历史计数", 2, ctx.History(SyntheticSource.Control));
            b.Expect("bystander 历史计数", 2, ctx.History(SyntheticSource.Bystander));

            var step = session.Listener.Poll();
            b.Expect("无横幅消息仍出卡", 3, step.CardsPosted);
            b.Expect("累计卡片数", 3, session.Listener.CardsPosted);
            b.Expect("工具写入横幅次数", 1, ctx.Settings.BannerWritesByTool);

            session.Exit();
            b.Note("只写了 target 的横幅开关；全局勿扰、control 与 bystander 的来源开关都没动。");
            return b.Build();
        });

    /// <summary>C. 反面案例：SuppressPopup 不能代替来源横幅开关。</summary>
    static Scenario SuppressPopupIsNotEquivalent() => new(
        "C-suppresspopup-insufficient",
        "反面案例：SuppressPopup 不等于来源横幅关闭",
        "用 SuppressPopup 压掉一条横幅，能证明“只关该来源横幅”吗？",
        ctx =>
        {
            var b = new ScenarioBuilder("C-suppresspopup-insufficient", "反面案例：SuppressPopup 不等于来源横幅关闭", "用 SuppressPopup 压掉一条横幅，能证明“只关该来源横幅”吗？");
            var one = ctx.Send(SyntheticSource.Target, "suppressed 1", suppressPopup: true);
            var two = ctx.Send(SyntheticSource.Target, "suppressed 2");

            b.Condition("该来源横幅开关", "开（未改动）", ctx.BannersShown(SyntheticSource.Target) ? "开" : "关", ctx.BannersShown(SyntheticSource.Target));
            b.Expect("第一条横幅", BannerOutcome.SuppressedBySuppressPopup, one.Banner);
            b.Expect("第二条横幅照常出现", BannerOutcome.Shown, two.Banner);
            b.Expect("历史计数", 2, ctx.History(SyntheticSource.Target));
            b.Expect("工具写入横幅次数", 0, ctx.Settings.BannerWritesByTool);
            b.Note("结论：SuppressPopup 只压单条，来源开关不变；一期验证必须改来源开关，不能用它代打。");
            return b.Build();
        });

    /// <summary>D. 退出恢复：写回原值；原本已关闭的不接管。</summary>
    static Scenario ExitRestoresBanner() => new(
        "D-exit-restore",
        "退出恢复",
        "关横幅后退出，是否恢复该来源原来的值？原本已关闭的会不会被误开？",
        ctx =>
        {
            var b = new ScenarioBuilder("D-exit-restore", "退出恢复", "关横幅后退出，是否恢复该来源原来的值？原本已关闭的会不会被误开？");
            var session = new AppSession(ctx.Settings, ctx.Store, ctx.Clock);
            session.Start();

            var applied = session.Guard.HideBanners(SyntheticSource.Target);
            var hold = session.Guard.Hold;
            session.Exit();
            var afterExit = ctx.Send(SyntheticSource.Target, "after exit");

            b.Expect("关闭横幅的结果", BannerApplyOutcome.Applied, applied);
            b.Expect("记录指向的来源", SyntheticSource.Target.AppUserModelId, hold?.AppUserModelId ?? "(none)");
            b.Expect("记录里的原值", true, hold?.PreviousBannersEnabled ?? false);
            b.Expect("退出恢复结果", RestoreOutcome.Restored, session.RestoredOnExit ?? RestoreOutcome.NothingRecorded);
            b.Expect("退出后横幅开关", true, ctx.BannersShown(SyntheticSource.Target));
            b.Expect("退出后再投递的横幅", BannerOutcome.Shown, afterExit.Banner);
            b.Expect("退出后恢复记录已清空", true, session.Guard.Hold is null);

            // 用户本来就关掉的来源：不接管，退出时也不替用户打开。
            ctx.Settings.SimulateUserSetsBanners(SyntheticSource.Bystander, false);
            var second = new AppSession(ctx.Settings, ctx.Store, ctx.Clock);
            second.Start();
            var alreadyOff = second.Guard.HideBanners(SyntheticSource.Bystander);
            second.Exit();
            b.Expect("原本已关闭时的接管结果", BannerApplyOutcome.AlreadyOff, alreadyOff);
            b.Expect("退出后仍是关闭", false, ctx.BannersShown(SyntheticSource.Bystander));
            b.Expect("没有产生新记录", true, second.Guard.Hold is null);

            b.Note("恢复只写回被接管的那一个来源，且只在它仍是“关”时写，避免覆盖用户后来的选择。");
            return b.Build();
        });

    /// <summary>E. 用户在我们持有期间改了设置：以用户为准。</summary>
    static Scenario UserSettingWinsOnExit() => new(
        "E-user-setting-wins",
        "用户设置冲突",
        "关横幅期间用户自己在设置里改动，退出时会不会覆盖用户？",
        ctx =>
        {
            var b = new ScenarioBuilder("E-user-setting-wins", "用户设置冲突", "关横幅期间用户自己在设置里改动，退出时会不会覆盖用户？");
            var session = new AppSession(ctx.Settings, ctx.Store, ctx.Clock);
            session.Start();
            session.Guard.HideBanners(SyntheticSource.Target);

            ctx.Settings.SimulateUserSetsBanners(SyntheticSource.Target, true);
            session.Exit();

            b.Expect("退出结果", RestoreOutcome.LeftUserChoice, session.RestoredOnExit ?? RestoreOutcome.NothingRecorded);
            b.Expect("用户打开的横幅保持不变", true, ctx.BannersShown(SyntheticSource.Target));
            b.Expect("恢复记录已作废", true, session.Guard.Hold is null);
            b.Expect("工具写入横幅次数（只有关的那一次）", 1, ctx.Settings.BannerWritesByTool);

            var session2 = new AppSession(ctx.Settings, ctx.Store, ctx.Clock);
            session2.Start();
            ctx.Settings.SimulateUserSetsBanners(SyntheticSource.Bystander, false);
            var outcome = session2.Guard.HideBanners(SyntheticSource.Bystander);
            session2.Exit();
            b.Expect("用户已关闭时的接管结果", BannerApplyOutcome.AlreadyOff, outcome);
            b.Expect("退出后仍是用户关的", false, ctx.BannersShown(SyntheticSource.Bystander));

            b.Note("规则：只在“我们关的、现在仍是关的”情况下写回；用户改过就不写。");
            return b.Build();
        });

    /// <summary>F. 监听失权：停止出卡，恢复后重新基线不补历史；横幅与中心照旧。</summary>
    static Scenario ListenerAccessDenied() => new(
        "F-access-denied",
        "监听失权",
        "撤销通知访问后监听是否停止、恢复后是否补历史卡片？来源横幅与中心留存是否照旧？",
        ctx =>
        {
            var b = new ScenarioBuilder("F-access-denied", "监听失权", "撤销通知访问后监听是否停止、恢复后是否补历史卡片？来源横幅与中心留存是否照旧？");
            var session = new AppSession(ctx.Settings, ctx.Store, ctx.Clock);
            session.Start();
            session.Listener.Poll();

            session.Guard.HideBanners(SyntheticSource.Target);
            ctx.Send(SyntheticSource.Target, "before revoke");
            var cardBefore = session.Listener.Poll();

            session.Listener.SimulateAccess(NotificationAccess.Denied);
            var denied = session.Listener.Poll();
            var whileDenied = ctx.Send(SyntheticSource.Target, "while denied");
            var throttled = session.Listener.Poll();
            ctx.Clock.Advance(ListenerSim.AccessRecheckMs);
            var rechecked = session.Listener.Poll();

            b.Condition("全局勿扰", "关", ctx.Settings.GlobalDoNotDisturb ? "开" : "关", !ctx.Settings.GlobalDoNotDisturb);
            b.Expect("失权前出卡", ListenerStepKind.Posted, cardBefore.Kind);
            b.Expect("失权时状态", ListenerStepKind.AccessDenied, denied.Kind);
            b.Expect("节流内不重复查权限", ListenerStepKind.AccessDeniedWaiting, throttled.Kind);
            b.Expect("30 秒后再查仍失权", ListenerStepKind.AccessDenied, rechecked.Kind);
            b.Expect("失权期间累计卡片", 1, session.Listener.CardsPosted);
            b.Expect("失权期间横幅（来源开关仍关）", BannerOutcome.SuppressedBySourceToggle, whileDenied.Banner);
            b.Expect("失权期间仍在中心", 2, ctx.History(SyntheticSource.Target));

            session.Listener.SimulateAccess(NotificationAccess.Allowed);
            var resumed = session.Listener.Poll();
            var cardsAfterResume = session.Listener.CardsPosted;
            var afterResume = ctx.Send(SyntheticSource.Target, "after resume");
            var next = session.Listener.Poll();

            b.Expect("恢复权限后第一轮", ListenerStepKind.Baseline, resumed.Kind);
            b.Expect("恢复那一轮发出的卡片数", 0, resumed.CardsPosted);
            b.Expect("恢复后不补失权期间的卡片", 1, cardsAfterResume);
            b.Expect("恢复后新消息出卡", ListenerStepKind.Posted, next.Kind);
            b.Expect("恢复后累计卡片", 2, session.Listener.CardsPosted);
            b.Expect("恢复后横幅仍按来源开关", BannerOutcome.SuppressedBySourceToggle, afterResume.Banner);
            b.Expect("恢复后计数", 3, ctx.History(SyntheticSource.Target));

            session.Exit();
            b.Expect("退出恢复", RestoreOutcome.Restored, session.RestoredOnExit ?? RestoreOutcome.NothingRecorded);
            b.Note("失权只影响 Atrium 卡片，不影响 Windows 横幅与中心；所以“关闭来源横幅”的验证不依赖监听权限。");
            return b.Build();
        });

    /// <summary>G. 读失败退避：1s、2s、4s 递增；恢复后不重复出卡。</summary>
    static Scenario ListenerReadFailureBackoff() => new(
        "G-read-failure-backoff",
        "读取失败与退避",
        "读通知中心失败时是否按指数退避、恢复后是否重复出卡？",
        ctx =>
        {
            var b = new ScenarioBuilder("G-read-failure-backoff", "读取失败与退避", "读通知中心失败时是否按指数退避、恢复后是否重复出卡？");
            var session = new AppSession(ctx.Settings, ctx.Store, ctx.Clock);
            session.Start();
            session.Listener.Poll();

            session.Listener.FailReads = 3;
            var first = session.Listener.Poll();
            var tooSoon = session.Listener.Poll();
            ctx.Clock.Advance(1_000);
            var second = session.Listener.Poll();
            ctx.Clock.Advance(2_000);
            var third = session.Listener.Poll();
            ctx.Clock.Advance(4_000);
            var recovered = session.Listener.Poll();

            b.Expect("第一次失败", ListenerStepKind.ReadFailed, first.Kind);
            b.Expect("退避内不重试", ListenerStepKind.BackoffWaiting, tooSoon.Kind);
            b.Expect("1s 后第二次失败", ListenerStepKind.ReadFailed, second.Kind);
            b.Expect("2s 后第三次失败", ListenerStepKind.ReadFailed, third.Kind);
            // 读失败不重置基线（只有失权才会回到首轮），所以恢复那一轮是普通的增量读取、无新卡。
            b.Expect("4s 后恢复读取", ListenerStepKind.Idle, recovered.Kind);
            b.Expect("恢复那一轮不重复出卡", 0, recovered.CardsPosted);
            b.Expect("退避序列", "1000,2000,4000", string.Join(',', ListenerSim.BackoffMs(1), ListenerSim.BackoffMs(2), ListenerSim.BackoffMs(3)));

            var toast = ctx.Send(SyntheticSource.Control, "after recovery");
            var posted = session.Listener.Poll();
            var again = session.Listener.Poll();
            b.Expect("恢复后新消息", ListenerStepKind.Posted, posted.Kind);
            b.Expect("只出一张卡", 1, posted.CardsPosted);
            b.Expect("无变化时不再出卡", ListenerStepKind.Idle, again.Kind);
            b.Expect("累计卡片数", 1, session.Listener.CardsPosted);
            b.Expect("横幅不受读失败影响", BannerOutcome.Shown, toast.Banner);

            session.Exit();
            b.Note("退避上限 60 秒；连续失败不会让同一批消息重复出卡。");
            return b.Build();
        });

    /// <summary>H. 全局勿扰开着：条件不成立，不能据此归因来源开关。</summary>
    static Scenario GlobalQuietBlocksConclusion() => new(
        "H-global-quiet-blocked",
        "条件不成立：全局勿扰",
        "全局勿扰开着时做对照，能判断来源横幅开关的效果吗？",
        ctx =>
        {
            var b = new ScenarioBuilder("H-global-quiet-blocked", "条件不成立：全局勿扰", "全局勿扰开着时做对照，能判断来源横幅开关的效果吗？");
            ctx.Settings.SimulateUserGlobalQuiet(true);
            var control = ctx.Send(SyntheticSource.Control, "control under global quiet");
            var target = ctx.Send(SyntheticSource.Target, "target under global quiet");

            b.Condition("全局勿扰", "关", "开", !ctx.Settings.GlobalDoNotDisturb);
            b.Expect("对照组横幅", BannerOutcome.SuppressedByGlobalQuiet, control.Banner);
            b.Expect("实验组横幅", BannerOutcome.SuppressedByGlobalQuiet, target.Banner);
            b.Expect("工具写入横幅次数", 0, ctx.Settings.BannerWritesByTool);
            b.Note("判 BLOCKED：两组都无横幅，无法归因于来源开关。工具不会为了做实验去改全局勿扰。");
            return b.Build();
        });

    /// <summary>I. 非 PoC 来源一律拒绝。</summary>
    static Scenario ForeignSourceRefused() => new(
        "I-foreign-source-refused",
        "来源准入",
        "工具会不会读或改不属于 PoC 的其它来源？",
        ctx =>
        {
            var b = new ScenarioBuilder("I-foreign-source-refused", "来源准入", "工具会不会读或改不属于 PoC 的其它来源？");
            var foreign = new SyntheticSource("foreign", "Microsoft.Windows.Explorer", "Explorer");

            var readRefused = Throws(() => ctx.Settings.Find(foreign.AppUserModelId));
            var writeOutcome = new BannerGuard(ctx.Settings).HideBanners(foreign);
            var historyRefused = Throws(() => ctx.History(foreign));

            b.Expect("读外部来源被拒绝", true, readRefused);
            b.Expect("写外部来源被拒绝", BannerApplyOutcome.ForeignSource, writeOutcome);
            b.Expect("按外部来源计数被拒绝", true, historyRefused);
            b.Expect("未留下恢复记录", true, ctx.Settings.Hold is null);
            b.Expect("工具写入横幅次数", 0, ctx.Settings.BannerWritesByTool);
            b.Note("准入只看 AUMID 是否在 Atrium.NotificationPoc. 命名空间内，不按名称或路径猜测。");
            return b.Build();

            static bool Throws(Action action)
            {
                try
                {
                    action();
                    return false;
                }
                catch (InvalidOperationException)
                {
                    return true;
                }
            }
        });

    /// <summary>J. 上次异常退出的残留记录：启动先恢复；服务不可用时保留记录。</summary>
    static Scenario CrashLeftoverRecovered() => new(
        "J-crash-leftover",
        "残留记录与启动恢复",
        "上次没正常退出时，下次启动是否先恢复？“设置服务暂不可用”时是否保留记录？",
        ctx =>
        {
            var b = new ScenarioBuilder("J-crash-leftover", "残留记录与启动恢复", "上次没正常退出时，下次启动是否先恢复？“设置服务暂不可用”时是否保留记录？");
            ctx.Settings.SimulateUserSetsBanners(SyntheticSource.Target, false);
            ctx.Settings.SimulateLeftoverHold(SyntheticSource.Target, previousBannersEnabled: true);

            var session = new AppSession(ctx.Settings, ctx.Store, ctx.Clock);
            session.Start();
            b.Expect("启动恢复结果", RestoreOutcome.Restored, session.RecoveredOnStart ?? RestoreOutcome.NothingRecorded);
            b.Expect("横幅已恢复", true, ctx.BannersShown(SyntheticSource.Target));

            ctx.Settings.ServiceAvailable = false;
            var unavailable = session.Guard.HideBanners(SyntheticSource.Target);
            var afterUnavailable = ctx.Send(SyntheticSource.Target, "service unavailable");
            b.Expect("服务不可用时关横幅", BannerApplyOutcome.ServiceUnavailable, unavailable);
            b.Expect("横幅保持原样", BannerOutcome.Shown, afterUnavailable.Banner);

            // 记录写不进去时也不能先关横幅：否则崩溃后没有任何东西能指回原值。
            ctx.Settings.ServiceAvailable = true;
            ctx.Settings.FailNextHoldSave = true;
            var recordFailed = session.Guard.HideBanners(SyntheticSource.Target);
            b.Expect("记录写失败时的结果", BannerApplyOutcome.RecordSaveFailed, recordFailed);
            b.Expect("记录写失败时不动横幅", true, ctx.BannersShown(SyntheticSource.Target));
            b.Expect("记录写失败时不留记录", true, ctx.Settings.Hold is null);

            var applied = session.Guard.HideBanners(SyntheticSource.Target);
            ctx.Settings.ServiceAvailable = false;
            session.Exit();
            b.Expect("恢复前能关横幅", BannerApplyOutcome.Applied, applied);
            b.Expect("服务不可用时退出恢复延后", RestoreOutcome.Deferred, session.RestoredOnExit ?? RestoreOutcome.NothingRecorded);
            b.Expect("记录保留以便下次重试", true, ctx.Settings.Hold is not null);

            ctx.Settings.ServiceAvailable = true;
            var retry = new AppSession(ctx.Settings, ctx.Store, ctx.Clock);
            retry.Start();
            b.Expect("下次启动重试成功", RestoreOutcome.Restored, retry.RecoveredOnStart ?? RestoreOutcome.NothingRecorded);
            b.Expect("横幅最终恢复", true, ctx.BannersShown(SyntheticSource.Target));
            b.Note("崩溃残留记录在启动时先处理，避免把上一次没恢复带进本次对照。");
            return b.Build();
        });

    /// <summary>K. 来源隔离：计数、卡片、恢复记录都按来源分开。</summary>
    static Scenario SourcesStayIsolated() => new(
        "K-source-isolation",
        "来源隔离与按来源计数",
        "历史计数是否只统计该来源？改一个来源会不会影响别的来源？",
        ctx =>
        {
            var b = new ScenarioBuilder("K-source-isolation", "来源隔离与按来源计数", "历史计数是否只统计该来源？改一个来源会不会影响别的来源？");
            var session = new AppSession(ctx.Settings, ctx.Store, ctx.Clock);
            session.Start();
            session.Listener.Poll();

            ctx.Send(SyntheticSource.Control, "c1");
            ctx.Send(SyntheticSource.Control, "c2");
            session.Guard.HideBanners(SyntheticSource.Target);
            ctx.Send(SyntheticSource.Target, "t1");
            ctx.Send(SyntheticSource.Target, "t2");
            ctx.Send(SyntheticSource.Target, "t3");
            ctx.Send(SyntheticSource.Bystander, "b1");

            b.Expect("control 计数", 2, ctx.History(SyntheticSource.Control));
            b.Expect("target 计数", 3, ctx.History(SyntheticSource.Target));
            b.Expect("bystander 计数", 1, ctx.History(SyntheticSource.Bystander));
            b.Expect("中心总数", 6, ctx.Store.Center.Count);
            b.Expect("target 无横幅", BannerOutcome.SuppressedBySourceToggle, ctx.Store.HistoryOf(SyntheticSource.Target, ctx.Settings)[0].Banner);
            b.Expect("control 有横幅", BannerOutcome.Shown, ctx.Store.HistoryOf(SyntheticSource.Control, ctx.Settings)[0].Banner);

            var firstRead = session.Listener.Poll();
            b.Expect("6 条都出了卡", 6, firstRead.CardsPosted);

            ctx.Store.ClearSource(SyntheticSource.Target, ctx.Settings);
            var withdrawn = session.Listener.Poll();
            b.Expect("清掉 target 后 target 计数", 0, ctx.History(SyntheticSource.Target));
            b.Expect("control 计数不受影响", 2, ctx.History(SyntheticSource.Control));
            b.Expect("bystander 计数不受影响", 1, ctx.History(SyntheticSource.Bystander));
            b.Expect("中心里消失的消息撤销卡片", ListenerStepKind.Withdrawn, withdrawn.Kind);
            b.Expect("只撤销被清掉的那 3 条", 3, withdrawn.Withdrawn);
            b.Expect("其余卡片仍在", 3, session.Listener.CardIds.Count);

            session.Exit();
            b.Expect("退出恢复", RestoreOutcome.Restored, session.RestoredOnExit ?? RestoreOutcome.NothingRecorded);
            b.Note("计数只按 AUMID 过滤；把全量历史当来源计数会让对照失真。");
            return b.Build();
        });

    /// <summary>
    /// L. 正常退出与逆序负例两条路径对拉：
    /// 正常顺序下，停止入口必须等到 join（不是立即返回），且入口快照里横幅已经恢复；
    /// 逆序负例下，同一个快照必须为 false，证明这条判据能分辨顺序。
    /// </summary>
    static Scenario ExitRestoreIndependentOfListener() => new(
        "L-exit-independent-of-join",
        "退出顺序：先恢复再等监听退出",
        "监听线程卡住时横幅能否恢复？停止入口的判据能否分辨恢复与等待的先后？",
        ctx =>
        {
            var b = new ScenarioBuilder("L-exit-independent-of-join", "退出顺序：先恢复再等监听退出", "监听线程卡住时横幅能否恢复？停止入口的判据能否分辨恢复与等待的先后？");

            var session = new AppSession(ctx.Settings, ctx.Store, ctx.Clock);
            session.Start();
            session.Listener.Poll();
            session.Guard.HideBanners(SyntheticSource.Target);

            session.Listener.HangOnJoin = true;
            var heldBeforeExit = session.Guard.Hold is not null && !ctx.BannersShown(SyntheticSource.Target);
            var beforeExit = ctx.Clock.NowMs;
            session.Exit();
            var stop = session.StopResult;
            var afterExit = ctx.Send(SyntheticSource.Target, "after stuck exit");

            b.Condition("退出前该来源处于接管状态（记录在、横幅关）", "是", heldBeforeExit ? "是" : "否", heldBeforeExit);
            b.Expect("退出恢复结果", RestoreOutcome.Restored, session.RestoredOnExit ?? RestoreOutcome.NothingRecorded);
            b.Expect("停止入口采样：横幅已恢复", true, stop?.RestoreObservedAtStopEntry ?? false);
            b.Expect("等待 join 的时长（不是立即返回）", AppSession.JoinTimeoutMs, stop?.WaitedMs ?? 0L);
            b.Expect("时钟确实推进了这么久", AppSession.JoinTimeoutMs, ctx.Clock.NowMs - beforeExit);
            b.Expect("卡住时如实报告没等到", false, stop?.Joined ?? true);
            b.Expect("进程状态：监听线程可能还在跑", false, session.ListenerStoppedOnExit);
            b.Expect("卡住也照常完成退出标记", true, session.Exited);
            b.Expect("停止请求已发出", true, session.Listener.StopRequested);
            b.Expect("恢复后横幅", BannerOutcome.Shown, afterExit.Banner);

            // 卡住时线程是真的还在跑：它仍能读中心、仍会出卡，不只是标志位说“没停”。
            var stillAlive = session.Listener.Poll();
            b.Expect("未停下的监听线程仍在工作", ListenerStepKind.Posted, stillAlive.Kind);

            // 正常停止路径：同样要等 join，且入口快照同样应为 true。
            var normalCtx = new ScenarioContext();
            var normal = new AppSession(normalCtx.Settings, normalCtx.Store, normalCtx.Clock);
            normal.Start();
            normal.Guard.HideBanners(SyntheticSource.Target);
            var beforeNormalExit = normalCtx.Clock.NowMs;
            normal.Exit();
            var normalStop = normal.StopResult;
            b.Expect("正常退出：等 join 的时长", ListenerSim.ExitLatencyMs, normalStop?.WaitedMs ?? 0L);
            b.Expect("正常退出：时钟推进", ListenerSim.ExitLatencyMs, normalCtx.Clock.NowMs - beforeNormalExit);
            b.Expect("正常退出：确实等到了", true, normalStop?.Joined ?? false);
            b.Expect("正常退出：入口快照里横幅已恢复", true, normalStop?.RestoreObservedAtStopEntry ?? false);
            b.Expect("正常退出：监听已停", true, normal.ListenerStoppedOnExit);

            // 逆序负例：先等 join、再恢复。同一个入口快照必须为 false，证明判据不是恒真。
            var reversedCtx = new ScenarioContext();
            var reversed = new AppSession(reversedCtx.Settings, reversedCtx.Store, reversedCtx.Clock);
            reversed.Start();
            reversed.Guard.HideBanners(SyntheticSource.Target);
            reversed.Listener.HangOnJoin = true;
            reversed.ExitReversedForProbe();
            var reversedStop = reversed.ReversedStopResult;
            b.Expect("逆序负例：入口快照为 false（恢复还没发生）", false, reversedStop?.RestoreObservedAtStopEntry ?? true);
            b.Expect("逆序负例：等待仍然发生", AppSession.JoinTimeoutMs, reversedStop?.WaitedMs ?? 0L);
            b.Expect("逆序负例：没等到监听退出", false, reversedStop?.Joined ?? true);
            b.Expect("逆序负例：恢复排在等待之后", RestoreOutcome.Restored, reversed.ReversedRestore ?? RestoreOutcome.NothingRecorded);

            b.Condition("对照来源未被波及", "开", reversedCtx.BannersShown(SyntheticSource.Control) ? "开" : "关", reversedCtx.BannersShown(SyntheticSource.Control));
            b.Note("两条路径只差恢复与等待的先后：正常顺序入口快照为 true、逆序为 false，说明这条判据没有空转。");
            b.Note("这是对退出顺序的约束，不是对已发生故障的结论；HangOnJoin 与 ExitLatencyMs 都是模型值，不是真机实测。");
            return b.Build();
        });
}