// A pinned bar entry as stored in settings.json ("pins", docs/SETTINGS-PROTOCOL.md).
#pragma once

#include <algorithm>
#include <cwchar>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace atrium {

struct PinnedApp {
    std::wstring name;  // display name
    std::wstring path;  // .lnk, .exe or other launchable file; may be empty for Store apps
    std::wstring args;  // extra arguments when `path` is an .exe
    std::wstring aumid; // AppUserModelID, empty when unknown
    std::optional<bool> multipleWindows; // absent: browsers and Explorer allow new windows; others reuse
    std::wstring trayGuid; // tray region lists only: GUID of a uniquely identified registration
    bool operator==(const PinnedApp&) const = default;
};

inline bool SameTrayPin(const PinnedApp& a, const PinnedApp& b)
{
    if (!a.trayGuid.empty() && !b.trayGuid.empty())
        return a.trayGuid == b.trayGuid;
    return (!a.path.empty() || !a.aumid.empty()) && _wcsicmp(a.path.c_str(), b.path.c_str()) == 0 && _wcsicmp(a.aumid.c_str(), b.aumid.c_str()) == 0;
}

inline bool SameStoredTrayIdentity(const PinnedApp& a, const PinnedApp& b)
{
    return !a.trayGuid.empty() || !b.trayGuid.empty() ? a.trayGuid == b.trayGuid : SameTrayPin(a, b);
}

template<class Same = decltype(&SameTrayPin)> void DeduplicateTrayPins(std::vector<PinnedApp>& pins, Same same = &SameTrayPin)
{
    std::vector<PinnedApp> unique;
    for (auto& pin : pins) {
        const auto at = std::ranges::find_if(unique, [&](const auto& existing) { return same(existing, pin); });
        if (at == unique.end())
            unique.push_back(std::move(pin));
        else if (at->trayGuid.empty() && !pin.trayGuid.empty())
            *at = std::move(pin);
    }
    pins = std::move(unique);
}

namespace tray {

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

} // namespace tray

} // namespace atrium
