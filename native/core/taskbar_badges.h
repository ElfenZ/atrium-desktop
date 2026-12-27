// Unread counts and tray attention projected onto taskbar items.
#pragma once

#include "shell/task_model.h"

#include <functional>
#include <map>
#include <string>
#include <vector>

namespace atrium {

enum class BadgeApp;
class AppBadgeTracker;
class MessengerBadgeTracker;
class WeChatSource;
struct FlashingTrayIcon;

namespace notice_badges {
class NoticeBadgeCounts;
}

struct TaskbarBadgeSources {
    const MessengerBadgeTracker& messengers;
    const AppBadgeTracker& apps;
    const notice_badges::NoticeBadgeCounts& notices;
    const WeChatSource* wechat = nullptr;
    BadgeApp (*appOfWindow)(HWND) = nullptr;
};

// `readers` gets the WeChat readers that contributed a positive count, keyed by task.
std::vector<TaskItem> ProjectTaskbarBadges(const std::vector<TaskItem>& all, bool badgesOn, const TaskbarBadgeSources& sources,
                                           const std::vector<FlashingTrayIcon>& flashing, const std::function<PinnedApp(const std::wstring&)>& pinFor,
                                           std::map<std::wstring, std::vector<DWORD>>& readers);

} // namespace atrium
