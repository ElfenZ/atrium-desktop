// Resolve free widget positions within the display work area and obstacles.
#pragma once

#include <windows.h>

#include <algorithm>
#include <cmath>
#include <limits>
#include <optional>
#include <span>
#include <vector>

namespace atrium {

inline bool WidgetRectsOverlap(const RECT& a, const RECT& b) { return a.left < b.right && b.left < a.right && a.top < b.bottom && b.top < a.bottom; }

// The unblocked path is allocation-free and linear. When blocked, scan the union of forbidden
// Y intervals at each X boundary: a closest point is either at desired X or an obstacle edge.
inline RECT ClampWidgetRect(RECT work, RECT desired)
{
    const LONG w = desired.right - desired.left, h = desired.bottom - desired.top;
    const LONG x = std::clamp(desired.left, work.left, work.right - w);
    const LONG y = std::clamp(desired.top, work.top, work.bottom - h);
    return {x, y, x + w, y + h}; // caller has already checked that the footprint fits
}

inline std::optional<RECT> NearestWidgetRect(RECT work, RECT desired, std::span<const RECT> obstacles, bool sortedByTop = false)
{
    const LONG w = desired.right - desired.left, h = desired.bottom - desired.top;
    const LONG maxX = work.right - w, maxY = work.bottom - h;
    if (maxX < work.left || maxY < work.top)
        return {};
    const RECT clamped = ClampWidgetRect(work, desired);
    const LONG x = clamped.left, y = clamped.top;
    const auto rect = [w, h](LONG l, LONG t) { return RECT{l, t, l + w, t + h}; };
    if (std::ranges::none_of(obstacles, [&](const RECT& o) { return WidgetRectsOverlap(o, clamped); }))
        return clamped;
    std::vector<RECT> sorted;
    if (!sortedByTop) {
        sorted.assign(obstacles.begin(), obstacles.end());
        std::ranges::sort(sorted, {}, &RECT::top);
        obstacles = sorted;
    }
    std::optional<RECT> best;
    double cost = std::numeric_limits<double>::infinity();
    const auto scan = [&](LONG l) {
        const double dx = double(l) - desired.left;
        if (l < work.left || l > maxX || dx * dx >= cost)
            return;
        const auto offer = [&](LONG t) {
            if (t < work.top || t > maxY)
                return;
            const double dy = double(t) - desired.top;
            const double distance = dx * dx + dy * dy;
            if (distance < cost) {
                cost = distance;
                best = rect(l, t);
            }
        };
        LONG start = work.top;
        for (const RECT& o : obstacles) {
            if (l >= o.right || l + w <= o.left || o.bottom <= start)
                continue;
            const LONG end = std::min(maxY, o.top - h);
            if (end >= start)
                offer(std::clamp(y, start, end));
            start = std::max(start, o.bottom);
            if (start > maxY)
                return;
        }
        offer(std::clamp(y, start, maxY));
    };
    scan(x);
    for (const RECT& o : obstacles) {
        scan(o.left - w);
        scan(o.right);
    }
    return best;
}

// Lock unobstructed saved positions in priority order before moving any displaced widget.
inline std::vector<std::optional<RECT>> FitWidgetRects(RECT work, std::span<const RECT> wanted, std::vector<RECT> obstacles)
{
    std::vector<std::optional<RECT>> fitted(wanted.size());
    for (size_t i = 0; i < wanted.size(); ++i) {
        const RECT r = wanted[i];
        if (r.left >= work.left && r.top >= work.top && r.right <= work.right && r.bottom <= work.bottom &&
            std::ranges::none_of(obstacles, [&](const RECT& o) { return WidgetRectsOverlap(o, r); })) {
            fitted[i] = r;
            obstacles.push_back(r);
        }
    }
    for (size_t i = 0; i < wanted.size(); ++i) {
        if (fitted[i])
            continue;
        fitted[i] = NearestWidgetRect(work, wanted[i], obstacles);
        if (fitted[i])
            obstacles.push_back(*fitted[i]);
    }
    return fitted;
}

inline std::optional<RECT> PlaceWidgetRect(RECT work, RECT desired, std::span<const RECT> obstacles, float scale, bool snap)
{
    auto placed = NearestWidgetRect(work, desired, obstacles);
    // Collision resolution takes priority over magnetic spacing. This lets a widget sit exactly
    // against the safety margin if the user pushes into the obstacle.
    if (!placed || !snap || placed->left != desired.left || placed->top != desired.top)
        return placed;
    const LONG threshold = std::lround(12 * scale), gap = std::lround(16 * scale), margin = std::lround(24 * scale);
    const LONG w = desired.right - desired.left, h = desired.bottom - desired.top;
    LONG x = desired.left, y = desired.top, dx = threshold + 1, dy = threshold + 1;
    const auto offer = [](LONG anchor, LONG candidate, LONG origin, LONG& delta, LONG& output) {
        if (const LONG d = std::abs(anchor - origin); d < delta) {
            delta = d;
            output = candidate;
        }
    };
    const auto ox = [&](LONG anchor, LONG candidate) { offer(anchor, candidate, desired.left, dx, x); };
    const auto oy = [&](LONG anchor, LONG candidate) { offer(anchor, candidate, desired.top, dy, y); };
    ox(work.left + margin, work.left + margin);
    ox(work.right - margin - w, work.right - margin - w);
    oy(work.top + margin, work.top + margin);
    oy(work.bottom - margin - h, work.bottom - margin - h);
    for (const RECT& o : obstacles) {
        if (desired.bottom + threshold >= o.top && desired.top - threshold <= o.bottom) {
            ox(o.left - w, o.left - w - gap);
            ox(o.right, o.right + gap);
        }
        if (desired.right + threshold >= o.left && desired.left - threshold <= o.right) {
            oy(o.top - h, o.top - h - gap);
            oy(o.bottom, o.bottom + gap);
        }
        if (desired.right + gap + threshold >= o.left && desired.left - gap - threshold <= o.right) {
            oy(o.top, o.top);
            oy(o.bottom - h, o.bottom - h);
        }
        if (desired.bottom + gap + threshold >= o.top && desired.top - gap - threshold <= o.bottom) {
            ox(o.left, o.left);
            ox(o.right - w, o.right - w);
        }
    }
    for (auto [l, t] : {POINT{x, y}, POINT{x, desired.top}, POINT{desired.left, y}}) {
        const RECT candidate{l, t, l + w, t + h};
        if (l >= work.left && t >= work.top && candidate.right <= work.right && candidate.bottom <= work.bottom &&
            std::ranges::none_of(obstacles, [&](const RECT& o) { return WidgetRectsOverlap(o, candidate); }))
            return candidate;
    }
    return placed;
}

} // namespace atrium
