#include "settings.h"
#include "shell/desktop_shelf.h"
#include "ui/desktop_widgets.h"
#include "ui/display_setup.h"
#include "render/ui_font.h"
#include "ui/notification_layout.h"
#include "ui/now_playing_card.h"
#include "ui/second_tray.h"
#include "ui/widget_faces.h"

#include <gtest/gtest.h>

using namespace atrium;

TEST(WidgetLayoutTest, WrappedReminderMovesTheAddRowAndEditingStaysInOneItem)
{
    WidgetContent content;
    content.items = {{L"first", true}, {L"second", false}};
    content.item = 1;
    content.EditText() += L"\ncontinued";
    EXPECT_EQ(content.items[0].text, L"first");
    EXPECT_EQ(content.items[1].text, L"second\ncontinued");
    EXPECT_TRUE(content.text.empty());
    const float view = WidgetHeight(WidgetSize::Small) - kReminderTop - kReminderBottom;
    content.items[1].height = view;
    EXPECT_FLOAT_EQ(ReminderScrollMax(content, WidgetSize::Small), 2 * kReminderRow);
    content.items[1].height = 0;
    EXPECT_FLOAT_EQ(ReminderScrollMax(content, WidgetSize::Small), std::max(0.f, 3 * kReminderRow - view));
}

TEST(WidgetLayoutTest, GeometryChangesKeepPerDisplayOptions)
{
    WidgetDisplay right{L"right"};
    right.onRight = true;
    right.menuBar = true;
    right.stageSide = -1;
    const RECT bounds{100, 0, 2020, 1080};
    auto refreshed = right.WithGeometry({nullptr, right.id, bounds, bounds, false});
    ASSERT_TRUE(refreshed.onRight && refreshed.menuBar);
    EXPECT_EQ(refreshed.stageSide, -1);
    refreshed.scale = 1.f;
    const RECT first = WidgetDisplayCellRect(refreshed, 0, 0, WidgetSize::Small);
    EXPECT_GT(first.left, 1600);
    EXPECT_EQ(first.top, 48);
}

TEST(WidgetLayoutTest, OptionsSurviveRestartAndCopiedScreensAreIndependent)
{
    WidgetLayoutData data;
    ASSERT_TRUE(ParseWidgetLayoutJson(LR"({"widgets":[
      {"id":"12ab34cd","kind":"weathercalendar","size":"large","lunar":false,"place":{"mode":"manual","city":"Tokyo","timezone":"Tokyo Standard Time"}},
      {"id":"76543210","kind":"system","size":"medium","drive":"D:","metrics":["gpu","gpu","other","memory"]}]})",
                                      L"main", data));
    WidgetLayoutData restored;
    ASSERT_TRUE(ParseWidgetLayoutJson(SerializeWidgetLayoutJson(data), L"main", restored));
    ASSERT_EQ(restored.widgets.size(), 2u);
    const auto& calendar = restored.widgets[0];
    EXPECT_EQ(calendar.kind, WidgetKind::WeatherCalendar);
    EXPECT_FALSE(calendar.content.lunar);
    EXPECT_EQ(calendar.content.id, L"12ab34cd");
    const WidgetLocationConfig tokyo{.manual = true, .city = L"Tokyo", .timezone = L"Tokyo Standard Time"};
    EXPECT_EQ(calendar.content.location, tokyo);
    const auto copy = CopyWidgetContent(calendar.content);
    EXPECT_TRUE(copy.id.empty());
    EXPECT_EQ(copy.location, calendar.content.location);
    EXPECT_EQ(restored.widgets[1].content.drive, L"D:");
    EXPECT_EQ(restored.widgets[1].content.metrics, (std::vector<std::wstring>{L"gpu", L"memory"}));
}

TEST(WidgetLayoutTest, ReconnectMovesLayoutEvenWhenBothPathsWereSeeded)
{
    WidgetLayoutData layout;
    layout.seededDisplays = {L"internal", L"old", L"new"};
    layout.widgets = {{WidgetKind::Notes, WidgetSize::Small, 2, 3, L"old", {}}, {WidgetKind::Calendar, WidgetSize::Medium, 0, 1, L"old", {}}};
    layout.widgets.front().content.text = L"keep me";
    const std::vector<WidgetDisplay> screens{{L"internal"}, {L"new"}};
    auto identity = [](const std::wstring& id) { return std::vector<BYTE>{BYTE(id == L"internal" ? 1 : 2)}; };
    layout.widgets.back().offset = WidgetOffset{59.5, 117};
    ASSERT_TRUE(RebindWidgetDisplays(layout.widgets, layout.seededDisplays, screens, identity));
    EXPECT_EQ(layout.seededDisplays, (std::vector<std::wstring>{L"internal", L"new"}));
    EXPECT_FALSE(SeedMissingWidgetDisplays(layout.widgets, layout.seededDisplays, screens, L"internal", true));
    WidgetLayoutData restored;
    ASSERT_TRUE(ParseWidgetLayoutJson(SerializeWidgetLayoutJson(layout), L"internal", restored));
    ASSERT_EQ(restored.widgets.size(), 2u);
    EXPECT_EQ(restored.widgets.front().display, L"new");
    EXPECT_EQ(restored.widgets.front().content.text, L"keep me");
    EXPECT_EQ(restored.widgets.front().col, 2);
    EXPECT_EQ(restored.widgets.front().row, 3);
    EXPECT_EQ(restored.widgets.back().display, L"new");
    EXPECT_EQ(restored.widgets.back().size, WidgetSize::Medium);
    ASSERT_TRUE(restored.widgets.back().offset);
    EXPECT_EQ(restored.widgets.back().offset->x, 59.5);
    EXPECT_EQ(restored.widgets.back().offset->y, 117);
    EXPECT_FALSE(RebindWidgetDisplays(restored.widgets, screens, identity));
}

TEST(WidgetLayoutTest, ReconnectNeverMergesOrGuessesBetweenLayouts)
{
    std::vector<WidgetRecord> widgets{{WidgetKind::Clock, WidgetSize::Small, 0, 0, L"old", {}}};
    auto same = [](const std::wstring&) { return std::vector<BYTE>{1}; };
    EXPECT_FALSE(RebindWidgetDisplays(widgets, {{L"new"}}, [](const std::wstring&) { return std::vector<BYTE>{}; }));
    EXPECT_FALSE(RebindWidgetDisplays(widgets, {{L"new"}, {L"other"}}, same));
    widgets.push_back({WidgetKind::Notes, WidgetSize::Small, 1, 1, L"other", {}});
    EXPECT_FALSE(RebindWidgetDisplays(widgets, {{L"new"}}, same));
    EXPECT_FALSE(
        RebindWidgetDisplays(widgets, {{L"other"}, {L"internal"}}, [](const std::wstring& id) { return std::vector<BYTE>{BYTE(id == L"internal" ? 1 : 2)}; }));
    EXPECT_EQ(widgets.front().display, L"old");
    EXPECT_EQ(widgets.back().display, L"other");
}

// The card's own numbers come back from the shared layout, so the music widget draws its rows.
TEST(WidgetLayoutTest, NowPlayingLayoutIsTheCard)
{
    const NowPlayingLayout l = NowPlayingLayoutFor(360, 150, 14);
    EXPECT_FLOAT_EQ(l.art, 52);
    EXPECT_FLOAT_EQ(l.artRadius, 12);
    EXPECT_FLOAT_EQ(l.textX, 78);
    EXPECT_FLOAT_EQ(l.barsRight, 340);
    EXPECT_FLOAT_EQ(l.barsY, 40);
    EXPECT_FLOAT_EQ(l.trackY, 82);
    EXPECT_FLOAT_EQ(l.controlsY, 116);
}

// In a medium cell everything stays inside the widgets' padding.
TEST(WidgetLayoutTest, NowPlayingLayoutFitsTheMediumCell)
{
    const float w = WidgetWidth(WidgetSize::Medium), h = WidgetHeight(WidgetSize::Medium);
    const NowPlayingLayout l = NowPlayingLayoutFor(w, h, 16);
    EXPECT_FLOAT_EQ(l.Art().left, 16);
    EXPECT_FLOAT_EQ(l.Art().top, 16);
    EXPECT_FLOAT_EQ(l.controlsY + l.playR, h - 16);
    EXPECT_GT(l.trackY, l.Art().bottom);
    EXPECT_LT(l.trackY, l.controlsY - l.playR);
    EXPECT_LE(l.Control(1).x + l.playR, w - 16);
}

// The organizers' rows divide what their header leaves exactly: whole rows, no part of one.
TEST(WidgetLayoutTest, ShelfRowsFillTheirCell)
{
    EXPECT_FALSE(WidgetSupports(WidgetKind::DeskFiles, WidgetSize::Small));
    EXPECT_TRUE(WidgetSupports(WidgetKind::DeskFiles, WidgetSize::Medium));
    EXPECT_TRUE(WidgetSupports(WidgetKind::DeskFiles, WidgetSize::Large));
    EXPECT_TRUE(WidgetSupports(WidgetKind::DeskApps, WidgetSize::Small));
    EXPECT_TRUE(WidgetSupports(WidgetKind::DeskApps, WidgetSize::Medium));
    EXPECT_TRUE(WidgetSupports(WidgetKind::DeskApps, WidgetSize::Large));
    for (WidgetKind kind : {WidgetKind::DeskFiles, WidgetKind::DeskApps}) {
        for (WidgetSize size : {WidgetSize::Small, WidgetSize::Medium, WidgetSize::Large}) {
            if (!WidgetSupports(kind, size))
                continue;
            for (bool hideNames : {false, true}) {
                const float row = ShelfRowHeight(kind, size, hideNames), h = WidgetHeight(size);
                EXPECT_GT(row, 40.f);
                EXPECT_LE(row, h - 32);
            }
        }
    }
}

TEST(DesktopShelfTest, SortsTheDesktopByKind)
{
    EXPECT_EQ(ShelfKindOf(L"Steam.lnk", false), ShelfKind::App);
    EXPECT_EQ(ShelfKindOf(L"Site.URL", false), ShelfKind::App);
    EXPECT_EQ(ShelfKindOf(L"Report.docx", false), ShelfKind::Document);
    EXPECT_EQ(ShelfKindOf(L"Budget.et", false), ShelfKind::Document);
    EXPECT_EQ(ShelfKindOf(L"photo.HEIC", false), ShelfKind::Picture);
    EXPECT_EQ(ShelfKindOf(L"backup.7z", false), ShelfKind::Archive);
    EXPECT_EQ(ShelfKindOf(L"notes", false), ShelfKind::Other);
    EXPECT_EQ(ShelfKindOf(L"Projects.zip", true), ShelfKind::Folder); // a folder whatever its name
}

TEST(DesktopShelfTest, ShelfRemoveAndRestoreDesktopAndPinnedItems)
{
    const std::vector<ShelfItem> shelf{
        {L"Notes", L"C:\\Users\\Demo\\Desktop\\notes.txt", false, ShelfKind::Document, 1, nullptr},
        {L"Photo", L"C:\\Users\\Demo\\Desktop\\pic.png", false, ShelfKind::Picture, 1, nullptr},
        {L"Tool", L"C:\\Users\\Demo\\Desktop\\Tool.lnk", false, ShelfKind::App, 1, nullptr},
        {L"Report", L"D:\\Work\\report.docx", true, ShelfKind::Document, 1, nullptr},
    };
    WidgetContent content;
    content.pins.push_back({L"D:\\Work\\report.docx", L"Report"});

    auto vis = ShelfVisibleItems(WidgetKind::DeskFiles, content, shelf);
    ASSERT_EQ(vis.size(), 3u);
    EXPECT_EQ(vis[0], 0u);
    EXPECT_EQ(vis[1], 1u);
    EXPECT_EQ(vis[2], 3u);

    // Removing a desktop item records it in `hidden`; removing a pinned external item erases it from `pins`.
    ShelfRemoveItem(content, L"c:\\users\\demo\\desktop\\notes.txt", true, 200);
    ShelfRemoveItem(content, L"d:\\work\\report.docx", false, 200);
    EXPECT_TRUE(content.pins.empty());
    ASSERT_EQ(content.hidden.size(), 1u);

    vis = ShelfVisibleItems(WidgetKind::DeskFiles, content, shelf);
    ASSERT_EQ(vis.size(), 1u);
    EXPECT_EQ(vis[0], 1u);

    // Re-adding the hidden desktop item clears `hidden` and restores it.
    EXPECT_TRUE(ShelfAddPaths(WidgetKind::DeskFiles, content, {L"C:\\Users\\Demo\\Desktop\\notes.txt"}, 200));
    EXPECT_TRUE(content.hidden.empty());
    vis = ShelfVisibleItems(WidgetKind::DeskFiles, content, shelf);
    ASSERT_EQ(vis.size(), 2u);
}

TEST(DesktopShelfTest, ShelfDropAddsCrossBoxItemsAndClearsBlockingFilter)
{
    const std::vector<ShelfItem> shelf{
        {L"App", L"C:\\Users\\Demo\\Desktop\\App.lnk", false, ShelfKind::App, 1, nullptr},
        {L"Spec", L"C:\\Users\\Demo\\Desktop\\spec.md", false, ShelfKind::Document, 1, nullptr},
        {L"Photo", L"D:\\Media\\shot.jpg", true, ShelfKind::Picture, 1, nullptr},
    };

    WidgetContent filesBox;
    filesBox.text = L"pic"; // active Pictures filter
    EXPECT_TRUE(ShelfAddPaths(WidgetKind::DeskFiles, filesBox, {L"D:\\Media\\shot.jpg", L"d:\\media\\shot.jpg"}, 200));
    EXPECT_EQ(filesBox.pins.size(), 1u);
    EXPECT_EQ(filesBox.text, L"pic"); // compatible item preserves filter

    // Dropping a desktop .lnk (Other under DeskFiles filters) clears an incompatible filter and pins cross-box.
    EXPECT_TRUE(ShelfAddPaths(WidgetKind::DeskFiles, filesBox, {L"C:\\Users\\Demo\\Desktop\\App.lnk"}, 200));
    EXPECT_TRUE(filesBox.text.empty());
    auto filesVis = ShelfVisibleItems(WidgetKind::DeskFiles, filesBox, shelf);
    EXPECT_EQ(filesVis.size(), 3u);

    WidgetContent appsBox;
    EXPECT_TRUE(ShelfAddPaths(WidgetKind::DeskApps, appsBox, {L"C:\\Users\\Demo\\Desktop\\spec.md"}, 200));
    auto appsVis = ShelfVisibleItems(WidgetKind::DeskApps, appsBox, shelf);
    EXPECT_EQ(appsVis.size(), 2u);
}

TEST(DesktopShelfTest, ShelfDragReorderPersistsOrderAndPreservesHiddenFilterItems)
{
    const std::vector<ShelfItem> shelf{
        {L"DocA", L"C:\\Desktop\\a.docx", false, ShelfKind::Document, 1, nullptr},
        {L"PicB", L"C:\\Desktop\\b.png", false, ShelfKind::Picture, 1, nullptr},
        {L"DocC", L"C:\\Desktop\\c.docx", false, ShelfKind::Document, 1, nullptr},
        {L"DocD", L"C:\\Desktop\\d.docx", false, ShelfKind::Document, 1, nullptr},
    };
    WidgetContent content;
    content.order = {L"C:\\Desktop\\b.png", L"C:\\Desktop\\d.docx", L"C:\\Desktop\\a.docx", L"C:\\Desktop\\c.docx"};
    content.text = L"doc";

    auto vis = ShelfVisibleItems(WidgetKind::DeskFiles, content, shelf);
    ASSERT_EQ(vis, (std::vector<size_t>{3u, 0u, 2u}));
    std::vector<std::wstring> visiblePaths;
    visiblePaths.reserve(vis.size());
    for (size_t idx : vis)
        visiblePaths.push_back(shelf[idx].path);

    // Move first visible item (DocD) to last slot (index 2).
    ShelfReorder(content.order, visiblePaths, 0, 2, 400);
    vis = ShelfVisibleItems(WidgetKind::DeskFiles, content, shelf);
    EXPECT_EQ(vis, (std::vector<size_t>{0u, 2u, 3u}));

    // Switching back to All keeps PicB preserved in `order`.
    content.text.clear();
    const auto allVis = ShelfVisibleItems(WidgetKind::DeskFiles, content, shelf);
    EXPECT_EQ(allVis, (std::vector<size_t>{0u, 2u, 3u, 1u}));
}

namespace {

WidgetDisplay MakeWidgetDisplay(const wchar_t* id, LONG left, LONG top, LONG width, LONG height, bool primary = false, int stageSide = 0, float scale = 1.f)
{
    const RECT r{left, top, left + width, top + height};
    return {id, nullptr, r, r, primary, stageSide, std::nullopt, scale};
}

} // namespace

TEST(WidgetMultiDisplayTest, LegacyJsonWithoutDisplayMapsToDesktopDisplay)
{
    WidgetLayoutData data;
    const std::wstring legacy =
        LR"({"widgets":[{"kind":"clock","size":"small","col":0,"row":0},{"kind":"notes","size":"small","col":1,"row":0,"text":"hello"}]})";
    ASSERT_TRUE(ParseWidgetLayoutJson(legacy, L"disp-main", data));
    ASSERT_EQ(data.widgets.size(), 2u);
    EXPECT_EQ(data.widgets[0].display, L"disp-main");
    EXPECT_EQ(data.widgets[1].display, L"disp-main");
    EXPECT_EQ(data.widgets[1].content.text, L"hello");
    EXPECT_EQ(data.seededDisplays, (std::vector<std::wstring>{L"disp-main"}));
}

TEST(WidgetMultiDisplayTest, MigratedAllModeSeedsFromTheSavedDesktopDisplay)
{
    const std::vector<DisplayInfo> connected{{.id = L"main", .primary = true}, {.id = L"original"}, {.id = L"new"}};
    Settings legacy;
    ASSERT_TRUE(Settings::FromJson(LR"({"widgetDisplayMode":"all","desktopDisplay":"original"})", Settings{}, legacy));
    ConvertDisplaySettings(legacy, connected);
    ASSERT_TRUE(legacy.displays);
    Settings restored;
    ASSERT_TRUE(Settings::FromJson(legacy.ToJson(), Settings{}, restored));
    ASSERT_TRUE(restored.displays);
    for (const auto& d : connected)
        EXPECT_TRUE(ConnectedView(restored, d, connected).widgets);
    const auto source = WidgetLayoutDisplayId(restored, connected);
    ASSERT_EQ(source, L"original");

    WidgetLayoutData layout;
    ASSERT_TRUE(ParseWidgetLayoutJson(LR"({"widgets":[{"kind":"notes","size":"small","text":"keep me","x":136.5,"y":82}]})", source, layout));
    ASSERT_EQ(layout.widgets.size(), 1u);
    EXPECT_EQ(layout.widgets.front().display, L"original");
    // Main was intentionally empty; the newly connected screen gets the original layout.
    layout.seededDisplays.push_back(L"main");
    const std::vector<WidgetDisplay> displays{MakeWidgetDisplay(L"main", 0, 0, 1920, 1080, true), MakeWidgetDisplay(L"original", 1920, 0, 1920, 1080),
                                              MakeWidgetDisplay(L"new", 3840, 0, 1920, 1080)};
    ASSERT_TRUE(SeedMissingWidgetDisplays(layout.widgets, layout.seededDisplays, displays, source, true));
    ASSERT_EQ(layout.widgets.size(), 2u);
    auto& copy = layout.widgets.back();
    EXPECT_EQ(copy.display, L"new");
    EXPECT_EQ(copy.content.text, L"keep me");
    ASSERT_TRUE(copy.offset);
    EXPECT_DOUBLE_EQ(copy.offset->x, 136.5);
    EXPECT_DOUBLE_EQ(copy.offset->y, 82);
    copy.content.text = L"edited on new";
    EXPECT_FALSE(SeedMissingWidgetDisplays(layout.widgets, layout.seededDisplays, displays, source, true));
    EXPECT_EQ(layout.widgets.back().content.text, L"edited on new");
    EXPECT_EQ(layout.widgets.front().content.text, L"keep me");
    EXPECT_EQ(WidgetLayoutDisplayId(restored, {connected[0], connected[2]}), L"main");
    EXPECT_EQ(WidgetLayoutDisplayId(Settings{}, connected), L"main");
}

TEST(WidgetMultiDisplayTest, SeedingLegacyGridCopiesContentsOnceAndCompactsToSmallerGrid)
{
    const WidgetDisplay mainDisp = MakeWidgetDisplay(L"disp-main", 0, 0, 2560, 1440, true);
    const WidgetDisplay smallDisp = MakeWidgetDisplay(L"disp-small", 2560, 0, 1000, 720, false, 0);
    const int smallCols = WidgetDisplayCols(smallDisp);
    const int smallRows = WidgetDisplayRows(smallDisp);
    ASSERT_LT(smallCols, WidgetDisplayCols(mainDisp));

    WidgetContent noteContent;
    noteContent.text = L"remember milk";
    WidgetContent remContent;
    remContent.items = {{L"buy coffee", false}, {L"ship it", true}};
    WidgetContent photoContent;
    photoContent.folder = L"D:\\Photos\\Trip";
    WidgetContent clockContent;
    clockContent.cities = {L"Beijing", L"Tokyo", L"London", L"New York"};
    WidgetContent shelfContent;
    shelfContent.pins = {{L"C:\\Work\\spec.md", L"spec"}};
    shelfContent.hidden = {L"C:\\Desktop\\skip.txt"};
    shelfContent.order = {L"C:\\Work\\spec.md"};
    shelfContent.hideNames = true;

    std::vector<WidgetRecord> widgets{
        {WidgetKind::Notes, WidgetSize::Small, 0, 0, L"disp-main", noteContent},   {WidgetKind::Reminders, WidgetSize::Medium, 1, 0, L"disp-main", remContent},
        {WidgetKind::Photos, WidgetSize::Small, 9, 4, L"disp-main", photoContent}, // outside smallDisp grid
        {WidgetKind::Clock, WidgetSize::Medium, 0, 1, L"disp-main", clockContent}, {WidgetKind::DeskFiles, WidgetSize::Large, 2, 1, L"disp-main", shelfContent},
    };
    std::vector<std::wstring> seeded{L"disp-main"};
    const std::vector<WidgetDisplay> displays{mainDisp, smallDisp};

    // Mode "desktop" must not seed secondary displays.
    EXPECT_FALSE(SeedMissingWidgetDisplays(widgets, seeded, displays, L"disp-main", false));
    EXPECT_EQ(widgets.size(), 5u);

    // Mode "all" seeds disp-small once with all widget contents and compacted coordinates.
    EXPECT_TRUE(SeedMissingWidgetDisplays(widgets, seeded, displays, L"disp-main", true));
    ASSERT_EQ(widgets.size(), 10u);
    EXPECT_NE(std::ranges::find(seeded, L"disp-small"), seeded.end());

    // Calling again is a no-op (no duplicate copy).
    EXPECT_FALSE(SeedMissingWidgetDisplays(widgets, seeded, displays, L"disp-main", true));
    EXPECT_EQ(widgets.size(), 10u);

    // Verify copied contents and in-bounds placement on disp-small.
    EXPECT_EQ(widgets[5].display, L"disp-small");
    EXPECT_EQ(widgets[5].content.text, L"remember milk");
    ASSERT_EQ(widgets[6].content.items.size(), 2u);
    EXPECT_EQ(widgets[6].content.items[1].text, L"ship it");
    EXPECT_TRUE(widgets[6].content.items[1].done);
    EXPECT_EQ(widgets[7].content.folder, L"D:\\Photos\\Trip");
    EXPECT_GE(widgets[7].col, 0);
    EXPECT_LT(widgets[7].col, smallCols);
    EXPECT_GE(widgets[7].row, 0);
    EXPECT_LT(widgets[7].row, smallRows);
    EXPECT_EQ(widgets[8].content.cities, clockContent.cities);
    ASSERT_EQ(widgets[9].content.pins.size(), 1u);
    EXPECT_EQ(widgets[9].content.pins[0].path, L"C:\\Work\\spec.md");
    EXPECT_EQ(widgets[9].content.hidden, shelfContent.hidden);
    EXPECT_EQ(widgets[9].content.order, shelfContent.order);
    EXPECT_TRUE(widgets[9].content.hideNames);
}

TEST(WidgetMultiDisplayTest, RemovedAllDisplayIsNotReSeededAndUnpluggedWidgetsSurvive)
{
    const WidgetDisplay d1 = MakeWidgetDisplay(L"disp-1", 0, 0, 1920, 1080, true);
    const WidgetDisplay d2 = MakeWidgetDisplay(L"disp-2", 1920, 0, 1920, 1080, false);
    const WidgetDisplay d3 = MakeWidgetDisplay(L"disp-3", 3840, 0, 1920, 1080, false);

    WidgetLayoutData saved;
    saved.widgets = {
        {WidgetKind::Clock, WidgetSize::Small, 0, 0, L"disp-1", {}},
        {WidgetKind::Notes, WidgetSize::Small, 2, 1, L"disp-3", {.text = L"external note"}},
    };
    // User removed all widgets from disp-2; disp-3 is currently unplugged.
    saved.seededDisplays = {L"disp-1", L"disp-2", L"disp-3"};

    const std::wstring jsonText = SerializeWidgetLayoutJson(saved);
    WidgetLayoutData reloaded;
    ASSERT_TRUE(ParseWidgetLayoutJson(jsonText, L"disp-1", reloaded));
    ASSERT_EQ(reloaded.widgets.size(), 2u);

    // Reconnecting with disp-1 and disp-2 (disp-3 unplugged): disp-2 must stay empty, disp-3's widget stays kept.
    EXPECT_FALSE(SeedMissingWidgetDisplays(reloaded.widgets, reloaded.seededDisplays, {d1, d2}, L"disp-1", true));
    EXPECT_EQ(reloaded.widgets.size(), 2u);
    EXPECT_TRUE(std::ranges::none_of(reloaded.widgets, [](const WidgetRecord& w) { return w.display == L"disp-2"; }));
    auto it3 = std::ranges::find_if(reloaded.widgets, [](const WidgetRecord& w) { return w.display == L"disp-3"; });
    ASSERT_NE(it3, reloaded.widgets.end());
    EXPECT_EQ(it3->col, 2);
    EXPECT_EQ(it3->row, 1);
    EXPECT_EQ(it3->content.text, L"external note");

    // Plugging disp-3 back in does not re-seed it; its widget remains untouched.
    EXPECT_FALSE(SeedMissingWidgetDisplays(reloaded.widgets, reloaded.seededDisplays, {d1, d2, d3}, L"disp-1", true));
    EXPECT_EQ(reloaded.widgets.size(), 2u);
}

TEST(WidgetMultiDisplayTest, CrossDisplayDragUsesOnlyActiveDisplaysAndChecksFreeSpace)
{
    const auto left = MakeWidgetDisplay(L"disp-left", -1000, 0, 1000, 800, true, -1, 1.f);
    const auto right = MakeWidgetDisplay(L"disp-right", 0, 0, 460, 260, false, 0, 1.25f);
    const WidgetDisplay active[]{left, right};
    const POINT cursor{43, 45};
    const auto* target = WidgetDragDisplay(active, left.id, cursor);
    ASSERT_EQ(target, &active[1]);
    const RECT wanted = WidgetPositionRect(*target, {34, 36}, WidgetSize::Small, false);
    EXPECT_EQ(wanted.right - wanted.left, 200);
    // The drop overlaps the existing widget; only its right side has 200 px of clearance.
    const RECT occupied[]{wanted};
    const auto shifted = PlaceWidgetRect(target->work, wanted, occupied, target->scale, true);
    ASSERT_TRUE(shifted);
    EXPECT_FALSE(WidgetRectsOverlap(*shifted, wanted));
    EXPECT_EQ(shifted->left, wanted.right);

    // No fitting position means FinishDrag must leave the display and saved coordinates unchanged.
    const RECT full[]{target->work};
    EXPECT_FALSE(PlaceWidgetRect(target->work, wanted, full, target->scale, true));
    EXPECT_EQ(WidgetDragDisplay(std::span(&left, 1), left.id, cursor), &left);
}

TEST(WidgetLayoutTest, LegacyGridKeepsCellThroughAppBarVisibilityChanges)
{
    // 100% DPI: MenuBar (24 DIP) + kWidgetMargin (24 DIP) = 48 DIP from monitor top,
    // identical whether the MenuBar holds a top AppBar (always visible) or releases it (fullscreen / auto-hide).
    const RECT mon{0, 0, 1920, 1080};
    const WidgetDisplay visibleBars{L"d", nullptr, mon, RECT{0, 24, 1920, 996}, true, 0, BarEdge::Bottom, 1.f, true};
    const WidgetDisplay autoHideBars{L"d", nullptr, mon, mon, true, 0, BarEdge::Bottom, 1.f, true};
    const WidgetDisplay noMenuBar{L"d", nullptr, mon, mon, true, 0, BarEdge::Bottom, 1.f, false};

    const RECT waVis = WidgetDisplayGridArea(visibleBars);
    const RECT waAuto = WidgetDisplayGridArea(autoHideBars);
    EXPECT_TRUE(EqualRect(&waVis, &waAuto));
    EXPECT_EQ(waVis.top, 24);
    EXPECT_EQ(waVis.bottom, 1080 - 90);
    EXPECT_EQ(WidgetDisplayRows(visibleBars), WidgetDisplayRows(autoHideBars));

    const RECT topVis = WidgetDisplayCellRect(visibleBars, 0, 0, WidgetSize::Small);
    const RECT topAuto = WidgetDisplayCellRect(autoHideBars, 0, 0, WidgetSize::Small);
    const RECT topNoMenu = WidgetDisplayCellRect(noMenuBar, 0, 0, WidgetSize::Small);
    EXPECT_TRUE(EqualRect(&topVis, &topAuto));
    EXPECT_EQ(topVis.top, 48);
    EXPECT_EQ(topNoMenu.top, 24);

    // 150% DPI on a negative-coordinate secondary display: top row sits at monitor.top + 72 px (48 DIP).
    const RECT secMon{-2560, 0, 0, 1600};
    const WidgetDisplay secVis{L"s", nullptr, secMon, RECT{-2560, 36, 0, 1474}, false, 0, BarEdge::Bottom, 1.5f, true, true, true};
    const WidgetDisplay secAuto{L"s", nullptr, secMon, secMon, false, 0, BarEdge::Bottom, 1.5f, true, true, true};
    const RECT secTopVis = WidgetDisplayCellRect(secVis, 0, 0, WidgetSize::Small);
    const RECT secTopAuto = WidgetDisplayCellRect(secAuto, 0, 0, WidgetSize::Small);
    EXPECT_TRUE(EqualRect(&secTopVis, &secTopAuto));
    EXPECT_EQ(secTopVis.top, 72);

    // Side bar edges also avoid double-deduction when work area already excludes the bar AppBar.
    const WidgetDisplay leftVis{L"l", nullptr, mon, RECT{84, 24, 1920, 1080}, true, 0, BarEdge::Left, 1.f, true};
    const WidgetDisplay leftAuto{L"l", nullptr, mon, mon, true, 0, BarEdge::Left, 1.f, true};
    const RECT waLeftVis = WidgetDisplayGridArea(leftVis);
    const RECT waLeftAuto = WidgetDisplayGridArea(leftAuto);
    EXPECT_TRUE(EqualRect(&waLeftVis, &waLeftAuto));
    EXPECT_EQ(waLeftVis.left, 90);
    EXPECT_EQ(waLeftVis.top, 24);
}

TEST(WidgetLayoutTest, MonitorHardwareIdExtractsPnpSegmentAndRejectsFallbacks)
{
    EXPECT_EQ(MonitorHardwareId(LR"(\\?\DISPLAY#CSW1668#5&1c6d0779&0&UID256#{e6f07b5f-ee97-4a90-b076-33f57bf4eaa7})"), L"CSW1668");
    EXPECT_EQ(MonitorHardwareId(LR"(\\?\DISPLAY#AOC2790#5&2a3b4c5d&0&UID4352#{e6f07b5f-ee97-4a90-b076-33f57bf4eaa7})"), L"AOC2790");
    EXPECT_EQ(MonitorHardwareId(LR"(display\csw1668\5&1c6d0779&0&UID256)"), L"CSW1668");
    EXPECT_EQ(MonitorHardwareId(LR"(\\.\DISPLAY1)"), L"");
    EXPECT_EQ(MonitorHardwareId(L"old"), L"");
    EXPECT_EQ(MonitorHardwareId(L"new"), L"");
    EXPECT_EQ(MonitorHardwareId(L"DEFAULT_MONITOR"), L"");
    EXPECT_EQ(MonitorHardwareId(LR"(\\?\DISPLAY#Default_Monitor#5&123&0&UID0#{e6f07b5f-ee97-4a90-b076-33f57bf4eaa7})"), L"");
}

TEST(WidgetLayoutTest, Tier2HardwareIdRebindHandlesZeroSerialEdpAndRejectsAmbiguityOrEdidConflict)
{
    const std::wstring edpOld = LR"(\\?\DISPLAY#CSW1668#5&1c6d0779&0&UID256#{e6f07b5f-ee97-4a90-b076-33f57bf4eaa7})";
    const std::wstring edpNew = LR"(\\?\DISPLAY#CSW1668#4&2b7e9100&0&UID4352#{e6f07b5f-ee97-4a90-b076-33f57bf4eaa7})";
    const std::wstring extA = LR"(\\?\DISPLAY#AOC2790#5&11111111&0&UID256#{e6f07b5f-ee97-4a90-b076-33f57bf4eaa7})";
    const std::wstring extB = LR"(\\?\DISPLAY#AOC2790#5&22222222&0&UID257#{e6f07b5f-ee97-4a90-b076-33f57bf4eaa7})";
    const std::wstring extC = LR"(\\?\DISPLAY#AOC2790#5&33333333&0&UID258#{e6f07b5f-ee97-4a90-b076-33f57bf4eaa7})";
    auto noEdid = [](const std::wstring&) { return std::vector<BYTE>{}; };

    // 1-to-1 zero-serial eDP rebind updates widgets and seededDisplays without duplicates.
    {
        WidgetLayoutData layout;
        layout.seededDisplays = {edpOld};
        layout.widgets = {{WidgetKind::Clock, WidgetSize::Small, 0, 0, edpOld, {}}};
        std::vector<std::pair<std::wstring, std::wstring>> pairs;
        ASSERT_TRUE(RebindWidgetDisplays(layout.widgets, layout.seededDisplays, {{edpNew}}, noEdid, &pairs));
        ASSERT_EQ(pairs.size(), 1u);
        EXPECT_EQ(pairs[0].first, edpOld);
        EXPECT_EQ(pairs[0].second, edpNew);
        EXPECT_EQ(layout.widgets[0].display, edpNew);
        EXPECT_EQ(layout.seededDisplays, (std::vector<std::wstring>{edpNew}));
    }

    // Rebinding when seededDisplays already contains the target ID drops the old ID without duplicates.
    {
        WidgetLayoutData layout;
        layout.seededDisplays = {edpOld, edpNew};
        layout.widgets = {{WidgetKind::Notes, WidgetSize::Small, 1, 0, edpOld, {}}};
        ASSERT_TRUE(RebindWidgetDisplays(layout.widgets, layout.seededDisplays, {{edpNew}}, noEdid));
        EXPECT_EQ(layout.widgets[0].display, edpNew);
        EXPECT_EQ(layout.seededDisplays, (std::vector<std::wstring>{edpNew}));
    }

    // Ambiguity rejection: two online displays share AOC2790.
    {
        std::vector<WidgetRecord> widgets{{WidgetKind::Clock, WidgetSize::Small, 0, 0, extA, {}}};
        EXPECT_FALSE(RebindWidgetDisplays(widgets, {{extB}, {extC}}, noEdid));
        EXPECT_EQ(widgets[0].display, extA);
    }

    // Conflict rejection: distinct non-empty EDID identities disagree despite same hardware ID.
    {
        std::vector<WidgetRecord> widgets{{WidgetKind::Clock, WidgetSize::Small, 0, 0, extA, {}}};
        auto conflictingEdid = [](const std::wstring& id) { return id.find(L"11111111") != std::wstring::npos ? std::vector<BYTE>{1} : std::vector<BYTE>{2}; };
        EXPECT_FALSE(RebindWidgetDisplays(widgets, {{extB}}, conflictingEdid));
        EXPECT_EQ(widgets[0].display, extA);
    }

    // Settings::displays rebind uses the same two-tier planner.
    {
        Settings s;
        s.displays = std::vector<DisplaySetup>{{.id = edpOld, .widgets = false}};
        s.desktopLyricsDisplay = edpOld;
        std::vector<std::pair<std::wstring, std::wstring>> rebound;
        ASSERT_TRUE(RebindDisplaySettings(s, {{nullptr, edpNew, {}, {}, true}}, &rebound, noEdid));
        ASSERT_EQ(rebound.size(), 1u);
        EXPECT_EQ(rebound[0].first, edpOld);
        EXPECT_EQ(rebound[0].second, edpNew);
        ASSERT_TRUE(s.displays.has_value());
        ASSERT_EQ(s.displays->size(), 1u);
        EXPECT_EQ((*s.displays)[0].id, edpNew);
        EXPECT_EQ((*s.displays)[0].widgets, std::optional<bool>(false));
        EXPECT_EQ(s.desktopLyricsDisplay, edpNew);

        Settings lyricsOnly;
        lyricsOnly.desktopLyricsDisplay = edpOld;
        ASSERT_TRUE(RebindDisplaySettings(lyricsOnly, {{nullptr, edpNew, {}, {}, true}}, nullptr, noEdid));
        EXPECT_EQ(lyricsOnly.desktopLyricsDisplay, edpNew);
        EXPECT_FALSE(lyricsOnly.displays);
    }
}

TEST(WidgetLayoutTest, PhotoPathPersistsAcrossJsonRoundTripAndCopy)
{
    WidgetLayoutData data;
    ASSERT_TRUE(ParseWidgetLayoutJson(LR"({"widgets":[{"id":"aa11bb22","kind":"photos","size":"medium","x":43.5,"y":80.25,
            "folder":"D:\\Photos","photo":"D:\\Photos\\01.jpg","photoMinutes":0}]})",
                                      L"main", data));
    ASSERT_EQ(data.widgets.size(), 1u);
    EXPECT_EQ(data.widgets[0].content.folder, L"D:\\Photos");
    EXPECT_EQ(data.widgets[0].content.photo, L"D:\\Photos\\01.jpg");
    EXPECT_EQ(data.widgets[0].content.photoMinutes, 0);

    WidgetLayoutData restored;
    ASSERT_TRUE(ParseWidgetLayoutJson(SerializeWidgetLayoutJson(data), L"main", restored));
    ASSERT_EQ(restored.widgets.size(), 1u);
    EXPECT_EQ(restored.widgets[0].content.folder, L"D:\\Photos");
    EXPECT_EQ(restored.widgets[0].content.photo, L"D:\\Photos\\01.jpg");
    EXPECT_EQ(restored.widgets[0].content.photoMinutes, 0);
    ASSERT_TRUE(restored.widgets[0].offset);
    EXPECT_EQ(restored.widgets[0].offset->x, 43.5);
    EXPECT_EQ(restored.widgets[0].offset->y, 80.25);

    const std::vector<WidgetDisplay> screens{MakeWidgetDisplay(L"main", 0, 0, 1920, 1080, true), MakeWidgetDisplay(L"second", 1920, 0, 1280, 720)};
    ASSERT_TRUE(SeedMissingWidgetDisplays(restored.widgets, restored.seededDisplays, screens, L"main", true));
    ASSERT_EQ(restored.widgets.size(), 2u);
    const auto& copy = restored.widgets.back();
    EXPECT_EQ(copy.display, L"second");
    EXPECT_EQ(copy.content.folder, L"D:\\Photos");
    EXPECT_EQ(copy.content.photo, L"D:\\Photos\\01.jpg");
    EXPECT_EQ(copy.content.photoMinutes, 0);
    ASSERT_TRUE(copy.offset);
    EXPECT_EQ(copy.offset->x, 43.5);
    EXPECT_EQ(copy.offset->y, 80.25);
}

TEST(WidgetMultiDisplayTest, NarrowDockBlocksOnlyItsRectangleAndWideningDoesNotMoveSavedOffsets)
{
    auto display = MakeWidgetDisplay(L"main", 0, 0, 940, 568, true);
    const RECT narrow{400, 490, 535, 540};
    display.dock = narrow;
    const RECT wanted[]{{50, 390, 210, 550}, {445, 390, 605, 550}, {720, 390, 880, 550}};
    const auto refit = [&] { return FitWidgetRects(WidgetDisplayWorkArea(display), wanted, WidgetBarObstacles(display)); };
    auto fitted = refit();
    ASSERT_TRUE(fitted[0] && fitted[1] && fitted[2]);
    EXPECT_TRUE(EqualRect(&*fitted[0], &wanted[0]));
    EXPECT_FALSE(WidgetRectsOverlap(*fitted[1], narrow));
    EXPECT_TRUE(EqualRect(&*fitted[2], &wanted[2]));

    display.dock = {0, 490, 940, 540};
    fitted = refit();
    for (const auto& rect : fitted) {
        ASSERT_TRUE(rect);
        EXPECT_EQ(rect->bottom, display.dock.top);
    }
    display.dock = narrow;
    fitted = refit();
    ASSERT_TRUE(fitted[0] && fitted[2]);
    EXPECT_TRUE(EqualRect(&*fitted[0], &wanted[0]));
    EXPECT_TRUE(EqualRect(&*fitted[2], &wanted[2]));
}

TEST(WidgetMultiDisplayTest, MenuAndSideDocksAvoidOnlyTheDisplayTheyOccupy)
{
    auto display = MakeWidgetDisplay(L"right", 1920, 0, 940, 568);
    display.menuRect = {1920, 0, 2860, 30};
    const RECT wanted[]{{1944, 24, 2104, 184}, {1944, 240, 2104, 400}};
    display.dock = {1920, 240, 1960, 450};
    auto fitted = FitWidgetRects(display.work, wanted, WidgetBarObstacles(display));
    ASSERT_TRUE(fitted[0] && fitted[1]);
    EXPECT_EQ(fitted[0]->top, display.menuRect.bottom);
    EXPECT_EQ(fitted[1]->left, display.dock.right);

    display.dock = {2820, 240, 2860, 450};
    display.onRight = true;
    const RECT alignedRight[]{WidgetPositionRect(display, {24, 240}, WidgetSize::Small, true)};
    fitted = FitWidgetRects(display.work, alignedRight, WidgetBarObstacles(display));
    ASSERT_TRUE(fitted[0]);
    EXPECT_EQ(fitted[0]->right, display.dock.left);

    const auto other = MakeWidgetDisplay(L"left", 0, 0, 1920, 1080, true);
    const RECT otherWanted[]{WidgetPositionRect(other, {24, 24}, WidgetSize::Small, false)};
    fitted = FitWidgetRects(other.work, otherWanted, WidgetBarObstacles(other));
    ASSERT_TRUE(fitted[0]);
    EXPECT_TRUE(EqualRect(&*fitted[0], &otherWanted[0]));
}

TEST(WidgetMultiDisplayTest, SeedsLegacyGridAgainstDockOnTheConfiguredSide)
{
    const auto main = MakeWidgetDisplay(L"main", 0, 0, 940, 568, true);
    auto other = MakeWidgetDisplay(L"other", 940, 0, 940, 568);
    other.dock = {1835, 20, 1880, 180};
    other.onRight = true;
    std::vector<WidgetRecord> widgets{{WidgetKind::Clock, WidgetSize::Small, 0, 0, main.id}};
    std::vector<std::wstring> seeded{main.id};
    ASSERT_TRUE(SeedMissingWidgetDisplays(widgets, seeded, {main, other}, main.id, true));
    ASSERT_EQ(widgets.size(), 2u);
    EXPECT_EQ(widgets.back().display, other.id);
    EXPECT_TRUE(WidgetCellAvoidsBars(other, widgets.back().col, widgets.back().row, WidgetSize::Small));
    EXPECT_FALSE(WidgetCellAvoidsBars(other, 0, 0, WidgetSize::Small));
}

TEST(WidgetMultiDisplayTest, CapsuleFootprintIncludesClearanceForTheWholeWidget)
{
    auto display = MakeWidgetDisplay(L"main", 0, 0, 940, 568, true);
    display.capsule = {200, 70, 430, 114};
    const RECT wanted[]{WidgetPositionRect(display, {24, 24}, WidgetSize::Medium, false)};
    const auto obstacles = WidgetBarObstacles(display);
    ASSERT_EQ(obstacles.size(), 1u);
    ASSERT_TRUE(WidgetRectsOverlap(wanted[0], obstacles[0]));
    EXPECT_EQ(obstacles[0].right, display.capsule.right + std::lround(kMonitorSafeDip * display.scale));
    const auto fitted = FitWidgetRects(display.work, wanted, obstacles);
    ASSERT_TRUE(fitted[0]);
    EXPECT_FALSE(WidgetRectsOverlap(*fitted[0], obstacles[0]));
}

TEST(WidgetMultiDisplayTest, RefitKeepsValidSavedOffsetsAndRestoresFullFootprints)
{
    auto screen = MakeWidgetDisplay(L"main", 0, 0, 940, 568, true);
    const RECT wanted[]{WidgetPositionRect(screen, {24, 24}, WidgetSize::Large, false), WidgetPositionRect(screen, {24, 24}, WidgetSize::Medium, false),
                        WidgetPositionRect(screen, {205, 205}, WidgetSize::Small, false), WidgetPositionRect(screen, {740, 205}, WidgetSize::Small, false)};
    const auto refit = [&] {
        auto fitted = FitWidgetRects(screen.work, wanted, WidgetBarObstacles(screen));
        for (size_t i = 0; i < fitted.size(); ++i)
            for (size_t j = i + 1; j < fitted.size(); ++j)
                if (fitted[i] && fitted[j])
                    EXPECT_FALSE(WidgetRectsOverlap(*fitted[i], *fitted[j]));
        return fitted;
    };
    auto fitted = refit();
    ASSERT_TRUE(fitted[0] && fitted[3]);
    EXPECT_TRUE(EqualRect(&*fitted[0], &wanted[0]));
    EXPECT_TRUE(EqualRect(&*fitted[3], &wanted[3]));
    screen.dock = {0, 20, 940, 300};
    fitted = refit();
    EXPECT_FALSE(fitted[0]);
    EXPECT_TRUE(fitted[1]);
    screen.dock = {};
    fitted = refit();
    ASSERT_TRUE(fitted[0]);
    EXPECT_TRUE(EqualRect(&*fitted[0], &wanted[0]));
}

TEST(WidgetPlacementTest, TallerCapsuleAvoidsAnAdjacentWidget)
{
    const RECT work{0, 0, 940, 568};
    const RECT widgets[]{{24, 46, 360, 206}};
    const auto single = PlaceMonitorCapsule(work, {}, 250, 22, false, 0, 0, 96, true, {}, widgets);
    const auto dual = PlaceMonitorCapsule(work, {}, 250, 44, false, 0, 0, 96, true, {}, widgets);
    ASSERT_TRUE(single);
    ASSERT_TRUE(dual);
    EXPECT_EQ(single->left, 8);
    EXPECT_EQ(dual->top, 214);
    const RECT all[]{work};
    EXPECT_FALSE(PlaceMonitorCapsule(work, {}, 250, 44, false, 0, 0, 96, true, {}, all));
}

TEST(WidgetPlacementTest, FreeCapsuleMigratesAndRoundTripsAlongsideLegacyGrid)
{
    Settings old;
    old.monitorCapsuleCorner = L"right";
    old.monitorCapsuleVertical = L"top";
    old.monitorCapsuleX = 21;
    old.monitorCapsuleY = 53;
    old.monitorCapsuleDisplayMode = L"fixed";
    old.monitorCapsuleDisplay = L"second";
    WidgetLayoutData data;
    ASSERT_TRUE(ParseWidgetLayoutJson(LR"({"widgets":[{"kind":"music","size":"medium","col":2,"row":1}]})", L"main", data));
    ASSERT_FALSE(data.capsule);
    data.capsule = MigrateMonitorCapsule(old);
    EXPECT_TRUE(data.capsule->alwaysOnTop);
    data.capsule->alwaysOnTop = false;
    WidgetLayoutData loaded;
    ASSERT_TRUE(ParseWidgetLayoutJson(SerializeWidgetLayoutJson(data), L"main", loaded));
    ASSERT_EQ(loaded.widgets.size(), 1u);
    EXPECT_EQ(loaded.widgets.front().col, 2);
    ASSERT_TRUE(loaded.capsule);
    EXPECT_EQ(loaded.capsule->display, L"second");
    EXPECT_EQ(loaded.capsule->displayMode, L"fixed");
    EXPECT_TRUE(loaded.capsule->anchor.right && loaded.capsule->anchor.top);
    EXPECT_EQ(loaded.capsule->anchor.x, 21);
    EXPECT_EQ(loaded.capsule->anchor.y, 53);
    EXPECT_FALSE(loaded.capsule->alwaysOnTop);
}

TEST(WidgetPlacementTest, EarlierOwnerKeepsSavedRectAndReleasesItOnMoveOrShrink)
{
    const RECT work{0, 0, 336, 160};
    const RECT first{0, 0, 160, 160}, second{176, 0, 336, 160};
    const RECT large[]{work, second};
    auto fitted = FitWidgetRects(work, large, {});
    ASSERT_TRUE(fitted[0]);
    EXPECT_TRUE(EqualRect(&*fitted[0], &work));
    EXPECT_FALSE(fitted[1]);

    const RECT shrunk[]{first, second};
    fitted = FitWidgetRects(work, shrunk, {});
    ASSERT_TRUE(fitted[0] && fitted[1]);
    EXPECT_TRUE(EqualRect(&*fitted[0], &first));
    EXPECT_TRUE(EqualRect(&*fitted[1], &second));

    const RECT overlap[]{first, first};
    fitted = FitWidgetRects(first, overlap, {});
    EXPECT_TRUE(fitted[0]);
    EXPECT_FALSE(fitted[1]);
    const RECT moved[]{second, first};
    fitted = FitWidgetRects(work, moved, {});
    ASSERT_TRUE(fitted[0] && fitted[1]);
    EXPECT_TRUE(EqualRect(&*fitted[0], &second));
    EXPECT_TRUE(EqualRect(&*fitted[1], &first));
}

TEST(WidgetPlacementTest, StartupMirrorsAuthoritativeCapsuleDisplay)
{
    Settings settings;
    settings.monitorCapsuleX = 17;
    FreeWidgetPlacement placement;
    placement.displayMode = L"fixed";
    placement.display = L"secondary";
    EXPECT_TRUE(MirrorCapsuleDisplay(settings, placement));
    EXPECT_EQ(settings.monitorCapsuleDisplayMode, L"fixed");
    EXPECT_EQ(settings.monitorCapsuleDisplay, L"secondary");
    EXPECT_EQ(settings.monitorCapsuleX, 17);
    EXPECT_FALSE(MirrorCapsuleDisplay(settings, placement));
}

TEST(WidgetFreePlacementTest, PushesBesideCapsuleAndAllowsDockHeight)
{
    const WidgetDisplay display{L"main",
                                nullptr,
                                {0, 0, 1200, 800},
                                {0, 0, 1200, 800},
                                true,
                                0,
                                std::nullopt,
                                1.f,
                                false,
                                true,
                                false,
                                {350, 730, 900, 790},
                                {},
                                {700, 605, 1050, 710}};
    const auto obstacles = WidgetBarObstacles(display);
    const auto beside = PlaceWidgetRect(display.work, {550, 565, 710, 725}, obstacles, 1.f, true);
    ASSERT_TRUE(beside);
    EXPECT_EQ(beside->right, 692);
    const RECT nextToDock{100, 630, 260, 790};
    const auto atDockHeight = PlaceWidgetRect(display.work, nextToDock, obstacles, 1.f, false);
    ASSERT_TRUE(atDockHeight);
    EXPECT_TRUE(EqualRect(&*atDockHeight, &nextToDock));
}

TEST(WidgetFreePlacementTest, SnapsGapAlignmentAndScreenMarginWithinTwelveDip)
{
    const RECT work{0, 0, 1200, 800};
    const std::vector<RECT> neighbors{{400, 200, 560, 360}};
    const auto snapped = PlaceWidgetRect(work, {236, 212, 396, 372}, neighbors, 1.f, true);
    ASSERT_TRUE(snapped);
    EXPECT_EQ(snapped->right, 384);
    EXPECT_EQ(snapped->top, 200);
    const auto outside = PlaceWidgetRect(work, {223, 213, 383, 373}, neighbors, 1.f, true);
    ASSERT_TRUE(outside);
    EXPECT_EQ(outside->top, 213);
    const auto margin = PlaceWidgetRect(work, {36, 90, 196, 250}, {}, 1.f, true);
    ASSERT_TRUE(margin);
    EXPECT_EQ(margin->left, 24);
}

TEST(WidgetFreePlacementTest, MigrationPreservesPixelsAcrossRestoredAppBars)
{
    const RECT screen{0, 0, 1200, 900};
    for (bool right : {false, true}) {
        WidgetDisplay restored{L"main", nullptr, screen, screen, true, 0, std::nullopt, 1.25f};
        restored.legacyWork = right ? RECT{0, 0, 1140, 900} : RECT{0, 32, 1200, 900};
        WidgetDisplay legacy = restored;
        legacy.work = restored.legacyWork;
        legacy.onRight = right;
        const auto cell = WidgetDisplayCellRect(legacy, 1, 1, WidgetSize::Small);
        const auto offset = MigrateWidgetCell(restored, 1, 1, WidgetSize::Small, right);
        const auto migrated = WidgetPositionRect(restored, offset, WidgetSize::Small, right);
        EXPECT_TRUE(EqualRect(&cell, &migrated));
    }
}

TEST(WidgetFreePlacementTest, MigratesTheOldCellAndReturnsAfterObstaclesClear)
{
    WidgetDisplay display{L"main", nullptr, {-900, 0, 900, 1250}, {-900, 0, 900, 1250}, true, 0, std::nullopt, 1.25f};
    for (bool right : {false, true}) {
        display.onRight = right;
        const auto pos = MigrateWidgetCell(display, 2, 1, WidgetSize::Medium, right);
        const auto wanted = WidgetPositionRect(display, pos, WidgetSize::Medium, right);
        const auto legacy = WidgetDisplayCellRect(display, 2, 1, WidgetSize::Medium);
        EXPECT_TRUE(EqualRect(&wanted, &legacy));
        const std::vector<RECT> obstacles{wanted};
        const auto displaced = PlaceWidgetRect(display.work, wanted, obstacles, 1.25f, false);
        ASSERT_TRUE(displaced);
        EXPECT_FALSE(EqualRect(&wanted, &*displaced));
        const auto restored = PlaceWidgetRect(display.work, wanted, {}, 1.25f, false);
        ASSERT_TRUE(restored);
        EXPECT_TRUE(EqualRect(&wanted, &*restored));
    }
}

TEST(WidgetFreePlacementTest, HandlesOneHundredObstaclesInTheUnobstructedPreviewPath)
{
    std::vector<RECT> obstacles;
    for (LONG i = 0; i < 100; ++i) {
        const LONG x = 300 + (i % 10) * 180, y = (i / 10) * 180;
        obstacles.push_back({x, y, x + 160, y + 160});
    }
    const RECT wanted{70, 83, 230, 243};
    const auto result = PlaceWidgetRect({0, 0, 2400, 2200}, wanted, obstacles, 1.f, false);
    ASSERT_TRUE(result);
    EXPECT_TRUE(EqualRect(&wanted, &*result));
}

namespace {

SecondTrayLayout Tray(size_t count, bool vertical, const SecondTraySize& size = {}, float along = 2000, float across = 1200)
{
    return LayoutSecondTray(count, vertical, size, along, across);
}

} // namespace

TEST(SecondTrayLayoutTest, DefaultsKeepTheFirstSizeAndTheUsersSizeIsTheLeastItTakes)
{
    for (const bool vertical : {false, true}) {
        const auto plain = Tray(4, vertical);
        EXPECT_FLOAT_EQ(vertical ? plain.size.width : plain.size.height, 48);
        EXPECT_FLOAT_EQ(vertical ? plain.size.height : plain.size.width, 164);
        EXPECT_FLOAT_EQ(plain.radius, 24) << "the radius stays within half the short side";
    }
    const SecondTraySize chosen{0, 64, 32, 16, 16};
    const auto column = Tray(4, true, chosen);
    EXPECT_FLOAT_EQ(column.size.width, 64);
    EXPECT_FLOAT_EQ(column.size.height, 212);
    EXPECT_FLOAT_EQ(column.radius, 16);
    EXPECT_FLOAT_EQ(column.icons[0].right - column.icons[0].left, 32);
    EXPECT_FLOAT_EQ(column.icons[1].top - column.icons[0].bottom, 16);

    const SecondTraySize longer{400, 0, 20, 16, 30};
    EXPECT_FLOAT_EQ(Tray(1, false, longer).size.width, 400);
    EXPECT_NEAR((Tray(1, false, longer).icons[0].left + Tray(1, false, longer).icons[0].right) / 2, 200, 0.01f) << "the icons stay centred";
    EXPECT_FLOAT_EQ(Tray(16, false, longer).size.width, 20 + 16 * 36) << "more icons grow it past the chosen length";
    EXPECT_FLOAT_EQ(Tray(4, false, longer).size.width, 400) << "and fewer bring it back";
    EXPECT_FLOAT_EQ(Tray(4, false, {0, 20, 20, 16, 30}).size.height, 36) << "a grip stays around the icons however thin it is asked";
    EXPECT_TRUE(Tray(0, false, longer).cells.empty()) << "empty: hidden";
}

TEST(SecondTrayLayoutTest, AShortScreenTightensTheSpacingThenTheIconsThenLeavesOut)
{
    const SecondTraySize big{0, 0, 64, 40, 80};
    const auto tight = Tray(4, true, {0, 0, 32, 40, 30}, 200);
    EXPECT_FLOAT_EQ(tight.icon, 32) << "spacing first";
    EXPECT_LT(tight.spacing, 40);
    EXPECT_LE(tight.size.height, 200);
    const auto shrunk = Tray(16, true, big, 600);
    EXPECT_EQ(shrunk.cells.size(), 16u);
    EXPECT_LT(shrunk.icon, 64);
    EXPECT_GE(shrunk.icon, kSecondTrayMinIcon);
    EXPECT_LE(shrunk.size.height, 600);
    const auto cut = Tray(16, false, big, 200);
    EXPECT_EQ(cut.cells.size(), 5u) << "what does not fit is not taken over";
    EXPECT_LE(cut.size.width, 200);
    EXPECT_TRUE(Tray(16, false, big, 40).cells.empty());
    const auto thin = Tray(2, false, big, 2000, 60);
    EXPECT_LE(thin.size.height, 60);
    EXPECT_LT(thin.icon, 64);
}

TEST(SecondTrayLayoutTest, SavedPlaceSurvivesAnotherResolutionAndStaysInTheWorkArea)
{
    const RECT left{-2560, -200, 0, 1240}; // a display left of the main one
    const RECT placed = PlaceSecondTray(left, 200, 60, 500, 1000, 8);
    EXPECT_GE(placed.left, left.left + 8);
    EXPECT_EQ(placed.bottom, left.bottom - 8);
    const POINT share = SecondTrayShare(left, placed, 8);
    EXPECT_NEAR(share.x, 500, 1);
    EXPECT_EQ(share.y, 1000);

    const RECT laptop{0, 0, 1280, 672};
    const RECT moved = PlaceSecondTray(laptop, 200, 60, share.x, share.y, 8);
    EXPECT_EQ(moved.bottom, 664) << "kept at the bottom edge on a smaller screen";
    EXPECT_NEAR((moved.left + moved.right) / 2.0, 640.0, 2.0);

    const RECT tiny = PlaceSecondTray(RECT{0, 0, 100, 100}, 400, 60, 1000, 1000, 8);
    EXPECT_EQ(tiny.left, 8) << "wider than the screen: its start stays visible";
}

TEST(SecondTrayLayoutTest, InsertionFollowsTheRowOrColumn)
{
    const auto row = Tray(3, false);
    const auto column = Tray(3, true);
    const auto middle = [](const D2D1_RECT_F& r) { return D2D1::Point2F((r.left + r.right) / 2, (r.top + r.bottom) / 2); };
    for (const auto* layout : {&row, &column}) {
        const bool vertical = layout == &column;
        EXPECT_EQ(TrayInsertionIndex(layout->cells, vertical, D2D1::Point2F(0, 0)), 0u);
        auto at = middle(layout->cells[1]);
        (vertical ? at.y : at.x) += 1;
        EXPECT_EQ(TrayInsertionIndex(layout->cells, vertical, at), 2u);
        EXPECT_EQ(TrayInsertionIndex(layout->cells, vertical, D2D1::Point2F(900, 900)), 3u);
    }
}

TEST(SecondTrayLayoutTest, HiddenPanelListsSavedOrderWithoutTheSecondTraysIcons)
{
    std::vector<TrayIcon> icons(5);
    const wchar_t* names[]{L"resident", L"b", L"second", L"c", L"d"};
    for (size_t i = 0; i < icons.size(); ++i)
        icons[i].exe = names[i];
    const std::vector<const TrayIcon*> hidden{&icons[4], &icons[1], &icons[3]}, second{&icons[2]};
    std::vector<std::wstring> listed;
    for (const auto& icon : ArrangeTrayPanel(icons, hidden, second))
        listed.push_back(icon.exe);
    EXPECT_EQ(listed, (std::vector<std::wstring>{L"resident", L"d", L"b", L"c"}))
        << "hidden icons take their saved order; a resident one keeps its place, the second tray's are not listed";
}

TEST(SecondTrayLayoutTest, OneNumberOnAnIconVouchesThroughOneSourceOnly)
{
    // Two tasks each counting one notice, merged into an icon that paints "1": only one is shown.
    EXPECT_EQ(WinningBadgeSource(1, {{1, true}, {1, true}}), size_t(0));
    // The tray's own 1 stands for no notice (a flash): a tied task that does may vouch, once.
    EXPECT_EQ(WinningBadgeSource(1, {{1, false}, {1, true}, {1, true}}), size_t(1));
    // A smaller count is not what is painted, whatever it could prove.
    EXPECT_EQ(WinningBadgeSource(3, {{1, true}, {3, true}}), size_t(1));
    EXPECT_FALSE(WinningBadgeSource(3, {{1, true}, {3, false}}));
    EXPECT_FALSE(WinningBadgeSource(0, {{0, true}}));
}

TEST(SecondTrayLayoutTest, NumbersStayInsideTheGlassApartAndOffTheirNeighbours)
{
    winrt::com_ptr<IDWriteFactory> dw;
    ASSERT_TRUE(SUCCEEDED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory), reinterpret_cast<IUnknown**>(dw.put()))));
    const float widest = MeasureUiText(dw.get(), L"99+", design::kTypeCaption, DWRITE_FONT_WEIGHT_SEMI_BOLD) + 2 * design::kControlBadgePadX;
    ASSERT_LE(widest, kSecondTrayBadgeMaxW) << "the room is reserved for the widest number";
    const auto overlap = [](const D2D1_RECT_F& a, const D2D1_RECT_F& b) {
        return std::pair{std::max(0.f, std::min(a.right, b.right) - std::max(a.left, b.left)),
                         std::max(0.f, std::min(a.bottom, b.bottom) - std::max(a.top, b.top))};
    };
    const std::pair<float, float> sizes[]{{16.f, 2.f}, {20.f, 2.f}, {20.f, 16.f}, {32.f, 16.f}, {64.f, 2.f}, {64.f, 40.f}};
    for (const bool vertical : {false, true})
        for (const auto& [icon, spacing] : sizes)
            for (const size_t count : {size_t(1), size_t(4), size_t(16)}) {
                SCOPED_TRACE(testing::Message() << vertical << " " << icon << " " << spacing << " " << count);
                const auto layout = Tray(count, vertical, {0, 0, icon, spacing, 80});
                ASSERT_EQ(layout.cells.size(), count);
                for (size_t i = 0; i < count; ++i) {
                    for (const float width : {design::kControlBadgeHeight, widest}) {
                        const auto badge = SecondTrayBadgeRect(layout, i, vertical, width);
                        EXPECT_GE(badge.left, 0);
                        EXPECT_LE(badge.right, layout.size.width);
                        EXPECT_GE(badge.top, 0);
                        EXPECT_LE(badge.bottom, layout.size.height);
                        const auto own = overlap(badge, layout.icons[i]);
                        EXPECT_LE(own.first * own.second, 0.4f * layout.icon * layout.icon) << "its icon stays readable";
                        for (size_t j = 0; j < count; ++j) {
                            if (j == i)
                                continue;
                            const auto other = overlap(badge, layout.icons[j]);
                            EXPECT_EQ(other.first * other.second, 0.f) << "never on a neighbour";
                        }
                    }
                    if (i) {
                        const auto before = SecondTrayBadgeRect(layout, i - 1, vertical, widest), badge = SecondTrayBadgeRect(layout, i, vertical, widest);
                        EXPECT_GE(vertical ? badge.top - before.bottom : badge.left - before.right, 2.f) << "neighbouring numbers read apart";
                        EXPECT_GE(vertical ? layout.icons[i].top - layout.icons[i - 1].bottom : layout.icons[i].left - layout.icons[i - 1].right,
                                  spacing - 0.01f)
                            << "never closer than asked";
                    }
                }
            }
}

namespace {

// A popup stack and a corner column beside a tray at `at`, on a 1920 x 1040 work area.
std::optional<notification::BesideLayout> Beside(RECT at, bool vertical, bool column = false, float scale = 1, RECT work = {0, 0, 1920, 1040},
                                                 float controls = 0)
{
    return notification::BesideTray({at, vertical}, work, scale, 320, 88, 40, controls, column, 8);
}

void ExpectClear(const notification::BesideLayout& l, const RECT& tray, const RECT& work)
{
    RECT hit{};
    EXPECT_FALSE(IntersectRect(&hit, &l.rect, &tray)) << "the cards never cover the tray";
    EXPECT_GE(l.rect.left, work.left);
    EXPECT_GE(l.rect.top, work.top);
    EXPECT_LE(l.rect.right, work.right);
    EXPECT_LE(l.rect.bottom, work.bottom);
}

} // namespace

TEST(SecondTrayLayoutTest, CardsStandBesideTheTrayOnTheSideFacingTheScreen)
{
    using notification::Side;
    const RECT work{0, 0, 1920, 1040};
    const struct {
        RECT tray;
        bool vertical;
        Side side;
        bool up;
    } cases[]{
        {{878, 984, 1042, 1032}, false, Side::Above, true},   // a row at the bottom
        {{878, 8, 1042, 56}, false, Side::Below, false},      // at the top
        {{8, 468, 56, 572}, true, Side::Right, true},         // a column at the left
        {{1864, 200, 1912, 304}, true, Side::Left, false},    // at the right, high: further cards go down
        {{1864, 800, 1912, 904}, true, Side::Left, true},     // low: up
        {{8, 984, 172, 1032}, false, Side::Above, true},      // corners
        {{1748, 8, 1912, 56}, false, Side::Below, false},   {{8, 8, 56, 172}, true, Side::Right, false}, {{1864, 868, 1912, 1032}, true, Side::Left, true},
    };
    for (const auto& c : cases)
        for (const bool column : {false, true}) {
            SCOPED_TRACE(testing::Message() << c.tray.left << "," << c.tray.top << " column " << column);
            const auto l = Beside(c.tray, c.vertical, column);
            ASSERT_TRUE(l);
            EXPECT_EQ(l->flow.side, c.side);
            EXPECT_EQ(l->flow.up, c.up);
            ExpectClear(*l, c.tray, work);
            EXPECT_EQ(l->rect.right - l->rect.left, 320);
            const LONG gap = c.side == Side::Above ? c.tray.top - l->rect.bottom :
                             c.side == Side::Below ? l->rect.top - c.tray.bottom :
                             c.side == Side::Left  ? c.tray.left - l->rect.right :
                                                     l->rect.left - c.tray.right;
            EXPECT_EQ(gap, 8);
        }
}

TEST(SecondTrayLayoutTest, CardsCentreOnTheTrayAndStayOnItsScreen)
{
    const auto row = Beside({878, 984, 1042, 1032}, false);
    ASSERT_TRUE(row);
    EXPECT_EQ(row->rect.left + 160, 960);
    EXPECT_EQ(row->rect.bottom - row->rect.top, 128) << "one card and the stack's edges";
    const auto corner = Beside({1748, 984, 1912, 1032}, false);
    ASSERT_TRUE(corner);
    EXPECT_EQ(corner->rect.right, 1912) << "held inside the margin instead of centred";

    // Beside a column the front card is level with the tray, whichever way the stack grows.
    const auto high = Beside({1864, 200, 1912, 304}, true), low = Beside({1864, 800, 1912, 904}, true);
    ASSERT_TRUE(high);
    ASSERT_TRUE(low);
    EXPECT_EQ(high->rect.top, 252 - 44);
    EXPECT_EQ(low->rect.bottom, 852 + 44);

    // A full column grows away from the tray to the far end of the screen.
    const auto column = Beside({878, 984, 1042, 1032}, false, true, 1, {0, 0, 1920, 1040}, 48);
    ASSERT_TRUE(column);
    EXPECT_EQ(column->rect.top, 8);
    EXPECT_EQ(column->rect.bottom, 976);
    EXPECT_EQ(column->contentTop, 0) << "the capsule stands above the cards";
    EXPECT_FLOAT_EQ(column->viewHeight, 968 - 48);
}

TEST(SecondTrayLayoutTest, CardsScaleWithTheTraysScreenAndGiveUpWhereNothingFits)
{
    // A second display to the left, at 150 %.
    const RECT work{-2560, -200, 0, 1200}, tray{-90, 300, -18, 546};
    const auto l = Beside(tray, true, false, 1.5f, work);
    ASSERT_TRUE(l);
    EXPECT_EQ(l->flow.side, notification::Side::Left);
    EXPECT_EQ(l->rect.right - l->rect.left, 480);
    EXPECT_EQ(tray.left - l->rect.right, 12);
    ExpectClear(*l, tray, work);

    // Too narrow beside a column: above or below it instead.
    const auto narrow = Beside({320, 100, 368, 204}, true, false, 1, {0, 0, 400, 800});
    ASSERT_TRUE(narrow);
    EXPECT_EQ(narrow->flow.side, notification::Side::Below);
    ExpectClear(*narrow, {320, 100, 368, 204}, {0, 0, 400, 800});
    // A tray that fills the screen leaves no side; a screen narrower than a card neither.
    EXPECT_FALSE(Beside({20, 20, 420, 180}, false, false, 1, {0, 0, 440, 200}));
    EXPECT_FALSE(Beside({10, 10, 60, 60}, true, false, 1, {0, 0, 300, 800}));
}

TEST(SecondTrayLayoutTest, CardsArriveFromTheTraysSide)
{
    using notification::Side;
    EXPECT_GT(notification::EnterFrom(Side::Left, 18).x, 0) << "cards left of the tray start to their right";
    EXPECT_LT(notification::EnterFrom(Side::Right, 18).x, 0);
    EXPECT_GT(notification::EnterFrom(Side::Above, 18).y, 0);
    EXPECT_LT(notification::EnterFrom(Side::Below, 18).y, 0);
}
