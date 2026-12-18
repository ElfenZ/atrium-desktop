#include "settings.h"
#include "shell/desktop_shelf.h"
#include "shell/media_session.h"
#include "ui/desktop_widgets.h"
#include "ui/widget_internal.h"

#include <gtest/gtest.h>

#include <filesystem>
#include <fstream>
#include <string>

namespace atrium {

struct DesktopWidgetsTestAccess {
    static bool Enabled(const DesktopWidgets& dw) { return dw.enabled_; }
    static size_t WidgetCount(const DesktopWidgets& dw) { return dw.widgets_.size(); }
    static bool HasMediaWatcher(const DesktopWidgets& dw) { return dw.media_ != nullptr; }
    static bool HasShelf(const DesktopWidgets& dw) { return dw.shelf_ != nullptr; }
    static bool SamplesNetwork(const DesktopWidgets& dw) { return dw.network_->Active(); }
    static void RemoveLast(DesktopWidgets& dw) { dw.RemoveNow(*dw.widgets_.back()); }
    static bool HasHooks(const DesktopWidgets& dw) { return dw.hook_ || dw.minHook_ || dw.showHook_ || dw.uncloakHook_; }
    static void Drop(DesktopWidgets& dw, const WidgetDisplay& display, POINT cursor)
    {
        auto& w = *dw.widgets_.front();
        w.dragDisplays = {display};
        w.downScale = 1.f;
        w.downAt = {w.settled.left, w.settled.top};
        w.downRect = w.settled;
        dw.FinishDrag(w, cursor);
    }
    static RECT Settled(const DesktopWidgets& dw, size_t i) { return dw.widgets_[i]->settled; }
    static WidgetOffset Saved(const DesktopWidgets& dw, size_t i)
    {
        const auto& w = *dw.widgets_[i];
        return {w.savedX, w.savedY};
    }
    static HWND Host(const DesktopWidgets& dw) { return dw.host_; }
};

namespace {

void PumpBriefStaMessages(DWORD ms)
{
    const ULONGLONG deadline = GetTickCount64() + ms;
    for (;;) {
        MSG msg{};
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
        const ULONGLONG now = GetTickCount64();
        if (now >= deadline)
            break;
        MsgWaitForMultipleObjects(0, nullptr, FALSE, static_cast<DWORD>(std::min<ULONGLONG>(20, deadline - now)), QS_ALLINPUT);
    }
}

} // namespace

TEST(DesktopWidgetsLifecycleTest, SetEnabledFalseStopsSourcesAndDestroysCleanly)
{
    const std::wstring dir = DataDirectory();
    if (dir.find(L"desktop_widgets_lifecycle") == std::wstring::npos)
        GTEST_SKIP() << "Requires isolated --development --data-dir desktop_widgets_lifecycle";

    const std::filesystem::path widgetsPath = std::filesystem::path(dir) / L"widgets.json";
    {
        std::ofstream f(widgetsPath, std::ios::binary | std::ios::trunc);
        f << R"({"widgets":[{"kind":"music","size":"medium","col":0,"row":0},{"kind":"deskfiles","size":"large","col":2,"row":0}]})";
        ASSERT_TRUE(f.good());
    }

    DesktopWidgets widgets(GetModuleHandleW(nullptr));
    ASSERT_NE(DesktopWidgetsTestAccess::Host(widgets), nullptr);

    const RECT work{0, 0, 1920, 1080};
    const std::vector<WidgetDisplay> screens{{L"main", nullptr, work, work, true}, {L"other", nullptr, work, work, false}};
    widgets.SetDisplays(screens, L"main", false);
    widgets.SetEnabled(true);
    PumpBriefStaMessages(120);
    EXPECT_TRUE(DesktopWidgetsTestAccess::Enabled(widgets));
    EXPECT_EQ(DesktopWidgetsTestAccess::WidgetCount(widgets), 2u);
    EXPECT_TRUE(DesktopWidgetsTestAccess::HasMediaWatcher(widgets));
    EXPECT_TRUE(DesktopWidgetsTestAccess::HasShelf(widgets));
    EXPECT_TRUE(DesktopWidgetsTestAccess::HasHooks(widgets));

    // No timer messages between these changes. Sources should follow the visible widgets immediately.
    ASSERT_TRUE(widgets.Add(WidgetKind::Network, WidgetSize::Medium));
    EXPECT_TRUE(DesktopWidgetsTestAccess::SamplesNetwork(widgets));
    widgets.SetDisplays(screens, L"other", false);
    EXPECT_FALSE(DesktopWidgetsTestAccess::SamplesNetwork(widgets));
    EXPECT_FALSE(DesktopWidgetsTestAccess::HasMediaWatcher(widgets));
    widgets.SetDisplays(screens, L"main", false);
    EXPECT_TRUE(DesktopWidgetsTestAccess::SamplesNetwork(widgets));
    EXPECT_TRUE(DesktopWidgetsTestAccess::HasMediaWatcher(widgets));
    DesktopWidgetsTestAccess::RemoveLast(widgets);
    EXPECT_FALSE(DesktopWidgetsTestAccess::SamplesNetwork(widgets));

    // Both owners share one engine sampler, and only the last one to leave stops it.
    ASSERT_TRUE(widgets.Add(WidgetKind::System, WidgetSize::Medium, {}, LR"({"metrics":["gpu"]})"));
    const auto engines = SystemTelemetry::Shared().Engines();
    ASSERT_NE(engines, nullptr);
    SystemTelemetry::Demand menuDemand{false};
    menuDemand.Set(true);
    EXPECT_EQ(SystemTelemetry::Shared().Engines(), engines);
    DesktopWidgetsTestAccess::RemoveLast(widgets);
    EXPECT_EQ(SystemTelemetry::Shared().Engines(), engines);
    menuDemand.Set(false);
    EXPECT_EQ(SystemTelemetry::Shared().Engines(), nullptr);

    // Add through the gallery's JSON path on another display. Editing by id must only affect that tile.
    widgets.SetDisplays(screens, L"main", true);
    ASSERT_TRUE(widgets.Add(WidgetKind::System, WidgetSize::Medium, {}, LR"({"display":"other","metrics":["cpu"]})"));
    WidgetLayoutData before;
    ASSERT_TRUE(ParseWidgetLayoutJson(ReadTextFile(widgetsPath.wstring()), L"main", before));
    ASSERT_FALSE(before.widgets.empty());
    const auto& added = before.widgets.back();
    ASSERT_EQ(added.display, L"other");
    ASSERT_FALSE(added.content.id.empty());
    const auto edit = LR"({"id":")" + added.content.id + LR"(","metrics":["memory"]})";
    ASSERT_TRUE(widgets.SetOptions(edit));
    WidgetLayoutData after;
    ASSERT_TRUE(ParseWidgetLayoutJson(ReadTextFile(widgetsPath.wstring()), L"main", after));
    ASSERT_EQ(after.widgets.size(), before.widgets.size());
    for (size_t i = 0; i < after.widgets.size(); ++i) {
        const auto& tile = after.widgets[i];
        EXPECT_EQ(tile.display, before.widgets[i].display);
        EXPECT_EQ(tile.content.id, before.widgets[i].content.id);
        if (tile.content.id == added.content.id)
            EXPECT_EQ(tile.content.metrics, std::vector<std::wstring>{L"memory"});
        else
            EXPECT_EQ(tile.content.metrics, before.widgets[i].content.metrics);
    }

    widgets.SetEnabled(false);
    EXPECT_FALSE(DesktopWidgetsTestAccess::Enabled(widgets));
    EXPECT_EQ(DesktopWidgetsTestAccess::WidgetCount(widgets), 0u);
    EXPECT_FALSE(DesktopWidgetsTestAccess::HasMediaWatcher(widgets));
    EXPECT_FALSE(DesktopWidgetsTestAccess::HasHooks(widgets));
    // Calling SetEnabled(false) a second time must remain an idempotent no-op.
    widgets.SetEnabled(false);
    PumpBriefStaMessages(40);
}

TEST(DesktopWidgetsLifecycleTest, LoadedGridKeepsCellWhenCapsuleAnchorOverlaps)
{
    const std::wstring dir = DataDirectory();
    if (dir.find(L"desktop_widgets_lifecycle") == std::wstring::npos)
        GTEST_SKIP() << "Requires isolated --development --data-dir desktop_widgets_lifecycle";
    const RECT screen{0, 0, 940, 568};
    const HMONITOR monitor = MonitorFromPoint({0, 0}, MONITOR_DEFAULTTOPRIMARY);
    WidgetDisplay display{L"main", monitor, screen, screen, true, 0, std::nullopt, 1.f};
    const auto path = std::filesystem::path(dir) / L"widgets.json";
    {
        std::ofstream file(path, std::ios::binary | std::ios::trunc);
        file << R"({"widgets":[{"kind":"clock","col":0,"row":0,"display":"main"},{"kind":"monitorCapsule","placement":"free","vertical":"top"}]})";
        ASSERT_TRUE(file.good());
    }
    const RECT gridCell = WidgetDisplayCellRect(display, 0, 0, WidgetSize::Small);
    std::optional<RECT> before;
    for (int restart = 0; restart < 2; ++restart) {
        DesktopWidgets widgets(GetModuleHandleW(nullptr));
        display.capsule = {};
        widgets.SetDisplays({display}, display.id, false);
        widgets.SetEnabled(true);
        const auto grid = widgets.GridRects(monitor);
        ASSERT_EQ(grid.size(), 1u);
        EXPECT_TRUE(EqualRect(&grid.front(), &gridCell));
        const Settings settings;
        const auto anchor = widgets.CapsulePlacement(settings).anchor;
        const auto anchored = PlaceMonitorCapsule(screen, {}, 240, 44, anchor.right, anchor.x, anchor.y, 96, anchor.top);
        ASSERT_TRUE(anchored);
        RECT overlap{};
        EXPECT_TRUE(IntersectRect(&overlap, &*anchored, &gridCell));
        const auto fit = PlaceMonitorCapsule(screen, {}, 240, 44, anchor.right, anchor.x, anchor.y, 96, anchor.top, {}, grid);
        ASSERT_TRUE(fit);
        EXPECT_FALSE(IntersectRect(&overlap, &*fit, &gridCell));
        if (before)
            EXPECT_TRUE(EqualRect(&*before, &*fit));
        before = fit;
        display.capsule = *fit;
        widgets.SetDisplays({display}, display.id, false);
        const auto finalGrid = widgets.GridRects(monitor);
        ASSERT_EQ(finalGrid.size(), 1u);
        EXPECT_TRUE(EqualRect(&finalGrid.front(), &gridCell));
    }
}

TEST(DesktopWidgetsLifecycleTest, FinishDragAndRefitPreserveNeighborsAndRestoreTemporaryDisplacement)
{
    const auto dir = DataDirectory();
    ASSERT_NE(dir.find(L"desktop_widgets_lifecycle"), std::wstring::npos);
    const RECT screen{0, 0, 1000, 800};
    const HMONITOR monitor = MonitorFromPoint({0, 0}, MONITOR_DEFAULTTOPRIMARY);
    WidgetDisplay display{L"main", monitor, screen, screen, true, 0, std::nullopt, 1.f};
    const auto path = std::filesystem::path(dir) / L"widgets.json";
    {
        std::ofstream file(path, std::ios::binary | std::ios::trunc);
        file << R"({"widgets":[{"kind":"clock","x":24,"y":24,"display":"main"},{"kind":"clock","x":450,"y":24,"display":"main"}]})";
        ASSERT_TRUE(file.good());
    }
    DesktopWidgets widgets(GetModuleHandleW(nullptr));
    using Access = DesktopWidgetsTestAccess;
    widgets.SetDisplays({display}, display.id, false);
    widgets.SetEnabled(true);
    ASSERT_EQ(Access::WidgetCount(widgets), 2u);
    const auto neighbor = Access::Settled(widgets, 1);
    Access::Drop(widgets, display, {450, 24});
    const auto landing = Access::Settled(widgets, 0);
    EXPECT_FALSE(EqualRect(&landing, &neighbor));
    EXPECT_EQ(Access::Saved(widgets, 0).x, landing.left);
    EXPECT_EQ(Access::Saved(widgets, 0).y, landing.top);
    const auto unchanged = Access::Settled(widgets, 1);
    EXPECT_TRUE(EqualRect(&neighbor, &unchanged));

    display.menuRect = {0, 0, 1000, 36};
    widgets.SetDisplays({display}, display.id, false);
    Access::Drop(widgets, display, {-12, -10});
    EXPECT_EQ(Access::Saved(widgets, 0).x, 0);
    EXPECT_EQ(Access::Saved(widgets, 0).y, 0);
    EXPECT_GE(Access::Settled(widgets, 0).top, display.menuRect.bottom);
    display.menuRect = {};
    widgets.SetDisplays({display}, display.id, false);
    const auto restored = Access::Settled(widgets, 0);
    EXPECT_EQ(restored.left, 0);
    EXPECT_EQ(restored.top, 0);
    const auto stillUnchanged = Access::Settled(widgets, 1);
    EXPECT_TRUE(EqualRect(&neighbor, &stillUnchanged));
}

} // namespace atrium
