// Bottom-bar right-hand group layout: settings order to placement, divider clearance, hit boundaries.
#pragma once

#include <algorithm>
#include <functional>
#include <string>
#include <vector>

namespace atrium {

// The settings order reads left to right; placement starts at the right edge.
template<class Entries, class Id> void SortDockRightForPlacement(Entries& entries, const std::vector<std::wstring>& order, Id id)
{
    auto rank = [&](const auto& entry) { return std::ranges::find(order, std::invoke(id, entry)) - order.begin(); };
    std::ranges::sort(entries, [&](const auto& a, const auto& b) { return rank(a) > rank(b); });
}

// DESIGN.md §12: reserve groupSpacing on each side of the divider. Fit the
// clearance into the room left after both groups, before tightening either group.
inline int FitDockDividerGap(int requested, int room) { return std::min(requested, std::max(0, room / 2)); }

inline int DockHitBoundary(int slotRight, int gap) { return slotRight + (gap + 1) / 2; }

inline int TakeDockRightSlot(int& cursor, int width, int gap, bool enabled)
{
    if (!enabled)
        return cursor;
    cursor -= width;
    const int left = cursor;
    cursor -= gap;
    return left;
}

} // namespace atrium
