namespace NotificationPoc.Model;

/// <summary>一次投递是否在屏幕上出现横幅。显示层，独立于通知中心的留存与按来源计数。</summary>
public enum BannerOutcome
{
    Shown,

    /// <summary>仅该来源的横幅开关关闭；消息仍在通知中心。</summary>
    SuppressedBySourceToggle,

    /// <summary>发送方对单条消息设置 SuppressPopup。只影响这一条，来源开关不变。</summary>
    SuppressedBySuppressPopup,

    /// <summary>全局勿扰压制。PoC 禁止使用；出现即说明测试条件不成立。</summary>
    SuppressedByGlobalQuiet,
}

/// <summary>UserNotificationListener 的权限状态；未打包程序需要用户显式允许。</summary>
public enum NotificationAccess
{
    Allowed,
    Denied,
    Unspecified,
}

public enum ListenerStepKind
{
    /// <summary>首轮（或失权恢复后）只记录现状，不补卡片。</summary>
    Baseline,
    Posted,
    Withdrawn,
    Idle,
    ReadFailed,
    /// <summary>刚发现失权：停止镜像并撤销“可用”状态。</summary>
    AccessDenied,
    /// <summary>失权检查有 30 秒节流，还没到下一次。</summary>
    AccessDeniedWaiting,
    /// <summary>读失败后的指数退避等待。</summary>
    BackoffWaiting,
    /// <summary>已退出，监听不再工作。</summary>
    Stopped,
}

public enum BannerApplyOutcome
{
    Applied,
    /// <summary>来源横幅本来就是关的，不接管、不留恢复记录。</summary>
    AlreadyOff,
    /// <summary>已经持有这个来源的恢复记录。</summary>
    AlreadyOwned,
    /// <summary>恢复记录属于另一个来源，拒绝覆盖。</summary>
    AnotherHoldActive,
    /// <summary>不是 PoC 合成来源，拒绝操作。</summary>
    ForeignSource,
    /// <summary>设置服务不可用，不改横幅、不留记录。</summary>
    ServiceUnavailable,
    /// <summary>恢复记录写不进去，因此不改横幅。</summary>
    RecordSaveFailed,
    /// <summary>横幅设置写入失败，已回滚记录。</summary>
    WriteFailed,
}

public enum RestoreOutcome
{
    /// <summary>没有记录，也没有需要恢复的改动。</summary>
    NothingRecorded,
    /// <summary>来源横幅仍是关的，按记录恢复。</summary>
    Restored,
    /// <summary>持有期间用户自己改过，保留用户的选择。</summary>
    LeftUserChoice,
    /// <summary>设置服务不可用或写失败，保留记录等下次重试。</summary>
    Deferred,
    /// <summary>记录指向非 PoC 来源，拒绝触碰。</summary>
    ForeignSourceIgnored,
}

public enum ScenarioStatus
{
    Pass,
    Fail,
    /// <summary>测试条件不成立（例如全局勿扰开着），不能据此判定来源开关的效果。</summary>
    Blocked,
}
