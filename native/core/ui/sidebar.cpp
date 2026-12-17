// Sidebar window lifecycle, layout measurement, edge summon/dismiss and background workers.
#include "ui/sidebar.h"

#include "clock.h"
#include "localization.h"
#include "log.h"
#include "posted.h"
#include "shell/keyboard_hook.h"
#include "shell/shell_icon.h"
#include "shell/shell_launch.h"
#include "shell/shell_taskbar.h"

#include <shlobj.h>

#include <algorithm>
#include <cmath>
#include <utility>

namespace atrium {

namespace {

void RevealInFolder(const std::wstring& path)
{
    PIDLIST_ABSOLUTE item = nullptr;
    if (SUCCEEDED(SHParseDisplayName(path.c_str(), nullptr, &item, 0, nullptr)) && item) {
        SHOpenFolderAndSelectItems(item, 0, nullptr, 0);
        CoTaskMemFree(item);
    }
}

std::wstring FolderLeafName(const std::wstring& folder)
{
    if (folder.empty())
        return {};
    std::wstring trimmed = folder;
    while (trimmed.size() > 3 && (trimmed.back() == L'\\' || trimmed.back() == L'/'))
        trimmed.pop_back();
    const size_t slash = trimmed.find_last_of(L"\\/");
    if (slash == std::wstring::npos || slash + 1 >= trimmed.size())
        return trimmed;
    return trimmed.substr(slash + 1);
}

std::wstring ClipMetaText(const clipboard::Item& item, const std::wstring& timeText)
{
    if (item.kind == clipboard::ItemKind::Image)
        return TrFormat(L"%s · %s", Tr(L"Image"), timeText.c_str());
    if (item.kind == clipboard::ItemKind::Files) {
        if (item.files.size() > 1)
            return TrFormat(L"%s · %d", Tr(L"Files"), static_cast<int>(item.files.size()));
        return TrFormat(L"%s · %s", Tr(L"File"), timeText.c_str());
    }
    return TrFormat(L"%s · %s", Tr(L"Text"), timeText.c_str());
}

} // namespace

Sidebar::Sidebar(HINSTANCE instance) : surface_(instance, L"Atrium Sidebar", true)
{
    surface_.SetMaterial(MaterialSurface::Global);
    surface_.paint = [this](Canvas& c) { Paint(c); };
    surface_.message = [this](UINT m, WPARAM w, LPARAM l, LRESULT& r) { return Message(m, w, l, r); };
    surface_.onDismiss = [this] { Close(); };
    workerThread_ = std::thread([this, ui = surface_.Hwnd()] { ShellWorker(ui); });
}

Sidebar::~Sidebar()
{
    KillTimer(surface_.Hwnd(), kEdgePollTimer);
    KillTimer(surface_.Hwnd(), kLeaveCheckTimer);
    KillTimer(surface_.Hwnd(), kScrollFadeTimer);
    KillTimer(surface_.Hwnd(), kPasteSendTimer);
    if (mouseWatcherToken_ > 0)
        KeyboardHook::Instance().RemoveMouseDownWatcher(std::exchange(mouseWatcherToken_, 0));
    clipboardWatcher_.reset();
    {
        std::lock_guard lock(workerMu_);
        workerStop_ = true;
        iconJobs_.clear();
        iconResults_.clear();
        revealJobs_.clear();
    }
    workerCv_.notify_all();
    if (workerThread_.joinable())
        workerThread_.join();
}

void Sidebar::Configure(bool enabled, bool onLeft, bool showClipboard, bool showRecent, bool showShelf, bool remoteVisible, float radius)
{
    const bool sideChanged = onLeft_ != onLeft;
    const bool enabledChanged = enabled_ != enabled;
    enabled_ = enabled;
    onLeft_ = onLeft;
    remoteVisible_ = remoteVisible;
    radius_ = radius > 0.f ? std::min(radius, sidebar::kRadius) : sidebar::kRadius;
    config_.enabled = {showClipboard, showRecent, showShelf};
    if (!showClipboard && !showRecent && !showShelf)
        config_.enabled[0] = true;

    if (!enabled_) {
        KillTimer(surface_.Hwnd(), kEdgePollTimer);
        edgeDwell_.Reset();
        edgeMonitor_ = nullptr;
        edgeCooldown_ = false;
        clipboardWatcher_.reset();
        Close(false);
        return;
    }

    if (!clipboardWatcher_) {
        clipboardWatcher_ = std::make_unique<clipboard::Watcher>(surface_.Hwnd(), kClipboardReadyMsg, kClipboardPasteMsg);
        clipboardWatcher_->RequestRefresh(std::max(1.f, surface_.Scale()));
    }
    if (enabledChanged || sideChanged) {
        edgeDwell_.Reset();
        edgeMonitor_ = nullptr;
        SetTimer(surface_.Hwnd(), kEdgePollTimer, 60, nullptr);
    }
    if (surface_.Visible()) {
        if (sideChanged) {
            Close(false);
            return;
        }
        UpdateLayout();
        surface_.Invalidate();
    }
}

void Sidebar::Open(RECT work, HWND previous, RevealMode mode)
{
    if (!enabled_)
        return;
    KillTimer(surface_.Hwnd(), kPasteSendTimer);
    if (previous && previous != surface_.Hwnd())
        previous_ = previous;
    mode_ = mode;
    retracting_ = false;
    leaveSinceMs_ = 0;
    ClearHover();
    scrollDraggingSec_ = -1;
    splitterDragging_ = -1;

    const float s = PopupScale(work);
    const float workHDip = static_cast<float>(work.bottom - work.top) / s;
    w_ = sidebar::kWidth;
    h_ = std::max(280.f, workHDip - 2.f * sidebar::kEdgeMargin);
    winW_ = w_ + sidebar::kEdgeMargin;
    panelLeft_ = onLeft_ ? sidebar::kEdgeMargin : 0.f;
    iconPx_ = std::max(16, static_cast<int>(std::lround(design::kIconXlBox * s)));

    const LONG topPx = work.top + std::lround(sidebar::kEdgeMargin * s);
    const LONG bottomPx = topPx + std::lround(h_ * s);
    const LONG winWPx = std::lround(winW_ * s);
    const RECT rect = onLeft_ ? RECT{work.left, topPx, work.left + winWPx, bottomPx} : RECT{work.right - winWPx, topPx, work.right, bottomPx};

    animStart_ = surface_.Visible() ? animValue_ : 0.f;
    animStartMs_ = ClockMs();
    lastPaint_ = animStartMs_;

    surface_.SetRadius(radius_);
    UpdateLayout();
    const float slideX = (onLeft_ ? -1.f : 1.f) * kSlideDip * (1.f - animStart_);
    PublishGlass(slideX, animStart_, true);

    const POINT anchor = onLeft_ ? POINT{rect.left, (rect.top + rect.bottom) / 2} : POINT{rect.right, (rect.top + rect.bottom) / 2};
    const bool activate = mode == RevealMode::Shortcut;
    surface_.Show(rect, activate, anchor, false);
    if (activate) {
        if (const HWND fg = GetForegroundWindow(); fg != surface_.Hwnd()) {
            ForegroundAttach attach(fg);
            SetForegroundWindow(surface_.Hwnd());
            SetFocus(surface_.Hwnd());
        }
    }

    if (mouseWatcherToken_ <= 0)
        mouseWatcherToken_ = KeyboardHook::Instance().AddMouseDownWatcher(surface_.Hwnd(), kOutsideClickMsg);

    if (mode == RevealMode::Edge)
        SetTimer(surface_.Hwnd(), kLeaveCheckTimer, 80, nullptr);
    else
        KillTimer(surface_.Hwnd(), kLeaveCheckTimer);

    if (clipboardWatcher_ && config_.enabled[static_cast<size_t>(sidebar::Section::Clipboard)])
        clipboardWatcher_->RequestRefresh(s);
    if (config_.enabled[static_cast<size_t>(sidebar::Section::Recent)])
        RequestRecentRefresh();
    RefreshMetaTimes();
    surface_.Invalidate();
}

void Sidebar::Toggle(RECT work, HWND previous)
{
    if (Visible())
        Close(true);
    else
        Open(work, previous, RevealMode::Shortcut);
}

void Sidebar::Close(bool animate)
{
    if (!surface_.Visible())
        return;
    if (scrollDraggingSec_ >= 0 || splitterDragging_ >= 0) {
        scrollDraggingSec_ = -1;
        splitterDragging_ = -1;
        if (GetCapture() == surface_.Hwnd())
            ReleaseCapture();
    }
    KillTimer(surface_.Hwnd(), kLeaveCheckTimer);
    if (!animate) {
        FinishClose();
        return;
    }
    if (retracting_)
        return;
    retracting_ = true;
    animStart_ = animValue_;
    animStartMs_ = ClockMs();
    edgeCooldown_ = true;
    surface_.Invalidate();
}

void Sidebar::FinishClose()
{
    retracting_ = false;
    animValue_ = 0.f;
    leaveSinceMs_ = 0;
    KillTimer(surface_.Hwnd(), kLeaveCheckTimer);
    KillTimer(surface_.Hwnd(), kScrollFadeTimer);
    if (mouseWatcherToken_ > 0)
        KeyboardHook::Instance().RemoveMouseDownWatcher(std::exchange(mouseWatcherToken_, 0));
    ClearHover();
    surface_.Hide(false);
    edgeCooldown_ = true;
}

void Sidebar::PublishGlass(float slideX, float alpha, bool animating)
{
    const D2D1_RECT_F glass = D2D1::RectF(panelLeft_ + slideX, 0.f, panelLeft_ + slideX + w_, h_);
    ShapeDip shape{glass, radius_, std::clamp(1.f - alpha, 0.f, 1.f)};
    surface_.SetShapes({shape}, animating);
    surface_.SetRegion(glass);
}

void Sidebar::UpdateLayout()
{
    layout_ = sidebar::ComputeLayout(config_, panelLeft_ + sidebar::kPad, sidebar::kPad, sidebar::kContentWidth, std::max(0.f, h_ - 2.f * sidebar::kPad));
    for (size_t i = 0; i < sidebar::kSectionCount; ++i) {
        const float maxS = MaxScroll(i);
        scrollTarget_[i] = std::clamp(scrollTarget_[i], 0.f, maxS);
        scroll_[i] = std::clamp(scroll_[i], 0.f, maxS);
    }
}

void Sidebar::RebuildClipboardMetrics()
{
    clipCards_.clear();
    clipContentH_ = 0.f;
    if (clipSnap_.status != clipboard::Status::Ok || clipSnap_.items.empty())
        return;

    Canvas metrics(surface_, nullptr, std::max(1.f, surface_.Scale()));
    const int64_t nowFt = sidebar::NowFileTime();
    const sidebar::LocalDateTime nowLocal = sidebar::FileTimeToLocal(nowFt);
    const float innerW = sidebar::kContentWidth - 2.f * sidebar::kCardPad;
    const float maxTextH = 3.f * design::kTypeBodyLine;
    float y = 0.f;

    clipCards_.reserve(clipSnap_.items.size());
    for (size_t i = 0; i < clipSnap_.items.size(); ++i) {
        const clipboard::Item& item = clipSnap_.items[i];
        ClipCard card;
        card.itemIndex = i;
        card.y = y;

        const sidebar::LocalDateTime itemLocal = sidebar::FileTimeToLocal(item.timestampFileTime);
        const std::wstring timeStr = sidebar::FormatRelativeTime(item.timestampFileTime, nowFt, itemLocal, nowLocal);
        card.metaText = ClipMetaText(item, timeStr);

        if (item.kind == clipboard::ItemKind::Image) {
            if (!item.image.Empty()) {
                const float scale = std::max(1.f, surface_.Scale());
                float iw = static_cast<float>(item.image.width) / scale;
                float ih = static_cast<float>(item.image.height) / scale;
                if (iw > innerW && iw > 0.f) {
                    ih *= innerW / iw;
                    iw = innerW;
                }
                if (ih > sidebar::kImageMaxH && ih > 0.f) {
                    iw *= sidebar::kImageMaxH / ih;
                    ih = sidebar::kImageMaxH;
                }
                card.imgW = std::max(1.f, iw);
                card.imgH = std::max(24.f, ih);
                card.contentH = card.imgH;
            } else {
                card.contentH = 48.f;
            }
        } else if (item.kind == clipboard::ItemKind::Files) {
            if (!item.files.empty()) {
                auto [name, folder] = recent::SplitFileNameAndFolder(item.files.front());
                card.fileTitle = std::move(name);
                card.fileFolder = FolderLeafName(folder);
            }
            card.contentH = design::kIconXlBox + 4.f;
        } else {
            const D2D1_SIZE_F sz = metrics.TextSize(item.text, design::kTypeBody, innerW);
            card.contentH = std::clamp(std::ceil(sz.height), design::kTypeBodyLine, maxTextH);
        }

        card.h = sidebar::kCardPad + card.contentH + design::kSpaceS + design::kTypeFootnoteLine + sidebar::kCardPad;
        y += card.h + sidebar::kCardGap;
        clipCards_.push_back(std::move(card));
    }
    if (y >= sidebar::kCardGap)
        y -= sidebar::kCardGap;
    clipContentH_ = y;
}

void Sidebar::RebuildRecentRows()
{
    recentRows_.clear();
    recentContentH_ = 0.f;
    if (recentEntries_.empty())
        return;

    const int64_t nowFt = sidebar::NowFileTime();
    const sidebar::LocalDateTime nowLocal = sidebar::FileTimeToLocal(nowFt);
    std::optional<sidebar::RecentGroup> lastGroup;
    float y = 0.f;

    recentRows_.reserve(recentEntries_.size() + 4);
    for (const recent::Entry& e : recentEntries_) {
        const sidebar::LocalDateTime local = sidebar::FileTimeToLocal(e.modifiedFileTime);
        const sidebar::RecentGroup group = sidebar::ClassifyRecentGroup(local, nowLocal);
        if (!lastGroup || *lastGroup != group) {
            lastGroup = group;
            recentRows_.push_back({true, sidebar::RecentGroupLabel(group), {}, {}, y, sidebar::kRecentGroupH});
            y += sidebar::kRecentGroupH;
        }
        const std::wstring timeStr = sidebar::FormatRelativeTime(e.modifiedFileTime, nowFt, local, nowLocal);
        const std::wstring folderName = FolderLeafName(e.folder);
        const std::wstring sub = folderName.empty() ? timeStr : TrFormat(L"%s · %s", folderName.c_str(), timeStr.c_str());
        recentRows_.push_back({false, e.name, sub, e.path, y, sidebar::kRecentRowH});
        y += sidebar::kRecentRowH;
    }
    recentContentH_ = y;
}

void Sidebar::RefreshMetaTimes()
{
    if (!clipSnap_.items.empty())
        RebuildClipboardMetrics();
    if (!recentEntries_.empty())
        RebuildRecentRows();
    UpdateLayout();
}

void Sidebar::PollEdgeSummon()
{
    if (!enabled_ || surface_.Visible() || retracting_) {
        edgeDwell_.Reset();
        return;
    }
    POINT pt{};
    if (!GetCursorPos(&pt))
        return;
    const HMONITOR mon = MonitorFromPoint(pt, MONITOR_DEFAULTTONULL);
    if (!mon) {
        edgeDwell_.Reset();
        edgeCooldown_ = false;
        return;
    }
    MONITORINFO mi{sizeof(mi)};
    if (!GetMonitorInfoW(mon, &mi))
        return;

    const BarEdge edge = onLeft_ ? BarEdge::Left : BarEdge::Right;
    const float scale = PopupScale(mi.rcWork);
    const int stripPx = EdgeSummonThicknessPx(remoteVisible_, scale);
    if (!InEdgeSummonZone(edge, pt, mi.rcMonitor, stripPx)) {
        edgeDwell_.Reset();
        edgeMonitor_ = nullptr;
        edgeCooldown_ = false;
        return;
    }
    if (edgeCooldown_)
        return;

    // Outer display edge only: ignore edges bordering another connected monitor.
    const POINT outerProbe = onLeft_ ? POINT{mi.rcMonitor.left - 1, pt.y} : POINT{mi.rcMonitor.right, pt.y};
    if (MonitorFromPoint(outerProbe, MONITOR_DEFAULTTONULL) != nullptr) {
        edgeDwell_.Reset();
        return;
    }

    bool requireDwell = false;
    if (!AllowsMouseEdgeSummon(mon, &requireDwell)) {
        edgeDwell_.Reset();
        return;
    }

    const ULONGLONG now = GetTickCount64();
    if (edgeMonitor_ != mon) {
        edgeMonitor_ = mon;
        edgeDwell_.Reset();
    }
    const ULONGLONG dwellMs = requireDwell ? std::max<ULONGLONG>(kEdgeSummonMs, kFullscreenEdgeDwellMs) : kEdgeSummonMs;
    if (EdgeDwellSatisfied(EdgeSummonVerdict::Dwell, edgeDwell_, now, dwellMs)) {
        edgeDwell_.Reset();
        if (onEdgeSummon)
            onEdgeSummon(mi.rcWork);
        else
            Open(mi.rcWork, GetForegroundWindow(), RevealMode::Edge);
    }
}

void Sidebar::PollEdgeLeave()
{
    if (mode_ != RevealMode::Edge || !Visible()) {
        KillTimer(surface_.Hwnd(), kLeaveCheckTimer);
        return;
    }
    if (scrollDraggingSec_ >= 0 || splitterDragging_ >= 0) {
        leaveSinceMs_ = 0;
        return;
    }
    POINT pt{};
    if (!GetCursorPos(&pt))
        return;
    const RECT r = surface_.Rect();
    const bool inside = PtInRect(&r, pt) != FALSE;
    if (inside) {
        leaveSinceMs_ = 0;
        return;
    }
    const ULONGLONG now = GetTickCount64();
    if (leaveSinceMs_ == 0) {
        leaveSinceMs_ = now;
        return;
    }
    if (now - leaveSinceMs_ >= kEdgeDismissMs)
        Close(true);
}

void Sidebar::SendPasteKeystroke()
{
    if (pasteTarget_ && IsWindow(pasteTarget_)) {
        if (const HWND fg = GetForegroundWindow(); fg != pasteTarget_) {
            ForegroundAttach attach(fg);
            SetForegroundWindow(pasteTarget_);
        }
    }
    INPUT in[4]{};
    in[0].type = INPUT_KEYBOARD;
    in[0].ki.wVk = VK_CONTROL;
    in[0].ki.dwExtraInfo = kAtriumSyntheticKey;
    in[1].type = INPUT_KEYBOARD;
    in[1].ki.wVk = 'V';
    in[1].ki.dwExtraInfo = kAtriumSyntheticKey;
    in[2].type = INPUT_KEYBOARD;
    in[2].ki.wVk = 'V';
    in[2].ki.dwFlags = KEYEVENTF_KEYUP;
    in[2].ki.dwExtraInfo = kAtriumSyntheticKey;
    in[3].type = INPUT_KEYBOARD;
    in[3].ki.wVk = VK_CONTROL;
    in[3].ki.dwFlags = KEYEVENTF_KEYUP;
    in[3].ki.dwExtraInfo = kAtriumSyntheticKey;
    SendInput(4, in, sizeof(INPUT));
    pasteTarget_ = nullptr;
}

float Sidebar::MaxScroll(size_t secIdx) const
{
    if (secIdx >= sidebar::kSectionCount)
        return 0.f;
    const auto& sr = layout_.sections[secIdx];
    if (!sr.visible || sr.collapsed)
        return 0.f;
    const float viewH = std::max(0.f, sr.body.bottom - sr.body.top);
    const float contentH = secIdx == static_cast<size_t>(sidebar::Section::Clipboard) ? clipContentH_ :
                           secIdx == static_cast<size_t>(sidebar::Section::Recent)    ? recentContentH_ :
                                                                                        0.f;
    return std::max(0.f, contentH - viewH);
}

bool Sidebar::ScrollbarThumbRect(size_t secIdx, float& trackTop, float& trackBottom, float& thumbTop, float& thumbH) const
{
    const float maxS = MaxScroll(secIdx);
    if (maxS <= 1.f)
        return false;
    const D2D1_RECT_F& body = layout_.sections[secIdx].body;
    trackTop = body.top + kScrollTrackPad;
    trackBottom = body.bottom - kScrollTrackPad;
    const float trackH = trackBottom - trackTop;
    if (trackH < kScrollMinThumb)
        return false;
    const float viewH = std::max(1.f, body.bottom - body.top);
    const float contentH = viewH + maxS;
    thumbH = std::clamp(trackH * (viewH / contentH), kScrollMinThumb, trackH);
    const float frac = std::clamp(scroll_[secIdx] / maxS, 0.f, 1.f);
    thumbTop = trackTop + (trackH - thumbH) * frac;
    return true;
}

void Sidebar::NoteScrollActivity(size_t secIdx, double durationMs)
{
    if (secIdx >= sidebar::kSectionCount)
        return;
    const double now = ClockMs();
    scrollActiveUntil_[secIdx] = std::max(scrollActiveUntil_[secIdx], now + durationMs);
    const UINT delay = static_cast<UINT>(std::max(100.0, scrollActiveUntil_[secIdx] - now)) + 20u;
    SetTimer(surface_.Hwnd(), kScrollFadeTimer, delay, nullptr);
}

void Sidebar::DragScrollTo(size_t secIdx, float dipY)
{
    float trackTop = 0, trackBottom = 0, thumbTop = 0, thumbH = 0;
    if (!ScrollbarThumbRect(secIdx, trackTop, trackBottom, thumbTop, thumbH))
        return;
    const float travel = (trackBottom - trackTop) - thumbH;
    if (travel <= 0.5f)
        return;
    const float nextTop = std::clamp(dipY - scrollDragOffset_, trackTop, trackBottom - thumbH);
    scroll_[secIdx] = scrollTarget_[secIdx] = (nextTop - trackTop) / travel * MaxScroll(secIdx);
    surface_.Invalidate();
}

void Sidebar::RequestRecentRefresh()
{
    {
        std::lock_guard lock(workerMu_);
        recentRequested_ = true;
    }
    workerCv_.notify_one();
}

void Sidebar::WantIcon(const std::wstring& path)
{
    const int px = std::max(16, iconPx_);
    if (const auto it = fileIcons_.find(path); it != fileIcons_.end() && it->second.px == px)
        return;
    if (fileIcons_.size() >= 300) {
        for (const auto& [oldPath, entry] : fileIcons_)
            surface_.ForgetImage(L"sbf|" + oldPath + L"|" + std::to_wstring(entry.px));
        fileIcons_.clear();
    }
    fileIcons_[path] = {{}, px};
    {
        std::lock_guard lock(workerMu_);
        iconJobs_.push_back({path, px});
    }
    workerCv_.notify_one();
}

void Sidebar::QueueReveal(std::wstring path)
{
    if (path.empty())
        return;
    {
        std::lock_guard lock(workerMu_);
        if (workerStop_)
            return;
        revealJobs_.push_back(std::move(path));
    }
    workerCv_.notify_one();
}

void Sidebar::OnIconsReady()
{
    std::deque<IconRead> ready;
    {
        std::lock_guard lock(workerMu_);
        ready.swap(iconResults_);
    }
    bool updated = false;
    for (IconRead& read : ready) {
        if (read.image.Empty())
            continue;
        if (const auto it = fileIcons_.find(read.path); it != fileIcons_.end() && it->second.px == read.px) {
            it->second.image = std::move(read.image);
            updated = true;
        }
    }
    if (updated && surface_.Visible())
        surface_.Invalidate();
}

void Sidebar::OnClipboardSnapshot(std::unique_ptr<clipboard::Snapshot> snap)
{
    if (!snap)
        return;
    for (const clipboard::Item& old : clipSnap_.items)
        if (old.kind == clipboard::ItemKind::Image)
            surface_.ForgetImage(L"sbc|" + old.id);
    clipSnap_ = std::move(*snap);
    RebuildClipboardMetrics();
    UpdateLayout();
    if (surface_.Visible())
        surface_.Invalidate();
}

void Sidebar::OnRecentSnapshot(std::unique_ptr<std::vector<recent::Entry>> entries)
{
    if (!entries)
        return;
    recentEntries_ = std::move(*entries);
    RebuildRecentRows();
    UpdateLayout();
    if (surface_.Visible())
        surface_.Invalidate();
}

void Sidebar::ShellWorker(HWND ui)
{
    const HRESULT com = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    for (;;) {
        bool doRecent = false;
        std::wstring revealPath;
        IconJob job;
        bool hasReveal = false;
        bool hasIcon = false;
        {
            std::unique_lock lock(workerMu_);
            workerCv_.wait(lock, [this] { return workerStop_ || recentRequested_ || !revealJobs_.empty() || !iconJobs_.empty(); });
            if (workerStop_)
                break;
            if (!revealJobs_.empty()) {
                revealPath = std::move(revealJobs_.front());
                revealJobs_.pop_front();
                hasReveal = true;
            } else if (recentRequested_) {
                recentRequested_ = false;
                doRecent = true;
            } else if (!iconJobs_.empty()) {
                job = std::move(iconJobs_.front());
                iconJobs_.pop_front();
                hasIcon = true;
            }
        }
        if (hasReveal) {
            RevealInFolder(revealPath);
        } else if (doRecent) {
            auto list = std::make_unique<std::vector<recent::Entry>>(recent::LoadRecentFiles(200));
            PostOwned(ui, kRecentReadyMsg, 0, std::move(list));
        } else if (hasIcon) {
            IconRead read{std::move(job.path), job.px, {}};
            LoadShellImage(read.path, std::max(16, read.px), read.image);
            bool postWake = false;
            {
                std::lock_guard lock(workerMu_);
                if (workerStop_)
                    break;
                postWake = iconResults_.empty();
                iconResults_.push_back(std::move(read));
            }
            if (postWake)
                PostMessageW(ui, kIconReadyMsg, 0, 0);
        }
    }
    if (SUCCEEDED(com))
        CoUninitialize();
}

} // namespace atrium
