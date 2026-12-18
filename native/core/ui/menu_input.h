// Resolve context-menu gestures consistently across bar entries.
#pragma once

#include <optional>
#include <string>
#include <string_view>
#include <utility>

namespace atrium {

enum class MenuButton { None, Left, Right };

constexpr bool MenuMousePick(int pressedRow, int releasedRow, MenuButton down, MenuButton up, bool synthetic, bool primaryOnly)
{
    return !synthetic && releasedRow >= 0 && pressedRow == releasedRow && down != MenuButton::None && down == up && (!primaryOnly || up == MenuButton::Left);
}

inline constexpr wchar_t kTrayPinKeyPrefix[] = L"#tray-pin:";

enum class BarRightAction { Ignore, PinnedTray, Other };

// The empty hit is the bar's background, distinct from having no press.
class BarRightGesture {
public:
    void Press(std::wstring key, bool dragging)
    {
        if (dragging)
            Cancel();
        else
            pressed_ = std::move(key);
    }
    void Track(std::wstring_view key)
    {
        if (pressed_ && *pressed_ != key)
            Cancel();
    }
    void Cancel() { pressed_.reset(); }
    BarRightAction Release(std::wstring_view key, bool dragging)
    {
        const auto pressed = std::exchange(pressed_, std::nullopt);
        if (dragging || !pressed || *pressed != key)
            return BarRightAction::Ignore;
        return key.starts_with(kTrayPinKeyPrefix) ? BarRightAction::PinnedTray : BarRightAction::Other;
    }

private:
    std::optional<std::wstring> pressed_;
};

} // namespace atrium
