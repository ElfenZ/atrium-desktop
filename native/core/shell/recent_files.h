// Reads recently opened files from Windows' Recent folder (%APPDATA%\Microsoft\Windows\Recent),
// resolving .lnk shortcuts to existing local files ordered newest first.
#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace atrium::recent {

struct Entry {
    std::wstring path;
    std::wstring name;
    std::wstring folder;
    int64_t modifiedFileTime = 0; // .lnk last-write UTC FILETIME
};

// Pure helpers (unit-tested).
std::pair<std::wstring, std::wstring> SplitFileNameAndFolder(std::wstring_view path);
bool IsLocalDriveFilePath(std::wstring_view path);

// Enumerates and resolves up to `maxItems` existing files from Windows' Recent folder.
// Safe to call from a background worker thread (initializes COM on that thread).
std::vector<Entry> LoadRecentFiles(size_t maxItems = 200);

} // namespace atrium::recent
