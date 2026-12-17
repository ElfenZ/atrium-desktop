// Pure result assembly for Spotlight: matches catalog entries, converts file hits, arranges
// sections and headers, and tracks row selection and navigation without touching windows or D2D.
#pragma once

#include "shell/app_catalog.h"
#include "shell/file_search.h"
#include "shell/quick_answer.h"

#include <d2d1_1.h>

#include <cstdint>
#include <functional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace atrium::spotlight {

enum class Kind { App, Setting, Folder, File, ShowAll, Enhance, Answer };
enum class Scope { All, Apps, Files, Settings }; // what the field searches (the buttons at its end)

struct Result {
    Kind kind = Kind::App;
    std::wstring title, detail; // detail: a file's folder
    CatalogApp app;             // App, Setting
    std::wstring path;          // Folder, File
};

struct Row {
    bool header = false;
    std::wstring text;
    std::wstring actionText; // right-aligned expand/collapse label on a header
    int result = -1;         // into Built::results
    uint8_t section = 0;     // non-zero when header toggles section expansion
    D2D1_RECT_F actionRect{};
};

inline constexpr size_t kMaxApps = 7, kMaxSettings = 4, kMaxFolders = 8, kMaxFiles = 10;
inline constexpr size_t kScopedApps = 80, kScopedSettings = 60, kScopedFolders = 200, kScopedFiles = 200; // one kind asked for
inline constexpr uint8_t kSecApps = 1, kSecSettings = 2, kSecFolders = 3, kSecFiles = 4;

// What hint sits at the end of the file area (chosen by Spotlight from backend state).
enum class FileHint { None, EnableEnhanced, EnableWsl, WslMissing };

using FolderNamer = std::function<std::wstring(const std::wstring& folder)>;

struct BuildInput {
    Scope scope = Scope::All;
    std::wstring_view query;
    const std::vector<Result>* apps = nullptr;
    const std::vector<Result>* files = nullptr;
    const std::vector<quick::Answer>* answers = nullptr;
    uint64_t fileTotal = 0;
    uint8_t expanded = 0; // bitmask of sections expanded inline in All scope
    bool filesReady = false;
    FileHint hint = FileHint::None;
};

struct Built {
    std::vector<Result> results;
    std::vector<Row> rows;
};

std::wstring FormatCount(uint64_t n);
std::vector<Result> MatchApps(std::span<const CatalogApp> catalog, const std::wstring& query, Scope scope);
std::vector<Result> FileResults(std::vector<filesearch::Result> found, const FolderNamer& namer);
Built BuildRows(const BuildInput& in);
std::wstring RowKey(std::span<const Result> results, std::span<const Row> rows, int row);
inline std::wstring RowKey(const Built& b, int row) { return RowKey(b.results, b.rows, row); }
int SelectFirst(const Built& b, const std::wstring& wasKey);
int MoveTarget(const std::vector<Row>& rows, int sel, int delta);
size_t ShownCount(const std::vector<Result>& results);

} // namespace atrium::spotlight
