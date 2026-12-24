// Taskbar unread badges for Windows notifications of apps outside the BadgeApp whitelist and the
// chat messengers (badge_apps.h, messengers.h). A notice counts toward the taskbar item it matches
// (notice_actions.cpp: MatchNoticeTaskKey); the badge clears when the app comes to the foreground
// or its notice is read or cleared. DESIGN.md §12 "Badges".
#pragma once

#include "badge_apps.h"
#include "messengers.h"
#include "win32_path.h"

#include <algorithm>
#include <map>
#include <array>
#include <vector>
#include <string>
#include <string_view>

namespace atrium { struct TrayIcon; }

namespace atrium::notice_badges {

// The count stops growing at kMaxCount (as the BadgeApp tracker stops at 999); the painters
// show any count above design::kControlBadgeMax (99) as "99+" (render/paint.cpp), so the stored
// count must be allowed past 99. DESIGN.md §12 "Badges", CONTROLS.md "Count".
inline constexpr int kMaxCount = 999;

// Only an unread Windows toast of an app that neither the BadgeApp whitelist nor a messenger
// owns counts toward its taskbar item; those two already have their own trackers.
inline bool CountsAsGenericBadge(std::wstring_view source, BadgeApp badgeApp, Messenger messenger, bool unread, bool countUnread)
{
    return source == L"windows" && unread && countUnread && badgeApp == BadgeApp::None && messenger == Messenger::None;
}

inline std::wstring TrayKey(const std::wstring& exe) { return exe.empty() ? std::wstring{} : L"tray:" + FoldCase(exe); }
// Registration identity, as opposed to the legacy executable-wide badge key.
std::wstring TrayBadgeKey(const TrayIcon& icon);

enum class FlashChannel { Window, Tray };

class GenericFlashPairs {
public:
    bool StartsCount(DWORD pid, FlashChannel channel, ULONGLONG now)
    {
        std::erase_if(pending_, [&](const auto& entry) { return now - entry.second.at > kPairMs; });
        const auto it = pending_.find(pid);
        if (it != pending_.end() && it->second.channel != channel) {
            pending_.erase(it);
            return false;
        }
        pending_[pid] = {now, channel};
        return true;
    }

private:
    static constexpr ULONGLONG kPairMs = 1500;
    struct Flash {
        ULONGLONG at;
        FlashChannel channel;
    };
    std::map<DWORD, Flash> pending_;
};

class NoticeBadgeCounts {
public:
    int Add(const std::wstring& key, int count = 1)
    {
        if (key.empty() || count <= 0)
            return 0;
        int& value = counts_[key];
        value = std::min(kMaxCount, value + count);
        return value;
    }

    uint64_t Credit(const std::wstring& task, const std::wstring& tray, bool foreground, bool ambiguous, bool exactTask = true,
                    const std::wstring& trayRegistration = {})
    {
        if (foreground || ambiguous)
            return 0;
        CreditEntry entry;
        if (!task.empty() && counts_[task] < kMaxCount) {
            Add(task);
            entry.keys[0] = task;
            entry.exactTask = exactTask;
        }
        if (!tray.empty() && tray != task && counts_[tray] < kMaxCount) {
            Add(tray);
            entry.keys[1] = tray;
            entry.trayRegistration = trayRegistration;
        }
        if (entry.keys[0].empty() && entry.keys[1].empty())
            return 0;
        credits_.emplace(++nextCredit_, std::move(entry));
        return nextCredit_;
    }

    // A flash, a broad display-name match, and another icon of the same EXE
    // may each draw a number without representing this particular toast.
    template<class Output> void AddVisibleCredits(const std::wstring& task, const std::wstring& trayRegistration, int painted, Output& out) const
    {
        if (painted <= 0 || (task.empty() && trayRegistration.empty()))
            return;
        const auto showsCountedNotices = [&](const std::wstring& key) {
            const auto counted = counts_.find(key);
            return counted != counts_.end() && counted->second <= painted && counted->second == CountFor(key);
        };
        const bool taskCountShown = !task.empty() && showsCountedNotices(task);
        for (const auto& [credit, entry] : credits_) {
            const bool taskCovered = taskCountShown && entry.exactTask && task == entry.keys[0];
            const bool trayCovered = !entry.keys[1].empty() && !trayRegistration.empty() && trayRegistration == entry.trayRegistration &&
                                     showsCountedNotices(entry.keys[1]);
            if (taskCovered || trayCovered)
                out.insert(credit);
        }
    }

    bool Forget(uint64_t credit)
    {
        const auto found = credits_.find(credit);
        if (found == credits_.end())
            return false;
        bool changed = false;
        for (const auto& key : found->second.keys) {
            auto it = counts_.find(key);
            if (it == counts_.end())
                continue;
            if (--it->second == 0)
                counts_.erase(it);
            changed = true;
        }
        credits_.erase(found);
        return changed;
    }

    // True when the key had a count.
    bool AddFlash(const std::wstring& key, BadgeApp badgeApp, Messenger messenger, bool rising, bool foreground)
    {
        if (key.empty() || badgeApp != BadgeApp::None || messenger != Messenger::None || !rising || foreground)
            return false;
        int& count = flashes_[key];
        if (count == 99)
            return false;
        ++count;
        return true;
    }

    bool Clear(const std::wstring& key)
    {
        const bool flashed = flashes_.erase(key) != 0;
        if (counts_.erase(key) == 0)
            return flashed;
        for (auto& [_, entry] : credits_)
            for (auto& credited : entry.keys)
                if (credited == key)
                    credited.clear();
        std::erase_if(credits_, [](const auto& pair) { return pair.second.keys[0].empty() && pair.second.keys[1].empty(); });
        return true;
    }

    void ClearAll()
    {
        counts_.clear();
        credits_.clear();
        flashes_.clear();
    }

    int CountFor(const std::wstring& key) const
    {
        auto it = counts_.find(key);
        const auto flash = flashes_.find(key);
        return std::max(it == counts_.end() ? 0 : it->second, flash == flashes_.end() ? 0 : flash->second);
    }

    bool Empty() const { return counts_.empty() && flashes_.empty(); }
    size_t Size() const
    {
        return counts_.size() + std::ranges::count_if(flashes_, [&](const auto& e) { return !counts_.contains(e.first); });
    }

    // Drops the counts whose taskbar item is gone (the app was closed, or its last window
    // closed). `live` answers for one key. Returns true when anything was dropped.
    template<class Live> bool Prune(Live&& live)
    {
        std::vector<std::wstring> gone;
        for (const auto& [key, _] : counts_)
            if (!live(key))
                gone.push_back(key);
        for (const auto& [key, _] : flashes_)
            if (!counts_.contains(key) && !live(key))
                gone.push_back(key);
        for (const auto& key : gone)
            Clear(key);
        return !gone.empty();
    }

private:
    std::map<std::wstring, int> counts_, flashes_;
    uint64_t nextCredit_ = 0;
    struct CreditEntry {
        std::array<std::wstring, 2> keys;
        bool exactTask = false;
        std::wstring trayRegistration;
    };
    std::map<uint64_t, CreditEntry> credits_;
};

// Prefer the registration's own count; use the legacy executable estimate only when it has none.
int TrayBadgeCount(const NoticeBadgeCounts& counts, const TrayIcon& icon);

} // namespace atrium::notice_badges
