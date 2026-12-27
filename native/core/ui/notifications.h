// Notifications above the bar by default, or at the primary display's top right.
// Top-right arrivals push older cards down; the notification centre uses the same position.
// New notices pop up without taking the focus and time out; the bell opens
// the list, with a capsule like the bar below the cards for its controls,
// unread marks, dismiss and clear. Senders are internal
// (tests, Atrium itself) or, experimentally, the Windows notifications read
// through UserNotificationListener.
#pragma once

#include "bar_edge.h"
#include "notice.h"
#include "shell/notice_coverage.h"
#include "shell/messengers.h"
#include "ui/notification_layout.h"
#include "ui/kit.h"
#include "ui/surface.h"

#include <windows.h>

#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace atrium {

class Notifications {
public:
    explicit Notifications(HINSTANCE instance);

    std::function<RECT()> bellRect; // screen px
    std::function<RECT()> barRect;
    // The second tray while it is on screen: new cards pop up beside it, whatever the placement setting.
    std::function<std::optional<notification::TrayAnchor>()> besideTray;
    std::function<void(int unread)> onUnread;
    // A notice stopped being unread (read, cleared, closed or withdrawn): its app's taskbar badge
    // (a generic Windows-toast badge) is cleared.
    std::function<void(const Notice&)> onRead;
    std::function<bool(const Notice&)> onActivate; // runs the notice's action
    std::function<ToastActivationRequest(const Notice&)> tryToast;
    void FinishActivation(uint64_t id, ToastActivationResult result);
    void CancelToastActivations();
    std::function<IconImage(const Notice&)> resolveIcon; // resolves the sender's app icon for the card
    // True while another of Atrium's panels is open: new cards wait for it to
    // close instead of overlapping it (checked again until then).
    std::function<bool()> held;
    // True while Do Not Disturb is on only to hide the system's banners
    // (Atrium's setting): the cards still pop up then.
    std::function<void()> onUpdatePopupShown;

    bool Post(Notice n, bool silent = false); // Windows toasts always go straight to the center
    void ClearPreparedUpdate();
    void PanelsChanged(); // a panel opened: the cards on screen step aside
    void TrayChanged();   // the second tray appeared, moved, changed its size or left: cards on screen follow
    // The unread badges on screen now, replacing the last set. Cards they account for in full
    // leave the centre and the bell's count; the inbox and popups keep them.
    void SetVisibleNoticeBadges(NoticeBadgeCoverage coverage);
    void ToggleCenter(bool expand = false);
    bool CenterVisible() const { return center_.surface && center_.surface->Visible(); }
    void DismissPopup();
    void Clear();
    void SetOptions(double timeoutSeconds, bool hideBody, const std::wstring& placement, bool notifyFullscreen = false, bool notifyAlways = false,
                    bool showIcon = true);
    void SetDoNotDisturb(bool on);
    bool DoNotDisturb() const { return dnd_; }
    // Corner radius (DIP), the bar's; the cards are concentric with it.
    void SetRadius(float dip);
    int Unread() const;
    bool MarkMessengerRead(Messenger m, DWORD pid = 0);

private:
    friend struct NotificationsTestAccess; // native/tests/notification_stability.cpp
    enum class Mode { Popup, Center };
    struct Hit {
        D2D1_RECT_F rect;
        std::wstring id;
    };
    // A card's displayed place; it eases towards where the layout wants it,
    // so arrivals, expanding, collapsing and closing all glide.
    struct CardAnim {
        float y = 0, inset = 0, alpha = 0;
        float content = 1; // the card's text (cards behind the stack's front show none)
        bool placed = false;
        float x = 0; // a corner's arrivals slide in from the screen edge
        double enterAt = 0; // ... once the cards before it have moved aside (ClockMs)
    };
    struct View {
        std::unique_ptr<Surface> surface;
        std::vector<Hit> hits;
        std::wstring hover, pressed;
        uint64_t pressedFront = 0; // the stack's front card when it was pressed
        bool tracking = false;
        float scroll = 0, scrollTarget = 0, contentH = 0, viewH = 0; // the wheel sets the target; the list glides there
        float contentTop = 0; // top-right centre: cards start below the control capsule
        std::map<uint64_t, CardAnim> cards;
        kit::States states;
        double lastPaint = 0;
        std::wstring rippleId;
        float rippleX = 0, rippleY = 0;
        double rippleMs = 0;
        int regionTop = -1; // window px where the window's region starts (at rest), -1: none
        int regionBottom = -1; // top-right popups leave the desktop below their cards clickable
        std::optional<notification::BesideFlow> beside; // laid out beside the second tray (the popup only)
        // The stack's place: the card in front, in cards (0 the newest),
        // fractional while it moves. The wheel pushes it (momentum, so a
        // flick goes past several cards), then a spring settles it on a
        // card - back from past either end too.
        float stackPos = 0, stackVel = 0;
        float stackGoal = -1;  // the card it settles on; -1: not chosen yet
        int stackFrom = 0;     // the card in front when the wheel started: one notch moves at least one
        bool stackMoving = false;
        ULONGLONG stackFollow = 0; // the last fine wheel step (a touchpad): the stack follows it, then settles
        bool stacked = false;  // the cards are a stack (as last painted)
        size_t count = 0;      // cards shown (as last painted)
        int front = 0;         // the card in front (its text shows)
        uint64_t frontId = 0;  // its notice
        bool snap = false;     // the card size changed: places jump instead of gliding
    };

    struct PaintFrame;
    void CloseCenter();
    void ShowQuickClear(RECT rect, POINT origin);
    void PaintQuickClear(Canvas& c);
    void Paint(Mode mode, Canvas& c);
    void StepCards(View& v, Canvas& c, const std::vector<const Notice*>& shown, PaintFrame& f);
    void StepSingleCard(View& v, Canvas& c, size_t i, const Notice& n, PaintFrame& f);
    void PaintCardLayer(View& v, Canvas& c, const std::vector<const Notice*>& shown, PaintFrame& f);
    void PaintControlsPill(Mode mode, View& v, Canvas& c, size_t shownCount, PaintFrame& f);
    void PaintCard(Canvas& c, const Notice& n, D2D1_RECT_F r, int index, View& v, bool full, float alpha, bool compact, bool identity);
    void PushStack(View& v, size_t n, int wheelDelta); // the wheel over a stack
    bool StepStack(View& v, size_t n, float dtMs);     // true while the stack moves
    // A card at `index` of what `mode` shows was added (+1) or goes (-1):
    // the card in front stays in front.
    void ShiftStack(Mode mode, size_t index, int by);
    void Sweep(); // drops the cards whose closing animation has finished
    bool Message(Mode mode, UINT m, WPARAM w, LPARAM l, LRESULT& result);
    std::wstring HitAt(const View& v, POINT pt) const;
    bool HandleTimerMessage(Mode mode, View& v, WPARAM w);
    void HandleMouseMove(Mode mode, View& v, POINT pt);
    void HandleMouseLeave(Mode mode, View& v);
    void HandleLButtonDown(View& v, POINT pt);
    void HandleLButtonUp(Mode mode, View& v, POINT pt);
    void HandleMouseWheel(Mode mode, View& v, WPARAM w);
    void Click(Mode mode, const std::wstring& id);
    void Activate(uint64_t id);
    void Remove(uint64_t id);
    bool MergeOrIgnoreDuplicate(Notice& n, bool& silent);
    void Changed();       // unread count, layout of visible windows
    void Read(const Notice& n); // fires onRead for a notice going away or being read
    void Layout(Mode mode);
    void LayoutCorner(Mode mode, View& v, size_t shownCount);
    void LayoutAnchored(Mode mode, View& v, size_t shownCount);
    void CommitSurfaceRect(Mode mode, View& v, RECT r, float scale, POINT origin, bool animateShow, bool handoff);
    float CardWidth() const;
    float CardHeight() const;
    float CardRadius() const; // the bar's, as far as the card's height allows
    std::vector<const Notice*> Shown(Mode mode) const;
    bool Listed(const Notice& n) const; // in the centre: not accounted for by a badge on screen
    std::vector<uint64_t> ListedIds() const;
    void KeepStackFront(const std::vector<uint64_t>& before);
    void MarkListedRead(); // what opening the centre reads
    void ShiftOut(Mode mode, uint64_t id); // the card is about to leave what `mode` shows
    void ClearFrom(Mode mode);
    int QuietState() const;
    bool PresentationMode() const;
    void RefreshPrivacy(); // picks the card size: details off, or a presentation running
    // Windows does not announce presentation mode, and a resting card paints nothing: while
    // cards are on screen they ask.
    void OnPrivacyTimer();
    void Reflow();
    void HidePopup(const wchar_t* why);
    void ApplyAlways(bool notifyAlways, bool retime);
    void ArmPopupTimer();
    void OnPopupTimer();
    void OnPopupPresented();
    bool ShowControls(Mode mode) const;
    bool CanCollapse(Mode mode, bool column) const;
    size_t LiveCount(Mode mode) const; // what "clear all" from `mode` would take
    void Withdraw(const Notice& withdrawal);
    void ResetView(View& v);
    View& ViewOf(Mode mode) { return mode == Mode::Popup ? popup_ : center_; }
    const View& ViewOf(Mode mode) const { return mode == Mode::Popup ? popup_ : center_; }

    View popup_, center_, quick_;
    bool openedFromBell_ = false;
    std::vector<Notice> notices_;  // newest first
    std::vector<uint64_t> popupIds_; // shown by the popup, newest first
    bool expanded_ = false;
    uint64_t nextId_ = 1;
    static constexpr UINT_PTR kPopupTimer = 1, kPrivacyTimer = 4;
    static constexpr UINT kPrivacyMs = 500;
    static constexpr double kLeaveMs = 340;
    double timeout_ = 6;
    bool always_ = false;
    bool hideBody_ = false;
    bool compact_ = false, presentation_ = false; // as laid out (RefreshPrivacy)
    std::function<bool()> presentationQuery_;     // tests only; empty: Windows' notification state
    NoticeBadgeCoverage coverage_;                // the badges on screen
    bool showIcon_ = true;
    bool notifyFullscreen_ = false;
    bool dnd_ = false;
    bool corner_ = false, left_ = false, bottom_ = false; // notifyPlacement: a corner of the main screen
    std::optional<notification::TrayAnchor> seenTray_;   // as last reported (TrayChanged)
    // Whether the cards after the first go above it, where this view was laid out.
    bool GrowsUp(const View& v) const { return v.beside ? v.beside->up : corner_ ? bottom_ : barEdge_ != BarEdge::Top; }
    bool LayoutBeside(View& v, const notification::TrayAnchor& anchor, size_t shownCount);
    BarEdge barEdge_ = BarEdge::Bottom;
    ULONGLONG centerClosed_ = 0;
    uint64_t updateNoticeGen_ = 0;
    uint64_t pendingPresentedUpdateGen_ = 0;
    uint64_t acknowledgedUpdateGen_ = 0;
    float radius_ = 20;
    std::map<uint64_t, double> leaving_; // closing cards: ClockMs() when closed
    // Expanding the popup's stack: the cards move over to the list where
    // they are, and glide into the column (no second pop).
    std::map<uint64_t, CardAnim> handoff_;
    RECT handoffRect_{};
    bool handoffPending_ = false;
    uint64_t handoffFront_ = 0;
    bool handoffPopup_ = false; // the popup waits for the list's glass, then goes
};

} // namespace atrium
