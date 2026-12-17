// Sidebar pointer, wheel, splitter drag, keyboard and message handling.
#include "ui/sidebar.h"

#include "posted.h"
#include "shell/shell_launch.h"

#include <windowsx.h>

#include <algorithm>
#include <cmath>

namespace atrium {

namespace {

bool InRect(const D2D1_RECT_F& r, D2D1_POINT_2F p)
{
    return r.right > r.left && r.bottom > r.top && p.x >= r.left && p.x < r.right && p.y >= r.top && p.y < r.bottom;
}

} // namespace

D2D1_RECT_F Sidebar::DeleteButtonRect(const D2D1_RECT_F& cardRect)
{
    const float d = design::kControlIconButtonSmall;
    const float r = cardRect.right - design::kSpaceS;
    const float t = cardRect.top + design::kSpaceS;
    return D2D1::RectF(r - d, t, r, t + d);
}

D2D1_RECT_F Sidebar::RevealButtonRect(float rowTop, float right)
{
    const float d = design::kControlIconButtonSmall;
    const float mid = rowTop + sidebar::kRecentRowH * 0.5f;
    const float r = right - design::kSpaceS;
    return D2D1::RectF(r - d, mid - d * 0.5f, r, mid + d * 0.5f);
}

int Sidebar::HeaderActionAt(D2D1_POINT_2F p) const
{
    for (size_t i = 0; i < sidebar::kSectionCount; ++i)
        if (InRect(headerActionRects_[i], p))
            return static_cast<int>(i);
    return -1;
}

int Sidebar::HeaderAt(D2D1_POINT_2F p) const
{
    for (size_t i = 0; i < sidebar::kSectionCount; ++i)
        if (layout_.sections[i].visible && InRect(layout_.sections[i].header, p))
            return static_cast<int>(i);
    return -1;
}

int Sidebar::SplitterAt(D2D1_POINT_2F p) const
{
    for (size_t i = 0; i < layout_.splitters.size(); ++i)
        if (layout_.splitters[i].draggable && InRect(layout_.splitters[i].hitRect, p))
            return static_cast<int>(i);
    return -1;
}

int Sidebar::ScrollbarAt(D2D1_POINT_2F p) const
{
    for (size_t i = 0; i < sidebar::kSectionCount; ++i) {
        if (MaxScroll(i) <= 1.f)
            continue;
        const D2D1_RECT_F& body = layout_.sections[i].body;
        const float right = body.right + sidebar::kPad;
        if (p.x >= right - design::kControlScrollbarHit && p.x <= right + 2.f && p.y >= body.top && p.y <= body.bottom)
            return static_cast<int>(i);
    }
    return -1;
}

int Sidebar::SectionBodyAt(D2D1_POINT_2F p) const
{
    for (size_t i = 0; i < sidebar::kSectionCount; ++i) {
        const auto& sr = layout_.sections[i];
        if (sr.visible && !sr.collapsed && InRect(sr.body, p))
            return static_cast<int>(i);
    }
    return -1;
}

int Sidebar::ClipCardAt(D2D1_POINT_2F p, bool& onDelete) const
{
    onDelete = false;
    constexpr size_t kSec = static_cast<size_t>(sidebar::Section::Clipboard);
    const auto& sr = layout_.sections[kSec];
    if (!sr.visible || sr.collapsed || !InRect(sr.body, p))
        return -1;
    for (size_t i = 0; i < clipCards_.size(); ++i) {
        const ClipCard& card = clipCards_[i];
        const float y = sr.body.top + card.y - scroll_[kSec];
        const D2D1_RECT_F r = D2D1::RectF(sr.body.left, y, sr.body.right, y + card.h);
        if (InRect(r, p)) {
            onDelete = InRect(DeleteButtonRect(r), p);
            return static_cast<int>(i);
        }
    }
    return -1;
}

int Sidebar::RecentRowAt(D2D1_POINT_2F p, bool& onReveal) const
{
    onReveal = false;
    constexpr size_t kSec = static_cast<size_t>(sidebar::Section::Recent);
    const auto& sr = layout_.sections[kSec];
    if (!sr.visible || sr.collapsed || !InRect(sr.body, p))
        return -1;
    for (size_t i = 0; i < recentRows_.size(); ++i) {
        const RecentRow& row = recentRows_[i];
        if (row.header)
            continue;
        const float y = sr.body.top + row.y - scroll_[kSec];
        const D2D1_RECT_F r = D2D1::RectF(sr.body.left, y, sr.body.right, y + row.h);
        if (InRect(r, p)) {
            onReveal = InRect(RevealButtonRect(y, sr.body.right), p);
            return static_cast<int>(i);
        }
    }
    return -1;
}

void Sidebar::ClearHover()
{
    headerHover_ = headerActionHover_ = splitterHover_ = -1;
    clipCardHover_ = recentRowHover_ = -1;
    clipDeleteHover_ = clipEmptyBtnHover_ = recentRevealHover_ = false;
    scrollHover_ = {};
}

bool Sidebar::OnTimer(WPARAM id)
{
    if (id == kFinishCloseTimer) {
        KillTimer(surface_.Hwnd(), kFinishCloseTimer);
        if (retracting_)
            FinishClose();
        return true;
    }
    if (id == kEdgePollTimer) {
        PollEdgeSummon();
        return true;
    }
    if (id == kLeaveCheckTimer) {
        PollEdgeLeave();
        return true;
    }
    if (id == kScrollFadeTimer) {
        KillTimer(surface_.Hwnd(), kScrollFadeTimer);
        if (surface_.Visible())
            surface_.Invalidate();
        return true;
    }
    if (id == kPasteSendTimer) {
        KillTimer(surface_.Hwnd(), kPasteSendTimer);
        SendPasteKeystroke();
        return true;
    }
    return false;
}

void Sidebar::OnMouseMove(POINT pt)
{
    const float s = std::max(1.f, surface_.Scale());
    const D2D1_POINT_2F p{static_cast<float>(pt.x) / s, static_cast<float>(pt.y) / s};

    if (splitterDragging_ >= 0) {
        config_.weights =
            sidebar::DragSplitter(splitterDragBaseCfg_, splitterDragBaseLayout_, static_cast<size_t>(splitterDragging_), p.y - splitterDragStartY_);
        UpdateLayout();
        surface_.Invalidate();
        return;
    }
    if (scrollDraggingSec_ >= 0) {
        DragScrollTo(static_cast<size_t>(scrollDraggingSec_), p.y);
        return;
    }

    if (!tracking_) {
        TRACKMOUSEEVENT tme{sizeof(tme), TME_LEAVE, surface_.Hwnd(), 0};
        tracking_ = TrackMouseEvent(&tme) != FALSE;
    }

    bool dirty = false;
    const int sp = SplitterAt(p);
    if (sp != splitterHover_) {
        splitterHover_ = sp;
        dirty = true;
    }
    const int sb = sp >= 0 ? -1 : ScrollbarAt(p);
    for (size_t i = 0; i < sidebar::kSectionCount; ++i) {
        const bool on = sb == static_cast<int>(i);
        if (on != scrollHover_[i]) {
            scrollHover_[i] = on;
            if (on)
                NoteScrollActivity(i);
            dirty = true;
        }
    }
    const int hdrAct = (sp >= 0 || sb >= 0) ? -1 : HeaderActionAt(p);
    const int hdr = (sp >= 0 || sb >= 0 || hdrAct >= 0) ? -1 : HeaderAt(p);
    if (hdrAct != headerActionHover_ || hdr != headerHover_) {
        headerActionHover_ = hdrAct;
        headerHover_ = hdr;
        dirty = true;
    }
    bool del = false;
    const int card = (sp >= 0 || sb >= 0) ? -1 : ClipCardAt(p, del);
    if (card != clipCardHover_ || del != clipDeleteHover_) {
        clipCardHover_ = card;
        clipDeleteHover_ = del;
        dirty = true;
    }
    const bool emptyBtn = clipEmptyActionRect_ && InRect(*clipEmptyActionRect_, p);
    if (emptyBtn != clipEmptyBtnHover_) {
        clipEmptyBtnHover_ = emptyBtn;
        dirty = true;
    }
    bool rev = false;
    const int rec = (sp >= 0 || sb >= 0) ? -1 : RecentRowAt(p, rev);
    if (rec != recentRowHover_ || rev != recentRevealHover_) {
        recentRowHover_ = rec;
        recentRevealHover_ = rev;
        dirty = true;
    }
    if (dirty)
        surface_.Invalidate();
}

void Sidebar::OnMouseDown(POINT pt)
{
    if (!Visible())
        return;
    const float s = std::max(1.f, surface_.Scale());
    const D2D1_POINT_2F p{static_cast<float>(pt.x) / s, static_cast<float>(pt.y) / s};

    if (const int sp = SplitterAt(p); sp >= 0) {
        splitterDragging_ = sp;
        splitterDragStartY_ = p.y;
        splitterDragBaseLayout_ = layout_;
        splitterDragBaseCfg_ = config_;
        SetCapture(surface_.Hwnd());
        surface_.Invalidate();
        return;
    }
    if (const int sb = ScrollbarAt(p); sb >= 0) {
        float trackTop = 0, trackBottom = 0, thumbTop = 0, thumbH = 0;
        if (ScrollbarThumbRect(static_cast<size_t>(sb), trackTop, trackBottom, thumbTop, thumbH)) {
            scrollDraggingSec_ = sb;
            scrollHover_[static_cast<size_t>(sb)] = true;
            scrollDragOffset_ = (p.y >= thumbTop && p.y <= thumbTop + thumbH) ? (p.y - thumbTop) : (thumbH * 0.5f);
            SetCapture(surface_.Hwnd());
            DragScrollTo(static_cast<size_t>(sb), p.y);
        }
        return;
    }
    if (const int act = HeaderActionAt(p); act >= 0) {
        if (act == static_cast<int>(sidebar::Section::Clipboard) && clipboardWatcher_)
            clipboardWatcher_->Clear();
        return;
    }
    if (const int hdr = HeaderAt(p); hdr >= 0) {
        config_.collapsed[static_cast<size_t>(hdr)] = !config_.collapsed[static_cast<size_t>(hdr)];
        UpdateLayout();
        surface_.Invalidate();
        return;
    }
    if (clipEmptyActionRect_ && InRect(*clipEmptyActionRect_, p)) {
        LaunchRequest req;
        req.target = L"ms-settings:clipboard";
        req.verb = L"open";
        req.kind = LaunchTargetKind::Uri;
        req.privilege = LaunchPrivilege::ShellDefault;
        ShellLaunchAsync(std::move(req));
        Close(true);
        return;
    }
    bool del = false;
    if (const int card = ClipCardAt(p, del); card >= 0 && card < static_cast<int>(clipCards_.size())) {
        const clipboard::Item& item = clipSnap_.items[clipCards_[static_cast<size_t>(card)].itemIndex];
        if (!clipboardWatcher_)
            return;
        if (del) {
            clipboardWatcher_->Delete(item.id);
        } else {
            pasteTarget_ = previous_;
            clipboardWatcher_->Activate(item.id);
        }
        return;
    }
    bool rev = false;
    if (const int row = RecentRowAt(p, rev); row >= 0 && row < static_cast<int>(recentRows_.size())) {
        const RecentRow& rr = recentRows_[static_cast<size_t>(row)];
        if (rev) {
            QueueReveal(rr.path);
        } else {
            LaunchRequest req;
            req.target = rr.path;
            req.verb = L"open";
            req.kind = LaunchTargetKind::Document;
            ShellLaunchAsync(std::move(req));
        }
        Close(true);
    }
}

void Sidebar::OnMouseUp()
{
    bool changed = false;
    if (splitterDragging_ >= 0) {
        splitterDragging_ = -1;
        changed = true;
    }
    if (scrollDraggingSec_ >= 0) {
        NoteScrollActivity(static_cast<size_t>(scrollDraggingSec_));
        scrollDraggingSec_ = -1;
        changed = true;
    }
    if (changed) {
        if (GetCapture() == surface_.Hwnd())
            ReleaseCapture();
        surface_.Invalidate();
    }
}

void Sidebar::OnMouseWheel(POINT screenPt, short delta)
{
    const POINT content = surface_.ScreenToContent(screenPt);
    const float s = std::max(1.f, surface_.Scale());
    const D2D1_POINT_2F p{static_cast<float>(content.x) / s, static_cast<float>(content.y) / s};
    const int sec = SectionBodyAt(p);
    if (sec < 0)
        return;
    const size_t idx = static_cast<size_t>(sec);
    const float maxS = MaxScroll(idx);
    if (maxS <= 0.5f)
        return;
    scrollTarget_[idx] = std::clamp(scrollTarget_[idx] - static_cast<float>(delta) / 120.f * kScrollWheelStep, 0.f, maxS);
    NoteScrollActivity(idx);
    surface_.Invalidate();
}

bool Sidebar::OnSetCursor(LPARAM l)
{
    if (LOWORD(l) != HTCLIENT)
        return false;
    if (splitterDragging_ >= 0 || splitterHover_ >= 0) {
        SetCursor(LoadCursorW(nullptr, IDC_SIZENS));
        return true;
    }
    return false;
}

void Sidebar::OnOutsideMouseDown(POINT screen)
{
    if (!Visible() || scrollDraggingSec_ >= 0 || splitterDragging_ >= 0)
        return;
    const POINT p = surface_.ScreenToContent(screen);
    const float s = std::max(1.f, surface_.Scale());
    const float x = static_cast<float>(p.x) / s;
    const float y = static_cast<float>(p.y) / s;
    if (x >= panelLeft_ && x < panelLeft_ + w_ && y >= 0.f && y < h_)
        return;
    Close(true);
}

bool Sidebar::Message(UINT m, WPARAM w, LPARAM l, LRESULT& result)
{
    const POINT pt{GET_X_LPARAM(l), GET_Y_LPARAM(l)};
    switch (m) {
    case WM_TIMER: return OnTimer(w);
    case kOutsideClickMsg:
        OnOutsideMouseDown(pt);
        result = 0;
        return true;
    case kClipboardReadyMsg:
        OnClipboardSnapshot(TakePosted<clipboard::Snapshot>(l));
        result = 0;
        return true;
    case kClipboardPasteMsg:
        Close(false);
        if (w != 0 && pasteTarget_)
            SetTimer(surface_.Hwnd(), kPasteSendTimer, 50, nullptr);
        result = 0;
        return true;
    case kRecentReadyMsg:
        OnRecentSnapshot(TakePosted<std::vector<recent::Entry>>(l));
        result = 0;
        return true;
    case kIconReadyMsg:
        OnIconsReady();
        result = 0;
        return true;
    case WM_ACTIVATE:
        if (LOWORD(w) == WA_INACTIVE && mode_ == RevealMode::Shortcut && scrollDraggingSec_ < 0 && splitterDragging_ < 0)
            Close(true);
        return false;
    case WM_SETCURSOR:
        if (OnSetCursor(l)) {
            result = TRUE;
            return true;
        }
        return false;
    case WM_MOUSEMOVE: OnMouseMove(pt); return true;
    case WM_MOUSELEAVE:
        tracking_ = false;
        if (scrollDraggingSec_ < 0 && splitterDragging_ < 0) {
            ClearHover();
            surface_.Invalidate();
        }
        return true;
    case WM_LBUTTONDOWN:
        OnMouseDown(pt);
        result = 0;
        return true;
    case WM_LBUTTONUP:
    case WM_CAPTURECHANGED:
        OnMouseUp();
        result = 0;
        return true;
    case WM_MOUSEWHEEL:
        OnMouseWheel(pt, GET_WHEEL_DELTA_WPARAM(w));
        result = 0;
        return true;
    case WM_KEYDOWN:
    case WM_SYSKEYDOWN:
        if (w == VK_ESCAPE) {
            Close(true);
            result = 0;
            return true;
        }
        return false;
    default: return false;
    }
}

} // namespace atrium
