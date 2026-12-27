// Bar layout: monitor/DPI/edge resolution, geometry and overflow fitting,
// scene/hit-target building with icon caching, and window/AppBar placement.
#include "bar.h"
#include "bar_right_ink.h"
#include "bar_right_layout.h"
#include "bar_tray_tasks.h"

#include "clock.h"
#include "render/ui_font.h"
#include "shell/shell_taskbar.h"
#include "shell/taskbar_icon_fit.h"
#include "shell/tray_model.h"
#include "shell/tray_pin_identity.h"

#include <shellscalingapi.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cwctype>
#include <iterator>
#include <map>
#include <string>
#include <utility>
#include <vector>

namespace atrium {

namespace {

std::vector<int> BuildDragOrder(int n, bool& dragging, std::wstring& dragKey, int& dragInsert, const std::vector<TaskItem>& items, int& dragIndex)
{
    std::vector<int> order(size_t(std::max(n, 0)));
    for (int i = 0; i < n; ++i)
        order[size_t(i)] = i;
    dragIndex = -1;
    if (!dragging)
        return order;
    for (int i = 0; i < n; ++i)
        if (items[size_t(i)].key == dragKey)
            dragIndex = i;
    if (dragIndex < 0) {
        dragging = false; // the app went away mid-drag
        dragKey.clear();
        return order;
    }
    dragInsert = std::clamp(dragInsert, 0, n - 1);
    order.erase(order.begin() + dragIndex);
    order.insert(order.begin() + dragInsert, dragIndex);
    return order;
}

// Widest rendering of a clock string: every digit replaced by the widest digit.
std::wstring WidestDigits(std::wstring s)
{
    for (auto& c : s)
        if (iswdigit(c))
            c = L'8';
    return s;
}

int StretchForMagnify(float mag, int plate, int gap) { return mag > 1.001f ? int(std::ceil((mag - 1) * float(plate + gap) * 2.3f)) : 0; }

int MeasureClockBlockWidth(IDWriteFactory3* dwrite, BarEdge edge, int padding, float timePx, float datePx, bool showSeconds,
                           void (*clockStrings)(std::wstring&, std::wstring&, bool))
{
    float span = timePx * 1.22f + datePx * 1.25f;
    if (!Vertical(edge)) {
        std::wstring time, date;
        clockStrings(time, date, showSeconds);
        span = std::max(MeasureUiText(dwrite, WidestDigits(time), timePx, DWRITE_FONT_WEIGHT_SEMI_BOLD),
                        MeasureUiText(dwrite, WidestDigits(date), datePx, DWRITE_FONT_WEIGHT_NORMAL));
    }
    return dockink::SlotForInk(span, padding);
}

} // namespace

struct Bar::RelayoutTarget {
    HMONITOR mon = nullptr;
    MONITORINFO mi{sizeof(mi)};
    float scale = 1.f;
    BarEdge edge = BarEdge::Bottom;
    bool primary = false;
    bool edgeChanged = false;
    bool monitorChanged = false;
};

struct Bar::LayoutMetrics {
    bool showClock = false;
    bool showTray = false;
    int trayW = 0, trayPinW = 0, shownTrayPins = 0;
    std::vector<TrayTaskState> trayTasks;
    bool showIme = false;
    bool showStatus = false;
    bool showNotifications = false;
    bool showDesktop = false;
    bool showMusic = false;
    bool showStacks = false;
    int rightCount = 0;
    int rightGap = 0;
    float statusPitch = 0;
    BarEdge edge = BarEdge::Bottom;
    int notifyW = 0, imeW = 0, musicW = 0, stacksW = 0; // right entries' slots (DESIGN.md §12)
    int sepGap = 0;

    int inset = 0;
    int barH = 0;
    int icon = 0;
    int plate = 0;
    int gap = 0;
    int pad = 0;
    int v = 0;
    int pitch = 0;
    int radius = 0;
    int statusW = 0;
    int deskW = 0;
    int clockW = 0;
    float timePx = 0;
    float datePx = 0;
    float mag = 1.f;
    float range = 0;

    int shownApps = 0;
    bool overflow = false;

    int barW = 0;
    int insetX = 0;
    int insetTop = 0;
    int rise = 0;
    int winW = 0;
    int winH = 0;
    int reserve = 0;
    RECT win{};
};

HMONITOR Bar::ResolveRelayoutMonitor(MONITORINFO& mi)
{
    const std::wstring& id = !displayOverride_.empty()              ? displayOverride_ :
                             settings_.dockDisplayMode == L"fixed"  ? settings_.dockDisplay :
                             settings_.dockDisplayMode == L"follow" ? activeDisplay_ :
                                                                      std::wstring();
    auto valid = [&](HMONITOR m) {
        mi = {sizeof(mi)};
        return m && GetMonitorInfoW(m, &mi) && !IsRectEmpty(&mi.rcMonitor);
    };
    if (HMONITOR mon = ResolveDisplay(displays_, id); valid(mon))
        return mon;
    ReadDisplays();
    if (HMONITOR mon = ResolveDisplay(displays_, id); valid(mon))
        return mon;
    HMONITOR mon = MonitorFromPoint(POINT{0, 0}, MONITOR_DEFAULTTOPRIMARY);
    return valid(mon) ? mon : nullptr;
}

bool Bar::ResolveLayoutTarget(RelayoutTarget& out)
{
    out.mi = {sizeof(out.mi)};
    out.mon = ResolveRelayoutMonitor(out.mi);
    if (!out.mon)
        return false;
    out.primary = (out.mi.dwFlags & MONITORINFOF_PRIMARY) != 0;
    const auto shownOn = std::ranges::find(displays_, out.mon, &DisplayInfo::monitor);
    view_ = DisplayViewFor(settings_, shownOn != displays_.end() ? shownOn->id : std::wstring_view{}, out.primary);
    filterTasks_ = FilterTasksOnDisplay(view_.apps, out.primary);
    items_ = TaskItemsForDisplay(allItems_, view_.apps, out.primary, out.mon, GetAncestor(GetForegroundWindow(), GA_ROOTOWNER),
                                 [](HWND window) { return MonitorFromWindow(window, MONITOR_DEFAULTTONEAREST); });
    UINT dpiX = 96, dpiY = 96;
    GetDpiForMonitor(out.mon, MDT_EFFECTIVE_DPI, &dpiX, &dpiY);
    out.scale = float(dpiX) / 96.f;
    out.edge = view_.edge;
    out.edgeChanged = hmonitor_ && out.edge != edge_;
    out.monitorChanged = hmonitor_ && (hmonitor_ != out.mon || !EqualRect(&monitor_, &out.mi.rcMonitor) || scale_ != out.scale || out.edgeChanged);
    if (out.edgeChanged) {
        if (dragging_) {
            dragging_ = false;
            dragKey_.clear();
        }
        HideTooltip();
        near_.Reset();
        nearX_ = -1;
        nearRise_ = nearMagnify_ = false;
        scene_.hoverKey.clear();
        scene_.pressedKey.clear();
        scene_.pointerX = scene_.pointerY = -1;
        scene_.rippleMs = 0;
        pressed_.clear();
        pressedLeft_ = tracking_ = regionExtended_ = false;
    }
    edge_ = out.edge;
    return true;
}

// DESIGN.md §12: bottom slots touch and hold their ink with equal inset on both sides.
void Bar::ComputeRightWidths(LayoutMetrics& m, BarEdge edge, float scale, int plate, int gap) const
{
    const Settings& st = settings_;
    const int icon = m.icon;
    const bool bottom = edge == BarEdge::Bottom;
    const int padding = bottom ? Px(st.statusSpacing, scale) : plate - icon;
    auto slot = [&](float ink) { return bottom ? dockink::SlotForInk(ink, padding) : int(std::lround(ink)) + padding; };
    m.rightGap = bottom ? 0 : gap;
    m.statusPitch = bottom ? dockink::CompactStatusPitch(float(plate), padding) : float(plate + gap);
    m.trayW = m.showTray ? (bottom ? slot(dockink::TrayChevronInk(float(icon))) : plate) : 0;
    m.trayPinW = m.showTray && bottom ? slot(float(Px(20, scale))) : 0;
    m.notifyW = m.showNotifications ? slot(dockink::BellInk(float(icon))) : 0;
    m.imeW = m.showIme ? slot(dockink::ImeInk(float(icon))) : 0;
    m.musicW = m.showMusic ? slot(dockink::MusicInk(float(icon))) : 0;
    m.stacksW = m.showStacks ? slot(dockink::StacksInk(float(icon))) : 0;
    m.statusW = m.showStatus ? slot(dockink::StatusInk(st.statusStyle, status_.connected, status_.wifi, status_.audio, status_.battery, float(icon),
                                                       float(plate), m.statusPitch)) :
                               0;
    m.deskW = m.showDesktop ? std::max(Px(10, scale), int(std::lround(icon * 0.45))) : 0;
    m.rightCount = int(m.showStacks) + int(m.showIme) + int(m.showStatus) + int(m.showMusic) + int(m.showNotifications) + int(m.showTray) + int(m.clockW != 0) +
                   int(m.showDesktop);
}

void Bar::FitAppStrip(LayoutMetrics& m, float scale, int screenW, int maxW, int total, int pinLimit) const
{
    const Settings& st = settings_;
    int n = total;
    bool more = false;
    auto padFor = [&](int p) { return (m.barH - p) / 2 + Px(4, scale); }; // ends: plate gap plus a little air
    auto contentWidth = [&](int count, int p, int g, bool overflow) {
        const int slots = count + (overflow ? 1 : 0);
        const int leftCount = int(st.showStart) + int(st.LaunchpadOnTaskbar()) + int(st.SpotlightOnTaskbar());
        // The start entries and the apps are one group at one pitch (DESIGN.md §12): no extra gap after Start.
        const int plates = leftCount + slots;
        int w = 2 * padFor(p) + (plates > 0 ? plates * p + (plates - 1) * g : 0);
        if (m.rightCount) {
            LayoutMetrics right = m;
            ComputeRightWidths(right, m.edge, scale, p, g);
            w += right.trayW + right.notifyW + right.imeW + right.musicW + right.stacksW + right.statusW + right.clockW + right.deskW +
                 (m.rightCount - 1) * right.rightGap + 2 * m.sepGap;
        }
        return std::max(w, m.barH * 2);
    };
    // Fit the bottom divider's equal clearances before tightening the app strip.
    if (m.edge == BarEdge::Bottom && m.rightCount)
        m.sepGap = FitDockDividerGap(Px(st.groupSpacing, scale), maxW - contentWidth(n, m.plate, m.gap, false));
    else if (m.rightCount)
        m.sepGap = Px(8, scale);
    // Then tighten app gaps, narrow the plates and put anything left in overflow.
    while (n > 0 && contentWidth(n, m.plate, m.gap, false) > maxW && m.gap > Px(2, scale))
        --m.gap;
    while (n > 0 && contentWidth(n, m.plate, m.gap, false) > maxW && m.plate > m.icon + Px(4, scale))
        --m.plate;
    if (contentWidth(n, m.plate, m.gap, false) > maxW) {
        more = true;
        while (n > 0 && contentWidth(n, m.plate, m.gap, true) > maxW)
            --n;
    }
    m.shownApps = n;
    m.overflow = more;
    // The right-hand slots follow the fitted plate and gap (the visible-gap rule, DESIGN.md §12).
    ComputeRightWidths(m, m.edge, scale, m.plate, m.gap);
    // Never narrower than what is always there (logo, overflow, tray, status, clock, bell).
    m.barW = std::max(st.autoWidth ? std::min(contentWidth(n, m.plate, m.gap, more), maxW) : maxW, std::min(contentWidth(0, m.plate, m.gap, more), screenW));
    // Keep the existing task strip and chevron; give resident icons only the remaining room.
    const int room = std::max(0, maxW - contentWidth(n, m.plate, m.gap, more));
    if (ShowsResidentTray(m.edge, m.showTray)) {
        m.shownTrayPins = tray::FitTrayPins(pinLimit, room, m.trayPinW, m.rightGap);
        if (st.autoWidth)
            m.barW += m.shownTrayPins * (m.trayPinW + m.rightGap);
    }
    m.pad = padFor(m.plate);
}

void Bar::FitTrayTasks(LayoutMetrics& m, float scale, int screenW, int maxW)
{
    const bool residentTray = ShowsResidentTray(m.edge, m.showTray);
    const int pinCount = residentTray ? int(trayPins_.size()) : 0;
    const bool enabled = settings_.mergePinnedTrayTasks && residentTray;
    const auto now = GetTickCount64();

    // Fit against the same prefix we use for matching: a pin in overflow must not
    // absorb a task. Try the longest saved prefix first, then put displaced tasks back.
    std::vector<TrayTaskPlacement> placement(items_.size());
    for (int count = pinCount;; --count) {
        LayoutMetrics fit = m;
        int total = int(items_.size());
        for (size_t i = 0; i < items_.size(); ++i) {
            placement[i] = PlaceTrayTask(items_[i], trayPins_, size_t(count), enabled, mergedTrayTasks_, now);
            if (placement[i].Suppressed())
                --total;
        }
        FitAppStrip(fit, scale, screenW, maxW, total, count);
        if (!enabled || fit.shownTrayPins == count) {
            m = std::move(fit);
            break;
        }
    }
    m.trayTasks.resize(size_t(m.shownTrayPins));
    mergedTrayTasks_.clear();
    ULONGLONG next = 0;
    size_t kept = 0;
    for (size_t i = 0; i < items_.size(); ++i) {
        auto& item = items_[i];
        const auto [pin, until] = placement[i];
        if (pin >= 0) {
            m.trayTasks[size_t(pin)].Add(item);
            mergedTrayTasks_.emplace(item.key, 0);
        } else if (until) {
            mergedTrayTasks_.emplace(item.key, until);
            next = next ? std::min(next, until) : until;
        } else {
            if (kept != i)
                items_[kept] = std::move(item);
            ++kept;
        }
    }
    items_.resize(kept);
    if (input_ && !inputDetached_) {
        if (next)
            SetTimer(input_, kTrayTaskTimer, UINT(next - now), nullptr);
        else
            KillTimer(input_, kTrayTaskTimer);
    }
    hidden_.clear();
    for (size_t i = size_t(m.shownApps); i < items_.size(); ++i)
        hidden_.push_back(items_[i].key);
}

Bar::LayoutMetrics Bar::ComputeLayoutMetrics(const RelayoutTarget& target)
{
    const Settings& st = settings_;
    const float s = target.scale;
    LayoutMetrics m;
    // Resolve per-display visibility without changing the user's individual switches.
    const bool showRight = view_.right;
    m.showClock = showRight && st.showClock;
    m.showTray = showRight && st.showTray;
    m.showIme = showRight && st.imeStatus;
    m.showStatus = showRight && st.showStatus;
    m.showNotifications = showRight && st.showNotifications;
    m.showDesktop = showRight && st.showDesktop;
    m.showMusic = showRight && st.showNowPlaying && musicShown_;
    m.showStacks = showRight && st.showFolderStacks;

    // Metrics (px). Every icon sits centred on a square plate (press and drag
    // feedback); the plate has the same gap `v` to the top and bottom edge,
    // and its corner radius is the bar's minus that gap, so plate and bar
    // corners are concentric.
    m.inset = Px(kInsetDip, s);
    m.barH = Px(st.height, s);
    m.icon = std::clamp(Px(st.iconSize, s), Px(12, s), m.barH - Px(16, s));
    m.plate = std::max(m.icon + Px(4, s), std::min(m.barH - Px(12, s), int(std::lround(m.icon * 1.55))));
    // The gap between plates is the user's (two to forty DIP); a bar with too many
    // apps still tightens it before the plates, and only then overflows.
    m.gap = std::max(Px(2, s), Px(st.iconSpacing, s));
    m.mag = float(std::clamp(st.magnify, 1.0, 2.0));

    // Clock block sized for its widest possible text, or its two stacked lines on a side edge.
    m.timePx = float(m.barH) * 0.25f;
    m.datePx = float(m.barH) * 0.19f;
    if (m.showClock)
        m.clockW = MeasureClockBlockWidth(dwrite_.get(), target.edge, Px(target.edge == BarEdge::Bottom ? st.statusSpacing : 22.0, s), m.timePx, m.datePx,
                                          st.showClockSeconds, ClockStrings);

    m.edge = target.edge;
    // Seed right-hand visibility and widths before fitting (DESIGN.md §12).
    ComputeRightWidths(m, target.edge, s, m.plate, m.gap);

    const EdgeFrame wa{target.edge, target.mi.rcWork};
    const int screenW = int(wa.Along()) - 2 * m.inset;
    const int displayMaxW = std::max(m.barH * 2, screenW - StretchForMagnify(m.mag, m.plate, m.gap));
    const int maxW = st.autoWidth ? displayMaxW : std::max(m.barH * 2, std::min(Px(st.width, s), displayMaxW));
    // Pinned or running, an app the second tray shows has its one place there (the pin itself stays).
    if (removeHeldByTray)
        removeHeldByTray(items_);
    FitTrayTasks(m, s, screenW, maxW);
    if (m.showTray && target.edge != BarEdge::Bottom)
        m.trayW = m.plate;
    m.pitch = m.plate + m.gap;
    m.v = (m.barH - m.plate) / 2;
    m.radius = std::min(Px(st.cornerRadius, s), std::min(m.barW, m.barH) / 2);

    // Room in the windows around the shape: the shadow everywhere; at the
    // sides half of the magnified stretch; above, the raised glass and magnified or hopping icons.
    m.range = float(m.pitch) * 2.3f;
    const int stretch = StretchForMagnify(m.mag, m.plate, m.gap);
    // Keep room around the bar (stepped hysteresis when autoWidth is on, fixed maxW otherwise), centred in the window.
    if (target.monitorChanged || target.edge != edge_ || st.autoWidth != lastAutoWidth_)
        roomW_ = 0;
    lastAutoWidth_ = st.autoWidth;
    int roomW = 0;
    if (!st.autoWidth) {
        roomW = std::max(m.barW, maxW);
        roomW_ = roomW;
    } else {
        const int step = std::max(m.pitch * 4, Px(320, s));
        roomW = ChooseAutoBarRoomWidth(roomW_, m.barW, maxW, step);
        roomW_ = roomW;
    }
    const int side = m.inset + (stretch + 1) / 2 + (stretch ? Px(2, s) : 0);
    m.insetX = side + (roomW - m.barW) / 2;
    const int lift = std::max(int(std::ceil(float(m.icon) * (m.mag - 1))), int(std::ceil(float(m.icon) * 0.55f)));
    const int glassRise = st.hoverRise ? int(std::ceil(float(m.icon) * (m.mag - 1))) : 0;
    const float badgeH = std::max(13.f * s, float(m.icon) * 0.44f);
    const int badgeHeadroom = int(std::ceil((badgeH * 0.30f + 1.5f * s) * m.mag));
    m.rise = std::max(glassRise, lift - (m.barH - m.icon) / 2 + std::max(Px(6, s), badgeHeadroom));
    // Keep shadow room above the raised glass, including at maximum magnification.
    m.insetTop = std::max(m.inset + glassRise, m.rise);

    m.winW = roomW + 2 * side;
    const int margin = Px(st.margin, s);
    m.winH = BarWindowHeight(m.barH, m.insetTop, m.inset, margin);
    // "Always shown": the bar keeps its strip of the screen as an app bar.
    m.reserve = visible_ && st.bar && st.autoHide == L"never" && st.barReserve ? BarReservePx(m.barH, margin) : 0;
    const int ownReserve = appBar_.ReservedOn(target.mon, target.edge);
    m.win = PlaceBarWindow({target.edge, target.mi.rcMonitor, target.mi.rcWork, m.winW, m.winH, m.barH, margin, m.insetTop, st.hideTaskbar, ownReserve});
    return m;
}

BarScene Bar::InitLayoutScene(const RelayoutTarget& target, const LayoutMetrics& m) const
{
    const D2D1_POINT_2F shift = hmonitor_ && !target.edgeChanged ?
                                    EdgeFrame{target.edge, m.win}.FromArea(EdgeFrame{target.edge, window_}.ToArea(D2D1_POINT_2F{0, 0})) :
                                    D2D1_POINT_2F{};
    BarScene scene;
    scene.edge = target.edge;
    scene.scale = target.scale;
    scene.bar = D2D1::RectF(float(m.insetX), float(m.insetTop), float(m.insetX + m.barW), float(m.insetTop + m.barH));
    scene.windowW = float(m.winW);
    scene.windowH = float(m.winH);
    scene.tucked = tucked_;
    scene.plateRadius = float(std::clamp(m.radius - m.v, Px(3, target.scale), m.plate / 2));
    scene.hoverKey = dragging_ ? std::wstring() : scene_.hoverKey;
    scene.pressedKey = scene_.pressedKey;
    scene.dragKey = dragging_ ? dragKey_ : std::wstring();
    scene.magnify = m.mag;
    scene.magnifyRange = m.range;
    scene.magnifyLift = settings_.hoverRise ? float(m.icon) * (m.mag - 1) : 0;
    scene.earlyRise = settings_.hoverRise && settings_.riseNear;
    scene.earlyMagnify = settings_.magnifyNear;
    // Keep the pointer and the ripple; only the geometry changes.
    scene.pointerX = scene_.pointerX < 0 ? -1 : scene_.pointerX + shift.x;
    scene.pointerY = scene_.pointerX < 0 ? -1 : scene_.pointerY + shift.y;
    scene.nearX = nearX_ < 0 ? -1 : nearX_ + shift.x;
    scene.nearRise = nearRise_;
    scene.nearMagnify = nearMagnify_;
    scene.alertLight = settings_.attentionLight;
    scene.alertBounce = settings_.attentionBounce;
    scene.rippleX = scene_.rippleX + shift.x;
    scene.rippleY = scene_.rippleY + shift.y;
    scene.rippleMs = scene_.rippleMs;
    return scene;
}

std::vector<tray::TargetKey> Bar::VisibleTrayTargets() const
{
    std::vector<tray::TargetKey> targets;
    for (const auto& entry : visibleTrayPins_)
        targets.push_back(entry.second->Target());
    return targets;
}

std::vector<BarPaintedBadge> Bar::PaintedBadges() const
{
    std::vector<BarPaintedBadge> out;
    if (!visible_ || tucked_ || slidOut_ || belowTray_)
        return out;
    for (const SceneItem& item : scene_.items)
        if (item.badge > 0)
            out.push_back({item.badge, item.key, nullptr, {}});
    for (const SceneItem& item : scene_.extras) {
        const auto pin = visibleTrayPins_.find(item.key);
        if (item.badge <= 0 || pin == visibleTrayPins_.end())
            continue;
        BarPaintedBadge badge{item.badge, {}, pin->second, {}};
        for (const auto& [task, entry] : visibleTrayTaskEntries_) {
            if (entry != item.key)
                continue;
            const auto own = std::ranges::find(allItems_, task, &TaskItem::key);
            badge.merged.emplace_back(task, own == allItems_.end() || !settings_.barBadges ? 0 : own->badge);
        }
        out.push_back(std::move(badge));
    }
    return out;
}

std::optional<BarTrayDrop> Bar::TrayDropAt(POINT screen) const
{
    const RECT glass = BarRect();
    if (!visible_ || tucked_ || slidOut_ || !PtInRect(&glass, screen))
        return std::nullopt;
    const RECT chevron = TrayEntryRect();
    if (IsRectEmpty(&chevron))
        return std::nullopt; // this taskbar shows no tray
    const LONG half = std::max(1, Px(1.5, scale_)), inset = Px(6, scale_);
    if (PtInRect(&chevron, screen)) {
        BarTrayDrop drop;
        drop.chevron = true;
        drop.line = {chevron.left + inset, chevron.bottom - 2 * half, chevron.right - inset, chevron.bottom};
        return drop;
    }
    if (edge_ != BarEdge::Bottom) {
        BarTrayDrop drop;
        drop.sideBar = true;
        return drop;
    }
    // The resident icons stand before the chevron; one more slot before them takes a first or a leading icon.
    std::vector<std::pair<RECT, std::shared_ptr<const TrayIcon>>> pins;
    for (const auto& [key, icon] : visibleTrayPins_)
        pins.emplace_back(EntryRect(key), icon);
    std::ranges::sort(pins, {}, [](const auto& pin) { return pin.first.left; });
    const LONG slot = pins.empty() ? chevron.right - chevron.left : pins.front().first.right - pins.front().first.left;
    const LONG start = (pins.empty() ? chevron.left : pins.front().first.left) - slot;
    if (screen.x < start || screen.x > chevron.left)
        return std::nullopt;
    BarTrayDrop drop;
    LONG at = pins.empty() ? chevron.left : pins.back().first.right;
    for (const auto& [rect, icon] : pins)
        if (screen.x < (rect.left + rect.right) / 2) {
            drop.before = icon;
            at = rect.left;
            break;
        }
    drop.line = {at - half, chevron.top + inset, at + half, chevron.bottom - inset};
    return drop;
}

void Bar::ResolveTaskIcon(const TaskItem& t, int iconPx, std::map<std::wstring, CachedIcon>& keep, SceneItem& it)
{
    // Icons are cached per key until the model reports a new version. DESIGN.md §12: a source
    // icon is fitted to its visible outline once, when it is fetched; the cache keeps the fitted
    // image, so later layouts reuse it without fitting again or changing its texture id.
    const CachedIcon* cached = nullptr;
    if (auto f = icons_.find(t.key); f != icons_.end())
        cached = &f->second;
    const auto entry = ResolveTaskbarIcon(cached, t.iconVersion, iconPx, nextIconId_, [&] { return iconProvider ? iconProvider(t.key, iconPx) : IconImage{}; });
    if (!entry || !entry->image)
        return;
    it.image = entry->image;
    it.imageId = entry->id;
    keep[t.key] = *entry;
}

// The right-hand group on the scene: each entry a plate (the status entry and Show Desktop as wide as
// they are), its hit cell splitting the gaps; the last one reaches to the bar's very end.
void Bar::PlaceRight(BarScene& scene, const std::array<RightEntry, 8>& right, const EntryMetrics& m, float timePx, float datePx)
{
    const RightEntry* last = nullptr;
    for (const auto& e : right)
        last = e.shown && !last ? &e : last;
    for (const auto& e : right) {
        if (!e.shown)
            continue;
        hits_.push_back({e.key, RECT{e.left - m.gap / 2, m.hitTop, &e == last ? m.barEnd : DockHitBoundary(e.left + e.width, m.gap), m.hitBottom}});
        const D2D1_RECT_F plate = D2D1::RectF(float(e.left), m.plateTop, float(e.left + e.width), m.plateTop + float(m.plate));
        if (e.key == kClockKey) {
            scene.clock = plate;
            scene.timePx = timePx;
            scene.datePx = datePx;
            continue;
        }
        SceneItem it;
        it.key = e.key;
        it.symbol = e.symbol;
        it.plate = plate;
        // The icon's square centred in the slot: every entry draws its glyph from its centre.
        const float iw = float(m.icon);
        const float il = float(e.left) + (float(e.width) - iw) / 2;
        it.icon = D2D1::RectF(il, m.iconTop, il + iw, m.iconTop + float(m.icon));
        it.badge = e.key == kNotifyKey ? unread_ : 0;
        scene.extras.push_back(std::move(it));
    }
}

void Bar::BuildLayoutScene(const RelayoutTarget& target, const LayoutMetrics& m)
{
    int dragIndex = -1;
    const std::vector<int> order = BuildDragOrder(m.shownApps, dragging_, dragKey_, dragInsert_, items_, dragIndex);
    // Launch feedback is one 480 ms hop.
    const double now = ClockMs();
    for (auto it = bounces_.begin(); it != bounces_.end();)
        it = now - it->second > 480 ? bounces_.erase(it) : std::next(it);

    BarScene scene = InitLayoutScene(target, m);
    hits_.clear();
    // Hit cells reach up to the window's top: magnified icons rise above the
    // shape, and the input region then covers that room too.
    const int hitTop = 0, hitBottom = m.insetTop + m.barH;
    const float plateTop = float(m.insetTop + m.v);
    const float iconTop = float(m.insetTop) + float(m.barH - m.icon) / 2;
    // Icons are rendered for their magnified size, so they stay sharp when they grow.
    const int iconPx = int(std::lround(float(m.icon) * m.mag));
    auto entry = [&](const wchar_t* key, int left, std::optional<Icon> symbol) {
        SceneItem it;
        it.key = key;
        it.plate = D2D1::RectF(float(left), plateTop, float(left + m.plate), plateTop + float(m.plate));
        float il = float(left) + float(m.plate - m.icon) / 2;
        it.icon = D2D1::RectF(il, iconTop, il + float(m.icon), iconTop + float(m.icon));
        it.symbol = symbol;
        return it;
    };
    // The icon pack's picture for an entry of the bar's own (the logo, Launchpad, the tray, ...).
    auto builtinPicture = [&](SceneItem& it) {
        if (!builtinIconProvider || !IsIconPackEntry(it.key))
            return;
        IconImage img = builtinIconProvider(it.key, iconPx);
        if (img.Empty())
            return;
        std::shared_ptr<const IconImage> picture;
        uint64_t id = 0;
        if (auto found = builtinIcons_.find(it.key);
            found != builtinIcons_.end() && found->second.px == iconPx && found->second.image && found->second.image->pixels == img.pixels) {
            picture = found->second.image;
            id = found->second.id;
        } else {
            CachedIcon entryIcon{0, iconPx, nextIconId_++, std::make_shared<const IconImage>(std::move(img))};
            builtinIcons_[it.key] = entryIcon;
            picture = entryIcon.image;
            id = entryIcon.id;
        }
        it.image = std::move(picture);
        it.imageId = id;
        it.symbol.reset();
        it.builtinPicture = true;
    };
    const int startLeft = m.insetX + m.pad;
    int cursor = m.insetX + m.barW - m.pad;
    auto rightSlot = [&](int width, bool enabled) { return TakeDockRightSlot(cursor, width, m.rightGap, enabled); };
    std::array<RightEntry, 8> right{{{L"desktop", kDesktopKey, m.deskW, std::nullopt, m.showDesktop},
                                     {L"notifications", kNotifyKey, m.notifyW, dnd_ ? Icon::BellOff : Icon::Bell, m.showNotifications},
                                     {L"clock", kClockKey, m.clockW, std::nullopt, m.clockW != 0},
                                     {L"nowplaying", kMusicKey, m.musicW, std::nullopt, m.showMusic},
                                     {L"status", kStatusKey, m.statusW, std::nullopt, m.showStatus},
                                     {L"ime", kImeKey, m.imeW, std::nullopt, m.showIme},
                                     {L"tray", kTrayKey, m.trayW, Icon::ChevronUp, m.showTray},
                                     {L"stacks", kStacksKey, m.stacksW, std::nullopt, m.showStacks}}};
    if (edge_ == BarEdge::Bottom)
        SortDockRightForPlacement(right, settings_.dockRightOrder, &RightEntry::id);
    std::map<std::wstring, CachedIcon> keep;
    auto previousTrayPins = std::move(visibleTrayPins_);
    visibleTrayPins_.clear();
    visibleTrayTaskWindows_.clear();
    visibleTrayTaskEntries_.clear();
    for (auto& e : right) {
        e.left = rightSlot(e.width, e.shown);
        if (e.key != kTrayKey)
            continue;
        // Placing right-to-left: the first saved pin appears first in reading order.
        for (int i = m.shownTrayPins; i-- > 0;) {
            const auto& icon = trayPins_[size_t(i)];
            auto previous = std::ranges::find_if(previousTrayPins, [&](const auto& pair) {
                return pair.second->pid == icon->pid && pair.second->hostedRegistration == icon->hostedRegistration &&
                       tray::SameGestureTarget(pair.second->Target(), icon->Target());
            });
            const auto key = previous == previousTrayPins.end() ? kTrayPinKeyPrefix + std::to_wstring(nextIconId_++) : previous->first;
            const int left = rightSlot(m.trayPinW, true);
            const float size = float(Px(20, target.scale));
            const float x = float(left) + (float(m.trayPinW) - size) / 2;
            const float y = float(m.insetTop) + (float(m.barH) - size) / 2;
            SceneItem item;
            item.key = key;
            item.icon = D2D1::RectF(x, y, x + size, y + size);
            item.plate = D2D1::RectF(float(left), plateTop, float(left + m.trayPinW), plateTop + float(m.plate));
            item.image = icon->image;
            const auto& merged = m.trayTasks[size_t(i)];
            item.running = merged.running;
            item.active = merged.active;
            item.attention = icon->flashing || merged.attention;
            item.badge = settings_.barBadges ? std::max(merged.badge, trayBadge ? trayBadge(*icon) : 0) : 0;
            if (merged.window)
                visibleTrayTaskWindows_.emplace(key, merged.window);
            for (const auto& taskKey : merged.keys)
                visibleTrayTaskEntries_.emplace(taskKey, key);
            if (auto cached = icons_.find(key); cached != icons_.end() && cached->second.image == item.image)
                item.imageId = cached->second.id;
            else
                item.imageId = nextIconId_++;
            keep[key] = {icon->imageVersion, int(size), item.imageId, item.image};
            scene.extras.push_back(std::move(item));
            visibleTrayPins_.emplace(key, icon);
            hits_.push_back({key, RECT{left - m.rightGap / 2, hitTop, DockHitBoundary(left + m.trayPinW, m.rightGap), hitBottom}});
        }
    }
    const int rightLeft = m.rightCount ? cursor + m.rightGap : m.insetX + m.barW - m.pad;
    const int leftCount = int(settings_.showStart) + int(settings_.LaunchpadOnTaskbar()) + int(settings_.SpotlightOnTaskbar());
    const int slots = m.shownApps + (m.overflow ? 1 : 0);
    // DESIGN.md §12: Start, Launchpad and Spotlight join the apps in one dock-like group at one
    // pitch, centred between the bar's content's left end and the separator to the right entries.
    const int leftEdge = startLeft;
    const int rightBound = m.rightCount ? rightLeft - 2 * m.sepGap : m.insetX + m.barW - m.pad;
    const int groupPlates = leftCount + slots;
    const int groupW = groupPlates ? groupPlates * m.plate + (groupPlates - 1) * m.gap : 0;
    const int groupLeft = leftEdge + std::max(0, (rightBound - leftEdge - groupW) / 2);
    const int appsLeft = groupLeft + leftCount * (m.plate + m.gap);
    int leftIdx = 0;
    for (auto [key, enabled] : {std::pair{kStartKey, settings_.showStart}, std::pair{kLaunchpadKey, settings_.LaunchpadOnTaskbar()},
                                std::pair{kSpotlightKey, settings_.SpotlightOnTaskbar()}}) {
        if (!enabled)
            continue;
        const int left = groupLeft + leftIdx * (m.plate + m.gap);
        scene.extras.push_back(entry(key, left, std::nullopt));
        const int hitL = leftIdx == 0 ? std::max(m.insetX, left - m.gap / 2) : left - m.gap / 2;
        hits_.push_back({key, RECT{hitL, hitTop, DockHitBoundary(left + m.plate, m.gap), hitBottom}});
        ++leftIdx;
    }
    for (int k = 0; k < m.shownApps; ++k) {
        const int i = order[size_t(k)];
        const TaskItem& t = items_[size_t(i)];
        SceneItem it;
        it.key = t.key;
        float left = float(appsLeft + k * m.pitch);
        if (i == dragIndex) // follows the pointer, kept within the app strip
            left = std::clamp(float(dragX_ - grabDx_) - float(m.plate) / 2, float(appsLeft - m.gap), float(appsLeft + m.shownApps * m.pitch - m.plate));
        it.plate = D2D1::RectF(left, plateTop, left + float(m.plate), plateTop + float(m.plate));
        float iconLeft = left + float(m.plate - m.icon) / 2;
        it.icon = D2D1::RectF(iconLeft, iconTop, iconLeft + float(m.icon), iconTop + float(m.icon));
        it.running = t.running;
        it.active = t.active;
        it.attention = t.attention;
        it.badge = settings_.barBadges ? t.badge : 0;
        if (auto b = bounces_.find(t.key); b != bounces_.end())
            it.bounceMs = b->second;
        ResolveTaskIcon(t, iconPx, keep, it);
        scene.items.push_back(std::move(it));
        int hl = appsLeft + k * m.pitch - m.gap / 2;
        int hr = DockHitBoundary(appsLeft + k * m.pitch + m.plate, m.gap);
        hits_.push_back({t.key, RECT{hl, hitTop, hr, hitBottom}});
    }
    if (m.overflow) {
        int left = appsLeft + m.shownApps * m.pitch;
        scene.extras.push_back(entry(kMoreKey, left, Icon::Dots));
        hits_.push_back({kMoreKey, RECT{left - m.gap / 2, hitTop, DockHitBoundary(left + m.plate, m.gap), hitBottom}});
    }
    icons_ = std::move(keep);
    appsLeft_ = appsLeft;
    pitch_ = m.pitch;
    plate_ = m.plate;
    shown_ = m.shownApps;
    scene.separatorX = m.rightCount ? float(rightLeft - m.sepGap) : -1;
    scene.status = status_;
    scene.statusIcons = settings_.statusStyle != L"ring";
    scene.statusNetworkOnly = settings_.statusStyle == L"wifi";
    scene.statusPitch = m.statusPitch;
    PlaceRight(scene, right, EntryMetrics{m.plate, m.rightGap, m.icon, hitTop, hitBottom, m.insetX + m.barW, plateTop, iconTop}, m.timePx, m.datePx);
    for (SceneItem& it : scene.extras)
        builtinPicture(it);
    if (!scene.hoverKey.empty() && std::ranges::none_of(hits_, [&](const Hit& h) { return h.key == scene.hoverKey; }))
        scene.hoverKey.clear(); // the hovered app went away
    // The input method glyph is the foreground window's, not layout: it rides through a rebuild.
    scene.imeGlyph = scene_.imeGlyph;
    scene.imePrevGlyph = scene_.imePrevGlyph;
    scene.imeMs = scene_.imeMs;
    scene_ = std::move(scene);
}

void Bar::ApplyLayout(const RelayoutTarget& target, const LayoutMetrics& m)
{
    const bool settleBeforeShow = !appliedVisible_ && visible_ && !slidOut_;
    window_ = m.win;
    monitor_ = target.mi.rcMonitor;
    hmonitor_ = target.mon;
    scale_ = target.scale;
    insetX_ = m.insetX;
    insetTop_ = m.insetTop;
    rise_ = m.rise;
    radius_ = m.radius;
    if (settleBeforeShow) {
        // Settle fullscreen/game auto-hide before showing any window or publishing the first render snapshot.
        UpdateCover();
    }
    // The window only changes when the bar's size does (not on every drag move).
    const bool shown = visible_ && !slidOut_;
    if ((shown || appliedVisible_) && (!dragging_ || !EqualRect(&m.win, &applied_) || shown != appliedVisible_))
        PlaceWindows(m.win, shown);
    UpdateAppBar(target.mon, target.mi.rcMonitor, m.reserve);
    if (shown && !belowTray_ && (GetWindowLongPtrW(visual_, GWL_EXSTYLE) & WS_EX_TOPMOST) == 0) {
        const bool allowFs = revealed_ || (settings_.autoHide == L"never" && !settings_.barFullscreenHide);
        if (!ScanAboveVisual(m.win, ShellTaskbar(), allowFs).ignoredCover)
            Raise();
    }
    SetRegion(regionExtended_);
    UpdateTooltips();
    Publish();
    if (visible_ && settings_.barDodge && settings_.autoHide != L"always" && !coverPending_ && input_) {
        coverPending_ = true;
        SetTimer(input_, kCoverTimer, kCoverMs, nullptr);
    }
    if (target.monitorChanged)
        onMonitorChanged();
    onItemsChanged();
    onDropLayoutChanged();
}

void Bar::Relayout()
{
    RelayoutTarget target;
    if (!ResolveLayoutTarget(target))
        return;
    const LayoutMetrics metrics = ComputeLayoutMetrics(target);
    BuildLayoutScene(target, metrics);
    ApplyLayout(target, metrics);
}

} // namespace atrium
