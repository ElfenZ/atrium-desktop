// Saved tray identity format, independent of the Explorer and tray-host wire keys.
#pragma once

#include <algorithm>
#include <cstddef>
#include <optional>
#include <string>
#include <string_view>

namespace atrium::tray {

// Accept only a nonzero GUID in the format produced by StringFromGUID2.
inline std::wstring NormalizeTrayGuid(std::wstring_view value)
{
    if (value.size() != 38 || value.front() != L'{' || value.back() != L'}')
        return {};
    std::wstring result(value);
    bool nonzero = false;
    for (size_t i = 1; i + 1 < result.size(); ++i) {
        auto& ch = result[i];
        if (i == 9 || i == 14 || i == 19 || i == 24) {
            if (ch != L'-')
                return {};
            continue;
        }
        if (ch >= L'A' && ch <= L'F')
            ch += L'a' - L'A';
        if (!((ch >= L'0' && ch <= L'9') || (ch >= L'a' && ch <= L'f')))
            return {};
        nonzero |= ch != L'0';
    }
    return nonzero ? result : std::wstring{};
}

// These switches select a web app or browser profile. Match complete switch names
// in the folded command line, including quoted switches and separate values.
inline bool HasTrayIdentityArguments(std::wstring_view command)
{
    for (const std::wstring_view flag : {L"--app-id", L"--app", L"--profile-directory", L"--user-data-dir", L"--profile", L"-profile", L"-p", L"-app"}) {
        for (size_t pos = command.find(flag); pos != std::wstring_view::npos; pos = command.find(flag, pos + flag.size())) {
            constexpr std::wstring_view separators = L" \t\r\n\"";
            const size_t end = pos + flag.size();
            if ((pos == 0 || separators.find(command[pos - 1]) != std::wstring_view::npos) &&
                (end == command.size() || command[end] == L'=' || separators.find(command[end]) != std::wstring_view::npos))
                return true;
        }
    }
    return false;
}

// Count every matching candidate, even a candidate that cannot currently be clicked.
// An unclickable second icon is still evidence of ambiguity.
template<class Range, class Matches> std::optional<size_t> UniqueTrayMatch(const Range& icons, Matches matches)
{
    std::optional<size_t> index;
    for (size_t i = 0; i < icons.size(); ++i) {
        if (!matches(icons[i]))
            continue;
        if (index)
            return std::nullopt;
        index = i;
    }
    return index;
}

// The Dock's right-hand slots (tray chevron, tray pin) follow DESIGN.md §12's visible-gap rule:
// the glyph's ink plus the plate's air (Bar::ComputeRightWidths, bar_right_ink.h). Only the fit
// calculation below is shared here.

// The chevron and existing bar items are already reserved. Take whole slots only.
inline int FitTrayPins(int pinCount, int available, int slotWidth, int gap) { return std::min(pinCount, std::max(0, available) / (slotWidth + gap)); }

} // namespace atrium::tray
