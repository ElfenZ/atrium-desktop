// Privacy rules shared by the tray panel and resident tray icons.
#pragma once

#include "shell/tray_match.h"

#include <shlwapi.h>
#include <windows.h>

namespace atrium {

inline bool TrayPrivacyEnabled()
{
    wchar_t privacy[8]{};
    return GetEnvironmentVariableW(L"ATRIUM_PRIVACY", privacy, 8) != 0 && privacy[0] == L'1';
}

inline std::wstring TrayPinTooltip(bool privacy, const std::wstring& tip, const std::wstring& exe)
{
    if (privacy)
        return {};
    return tip.empty() ? PathFindFileNameW(exe.c_str()) : tray::Title(tip);
}

} // namespace atrium
