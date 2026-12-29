// Minimal assertion harness for the offline Atrium native POC (no GoogleTest download).
// Prints one line per check group and a summary; exit code 0 only when every check passes.
#pragma once

#include <functional>
#include <string>
#include <vector>

namespace poc {

struct TestCase {
    const char* group;
    const char* name;
    std::function<void()> fn;
};

std::vector<TestCase>& Registry();
void Register(const char* group, const char* name, std::function<void()> fn);

// Records a failed check; `detail` is free text (empty when the condition says enough).
void Fail(const char* file, int line, const char* what, const std::string& detail);

std::string Narrow(const wchar_t* text);
std::string Narrow(const std::wstring& text);
std::string Show(bool v);
std::string Show(int v);
std::string Show(unsigned v);
std::string Show(long v);
std::string Show(unsigned long v);
std::string Show(long long v);
std::string Show(unsigned long long v);
std::string Show(const std::wstring& v);
std::string Show(const wchar_t* v);
std::string Show(const std::string& v);

// The POC's own data root, created by main.cpp: .../poc-cases/run-<pid>-<tick>. Never a directory the
// POC did not create, and never deleted recursively - each run gets a new empty one.
bool SetPocDataRoot(const std::wstring& root);
// An empty directory under the POC's data root, created for one test. Fails (returns empty) rather than
// reuse or clear an existing directory.
std::wstring ResetCaseDir(const std::wstring& name);

int RunAll();

struct Registrar {
    Registrar(const char* group, const char* name, std::function<void()> fn) { Register(group, name, std::move(fn)); }
};

} // namespace poc

#define POC_TEST(group, name)                                                                                                                  \
    static void name();                                                                                                                        \
    static ::poc::Registrar poc_reg_##name(group, #name, name);                                                                                \
    static void name()

#define CHECK(cond)                                                                                                                            \
    do {                                                                                                                                       \
        if (!(cond))                                                                                                                           \
            ::poc::Fail(__FILE__, __LINE__, #cond, std::string{});                                                                             \
    } while (0)

#define CHECK_MSG(cond, detail)                                                                                                                \
    do {                                                                                                                                       \
        if (!(cond))                                                                                                                           \
            ::poc::Fail(__FILE__, __LINE__, #cond, (detail));                                                                                  \
    } while (0)

#define CHECK_EQ(actual, expected)                                                                                                             \
    do {                                                                                                                                       \
        const auto poc_a = (actual);                                                                                                           \
        const auto poc_e = (expected);                                                                                                         \
        if (!(poc_a == poc_e))                                                                                                                 \
            ::poc::Fail(__FILE__, __LINE__, #actual " == " #expected,                                                                          \
                        std::string("actual=") + ::poc::Show(poc_a) + " expected=" + ::poc::Show(poc_e));                                     \
    } while (0)
