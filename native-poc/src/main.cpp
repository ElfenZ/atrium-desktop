// Offline synthetic POC over Atrium's production native core. No window, no service, no real
// notification: see README.md for what is production code and what is a replica.
//
// Launch (build.ps1 does it): poc.exe --development --data-dir <native-poc>\data\runtime
// The argument must name exactly that directory - the POC's own, derived from this executable's
// location - so production DataDirectory() and the log writer cannot be pointed anywhere else. The
// check runs before DataDirectory(), which creates the folder it resolves to.
#include "harness.h"

#include "log.h"
#include "settings.h"

#include <windows.h>
#include <shellapi.h>

#include <cstdio>
#include <filesystem>
#include <string>
#include <vector>

namespace {

// Full path, no trailing separator, lower case: for exact comparison only.
std::wstring Normalized(const std::wstring& path)
{
    wchar_t full[32768] = {};
    if (GetFullPathNameW(path.c_str(), DWORD(std::size(full)), full, nullptr) == 0)
        return {};
    std::wstring out(full);
    while (out.size() > 3 && (out.back() == L'\\' || out.back() == L'/'))
        out.pop_back();
    CharLowerBuffW(out.data(), DWORD(out.size()));
    return out;
}

std::wstring ExeDir()
{
    wchar_t exe[32768] = {};
    if (GetModuleFileNameW(nullptr, exe, DWORD(std::size(exe))) == 0)
        return {};
    std::wstring path(exe);
    const size_t slash = path.find_last_of(L'\\');
    return slash == std::wstring::npos ? std::wstring{} : path.substr(0, slash);
}

struct LaunchArgs {
    bool development = false;
    std::wstring dataDir;
};

LaunchArgs ReadArgs()
{
    LaunchArgs out;
    int count = 0;
    wchar_t** argv = CommandLineToArgvW(GetCommandLineW(), &count);
    for (int i = 1; argv && i < count; ++i) {
        const std::wstring arg = argv[i];
        if (arg == L"--development")
            out.development = true;
        else if (arg == L"--data-dir" && i + 1 < count)
            out.dataDir = argv[++i];
    }
    LocalFree(static_cast<HLOCAL>(argv));
    return out;
}

int Refuse(const wchar_t* why, const std::wstring& expected)
{
    std::fprintf(stderr,
                 "refusing to run: %s\n"
                 "  poc.exe --development --data-dir \"%s\"\n",
                 poc::Narrow(why).c_str(), poc::Narrow(expected).c_str());
    return 2;
}

} // namespace

int main()
{
    // Console output in UTF-8 regardless of the machine's ANSI code page (936 here), so the Chinese
    // sender names the production helpers match on print readably.
    SetConsoleOutputCP(CP_UTF8);
    SetConsoleCP(CP_UTF8);

    std::printf("Atrium native POC - offline synthetic checks\n");

    // The only data directory accepted: <this poc.exe's folder>/../data/runtime, i.e. native-poc's own.
    // Compared after normalisation against the exact value; a path that merely contains "native-poc"
    // (another folder of that name elsewhere on disk) is refused.
    const std::wstring exeDir = ExeDir();
    if (exeDir.empty())
        return Refuse(L"cannot resolve this executable's folder", L"<native-poc>\\data\\runtime");
    const std::wstring pocRoot = std::filesystem::path(exeDir).parent_path().wstring();
    const std::wstring expectedDir = std::filesystem::path(pocRoot) / L"data" / L"runtime";
    const std::wstring expected = Normalized(expectedDir);

    const LaunchArgs args = ReadArgs();
    if (!args.development || args.dataDir.empty())
        return Refuse(L"this POC only runs with --development --data-dir", expectedDir);
    if (Normalized(args.dataDir) != expected)
        return Refuse(L"--data-dir must be this POC's own data directory, not another path", expectedDir);

    // Production resolution of the data directory (settings_io.cpp), confirmed against the argument
    // before anything else is written. DataDirectory() creates its folder; it is the one verified above.
    const std::wstring productionDir = atrium::DataDirectory();
    std::printf("production data dir: %s\n", poc::Narrow(productionDir).c_str());
    std::printf("production log: %s\\logs\\core.log\n", poc::Narrow(productionDir).c_str());
    if (Normalized(productionDir) != expected)
        return Refuse(L"production DataDirectory() resolved elsewhere than --data-dir", expectedDir);

    // One fresh directory per run, created here, so no test ever deletes a directory it did not create.
    const std::wstring runName = L"run-" + std::to_wstring(GetCurrentProcessId()) + L"-" + std::to_wstring(GetTickCount64());
    const std::wstring runDir = std::filesystem::path(productionDir) / L"poc-cases" / runName;
    if (!poc::SetPocDataRoot(runDir))
        return Refuse(L"cannot create this run's own data directory", runDir);
    std::printf("synthetic stores: %s\n\n", poc::Narrow(runDir).c_str());

    const int rc = poc::RunAll();
    atrium::FlushLog(2000);
    atrium::ShutdownLog();
    return rc;
}
