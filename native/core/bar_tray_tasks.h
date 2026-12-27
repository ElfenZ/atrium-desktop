// Dock-only projection of running tasks onto live resident tray slots.
#pragma once

#include "bar_edge.h"
#include "settings.h"
#include "shell/task_model.h"
#include "shell/task_rules.h"
#include "shell/task_split.h"
#include "shell/tray_model.h"
#include "win32_path.h"

#include <algorithm>
#include <map>
#include <span>

namespace atrium {

inline constexpr bool ShowsResidentTray(BarEdge edge, bool showTray) { return showTray && edge == BarEdge::Bottom; }

inline int TrayTaskMatchRank(const TaskItem& task, const TrayIcon& icon)
{
    const auto appKey = AppKeyOf(task.key);
    const DWORD owner = icon.OwnerPid();
    // The window suffix is not part of the app identity. A process-specific
    // app still needs a registration owned by that instance.
    const auto instance = TaskKeyPid(appKey);
    if (instance && instance != owner)
        return 0;
    if (task.pid && task.pid == owner)
        return 3;
    if (!icon.trustedIdentity || appKey.empty())
        return 0;
    const auto key = FoldCase(BaseTaskKey(appKey));
    const auto separator = key.find(L'!');
    if (separator == std::wstring::npos || key.find_first_of(L"\\/:") != std::wstring::npos)
        return tray_detail::IconMatchesTrustedExe(icon, key) ? 2 : 0;
    return separator > 0 && separator + 1 < key.size() && key.substr(0, separator) == icon.packageFamily ? 1 : 0;
}

inline int FindTrayTaskPin(const TaskItem& task, std::span<const std::shared_ptr<const TrayIcon>> pins)
{
    if (task.pinned || task.windows.empty())
        return -1;
    int best = -1, rank = 0;
    for (int i = 0; i < static_cast<int>(pins.size()); ++i) {
        const int candidate = TrayTaskMatchRank(task, *pins[size_t(i)]);
        if (candidate > rank) {
            best = i;
            rank = candidate;
        } else if (candidate == rank) {
            best = -1; // a tie isn't enough evidence to choose between two registrations
        }
    }
    return best;
}

// The second tray also represents pinned launchers. Match the icon only after the
// second tray has accepted it, and never debounce its exclusive ownership.
inline int FindSecondTrayTask(const TaskItem& task, std::span<const TrayIcon* const> second, std::span<const TaskItem> tasks,
                              std::span<const TrayIcon> allTray = {})
{
    if ((!task.pinned && task.windows.empty()) || task.key.empty())
        return -1;
    const auto appKey = AppKeyOf(task.key);
    const auto baseKey = FoldCase(BaseTaskKey(appKey));
    if (baseKey.starts_with(L"#") || IsWebApp(baseKey, {})) // built-in actions and browser-hosted apps do not own this registration
        return -1;
    const bool unboundPin = task.pinned && !task.pid && !TaskKeyPid(appKey) && !task.pinLauncherExe.empty();
    const auto launcher = unboundPin ? FoldCase(task.pinLauncherExe) : std::wstring{};
    const auto launcherMatches = [&](const std::wstring& exe) {
        return unboundPin && !exe.empty() && (FoldCase(exe) == launcher || PinMatchesSubdirLauncherExe(launcher, exe));
    };
    const auto match = [&](const TrayIcon& icon) {
        const int direct = TrayTaskMatchRank(task, icon);
        if (direct >= 2)
            return direct;
        return icon.trustedIdentity && launcherMatches(icon.exe) ? 2 : direct;
    };
    int best = -1, rank = 0;
    for (size_t i = 0; i < second.size(); ++i) {
        const auto& icon = *second[i];
        const DWORD owner = icon.OwnerPid();
        // A different process is not this instance, even with the same program or package.
        if (owner && task.pid && owner != task.pid)
            continue;
        const int candidate = match(icon);
        if (!candidate)
            continue;
        if (candidate < 3) {
            const auto conflicts = [&](const TrayIcon& other) {
                const bool same = icon.hostKey.empty() ? other.hostKey.empty() && tray::SameGestureTarget(icon.Target(), other.Target()) :
                                                         other.hostKey == icon.hostKey && other.hostedRegistration == icon.hostedRegistration;
                return &other != &icon && !same && match(other) >= candidate;
            };
            if (std::ranges::any_of(allTray, conflicts) || std::ranges::any_of(tasks, [&](const TaskItem& other) {
                    const auto otherKey = AppKeyOf(other.key);
                    const auto otherBase = FoldCase(BaseTaskKey(otherKey));
                    const auto pid = other.pid ? other.pid : TaskKeyPid(otherKey);
                    return (pid && pid != owner && (otherBase == baseKey || launcherMatches(otherBase) || launcherMatches(other.pinLauncherExe))) ||
                           (candidate == 1 && otherBase != baseKey && TrayTaskMatchRank(other, icon) > 0);
                }))
                continue;
        }
        if (candidate > rank) {
            best = static_cast<int>(i);
            rank = candidate;
        } else if (candidate == rank) {
            best = -1;
        }
    }
    return best;
}

struct TrayTaskState {
    bool running = false;
    bool active = false;
    bool attention = false;
    int badge = 0;
    HWND window = nullptr;
    std::vector<std::wstring> keys;

    void Add(const TaskItem& item)
    {
        keys.push_back(item.key);
        running |= item.running || !item.windows.empty();
        attention |= item.attention;
        // Different TaskItems can report the same app-wide count. Don't double it.
        badge = std::max(badge, item.badge);
        if (!item.windows.empty() && (!window || (item.active && !active)))
            window = item.windows.front(); // TaskModel supplies MRU order within the group
        active |= item.active;
    }
};

// Read in saved pin order, irrespective of the live snapshot's order.
inline std::vector<const TrayIcon*> FindLiveDockTrayPins(const std::vector<TrayIcon>& icons, const std::vector<tray_detail::TrayPinIdentity>& identities,
                                                         DWORD ownPid)
{
    std::vector<const TrayIcon*> result;
    for (const auto& identity : identities) {
        if (result.size() == Settings::kMaxTrayPins)
            break;
        const auto* icon = tray_detail::SelectTrayPin(icons, identity, ownPid);
        if (icon && std::ranges::none_of(result, [&](const auto* kept) { return tray::SameGestureTarget(kept->Target(), icon->Target()); }))
            result.push_back(icon);
    }
    return result;
}

inline constexpr ULONGLONG kTrayTaskGraceMs = 1000;

// A zero stored deadline means the task was represented by a resident icon on the last layout.
inline ULONGLONG TrayTaskMissingUntil(const std::map<std::wstring, ULONGLONG>& tasks, const std::wstring& key, ULONGLONG now)
{
    const auto saved = tasks.find(key);
    if (saved == tasks.end())
        return 0;
    const auto until = saved->second ? saved->second : now + kTrayTaskGraceMs;
    return until > now ? until : 0;
}

struct TrayTaskPlacement {
    int pin = -1;
    ULONGLONG until = 0;
    bool Suppressed() const { return pin >= 0 || until != 0; }
};

inline TrayTaskPlacement PlaceTrayTask(const TaskItem& item, std::span<const std::shared_ptr<const TrayIcon>> live, size_t visibleCount, bool enabled,
                                       const std::map<std::wstring, ULONGLONG>& prev, ULONGLONG now)
{
    if (!enabled || item.pinned || item.windows.empty())
        return {};
    const int pin = FindTrayTaskPin(item, live.first(visibleCount));
    // A real disappearance can debounce; a pin merely pushed into overflow must
    // give the task back immediately. A tie is ambiguous, not disappearance.
    if (pin >= 0 || !prev.contains(item.key) || std::ranges::any_of(live, [&](const auto& icon) { return TrayTaskMatchRank(item, *icon) != 0; }))
        return {pin, 0};
    return {-1, TrayTaskMissingUntil(prev, item.key, now)};
}

} // namespace atrium
