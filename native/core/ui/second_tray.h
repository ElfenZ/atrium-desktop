// The second tray: the user's chosen live tray icons on their own topmost piece of glass, in a row
// or a column, anywhere on a screen (settings secondTray*, materialSecondTray). A drag on an icon
// moves the icon (to another tray region); a drag on the glass around the icons moves the window.
// Also the insertion mark every tray drop target shares.
#pragma once

#include "notice_coverage.h"
#include "settings.h"
#include "shell/displays.h"
#include "shell/tray_model.h"
#include "tray_pin_identity.h"
#include "ui/kit.h"
#include "ui/surface.h"

#include <algorithm>
#include <cmath>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace atrium {

inline constexpr float kSecondTrayCell = 36, kSecondTrayMinCell = 24, kSecondTrayIcon = 20;
inline constexpr float kSecondTrayPadAlong = 10, kSecondTrayPadAcross = 6; // the glass around the icons: what moves the window
inline constexpr float kSecondTrayMargin = 8;                               // kept from the work area's edges
// Shrunk cells would let a number cover its icon, so there it gets room of its own. A row's cells
// stay wide enough that two "99+" side by side keep apart.
inline constexpr float kSecondTrayRowMinCell = 32, kSecondTrayBadgeMaxW = 30, kSecondTrayBadgeOverlap = 4;

struct SecondTrayLayout {
    D2D1_SIZE_F size{};
    std::vector<D2D1_RECT_F> cells, icons; // a cell holds its icon and, when shrunk, its number's room
    bool compact = false;
};

// `room`: DIP available along the row (or column). Sixteen icons shrink their cells to stay on a
// short screen rather than leave it.
inline SecondTrayLayout LayoutSecondTray(size_t count, bool vertical, float room)
{
    SecondTrayLayout out;
    if (!count)
        return out;
    const float floor = vertical ? kSecondTrayMinCell : kSecondTrayRowMinCell;
    const float cell = std::clamp((room - 2 * kSecondTrayPadAlong) / float(count), floor, kSecondTrayCell);
    out.compact = cell < kSecondTrayCell;
    const float side = std::min(kSecondTrayIcon, cell - 4), air = (cell - side) / 2;
    // The room is kept while the cells are shrunk, numbers or not: an arriving message moves nothing.
    float lane = 0;
    if (out.compact)
        lane = std::max(0.f, vertical ? air + side - kSecondTrayBadgeOverlap + kSecondTrayBadgeMaxW - cell :
                                        design::kControlBadgeHeight - kSecondTrayBadgeOverlap - air);
    const float along = 2 * kSecondTrayPadAlong + float(count) * cell, across = 2 * kSecondTrayPadAcross + cell + lane;
    out.size = D2D1::SizeF(vertical ? across : along, vertical ? along : across);
    for (size_t i = 0; i < count; ++i) {
        const float a = kSecondTrayPadAlong + float(i) * cell, b = kSecondTrayPadAcross;
        out.cells.push_back(vertical ? D2D1::RectF(b, a, b + cell + lane, a + cell) : D2D1::RectF(a, b, a + cell, b + cell + lane));
        const float x = (vertical ? b : a) + air, y = vertical ? a + air : b + lane + air;
        out.icons.push_back(D2D1::RectF(x, y, x + side, y + side));
    }
    return out;
}

// Where a number `width` wide goes in a shrunk cell: beside the icon in a column, above it in a row,
// over no more than the icon's edge.
inline D2D1_RECT_F SecondTrayBadgeRect(const SecondTrayLayout& layout, size_t i, bool vertical, float width)
{
    const auto &cell = layout.cells[i], &icon = layout.icons[i];
    const float h = design::kControlBadgeHeight;
    const float x = vertical ? icon.right - kSecondTrayBadgeOverlap : (cell.left + cell.right - width) / 2;
    const float y = vertical ? cell.top + 1 : icon.top + kSecondTrayBadgeOverlap - h;
    return D2D1::RectF(x, y, x + width, y + h);
}

// The saved place is a share (thousandths) of the free room in the work area, so it keeps its side
// and proportion on another resolution. Screen px.
inline RECT PlaceSecondTray(RECT work, LONG width, LONG height, int x, int y, LONG margin)
{
    InflateRect(&work, -margin, -margin);
    const LONG freeW = std::max<LONG>(0, work.right - work.left - width), freeH = std::max<LONG>(0, work.bottom - work.top - height);
    const LONG left = work.left + LONG(std::lround(double(freeW) * std::clamp(x, 0, 1000) / 1000.0));
    const LONG top = work.top + LONG(std::lround(double(freeH) * std::clamp(y, 0, 1000) / 1000.0));
    return {left, top, left + width, top + height};
}

inline POINT SecondTrayShare(RECT work, RECT placed, LONG margin)
{
    InflateRect(&work, -margin, -margin);
    const LONG freeW = work.right - work.left - (placed.right - placed.left), freeH = work.bottom - work.top - (placed.bottom - placed.top);
    const auto share = [](LONG at, LONG room) { return room > 0 ? std::clamp(int(std::lround(double(at) * 1000.0 / room)), 0, 1000) : 0; };
    return {share(placed.left - work.left, freeW), share(placed.top - work.top, freeH)};
}

// The same live registration, through a re-read of the tray. Without the shell identity the strict
// test needs, every identifying field has to agree.
inline bool SameLiveTrayIcon(const TrayIcon& a, const TrayIcon& b)
{
    if (tray::SameTrayRegistration(a, b))
        return true;
    return !a.shell.Valid() && a.exe == b.exe && a.hostKey == b.hostKey && a.recordId == b.recordId && a.pid == b.pid && a.runtimeId == b.runtimeId &&
           a.packageFamily == b.packageFamily;
}

// Where a dragged icon would be inserted among `cells` (in reading order): before the first cell
// whose middle is past the pointer.
inline size_t TrayInsertionIndex(const std::vector<D2D1_RECT_F>& cells, bool vertical, D2D1_POINT_2F at)
{
    for (size_t i = 0; i < cells.size(); ++i) {
        const auto& r = cells[i];
        if (vertical ? at.y < (r.top + r.bottom) / 2 : at.x < (r.left + r.right) / 2)
            return i;
    }
    return cells.size();
}

// The hidden panel's list: the tray as read, its hidden icons in their saved order, without those
// the second tray holds. The pointers are into `icons`.
inline std::vector<TrayIcon> ArrangeTrayPanel(const std::vector<TrayIcon>& icons, const std::vector<const TrayIcon*>& hidden,
                                              const std::vector<const TrayIcon*>& second)
{
    std::vector<TrayIcon> out;
    size_t next = 0;
    for (const TrayIcon& icon : icons) {
        if (std::ranges::find(second, &icon) != second.end())
            continue;
        const bool isHidden = std::ranges::find(hidden, &icon) != hidden.end();
        out.push_back(isHidden && next < hidden.size() ? *hidden[next++] : icon);
    }
    return out;
}

// One icon shows one number, made by its tasks or by its tray registration, not by both: 1 and 1 is
// painted as "1". Only one source that reaches the painted number may vouch for notices.
struct TrayBadgeSource {
    int count = 0;       // the number this source makes on its own
    bool vouches = false; // it stands for at least one notice
};

inline std::optional<size_t> WinningBadgeSource(int painted, const std::vector<TrayBadgeSource>& sources)
{
    if (painted > 0)
        for (size_t i = 0; i < sources.size(); ++i)
            if (sources[i].count == painted && sources[i].vouches)
                return i;
    return std::nullopt;
}

// The mark under a tray drag: an accent line where the icon would go, or the reason it cannot.
// Click-through and never activated.
class TrayDropMarker {
public:
    explicit TrayDropMarker(HINSTANCE instance);
    void Line(RECT screen);
    void Reject(POINT pointer, const std::wstring& reason);
    void Flash(POINT pointer, const std::wstring& reason); // a drop that failed: said, then gone
    void Hide();
    bool Visible() const { return surface_.Visible(); }
    bool Rejecting() const { return surface_.Visible() && !reason_.empty(); }

private:
    friend struct SecondTrayTestAccess;
    static constexpr UINT_PTR kFlashTimer = 0x5D01;
    void Show(RECT rect);
    Surface surface_;
    winrt::com_ptr<IDWriteFactory> dwrite_;
    std::wstring reason_;
    D2D1_SIZE_F size_{};
};

struct SecondTrayItem {
    std::shared_ptr<const TrayIcon> icon;
    int badge = 0; // the unread number it shows (0: none)
    bool attention = false, running = false, active = false;
    HWND window = nullptr;            // the app's window a click brings up; null: the tray's own action
    std::vector<std::pair<std::wstring, int>> tasks; // the taskbar items it stands in for, each with its own number
};

struct SecondTrayDrop {
    size_t index = 0; // before this shown item; items.size(): at the end
    RECT line{};      // screen px
};

class SecondTray {
public:
    explicit SecondTray(HINSTANCE instance);
    ~SecondTray();
    SecondTray(const SecondTray&) = delete;
    SecondTray& operator=(const SecondTray&) = delete;

    // Shown while it has items and `covered` is false; hidden otherwise, keeping its place.
    void Update(const Settings& settings, std::vector<SecondTrayItem> items, const std::vector<DisplayInfo>& displays, bool covered);
    // It takes an icon over only once a frame with it was presented: the items of that frame that are
    // still listed, with the numbers painted in it. Empty while hidden or after a lost device.
    std::vector<SecondTrayItem> PresentedItems() const;
    bool Holds(const TrayIcon& icon) const;
    bool Shown() const { return !PresentedItems().empty(); }
    // Where the slot standing in for this taskbar item is (screen px).
    std::optional<RECT> SlotOf(const std::wstring& task) const;
    bool Visible() const { return body_.Visible(); }
    RECT Bounds() const { return body_.Visible() ? body_.Rect() : RECT{}; }
    HWND Hwnd() const { return body_.Hwnd(); }
    const std::vector<SecondTrayItem>& Items() const { return items_; }
    std::optional<SecondTrayDrop> DropAt(POINT screen) const;
    void CancelInteraction();

    std::function<void(const SecondTrayItem&, RECT cell, bool right)> onClick;
    std::function<void(const TrayIcon&, POINT screen)> onIconDrag;
    std::function<void(const TrayIcon&, POINT screen)> onIconDrop;
    std::function<void()> onIconDragCancel;
    std::function<bool(const std::wstring& display, int x, int y)> onPlace; // false: not saved, it goes back
    std::function<void(const TrayIcon*, RECT cell)> onHover;
    std::function<void()> onPresentedChanged; // what it holds changed (from inside a paint: defer any work)
    std::function<void()> onRefresh; // once a second while it has items (something may cover or uncover it)

private:
    friend struct SecondTrayTestAccess;
    enum class Press { None, Icon, Window, Right };
    static constexpr UINT_PTR kDragTimer = 1, kTipTimer = 2, kRefreshTimer = 3;
    bool Message(UINT m, WPARAM w, LPARAM l, LRESULT& result);
    void Paint(Canvas& c);
    void PaintCell(Canvas& c, size_t i);
    std::optional<size_t> HitAt(POINT content) const;
    std::optional<size_t> PressedIndex() const;
    RECT CellScreenRect(size_t i) const;
    void Begin(Press press, std::optional<size_t> hit, POINT screen);
    void Track(POINT screen);
    void MoveWindowTo(POINT screen);
    void CommitPlace();
    void Release(POINT screen);
    void Reset();
    void Hover(std::optional<size_t> hit);
    void ShowTip();
    void HideTip();
    void Arrange(bool repaint);
    void Hide();

    Surface body_, tip_;
    winrt::com_ptr<IDWriteFactory> dwrite_;
    kit::States states_;
    std::vector<SecondTrayItem> items_;
    std::vector<SecondTrayItem> painted_, presented_; // the frame being presented, and the one on screen
    SecondTrayLayout layout_;
    std::vector<DisplayInfo> displays_;
    std::wstring display_; // the saved place (settings secondTray*)
    int placeX_ = 500, placeY_ = 850;
    bool vertical_ = false, covered_ = false;
    double cornerRadius_ = 30;
    RECT work_{};
    float scale_ = 1;
    bool tracking_ = false, private_ = false;
    std::optional<size_t> hover_;
    Press press_ = Press::None;
    bool dragging_ = false;
    POINT lastAt_{}; // the pointer at the last drag step
    std::shared_ptr<const TrayIcon> pressedIcon_;
    POINT pressAt_{};
    RECT pressRect_{};
    std::wstring tipText_;
    D2D1_SIZE_F tipSize_{};
    bool tipLight_ = false;
    // The pointer and its buttons; a test drives them without moving the real cursor.
    std::function<bool(POINT&)> cursor_;
    std::function<bool(int)> keyDown_;
};

} // namespace atrium
