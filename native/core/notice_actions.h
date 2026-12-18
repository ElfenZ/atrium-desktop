// What a notification card does when it is clicked, and when its sender's app comes to the front.
#pragma once

#include "notice.h"
#include "pinned_app.h"
#include "shell/messengers.h"
#include "win32_path.h"

#include <windows.h>

#include <functional>
#include <memory>
#include <functional>
#include <algorithm>
#include <set>
#include <string>
#include <string_view>
#include <vector>

namespace atrium {

class IconPack;
class Notifications;
struct TaskItem;
class TaskModel;
struct TaskItem;
class TrayModel;
struct TrayIcon;
class WeChatSource;

inline std::set<std::wstring> NoticeIdentityWords(std::wstring_view value)
{
    const auto folded = FoldCase(std::wstring(value));
    std::set<std::wstring> words;
    for (size_t start = 0; start < folded.size();) {
        const auto end = folded.find_first_of(L".-_", start);
        if (end != start)
            words.insert(folded.substr(start, end == std::wstring::npos ? end : end - start));
        if (end == std::wstring::npos)
            break;
        start = end + 1;
    }
    return words;
}

inline bool NoticeExeWordsMatch(std::wstring_view appId, std::wstring_view exeStem)
{
    const auto app = NoticeIdentityWords(appId);
    const auto exe = NoticeIdentityWords(exeStem);
    return exe.size() >= 2 && std::ranges::includes(app, exe);
}

struct UniqueNoticeTask {
    std::wstring key;
    bool ambiguous = false;
    void Add(const std::wstring& candidate)
    {
        if (key.empty())
            key = candidate;
        else if (key != candidate)
            ambiguous = true;
    }
    std::wstring Match() const { return ambiguous ? std::wstring{} : key; }
};

bool TrayIconMatchesNotice(const TrayIcon& icon, const Notice& n);

enum class NoticeAppRoute {
    OpenStartupApps,
    OpenSystemNotificationCenter,
    ActivateTitleWindow,
    WeChatOpenChat,
    ClickTrayIcon,
    ShowAppWindow,
    ActivateAumid,
    ShellOpen
};

struct NoticeAppRouteInput {
    bool hasMatchingTitleWindow = false, isWeChatChat = false, hasTrayIcon = false, trayFlashing = false, hasAppWindow = false, isPackagedAumid = false,
         systemNotice = false;
};

bool IsSystemNotice(std::wstring_view source, std::wstring_view appId);
bool NoticeMatchesExecutable(std::wstring_view foldedAppId, const std::wstring& exe);
NoticeAppRoute ChooseNoticeAppRoute(const NoticeAppRouteInput& in, std::wstring_view foldedAppId = {});

enum class NoticeTaskMatch { None, Messenger, Exact };

NoticeTaskMatch MatchNoticeTaskItem(const TaskItem& item, const PinnedApp& pin, std::wstring_view foldedAumid, Messenger messenger,
                                    const std::function<std::wstring(const std::wstring&)>& fileLocation = {});
const TaskItem* FindNoticeTaskItem(const std::vector<TaskItem>& snapshot, const std::function<PinnedApp(const std::wstring&)>& pinFor,
                                   const std::function<std::wstring(const std::wstring&)>& fileLocation, std::wstring_view foldedAumid,
                                   std::wstring_view foldedApp, Messenger messenger);

struct NoticeActionEnv {
    TrayModel* tray = nullptr;
    TaskModel* tasks = nullptr;
    WeChatSource* wechat = nullptr;
    void (*openSettings)(const wchar_t* page) = nullptr;
    // The active icon pack: notification app logos use its pictures before the Windows icons
    // (docs/ICON-PACKS.md). Tray icons and Atrium's own notifications keep their own.
    std::shared_ptr<IconPack> iconPack;
};
bool RunNoticeAction(const NoticeActionEnv& env, const Notice& n);
// The taskbar item a notice belongs to (by AUMID, executable, app name, then pid); empty when none.
struct NoticeTrayBadgeMatch {
    const TrayIcon* icon = nullptr;
    bool ambiguous = false;
};
NoticeTrayBadgeMatch MatchNoticeBadgeTray(const std::vector<TrayIcon>& icons, const Notice& n);
std::wstring MatchNoticeTrayTask(const std::vector<TaskItem>& snapshot, const TrayIcon& tray,
                                 const std::function<std::wstring(const std::wstring&)>& executable);
std::wstring MatchNoticeTaskKey(const std::vector<TaskItem>& snapshot, TaskModel& tasks, const Notice& n, const TrayIcon* tray = nullptr);
std::wstring MatchNoticeTaskKey(TaskModel& tasks, const Notice& n, const TrayIcon* tray = nullptr);
IconImage ResolveNoticeIcon(const NoticeActionEnv& env, const Notice& n);
bool IsMessengerMainWindow(HWND h, Messenger m);
bool HasOtherMessengerMainPid(Messenger m, DWORD pid, const TrayModel* tray = nullptr, const TaskModel* tasks = nullptr, const WeChatSource* wechat = nullptr);
bool WithdrawForegroundMessenger(MessengerAlerts& alerts, Notifications* notes, MessengerBadgeTracker* badges = nullptr, WeChatSource* wechat = nullptr,
                                 const TrayModel* tray = nullptr, const TaskModel* tasks = nullptr);
Notice BuildMessengerCardNotice(Messenger m, DWORD pid, const MessengerSourceMeta& meta);
} // namespace atrium
