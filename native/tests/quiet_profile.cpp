#include "settings.h"

#include <gtest/gtest.h>

namespace {

TEST(QuietProfileTest, LegacyHideBannersRemainsASettingsField)
{
    using atrium::Settings;
    Settings saved;
    ASSERT_TRUE(Settings::FromJson(LR"({"hideBanners":true})", Settings{}, saved));
    EXPECT_TRUE(saved.hideBanners);
    EXPECT_NE(saved.ToJson().find(L"\"hideBanners\":true"), std::wstring::npos);
}

} // namespace
