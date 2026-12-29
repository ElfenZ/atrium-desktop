// SIMULATION - not production code. "A panel is open, a card arrives" without a window, a renderer or
// a message loop.
//
// Why a replica: Notifications::Post / Layout(Mode::Popup) / HandleTimerMessage(kHoldTimer) live in
// ui/notifications.cpp and construct real Surfaces (DirectComposition windows) and arm timers on them.
// This file restates the hold path and the timer re-check over an in-memory clock. Borrowed from
// production: notification::AcceptsNotificationPopup (ui/notification_layout.h), the rule that decides
// whether one popup is allowed in the current user-notification state.
//
// What it shows: a card that arrives while another of Atrium's panels is open is not lost and does not
// produce a second popup; it appears once the panel closes. What it does NOT show: how the real window,
// D3D composition or the message loop behave. This is no evidence about a hung or blocked UI thread.
#include "harness.h"

#include "ui/notification_layout.h"

#include <windows.h>

#include <cstddef>
#include <string>
#include <vector>

using namespace atrium;

namespace {

inline constexpr UINT kHoldMs = 250;            // ui/notifications.cpp: kHoldTimer / kHoldMs
inline constexpr ULONGLONG kTimeoutMs = 6000;   // the default notification timeout (6 s -> ms)
inline constexpr ULONGLONG kTickMs = 50;

// REPLICA of Notifications' popup window, one instance:
//   Layout(Popup): if (!corner_ && held && held()) { hide; SetTimer(kHoldTimer, kHoldMs); return; }
//   HandleTimerMessage(kHoldTimer): if (!held || !held()) { KillTimer; if (!popupIds_.empty()) { Layout; ArmPopupTimer; } }
//   Post: ... popupIds_.insert(front); Layout(Popup); if (!visible) { popupSuppressed = true; return false; }
struct PopupSim {
    bool held = false;
    ULONGLONG now = 0;
    ULONGLONG holdTimerAt = 0;   // 0: no hold timer armed
    ULONGLONG visibleUntil = 0;  // the popup's own timeout
    bool visible = false;
    int popups = 0;              // times the window became visible
    std::vector<uint32_t> pending; // popupIds_, newest first
    std::vector<uint32_t> shown;   // what the window paints (the corners' newest-first stack)
    bool lastPostSuppressed = false;

    bool Post(uint32_t id, QUERY_USER_NOTIFICATION_STATE state, bool quietIsOurs, bool fullScreen, bool notifyFullscreen, bool gameInFront)
    {
        pending.insert(pending.begin(), id);
        lastPostSuppressed = false;
        if (!notification::AcceptsNotificationPopup(state, quietIsOurs, fullScreen, notifyFullscreen, gameInFront)) {
            lastPostSuppressed = true;
            return false;
        }
        Layout();
        if (!visible) {
            lastPostSuppressed = true;
            return false;
        }
        return true;
    }

    void Layout()
    {
        if (pending.empty()) {
            visible = false;
            visibleUntil = 0;
            return;
        }
        if (held) {
            visible = false;
            visibleUntil = 0;
            holdTimerAt = now + kHoldMs;
            return;
        }
        holdTimerAt = 0;
        if (!visible)
            ++popups;
        visible = true;
        visibleUntil = now + kTimeoutMs;
        shown = pending;
    }

    void Tick()
    {
        now += kTickMs;
        if (visible && visibleUntil && now >= visibleUntil) {
            visible = false;
            visibleUntil = 0;
        }
        // HandleTimerMessage(kHoldTimer): a fire while the panel is still open does nothing and the
        // timer stays dead until the next Layout arms it again.
        if (holdTimerAt && now >= holdTimerAt) {
            holdTimerAt = 0;
            if (!held && !pending.empty() && !visible)
                Layout();
        }
    }
};

} // namespace

POC_TEST("ui-block-simulation", HeldPanelDefersTheSinglePopup)
{
    PopupSim sim;
    sim.held = true;
    CHECK_MSG(!sim.Post(1, QUNS_ACCEPTS_NOTIFICATIONS, false, false, false, false), "a card posted while the panel is open does not pop up");
    CHECK_MSG(sim.lastPostSuppressed, "and is marked popupSuppressed (production sets notices_.front().popupSuppressed)");
    CHECK_MSG(!sim.Post(2, QUNS_ACCEPTS_NOTIFICATIONS, false, false, false, false), "the second is held too");
    CHECK_MSG(!sim.Post(3, QUNS_ACCEPTS_NOTIFICATIONS, false, false, false, false), "the third is held too");
    CHECK_EQ(sim.popups, 0);
    CHECK_MSG(sim.holdTimerAt != 0, "Layout while held arms kHoldTimer (SetTimer(v.surface->Hwnd(), kHoldTimer, kHoldMs))");

    // The timer fires 250 ms later with the panel still open: the handler finds held() true and does
    // nothing, so nothing pops up and no second timer is armed.
    while (sim.now < 1200 && sim.holdTimerAt != 0)
        sim.Tick();
    CHECK_EQ(sim.holdTimerAt, 0);
    CHECK_EQ(sim.popups, 0);
    CHECK_MSG(!sim.visible, "no popup while the panel stays open");

    // The panel closes: production calls Layout again (PanelsChanged) and the waiting cards appear
    // once, newest first.
    sim.held = false;
    sim.Layout();
    CHECK_MSG(sim.popups == 1, "exactly one popup, however many cards waited");
    CHECK_MSG(sim.visible, "the popup is visible once the panel is gone");
    CHECK_EQ(int(sim.shown.size()), 3);
    CHECK_MSG(sim.shown == std::vector<uint32_t>({3, 2, 1}), "newest first, the order popupIds_ is filled in");
}

POC_TEST("ui-block-simulation", HoldTimerShowsTheCardWhenThePanelClosedFirst)
{
    // HandleTimerMessage(kHoldTimer): if the panel closed between the Layout and the timer firing, the
    // timer's own re-check shows the waiting card (production: KillTimer, Layout, ArmPopupTimer).
    PopupSim sim;
    sim.held = true;
    CHECK(!sim.Post(30, QUNS_ACCEPTS_NOTIFICATIONS, false, false, false, false));
    sim.held = false;
    for (int i = 0; i < 10 && sim.popups == 0; ++i)
        sim.Tick();
    CHECK_EQ(sim.popups, 1);
    CHECK_MSG(sim.visible, "the timer's own re-check pops the card");
    CHECK_EQ(int(sim.shown.size()), 1);
}

POC_TEST("ui-block-simulation", QuietCausedByAtriumDoesNotSuppressTheCard)
{
    // The quiet-state decision is production code; only the window around it is simulated.
    PopupSim sim;
    CHECK_MSG(sim.Post(10, QUNS_QUIET_TIME, /*quietIsOurs=*/true, false, false, false), "quiet hours Atrium caused still pops the card");
    CHECK_EQ(sim.popups, 1);

    PopupSim userQuiet;
    CHECK_MSG(!userQuiet.Post(11, QUNS_QUIET_TIME, /*quietIsOurs=*/false, false, false, false), "the user's own quiet hours suppress the popup");
    CHECK_EQ(int(userQuiet.pending.size()), 1);

    PopupSim presenting;
    CHECK_MSG(!presenting.Post(12, QUNS_PRESENTATION_MODE, true, false, false, false), "presentation mode suppresses it");
    PopupSim fullScreenGame;
    CHECK_MSG(!fullScreenGame.Post(13, QUNS_ACCEPTS_NOTIFICATIONS, false, true, true, true), "a game in front suppresses it even with notifyFullscreen");
    PopupSim fullScreenApp;
    CHECK_MSG(fullScreenApp.Post(14, QUNS_ACCEPTS_NOTIFICATIONS, false, true, true, false), "a full-screen app with notifyFullscreen shows it");
}

POC_TEST("ui-block-simulation", PopupClosesOnItsTimeoutAndTheCardStays)
{
    PopupSim sim;
    CHECK(sim.Post(20, QUNS_ACCEPTS_NOTIFICATIONS, false, false, false, false));
    const ULONGLONG shownAt = sim.now;
    while (sim.visible && sim.now - shownAt < kTimeoutMs + 2 * kTickMs)
        sim.Tick();
    CHECK_MSG(!sim.visible, "the popup hides when its 6 s timeout ends");
    CHECK_MSG(sim.now - shownAt >= kTimeoutMs, "and not before the timer runs out");
    CHECK_MSG(sim.now - shownAt <= kTimeoutMs + kTickMs, "nor much after it");
    CHECK_EQ(int(sim.pending.size()), 1); // production keeps the notice in notices_
}
