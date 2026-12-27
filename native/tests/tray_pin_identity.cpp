#include "bar_right_ink.h"
#include "bar_right_layout.h"
#include "bar_tray_tasks.h"
#include "shell/taskbar_icon_fit.h"
#include "settings.h"
#include "shell/tray_model.h"
#include "shell/tray_pin_identity.h"
#include "tray_zones.h"
#include "ui/display_setup.h"
#include "ui/tray_tooltip.h"
#include "ui/menu_input.h"

#include <gtest/gtest.h>

using namespace atrium;

namespace {

TEST(TrayPinIdentity, QuitCannotBePickedByTrayPointerOrMismatchedButtons)
{
    constexpr int quitRow = 6;
    using enum MenuButton;
    EXPECT_FALSE(MenuMousePick(quitRow, quitRow, Right, Right, true, true));
    EXPECT_FALSE(MenuMousePick(quitRow, quitRow, Right, Right, false, true));
    EXPECT_FALSE(MenuMousePick(quitRow, quitRow, Right, Left, false, true));
    EXPECT_FALSE(MenuMousePick(-1, quitRow, None, Left, false, true));
    EXPECT_TRUE(MenuMousePick(quitRow, quitRow, Left, Left, false, true));
    EXPECT_TRUE(MenuMousePick(1, 1, Right, Right, false, false));
}

TEST(TrayPinIdentity, RightReleaseCannotTurnATrayGestureIntoABarMenu)
{
    using enum BarRightAction;
    BarRightGesture gesture;
    EXPECT_EQ(gesture.Release(L"", false), Ignore); // release entered from another window
    gesture.Press(L"#tray-pin:1", false);
    EXPECT_EQ(gesture.Release(L"#tray-pin:1", false), PinnedTray);
    gesture.Press(L"#tray-pin:1", false);
    EXPECT_EQ(gesture.Release(L"", false), Ignore); // pin relocated or folded before release
    gesture.Press(L"#tray-pin:1", false);
    gesture.Track(L""); // drag out and back, then release over the original icon
    gesture.Track(L"#tray-pin:1");
    EXPECT_EQ(gesture.Release(L"#tray-pin:1", false), Ignore);
    gesture.Press(L"", false);
    gesture.Cancel(); // BeginDrag cancels the press even if dragging ends before right-button release
    EXPECT_EQ(gesture.Release(L"", false), Ignore);
    gesture.Press(L"", true); // a press during a drag cannot arm a subsequent release
    EXPECT_EQ(gesture.Release(L"", false), Ignore);
    gesture.Press(L"", false);
    EXPECT_EQ(gesture.Release(L"", false), Other); // intentional bar menu still works
}

TEST(TrayPinIdentity, DefaultDockRightPlacementReadsInSettingsOrderAndKeepsTrayWidth)
{
    const std::vector<std::wstring> order(std::begin(kDockRightDefault), std::end(kDockRightDefault));
    std::vector<std::wstring> entries{L"desktop", L"notifications", L"clock", L"nowplaying", L"status", L"ime", L"tray", L"stacks"};
    SortDockRightForPlacement(entries, order, std::identity{});
    const std::vector<std::wstring> rightToLeft{L"desktop", L"notifications", L"clock", L"ime", L"status", L"nowplaying", L"tray", L"stacks"};
    EXPECT_EQ(entries, rightToLeft);

    // Bottom slots touch; the tray chevron and a pin have the same default 12 DIP inset budget.
    constexpr int plate = 47, icon = 30, gap = 0;
    const int trayW = dockink::SlotForInk(dockink::TrayChevronInk(float(icon)), int(Settings{}.statusSpacing));
    const int pinW = dockink::SlotForInk(20.f, int(Settings{}.statusSpacing));
    EXPECT_EQ(pinW, 32);
    EXPECT_GT(trayW, 0);
    EXPECT_LT(trayW, plate);
    // The chevron's ink (11.4 at a 30 DIP icon) is narrower than a 20 DIP tray pin, so its slot
    // is narrower too; both stay below the app plate (DESIGN.md §12).
    EXPECT_LT(trayW, pinW);
    EXPECT_LT(pinW, plate);
    auto place = [&](bool optional, bool pin) {
        std::vector<std::pair<int, std::wstring>> placed;
        int cursor = 500;
        for (const auto& id : entries) {
            if (!optional && (id == L"desktop" || id == L"stacks"))
                continue;
            const int width = id == L"tray" ? trayW : plate;
            const int right = cursor;
            const int left = TakeDockRightSlot(cursor, width, gap, true);
            placed.emplace_back(left, id);
            if (id == L"tray") {
                EXPECT_EQ(right - left, trayW);
                if (pin) {
                    const int pinRight = cursor;
                    placed.emplace_back(TakeDockRightSlot(cursor, pinW, gap, true), L"pin");
                    EXPECT_EQ(pinRight - placed.back().first, pinW);
                    EXPECT_EQ(left - pinRight, gap);
                }
            }
        }
        std::ranges::sort(placed);
        std::vector<std::wstring> ids;
        for (const auto& slot : placed)
            ids.push_back(slot.second);
        return ids;
    };
    const std::vector<std::wstring> visible{L"tray", L"nowplaying", L"status", L"ime", L"clock", L"notifications"};
    const std::vector<std::wstring> full{L"stacks", L"pin", L"tray", L"nowplaying", L"status", L"ime", L"clock", L"notifications", L"desktop"};
    EXPECT_EQ(place(false, false), visible);
    EXPECT_EQ(place(true, true), full);
}

TEST(TrayPinIdentity, BottomDockKeepsAppsLooserThanStatus)
{
    constexpr int plate = 47, icon = 30, appGap = 16;
    const int statusGap = int(Settings{}.statusSpacing);
    constexpr int appInkGap = plate - icon + appGap;
    EXPECT_EQ(appInkGap, 33);
    EXPECT_GT(appInkGap, statusGap);
    constexpr int clockInk = 54;
    const int clockWidth = dockink::SlotForInk(clockInk, statusGap);
    EXPECT_EQ(clockWidth, 66);
    for (const int gap : {0, 12, 40}) {
        EXPECT_EQ(dockink::SlotForInk(clockInk, gap) - clockInk, gap);
        EXPECT_EQ(dockink::SlotForInk(20, gap) - 20, gap);
        EXPECT_EQ(plate - icon + appGap, 33);
    }
    for (const int odd : {7, 13}) {
        const float inset = (dockink::SlotForInk(clockInk, odd) - clockInk) / 2.f;
        EXPECT_FLOAT_EQ(inset, odd == 7 ? 3.5f : 6.5f);
        EXPECT_FLOAT_EQ(inset * 2, float(odd));
    }
    const int clockInset = (clockWidth - clockInk) / 2;
    EXPECT_EQ(clockInset, 6);
    EXPECT_EQ(2 * clockInset, 12);
    const float imeInk = dockink::ImeInk(float(icon));
    const int imeWidth = dockink::SlotForInk(imeInk, statusGap);
    int cursor = 800;
    const int clockLeft = TakeDockRightSlot(cursor, clockWidth, 0, true);
    const int imeLeft = TakeDockRightSlot(cursor, imeWidth, 0, true);
    EXPECT_EQ(DockHitBoundary(imeLeft + imeWidth, 0), clockLeft);
    EXPECT_NEAR(clockInset + (float(imeWidth) - imeInk) / 2.f, 12.f, 0.5f);
    EXPECT_EQ(DockHitBoundary(100, 5), 103); // odd inter-slot gap on other edges
    // Glyph inks come from the painters' proportions, not from the slot: the chevron (a 12-unit
    // wide 24-grid path in a 0.54 live area) is the narrowest, the bell and the five music bars
    // are wider; the speaker and battery fill their glyph box.
    EXPECT_LT(dockink::TrayChevronInk(float(icon)), dockink::BellInk(float(icon)));
    EXPECT_LT(dockink::BellInk(float(icon)), dockink::MusicInk(float(icon)));
    EXPECT_LT(dockink::MusicInk(float(icon)), float(plate));
    EXPECT_NEAR(dockink::SpeakerInk(float(plate)), 0.90f * 0.54f * plate, 0.01f);
    EXPECT_NEAR(dockink::BatteryInk(float(plate)), 0.96f * 0.54f * plate, 0.01f);
    // The status composite's spacing no longer follows the app pitch.
    const float statusPitch = dockink::CompactStatusPitch(float(plate), statusGap);
    EXPECT_EQ(statusPitch, 37.f);
    const float span = dockink::StatusInk(L"icons", true, true, true, true, float(icon), float(plate), statusPitch);
    EXPECT_NEAR(span, 74.f + dockink::BatteryInk(float(plate)), 0.01f);
    EXPECT_NEAR(dockink::StatusInk(L"ring", true, true, true, true, float(icon), float(plate), statusPitch), 28.5f, 0.01f);
}

TEST(TrayPinIdentity, BottomDockUsesIndependentDividerClearanceBeforeFittingApps)
{
    const Settings defaults;
    EXPECT_EQ(defaults.groupSpacing, 14);
    EXPECT_EQ(FitDockDividerGap(12, 100), 12);
    EXPECT_EQ(FitDockDividerGap(0, 100), 0);
    EXPECT_EQ(FitDockDividerGap(40, 100), 40);
    EXPECT_EQ(FitDockDividerGap(40, 39), 19);
    EXPECT_EQ(FitDockDividerGap(12, -6), 0);
    // With ample room, changing app pitch only changes the occupied width, not the requested dock clearance.
    for (const int iconSpacing : {2, 40}) {
        constexpr int usable = 500, plate = 47, rightSlots = 120;
        const int roomAfterApps = usable - (3 * plate + 2 * iconSpacing) - rightSlots;
        EXPECT_EQ(FitDockDividerGap(int(defaults.groupSpacing), roomAfterApps), 14);
    }
}

TEST(TrayPinIdentity, TaskbarIconsFitTheirOutlineWithinTheUpscaleLimit)
{
    auto make = [](int w, int h, int opaqueLeft, int opaqueTop, int opaqueRight, int opaqueBottom) {
        std::vector<uint8_t> px(static_cast<size_t>(w) * h * 4, 0);
        for (int y = opaqueTop; y < opaqueBottom; ++y)
            for (int x = opaqueLeft; x < opaqueRight; ++x) {
                uint8_t* p = &px[(static_cast<size_t>(y) * w + x) * 4];
                p[0] = p[1] = p[2] = p[3] = 255;
            }
        return IconImage::FromBgra(w, h, std::move(px));
    };
    // A full-bleed tile is left alone.
    const IconImage tile = make(64, 64, 0, 0, 64, 64);
    EXPECT_FALSE(FitTaskbarIcon(tile).trimmed);
    EXPECT_EQ(FitTaskbarIcon(tile).image.width, 64);
    // An icon with transparent margins is cropped to its ink and scaled up, capped at 1.25×.
    const IconImage padded = make(64, 64, 20, 20, 44, 44); // 24 of 64 ink: 64/24 = 2.67 -> capped
    const auto fit = FitTaskbarIcon(padded);
    EXPECT_TRUE(fit.trimmed);
    EXPECT_FLOAT_EQ(fit.scale, kTaskbarIconMaxUpscale);
    const IconInkBounds ink = TaskbarIconInkBounds(fit.image);
    ASSERT_TRUE(ink.Valid());
    // The hard-edged 24 px source becomes 30 px of solid ink; bilinear edges add about a
    // pixel of soft fringe on each side.
    EXPECT_NEAR(float(ink.right - ink.left), 24.f * kTaskbarIconMaxUpscale, 2.5f);
    EXPECT_NEAR(float((ink.right + ink.left) / 2), 32.f, 1.f);
    // A nearly full icon (56 of 64) is cropped to its outline and scaled to the square (64 / 56).
    const IconImage nearlyFull = make(64, 64, 4, 4, 60, 60);
    const auto fitNear = FitTaskbarIcon(nearlyFull);
    EXPECT_TRUE(fitNear.trimmed);
    EXPECT_NEAR(fitNear.scale, 64.f / 56.f, 0.001f);
    const IconInkBounds nearInk = TaskbarIconInkBounds(fitNear.image);
    ASSERT_TRUE(nearInk.Valid());
    EXPECT_NEAR(float(nearInk.right - nearInk.left), 64.f, 2.f);
    // An empty image stays empty.
    EXPECT_TRUE(FitTaskbarIcon(IconImage{}).image.Empty());

    // The bar's icon cache step: a cached icon is already fitted, so resolving it again keeps the
    // same image and texture id and does not fetch or fit a second time (no repeated upscale).
    TaskbarIconEntry cached{};
    uint64_t nextId = 100;
    int fetches = 0;
    auto fetch = [&] {
        ++fetches;
        return make(64, 64, 20, 20, 44, 44);
    };
    const auto first = ResolveTaskbarIcon(nullptr, 7, 46, nextId, fetch);
    ASSERT_TRUE(first && first->image && first->id == 100);
    EXPECT_EQ(fetches, 1);
    const auto firstInk = TaskbarIconInkBounds(*first->image);
    ASSERT_TRUE(firstInk.Valid());
    cached = *first;
    for (int pass = 0; pass < 3; ++pass) {
        const auto again = ResolveTaskbarIcon(&cached, 7, 46, nextId, fetch);
        ASSERT_TRUE(again && again->image);
        EXPECT_EQ(fetches, 1) << "a cached icon must not be fetched or fitted again";
        EXPECT_EQ(again->id, first->id) << "the texture id must not change between layouts";
        EXPECT_EQ(again->image.get(), first->image.get());
        const auto againInk = TaskbarIconInkBounds(*again->image);
        ASSERT_TRUE(againInk.Valid());
        EXPECT_EQ(againInk.right - againInk.left, firstInk.right - firstInk.left) << "the fitted ink must keep its size";
        EXPECT_EQ(againInk.bottom - againInk.top, firstInk.bottom - firstInk.top);
        cached = *again;
    }
    // No cached image (missing, another size or another version): fetch and fit once for that key.
    const auto otherSize = ResolveTaskbarIcon(&cached, 7, 64, nextId, fetch);
    ASSERT_TRUE(otherSize);
    EXPECT_EQ(fetches, 2);
    EXPECT_NE(otherSize->id, first->id);
    cached = *otherSize;
    const auto newVersion = ResolveTaskbarIcon(&cached, 8, 64, nextId, fetch);
    ASSERT_TRUE(newVersion);
    EXPECT_EQ(fetches, 3);
    EXPECT_EQ(newVersion->version, 8u);
    // A provider that returns nothing is not cached.
    EXPECT_FALSE(ResolveTaskbarIcon(nullptr, 1, 46, nextId, [] { return IconImage{}; }));
    // A full-bleed tile is cached unchanged with its first id.
    const auto tileFirst = ResolveTaskbarIcon(nullptr, 1, 46, nextId, [&] { return make(64, 64, 0, 0, 64, 64); });
    ASSERT_TRUE(tileFirst && tileFirst->image);
    const uint64_t tileId = tileFirst->id;
    cached = *tileFirst;
    const auto tileAgain = ResolveTaskbarIcon(&cached, 1, 46, nextId, [&] { return IconImage{}; });
    ASSERT_TRUE(tileAgain);
    EXPECT_EQ(tileAgain->id, tileId);
}

TEST(TrayPinIdentity, HostedGuidClickRequiresTheSnapshottedRegistration)
{
    const auto hwnd = reinterpret_cast<HWND>(uintptr_t{100});
    const auto replacement = reinterpret_cast<HWND>(uintptr_t{200});
    const HostedRegistration saved{42, hwnd, 7};
    EXPECT_TRUE(CanSendToHostedRegistration(saved, saved, 42));
    EXPECT_FALSE(CanSendToHostedRegistration(saved, HostedRegistration{42, replacement, 7}, 42));
    EXPECT_FALSE(CanSendToHostedRegistration(saved, HostedRegistration{42, hwnd, 8}, 42));
    EXPECT_FALSE(CanSendToHostedRegistration(saved, HostedRegistration{43, hwnd, 7}, 43));
    EXPECT_FALSE(CanSendToHostedRegistration(saved, saved, 43)); // OS handle reused before dispatch
    EXPECT_TRUE(CanSendToHostedRegistration(std::nullopt, HostedRegistration{43, replacement, 8}, 43));
}

TEST(TrayPinIdentity, DuplicatePathKeepsTheGuidButOtherGuidsStayDistinct)
{
    const PinnedApp bare{.path = L"C:\\apps\\weixin.exe"};
    const PinnedApp identified{.path = L"C:\\Apps\\Weixin.exe", .trayGuid = L"{6da68f06-00f1-4e6e-8158-7f1ffd4f9db9}"};
    auto otherRegistration = identified;
    otherRegistration.trayGuid = L"{fda68f06-00f1-4e6e-8158-7f1ffd4f9db9}";
    std::vector<PinnedApp> pins{bare, identified, bare, otherRegistration};
    DeduplicateTrayPins(pins);
    const std::vector<PinnedApp> expected{identified, otherRegistration};
    EXPECT_EQ(pins, expected);
    auto otherPackage = bare;
    otherPackage.aumid = L"package!App";
    EXPECT_FALSE(SameTrayPin(bare, otherPackage));
}

TEST(TrayPinIdentity, GuidSurvivesRestartAndDoesNotFallBackByApp)
{
    const auto guid = tray::NormalizeTrayGuid(L"{6DA68F06-00F1-4E6E-8158-7F1FFD4F9DB9}");
    ASSERT_EQ(guid, L"{6da68f06-00f1-4e6e-8158-7f1ffd4f9db9}");
    EXPECT_TRUE(tray::NormalizeTrayGuid(L"{00000000-0000-0000-0000-000000000000}").empty());

    TrayIcon hosted, explorer, other;
    hosted.hostKey = L"guid:" + guid;
    hosted.pid = 42;
    explorer.recordId = L"guid:" + guid;
    explorer.shell = {11, 22, 33};
    explorer.packageFamily = other.packageFamily = L"example_publisher";
    other.hostKey = L"hwnd:100:1";
    other.pid = 43;
    const tray_detail::TrayPinIdentity pin{guid, {}, L"example_publisher"};
    std::vector<TrayIcon> before{hosted, other}, after{other, explorer};
    EXPECT_EQ(tray_detail::SelectTrayPin(before, pin), &before[0]);
    EXPECT_EQ(tray_detail::SelectTrayPin(before, pin, 42), nullptr); // Atrium's own tray icon is not pinnable
    EXPECT_EQ(tray_detail::SelectTrayPin(before, pin, 43), &before[0]);
    EXPECT_EQ(tray_detail::SelectTrayPin(after, pin), &after[1]);
    EXPECT_EQ(tray_detail::SelectTrayPin({other}, pin), nullptr);
    EXPECT_EQ(tray_detail::SelectTrayPin({hosted, explorer}, pin), nullptr);
    explorer.weakTrayPinTarget = true;
    EXPECT_EQ(tray_detail::SelectTrayPin({explorer}, pin), nullptr);
}

TEST(TrayPinIdentity, DockShowsOnlyLivePinsAndRestoresSavedOrder)
{
    const std::wstring firstGuid = L"{6da68f06-00f1-4e6e-8158-7f1ffd4f9db9}";
    const std::wstring secondGuid = L"{fda68f06-00f1-4e6e-8158-7f1ffd4f9db9}";
    const std::vector<tray_detail::TrayPinIdentity> saved{{firstGuid}, {secondGuid}};
    TrayIcon first{.hostKey = L"guid:" + firstGuid, .pid = 42};
    const TrayIcon second{.hostKey = L"guid:" + secondGuid, .pid = 43};
    auto owners = [&](const std::vector<TrayIcon>& snapshot) {
        std::vector<DWORD> result;
        for (auto* icon : FindLiveDockTrayPins(snapshot, saved, 99))
            result.push_back(icon->OwnerPid());
        return result;
    };
    EXPECT_EQ(owners({second, first}), (std::vector<DWORD>{42, 43}));
    EXPECT_EQ(owners({second}), (std::vector<DWORD>{43})); // first process exited; registration was pruned
    EXPECT_TRUE(owners({}).empty()); // neither registered, regardless of saved pins
    first.pid = 0;
    EXPECT_EQ(owners({second, first}), (std::vector<DWORD>{43})); // no actionable live owner
    first.pid = 44;
    EXPECT_EQ(owners({second, first}), (std::vector<DWORD>{44, 43})); // restarted with a different PID
}

TEST(TrayPinIdentity, ThreeZonesAreExclusiveAndFallBackWithoutLosingOfflineOrder)
{
    const PinnedApp a{.trayGuid = L"{aaaaaaaa-0000-0000-0000-000000000001}"};
    const PinnedApp b{.trayGuid = L"{bbbbbbbb-0000-0000-0000-000000000002}"};
    const PinnedApp c{.trayGuid = L"{cccccccc-0000-0000-0000-000000000003}"};
    const PinnedApp offline{.trayGuid = L"{dddddddd-0000-0000-0000-000000000004}"};
    const std::vector<TrayIcon> icons{
        {.hostKey = L"guid:" + a.trayGuid, .pid = 42}, {.hostKey = L"guid:" + b.trayGuid, .pid = 43}, {.hostKey = L"guid:" + c.trayGuid, .pid = 44}};
    Settings settings;
    settings.trayPins = {b};
    settings.trayHiddenOrder = {offline, c};
    settings.secondTrayPins = {offline, a};
    auto zones = tray::ResolveZones(settings, icons, 99);
    EXPECT_EQ(zones.resident, (std::vector<const TrayIcon*>{&icons[1]}));
    EXPECT_EQ(zones.hidden, (std::vector<const TrayIcon*>{&icons[2]}));
    EXPECT_EQ(zones.second, (std::vector<const TrayIcon*>{&icons[0]}));

    zones = tray::ResolveZones(settings, icons, 99, false);
    EXPECT_TRUE(zones.second.empty());
    EXPECT_EQ(zones.hidden, (std::vector<const TrayIcon*>{&icons[2], &icons[0]}));
    settings.secondTray = false;
    EXPECT_TRUE(tray::ResolveZones(settings, icons, 99).second.empty());
    EXPECT_EQ(settings.secondTrayPins, (std::vector<PinnedApp>{offline, a}));
}

TEST(TrayPinIdentity, ReorderingHiddenPreservesOfflineSlotsAndRevalidatesTheDrag)
{
    const PinnedApp offline{.trayGuid = L"{dddddddd-0000-0000-0000-000000000004}"};
    const std::wstring first = L"{aaaaaaaa-0000-0000-0000-000000000001}";
    const std::wstring second = L"{bbbbbbbb-0000-0000-0000-000000000002}";
    const auto window = reinterpret_cast<HWND>(uintptr_t{100});
    const std::vector<TrayIcon> icons{{.hostKey = L"guid:" + first, .pid = 42, .hostedRegistration = {42, window, 7}},
                                      {.hostKey = L"guid:" + second, .pid = 43, .hostedRegistration = {43, window, 8}}};
    Settings settings;
    settings.trayHiddenOrder = {offline};
    auto stale = icons[1];
    stale.hostedRegistration.uid = 9;
    EXPECT_FALSE(tray::MoveIcon(settings, icons, stale, tray::Zone::Hidden, &icons[0], 99));
    EXPECT_FALSE(tray::MoveIcon(settings, icons, icons[0], tray::Zone::Hidden, &stale, 99));
    EXPECT_EQ(settings.trayHiddenOrder, (std::vector<PinnedApp>{offline}));

    ASSERT_TRUE(tray::MoveIcon(settings, icons, icons[1], tray::Zone::Hidden, &icons[0], 99));
    ASSERT_EQ(settings.trayHiddenOrder.size(), 3u);
    EXPECT_EQ(settings.trayHiddenOrder[0], offline);
    EXPECT_EQ(settings.trayHiddenOrder[1].trayGuid, second);
    EXPECT_EQ(settings.trayHiddenOrder[2].trayGuid, first);
    ASSERT_TRUE(tray::MoveIcon(settings, icons, icons[1], tray::Zone::Resident, nullptr, 99));
    ASSERT_TRUE(tray::MoveIcon(settings, icons, icons[1], tray::Zone::Second, nullptr, 99));
    EXPECT_TRUE(settings.trayPins.empty());
    ASSERT_EQ(settings.secondTrayPins.size(), 1u);
    EXPECT_EQ(settings.secondTrayPins[0].trayGuid, second);
    ASSERT_EQ(settings.trayHiddenOrder.size(), 2u);
    EXPECT_EQ(settings.trayHiddenOrder[0], offline);
    EXPECT_EQ(settings.trayHiddenOrder[1].trayGuid, first);
}

TEST(TrayPinIdentity, AUniqueSavedPackageAliasCanMoveWithoutAnExecutableOrGuid)
{
    const PinnedApp saved{.name = L"Packaged App", .aumid = L"example_publisher!App"};
    const auto window = reinterpret_cast<HWND>(uintptr_t{100});
    const std::vector<TrayIcon> icons{{.hostKey = L"hwnd:100:1", .pid = 42, .packageFamily = L"example_publisher", .hostedRegistration = {42, window, 1}}};
    Settings settings;
    settings.trayPins = {saved};
    ASSERT_TRUE(tray::MoveIcon(settings, icons, icons[0], tray::Zone::Second, nullptr, 99));
    EXPECT_TRUE(settings.trayPins.empty());
    EXPECT_EQ(settings.secondTrayPins, (std::vector<PinnedApp>{saved}));
    ASSERT_TRUE(tray::MoveIcon(settings, icons, icons[0], tray::Zone::Hidden, nullptr, 99));
    EXPECT_TRUE(settings.secondTrayPins.empty());
    EXPECT_EQ(settings.trayHiddenOrder, (std::vector<PinnedApp>{saved}));
}

TEST(TrayPinIdentity, FullZonesCountOfflineSlotsAndNeverConsumeTheSource)
{
    const std::wstring guid = L"{aaaaaaaa-0000-0000-0000-000000000001}";
    const auto window = reinterpret_cast<HWND>(uintptr_t{100});
    const std::vector<TrayIcon> icons{{.hostKey = L"guid:" + guid, .pid = 42, .hostedRegistration = {42, window, 7}}};
    for (auto zone : {tray::Zone::Resident, tray::Zone::Second}) {
        Settings settings;
        settings.trayHiddenOrder = {{.trayGuid = guid}};
        auto& full = zone == tray::Zone::Resident ? settings.trayPins : settings.secondTrayPins;
        for (size_t i = 0; i < Settings::kMaxTrayPins; ++i)
            full.push_back(PinnedApp{.path = L"C:\\Offline\\app" + std::to_wstring(i) + L".exe"});
        const auto before = full;
        EXPECT_FALSE(tray::MoveIcon(settings, icons, icons[0], zone, nullptr, 99));
        EXPECT_EQ(full, before);
        ASSERT_EQ(settings.trayHiddenOrder.size(), 1u);
        EXPECT_EQ(settings.trayHiddenOrder[0].trayGuid, guid);
    }
}

TEST(TrayPinIdentity, SecondTrayMatchesPinnedAndRunningTasksWithoutConsumingOtherInstances)
{
    const auto window = reinterpret_cast<HWND>(uintptr_t{100});
    const std::wstring exe = L"C:\\Apps\\Weixin.exe";
    const std::vector<TrayIcon> icons{{.exe = exe, .pid = 42}, {.exe = exe, .pid = 43}};
    const TrayIcon* second[] = {&icons[0]};
    const std::vector<TaskItem> tasks{{.key = exe, .pinned = true, .windows = {window}, .active = true, .badge = 2, .pid = 42, .running = true},
                                      {.key = WindowItemKey(exe + L"#pid:43", window), .windows = {window}, .pid = 43},
                                      {.key = exe, .pinned = true},
                                      {.key = exe + L"#pid:42", .windows = {window}, .badge = 2, .pid = 42}};
    EXPECT_EQ(FindSecondTrayTask(tasks[0], second, tasks, icons), 0);
    EXPECT_EQ(FindSecondTrayTask(tasks[1], second, tasks, icons), -1);
    EXPECT_EQ(FindSecondTrayTask(tasks[2], second, {}, icons), -1);
    EXPECT_EQ(FindSecondTrayTask(tasks[2], second, {}, std::span(icons).first(1)), 0);
    EXPECT_EQ(FindSecondTrayTask(tasks[3], second, tasks, icons), 0);
    EXPECT_EQ(FindSecondTrayTask(tasks[0], {}, tasks, icons), -1);
    const TaskItem pwa{.key = L"Chrome._crx_abc", .pinned = true, .pid = 42};
    EXPECT_EQ(FindSecondTrayTask(pwa, second, {}, icons), -1);

    const TrayIcon packaged{.packageFamily = L"example_publisher"};
    const TrayIcon* packageTray[] = {&packaged};
    const TaskItem packageTasks[] = {{.key = L"example_publisher!A", .pinned = true}, {.key = L"example_publisher!B", .pinned = true}};
    EXPECT_EQ(FindSecondTrayTask(packageTasks[0], packageTray, packageTasks), -1);

    TrayTaskState state;
    state.Add(tasks[2]);
    EXPECT_EQ(state.window, nullptr);
    state.Add(tasks[0]);
    state.Add(tasks[3]);
    EXPECT_EQ(state.window, window);
    EXPECT_EQ(state.badge, 2);
}

TEST(TrayPinIdentity, SecondTrayMatchesUnboundVersionedPinsOnlyWithUnambiguousLauncherEvidence)
{
    const TaskItem pin{.key = L"com.squirrel.discord.discord", .pinned = true, .pinLauncherExe = L"C:\\Apps\\Discord\\app-1.0.1\\Discord.exe"};
    const std::vector<TrayIcon> icons{{.exe = L"C:\\Apps\\Discord\\app-1.0.2\\Discord.exe", .pid = 42},
                                      {.exe = L"D:\\Apps\\Discord\\app-1.0.2\\Discord.exe", .pid = 43},
                                      {.exe = L"C:\\Apps\\Discord\\app-1.0.2\\helper.exe", .pid = 44},
                                      {.exe = L"C:\\Apps\\Discord\\app-1.0.3\\Discord.exe", .pid = 45}};
    const TrayIcon* held[] = {&icons[0]};
    EXPECT_EQ(FindSecondTrayTask(pin, held, {}, std::span(icons).first(3)), 0);
    EXPECT_EQ(FindSecondTrayTask(pin, held, {}, icons), -1); // second registration outside the component
    for (const auto& icon : std::span(icons).subspan(1, 2)) {
        const TrayIcon* unrelated[] = {&icon};
        EXPECT_EQ(FindSecondTrayTask(pin, unrelated, {}, icons), -1);
    }
    auto borrowed = icons[0];
    borrowed.trustedIdentity = false;
    const TrayIcon* displayOnly[] = {&borrowed};
    EXPECT_EQ(FindSecondTrayTask(pin, displayOnly, {}, std::span(icons).first(3)), -1);

    const TaskItem otherInstance{.key = icons[3].exe, .pid = 45};
    const TaskItem otherPin{.key = L"com.squirrel.discord.second", .pinned = true, .pid = 45, .pinLauncherExe = icons[3].exe};
    const TaskItem sameInstance{.key = icons[0].exe, .pid = 42};
    EXPECT_EQ(FindSecondTrayTask(pin, held, std::span(&otherInstance, 1), std::span(icons).first(3)), -1);
    EXPECT_EQ(FindSecondTrayTask(pin, held, std::span(&otherPin, 1), std::span(icons).first(3)), -1);
    EXPECT_EQ(FindSecondTrayTask(pin, held, std::span(&sameInstance, 1), std::span(icons).first(3)), 0);
    auto pathKey = pin;
    pathKey.key = pin.pinLauncherExe;
    EXPECT_EQ(FindSecondTrayTask(pathKey, held, {}, std::span(icons).first(3)), 0);
    auto bound = pin;
    bound.pid = 45;
    EXPECT_EQ(FindSecondTrayTask(bound, held, {}, std::span(icons).first(3)), -1);
}

TEST(TrayPinIdentity, RunningTaskMatchesPidThenTrustedExeThenExactPackageFamily)
{
    const auto window = reinterpret_cast<HWND>(uintptr_t{100});
    TaskItem task{.key = L"C:\\Apps\\Example.exe", .windows = {window}, .pid = 42};
    auto owner = std::make_shared<TrayIcon>(TrayIcon{.recordId = L"uid:42:4096:1"});
    auto exe = std::make_shared<TrayIcon>(TrayIcon{.exe = L"c:\\APPS\\example.exe", .pid = 43});
    auto package = std::make_shared<TrayIcon>(TrayIcon{.packageFamily = L"example_publisher"});
    const std::vector<std::shared_ptr<const TrayIcon>> pins{exe, package, owner};
    EXPECT_EQ(FindTrayTaskPin(task, pins), 2);
    EXPECT_EQ(FindTrayTaskPin(task, std::span(pins).first(2)), 0);
    task.key = L"C:\\Other\\Example.exe";
    EXPECT_EQ(FindTrayTaskPin(task, std::span(pins).first(2)), -1); // same file name is not enough
    task.key = L"C:\\Apps\\Example.exe#pid:42";
    EXPECT_EQ(FindTrayTaskPin(task, std::span(pins).first(2)), -1); // known different instance
    task.key = L"Example_Publisher!App";
    EXPECT_EQ(FindTrayTaskPin(task, pins), 2);
    EXPECT_EQ(FindTrayTaskPin(task, std::span(pins).first(2)), 1);
    task.key = L"Example_Publisher_Other!App";
    EXPECT_EQ(FindTrayTaskPin(task, std::span(pins).first(2)), -1);
    task.key = exe->exe;
    exe->trustedIdentity = false;
    EXPECT_EQ(FindTrayTaskPin(task, std::span(pins).first(2)), -1);
    const std::vector<std::shared_ptr<const TrayIcon>> ambiguous{owner, std::make_shared<TrayIcon>(*owner)};
    EXPECT_EQ(FindTrayTaskPin(task, ambiguous), -1);
}

TEST(TrayPinIdentity, ResidentTrayFollowsTheDisplaysActualEdgeAndRightSideSwitch)
{
    Settings settings;
    settings.barEdge = L"top";
    settings.displays = std::vector<DisplaySetup>{{.id = L"secondary", .taskbar = true, .barEdge = L"bottom"}};
    const auto visible = [&](std::wstring_view id, bool primary) {
        const auto view = DisplayViewFor(settings, id, primary);
        return ShowsResidentTray(view.edge, view.right && settings.showTray);
    };
    EXPECT_FALSE(visible(L"primary", true));
    EXPECT_TRUE(visible(L"secondary", false));

    settings.barEdge = L"bottom";
    settings.displays->front().barEdge = L"left";
    EXPECT_TRUE(visible(L"primary", true));
    EXPECT_FALSE(visible(L"secondary", false));
    settings.displays->front().barEdge = L"bottom";
    settings.displays->front().right = false;
    EXPECT_FALSE(visible(L"secondary", false));
}

TEST(TrayPinIdentity, SplitWindowKeysMatchTrustedAppsWithoutLosingInstanceIsolation)
{
    const auto window = reinterpret_cast<HWND>(uintptr_t{200});
    const std::wstring exe = L"C:\\Apps\\Example.exe";
    TaskItem task{.key = WindowItemKey(exe, window), .windows = {window}, .pid = 42};
    const auto other = std::make_shared<TrayIcon>(TrayIcon{.exe = L"c:\\apps\\example.exe", .pid = 43});
    EXPECT_EQ(FindTrayTaskPin(task, std::vector<std::shared_ptr<const TrayIcon>>{other}), 0);

    task.key = WindowItemKey(exe + L"#pid:42", window);
    const auto unknown = std::make_shared<TrayIcon>(TrayIcon{.exe = other->exe});
    const auto same = std::make_shared<TrayIcon>(TrayIcon{.pid = 42});
    EXPECT_EQ(FindTrayTaskPin(task, std::vector<std::shared_ptr<const TrayIcon>>{other, unknown}), -1);
    EXPECT_EQ(FindTrayTaskPin(task, std::vector<std::shared_ptr<const TrayIcon>>{other, unknown, same}), 2);
}

TEST(TrayPinIdentity, DockTaskSuppressionUsesOnlyVisiblePinsAndDebouncesDisappearance)
{
    const auto recent = reinterpret_cast<HWND>(uintptr_t{100});
    const auto older = reinterpret_cast<HWND>(uintptr_t{200});
    TaskItem task{.key = L"example", .windows = {recent, older}, .attention = true, .badge = 4, .pid = 42};
    const std::vector<std::shared_ptr<const TrayIcon>> live{std::make_shared<TrayIcon>(TrayIcon{.pid = 42})};
    std::map<std::wstring, ULONGLONG> previous;
    EXPECT_FALSE(PlaceTrayTask(task, {}, 0, true, previous, 50).Suppressed());
    ASSERT_EQ(PlaceTrayTask(task, live, 1, true, previous, 50).pin, 0);
    TrayTaskState state;
    state.Add(task);
    EXPECT_TRUE(state.running);
    EXPECT_TRUE(state.attention);
    EXPECT_EQ(state.badge, 4);
    EXPECT_EQ(state.window, recent);

    previous[task.key] = 0;
    EXPECT_FALSE(PlaceTrayTask(task, live, 0, true, previous, 100).Suppressed()); // pin is in overflow
    EXPECT_FALSE(PlaceTrayTask(task, live, 1, false, previous, 100).Suppressed());
    task.pinned = true;
    EXPECT_FALSE(PlaceTrayTask(task, live, 1, true, previous, 100).Suppressed());
    task.pinned = false;
    previous[task.key] = PlaceTrayTask(task, {}, 0, true, previous, 100).until;
    ASSERT_EQ(previous[task.key], 1100u);
    EXPECT_EQ(PlaceTrayTask(task, {}, 0, true, previous, 1099).until, 1100u); // refresh doesn't extend it
    EXPECT_EQ(PlaceTrayTask(task, live, 1, true, previous, 1099).pin, 0); // came back in time
    EXPECT_FALSE(PlaceTrayTask(task, {}, 0, false, previous, 1099).Suppressed());
    EXPECT_FALSE(PlaceTrayTask(task, {}, 0, true, previous, 1100).Suppressed());
}

TEST(TrayPinIdentity, OnlyUnsentLeftClickCanActivateTheExistingTask)
{
    using enum tray::Outcome;
    EXPECT_TRUE(tray::ShouldActivateTrayTask(tray::Action::Left, Unavailable));
    EXPECT_FALSE(tray::ShouldActivateTrayTask(tray::Action::Left, Observed));
    EXPECT_FALSE(tray::ShouldActivateTrayTask(tray::Action::Left, AcceptedUnconfirmed));
    EXPECT_FALSE(tray::ShouldActivateTrayTask(tray::Action::Right, Unavailable));
    EXPECT_FALSE(tray::ShouldActivateTrayTask(tray::Action::DoubleContinuation, Unavailable));
}

TEST(TrayPinIdentity, MergeSettingDefaultsOnAndRoundTripsOff)
{
    Settings parsed;
    ASSERT_TRUE(Settings::FromJson(L"{}", Settings{}, parsed));
    EXPECT_TRUE(parsed.mergePinnedTrayTasks);
    ASSERT_TRUE(Settings::FromJson(LR"({"mergePinnedTrayTasks":false})", Settings{}, parsed));
    EXPECT_FALSE(parsed.mergePinnedTrayTasks);
    Settings roundTrip;
    ASSERT_TRUE(Settings::FromJson(parsed.ToJson(), Settings{}, roundTrip));
    EXPECT_FALSE(roundTrip.mergePinnedTrayTasks);
}

TEST(TrayPinIdentity, GuidPinRequiresTheSameExplorerRegistrationAfterNotSent)
{
    TrayIcon icon;
    icon.hostKey = L"guid:{6da68f06-00f1-4e6e-8158-7f1ffd4f9db9}";
    icon.exe = L"C:\\Example\\app.exe";
    const tray::ShellSession shell{11, 22, 33};
    const tray::TargetKey other{shell, {1}, L"guid:{fda68f06-00f1-4e6e-8158-7f1ffd4f9db9}", icon.exe, L"Other account"};
    for (const auto [hosted, explorer] :
         {std::pair{tray::HostAction::Left, tray::Action::Left}, std::pair{tray::HostAction::Right, tray::Action::Right},
          std::pair{tray::HostAction::Double, tray::Action::Double}, std::pair{tray::HostAction::DoubleContinuation, tray::Action::DoubleContinuation}}) {
        icon.explorerTarget.reset();
        icon.strictPinnedClick = false;
        EXPECT_EQ(tray_detail::HostedClickFallback(icon, hosted), explorer); // normal item preserves the program fallback
        icon.strictPinnedClick = true;
        EXPECT_FALSE(tray_detail::HostedClickFallback(icon, hosted));
        icon.explorerTarget = other;
        EXPECT_FALSE(tray_detail::HostedClickFallback(icon, hosted));
        icon.explorerTarget->identity.clear(); // runtime evidence alone cannot prove the saved GUID
        EXPECT_FALSE(tray_detail::HostedClickFallback(icon, hosted));
        icon.explorerTarget->identity = icon.hostKey;
        EXPECT_EQ(tray_detail::HostedClickFallback(icon, hosted), explorer);
    }
    EXPECT_EQ(tray::ResolveTarget(icon.ActionTarget(), shell, {other}).reason, tray::Resolution::Conflict);
    EXPECT_EQ(tray::ResolveTarget(icon.ActionTarget(), shell, {other, *icon.explorerTarget}).reason, tray::Resolution::Ambiguous);
    EXPECT_EQ(tray::ResolveTarget(icon.ActionTarget(), shell, {*icon.explorerTarget}).index, 0u);
}

TEST(TrayPinIdentity, PinWithoutGuidAlsoRequiresTheSameRegistrationAfterNotSent)
{
    TrayIcon icon;
    icon.hostKey = L"hwnd:1000:1"; // host stores HWND in hex, Explorer stores it in decimal
    icon.pid = 42;
    icon.exe = L"C:\\Example\\app.exe";
    const tray::ShellSession shell{11, 22, 33};
    const tray::TargetKey other{shell, {1}, L"uid:42:8192:1", icon.exe, L"Other registration"};
    const tray::TargetKey selected{shell, {1}, L"uid:42:4096:1", icon.exe, L"Selected registration"};
    for (const auto [hosted, explorer] :
         {std::pair{tray::HostAction::Left, tray::Action::Left}, std::pair{tray::HostAction::Right, tray::Action::Right},
          std::pair{tray::HostAction::Double, tray::Action::Double}, std::pair{tray::HostAction::DoubleContinuation, tray::Action::DoubleContinuation}}) {
        icon.explorerTarget.reset();
        icon.strictPinnedClick = false;
        EXPECT_EQ(tray_detail::HostedClickFallback(icon, hosted), explorer);
        icon.strictPinnedClick = true;
        EXPECT_FALSE(tray_detail::HostedClickFallback(icon, hosted));
        icon.explorerTarget = other; // same EXE, PID and UID, but different HWND
        EXPECT_FALSE(tray_detail::HostedClickFallback(icon, hosted));
        icon.explorerTarget = selected;
        EXPECT_EQ(tray_detail::HostedClickFallback(icon, hosted), explorer);
    }
    EXPECT_EQ(tray::ResolveTarget(icon.ActionTarget(), shell, {other}).reason, tray::Resolution::Conflict);
    EXPECT_EQ(tray::ResolveTarget(icon.ActionTarget(), shell, {selected}).index, 0u);
}

TEST(TrayPinIdentity, PresentMalformedGuidDoesNotDowngradeToAProgramPin)
{
    Settings parsed;
    ASSERT_TRUE(Settings::FromJson(LR"({"trayPins":[{"path":"a.exe","trayGuid":null},{"path":"b.exe","trayGuid":12},
        {"path":"c.exe","trayGuid":""},{"path":"d.exe","trayGuid":"invalid"},{"path":"upper.exe","trayGuid":"{6DA68F06-00F1-4E6E-8158-7F1FFD4F9DB9}"},
        {"path":"plus.exe","trayGuid":"{6da68f06-+0f1-4e6e-8158-7f1ffd4f9db9}"},
        {"path":"valid.exe","trayGuid":"{6da68f06-00f1-4e6e-8158-7f1ffd4f9db9}"},{"path":"legacy.exe"}]})",
                                   Settings{}, parsed));
    ASSERT_EQ(parsed.trayPins.size(), 2u);
    EXPECT_EQ(parsed.trayPins[0].path, L"valid.exe");
    EXPECT_EQ(parsed.trayPins[0].trayGuid, L"{6da68f06-00f1-4e6e-8158-7f1ffd4f9db9}");
    EXPECT_EQ(parsed.trayPins[1].path, L"legacy.exe");
    EXPECT_TRUE(parsed.trayPins[1].trayGuid.empty());
}

TEST(TrayPinIdentity, UniqueApplicationBindingRejectsMultipleRegistrations)
{
    TrayIcon first, second;
    first.packageFamily = second.packageFamily = L"example_publisher";
    first.hostKey = L"hwnd:100:1";
    first.pid = 42;
    second.hostKey = L"hwnd:200:1";
    // An unclickable second icon is still identity evidence; it must not break the tie.
    const tray_detail::TrayPinIdentity pin{{}, {}, L"example_publisher"};
    const std::vector<TrayIcon> unique{first};
    EXPECT_EQ(tray_detail::SelectTrayPin(unique, pin), &unique[0]);
    EXPECT_EQ(tray_detail::SelectTrayPin({first, second}, pin), nullptr);
    first.trustedIdentity = false;
    EXPECT_EQ(tray_detail::SelectTrayPin({first}, pin), nullptr);
}

TEST(TrayPinIdentity, BrowserShortcutsCannotInheritTrayIdentityOrSavedGuid)
{
    detail::TaskPin browser;
    browser.aumid = L"Browser_example!App";
    browser.arguments = L"--start-minimized";
    ASSERT_TRUE(tray_detail::ResolveTrayPinIdentity(browser));
    for (const wchar_t* args : {L"--APP-ID=site", L"\"--app\" https://example.test", L"--profile-directory Profile", L"--user-data-dir=Other", L"-P profile"}) {
        auto app = browser;
        app.arguments = args; // also covers arguments read from a shortcut
        EXPECT_FALSE(tray_detail::ResolveTrayPinIdentity(app)) << args;
    }
    browser.app.args = L"--app-id=site";
    browser.app.trayGuid = L"{6da68f06-00f1-4e6e-8158-7f1ffd4f9db9}";
    EXPECT_FALSE(tray_detail::ResolveTrayPinIdentity(browser));
    browser.app.args.clear();
    browser.installedWebApp = true; // _crx_ AUMID, even without explicit arguments
    EXPECT_FALSE(tray_detail::ResolveTrayPinIdentity(browser));
}

TEST(TrayPinIdentity, OpenDockOverflowTracksRegistrationAndWidthWithoutFilteringTop)
{
    const tray::TargetKey oldRegistration{{11, 22, 33}, {1}, L"guid:A", L"app.exe", L"Old"};
    const tray::TargetKey newRegistration{{44, 55, 66}, {2}, L"guid:A", L"app.exe", L"New"};
    tray::DockOverflowSlots dock{1, {oldRegistration}};
    tray::DockOverflowSlots top;
    EXPECT_TRUE(dock.Hides(oldRegistration));
    EXPECT_FALSE(dock.Hides(newRegistration));
    EXPECT_FALSE(dock.Update(2, {newRegistration}));
    EXPECT_TRUE(dock.Update(1, {newRegistration}));
    EXPECT_FALSE(dock.Hides(oldRegistration));
    EXPECT_TRUE(dock.Hides(newRegistration));
    EXPECT_TRUE(dock.Update(1, {})); // the bar narrowed and ran out of resident slots
    EXPECT_FALSE(dock.Hides(newRegistration));
    EXPECT_FALSE(top.Update(1, {newRegistration}));
    EXPECT_FALSE(top.Hides(newRegistration));
}

TEST(TrayPinIdentity, PrivacySuppressesAccountTipAndExecutableFallback)
{
    const std::wstring tip = L"Synthetic account\nUnread";
    EXPECT_TRUE(TrayPinTooltip(true, tip, L"C:\\Example\\app.exe").empty());
    EXPECT_TRUE(TrayPinTooltip(true, {}, L"C:\\Example\\app.exe").empty());
    EXPECT_EQ(TrayPinTooltip(false, tip, {}), L"Synthetic account");
    EXPECT_EQ(TrayPinTooltip(false, {}, L"C:\\Example\\app.exe"), L"app.exe");
}

TEST(TrayPinIdentity, SpaceOnlyAllowsWholeSlots)
{
    EXPECT_EQ(tray::FitTrayPins(4, 35, 32, 4), 0);
    EXPECT_EQ(tray::FitTrayPins(4, 72, 32, 4), 2);
    EXPECT_EQ(tray::FitTrayPins(4, 108, 48, 6), 2); // 150% scale
    EXPECT_EQ(tray::FitTrayPins(1, 180, 32, 4), 1);
}

} // namespace
