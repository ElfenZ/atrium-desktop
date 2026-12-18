#include "ui/monitor_capsule.h"

#include "render/ui_font.h"
#include "settings.h"
#include "ui/monitor_capsule_layout.h"
#include "ui/system_telemetry_text.h"

namespace atrium {
namespace {
constexpr float kPad = kMonitorPadDip;
constexpr UINT_PTR kHoverTimer = 1, kRefreshTimer = 2, kDragTimer = 3;

void Backing(Canvas& c, D2D1_RECT_F r, float radius)
{
    if (c.panel)
        c.Fill(r, radius, c.theme.panel);
}
} // namespace

void SetMonitorCapsuleInk(Canvas& c, bool dark)
{
    c.theme = Theme::For(dark);
    c.ink = {};
}

void DrawMonitorCell(Canvas& c, const MonitorColumn& column, float top, float rowHeight, float font, bool stacked, const std::wstring& label,
                     const std::wstring& value, D2D1_COLOR_F labelInk, D2D1_COLOR_F valueInk)
{
    const float bottom = top + rowHeight;
    const float split = stacked ? top + rowHeight / 2 : top;
    c.Text(label, D2D1::RectF(column.left, top, column.labelRight, stacked ? split : bottom), font, labelInk);
    c.Text(value, D2D1::RectF(column.valueLeft, split, column.right, bottom), font, valueInk, DWRITE_FONT_WEIGHT_MEDIUM);
}

MonitorCapsule::MonitorCapsule(HINSTANCE instance)
    : body_(instance, L"Atrium Monitor Capsule", false),
      tip_(instance, L"Atrium Monitor Details", false, 12, false, true)
{
    body_.SetMaterial(MaterialSurface::MonitorCapsule);
    tip_.SetRadius(12.f);
    DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory), reinterpret_cast<IUnknown**>(measurement_.put()));
    body_.paint = [this](Canvas& c) {
        const RECT r = body_.Rect();
        const auto bounds = D2D1::RectF(0, 0, (r.right - r.left) / c.scale, (r.bottom - r.top) / c.scale);
        if (material_ == L"color")
            c.Fill(bounds, rowHeight_ / 2, D2D1::ColorF(tint_));
        else
            Backing(c, bounds, rowHeight_ / 2);
        if (material_ == L"dusk")
            c.Fill(bounds, rowHeight_ / 2, D2D1::ColorF(0, 0, 0, .22f));
        // Canvas normally adapts per rectangle. Use one backdrop decision for this entire window.
        const float preference = material_ == L"color" ? ((tint_ >> 16) * .21f + ((tint_ >> 8) & 255) * .72f + (tint_ & 255) * .07f) / 255.f :
                                 material_ == L"dusk"  ? 0.f :
                                                         c.DarkAt(bounds);
        const bool dark = MonitorUsesDarkInk(inkMode_ == L"dark", inkMode_ == L"light", preference);
        SetMonitorCapsuleInk(c, dark);
        auto ink = inkMode_ == L"custom" ? D2D1::ColorF(rgb_) : c.theme.text;
        auto subtle = ink;
        subtle.a *= .72f;
        for (size_t i = 0; i < cells_.size(); ++i) {
            const auto& cell = cells_[i];
            const auto valueInk = cell.color ? D2D1::ColorF(*cell.color) : ink;
            // Each row numbers its own columns from zero: the second row may be shorter than the first.
            const bool secondRow = i >= size_t(firstRowCount_);
            const size_t column = secondRow ? i - size_t(firstRowCount_) : i;
            DrawMonitorCell(c, columns_[column], secondRow ? rowHeight_ : 0.f, rowHeight_, font_, stacked_, cell.label, cell.value, subtle, valueInk);
        }
    };
    tip_.paint = [this](Canvas& c) {
        const RECT r = tip_.Rect();
        const float w = (r.right - r.left) / c.scale, h = (r.bottom - r.top) / c.scale;
        Backing(c, D2D1::RectF(0, 0, w, h), 12.f);
        c.Text(tipText_, D2D1::RectF(kPad, kPad, w - kPad, h - kPad), 12.f, c.theme.text, DWRITE_FONT_WEIGHT_NORMAL, 0, true);
    };
    body_.message = [this](UINT message, WPARAM w, LPARAM, LRESULT& result) {
        const HWND hwnd = body_.Hwnd();
        if (message == WM_RBUTTONUP && !pressed_ && onMenu) {
            POINT at{};
            if (GetCursorPos(&at)) {
                tip_.Hide(false);
                onMenu(at);
            }
            return true;
        }
        if (message == WM_LBUTTONDOWN && !pressed_) {
            GetCursorPos(&dragPress_);
            dragOrigin_ = body_.Rect();
            pressed_ = true;
            SetCapture(hwnd);
            SetTimer(hwnd, kDragTimer, USER_TIMER_MINIMUM, nullptr);
            return true;
        }
        if (pressed_) {
            if (message == WM_CANCELMODE || message == WM_CAPTURECHANGED || (message == WM_KEYDOWN && w == VK_ESCAPE)) {
                FinishDrag(false);
                return true;
            }
            if (message == WM_MOUSEMOVE || message == WM_LBUTTONUP || (message == WM_TIMER && w == kDragTimer)) {
                if (GetAsyncKeyState(VK_ESCAPE) & 0x8000) {
                    FinishDrag(false);
                } else {
                    POINT at{};
                    if (GetCursorPos(&at))
                        MoveDrag(at);
                    // The capsule is non-activating; Windows can withhold off-window mouse messages.
                    if (message == WM_LBUTTONUP || (message == WM_TIMER && (GetAsyncKeyState(VK_LBUTTON) & 0x8000) == 0))
                        FinishDrag(true);
                }
                return true;
            }
        }
        if (message == WM_SETCURSOR && dragging_) {
            SetCursor(LoadCursorW(nullptr, IDC_SIZEALL));
            result = TRUE;
            return true;
        }
        if (message == WM_TIMER && w == kRefreshTimer) {
            result = 0;
            onRefresh();
            return true;
        }
        if (message == WM_MOUSEMOVE && !tracking_) {
            TRACKMOUSEEVENT track{sizeof(track), TME_LEAVE, body_.Hwnd(), 0};
            tracking_ = TrackMouseEvent(&track) != FALSE;
            if (tracking_)
                SetTimer(body_.Hwnd(), kHoverTimer, UINT(design::kControlTooltipDelay), nullptr);
        } else if (message == WM_MOUSELEAVE) {
            KillTimer(body_.Hwnd(), kHoverTimer);
            tracking_ = hovering_ = false;
            tipDemand_.Set(false);
            tip_.Hide(false);
        } else if (message == WM_TIMER && w == kHoverTimer) {
            KillTimer(body_.Hwnd(), kHoverTimer);
            hovering_ = !pressed_ && tracking_ && body_.Visible();
            tipDemand_.Set(hovering_);
            if (hovering_)
                UpdateTip();
            result = 0;
            return true;
        }
        return false;
    };
}

void MonitorCapsule::MoveDrag(POINT point)
{
    const LONG dx = point.x - dragPress_.x, dy = point.y - dragPress_.y;
    if (!dragging_) {
        if (std::abs(dx) < std::max(4, GetSystemMetricsForDpi(SM_CXDRAG, dpi_)) &&
            std::abs(dy) < std::max(4, GetSystemMetricsForDpi(SM_CYDRAG, dpi_)))
            return;
        dragging_ = true;
        tracking_ = hovering_ = false;
        KillTimer(body_.Hwnd(), kHoverTimer);
        tipDemand_.Set(false);
        tip_.Hide(false);
        SetCursor(LoadCursorW(nullptr, IDC_SIZEALL));
    }
    RECT desired = dragOrigin_;
    OffsetRect(&desired, dx, dy);
    const auto anchor = MonitorPositionForDrag(work_, desired, dpi_);
    if (!anchor)
        return;
    if (auto rect = PlaceMonitorCapsule(work_, dock_, desired.right - desired.left, desired.bottom - desired.top,
                                        anchor->right, anchor->x, anchor->y, dpi_, anchor->top, menuBar_, grid_)) {
        dragPosition_ = anchor;
        body_.Move(*rect, true);
    }
}

void MonitorCapsule::FinishDrag(bool commit)
{
    const auto position = dragPosition_;
    const bool moved = dragging_;
    pressed_ = dragging_ = false;
    dragPosition_.reset();
    KillTimer(body_.Hwnd(), kDragTimer);
    if (GetCapture() == body_.Hwnd())
        ReleaseCapture();
    if (moved) {
        SetCursor(LoadCursorW(nullptr, IDC_ARROW));
        if (!commit || !position || !onPlace || !onPlace(*position))
            body_.Move(dragOrigin_, true);
    }
}

void MonitorCapsule::Update(RECT work, RECT dock, RECT menuBar, UINT dpi, const Settings& s, MonitorPosition anchor, bool topmost, bool covered, std::vector<RECT> gridObstacles, const std::optional<SystemTelemetrySnapshot>& sample)
{
    if (pressed_ && (covered || dpi != dpi_ || !EqualRect(&work, &work_)))
        FinishDrag(false);
    work_ = work;
    dock_ = dock;
    menuBar_ = menuBar;
    dpi_ = dpi;
    grid_ = std::move(gridObstacles);
    if (pressed_)
        return; // Keep the drag size stable while telemetry or the dock updates.
    telemetryDemand_.Set(true);
    const auto px = [dpi](float dip) { return static_cast<LONG>(std::lround(dip * dpi / 96.f)); };
    if (sample)
        sample_ = *sample;
    const auto metrics = telemetry::Metrics(sample_, s.monitorCapsuleNetworkUnit);
    const auto override = [](const auto& entries, const std::wstring& id) {
        const std::wstring prefix = id + L"=";
        for (const auto& entry : entries)
            if (entry.starts_with(prefix))
                return entry.substr(prefix.size());
        return std::wstring{};
    };
    const auto traffic = [](std::optional<double> bps) { return bps ? std::optional<double>(*bps / 1048576.0) : std::nullopt; };
    const auto color = [&](size_t i) -> std::optional<unsigned> {
        if (!s.monitorCapsuleThresholds)
            return std::nullopt;
        std::optional<double> value;
        double warning = s.monitorCapsuleLoadWarning, critical = s.monitorCapsuleLoadCritical;
        switch (i) {
        case 0:
        case 1:
            value = i == 0 ? sample_.cpuTemperatureCelsius : sample_.gpuTemperatureCelsius ? sample_.gpuTemperatureCelsius : sample_.nvidiaTemperatureCelsius;
            warning = s.monitorCapsuleTemperatureWarning;
            critical = s.monitorCapsuleTemperatureCritical;
            break;
        case 7:
        case 8:
            value = traffic(i == 7 ? sample_.diskReadBytesPerSecond : sample_.diskWriteBytesPerSecond);
            warning = s.monitorCapsuleDiskWarning;
            critical = s.monitorCapsuleDiskCritical;
            break;
        case 11: value = sample_.cpuPercent; break;
        case 13: value = sample_.ramPercent; break;
        case 14: value = sample_.gpuPercent; break;
        case 15:
            value = traffic(sample_.netDownBytesPerSecond);
            warning = s.monitorCapsuleDownloadWarning;
            critical = s.monitorCapsuleDownloadCritical;
            break;
        case 16:
            value = traffic(sample_.netUpBytesPerSecond);
            warning = s.monitorCapsuleUploadWarning;
            critical = s.monitorCapsuleUploadCritical;
            break;
        default: break;
        }
        if (!value)
            return std::nullopt;
        const double colors[]{s.monitorCapsuleNormalColor, s.monitorCapsuleWarningColor, s.monitorCapsuleCriticalColor};
        return static_cast<unsigned>(colors[MonitorThresholdLevel(*value, warning, critical)]);
    };
    const wchar_t* labels[]{
        L"CPU°", L"GPU°", L"CFAN",    L"GFAN", L"MFAN", L"CPWR", L"GPWR", Tr(L"R"), Tr(L"W", L"Monitor abbreviation"), Tr(L"VRAM"), Tr(L"Shared VRAM"),
        L"CPU",  L"CCLK", Tr(L"RAM"), L"GPU",  L"↓",    L"↑"};
    std::vector<Cell> cells;
    for (const auto& id : s.monitorCapsuleOrder) {
        const auto it = std::ranges::find(Settings::kMonitorMetrics, id);
        if (it == std::end(Settings::kMonitorMetrics))
            continue;
        const size_t i = size_t(it - std::begin(Settings::kMonitorMetrics));
        if (!(static_cast<unsigned>(s.monitorCapsuleItems) & (1u << i)))
            continue;
        auto label = override(s.monitorCapsuleLabels, id);
        auto value = metrics[i].value;
        if (label.empty())
            label = labels[i];
        auto unit = (i <= 6 || i == 11 || i == 12 || i == 14) ? override(s.monitorCapsuleUnits, id) : std::wstring{};
        value = MonitorValueWithUnit(value, unit);
        cells.push_back({std::move(label), std::move(value), std::move(unit), i, color(i)});
    }
    const auto rowBreak = MonitorSecondRowStart(s.monitorCapsuleOrder, s.monitorCapsuleRowBreak, [&](const std::wstring& id) {
        const auto it = std::ranges::find(Settings::kMonitorMetrics, id);
        return it != std::end(Settings::kMonitorMetrics) &&
               (static_cast<unsigned>(s.monitorCapsuleItems) & (1u << size_t(it - std::begin(Settings::kMonitorMetrics)))) != 0;
    });
    const auto split = SplitMonitorRowsFor(s.monitorCapsuleRowBreak, int(cells.size()), s.monitorCapsuleRows == L"double", rowBreak);
    const int cols = split.columns;
    const int rows = split.rows;
    const float pad = static_cast<float>(s.monitorCapsulePadding);
    const bool stacked = s.monitorCapsuleLayout == L"stacked";
    const float extra = s.monitorCapsuleHeight == L"spacious" ? 10.f : s.monitorCapsuleHeight == L"standard" ? 5.f : 0.f;
    const float dpiScale = dpi / 96.f;
    float font = static_cast<float>(s.monitorCapsuleFontSize), rowHeight = 0.f;
    std::optional<RECT> rect;
    MonitorColumns grid;
    while (!covered && cols && measurement_) {
        const auto measure = [&](const std::wstring& text, DWRITE_FONT_WEIGHT weight) {
            const auto drawn = font <= design::kTypeBody ? DWRITE_FONT_WEIGHT_MEDIUM : weight;
            return std::ceil(MeasureUiText(measurement_.get(), text, font * dpiScale, drawn)) / dpiScale;
        };
        std::vector<MonitorCellWidths> widths;
        for (const auto& cell : cells)
            widths.push_back({measure(cell.label, DWRITE_FONT_WEIGHT_NORMAL),
                              MonitorReservedValueWidth(cell.metric, cell.unit, s.monitorCapsuleNetworkUnit,
                                                        [&](const auto& text) { return measure(text, DWRITE_FONT_WEIGHT_MEDIUM); })});
        grid = LayoutMonitorColumns(widths, split, stacked, pad);
        rowHeight = MonitorRowHeight(font, stacked, extra);
        const auto place = [&](LONG width) {
            return PlaceMonitorCapsule(work, dock, width, px(rows * rowHeight), anchor.right, anchor.x, anchor.y, dpi, anchor.top, menuBar);
        };
        rect = place(px(grid.width));
        if (rect)
            break;
        const float smaller = SmallerMonitorFont(font);
        if (smaller != font) {
            font = smaller;
            continue;
        }
        // At minimum type size, trim text to shared cells rather than moving columns or hiding a wide capsule.
        LONG lo = 1, hi = std::min(work.right - work.left, px(grid.width));
        while (lo <= hi) {
            const auto mid = lo + (hi - lo) / 2;
            if (auto fit = place(mid)) {
                rect = fit;
                lo = mid + 1;
            } else {
                hi = mid - 1;
            }
        }
        if (rect)
            grid = LayoutMonitorColumns(widths, split, stacked, pad, (rect->right - rect->left) / dpiScale);
        break;
    }
    if (rect && !grid_.empty())
        rect = PlaceMonitorCapsule(work, dock, rect->right - rect->left, rect->bottom - rect->top,
                                  anchor.right, anchor.x, anchor.y, dpi, anchor.top, menuBar, grid_);
    if (!rect) {
        if (body_.Visible()) {
            KillTimer(body_.Hwnd(), kRefreshTimer);
            KillTimer(body_.Hwnd(), kHoverTimer);
            tracking_ = hovering_ = false;
            tipDemand_.Set(false);
            tip_.Hide(false);
            body_.Hide(false);
        }
        return;
    }
    const auto& mode = s.monitorCapsuleInk == L"taskbar" ? s.textColor : s.monitorCapsuleInk;
    const auto rgb = static_cast<unsigned>(s.monitorCapsuleInkColor);
    const auto tint = s.MaterialFor(MaterialSurface::MonitorCapsule).tint;
    const bool changed = tint_ != tint || material_ != s.widgetMaterial || cells_ != cells || columns_ != grid.columns || font_ != font ||
                         stacked_ != stacked || rowHeight_ != rowHeight || inkMode_ != mode || rgb_ != rgb || firstRowCount_ != split.first;
    cells_ = std::move(cells);
    columns_ = std::move(grid.columns);
    firstRowCount_ = split.first;
    font_ = font;
    stacked_ = stacked;
    rowHeight_ = rowHeight;
    inkMode_ = mode;
    networkUnit_ = s.monitorCapsuleNetworkUnit;
    rgb_ = rgb;
    material_ = s.widgetMaterial;
    tint_ = tint;
    body_.SetGlassless(material_ == L"color");
    body_.SetRadius(rowHeight_ / 2);
    if (!body_.Visible()) {
        body_.Show(*rect, false, POINT{rect->left, rect->bottom}, false, topmost);
        SetTimer(body_.Hwnd(), kRefreshTimer, 1000, nullptr);
    } else {
        const RECT previous = body_.Rect();
        if (!EqualRect(&previous, &*rect))
            body_.Move(*rect, true);
        // Surface repaints when resized, but not for a position-only update.
        if (changed && previous.right - previous.left == rect->right - rect->left && previous.bottom - previous.top == rect->bottom - rect->top)
            body_.Invalidate();
    }
    if (((GetWindowLongPtrW(body_.Hwnd(), GWL_EXSTYLE) & WS_EX_TOPMOST) != 0) != topmost)
        SetWindowPos(body_.Hwnd(), topmost ? HWND_TOPMOST : HWND_NOTOPMOST, 0, 0, 0, 0,
                     SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOOWNERZORDER);
    if (hovering_)
        UpdateTip();
}

void MonitorCapsule::UpdateTip()
{
    const RECT anchor = body_.Rect();
    const float scale = body_.Scale();
    const auto px = [scale](float dip) { return static_cast<LONG>(std::lround(dip * scale)); };
    const LONG gap = px(8), width = std::min(px(300), work_.right - work_.left - 2 * gap);
    const LONG height = px(304);
    if (width <= 0 || height + 2 * gap > work_.bottom - work_.top)
        return;
    const LONG x = std::clamp(anchor.left, work_.left + gap, work_.right - gap - width);
    const LONG above = anchor.top - gap - height, below = anchor.bottom + gap;
    const LONG y = above >= work_.top + gap ? above : below;
    if (y + height > work_.bottom - gap) {
        tip_.Hide(false);
        return;
    }
    const RECT rect{x, y, x + width, y + height};
    const std::wstring text = telemetry::FullTip(sample_, networkUnit_);
    const bool changed = text != tipText_;
    tipText_ = text;
    if (!tip_.Visible())
        tip_.Show(rect, false, POINT{x, y + height}, false);
    else {
        const RECT previous = tip_.Rect();
        if (!EqualRect(&previous, &rect))
            tip_.Move(rect, true);
        if (changed && previous.right - previous.left == width && previous.bottom - previous.top == height)
            tip_.Invalidate();
    }
}

} // namespace atrium
