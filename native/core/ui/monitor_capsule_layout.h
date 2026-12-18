// The monitor capsule rows and columns: how readings split into one or two rows and share column widths.
#pragma once

#include <windows.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <optional>
#include <limits>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace atrium {

inline constexpr float kMonitorPadDip = 8.f;
inline constexpr float kMonitorLabelValueGapDip = 6.f;
inline constexpr float kMonitorColumnGapDip = 16.f;

inline float MonitorRowHeight(float font, bool stacked, float extra) { return std::ceil(font * (stacked ? 2.9f : 1.8f) + extra); }

inline float SmallerMonitorFont(float font) { return std::max(6.f, font - 1.f); }

inline std::wstring MonitorValueWithUnit(std::wstring_view value, std::wstring_view unit)
{
    if (unit.empty() || value == L"--")
        return std::wstring(value);
    const auto end = value.find_first_not_of(L"0123456789.,-");
    const bool spaced = end < value.size() && value[end] == L' ';
    return std::wstring(value.substr(0, end)) + (spaced ? L" " : L"") + std::wstring(unit);
}

// Common display widths in persisted metric order. These are not limits on the readings;
// exceptional values trim in place without moving any column.
// DirectWrite uses tabular figures for both measurement and paint.
template<class Measure> float MonitorReservedValueWidth(size_t metric, std::wstring_view unit, std::wstring_view networkUnit, Measure measure)
{
    float width = measure(std::wstring(L"--"));
    const auto reserve = [&](std::wstring_view text) { width = std::max(width, measure(MonitorValueWithUnit(text, unit))); };
    const auto automaticRate = [&] {
        reserve(L"1023 B/s");
        reserve(L"1023 KB/s");
        reserve(L"99.9 MB/s");
    };
    switch (metric) {
    case 0:
    case 1: reserve(L"100 °C"); break;
    case 3: reserve(L"100%"); [[fallthrough]];
    case 2:
    case 4: reserve(L"9999 RPM"); break;
    case 5:
    case 6: reserve(L"999.9 W"); break;
    case 7:
    case 8: automaticRate(); break;
    case 9:
    case 10: reserve(L"99.9 GiB"); break;
    case 12: reserve(L"9.99 GHz"); break;
    case 15:
    case 16:
        if (networkUnit == L"kb") {
            reserve(L"99999 KB/s");
            reserve(L"0 B/s");
        } else if (networkUnit == L"mb") {
            reserve(L"999.9 MB/s");
            reserve(L"0 B/s");
        } else
            automaticRate();
        break;
    default: reserve(L"100%"); break;
    }
    return width;
}

inline unsigned MonitorThresholdLevel(double value, double warning, double critical) { return value >= critical ? 2 : value >= warning ? 1 : 0; }

inline bool MonitorUsesDarkInk(bool darkRequested, bool lightRequested, float capsuleDarkPreference)
{
    return darkRequested || (!lightRequested && capsuleDarkPreference >= .5f);
}

struct MonitorRows {
    int columns{}, rows{};
    int first{}, second{}; // readings on each row: the second row starts at items[first]
};

// Automatic split (monitorCapsuleRowBreak empty): the enabled readings split in half, the first
// row taking the extra one when the count is odd.
inline MonitorRows SplitMonitorRows(int count, bool doubleRow)
{
    if (count == 0)
        return {};
    if (!doubleRow || count < 2)
        return MonitorRows{count, 1, count, 0};
    const int first = (count + 1) / 2;
    return MonitorRows{first, 2, first, count - first};
}

// Explicit break (monitorCapsuleRowBreak): `secondRowStart` is the index, among the enabled
// readings in display order, of the second row's first reading. None, or one that leaves the
// first row empty or the second row beyond the last reading, means a single row.
inline MonitorRows SplitMonitorRowsAt(int count, bool doubleRow, std::optional<int> secondRowStart)
{
    if (count == 0)
        return {};
    if (!doubleRow || count < 2 || !secondRowStart || *secondRowStart <= 0 || *secondRowStart >= count)
        return MonitorRows{count, 1, count, 0};
    return MonitorRows{std::max(*secondRowStart, count - *secondRowStart), 2, *secondRowStart, count - *secondRowStart};
}

// The rows for the persisted break setting: an empty breakId means the automatic split in half
// (SplitMonitorRows); a breakId names the reading that starts the second row (SplitMonitorRowsAt).
inline MonitorRows SplitMonitorRowsFor(std::wstring_view breakId, int count, bool doubleRow, std::optional<int> secondRowStart)
{
    return breakId.empty() ? SplitMonitorRows(count, doubleRow) : SplitMonitorRowsAt(count, doubleRow, secondRowStart);
}

// Index, among the enabled readings in display order, of the reading that starts the second row:
// `breakId` itself when enabled, else the first enabled reading after it in `order`. None when
// no enabled reading lies at or after it.
template<class Enabled> std::optional<int> MonitorSecondRowStart(const std::vector<std::wstring>& order, std::wstring_view breakId, Enabled&& enabled)
{
    if (breakId.empty())
        return std::nullopt;
    int enabledBefore = 0;
    bool atOrAfter = false;
    for (const auto& id : order) {
        if (id == breakId)
            atOrAfter = true;
        if (!enabled(id))
            continue;
        if (atOrAfter)
            return enabledBefore;
        ++enabledBefore;
    }
    return std::nullopt;
}

struct MonitorCellWidths {
    float label{}, value{};
};

struct MonitorColumn {
    float left{}, labelRight{}, valueLeft{}, right{};
    bool operator==(const MonitorColumn&) const = default;
};

struct MonitorColumns {
    std::vector<MonitorColumn> columns;
    float width{};
};

// Advance by shared column widths, never by the width of an individual reading. Each reading sits
// in the column of its own row's index: the column widths are the widest of both rows at that
// index, so the first row may be longer than the second.
inline MonitorColumns LayoutMonitorColumns(std::span<const MonitorCellWidths> items, MonitorRows rows, bool stacked, float pad,
                                           float limit = std::numeric_limits<float>::infinity())
{
    const int columns = rows.columns;
    if (!columns || rows.first <= 0 || rows.first != int(items.size()) - (rows.second > 0 ? rows.second : 0))
        return {};
    std::vector<MonitorCellWidths> widths(static_cast<size_t>(columns));
    for (size_t i = 0; i < items.size(); ++i) {
        const int column = i < size_t(rows.first) ? int(i) : int(i) - rows.first;
        if (column < 0 || column >= columns)
            return {};
        widths[size_t(column)].label = std::max(widths[size_t(column)].label, items[i].label);
        widths[size_t(column)].value = std::max(widths[size_t(column)].value, items[i].value);
    }
    const auto content = [stacked](MonitorCellWidths w) { return stacked ? std::max(w.label, w.value) : w.label + kMonitorLabelValueGapDip + w.value; };
    float total = 2 * pad + (columns - 1) * kMonitorColumnGapDip;
    for (const auto w : widths)
        total += content(w);
    // The caller tries smaller type before supplying a width limit. Scale the remaining
    // horizontal geometry together, so the gutters don't consume all of a narrow capsule.
    const float fit = std::min(1.f, limit / total);
    MonitorColumns out;
    float left = pad * fit;
    for (const auto w : widths) {
        const float right = left + content(w) * fit;
        const float labelRight = stacked ? right : left + w.label * fit;
        out.columns.push_back({left, labelRight, stacked ? left : labelRight + kMonitorLabelValueGapDip * fit, right});
        left = right + kMonitorColumnGapDip * fit;
    }
    out.width = total * fit;
    return out;
}

// Screen pixels in and out; offsets move inward, in monitor-local DIP (DESIGN.md §10).
struct MonitorPosition {
    bool right = false, top = false;
    double x = 0, y = 0;
};

inline LONG MonitorDip(double dip, UINT dpi) { return static_cast<LONG>(std::lround(dip * dpi / 96.0)); }
inline constexpr double kMonitorSafeDip = 8, kMonitorSnapDip = 12;

inline std::optional<RECT> PlaceMonitorCapsule(RECT work, RECT dock, LONG width, LONG height, bool right, double x, double y, UINT dpi, bool topAnchor = false,
                                               RECT menuBar = {}, std::span<const RECT> grid = {})
{
    const LONG gap = MonitorDip(kMonitorSafeDip, dpi);
    InflateRect(&work, -gap, -gap);
    if (width > work.right - work.left || height > work.bottom - work.top)
        return std::nullopt;
    const LONG left = right ? std::max(work.left, work.right - width - MonitorDip(x, dpi)) : std::min(work.right - width, work.left + MonitorDip(x, dpi));
    const LONG top = topAnchor ? std::min(work.bottom - height, work.top + MonitorDip(y, dpi)) : std::max(work.top, work.bottom - height - MonitorDip(y, dpi));
    std::vector<RECT> obstacles{dock, menuBar};
    obstacles.insert(obstacles.end(), grid.begin(), grid.end());
    std::vector<LONG> xs{left, work.left, work.right - width}, ys{top, work.top, work.bottom - height};
    for (auto& obstacle : obstacles) {
        if (IsRectEmpty(&obstacle))
            continue;
        InflateRect(&obstacle, gap, gap);
        xs.push_back(obstacle.left - width);
        xs.push_back(obstacle.right);
        ys.push_back(obstacle.top - height);
        ys.push_back(obstacle.bottom);
    }
    std::optional<RECT> best;
    double bestDistance = std::numeric_limits<double>::infinity();
    for (LONG xCandidate : xs)
        for (LONG yCandidate : ys) {
            const RECT candidate{xCandidate, yCandidate, xCandidate + width, yCandidate + height};
            if (candidate.left < work.left || candidate.right > work.right || candidate.top < work.top || candidate.bottom > work.bottom)
                continue;
            const double dx = double(candidate.left) - left, dy = double(candidate.top) - top;
            const double cost = dx * dx + dy * dy;
            if (cost >= bestDistance || std::ranges::any_of(obstacles, [&](const RECT& obstacle) {
                    RECT overlap{};
                    return IntersectRect(&overlap, &candidate, &obstacle) != FALSE;
                }))
                continue;
            best = candidate;
            bestDistance = cost;
        }
    return best;
}

inline std::optional<MonitorPosition> MonitorPositionForDrag(RECT work, RECT desired, UINT dpi)
{
    InflateRect(&work, -MonitorDip(kMonitorSafeDip, dpi), -MonitorDip(kMonitorSafeDip, dpi));
    const LONG w = desired.right - desired.left, h = desired.bottom - desired.top;
    if (w > work.right - work.left || h > work.bottom - work.top)
        return std::nullopt;
    const LONG left = std::clamp(desired.left, work.left, work.right - w);
    const LONG top = std::clamp(desired.top, work.top, work.bottom - h);
    const LONG l = left - work.left, r = work.right - left - w;
    const LONG t = top - work.top, b = work.bottom - top - h;
    const auto inset = [dpi](LONG distance) { return distance <= MonitorDip(kMonitorSnapDip, dpi) ? 0.0 : std::min(5000.0, distance * 96.0 / dpi); };
    return MonitorPosition{r < l, t < b, inset(std::min(l, r)), inset(std::min(t, b))};
}

} // namespace atrium
