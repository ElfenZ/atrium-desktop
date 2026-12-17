// Two-layer layout computation for Spotlight.
#include "ui/spotlight_layout.h"

#include <algorithm>

namespace atrium::spotlight {

ContentLayout MeasureContent(std::span<const Row> rows, bool hasResults, float maxListH)
{
    ContentLayout out;
    out.footer = hasResults;
    out.rowTops.reserve(rows.size());
    float y = 0.f;
    for (const Row& r : rows) {
        out.rowTops.push_back(y);
        y += r.header ? kHeaderH : kRowH;
    }
    out.contentH = y;
    if (rows.empty())
        return out;
    const float footerH = hasResults ? kFooterH : 0.f;
    out.targetH = kFieldH + 2.f * kListPad + std::min(out.contentH, maxListH) + footerH;
    out.viewH = std::min(maxListH, std::max(0.f, out.targetH - kFieldH - 2.f * kListPad - footerH));
    out.maxScroll = std::max(0.f, out.contentH - out.viewH);
    return out;
}

FrameLayout Frame(const ContentLayout& content, float w, float shownH)
{
    const float footerH = content.footer ? kFooterH : 0.f;
    FrameLayout f;
    f.listTop = kFieldH + kListPad;
    f.listBottom = std::max(f.listTop, shownH - footerH - kListPad);
    f.footerTop = content.footer ? std::max(kFieldH, shownH - kFooterH) : shownH;
    f.plateRight = content.maxScroll > 1.f ? (w - 16.f) : (w - kRowInset);
    return f;
}

} // namespace atrium::spotlight
