// Sidebar painting: glass animation, section headers, splitters, clipboard cards, recent rows and shelf empty state.
#include "ui/sidebar.h"

#include "localization.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace atrium {

namespace {

constexpr float kChevronAngleCollapsed = -std::numbers::pi_v<float> / 2.f;

const wchar_t* SectionTitle(sidebar::Section sec)
{
    switch (sec) {
    case sidebar::Section::Clipboard: return Tr(L"Clipboard");
    case sidebar::Section::Recent: return Tr(L"Recent files");
    case sidebar::Section::Shelf: return Tr(L"Shelf");
    }
    return L"";
}

Icon ClipKindIcon(clipboard::ItemKind kind)
{
    if (kind == clipboard::ItemKind::Image)
        return Icon::Photo;
    if (kind == clipboard::ItemKind::Files)
        return Icon::File;
    return Icon::Note;
}

} // namespace

void Sidebar::Paint(Canvas& c)
{
    const Theme& t = c.theme;
    const float dt = static_cast<float>(std::clamp(c.now - lastPaint_, 0.0, 100.0));
    lastPaint_ = c.now;

    bool animating = false;
    if (retracting_) {
        const float u = static_cast<float>(std::clamp((c.now - animStartMs_) / kCloseMs, 0.0, 1.0));
        animValue_ = animStart_ * (1.f - motion::EaseOut(u));
        if (u >= 1.f || animValue_ <= 0.005f) {
            PublishGlass((onLeft_ ? -1.f : 1.f) * kSlideDip, 0.f, false);
            // Hidden after this frame, not inside it: hiding releases the device the frame is drawing with.
            SetTimer(surface_.Hwnd(), kFinishCloseTimer, 0, nullptr);
            return;
        }
        animating = true;
    } else if (animValue_ < 0.999f) {
        const float u = static_cast<float>(std::clamp((c.now - animStartMs_) / kOpenMs, 0.0, 1.0));
        animValue_ = animStart_ + (1.f - animStart_) * motion::EaseOut(u);
        if (u >= 1.f)
            animValue_ = 1.f;
        else
            animating = true;
    }
    if (animating)
        c.Continue();

    for (size_t i = 0; i < sidebar::kSectionCount; ++i) {
        const float maxS = MaxScroll(i);
        scrollTarget_[i] = std::clamp(scrollTarget_[i], 0.f, maxS);
        if (scrollDraggingSec_ != static_cast<int>(i) && std::abs(scroll_[i] - scrollTarget_[i]) > 0.25f) {
            scroll_[i] = motion::Approach(scroll_[i], scrollTarget_[i], dt, 45.f);
            if (std::abs(scroll_[i] - scrollTarget_[i]) <= 0.25f)
                scroll_[i] = scrollTarget_[i];
            else
                c.Continue();
        } else {
            scroll_[i] = std::clamp(scrollDraggingSec_ == static_cast<int>(i) ? scroll_[i] : scrollTarget_[i], 0.f, maxS);
        }
    }

    const float slideX = (onLeft_ ? -1.f : 1.f) * kSlideDip * (1.f - animValue_);
    PublishGlass(slideX, animValue_, animating);

    c.BeginGroup(animValue_, 1.f, 0.f, 0.f, slideX, 0.f);
    if (c.panel)
        c.Fill(D2D1::RectF(panelLeft_, 0.f, panelLeft_ + w_, h_), radius_, t.panel);

    headerActionRects_ = {};
    clipEmptyActionRect_.reset();

    for (size_t i = 0; i < sidebar::kSectionCount; ++i) {
        const auto& sr = layout_.sections[i];
        if (!sr.visible)
            continue;
        const auto sec = static_cast<sidebar::Section>(i);
        PaintSectionHeader(c, t, sec);
        if (sr.collapsed || sr.body.bottom - sr.body.top <= 1.f)
            continue;
        if (sec == sidebar::Section::Clipboard)
            PaintClipboardBody(c, t, sr.body);
        else if (sec == sidebar::Section::Recent)
            PaintRecentBody(c, t, sr.body);
        else
            PaintShelfBody(c, t, sr.body);
    }
    PaintSplitters(c, t);
    c.EndGroup();
}

void Sidebar::PaintSectionHeader(Canvas& c, const Theme& t, sidebar::Section sec)
{
    const size_t i = static_cast<size_t>(sec);
    const D2D1_RECT_F& r = layout_.sections[i].header;
    const bool collapsed = layout_.sections[i].collapsed;
    const float midY = (r.top + r.bottom) * 0.5f;

    const std::wstring title = SectionTitle(sec);
    const size_t count = sec == sidebar::Section::Clipboard ? clipSnap_.items.size() : sec == sidebar::Section::Recent ? recentEntries_.size() : 0u;
    const std::wstring countStr = std::to_wstring(count);
    const float titleW = c.TextWidth(title, design::kTypeFootnote, DWRITE_FONT_WEIGHT_SEMI_BOLD);
    const float countW = c.TextWidth(countStr, design::kTypeFootnote);

    const kit::State hdrState = states_.Of(c, L"hdr:" + std::to_wstring(i), headerHover_ == static_cast<int>(i));
    const D2D1_COLOR_F titleColor = kit::Mix(t.subtext, t.text, hdrState.hover);
    c.Text(title, D2D1::RectF(r.left, r.top, r.left + titleW + 2.f, r.bottom), design::kTypeFootnote, titleColor, DWRITE_FONT_WEIGHT_SEMI_BOLD);
    c.Text(countStr, D2D1::RectF(r.left + titleW + design::kSpaceXs, r.top, r.left + titleW + design::kSpaceXs + countW + 2.f, r.bottom), design::kTypeFootnote,
           t.faint);

    const float chevLeft = r.right - design::kIconSmBox;
    const D2D1_RECT_F chevRect = D2D1::RectF(chevLeft, midY - design::kIconSmBox * 0.5f, r.right, midY + design::kIconSmBox * 0.5f);
    const float chevCx = (chevRect.left + chevRect.right) * 0.5f;
    const float chevCy = (chevRect.top + chevRect.bottom) * 0.5f;
    c.BeginGroup(1.f, 1.f, chevCx, chevCy, 0.f, 0.f, collapsed ? kChevronAngleCollapsed : 0.f);
    c.Icon(Icon::ChevronDown, chevRect, kIconSm, titleColor);
    c.EndGroup();

    if (sec == sidebar::Section::Clipboard && clipSnap_.status == clipboard::Status::Ok && !clipSnap_.items.empty()) {
        const std::wstring label = Tr(L"Clear", L"sidebar");
        const float bw = kit::ButtonWidth(c, label, std::nullopt, true, kit::Style::Plain);
        const float bh = design::kControlButtonHeightSmall;
        const D2D1_RECT_F br = D2D1::RectF(chevLeft - design::kSpaceXs - bw, midY - bh * 0.5f, chevLeft - design::kSpaceXs, midY + bh * 0.5f);
        headerActionRects_[i] = br;
        const kit::State bs = states_.Of(c, L"hdract:" + std::to_wstring(i), headerActionHover_ == static_cast<int>(i));
        kit::Button(c, t, br, label, std::nullopt, kit::Style::Plain, bs);
    }
}

void Sidebar::BeginSectionScrollFade(Canvas& c, const D2D1_RECT_F& body, size_t secIdx, bool& faded) const
{
    faded = false;
    const float bodyH = body.bottom - body.top;
    const float maxS = MaxScroll(secIdx);
    if (bodyH <= 2.f * sidebar::kFadeH + 1.f || maxS <= 0.5f)
        return;
    const bool topFade = scroll_[secIdx] > 0.5f;
    const bool botFade = scroll_[secIdx] < maxS - 0.5f;
    if (!topFade && !botFade)
        return;
    const float frac = std::clamp(sidebar::kFadeH / bodyH, 0.02f, 0.45f);
    const D2D1_GRADIENT_STOP stops[] = {
        {0.f, D2D1::ColorF(1.f, 1.f, 1.f, topFade ? 0.f : 1.f)},
        {frac, D2D1::ColorF(1.f, 1.f, 1.f, 1.f)},
        {1.f - frac, D2D1::ColorF(1.f, 1.f, 1.f, 1.f)},
        {1.f, D2D1::ColorF(1.f, 1.f, 1.f, botFade ? 0.f : 1.f)},
    };
    c.BeginFade(D2D1::Point2F(body.left, body.top), D2D1::Point2F(body.left, body.bottom), stops, body);
    faded = true;
}

void Sidebar::PaintClipboardBody(Canvas& c, const Theme& t, const D2D1_RECT_F& body)
{
    constexpr size_t kSec = static_cast<size_t>(sidebar::Section::Clipboard);
    c.Clip(body);
    if (clipSnap_.status == clipboard::Status::Disabled) {
        const kit::State bs = states_.Of(c, L"clipEmptyBtn", clipEmptyBtnHover_);
        clipEmptyActionRect_ = kit::EmptyState(c, t, body, {Icon::Clipboard, Tr(L"Windows clipboard history is off"), {}, Tr(L"Open system settings")}, bs);
        c.Unclip();
        return;
    }
    if (clipSnap_.status == clipboard::Status::AccessDenied) {
        const kit::State bs = states_.Of(c, L"clipEmptyBtn", clipEmptyBtnHover_);
        clipEmptyActionRect_ = kit::EmptyState(c, t, body,
                                               {Icon::Clipboard, Tr(L"Could not read clipboard history"),
                                                Tr(L"Open Windows Settings to check clipboard permissions."), Tr(L"Open system settings")},
                                               bs);
        c.Unclip();
        return;
    }
    if (clipCards_.empty()) {
        kit::EmptyState(c, t, body, {Icon::Clipboard, Tr(L"Copied items appear here"), {}, {}});
        c.Unclip();
        return;
    }

    bool faded = false;
    BeginSectionScrollFade(c, body, kSec, faded);
    for (size_t i = 0; i < clipCards_.size(); ++i) {
        const ClipCard& card = clipCards_[i];
        const float y = body.top + card.y - scroll_[kSec];
        if (y + card.h >= body.top && y <= body.bottom)
            PaintClipboardCard(c, t, i, card, y);
    }
    if (faded)
        c.EndFade();
    c.Unclip();
    PaintScrollbar(c, t, kSec, body);
}

void Sidebar::PaintClipboardCard(Canvas& c, const Theme& t, size_t idx, const ClipCard& card, float y)
{
    const D2D1_RECT_F& body = layout_.sections[static_cast<size_t>(sidebar::Section::Clipboard)].body;
    const D2D1_RECT_F r = D2D1::RectF(body.left, y, body.right, y + card.h);
    const bool hovered = clipCardHover_ == static_cast<int>(idx);
    const kit::State cardState = states_.Of(c, L"cc:" + std::to_wstring(idx), hovered);
    c.Fill(r, sidebar::kCardRadius, kit::Mix(t.card, t.cardHot, cardState.hover));

    const clipboard::Item& item = clipSnap_.items[card.itemIndex];
    const float contentL = r.left + sidebar::kCardPad;
    const float contentT = r.top + sidebar::kCardPad;
    const float contentR = r.right - sidebar::kCardPad;

    if (item.kind == clipboard::ItemKind::Image) {
        const D2D1_RECT_F imgRect = D2D1::RectF(contentL, contentT, contentL + card.imgW, contentT + card.imgH);
        if (!item.image.Empty()) {
            c.Clip(imgRect);
            c.Image(L"sbc|" + item.id, item.image, imgRect);
            c.MaskRounded(imgRect, sidebar::kImageRadius);
            c.Unclip();
        } else {
            kit::IconPlaceholder(c, t, D2D1::RectF(contentL, contentT, contentL + 48.f, contentT + 48.f), Icon::Photo);
        }
    } else if (item.kind == clipboard::ItemKind::Files) {
        const D2D1_RECT_F iconRect = D2D1::RectF(contentL, contentT, contentL + design::kIconXlBox, contentT + design::kIconXlBox);
        if (!item.files.empty())
            PaintFileIcon(c, t, item.files.front(), iconRect);
        else
            c.Icon(Icon::File, iconRect, kIconLg, t.subtext);
        const float tx = iconRect.right + design::kSpaceM;
        c.Text(card.fileTitle, D2D1::RectF(tx, contentT, contentR - (hovered ? 28.f : 0.f), contentT + design::kTypeBodyLine), design::kTypeBody, t.text);
        if (!card.fileFolder.empty())
            c.Text(card.fileFolder, D2D1::RectF(tx, contentT + design::kTypeBodyLine - 2.f, contentR, contentT + card.contentH), design::kTypeFootnote,
                   t.subtext);
    } else {
        const D2D1_RECT_F textRect = D2D1::RectF(contentL, contentT, contentR, contentT + card.contentH);
        c.Clip(textRect);
        c.Text(item.text, textRect, design::kTypeBody, t.text, DWRITE_FONT_WEIGHT_NORMAL, 0, true);
        c.Unclip();
    }

    const float metaTop = contentT + card.contentH + design::kSpaceS;
    const D2D1_RECT_F kindIcon = D2D1::RectF(contentL, metaTop, contentL + design::kIconSmBox, metaTop + design::kTypeFootnoteLine);
    c.Icon(ClipKindIcon(item.kind), kindIcon, kIconSm, t.subtext);
    c.Text(card.metaText, D2D1::RectF(kindIcon.right + design::kSpaceXs, metaTop, contentR, metaTop + design::kTypeFootnoteLine), design::kTypeFootnote,
           t.subtext);

    if (hovered) {
        const D2D1_RECT_F delRect = DeleteButtonRect(r);
        const D2D1_POINT_2F centre{(delRect.left + delRect.right) * 0.5f, (delRect.top + delRect.bottom) * 0.5f};
        const kit::State ds = states_.Of(c, L"cdel:" + std::to_wstring(idx), clipDeleteHover_);
        kit::IconButton(c, t, centre, design::kControlIconButtonSmall, Icon::Trash, kit::Style::Tinted, ds);
    }
}

void Sidebar::PaintRecentBody(Canvas& c, const Theme& t, const D2D1_RECT_F& body)
{
    constexpr size_t kSec = static_cast<size_t>(sidebar::Section::Recent);
    c.Clip(body);
    if (recentRows_.empty()) {
        kit::EmptyState(c, t, body, {Icon::History, Tr(L"Recently opened files appear here"), {}, {}});
        c.Unclip();
        return;
    }

    bool faded = false;
    BeginSectionScrollFade(c, body, kSec, faded);
    for (size_t i = 0; i < recentRows_.size(); ++i) {
        const RecentRow& row = recentRows_[i];
        const float y = body.top + row.y - scroll_[kSec];
        if (y + row.h >= body.top && y <= body.bottom)
            PaintRecentRow(c, t, i, row, y);
    }
    if (faded)
        c.EndFade();
    c.Unclip();
    PaintScrollbar(c, t, kSec, body);
}

void Sidebar::PaintRecentRow(Canvas& c, const Theme& t, size_t idx, const RecentRow& row, float y)
{
    const D2D1_RECT_F& body = layout_.sections[static_cast<size_t>(sidebar::Section::Recent)].body;
    if (row.header) {
        kit::SectionHeader(c, t, D2D1::RectF(body.left, y, body.right, y + row.h), row.title);
        return;
    }

    const bool hovered = recentRowHover_ == static_cast<int>(idx);
    const kit::State rs = states_.Of(c, L"rr:" + std::to_wstring(idx), hovered);
    const D2D1_RECT_F plate = D2D1::RectF(body.left, y + 1.f, body.right, y + row.h - 1.f);
    kit::Row(c, t, plate, sidebar::kCardRadius, {}, rs);

    const float mid = y + row.h * 0.5f;
    const float iconL = body.left + design::kSpaceS;
    const D2D1_RECT_F iconRect = D2D1::RectF(iconL, mid - design::kIconXlBox * 0.5f, iconL + design::kIconXlBox, mid + design::kIconXlBox * 0.5f);
    PaintFileIcon(c, t, row.path, iconRect);

    const float textL = iconRect.right + design::kSpaceM;
    const float textR = body.right - (hovered ? 36.f : design::kSpaceS);
    const float half = (design::kTypeBodyLine + design::kTypeFootnoteLine) * 0.5f;
    c.Text(row.title, D2D1::RectF(textL, mid - half, textR, mid), design::kTypeBody, t.text);
    c.Text(row.subtitle, D2D1::RectF(textL, mid, textR, mid + half), design::kTypeFootnote, t.subtext);

    if (hovered) {
        const D2D1_RECT_F revRect = RevealButtonRect(y, body.right);
        const D2D1_POINT_2F centre{(revRect.left + revRect.right) * 0.5f, (revRect.top + revRect.bottom) * 0.5f};
        const kit::State bState = states_.Of(c, L"rrev:" + std::to_wstring(idx), recentRevealHover_);
        kit::IconButton(c, t, centre, design::kControlIconButtonSmall, Icon::FolderOpen, kit::Style::Tinted, bState);
    }
}

void Sidebar::PaintShelfBody(Canvas& c, const Theme& t, const D2D1_RECT_F& body)
{
    c.Clip(body);
    const float boxH = std::max(48.f, body.bottom - body.top - design::kSpaceXs);
    const D2D1_RECT_F box = D2D1::RectF(body.left + 0.5f, body.top + 0.5f, body.right - 0.5f, body.top + boxH - 0.5f);
    c.StrokeDashed(box, sidebar::kCardRadius, t.border, 1.f, 4.f, 3.f);

    const float cy = (box.top + box.bottom) * 0.5f;
    const float totalH = design::kIconLgBox + design::kSpaceXs + design::kTypeFootnoteLine;
    const float top = cy - totalH * 0.5f;
    c.Icon(Icon::Inbox, D2D1::RectF(box.left, top, box.right, top + design::kIconLgBox), kIconLg, t.faint);
    c.Text(Tr(L"Drop here to hold"),
           D2D1::RectF(box.left + design::kSpaceM, top + design::kIconLgBox + design::kSpaceXs, box.right - design::kSpaceM, top + totalH),
           design::kTypeFootnote, t.subtext, DWRITE_FONT_WEIGHT_NORMAL, 1);
    c.Unclip();
}

void Sidebar::PaintSplitters(Canvas& c, const Theme& t)
{
    for (size_t i = 0; i < layout_.splitters.size(); ++i) {
        const auto& sp = layout_.splitters[i];
        c.Line(sp.hitRect.left, sp.lineY, sp.hitRect.right, sp.lineY, t.divider, 1.f);
        if (!sp.draggable)
            continue;
        const bool hot = splitterHover_ == static_cast<int>(i) || splitterDragging_ == static_cast<int>(i);
        const float vis = states_.Hover(c, L"sp:" + std::to_wstring(i), hot);
        if (vis <= 0.01f)
            continue;
        const float cx = (sp.hitRect.left + sp.hitRect.right) * 0.5f;
        const D2D1_RECT_F grip = D2D1::RectF(cx - sidebar::kSplitterGripW * 0.5f, sp.lineY - sidebar::kSplitterGripH * 0.5f,
                                             cx + sidebar::kSplitterGripW * 0.5f, sp.lineY + sidebar::kSplitterGripH * 0.5f);
        D2D1_COLOR_F col = splitterDragging_ == static_cast<int>(i) ? t.subtext : t.track;
        col.a *= vis;
        c.Fill(grip, sidebar::kSplitterGripH * 0.5f, col);
    }
}

void Sidebar::PaintScrollbar(Canvas& c, const Theme& t, size_t secIdx, const D2D1_RECT_F& body)
{
    float trackTop = 0, trackBottom = 0, thumbTop = 0, thumbH = 0;
    const bool hasBar = ScrollbarThumbRect(secIdx, trackTop, trackBottom, thumbTop, thumbH);
    const bool dragging = scrollDraggingSec_ == static_cast<int>(secIdx);
    const bool wantVis = hasBar && (dragging || scrollHover_[secIdx] || c.now < scrollActiveUntil_[secIdx]);
    const float vis = scrollBarVis_[secIdx].Step(wantVis, c.now);
    if (scrollBarVis_[secIdx].moving)
        c.Continue();
    if (!hasBar || vis <= 0.005f)
        return;
    const kit::State s = states_.Of(c, L"sb:" + std::to_wstring(secIdx), scrollHover_[secIdx] || dragging, dragging);
    // In the panel's margin, as in Spotlight: clear of the rows' hover plates.
    kit::Scrollbar(c, t, body.right + sidebar::kPad, thumbTop, thumbH, vis, dragging, s);
}

void Sidebar::PaintFileIcon(Canvas& c, const Theme& t, const std::wstring& path, D2D1_RECT_F at)
{
    const int px = std::max(16, iconPx_);
    const std::wstring key = L"sbf|" + path + L"|" + std::to_wstring(px);
    if (c.Cached(key)) {
        c.Image(key, IconImage{}, at);
        return;
    }
    if (auto it = fileIcons_.find(path); it != fileIcons_.end()) {
        if (it->second.px == px) {
            if (!it->second.image.Empty()) {
                c.Image(key, it->second.image, at);
                return;
            }
            c.Icon(Icon::File, at, kIconLg, t.subtext);
            return;
        }
        surface_.ForgetImage(L"sbf|" + path + L"|" + std::to_wstring(it->second.px));
        fileIcons_.erase(it);
    }
    WantIcon(path);
    c.Icon(Icon::File, at, kIconLg, t.subtext);
}

} // namespace atrium
