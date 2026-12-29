#include "harness.h"

#include <windows.h>

#include <cstdio>
#include <exception>
#include <filesystem>

namespace poc {

namespace {

std::vector<TestCase>& Tests()
{
    static std::vector<TestCase> tests;
    return tests;
}

std::wstring g_dataRoot;
int g_failures = 0;
const TestCase* g_current = nullptr;

} // namespace

std::vector<TestCase>& Registry() { return Tests(); }

void Register(const char* group, const char* name, std::function<void()> fn) { Tests().push_back({group, name, std::move(fn)}); }

void Fail(const char* file, int line, const char* what, const std::string& detail)
{
    ++g_failures;
    std::fprintf(stderr, "  FAIL [%s/%s] %s:%d: %s%s%s\n", g_current ? g_current->group : "?", g_current ? g_current->name : "?", file, line, what,
                 detail.empty() ? "" : "  ", detail.c_str());
}

std::string Narrow(const wchar_t* text)
{
    if (!text)
        return {};
    const int need = WideCharToMultiByte(CP_UTF8, 0, text, -1, nullptr, 0, nullptr, nullptr);
    if (need <= 1)
        return {};
    std::string out(size_t(need - 1), '\0');
    WideCharToMultiByte(CP_UTF8, 0, text, -1, out.data(), need, nullptr, nullptr);
    return out;
}

std::string Narrow(const std::wstring& text) { return Narrow(text.c_str()); }

std::string Show(bool v) { return v ? "true" : "false"; }
std::string Show(int v) { return std::to_string(v); }
std::string Show(unsigned v) { return std::to_string(v); }
std::string Show(long v) { return std::to_string(v); }
std::string Show(unsigned long v) { return std::to_string(v); }
std::string Show(long long v) { return std::to_string(v); }
std::string Show(unsigned long long v) { return std::to_string(v); }
std::string Show(const std::wstring& v) { return "\"" + Narrow(v) + "\""; }
std::string Show(const wchar_t* v) { return "\"" + Narrow(v) + "\""; }
std::string Show(const std::string& v) { return v; }

bool SetPocDataRoot(const std::wstring& root)
{
    if (root.empty())
        return false;
    std::error_code ec;
    const std::filesystem::path path(root);
    // The parent (poc-cases) is inside the directory main.cpp already verified. The run directory itself
    // is created with the single-level call, so an existing name is refused instead of adopted.
    std::filesystem::create_directories(path.parent_path(), ec);
    ec.clear();
    if (!std::filesystem::create_directory(path, ec) || ec)
        return false;
    g_dataRoot = root;
    return true;
}

std::wstring ResetCaseDir(const std::wstring& name)
{
    if (g_dataRoot.empty() || name.empty() || name.find_first_of(L"\\/:") != std::wstring::npos)
        return {};
    const std::filesystem::path path = std::filesystem::path(g_dataRoot) / name;
    std::error_code ec;
    if (!std::filesystem::create_directory(path, ec) || ec)
        return {}; // exists already, or cannot be created: never reused, never cleared
    return path.wstring();
}

int RunAll()
{
    const std::size_t tests = Tests().size();
    std::string group;
    std::size_t passed = 0;
    for (const TestCase& test : Tests()) {
        if (group != test.group) {
            group = test.group;
            std::printf("[%s]\n", group.c_str());
        }
        g_current = &test;
        const int before = g_failures;
        std::printf("  %s\n", test.name);
        try {
            test.fn();
        } catch (const std::exception& e) {
            Fail(__FILE__, __LINE__, "test threw", e.what());
        } catch (...) {
            Fail(__FILE__, __LINE__, "test threw an unknown exception", {});
        }
        if (g_failures == before) {
            ++passed;
            std::printf("    ok\n");
        }
        g_current = nullptr;
    }
    std::printf("\nPOC: %zu test(s), %zu passed, %zu failed (a test reports every failed check inside it)\n", tests, passed, tests - passed);
    return g_failures == 0 ? 0 : 1;
}

} // namespace poc
