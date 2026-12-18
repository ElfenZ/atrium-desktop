// Host window message-group dispatchers and messenger/shell event handlers.
#pragma once

#include "notice.h"
#include "shell/badge_apps.h"
#include "shell/messengers.h"

#include <windows.h>

#include <string>
#include <vector>


namespace atrium {
struct TaskItem;

bool MessengerOn(Messenger m);
void MessengerFlashed(const std::wstring& program, DWORD pid = 0, const std::wstring& hostKey = {});
BadgeApp BadgeAppOfWindow(HWND root);
void BadgeAppFlashed(HWND window, const std::wstring& program);
void GenericAppFlashed(HWND window, const std::wstring& program, DWORD pid);
bool WithdrawForegroundBadgeApp();
bool WithdrawForegroundNoticeBadges(); // clears the generic unread badge of the foreground app's taskbar item
bool PruneNoticeBadges(const std::vector<TaskItem>& all); // drops the badges of taskbar items that are gone (no window left)
struct TrayIcon;
bool HasOnlyMessengerTrayIcon(Messenger m);
void ClearTrayBadges(const TrayIcon& icon);
void ForgetNoticeBadge(const Notice& n); // a notice was read or cleared: consume that notice's badge credit
void ReleaseAllAppBars();
void HandleTaskbarCreated();
bool HandleUiAndStatusMessage(HWND h, UINT m, WPARAM w, LPARAM l, LRESULT& result);
bool HandleSystemAndLifecycleMessage(HWND h, UINT m, WPARAM w, LPARAM l, LRESULT& result);

} // namespace atrium
