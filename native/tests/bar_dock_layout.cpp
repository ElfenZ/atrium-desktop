// Bottom-bar dock layout: the visible-gap slots of the right-hand entries, the divider
// clearance, the order setting, and fitting taskbar icons to their outline.
#include "bar_right_ink.h"
#include "bar_right_layout.h"
#include "shell/taskbar_icon_fit.h"
#include "settings.h"

#include <gtest/gtest.h>

using namespace atrium;

namespace {

TEST(BarDockLayout, DefaultDockRightPlacementReadsInSettingsOrderAndKeepsTrayWidth)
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

TEST(BarDockLayout, BottomDockKeepsAppsLooserThanStatus)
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

TEST(BarDockLayout, BottomDockUsesIndependentDividerClearanceBeforeFittingApps)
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

TEST(BarDockLayout, TaskbarIconsFitTheirOutlineWithinTheUpscaleLimit)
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

} // namespace
