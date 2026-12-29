namespace NotificationPoc.Model;

/// <summary>
/// 专用合成来源。AUMID 与显示名都在 PoC 自己的命名空间里，不指向任何已安装应用，
/// 也不采用真实 IM 的标识。
/// </summary>
public sealed record SyntheticSource(string Name, string AppUserModelId, string DisplayName)
{
    public const string Namespace = "Atrium.NotificationPoc.";

    /// <summary>对照组：横幅保持开启，用来证明实验环境本身能显示横幅。</summary>
    public static SyntheticSource Control { get; } = new("control", Namespace + "Control", "PoC Control Source");

    /// <summary>实验组：只关闭它的来源横幅。</summary>
    public static SyntheticSource Target { get; } = new("target", Namespace + "Target", "PoC Target Source");

    /// <summary>旁观来源：验证操作没有波及别的来源。</summary>
    public static SyntheticSource Bystander { get; } = new("bystander", Namespace + "Bystander", "PoC Bystander Source");

    public static IReadOnlyList<SyntheticSource> All { get; } = [Control, Target, Bystander];

    /// <summary>唯一的来源准入判断：不是 PoC 命名空间的 AUMID 一律拒绝读写。</summary>
    public static bool IsSynthetic(string? appUserModelId)
        => appUserModelId is not null && appUserModelId.StartsWith(Namespace, StringComparison.Ordinal);
}
