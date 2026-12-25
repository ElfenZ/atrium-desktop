// Stable popup viewport: arrivals move cards instead of resizing their glass window.
#pragma once

#include "bar_edge.h"
#include "notice.h"

#include <shellapi.h>
#include <windows.h>
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <optional>
#include <string>

namespace atrium::notification {

// Cards (DIP): with the message, and the one-line card shown while details are off.
inline constexpr float kDetailWidth = 320, kDetailHeight = 88, kCompactWidth = 280, kCompactHeight = 56;
// The icon and the text start at the same place in both.
inline constexpr float kCardIconLeft = 14, kCardIconSize = 32, kCardTextLeft = kCardIconLeft + kCardIconSize + 10, kCardPlainLeft = 16;
inline constexpr float kCardTimeRight = 42; // the close button keeps the card's right end

// The one-line card says who, never what: the app, and the conversation only when its source
// named it (a title is never taken for a sender).
inline std::wstring CompactLabel(const Notice& n, bool identityAllowed)
{
    std::wstring label = n.app.empty() ? std::wstring(L"Atrium") : n.app;
    if (identityAllowed && !n.conversationName.empty() && n.conversationName != label)
        label += L" \u00B7 " + n.conversationName;
    std::ranges::replace_if(label, [](wchar_t ch) { return ch < L' ' || ch == 0x2028 || ch == 0x2029; }, L' ');
    return label;
}

// The detailed card's first line. Without its icon the card still names the app.
inline std::wstring CardHeading(const Notice& n, bool showIcon)
{
    const std::wstring app = n.app.empty() ? std::wstring(L"Atrium") : n.app;
    if (n.title.empty())
        return app;
    return showIcon || n.title == app ? n.title : app + L" \u00B7 " + n.title;
}

// The detailed card's texts. A textless fallback names the app and says what happened under it;
// an empty message leaves the heading alone on the card.
struct CardLines {
    std::wstring heading, message;
};
inline CardLines DetailLines(const Notice& n, bool showIcon)
{
    if (n.flashFallback && n.body.empty())
        return {n.app.empty() ? std::wstring(L"Atrium") : n.app, n.title};
    return {CardHeading(n, showIcon), n.body};
}

struct PopupLayout {
    RECT rect;
    float viewHeight, contentHeight;
    float contentTop; // notification centre reserves its control capsule above the cards
};

// A column in a corner of the work area, its full height: the newest card at the corner. The
// notification centre's controls are at the corner's end (above the cards at the top, below them
// at the bottom), so scrolling never hides them.
inline PopupLayout CornerLayout(const RECT& work, float scale, float width, float card, float gap, float edge, size_t count, float controls, bool left,
                                bool bottom)
{
    const int availableW = std::max(1L, work.right - work.left), availableH = std::max(1L, work.bottom - work.top);
    const int margin = std::clamp(int(std::lround(edge * scale)), 0, (std::min(availableW, availableH) - 1) / 2);
    const int w = std::clamp(int(std::lround(width * scale)), 1, availableW - 2 * margin);
    const int h = availableH - 2 * margin;
    const LONG x = left ? work.left + margin : work.right - margin - w, top = work.top + margin;
    const float reserved = std::min(controls, float(h) / scale);
    return {{x, top, x + w, top + h}, float(h) / scale - reserved, count ? float(count) * card + float(count - 1) * gap : 0.f, bottom ? 0.f : reserved};
}

inline PopupLayout TopRightLayout(const RECT& work, float scale, float width, float card, float gap, float edge, size_t count, float controls = 0)
{
    return CornerLayout(work, scale, width, card, gap, edge, count, controls, false, false);
}

// Centre a popup on the clicked bell along the bar, retaining PopupRect's monitor margins.
inline RECT AtBell(RECT button, RECT bell, RECT work, BarEdge edge, LONG margin)
{
    const LONG w = button.right - button.left, h = button.bottom - button.top;
    if (w <= 0 || h <= 0 || work.right - work.left < w + 2 * margin || work.bottom - work.top < h + 2 * margin)
        return {};
    if (Vertical(edge)) {
        const LONG y = std::clamp(bell.top + (bell.bottom - bell.top - h) / 2, work.top + margin, work.bottom - margin - h);
        button.top = y;
        button.bottom = y + h;
    } else {
        const LONG x = std::clamp(bell.left + (bell.right - bell.left - w) / 2, work.left + margin, work.right - margin - w);
        button.left = x;
        button.right = x + w;
    }
    return button;
}

// A corner centre uses a full-height scrolling window. Keep its far end clear of the button,
// even when a long list is open. If its own controls are here already, use those instead.
inline bool ReserveQuickClear(RECT& work, RECT column, RECT button, bool bottom, LONG minimumHeight, LONG gap)
{
    if (button.right + gap <= column.left || button.left - gap >= column.right || button.bottom + gap <= column.top || button.top - gap >= column.bottom)
        return true;
    if (bottom) {
        if (column.bottom - button.bottom < minimumHeight + gap)
            return false;
        work.top = button.bottom;
    } else {
        if (button.top - column.top < minimumHeight + gap)
            return false;
        work.bottom = button.top;
    }
    return true;
}

// The second tray while it is on screen: new cards pop up beside it.
struct TrayAnchor {
    RECT tray{}; // screen px
    bool vertical = false;
    bool operator==(const TrayAnchor& o) const { return EqualRect(&tray, &o.tray) && vertical == o.vertical; }
};

enum class Side { Left, Right, Above, Below }; // where the cards go, seen from the tray

struct BesideFlow {
    Side side = Side::Above;
    bool up = true; // the next cards go above the first one
    bool operator==(const BesideFlow&) const = default;
};

struct BesideLayout {
    RECT rect{};
    BesideFlow flow;
    float viewHeight = 0, contentTop = 0;
};

// Beside a row: above or below it; beside a column: left or right; the side with more of the screen.
// Where neither takes a card, the other two sides; where none does, nothing (the usual place). The
// rectangle is in the tray's work area and never over the tray. Sizes in DIP: `peek` is what a stack
// takes beyond its front card, `controls` the capsule's room, `column` a full-height list whose first
// card stands by the tray.
inline std::optional<BesideLayout> BesideTray(const TrayAnchor& anchor, const RECT& work, float scale, float width, float card, float peek, float controls,
                                              bool column, float gapDip)
{
    const RECT& t = anchor.tray;
    const auto px = [scale](float dip) { return LONG(std::lround(dip * scale)); };
    const LONG margin = px(8), gap = px(gapDip), w = px(width), least = px(card + controls);
    const RECT in{work.left + margin, work.top + margin, work.right - margin, work.bottom - margin};
    if (in.right - in.left < w || in.bottom - in.top < least)
        return std::nullopt;
    const LONG left = t.left - gap - in.left, right = in.right - t.right - gap, above = t.top - gap - in.top, below = in.bottom - t.bottom - gap;
    const auto across = [&]() -> std::optional<Side> {
        return std::max(left, right) < w ? std::nullopt : std::optional(left > right ? Side::Left : Side::Right);
    };
    const auto along = [&]() -> std::optional<Side> {
        return std::max(above, below) < least ? std::nullopt : std::optional(below > above ? Side::Below : Side::Above);
    };
    std::optional<Side> side = anchor.vertical ? across() : along();
    if (!side)
        side = anchor.vertical ? along() : across();
    if (!side)
        return std::nullopt;

    BesideLayout out;
    out.flow.side = *side;
    const bool stacked = *side == Side::Above || *side == Side::Below;
    const LONG cx = t.left + (t.right - t.left) / 2, cy = t.top + (t.bottom - t.top) / 2;
    // Beside a column the cards start level with it and grow towards the farther end of the screen.
    out.flow.up = stacked ? *side == Side::Above : cy >= (work.top + work.bottom) / 2;
    const bool up = out.flow.up;
    const LONG x = stacked ? std::clamp(cx - w / 2, in.left, in.right - w) : *side == Side::Left ? t.left - gap - w : t.right + gap;
    const LONG room = stacked ? (up ? above : below) : in.bottom - in.top;
    LONG top, bottom;
    if (column) {
        if (stacked)
            top = up ? in.top : t.bottom + gap, bottom = up ? t.top - gap : in.bottom;
        else if (up)
            top = in.top, bottom = std::clamp(cy + px(card / 2 + controls), in.top + least, in.bottom);
        else
            top = std::clamp(cy - px(card / 2 + controls), in.top, in.bottom - least), bottom = in.bottom;
        out.viewHeight = float(bottom - top) / scale - controls;
    } else {
        out.viewHeight = std::min(card + peek, std::max(card, float(room) / scale - controls));
        const LONG h = std::min(px(out.viewHeight + controls), in.bottom - in.top);
        if (stacked)
            top = up ? t.top - gap - h : t.bottom + gap;
        else // the front card level with the tray
            top = std::clamp(cy - px(up ? out.viewHeight - card / 2 : controls + card / 2), in.top, in.bottom - h);
        bottom = top + h;
    }
    out.rect = {x, top, x + w, bottom};
    out.contentTop = up ? 0 : controls;
    return out;
}

// Where a card starts from as it arrives: `by` DIP towards the tray.
inline POINTF EnterFrom(Side side, float by)
{
    switch (side) {
    case Side::Left: return {by, 0};
    case Side::Right: return {-by, 0};
    case Side::Above: return {0, by};
    default: return {0, -by};
    }
}

inline float CardTop(size_t index, float card, float gap, float scroll) { return float(index) * (card + gap) - scroll; }

inline bool AcceptsNotificationPopup(QUERY_USER_NOTIFICATION_STATE state, bool fullScreenInFront, bool notifyFullscreen, bool gameInFront)
{
    switch (state) {
    case QUNS_ACCEPTS_NOTIFICATIONS:
    case QUNS_APP:
    case QUNS_BUSY: return !fullScreenInFront || (notifyFullscreen && !gameInFront);
    case QUNS_QUIET_TIME:
    case QUNS_RUNNING_D3D_FULL_SCREEN:
    case QUNS_PRESENTATION_MODE:
    case QUNS_NOT_PRESENT:
    default: return false;
    }
}

inline bool MatchesRecentFlashFallback(const Notice& placeholder, const Notice& detail, ULONGLONG windowMs)
{
    return placeholder.flashFallback && !detail.flashFallback && placeholder.source == detail.source && detail.pid != 0 && placeholder.pid == detail.pid &&
           detail.time >= placeholder.time && detail.time - placeholder.time <= windowMs;
}

bool HasExternalId(const Notice& notice, uint32_t externalId);
void AddExternalId(Notice& notice, uint32_t externalId);
// True when `existing` should be removed by `withdrawal` (`unread == false`).
// For `externalId != 0`, removes that id from `existing.externalIds` and returns true only once none remain.
bool WithdrawNotice(Notice& existing, const Notice& withdrawal);

} // namespace atrium::notification
