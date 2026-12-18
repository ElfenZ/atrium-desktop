// Dock-only projection of running tasks onto live resident tray slots.
#pragma once

#include "shell/task_model.h"
#include "shell/task_rules.h"
#include "shell/tray_model.h"
#include "win32_path.h"

#include <algorithm>
#include <map>
#include <span>

namespace atrium {

inline int TrayTaskMatchRank(const TaskItem& task, const TrayIcon& icon)
{
    const DWORD owner = icon.OwnerPid();
    if (task.pid && task.pid == owner)
        return 3;
    // A process-specific task key is evidence of a separate running instance.
    // Do not hide another account's window behind the same EXE's tray icon.
    const auto instance = TaskKeyPid(task.key);
    if (instance && owner && instance != owner)
        return 0;
    if (!icon.trustedIdentity || task.key.empty())
        return 0;
    const auto key = FoldCase(BaseTaskKey(task.key));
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
        running = true;
        attention |= item.attention;
        // Different TaskItems can report the same app-wide count. Don't double it.
        badge = std::max(badge, item.badge);
        if (!window || (item.active && !active))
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
