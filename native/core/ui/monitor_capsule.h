// The bottom-of-screen monitor capsule: one or two rows of live readings over a glass plate.
#pragma once

#include "shell/system_telemetry.h"
#include "ui/monitor_capsule_layout.h"
#include "ui/surface.h"

namespace atrium {

void SetMonitorCapsuleInk(Canvas& canvas, bool dark);
void DrawMonitorCell(Canvas& canvas, const MonitorColumn& column, float top, float rowHeight, float font, bool stacked, const std::wstring& label,
                     const std::wstring& value, D2D1_COLOR_F labelInk, D2D1_COLOR_F valueInk);

class MonitorCapsule {
public:
    explicit MonitorCapsule(HINSTANCE instance);
    void Update(RECT work, RECT dock, RECT menuBar, UINT dpi, const Settings& settings, MonitorPosition anchor, bool topmost, bool covered,
                std::vector<RECT> grid, const std::optional<SystemTelemetrySnapshot>& sample);
    bool Visible() const { return body_.Visible(); }
    RECT Bounds() const { return Visible() ? body_.Rect() : RECT{}; }
    HWND Hwnd() const { return body_.Hwnd(); }
    HMONITOR monitor = nullptr;
    std::function<void()> onRefresh;
    std::function<void(POINT)> onMenu;
    std::function<bool(MonitorPosition)> onPlace;

private:
    void UpdateTip();
    void MoveDrag(POINT point);
    void FinishDrag(bool commit);
    SystemTelemetry::Demand telemetryDemand_, tipDemand_;
    Surface body_, tip_;
    RECT work_{}, dock_{}, menuBar_{}, dragOrigin_{};
    std::vector<RECT> grid_;
    UINT dpi_ = 96;
    POINT dragPress_{};
    bool pressed_ = false, dragging_ = false;
    std::optional<MonitorPosition> dragPosition_;
    SystemTelemetrySnapshot sample_;
    struct Cell {
        std::wstring label, value, unit;
        size_t metric{};
        std::optional<unsigned> color;
        bool operator==(const Cell&) const = default;
    };
    winrt::com_ptr<IDWriteFactory> measurement_;
    std::vector<Cell> cells_;
    float font_ = 12, rowHeight_ = 22;
    int firstRowCount_ = 0; // readings on the first row; the rest start the second
    std::vector<MonitorColumn> columns_;
    bool stacked_ = false;
    std::wstring inkMode_, material_, networkUnit_;
    unsigned tint_ = 0;
    unsigned rgb_ = 0;
    bool tracking_ = false, hovering_ = false;
    std::wstring tipText_;
};

} // namespace atrium
