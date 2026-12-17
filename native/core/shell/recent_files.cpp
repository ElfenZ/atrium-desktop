// Reads recently opened files from Windows' Recent folder via IShellLinkW.
#include "shell/recent_files.h"

#include "localization_format.h"

#include <windows.h>
#include <knownfolders.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <winrt/base.h>

#include <algorithm>
#include <cwctype>
#include <unordered_set>

namespace atrium::recent {

namespace {

struct LinkFile {
    std::wstring fullPath;
    int64_t modified = 0;
};

int64_t FileTimeToInt64(const FILETIME& ft) { return static_cast<int64_t>((static_cast<uint64_t>(ft.dwHighDateTime) << 32) | ft.dwLowDateTime); }

std::wstring ResolveShortcutTarget(IShellLinkW* link, IPersistFile* persist, const std::wstring& lnkPath)
{
    if (!link || !persist || FAILED(persist->Load(lnkPath.c_str(), STGM_READ)))
        return {};
    wchar_t target[MAX_PATH * 4] = {};
    if (FAILED(link->GetPath(target, static_cast<int>(std::size(target)), nullptr, SLGP_RAWPATH)))
        return {};
    return target;
}

} // namespace

std::pair<std::wstring, std::wstring> SplitFileNameAndFolder(std::wstring_view path)
{
    const size_t slash = path.find_last_of(L"\\/");
    if (slash == std::wstring_view::npos)
        return {std::wstring(path), {}};
    std::wstring name(path.substr(slash + 1));
    std::wstring folder(path.substr(0, slash == 2 && path[1] == L':' ? 3 : slash));
    return {std::move(name), std::move(folder)};
}

bool IsLocalDriveFilePath(std::wstring_view path)
{
    return path.size() >= 4 && std::iswalpha(static_cast<wint_t>(path[0])) != 0 && path[1] == L':' && (path[2] == L'\\' || path[2] == L'/');
}

std::vector<Entry> LoadRecentFiles(size_t maxItems)
{
    std::vector<Entry> out;
    if (maxItems == 0)
        return out;

    PWSTR recentDir = nullptr;
    if (FAILED(SHGetKnownFolderPath(FOLDERID_Recent, KF_FLAG_DEFAULT, nullptr, &recentDir)) || !recentDir)
        return out;
    std::wstring dir(recentDir);
    CoTaskMemFree(recentDir);
    if (dir.empty())
        return out;
    if (dir.back() != L'\\')
        dir.push_back(L'\\');

    std::vector<LinkFile> links;
    WIN32_FIND_DATAW fd{};
    HANDLE find = FindFirstFileW((dir + L"*.lnk").c_str(), &fd);
    if (find == INVALID_HANDLE_VALUE)
        return out;
    do {
        if ((fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0)
            continue;
        links.push_back({dir + fd.cFileName, FileTimeToInt64(fd.ftLastWriteTime)});
    } while (FindNextFileW(find, &fd) != FALSE);
    FindClose(find);

    if (links.empty())
        return out;

    std::ranges::sort(links, [](const LinkFile& a, const LinkFile& b) { return a.modified > b.modified; });

    const HRESULT com = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    winrt::com_ptr<IShellLinkW> link;
    winrt::com_ptr<IPersistFile> persist;
    if (SUCCEEDED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(link.put()))) &&
        SUCCEEDED(link->QueryInterface(IID_PPV_ARGS(persist.put())))) {
        std::unordered_set<std::wstring> seen;
        out.reserve(std::min(maxItems, links.size()));
        for (const LinkFile& lf : links) {
            if (out.size() >= maxItems)
                break;
            std::wstring target = ResolveShortcutTarget(link.get(), persist.get(), lf.fullPath);
            if (!IsLocalDriveFilePath(target))
                continue;
            const DWORD attrs = GetFileAttributesW(target.c_str());
            if (attrs == INVALID_FILE_ATTRIBUTES || (attrs & FILE_ATTRIBUTE_DIRECTORY) != 0)
                continue;
            std::wstring key = target;
            if (!key.empty())
                CharLowerBuffW(key.data(), static_cast<DWORD>(key.size()));
            if (!seen.insert(std::move(key)).second)
                continue;
            auto [name, folder] = SplitFileNameAndFolder(target);
            if (name.empty())
                continue;
            out.push_back({std::move(target), std::move(name), std::move(folder), lf.modified});
        }
    }
    persist = nullptr;
    link = nullptr;
    if (SUCCEEDED(com))
        CoUninitialize();
    return out;
}

} // namespace atrium::recent
