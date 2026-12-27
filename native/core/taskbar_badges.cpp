#include "taskbar_badges.h"

#include "shell/badge_apps.h"
#include "shell/messengers.h"
#include "shell/notice_badges.h"
#include "shell/task_rules.h"
#include "shell/tray_model.h"
#include "shell/wechat_source.h"
#include "win32_path.h"

#include <algorithm>
#include <array>
#include <set>
#include <utility>

namespace atrium {

namespace {

Messenger ItemMessenger(const TaskItem& t, const PinnedApp& pin, std::wstring& exeLower)
{
    exeLower = FoldCase(pin.path);
    if (!exeLower.empty()) {
        if (const Messenger m = MessengerOfProgram(exeLower); m != Messenger::None)
            return m;
    }
    const std::wstring& identity = pin.aumid.empty() ? t.key : pin.aumid;
    if (identity.empty())
        return Messenger::None;
    if (const Messenger m = MessengerOfProgram(BaseTaskKey(identity)); m != Messenger::None)
        return m;
    if (IsWeChatAumidOrKey(identity))
        return Messenger::WeChat;
    if (IsQqAumidOrKey(identity))
        return Messenger::QQ;
    // Keep exact display names, but don't use the looser toast AUMID matching for QQ or WeChat.
    if (const Messenger m = MessengerOfNotice(L"windows", t.name, identity); m != Messenger::QQ && m != Messenger::WeChat)
        return m;
    return MessengerOfNotice(L"windows", t.name, {});
}

std::vector<DWORD> TaskItemPids(const TaskItem& t)
{
    std::vector<DWORD> pids;
    auto addPid = [&](DWORD pid) {
        if (pid != 0 && std::ranges::find(pids, pid) == pids.end())
            pids.push_back(pid);
    };
    addPid(TaskKeyPid(t.key));
    addPid(t.pid);
    for (HWND hw : t.windows) {
        DWORD pid = 0;
        if (GetWindowThreadProcessId(hw, &pid))
            addPid(pid);
    }
    return pids;
}

bool ContainsPid(const std::vector<DWORD>& pids, DWORD pid) { return std::ranges::find(pids, pid) != pids.end(); }

int WeChatBadgeForItem(const TaskbarBadgeSources& sources, const std::vector<DWORD>& pids, const std::vector<DWORD>& otherWeChatPids, bool claimUnclaimed,
                       std::vector<DWORD>& readers)
{
    int total = 0;
    std::set<DWORD> summed;
    const auto read = [&](DWORD pid, int count) {
        if (count > 0)
            readers.push_back(pid);
        return count;
    };
    for (DWORD pid : pids) {
        summed.insert(pid);
        if (sources.wechat && sources.wechat->ReadingPid(pid))
            total += read(pid, sources.wechat->UnreadForPid(pid));
        else
            total += sources.messengers.ExactCount(Messenger::WeChat, pid);
    }
    if (!claimUnclaimed)
        return total;
    auto unclaimed = [&](DWORD pid) { return pid != 0 && !summed.contains(pid) && !ContainsPid(otherWeChatPids, pid); };
    if (sources.wechat) {
        for (const auto& [pid, cnt] : sources.wechat->UnreadSnapshot())
            if (unclaimed(pid) && summed.insert(pid).second)
                total += read(pid, cnt);
    }
    for (DWORD pid : sources.messengers.Pids(Messenger::WeChat))
        if (unclaimed(pid) && summed.insert(pid).second && !(sources.wechat && sources.wechat->ReadingPid(pid)))
            total += sources.messengers.ExactCount(Messenger::WeChat, pid);
    return total + sources.messengers.ExactCount(Messenger::WeChat, 0);
}

int MessengerBadgeForItem(const MessengerBadgeTracker& badges, Messenger messenger, const std::vector<DWORD>& pids, const std::vector<DWORD>& allMessengerPids,
                          bool claimUnclaimed)
{
    if (pids.empty())
        return claimUnclaimed ? badges.Count(messenger) : 0;
    int total = 0;
    for (DWORD pid : pids)
        total += badges.ExactCount(messenger, pid);
    if (claimUnclaimed) {
        for (DWORD pid : badges.Pids(messenger))
            if (pid != 0 && !ContainsPid(allMessengerPids, pid))
                total += badges.ExactCount(messenger, pid);
        total += badges.ExactCount(messenger, 0);
    }
    return total;
}

bool FlashMatchesMessengerItem(const FlashingTrayIcon& f, Messenger messenger, const std::wstring& exe, const std::vector<DWORD>& itemPids,
                               const std::vector<DWORD>& allMessengerPids)
{
    const bool sameProgram = (!exe.empty() && f.exe == exe) || (messenger != Messenger::None && MessengerOfProgram(f.exe) == messenger);
    if (!sameProgram)
        return false;
    if (f.pid != 0) {
        if (!itemPids.empty())
            return ContainsPid(itemPids, f.pid);
        return !ContainsPid(allMessengerPids, f.pid);
    }
    return allMessengerPids.size() <= itemPids.size();
}

void ApplyBarItemStatus(const TaskbarBadgeSources& sources, TaskItem& t, Messenger messenger, const std::wstring& exe, const std::vector<DWORD>& itemPids,
                        const std::vector<FlashingTrayIcon>& flashing, bool badgesOn, const std::vector<DWORD>& allMessengerPids, bool claimUnclaimed,
                        std::vector<DWORD>& readers)
{
    if (!t.attention && !flashing.empty()) {
        for (const FlashingTrayIcon& f : flashing)
            if (FlashMatchesMessengerItem(f, messenger, exe, itemPids, allMessengerPids)) {
                t.attention = true;
                break;
            }
    }
    if (!badgesOn || messenger == Messenger::None)
        return;
    int msgBadge = 0;
    if (messenger != Messenger::WeChat) {
        msgBadge = MessengerBadgeForItem(sources.messengers, messenger, itemPids, allMessengerPids, claimUnclaimed);
    } else {
        std::vector<DWORD> otherPids = allMessengerPids;
        for (DWORD pid : itemPids)
            std::erase(otherPids, pid);
        msgBadge = WeChatBadgeForItem(sources, itemPids, otherPids, claimUnclaimed, readers);
    }
    if (msgBadge > 0)
        t.badge = std::max(t.badge, msgBadge);
}

int BadgeCountForAppItem(const TaskbarBadgeSources& sources, const TaskItem& item, const PinnedApp& pin)
{
    BadgeApp ba = BadgeAppOfKeyOrPin(item.key, pin.path, pin.aumid);
    if (ba == BadgeApp::None && sources.appOfWindow && !item.windows.empty())
        ba = sources.appOfWindow(item.windows.front());
    return ba != BadgeApp::None ? sources.apps.Count(ba) : 0;
}

void ApplyAllBarBadges(const TaskbarBadgeSources& sources, const std::function<PinnedApp(const std::wstring&)>& pinFor, std::vector<TaskItem>& items,
                       const std::vector<FlashingTrayIcon>& flashing, bool badgesOn, bool anyAppBadges, std::map<std::wstring, std::vector<DWORD>>& readers)
{
    const bool anyNoticeBadges = badgesOn && !sources.notices.Empty();
    std::map<Messenger, std::vector<DWORD>> messengerPids;
    std::map<Messenger, size_t> unclaimedOwner;
    struct Meta {
        Messenger messenger = Messenger::None;
        std::wstring exe;
        std::vector<DWORD> pids;
    };
    std::vector<Meta> itemMeta;
    itemMeta.reserve(items.size());
    for (size_t i = 0; i < items.size(); ++i) {
        const PinnedApp pin = pinFor(items[i].key);
        if (anyAppBadges)
            items[i].badge = std::max(items[i].badge, BadgeCountForAppItem(sources, items[i], pin));
        if (anyNoticeBadges)
            items[i].badge = std::max(items[i].badge, sources.notices.CountFor(items[i].key));
        std::wstring exe;
        const Messenger messenger = ItemMessenger(items[i], pin, exe);
        std::vector<DWORD> pids = TaskItemPids(items[i]);
        if (messenger != Messenger::None) {
            auto& bucket = messengerPids[messenger];
            for (DWORD pid : pids)
                if (!ContainsPid(bucket, pid))
                    bucket.push_back(pid);
            if (!unclaimedOwner.contains(messenger) || (!pids.empty() && itemMeta[unclaimedOwner[messenger]].pids.empty()))
                unclaimedOwner[messenger] = i;
        }
        itemMeta.push_back({messenger, std::move(exe), std::move(pids)});
    }
    static const std::vector<DWORD> kNoPids;
    for (size_t i = 0; i < items.size(); ++i) {
        const Messenger m = itemMeta[i].messenger;
        const auto pidsIt = messengerPids.find(m);
        const auto ownerIt = unclaimedOwner.find(m);
        const bool claimUnclaimed = (ownerIt != unclaimedOwner.end() && ownerIt->second == i);
        std::vector<DWORD> read;
        ApplyBarItemStatus(sources, items[i], m, itemMeta[i].exe, itemMeta[i].pids, flashing, badgesOn,
                           pidsIt != messengerPids.end() ? pidsIt->second : kNoPids, claimUnclaimed, read);
        if (!read.empty())
            readers.emplace(items[i].key, std::move(read));
    }
}

} // namespace

std::vector<TaskItem> ProjectTaskbarBadges(const std::vector<TaskItem>& all, bool badgesOn, const TaskbarBadgeSources& sources,
                                           const std::vector<FlashingTrayIcon>& flashing, const std::function<PinnedApp(const std::wstring&)>& pinFor,
                                           std::map<std::wstring, std::vector<DWORD>>& readers)
{
    std::vector<TaskItem> items = all;
    if (!badgesOn) {
        for (TaskItem& t : items)
            t.badge = 0;
    }
    readers.clear();
    const bool anyWeChatUnread = badgesOn && sources.wechat && sources.wechat->Reading() && sources.wechat->Unread() > 0;
    const bool anyMessengerBadges =
        badgesOn &&
        (anyWeChatUnread || std::ranges::any_of(std::array{Messenger::WeChat, Messenger::QQ, Messenger::Feishu, Messenger::WeCom, Messenger::DingTalk},
                                                [&](Messenger m) { return sources.messengers.Count(m) > 0; }));
    const bool anyAppBadges = badgesOn && sources.apps.Any();
    if (!flashing.empty() || anyMessengerBadges || anyAppBadges || (badgesOn && !sources.notices.Empty()))
        ApplyAllBarBadges(sources, pinFor, items, flashing, badgesOn, anyAppBadges, readers);
    return items;
}

} // namespace atrium
