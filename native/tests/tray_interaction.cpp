#include "shell/taskbar_visibility.h"
#include "shell/tray_model.h"
#include "shell/tray_pointer.h"
#include "ui/second_tray.h"
#include "ui/tray_panel.h"

#include <gtest/gtest.h>

#include <array>
#include <functional>
#include <latch>
#include <thread>

using namespace atrium;
using namespace atrium::tray;

namespace atrium {

struct TrayPanelTestAccess {
    static void ConfigureOneIcon(TrayPanel& panel, const TrayIcon& icon)
    {
        panel.icons_ = {icon};
        panel.columns_ = 1;
        panel.hits_ = {{D2D1::RectF(10, 10, 50, 50), L"icon:0"}};
        panel.surface_.Move(RECT{100, 100, 400, 300}, true);
    }

    static HWND Hwnd(const TrayPanel& panel) { return panel.surface_.Hwnd(); }
    static void Show(TrayPanel& panel)
    {
        const RECT rect = panel.surface_.Rect();
        panel.surface_.Show(rect, false, POINT{rect.left, rect.top}, false);
    }

    static void Send(TrayPanel& panel, UINT message, WPARAM w, POINT pt)
    {
        LRESULT result = 0;
        EXPECT_TRUE(panel.Message(message, w, MAKELPARAM(pt.x, pt.y), result));
    }
};

} // namespace atrium

// The second tray on a window that is never shown, with its own pointer and buttons.
namespace atrium {

struct SecondTrayTestAccess {
    struct Input {
        POINT cursor{};
        bool left = true, escape = false;
    };
    static void Configure(SecondTray& tray, std::vector<SecondTrayItem> items, Input& input)
    {
        tray.items_ = std::move(items);
        tray.layout_ = LayoutSecondTray(tray.items_.size(), false, {}, 1000, 1000);
        tray.body_.Move(RECT{100, 100, 500, 200}, true);
        tray.cursor_ = [&input](POINT& at) { return at = input.cursor, true; };
        tray.keyDown_ = [&input](int vk) { return vk == VK_ESCAPE ? input.escape : input.left; };
    }
    static POINT Cell(const SecondTray& tray, size_t i)
    {
        const auto& r = tray.layout_.cells[i];
        const float s = tray.body_.Scale();
        return {LONG((r.left + r.right) / 2 * s), LONG((r.top + r.bottom) / 2 * s)};
    }
    static POINT Screen(const SecondTray& tray, POINT content) { return tray.body_.ContentToScreen(content); }
    static RECT Rect(const SecondTray& tray) { return tray.body_.Rect(); }
    static HWND Hwnd(const SecondTray& tray) { return tray.body_.Hwnd(); }
    static void Send(SecondTray& tray, UINT message, WPARAM w, POINT content)
    {
        LRESULT result = 0;
        EXPECT_TRUE(tray.Message(message, w, MAKELPARAM(content.x, content.y), result));
    }
    static void Poll(SecondTray& tray) { Send(tray, WM_TIMER, SecondTray::kDragTimer, {}); }
    // The content surface, far off every screen, and its frame and device events as it reports them.
    static void ShowOffScreen(SecondTray& tray) { tray.body_.Show(RECT{-8000, -8000, -7800, -7940}, false, POINT{-8000, -8000}, false, false); }
    static void List(SecondTray& tray, std::vector<SecondTrayItem> items) { tray.items_ = std::move(items); }
    static void Present(SecondTray& tray)
    {
        tray.painted_ = tray.items_;
        tray.body_.onPresented();
    }
    static void LoseDevice(SecondTray& tray) { tray.body_.onLost(); }
    static void Hide(SecondTray& tray) { tray.Hide(); }
    // Two made-up screens off every real one: `narrow` from x rightwards, `wide` left of it.
    static void Screens(SecondTray& tray, LONG x, RECT wide, RECT narrow)
    {
        tray.monitorAt_ = [x](POINT at) { return reinterpret_cast<HMONITOR>(at.x < x ? INT_PTR(1) : INT_PTR(2)); };
        tray.screenOf_ = [wide, narrow](HMONITOR monitor, SecondTray::Screen& out) {
            out = {monitor == reinterpret_cast<HMONITOR>(INT_PTR(1)) ? wide : narrow, 1.f};
            return true;
        };
    }
    static const SecondTrayLayout& Layout(const SecondTray& tray) { return tray.layout_; }
    static std::optional<size_t> Hovered(const SecondTray& tray) { return tray.hover_; }
    static void Hover(SecondTray& tray, size_t i) { tray.Hover(i); }
    static bool Tip(SecondTray& tray, size_t i) // whether a tooltip comes up for a hover left at `i`
    {
        tray.hover_ = i;
        tray.ShowTip();
        const bool shown = tray.tip_.Visible();
        tray.HideTip();
        tray.hover_.reset();
        return shown;
    }
};

} // namespace atrium

namespace {

SecondTrayItem TestItem(const wchar_t* exe, const wchar_t* host)
{
    auto icon = std::make_shared<TrayIcon>();
    icon->exe = exe;
    icon->hostKey = host;
    SecondTrayItem item;
    item.icon = std::move(icon);
    return item;
}

struct SecondTrayEvents {
    int clicks = 0, rightClicks = 0, drags = 0, drops = 0, cancels = 0;
    std::wstring clicked, dropped;
    POINT droppedAt{};
    void Bind(SecondTray& tray)
    {
        tray.onClick = [this](const SecondTrayItem& item, RECT, bool right) {
            ++(right ? rightClicks : clicks);
            clicked = item.icon->exe;
        };
        tray.onIconDrag = [this](const TrayIcon&, POINT) { ++drags; };
        tray.onIconDrop = [this](const TrayIcon& icon, POINT at) { ++drops, dropped = icon.exe, droppedAt = at; };
        tray.onIconDragCancel = [this] { ++cancels; };
    }
};

POINT Beyond(POINT from) { return {from.x + 40, from.y + 40}; }

// No calls to SendInput/SetCursorPos or real shell windows: the production
// interaction algorithm runs against a deterministic desktop and input queue.
struct Desktop {
    POINT cursor{30, 40}, target{1820, 1040}, clicked{};
    RECT screen{0, 0, 1920, 1080};
    bool interacting = false, targetAvailable = true, exactHit = true, sendWorks = true;
    int moves = 0, sends = 0;
    std::function<void(DWORD)> wait;
    std::function<void()> hit;
    std::function<void()> targetRead;
    bool Cursor(POINT& p)
    {
        p = cursor;
        return true;
    }
    bool Move(POINT p)
    {
        ++moves;
        cursor = p;
        return true;
    }
    void Wait(DWORD ms)
    {
        if (wait)
            wait(ms);
    }
    bool Interacting() { return interacting; }
    bool Target(POINT& p)
    {
        if (targetRead)
            targetRead();
        p = target;
        return targetAvailable;
    }
    bool TargetAt(POINT)
    {
        if (hit)
            hit();
        return exactHit;
    }
    bool Send(POINT p)
    {
        ++sends;
        std::array<INPUT, 3> input{};
        EXPECT_TRUE(RightClickInputs(p, screen, input)) << "a real click must have valid virtual desktop coordinates";
        // A pending physical move arrives just before the batch. The batch
        // must reposition first, then press/release, without interleaving.
        cursor = {200, 250};
        EXPECT_EQ(input[0].mi.dwFlags & (MOUSEEVENTF_MOVE | MOUSEEVENTF_ABSOLUTE | MOUSEEVENTF_VIRTUALDESK),
                  DWORD(MOUSEEVENTF_MOVE | MOUSEEVENTF_ABSOLUTE | MOUSEEVENTF_VIRTUALDESK))
            << "batch positions on virtual desktop";
        cursor.x = LONG(int64_t(input[0].mi.dx) * (screen.right - screen.left) / 65536) + screen.left;
        cursor.y = LONG(int64_t(input[0].mi.dy) * (screen.bottom - screen.top) / 65536) + screen.top;
        EXPECT_EQ(input[1].mi.dwFlags, DWORD(MOUSEEVENTF_RIGHTDOWN)) << "batch has balanced right button events after positioning";
        EXPECT_EQ(input[2].mi.dwFlags, DWORD(MOUSEEVENTF_RIGHTUP)) << "batch has balanced right button events after positioning";
        clicked = cursor;
        return sendWorks;
    }
};

TEST(TrayInteractionTest, StationaryAndVirtualDesktopClicks)
{
    Desktop d;
    EXPECT_EQ(RightClick(d), PointerClick::Sent) << "stationary primary icon is clicked even if motion precedes the input batch";
    EXPECT_EQ(d.sends, 1) << "stationary primary icon is clicked even if motion precedes the input batch";
    EXPECT_TRUE(SamePoint(d.clicked, d.target)) << "stationary primary icon is clicked even if motion precedes the input batch";
    EXPECT_TRUE(SamePoint(d.cursor, {30, 40})) << "stationary pointer restored after menu settling";

    d = {};
    d.target = {1790, 870};
    EXPECT_EQ(RightClick(d), PointerClick::Sent) << "a verified overflow button above the primary taskbar is eligible";
    EXPECT_TRUE(SamePoint(d.clicked, d.target)) << "a verified overflow button above the primary taskbar is eligible";

    d = {};
    d.screen = {-2560, -1440, 1920, 1080};
    d.target = {-2200, -1000};
    EXPECT_EQ(RightClick(d), PointerClick::Sent) << "negative monitor origins are positioned on the full virtual desktop";
    EXPECT_TRUE(SamePoint(d.clicked, d.target)) << "negative monitor origins are positioned on the full virtual desktop";
}

TEST(TrayInteractionTest, MotionAndInteractionCancellation)
{
    Desktop d;
    d.wait = [&](DWORD ms) {
        if (ms == 60)
            d.cursor = {200, 250};
    };
    EXPECT_EQ(RightClick(d), PointerClick::Cancelled) << "user motion during delay cancels input without pulling cursor back";
    EXPECT_EQ(d.sends, 0) << "user motion during delay cancels input without pulling cursor back";
    EXPECT_TRUE(SamePoint(d.cursor, {200, 250})) << "user motion during delay cancels input without pulling cursor back";
    EXPECT_EQ(d.moves, 1) << "user motion during delay cancels input without pulling cursor back";

    d = {};
    d.hit = [&] { d.cursor = {210, 260}; };
    EXPECT_EQ(RightClick(d), PointerClick::Cancelled) << "user motion during a slow UIA hit test also cancels";
    EXPECT_EQ(d.sends, 0) << "user motion during a slow UIA hit test also cancels";
    EXPECT_TRUE(SamePoint(d.cursor, {210, 260})) << "user motion during a slow UIA hit test also cancels";

    d = {};
    d.exactHit = false;
    d.hit = [&] { d.cursor = {210, 260}; };
    EXPECT_EQ(RightClick(d), PointerClick::Cancelled) << "motion during a failed hit test still cancels all fallback routes";
    EXPECT_EQ(d.sends, 0) << "motion during a failed hit test still cancels all fallback routes";

    d = {};
    d.targetRead = [&] { d.cursor = {230, 280}; };
    EXPECT_EQ(RightClick(d), PointerClick::Cancelled) << "motion during initial UIA bounds lookup is not overwritten";
    EXPECT_EQ(d.moves, 0) << "motion during initial UIA bounds lookup is not overwritten";
    EXPECT_EQ(d.sends, 0) << "motion during initial UIA bounds lookup is not overwritten";

    d = {};
    d.targetAvailable = false;
    d.targetRead = [&] { d.cursor = {230, 280}; };
    EXPECT_EQ(RightClick(d), PointerClick::Cancelled) << "motion during failed bounds lookup cancels fallback as well";
    EXPECT_EQ(d.sends, 0) << "motion during failed bounds lookup cancels fallback as well";

    d = {};
    d.wait = [&](DWORD ms) {
        if (ms == 180)
            d.cursor = {220, 270};
    };
    EXPECT_EQ(RightClick(d), PointerClick::Sent) << "motion after click is not overwritten by cursor restoration";
    EXPECT_TRUE(SamePoint(d.cursor, {220, 270})) << "motion after click is not overwritten by cursor restoration";
    EXPECT_EQ(d.moves, 1) << "motion after click is not overwritten by cursor restoration";

    d = {};
    d.interacting = true;
    EXPECT_EQ(RightClick(d), PointerClick::Cancelled) << "held mouse buttons or modifiers prevent a synthetic click";
    EXPECT_EQ(d.moves, 0) << "held mouse buttons or modifiers prevent a synthetic click";
    EXPECT_EQ(d.sends, 0) << "held mouse buttons or modifiers prevent a synthetic click";

    d = {};
    d.wait = [&](DWORD ms) {
        if (ms == 60)
            d.interacting = true;
    };
    EXPECT_EQ(RightClick(d), PointerClick::Cancelled) << "a button pressed during delay cancels without dragging cursor";
    EXPECT_EQ(d.sends, 0) << "a button pressed during delay cancels without dragging cursor";
    EXPECT_EQ(d.moves, 1) << "a button pressed during delay cancels without dragging cursor";
}

TEST(TrayInteractionTest, UnavailableAndStaleTargetFailures)
{
    Desktop d;
    d.exactHit = false;
    EXPECT_EQ(RightClick(d), PointerClick::Unavailable) << "a taskbar sibling or covering window is not the selected button";
    EXPECT_EQ(d.sends, 0) << "a taskbar sibling or covering window is not the selected button";
    EXPECT_TRUE(SamePoint(d.cursor, {30, 40})) << "a taskbar sibling or covering window is not the selected button";

    d = {};
    d.wait = [&](DWORD ms) {
        if (ms == 60)
            ++d.target.x;
    };
    EXPECT_EQ(RightClick(d), PointerClick::Unavailable) << "taskbar animation or icon reordering invalidates stale coordinates";
    EXPECT_EQ(d.sends, 0) << "taskbar animation or icon reordering invalidates stale coordinates";

    d = {};
    d.targetAvailable = false;
    EXPECT_EQ(RightClick(d), PointerClick::Unavailable) << "unavailable or offscreen target never moves or clicks pointer";
    EXPECT_EQ(d.moves, 0) << "unavailable or offscreen target never moves or clicks pointer";
    EXPECT_EQ(d.sends, 0) << "unavailable or offscreen target never moves or clicks pointer";

    d = {};
    d.sendWorks = false;
    EXPECT_EQ(RightClick(d), PointerClick::Unavailable) << "blocked input restores stationary pointer and reports failure";
    EXPECT_TRUE(SamePoint(d.cursor, {30, 40})) << "blocked input restores stationary pointer and reports failure";
}

TEST(TrayInteractionTest, RightClickInputsValidationAndRoundTrip)
{
    std::array<INPUT, 3> input{};
    EXPECT_FALSE(RightClickInputs({1920, 20}, {0, 0, 1920, 1080}, input)) << "outside virtual desktop rejected";
    EXPECT_FALSE(RightClickInputs({0, 0}, {0, 0, 0, 100}, input)) << "empty desktop rejected before division";
    EXPECT_TRUE(RightClickInputs({-1, -1}, {-1, -1, 0, 0}, input)) << "single pixel desktop uses its centre";
    EXPECT_EQ(input[0].mi.dx, 32768) << "single pixel desktop uses its centre";
    EXPECT_EQ(input[0].mi.dy, 32768) << "single pixel desktop uses its centre";
    for (POINT p : {POINT{-2560, -1440}, POINT{1919, 1079}, POINT{0, 0}}) {
        const RECT screen{-2560, -1440, 1920, 1080};
        EXPECT_TRUE(RightClickInputs(p, screen, input)) << "virtual desktop corners accepted";
        EXPECT_EQ(LONG(int64_t(input[0].mi.dx) * 4480 / 65536) - 2560, p.x) << "absolute coordinates round-trip to intended pixel";
        EXPECT_EQ(LONG(int64_t(input[0].mi.dy) * 2520 / 65536) - 1440, p.y) << "absolute coordinates round-trip to intended pixel";
    }
}

TEST(TrayInteractionTest, TrayIconDragDropsLiveIconAtScreenPoint)
{
    TrayModel model(nullptr, WM_APP);
    TrayPanel panel(GetModuleHandleW(nullptr), model);
    TrayIcon icon;
    icon.exe = L"C:\\Apps\\Chat.exe";
    icon.tip = L"Chat";
    TrayPanelTestAccess::ConfigureOneIcon(panel, icon);

    std::wstring droppedExe;
    POINT droppedAt{};
    int drops = 0, dragMoves = 0, cancels = 0;
    panel.onIconDrag = [&](const TrayIcon&, POINT) { ++dragMoves; };
    panel.onIconDragCancel = [&] { ++cancels; };
    panel.onIconDrop = [&](const TrayIcon& dropped, POINT at) {
        ++drops;
        droppedExe = dropped.exe;
        droppedAt = at;
        return true;
    };

    TrayPanelTestAccess::Send(panel, WM_LBUTTONDOWN, MK_LBUTTON, {20, 20});
    EXPECT_EQ(GetCapture(), TrayPanelTestAccess::Hwnd(panel));
    TrayPanelTestAccess::Send(panel, WM_MOUSEMOVE, MK_LBUTTON, {20 + GetSystemMetrics(SM_CXDRAG) + 1, 20});
    TrayPanelTestAccess::Send(panel, WM_MOUSEMOVE, MK_LBUTTON, {180, 5});
    TrayPanelTestAccess::Send(panel, WM_LBUTTONUP, 0, {180, 5});

    EXPECT_EQ(drops, 1) << "crossing the system drag threshold offers the live icon to the menu bar";
    EXPECT_EQ(dragMoves, 2) << "drag start and the final pointer position both drive the visible drag preview";
    EXPECT_EQ(cancels, 0) << "a completed drop is not also cancelled";
    EXPECT_EQ(droppedExe, icon.exe);
    EXPECT_EQ(droppedAt.x, 280);
    EXPECT_EQ(droppedAt.y, 105);
    EXPECT_EQ(GetCapture(), nullptr);
}

TEST(TrayInteractionTest, TrayIconDragReportsMotionAndCancellation)
{
    TrayModel model(nullptr, WM_APP);
    TrayPanel panel(GetModuleHandleW(nullptr), model);
    TrayIcon icon;
    icon.exe = L"C:\\Apps\\Chat.exe";
    TrayPanelTestAccess::ConfigureOneIcon(panel, icon);

    std::vector<POINT> previewAt;
    int cancels = 0;
    panel.onIconDrag = [&](const TrayIcon&, POINT at) { previewAt.push_back(at); };
    panel.onIconDragCancel = [&] { ++cancels; };

    TrayPanelTestAccess::Send(panel, WM_LBUTTONDOWN, MK_LBUTTON, {20, 20});
    const int dragX = 20 + GetSystemMetrics(SM_CXDRAG) + 1;
    TrayPanelTestAccess::Send(panel, WM_MOUSEMOVE, MK_LBUTTON, {dragX, 20});
    TrayPanelTestAccess::Send(panel, WM_MOUSEMOVE, MK_LBUTTON, {180, 5});
    ASSERT_EQ(previewAt.size(), 2u);
    EXPECT_EQ(previewAt[0].x, 100 + dragX);
    EXPECT_EQ(previewAt[0].y, 120);
    EXPECT_EQ(previewAt[1].x, 280);
    EXPECT_EQ(previewAt[1].y, 105);

    TrayPanelTestAccess::Send(panel, WM_MOUSEMOVE, 0, {180, 5});
    EXPECT_EQ(cancels, 1) << "losing the held button clears the ghost and every menu bar's insertion preview";
    EXPECT_EQ(GetCapture(), nullptr);
}

TEST(TrayInteractionTest, SecondButtonCancelsActiveIconDrag)
{
    TrayModel model(nullptr, WM_APP);
    TrayPanel panel(GetModuleHandleW(nullptr), model);
    TrayIcon icon;
    icon.exe = L"C:\\Apps\\Chat.exe";
    TrayPanelTestAccess::ConfigureOneIcon(panel, icon);
    int cancels = 0, drops = 0;
    panel.onIconDragCancel = [&] { ++cancels; };
    panel.onIconDrop = [&](const TrayIcon&, POINT) {
        ++drops;
        return true;
    };

    TrayPanelTestAccess::Send(panel, WM_LBUTTONDOWN, MK_LBUTTON, {20, 20});
    TrayPanelTestAccess::Send(panel, WM_MOUSEMOVE, MK_LBUTTON, {20 + GetSystemMetrics(SM_CXDRAG) + 1, 20});
    TrayPanelTestAccess::Send(panel, WM_RBUTTONDOWN, MK_LBUTTON | MK_RBUTTON, {80, 20});
    EXPECT_EQ(cancels, 1);
    EXPECT_EQ(GetCapture(), nullptr);
    TrayPanelTestAccess::Send(panel, WM_RBUTTONUP, 0, {80, 20});
    EXPECT_EQ(drops, 0);
}

TEST(TrayInteractionTest, SourceIconExitCancelsActiveDragWithoutReorderingPanel)
{
    TrayModel model(nullptr, WM_APP);
    TrayPanel panel(GetModuleHandleW(nullptr), model);
    TrayIcon icon;
    icon.exe = L"C:\\Apps\\Chat.exe";
    icon.hostKey = L"test-icon";
    TrayPanelTestAccess::ConfigureOneIcon(panel, icon);
    TrayPanelTestAccess::Show(panel);
    int cancels = 0, drops = 0;
    panel.onIconDragCancel = [&] { ++cancels; };
    panel.onIconDrop = [&](const TrayIcon&, POINT) {
        ++drops;
        return true;
    };

    TrayPanelTestAccess::Send(panel, WM_LBUTTONDOWN, MK_LBUTTON, {20, 20});
    TrayPanelTestAccess::Send(panel, WM_MOUSEMOVE, MK_LBUTTON, {20 + GetSystemMetrics(SM_CXDRAG) + 1, 20});
    panel.Refresh();

    EXPECT_EQ(cancels, 1);
    EXPECT_EQ(GetCapture(), nullptr);
    TrayPanelTestAccess::Send(panel, WM_LBUTTONUP, 0, {180, 5});
    EXPECT_EQ(drops, 0);
}

TEST(TrayInteractionTest, TrayIconSmallMotionDoesNotDrop)
{
    TrayModel model(nullptr, WM_APP);
    TrayPanel panel(GetModuleHandleW(nullptr), model);
    TrayIcon icon;
    icon.tip = L"Unidentified test icon";
    TrayPanelTestAccess::ConfigureOneIcon(panel, icon);

    int drops = 0;
    panel.onIconDrop = [&](const TrayIcon&, POINT) {
        ++drops;
        return true;
    };
    TrayPanelTestAccess::Send(panel, WM_LBUTTONDOWN, MK_LBUTTON, {20, 20});
    TrayPanelTestAccess::Send(panel, WM_MOUSEMOVE, MK_LBUTTON, {22, 22});
    TrayPanelTestAccess::Send(panel, WM_LBUTTONUP, 0, {22, 22});

    EXPECT_EQ(drops, 0) << "an ordinary click inside the drag threshold never pins an app";
    EXPECT_EQ(GetCapture(), nullptr);
}

TEST(TrayInteractionTest, SecondTrayClickAndDragAreDistinct)
{
    SecondTray tray(GetModuleHandleW(nullptr));
    SecondTrayTestAccess::Input input;
    SecondTrayTestAccess::Configure(tray, {TestItem(L"C:\\Apps\\Chat.exe", L"a"), TestItem(L"C:\\Apps\\Mail.exe", L"b")}, input);
    SecondTrayEvents events;
    events.Bind(tray);
    const POINT first = SecondTrayTestAccess::Cell(tray, 0), second = SecondTrayTestAccess::Cell(tray, 1);

    SecondTrayTestAccess::Send(tray, WM_LBUTTONDOWN, MK_LBUTTON, second);
    EXPECT_EQ(GetCapture(), SecondTrayTestAccess::Hwnd(tray));
    SecondTrayTestAccess::Send(tray, WM_MOUSEMOVE, MK_LBUTTON, {second.x + 1, second.y + 1});
    SecondTrayTestAccess::Send(tray, WM_LBUTTONUP, 0, {second.x + 1, second.y + 1});
    EXPECT_EQ(events.clicks, 1);
    EXPECT_EQ(events.clicked, L"C:\\Apps\\Mail.exe");
    EXPECT_EQ(events.drags, 0) << "a press inside the system drag threshold is a click";
    EXPECT_EQ(GetCapture(), nullptr);

    SecondTrayTestAccess::Send(tray, WM_LBUTTONDOWN, MK_LBUTTON, first);
    SecondTrayTestAccess::Send(tray, WM_MOUSEMOVE, MK_LBUTTON, Beyond(first));
    SecondTrayTestAccess::Send(tray, WM_LBUTTONUP, 0, Beyond(first));
    EXPECT_EQ(events.drops, 1);
    EXPECT_EQ(events.dropped, L"C:\\Apps\\Chat.exe");
    EXPECT_EQ(events.droppedAt.x, SecondTrayTestAccess::Screen(tray, Beyond(first)).x);
    EXPECT_EQ(events.clicks, 1) << "a drag never also clicks";
    EXPECT_EQ(events.cancels, 0);

    SecondTrayTestAccess::Send(tray, WM_RBUTTONDOWN, MK_RBUTTON, first);
    SecondTrayTestAccess::Send(tray, WM_RBUTTONUP, 0, first);
    EXPECT_EQ(events.rightClicks, 1) << "the app's own menu stays on the right button";
}

TEST(TrayInteractionTest, SecondTrayDragCancelsWithoutClickOrDrop)
{
    SecondTray tray(GetModuleHandleW(nullptr));
    SecondTrayTestAccess::Input input;
    SecondTrayTestAccess::Configure(tray, {TestItem(L"C:\\Apps\\Chat.exe", L"a")}, input);
    SecondTrayEvents events;
    events.Bind(tray);
    const POINT cell = SecondTrayTestAccess::Cell(tray, 0);
    const auto startDrag = [&] {
        SecondTrayTestAccess::Send(tray, WM_LBUTTONDOWN, MK_LBUTTON, cell);
        SecondTrayTestAccess::Send(tray, WM_MOUSEMOVE, MK_LBUTTON, Beyond(cell));
    };

    startDrag();
    input.escape = true;
    SecondTrayTestAccess::Poll(tray);
    input.escape = false;
    EXPECT_EQ(events.cancels, 1) << "Escape";

    startDrag();
    SecondTrayTestAccess::Send(tray, WM_CAPTURECHANGED, 0, {});
    EXPECT_EQ(events.cancels, 2) << "capture taken away";

    startDrag();
    SecondTrayTestAccess::Send(tray, WM_RBUTTONDOWN, MK_LBUTTON | MK_RBUTTON, cell);
    SecondTrayTestAccess::Send(tray, WM_RBUTTONUP, 0, cell);
    EXPECT_EQ(events.cancels, 3) << "the other button";

    startDrag();
    tray.Update(Settings{}, {}, {}, false); // the app left the tray
    EXPECT_EQ(events.cancels, 4) << "the dragged app exited";

    EXPECT_EQ(events.drops, 0);
    EXPECT_EQ(events.clicks, 0);
    EXPECT_EQ(events.rightClicks, 0);
    EXPECT_EQ(GetCapture(), nullptr);
}

TEST(TrayInteractionTest, SecondTrayPollDeliversAWithheldRelease)
{
    SecondTray tray(GetModuleHandleW(nullptr));
    SecondTrayTestAccess::Input input;
    SecondTrayTestAccess::Configure(tray, {TestItem(L"C:\\Apps\\Chat.exe", L"a")}, input);
    SecondTrayEvents events;
    events.Bind(tray);
    const POINT cell = SecondTrayTestAccess::Cell(tray, 0);

    SecondTrayTestAccess::Send(tray, WM_LBUTTONDOWN, MK_LBUTTON, cell);
    input.cursor = SecondTrayTestAccess::Screen(tray, Beyond(cell));
    SecondTrayTestAccess::Poll(tray);
    input.left = false; // released off the window: no button-up reaches a non-activating window
    SecondTrayTestAccess::Poll(tray);
    EXPECT_EQ(events.drops, 1);
    EXPECT_EQ(GetCapture(), nullptr);
}

TEST(TrayInteractionTest, SecondTrayWindowDragSavesItsPlaceOrGoesBack)
{
    SecondTray tray(GetModuleHandleW(nullptr));
    SecondTrayTestAccess::Input input;
    SecondTrayTestAccess::Configure(tray, {TestItem(L"C:\\Apps\\Chat.exe", L"a")}, input);
    SecondTrayEvents events;
    events.Bind(tray);
    bool save = false;
    int places = 0;
    tray.onPlace = [&](const std::wstring&, int x, int y) {
        ++places;
        EXPECT_GE(x, 0);
        EXPECT_LE(x, 1000);
        EXPECT_GE(y, 0);
        EXPECT_LE(y, 1000);
        return save;
    };
    const POINT grip{2, 2}; // the glass beside the icons
    const RECT home = SecondTrayTestAccess::Rect(tray);
    const auto drag = [&] {
        input.left = true;
        input.cursor = SecondTrayTestAccess::Screen(tray, grip);
        SecondTrayTestAccess::Send(tray, WM_LBUTTONDOWN, MK_LBUTTON, grip);
        input.cursor = {input.cursor.x + 200, input.cursor.y + 150};
        SecondTrayTestAccess::Poll(tray);
    };

    drag();
    const RECT moved = SecondTrayTestAccess::Rect(tray);
    EXPECT_NE(moved.left, home.left);
    input.left = false;
    SecondTrayTestAccess::Poll(tray);
    EXPECT_EQ(places, 1);
    const RECT back = SecondTrayTestAccess::Rect(tray);
    EXPECT_TRUE(EqualRect(&back, &home)) << "a place that could not be saved is undone";

    save = true;
    drag();
    input.left = false;
    SecondTrayTestAccess::Poll(tray);
    const RECT kept = SecondTrayTestAccess::Rect(tray);
    EXPECT_EQ(places, 2);
    EXPECT_FALSE(EqualRect(&kept, &home));
    EXPECT_EQ(events.clicks + events.drags + events.drops, 0) << "moving the window moves no icon";
}

TEST(TrayInteractionTest, PanelDropInsertsBesideTheNearestCell)
{
    TrayModel model(nullptr, WM_APP);
    TrayPanel panel(GetModuleHandleW(nullptr), model);
    TrayIcon icon;
    icon.exe = L"C:\\Apps\\Chat.exe";
    TrayPanelTestAccess::ConfigureOneIcon(panel, icon);
    EXPECT_FALSE(panel.DropAt({150, 150})) << "a closed panel takes no drop";
    TrayPanelTestAccess::Show(panel);
    const RECT bounds = panel.Bounds();
    const auto before = panel.DropAt({bounds.left + 1, bounds.top + 1});
    const auto after = panel.DropAt({bounds.right - 1, bounds.top + 1});
    ASSERT_TRUE(before);
    ASSERT_TRUE(after);
    EXPECT_EQ(before->index, 0u);
    EXPECT_EQ(after->index, 1u);
    EXPECT_LT(before->line.left, after->line.left);
    EXPECT_FALSE(panel.DropAt({bounds.right + 20, bounds.top + 1}));
    panel.Close();
}

TEST(TrayInteractionTest, SecondTrayTakesAnIconOverOnlyOnceItsFrameIsPresented)
{
    SecondTray tray(GetModuleHandleW(nullptr));
    const auto chat = TestItem(L"C:\\Apps\\Chat.exe", L"a"), mail = TestItem(L"C:\\Apps\\Mail.exe", L"b");
    int changes = 0;
    tray.onPresentedChanged = [&] { ++changes; };
    SecondTrayTestAccess::List(tray, {chat});
    SecondTrayTestAccess::ShowOffScreen(tray);
    EXPECT_FALSE(tray.Holds(*chat.icon)) << "a window on screen with no presented frame holds nothing";

    SecondTrayTestAccess::Present(tray);
    EXPECT_TRUE(tray.Holds(*chat.icon));
    EXPECT_EQ(changes, 1);
    SecondTrayTestAccess::Present(tray);
    EXPECT_EQ(changes, 1) << "an unchanged frame reports nothing";

    SecondTrayTestAccess::List(tray, {chat, mail});
    EXPECT_TRUE(tray.Holds(*chat.icon));
    EXPECT_FALSE(tray.Holds(*mail.icon)) << "a new item keeps its normal entry until it is painted";
    SecondTrayTestAccess::Present(tray);
    EXPECT_TRUE(tray.Holds(*mail.icon));

    SecondTrayTestAccess::List(tray, {mail});
    EXPECT_FALSE(tray.Holds(*chat.icon)) << "a removed item is given back at once";

    SecondTrayTestAccess::LoseDevice(tray);
    EXPECT_TRUE(tray.PresentedItems().empty()) << "a lost device restores the normal entries";
    SecondTrayTestAccess::Present(tray);
    EXPECT_TRUE(tray.Holds(*mail.icon));
    SecondTrayTestAccess::Hide(tray);
    EXPECT_TRUE(tray.PresentedItems().empty()) << "so does stepping aside";
}

TEST(TrayInteractionTest, ReleaseBeyondTheThresholdIsADragEvenWithoutAMove)
{
    TrayModel model(nullptr, WM_APP);
    TrayPanel panel(GetModuleHandleW(nullptr), model);
    TrayIcon icon;
    icon.exe = L"C:\\Apps\\Chat.exe";
    TrayPanelTestAccess::ConfigureOneIcon(panel, icon);
    int drops = 0, activations = 0;
    panel.onIconDrop = [&](const TrayIcon&, POINT) { return ++drops, false; };
    panel.onIconActivate = [&](const TrayIcon&) { ++activations; };
    TrayPanelTestAccess::Send(panel, WM_LBUTTONDOWN, MK_LBUTTON, {20, 20});
    TrayPanelTestAccess::Send(panel, WM_LBUTTONUP, 0, {180, 5});
    EXPECT_EQ(drops, 1);
    EXPECT_EQ(activations, 0) << "a quick drag never also clicks";
    EXPECT_EQ(GetCapture(), nullptr);

    SecondTray tray(GetModuleHandleW(nullptr));
    SecondTrayTestAccess::Input input;
    SecondTrayTestAccess::Configure(tray, {TestItem(L"C:\\Apps\\Chat.exe", L"a")}, input);
    SecondTrayEvents events;
    events.Bind(tray);
    const POINT cell = SecondTrayTestAccess::Cell(tray, 0);
    SecondTrayTestAccess::Send(tray, WM_LBUTTONDOWN, MK_LBUTTON, cell);
    SecondTrayTestAccess::Send(tray, WM_LBUTTONUP, 0, Beyond(cell));
    EXPECT_EQ(events.drops, 1);
    EXPECT_EQ(events.clicks, 0);
}

TEST(TrayInteractionTest, TaskbarVisibilityAndExitRestore)
{
    TaskbarVisibility visibility;
    EXPECT_FALSE(visibility.ShouldHide()) << "system taskbar stays visible when user has not hidden it";
    visibility.hidden = true;
    EXPECT_TRUE(visibility.ShouldHide()) << "user hide setting applies without active click";
    ++visibility.reveals;
    EXPECT_FALSE(visibility.ShouldHide()) << "timer/settings/hook must not hide during a click";
    ++visibility.reveals;
    --visibility.reveals;
    EXPECT_FALSE(visibility.ShouldHide()) << "nested reveal cannot hide an outer click";
    --visibility.reveals;
    EXPECT_TRUE(visibility.ShouldHide()) << "last reveal returns to user hide setting";

    std::latch revealed(1), finish(1);
    std::thread worker([&] {
        ++visibility.reveals;
        revealed.count_down();
        finish.wait();
        --visibility.reveals;
    });
    revealed.wait();
    for (int i = 0; i < 2000; ++i)
        EXPECT_FALSE(visibility.ShouldHide()) << "periodic UI checks remain suppressed while worker holds reveal";
    visibility.stopping = true;
    finish.count_down();
    worker.join();
    EXPECT_FALSE(visibility.ShouldHide()) << "exit restoration wins when the final click completes";
    visibility.hidden = false;
    EXPECT_FALSE(visibility.ShouldHide()) << "turning user hide setting off is preserved";
}

} // namespace

TEST(TrayInteractionTest, SecondTrayDropsAHoverTheShorterLayoutNoLongerHas)
{
    SecondTray tray(GetModuleHandleW(nullptr));
    std::vector<SecondTrayItem> items;
    for (int i = 0; i < 8; ++i) {
        auto item = TestItem((L"C:\\Apps\\" + std::to_wstring(i) + L".exe").c_str(), std::to_wstring(i).c_str());
        const_cast<TrayIcon&>(*item.icon).tip = L"tip";
        items.push_back(std::move(item));
    }
    RECT work{-9000, -9000, -7000, -7900};
    const std::vector<DisplayInfo> displays{{reinterpret_cast<HMONITOR>(INT_PTR(1)), L"only", work, work, true}};
    SecondTrayTestAccess::Screens(tray, 0, work, work);
    tray.Update(Settings{}, items, displays, false);
    ASSERT_EQ(SecondTrayTestAccess::Layout(tray).cells.size(), 8u);
    SecondTrayTestAccess::Hover(tray, 7);

    work.right = work.left + 200; // the work area shrank under the resting pointer
    SecondTrayTestAccess::Screens(tray, 0, work, work);
    tray.Update(Settings{}, items, displays, false);
    ASSERT_LT(SecondTrayTestAccess::Layout(tray).cells.size(), 8u);
    EXPECT_FALSE(SecondTrayTestAccess::Hovered(tray));
    EXPECT_FALSE(SecondTrayTestAccess::Tip(tray, 7)) << "an index past the cells names no tooltip";
    SecondTrayTestAccess::Hide(tray);
}

TEST(TrayInteractionTest, SecondTrayDraggedToASmallerScreenTakesItsSizeAndStaysThere)
{
    SecondTray tray(GetModuleHandleW(nullptr));
    const std::vector<SecondTrayItem> items{TestItem(L"C:\\Apps\\Chat.exe", L"a"), TestItem(L"C:\\Apps\\Mail.exe", L"b")};
    const RECT wide{-12000, -9000, -9000, -7900}, narrow{-9000, -9000, -8200, -8400};
    const std::vector<DisplayInfo> displays{{reinterpret_cast<HMONITOR>(INT_PTR(1)), L"wide", wide, wide, true},
                                            {reinterpret_cast<HMONITOR>(INT_PTR(2)), L"narrow", narrow, narrow, false}};
    SecondTrayTestAccess::Screens(tray, narrow.left, wide, narrow);
    SecondTrayTestAccess::Input input;
    SecondTrayTestAccess::Configure(tray, {}, input);
    Settings settings;
    settings.secondTrayLength = 1600; // wider than the narrow screen
    tray.Update(settings, items, displays, false);
    ASSERT_EQ(SecondTrayTestAccess::Layout(tray).size.width, 1600.f);
    const RECT home = SecondTrayTestAccess::Rect(tray);

    std::wstring saved;
    bool save = false;
    tray.onPlace = [&](const std::wstring& id, int, int) { return saved = id, save; };
    const POINT grip{2, 2};
    const auto drag = [&] {
        input.left = true;
        input.cursor = SecondTrayTestAccess::Screen(tray, grip);
        SecondTrayTestAccess::Send(tray, WM_LBUTTONDOWN, MK_LBUTTON, grip);
        input.cursor = {narrow.left + 40, narrow.top + 200};
        SecondTrayTestAccess::Poll(tray);
        const RECT at = SecondTrayTestAccess::Rect(tray);
        EXPECT_GE(at.left, narrow.left);
        EXPECT_LE(at.right, narrow.right) << "laid out for the screen under the pointer";
        input.left = false;
        SecondTrayTestAccess::Poll(tray);
    };

    drag();
    EXPECT_EQ(saved, L"narrow");
    const RECT back = SecondTrayTestAccess::Rect(tray);
    EXPECT_TRUE(EqualRect(&back, &home));
    EXPECT_EQ(SecondTrayTestAccess::Layout(tray).size.width, 1600.f) << "a refused move gets its size back";

    save = true;
    drag();
    EXPECT_EQ(saved, L"narrow") << "letting go there keeps that screen";
    const RECT kept = SecondTrayTestAccess::Rect(tray);
    EXPECT_GE(kept.left, narrow.left);
    EXPECT_LE(kept.right, narrow.right);
    SecondTrayTestAccess::Hide(tray);
}
