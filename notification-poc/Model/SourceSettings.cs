namespace NotificationPoc.Model;

/// <summary>单个来源在 Windows 设置里的开关。写入只能经 SettingsStore，以便注入失败与准入检查。</summary>
public sealed class SourceSettings(string appUserModelId, string displayName)
{
    public string AppUserModelId { get; } = appUserModelId;
    public string DisplayName { get; } = displayName;

    /// <summary>设置 → 通知 → 该来源 → “显示通知横幅”。只作用于这一个 AUMID。</summary>
    public bool BannersEnabled { get; private set; } = true;

    internal void WriteBanners(bool enabled) => BannersEnabled = enabled;
}
