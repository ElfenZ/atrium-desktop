#include "ui/second_tray.h"

#include "design_tokens.h"
#include "localization.h"
#include "render/ui_font.h"
#include "ui/menu_bar.h"
#include "ui/tray_tooltip.h"

#include <shellscalingapi.h>
#include <windowsx.h>

#include <cmath>
#include <utility>

namespace atrium {
namespace {

constexpr float kDot = 3, kDotGap = 1, kDragGhost = 0.35f, kLine = 2;

// The tooltip and the drop mark follow Windows' taskbar, light or dark.
bool TaskbarUsesLight()
{
    DWORD value = 1, size = sizeof(value);
    RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize", L"SystemUsesLightTheme", RRF_RT_REG_DWORD, nullptr,
                 &value, &size);
    return value != 0;
}

float MonitorScale(HMONITOR monitor)
{
    UINT dpi = 96, dpiY = 96;
    if (FAILED(GetDpiForMonitor(monitor, MDT_EFFECTIVE_DPI, &dpi, &dpiY)) || !dpi)
        dpi = 96;
    return float(dpi) / 96.f;
}

LONG ScreenPx(float dip, float scale) { return static_cast<LONG>(std::lround(dip * scale)); }

bool SameShownItems(const std::vector<SecondTrayItem>& a, const std::vector<SecondTrayItem>& b)
{
    return std::ranges::equal(a, b, [](const SecondTrayItem& x, const SecondTrayItem& y) {
        return SameLiveTrayIcon(*x.icon, *y.icon) && x.icon->imageVersion == y.icon->imageVersion && x.badge == y.badge && x.attention == y.attention &&
               x.running == y.running && x.active == y.active && x.tasks == y.tasks; // the numbers' sources too
    });
}

bool SameShape(const SecondTrayLayout& a, const SecondTrayLayout& b)
{
    return a.size.width == b.size.width && a.size.height == b.size.height && a.icon == b.icon && a.spacing == b.spacing && a.cells.size() == b.cells.size() &&
           a.beside == b.beside;
}

} // namespace

TrayDropMarker::TrayDropMarker(HINSTANCE instance) : surface_(instance, L"Atrium Tray Drop", false, 6.f, false, true)
{
    DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory), reinterpret_cast<IUnknown**>(dwrite_.put()));
    surface_.SetGlassless(true);
    surface_.paint = [this](Canvas& c) {
        const Theme theme = Theme::For(TaskbarUsesLight());
        const auto bounds = D2D1::RectF(0, 0, size_.width, size_.height);
        if (!reason_.empty()) {
            kit::Tooltip(c, theme, bounds, reason_);
            return;
        }
        // A white keyline keeps the mark readable on any glass.
        const float radius = std::min(size_.width, size_.height) / 2;
        c.Fill(bounds, radius, D2D1::ColorF(1, 1, 1, 0.9f));
        c.Fill(D2D1::RectF(1, 1, size_.width - 1, size_.height - 1), std::max(0.f, radius - 1), theme.accent);
    };
    surface_.message = [this](UINT m, WPARAM w, LPARAM, LRESULT& result) {
        if (m != WM_TIMER || w != kFlashTimer)
            return false;
        Hide();
        result = 0;
        return true;
    };
}

void TrayDropMarker::Show(RECT rect)
{
    if (surface_.Visible())
        surface_.Move(rect);
    else
        surface_.Show(rect, false, POINT{rect.left, rect.top}, false);
    surface_.Invalidate();
}

void TrayDropMarker::Line(RECT screen)
{
    KillTimer(surface_.Hwnd(), kFlashTimer);
    reason_.clear();
    const float scale = PopupScale(screen);
    size_ = D2D1::SizeF((screen.right - screen.left) / scale, (screen.bottom - screen.top) / scale);
    Show(screen);
}

void TrayDropMarker::Reject(POINT pointer, const std::wstring& reason)
{
    KillTimer(surface_.Hwnd(), kFlashTimer);
    reason_ = reason;
    const float scale = PopupScale(RECT{pointer.x, pointer.y, pointer.x + 1, pointer.y + 1});
    const float text = dwrite_ ? MeasureUiText(dwrite_.get(), reason, design::kTypeFootnote * scale, DWRITE_FONT_WEIGHT_MEDIUM) / scale : 160.f;
    size_ = D2D1::SizeF(std::ceil(text) + 2 * design::kControlTooltipPadX, design::kControlTooltipHeight);
    const LONG w = ScreenPx(size_.width, scale), h = ScreenPx(size_.height, scale), gap = ScreenPx(24, scale);
    RECT rect{pointer.x - w / 2, pointer.y - gap - h, pointer.x - w / 2 + w, pointer.y - gap};
    MONITORINFO mi{sizeof(mi)};
    if (GetMonitorInfoW(MonitorFromPoint(pointer, MONITOR_DEFAULTTONEAREST), &mi)) {
        const LONG dx = std::clamp(rect.left, mi.rcWork.left, std::max(mi.rcWork.left, mi.rcWork.right - w)) - rect.left;
        const LONG dy = rect.top < mi.rcWork.top ? pointer.y + gap - rect.top : 0;
        OffsetRect(&rect, dx, dy);
    }
    Show(rect);
}

void TrayDropMarker::Flash(POINT pointer, const std::wstring& reason)
{
    Reject(pointer, reason);
    SetTimer(surface_.Hwnd(), kFlashTimer, 2500, nullptr);
}

void TrayDropMarker::Hide()
{
    KillTimer(surface_.Hwnd(), kFlashTimer);
    reason_.clear();
    if (surface_.Visible())
        surface_.Hide(false);
}

SecondTray::SecondTray(HINSTANCE instance)
    : body_(instance, L"Atrium Second Tray", false),
      tip_(instance, L"Atrium Second Tray Tooltip", false, 6.f, false, true)
{
    monitorAt_ = [](POINT at) { return MonitorFromPoint(at, MONITOR_DEFAULTTONEAREST); };
    screenOf_ = [](HMONITOR monitor, Screen& out) {
        MONITORINFO mi{sizeof(mi)};
        if (!GetMonitorInfoW(monitor, &mi))
            return false;
        out = {mi.rcWork, MonitorScale(monitor)};
        return true;
    };
    cursor_ = [](POINT& at) { return GetCursorPos(&at) != FALSE; };
    keyDown_ = [](int vk) {
        // The async state is the physical button: the logical left is the right one when swapped.
        if (vk == VK_LBUTTON && GetSystemMetrics(SM_SWAPBUTTON))
            vk = VK_RBUTTON;
        return (GetAsyncKeyState(vk) & 0x8000) != 0;
    };
    DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory), reinterpret_cast<IUnknown**>(dwrite_.put()));
    private_ = TrayPrivacyEnabled();
    body_.SetMaterial(MaterialSurface::SecondTray);
    body_.paint = [this](Canvas& c) { Paint(c); };
    body_.message = [this](UINT m, WPARAM w, LPARAM l, LRESULT& r) { return Message(m, w, l, r); };
    body_.onPresented = [this] {
        if (!body_.Visible() || SameShownItems(presented_, painted_))
            return;
        presented_ = painted_;
        if (onPresentedChanged)
            onPresentedChanged();
    };
    body_.onLost = [this] {
        if (presented_.empty())
            return;
        presented_.clear();
        if (onPresentedChanged)
            onPresentedChanged();
    };
    tip_.SetGlassless(true);
    tip_.SetRadius(design::kControlTooltipHeight / 2);
    tip_.paint = [this](Canvas& c) { kit::Tooltip(c, Theme::For(tipLight_), D2D1::RectF(0, 0, tipSize_.width, tipSize_.height), tipText_); };
}

SecondTray::~SecondTray()
{
    onIconDragCancel = nullptr, onHover = nullptr, onPresentedChanged = nullptr;
    Reset();
}

std::vector<SecondTrayItem> SecondTray::PresentedItems() const
{
    std::vector<SecondTrayItem> out;
    if (body_.Visible())
        for (const SecondTrayItem& shown : presented_)
            if (std::ranges::any_of(items_, [&](const SecondTrayItem& now) { return SameLiveTrayIcon(*shown.icon, *now.icon); }))
                out.push_back(shown);
    return out;
}

std::optional<RECT> SecondTray::SlotOf(const std::wstring& task) const
{
    if (body_.Visible())
        for (size_t i = 0; i < items_.size() && i < layout_.cells.size(); ++i)
            if (std::ranges::any_of(items_[i].tasks, [&](const auto& held) { return held.first == task; }))
                return CellScreenRect(i);
    return std::nullopt;
}

bool SecondTray::Holds(const TrayIcon& icon) const
{
    return std::ranges::any_of(PresentedItems(), [&](const SecondTrayItem& item) { return SameLiveTrayIcon(icon, *item.icon); });
}

void SecondTray::Update(const Settings& settings, std::vector<SecondTrayItem> items, const std::vector<DisplayInfo>& displays, bool covered)
{
    std::erase_if(items, [](const SecondTrayItem& item) { return !item.icon; });
    // The dragged or pressed icon's app is gone: nothing is committed.
    if (pressedIcon_ && std::ranges::none_of(items, [&](const SecondTrayItem& item) { return SameLiveTrayIcon(*pressedIcon_, *item.icon); }))
        CancelInteraction();
    const bool vertical = settings.secondTrayVertical;
    const SecondTraySize size = SecondTraySizeOf(settings);
    const bool reshaped = vertical_ != vertical || size_ != size;
    const bool repaint = !SameShownItems(items_, items) || reshaped;
    if (reshaped) // what is under a held button moves: the gesture no longer means what it did
        CancelInteraction();
    if (hover_ && repaint)
        Hover(std::nullopt);
    items_ = std::move(items);
    displays_ = displays;
    display_ = settings.secondTrayDisplay;
    placeX_ = settings.secondTrayX, placeY_ = settings.secondTrayY;
    vertical_ = vertical;
    size_ = size;
    covered_ = covered;
    Arrange(repaint);
}

void SecondTray::Arrange(bool repaint)
{
    const HWND hwnd = body_.Hwnd();
    if (items_.empty()) {
        KillTimer(hwnd, kRefreshTimer);
        Hide();
        return;
    }
    // Covered or not, look again now and then: a full screen app can leave without a foreground change.
    SetTimer(hwnd, kRefreshTimer, 1000, nullptr);
    if (covered_) {
        Hide();
        return;
    }
    if (press_ == Press::Window && dragging_)
        return; // the size stays while it is being moved
    auto display = std::ranges::find_if(displays_, [&](const DisplayInfo& d) { return !display_.empty() && d.id == display_; });
    if (display == displays_.end())
        display = std::ranges::find(displays_, true, &DisplayInfo::primary);
    const HMONITOR monitor = display != displays_.end() ? display->monitor : MonitorFromPoint(POINT{0, 0}, MONITOR_DEFAULTTOPRIMARY);
    Screen on;
    if (!screenOf_(monitor, on)) {
        Hide();
        return;
    }
    work_ = on.work;
    scale_ = on.scale;
    const SecondTrayLayout before = std::exchange(layout_, LayoutFor(work_, scale_));
    const bool relaid = !SameShape(before, layout_);
    repaint |= relaid;
    if (relaid && hover_) // the cell it named may be elsewhere now, or gone
        Hover(std::nullopt);
    if (layout_.cells.empty()) {
        Hide();
        return;
    }
    body_.SetRadius(layout_.radius);
    const RECT rect = PlaceSecondTray(work_, ScreenPx(layout_.size.width, scale_), ScreenPx(layout_.size.height, scale_), placeX_, placeY_,
                                      ScreenPx(kSecondTrayMargin, scale_));
    if (!body_.Visible()) {
        presented_.clear();
        body_.Show(rect, false, POINT{(rect.left + rect.right) / 2, (rect.top + rect.bottom) / 2}, false);
        return;
    }
    const RECT previous = body_.Rect();
    if (!EqualRect(&previous, &rect))
        body_.Move(rect, true);
    if (repaint)
        body_.Invalidate();
}

SecondTrayLayout SecondTray::LayoutFor(const RECT& work, float scale) const
{
    const float width = float(work.right - work.left) / scale - 2 * kSecondTrayMargin;
    const float height = float(work.bottom - work.top) / scale - 2 * kSecondTrayMargin;
    return LayoutSecondTray(items_.size(), vertical_, size_, vertical_ ? height : width, vertical_ ? width : height);
}

void SecondTray::RestoreLayout()
{
    SecondTrayLayout layout = LayoutFor(work_, scale_);
    if (layout.cells.empty())
        return;
    layout_ = std::move(layout);
    body_.SetRadius(layout_.radius);
    body_.Invalidate();
}

void SecondTray::Hide()
{
    CancelInteraction();
    Hover(std::nullopt);
    presented_.clear(), painted_.clear();
    if (body_.Visible())
        body_.Hide(false);
}

std::optional<size_t> SecondTray::HitAt(POINT content) const
{
    const float s = body_.Scale(), x = float(content.x) / s, y = float(content.y) / s;
    for (size_t i = 0; i < layout_.cells.size() && i < items_.size(); ++i) {
        const auto& r = layout_.cells[i];
        if (x >= r.left && x < r.right && y >= r.top && y < r.bottom)
            return i;
    }
    return std::nullopt;
}

std::optional<size_t> SecondTray::PressedIndex() const
{
    if (pressedIcon_)
        for (size_t i = 0; i < items_.size(); ++i)
            if (SameLiveTrayIcon(*pressedIcon_, *items_[i].icon))
                return i;
    return std::nullopt;
}

RECT SecondTray::CellScreenRect(size_t i) const
{
    const RECT win = body_.Rect();
    const float s = body_.Scale();
    const auto& r = layout_.cells[i];
    return {win.left + ScreenPx(r.left, s), win.top + ScreenPx(r.top, s), win.left + ScreenPx(r.right, s), win.top + ScreenPx(r.bottom, s)};
}

std::optional<SecondTrayDrop> SecondTray::DropAt(POINT screen) const
{
    if (!body_.Visible() || layout_.cells.empty())
        return std::nullopt;
    const RECT win = body_.Rect();
    const float s = body_.Scale();
    RECT catches = win;
    InflateRect(&catches, ScreenPx(6, s), ScreenPx(6, s));
    if (!PtInRect(&catches, screen))
        return std::nullopt;
    const auto at = D2D1::Point2F(float(screen.x - win.left) / s, float(screen.y - win.top) / s);
    SecondTrayDrop drop{TrayInsertionIndex(layout_.cells, vertical_, at), {}};
    const bool end = drop.index >= layout_.cells.size();
    const auto& cell = layout_.cells[end ? layout_.cells.size() - 1 : drop.index];
    const D2D1_RECT_F& icon = layout_.icons[end ? layout_.icons.size() - 1 : drop.index]; // the line stands by the icons, not the numbers' room
    const float edge = vertical_ ? (end ? cell.bottom : cell.top) : (end ? cell.right : cell.left);
    const D2D1_RECT_F line = vertical_ ? D2D1::RectF(icon.left - 1, edge - kLine, icon.right + 1, edge + kLine) :
                                         D2D1::RectF(edge - kLine, icon.top - 1, edge + kLine, icon.bottom + 1);
    drop.line = {win.left + ScreenPx(line.left, s), win.top + ScreenPx(line.top, s), win.left + ScreenPx(line.right, s), win.top + ScreenPx(line.bottom, s)};
    return drop;
}

void SecondTray::Begin(Press press, std::optional<size_t> hit, POINT screen)
{
    HideTip();
    press_ = press;
    pressAt_ = screen;
    pressRect_ = body_.Rect();
    dragging_ = false;
    pressedIcon_ = hit ? items_[*hit].icon : nullptr;
    SetCapture(body_.Hwnd());
    if (press != Press::Right)
        SetTimer(body_.Hwnd(), kDragTimer, USER_TIMER_MINIMUM, nullptr);
    body_.Invalidate();
}

void SecondTray::Track(POINT screen)
{
    if (press_ != Press::Icon && press_ != Press::Window)
        return;
    if (!dragging_) {
        const UINT dpi = UINT(std::lround(body_.Scale() * 96));
        if (std::abs(screen.x - pressAt_.x) <= GetSystemMetricsForDpi(SM_CXDRAG, dpi) &&
            std::abs(screen.y - pressAt_.y) <= GetSystemMetricsForDpi(SM_CYDRAG, dpi))
            return;
        dragging_ = true;
        Hover(std::nullopt);
        body_.Invalidate();
    } else if (screen.x == lastAt_.x && screen.y == lastAt_.y) {
        return; // the poll ticks while the pointer rests
    }
    lastAt_ = screen;
    if (press_ == Press::Window) {
        SetCursor(LoadCursorW(nullptr, IDC_SIZEALL));
        MoveWindowTo(screen);
    } else if (pressedIcon_) {
        SetCursor(LoadCursorW(nullptr, IDC_HAND));
        if (onIconDrag)
            onIconDrag(*pressedIcon_, screen);
    }
}

// The window follows the pointer across displays, held at the grabbed point and inside the work area.
// On each it takes the size that screen leaves room for.
void SecondTray::MoveWindowTo(POINT screen)
{
    Screen on;
    if (!screenOf_(monitorAt_(screen), on))
        return;
    SecondTrayLayout layout = LayoutFor(on.work, on.scale);
    if (layout.cells.empty())
        return;
    const bool relaid = !SameShape(layout, layout_);
    layout_ = std::move(layout);
    body_.SetRadius(layout_.radius);
    const LONG w = ScreenPx(layout_.size.width, on.scale), h = ScreenPx(layout_.size.height, on.scale);
    RECT work = on.work;
    const LONG margin = ScreenPx(kSecondTrayMargin, on.scale);
    InflateRect(&work, -margin, -margin);
    // The pointer stays at the same share of the window, whatever its size there.
    const auto held = [](LONG at, LONG length, LONG now) { return LONG(std::lround(double(at) * now / std::max<LONG>(1, length))); };
    const LONG left = screen.x - held(pressAt_.x - pressRect_.left, pressRect_.right - pressRect_.left, w);
    const LONG top = screen.y - held(pressAt_.y - pressRect_.top, pressRect_.bottom - pressRect_.top, h);
    const LONG x = std::clamp(left, work.left, std::max(work.left, work.right - w));
    const LONG y = std::clamp(top, work.top, std::max(work.top, work.bottom - h));
    body_.Move(RECT{x, y, x + w, y + h}, true);
    if (relaid)
        body_.Invalidate();
    if (onMoved)
        onMoved();
}

void SecondTray::CommitPlace()
{
    const RECT at = body_.Rect();
    const HMONITOR monitor = monitorAt_(lastAt_); // where the pointer let go: the window is laid out for it
    Screen on;
    if (screenOf_(monitor, on)) {
        const auto display = std::ranges::find(displays_, monitor, &DisplayInfo::monitor);
        const POINT share = SecondTrayShare(on.work, at, ScreenPx(kSecondTrayMargin, on.scale));
        // An empty saved display follows the main one; it stays that way while moved on it.
        std::wstring id = display_;
        if (display != displays_.end())
            id = display->primary && display_.empty() ? std::wstring{} : display->id;
        if (onPlace && onPlace(id, share.x, share.y)) {
            display_ = std::move(id);
            placeX_ = share.x, placeY_ = share.y;
            work_ = on.work, scale_ = on.scale;
            return;
        }
    }
    RestoreLayout();
    body_.Move(pressRect_, true);
    if (onMoved)
        onMoved();
}

void SecondTray::Release(POINT screen)
{
    const Press press = press_;
    const bool moved = dragging_;
    const auto icon = pressedIcon_;
    const auto index = PressedIndex();
    Reset();
    if (press == Press::Window) {
        if (moved)
            CommitPlace();
        return;
    }
    if (!icon)
        return;
    if (moved) {
        if (onIconDrop)
            onIconDrop(*icon, screen);
        return;
    }
    if (index && HitAt(body_.ScreenToContent(screen)) == index && onClick) {
        const SecondTrayItem item = items_[*index]; // the click may refresh the list
        onClick(item, CellScreenRect(*index), press == Press::Right);
    }
}

void SecondTray::Reset()
{
    const bool held = press_ != Press::None;
    press_ = Press::None; // ReleaseCapture reports synchronously
    dragging_ = false;
    pressedIcon_.reset();
    const HWND hwnd = body_.Hwnd();
    KillTimer(hwnd, kDragTimer);
    if (held && GetCapture() == hwnd)
        ReleaseCapture();
    if (body_.Visible())
        body_.Invalidate();
}

void SecondTray::CancelInteraction()
{
    if (press_ == Press::None)
        return;
    const Press press = press_;
    const bool moved = dragging_;
    const RECT home = pressRect_;
    Reset();
    if (!moved)
        return;
    if (press == Press::Window) {
        RestoreLayout();
        body_.Move(home, true);
        if (onMoved)
            onMoved();
    } else if (press == Press::Icon && onIconDragCancel)
        onIconDragCancel();
}

void SecondTray::Hover(std::optional<size_t> hit)
{
    if (hit == hover_)
        return;
    hover_ = hit;
    HideTip();
    const TrayIcon* icon = hit && *hit < items_.size() ? items_[*hit].icon.get() : nullptr;
    if (onHover)
        onHover(icon && !icon->hostKey.empty() ? icon : nullptr, icon ? CellScreenRect(*hit) : RECT{});
    if (icon && !private_ && !icon->appTooltip && !icon->tip.empty())
        SetTimer(body_.Hwnd(), kTipTimer, UINT(design::kControlTooltipDelay), nullptr);
    if (body_.Visible())
        body_.Invalidate();
}

void SecondTray::ShowTip()
{
    if (!hover_ || *hover_ >= items_.size() || *hover_ >= layout_.cells.size() || !body_.Visible() || press_ != Press::None)
        return;
    tipText_ = TrayModel::Title(items_[*hover_].icon->tip);
    if (tipText_.empty())
        return;
    const float s = body_.Scale();
    const float text = dwrite_ ? MeasureUiText(dwrite_.get(), tipText_, design::kTypeFootnote * s, DWRITE_FONT_WEIGHT_MEDIUM) / s : 160.f;
    tipSize_ = D2D1::SizeF(std::clamp(std::ceil(text) + 2 * design::kControlTooltipPadX, 40.f, 320.f), design::kControlTooltipHeight);
    tipLight_ = TaskbarUsesLight();
    const RECT cell = CellScreenRect(*hover_), body = body_.Rect();
    const LONG w = ScreenPx(tipSize_.width, s), h = ScreenPx(tipSize_.height, s), gap = ScreenPx(design::kControlTooltipGap, s);
    POINT at{(cell.left + cell.right - w) / 2, body.top - h - gap};
    if (vertical_) {
        at = {body.right + gap, (cell.top + cell.bottom - h) / 2};
        if (at.x + w > work_.right)
            at.x = body.left - gap - w;
    } else if (at.y < work_.top) {
        at.y = body.bottom + gap;
    }
    at.x = std::clamp(at.x, work_.left, std::max(work_.left, work_.right - w));
    tip_.Show(RECT{at.x, at.y, at.x + w, at.y + h}, false, POINT{at.x + w / 2, at.y + h}, false);
    tip_.Invalidate();
}

void SecondTray::HideTip()
{
    KillTimer(body_.Hwnd(), kTipTimer);
    if (tip_.Visible())
        tip_.Hide(false);
}

bool SecondTray::Message(UINT m, WPARAM w, LPARAM l, LRESULT& result)
{
    const POINT pt{GET_X_LPARAM(l), GET_Y_LPARAM(l)};
    // The window moves under the pointer while it is dragged: ask for the pointer itself then.
    const auto screen = [&] {
        POINT at{};
        if (press_ == Press::Window && cursor_(at))
            return at;
        return body_.ContentToScreen(pt);
    };
    switch (m) {
    case WM_MOUSEMOVE:
        if (press_ == Press::Icon || press_ == Press::Window) {
            if (!(w & MK_LBUTTON))
                CancelInteraction();
            else
                Track(screen());
            return true;
        }
        if (press_ == Press::None) {
            if (!tracking_) {
                TRACKMOUSEEVENT track{sizeof(track), TME_LEAVE, body_.Hwnd(), 0};
                tracking_ = TrackMouseEvent(&track) != FALSE;
            }
            Hover(HitAt(pt));
        }
        return true;
    case WM_MOUSELEAVE:
        tracking_ = false;
        if (press_ == Press::None)
            Hover(std::nullopt);
        return true;
    case WM_LBUTTONDOWN:
        if (press_ == Press::None) {
            const auto hit = HitAt(pt);
            Begin(hit ? Press::Icon : Press::Window, hit, body_.ContentToScreen(pt));
        }
        return true;
    case WM_LBUTTONUP:
        if (press_ == Press::Icon || press_ == Press::Window) {
            const POINT at = screen();
            Track(at);
            Release(at);
        }
        return true;
    case WM_RBUTTONDOWN:
        if (press_ != Press::None)
            CancelInteraction();
        else if (const auto hit = HitAt(pt))
            Begin(Press::Right, hit, body_.ContentToScreen(pt));
        return true;
    case WM_RBUTTONUP:
        if (press_ == Press::Right)
            Release(body_.ContentToScreen(pt));
        return true;
    case WM_CAPTURECHANGED: CancelInteraction(); return true;
    case WM_CANCELMODE:
        // A finger moving up or down reads as a scroll to the surface: here it is the drag itself.
        if (!body_.TouchDown())
            CancelInteraction();
        return true;
    case WM_SETCURSOR: {
        POINT at{};
        const bool blank = cursor_(at) && !HitAt(body_.ScreenToContent(at));
        SetCursor(LoadCursorW(nullptr, dragging_ ? (press_ == Press::Window ? IDC_SIZEALL : IDC_HAND) : blank ? IDC_SIZEALL : IDC_ARROW));
        result = TRUE;
        return true;
    }
    case WM_TIMER:
        if (w == kTipTimer) {
            KillTimer(body_.Hwnd(), kTipTimer);
            ShowTip();
        } else if (w == kRefreshTimer) {
            if (onRefresh)
                onRefresh();
        } else if (w == kDragTimer) {
            // A non-activating window: off-window mouse messages can be withheld.
            POINT at{};
            if (keyDown_(VK_ESCAPE)) {
                CancelInteraction();
            } else if (cursor_(at)) {
                const bool released = !keyDown_(VK_LBUTTON);
                Track(at);
                if (released)
                    Release(at);
            }
        } else {
            return false;
        }
        result = 0;
        return true;
    default: return false;
    }
}

void SecondTray::PaintCell(Canvas& c, size_t i)
{
    const Theme& t = c.theme;
    const SecondTrayItem& item = items_[i];
    const TrayIcon& icon = *item.icon;
    const bool held = press_ != Press::None && PressedIndex() == i;
    const kit::State state = states_.Of(c, std::to_wstring(i), hover_ == i, held && !dragging_);
    const D2D1_RECT_F ir = layout_.icons[i];
    const float grow = std::clamp(layout_.spacing / 2 - 2, 2.f, 8.f);
    const D2D1_RECT_F plate = D2D1::RectF(ir.left - grow, ir.top - grow, ir.right + grow, ir.bottom + grow);
    if (state.hover > 0.001f || state.press > 0.001f)
        c.Fill(plate, 10, kit::Plate(t, state));
    const float cx = (ir.left + ir.right) / 2, cy = (ir.top + ir.bottom) / 2, side = ir.right - ir.left;
    // The icon being dragged leaves a faint place behind.
    const float opacity = held && dragging_ && press_ == Press::Icon ? kDragGhost : 1.f;
    const int px = int(std::lround(side * c.scale));
    c.BeginGroup(opacity, state.press > 0.01f ? kit::PressScale(state.press) : 1 + 0.1f * state.hover, cx, cy);
    if (icon.image) {
        const float dark = icon.inked ? c.DarkAt(ir) : 0.f, inked = !icon.inked ? 0.f : icon.inkedOnLight ? dark : 1 - dark;
        const std::wstring key = L"tray2|" + std::to_wstring(icon.imageVersion) + L"|" + std::to_wstring(px);
        if (inked < 0.999f)
            c.Image(key, *icon.image, ir, 1 - inked);
        if (inked > 0.001f)
            c.Image(key + L"|inked", *icon.inked, ir, inked);
    } else {
        const std::wstring title = TrayModel::Title(icon.tip);
        kit::IconPlaceholder(c, t, ir, std::nullopt, title.empty() ? L"?" : title);
    }
    c.EndGroup();
    if (item.running) { // the app has a window: a click brings it up
        const D2D1_COLOR_F ink = item.active ? t.text : t.subtext;
        const float away = kDotGap + kDot / 2 + 3; // beside the icon, however large the glass is made
        if (vertical_)
            c.Circle(std::max(ir.left - away, kDot), cy, kDot / 2, ink);
        else
            c.Circle(cx, std::min(ir.bottom + away, layout_.size.height - kDot), kDot / 2, ink);
    }
    if (item.badge > 0) {
        const auto r = SecondTrayBadgeRect(layout_, i, vertical_, kit::BadgeCountWidth(c, item.badge));
        // The kit centres a badge on its area's top right corner.
        kit::BadgeCount(c, t, D2D1::RectF(r.left, (r.top + r.bottom) / 2, (r.left + r.right) / 2, r.bottom), item.badge, kit::BadgeTone::Red);
    } else if (item.attention) {
        const float pulse = 0.72f + 0.28f * float(std::sin(c.now * 0.006));
        kit::BadgeDot(c, t, ir, kit::BadgeTone::Red, pulse, D2D1::RectF(0, 0, layout_.size.width, layout_.size.height));
        c.Continue();
    }
}

void SecondTray::Paint(Canvas& c)
{
    painted_.assign(items_.begin(), items_.begin() + ptrdiff_t(std::min(items_.size(), layout_.cells.size())));
    if (c.panel)
        c.Fill(D2D1::RectF(0, 0, layout_.size.width, layout_.size.height), layout_.radius, c.theme.panel);
    for (size_t i = 0; i < items_.size() && i < layout_.cells.size(); ++i)
        PaintCell(c, i);
}

} // namespace atrium
