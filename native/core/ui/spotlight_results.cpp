// Pure result matching, section assembly, selection and navigation for Spotlight.
#include "ui/spotlight_results.h"

#include "localization.h"
#include "shell/system_search.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace atrium::spotlight {

namespace {

bool StartsWith(std::wstring_view name, std::wstring_view query)
{
    return !query.empty() && CompareStringEx(LOCALE_NAME_USER_DEFAULT, NORM_IGNORECASE, name.data(), int(std::min(name.size(), query.size())), query.data(),
                                             int(query.size()), nullptr, nullptr, 0) == CSTR_EQUAL;
}

// A path's name and the folder it is in.
std::pair<std::wstring, std::wstring> SplitPath(const std::wstring& path)
{
    const size_t slash = path.find_last_of(L'\\');
    if (slash == std::wstring::npos)
        return {path, {}};
    return {path.substr(slash + 1), path.substr(0, slash == 2 ? 3 : slash)}; // "C:\\" keeps its slash
}

// The answer first, as the calculator's on macOS: what was typed worked out.
void AddAnswers(Built& out, std::wstring_view query, std::span<const quick::Answer> answers)
{
    for (const quick::Answer& a : answers) {
        if (out.rows.empty())
            out.rows.push_back({true, Tr(quick::Calculate(query) ? L"Calculator" : L"Conversion"), {}, -1, 0, {}});
        out.results.push_back({Kind::Answer, a.value, a.formula, {}, {}});
        out.rows.push_back({false, {}, {}, int(out.results.size()) - 1, 0, {}});
    }
}

// The top hit: the best app, else a setting or a file or folder named as typed (the index's best).
const Result* TopHit(std::wstring_view query, const std::vector<const Result*>& apps, const std::vector<const Result*>& settings, std::span<const Result> files,
                     bool hasAnswers)
{
    if (!apps.empty())
        return apps.front();
    if (!settings.empty() && StartsWith(settings.front()->title, query))
        return settings.front();
    if (hasAnswers)
        return nullptr; // no file was asked for
    const auto named = std::ranges::find_if(files, [&](const Result& r) { return StartsWith(r.title, query); });
    return named == files.end() ? nullptr : &*named;
}

void AddSection(Built& out, Scope scope, uint8_t expandedMask, const wchar_t* title, uint8_t section, const std::vector<const Result*>& list, size_t max,
                const Result* top, bool moreBeyondLoaded)
{
    size_t avail = 0;
    for (const Result* r : list)
        if (r != top)
            ++avail;
    if (avail == 0)
        return;
    const bool expandable = scope == Scope::All && section != 0 && avail > max;
    const bool expanded = expandable && ((expandedMask & (1u << section)) != 0);
    const size_t limit = expanded ? avail : max;
    Row header{true, Tr(title), {}, -1, expandable ? section : uint8_t(0), {}};
    if (expandable) {
        const std::wstring countStr = FormatCount(avail);
        header.actionText = expanded         ? Tr(L"Show less") :
                            moreBeyondLoaded ? TrFormat(L"Show more (%s)", countStr.c_str()) :
                                               TrFormat(L"Show all (%s)", countStr.c_str());
    }
    out.rows.push_back(std::move(header));
    size_t n = 0;
    for (const Result* r : list) {
        if (r == top)
            continue;
        if (n++ >= limit)
            break;
        out.results.push_back(*r);
        out.rows.push_back({false, {}, {}, int(out.results.size()) - 1, 0, {}});
    }
}

void AddFileActions(Built& out, const BuildInput& in, bool filesEmpty, bool moreFilesBeyondLoaded)
{
    if (!filesearch::IsWslQuery(in.query)) {
        std::wstring showAllLabel = Tr(L"Search in File Explorer");
        if (moreFilesBeyondLoaded) {
            const std::wstring countStr = FormatCount(in.fileTotal);
            showAllLabel = TrFormat(L"Search in File Explorer (%s total)", countStr.c_str());
        }
        out.results.push_back({Kind::ShowAll, std::move(showAllLabel), {}, {}, {}});
        out.rows.push_back({false, {}, {}, int(out.results.size()) - 1, 0, {}});
        // Only the user's folders were searched: where every drive's files are turned on.
        if (in.hint == FileHint::EnableEnhanced) {
            out.results.push_back({Kind::Enhance, Tr(L"Turn on enhanced search in Settings to search every drive"), {}, {}, {}});
            out.rows.push_back({false, {}, {}, int(out.results.size()) - 1, 0, {}});
        }
    } else if (in.hint == FileHint::WslMissing) {
        out.rows.push_back({true, Tr(L"WSL is not installed"), {}, -1, 0, {}});
    } else if (in.hint == FileHint::EnableWsl) {
        out.results.push_back({Kind::Enhance, Tr(L"Turn on WSL search in Settings"), {}, {}, {}});
        out.rows.push_back({false, {}, {}, int(out.results.size()) - 1, 0, {}});
    } else if (filesEmpty) {
        const wchar_t* label = in.filesReady ? Tr(L"No WSL matches. Check that a distribution is running.") : Tr(L"Searching WSL…");
        out.rows.push_back({true, label, {}, -1, 0, {}});
    }
}

} // namespace

std::wstring FormatCount(uint64_t n)
{
    std::wstring s = std::to_wstring(n);
    for (int i = int(s.size()) - 3; i > 0; i -= 3)
        s.insert(size_t(i), 1, L',');
    return s;
}

std::vector<Result> MatchApps(std::span<const CatalogApp> catalog, const std::wstring& query, Scope scope)
{
    std::vector<Result> out;
    // With nothing typed, the apps or the settings asked for are all listed, by name.
    const bool listAll = query.empty() && (scope == Scope::Apps || scope == Scope::Settings);
    if (query.empty() && !listAll)
        return out;
    const AppCatalog::PreparedQuery q = AppCatalog::PrepareQuery(query);
    std::vector<CatalogApp> found;
    for (const CatalogApp& a : catalog)
        if (listAll ? a.searchOnly == (scope == Scope::Settings) : AppCatalog::MatchesPrepared(a, q))
            found.push_back(a);
    if (listAll)
        std::ranges::sort(found, [](const CatalogApp& a, const CatalogApp& b) {
            return CompareStringEx(LOCALE_NAME_USER_DEFAULT, LINGUISTIC_IGNORECASE, a.name.c_str(), -1, b.name.c_str(), -1, nullptr, nullptr, 0) ==
                   CSTR_LESS_THAN;
        });
    std::ranges::stable_partition(found, [&](const CatalogApp& a) { return StartsWith(a.name, query); });
    DeduplicateSystemSearchResults(found);
    out.reserve(found.size());
    for (CatalogApp& a : found)
        out.push_back({a.searchOnly ? Kind::Setting : Kind::App, a.name, {}, std::move(a), {}});
    return out;
}

std::vector<Result> FileResults(std::vector<filesearch::Result> found, const FolderNamer& namer)
{
    std::vector<Result> out;
    out.reserve(found.size());
    for (filesearch::Result& f : found) {
        auto [name, folder] = SplitPath(f.path);
        out.push_back({f.folder ? Kind::Folder : Kind::File, std::move(name), namer(folder), {}, std::move(f.path)});
    }
    return out;
}

Built BuildRows(const BuildInput& in)
{
    Built out;
    const std::span<const Result> appsIn = in.apps ? std::span<const Result>(*in.apps) : std::span<const Result>{};
    const std::span<const Result> filesIn = in.files ? std::span<const Result>(*in.files) : std::span<const Result>{};
    const std::span<const quick::Answer> answersIn = in.answers ? std::span<const quick::Answer>(*in.answers) : std::span<const quick::Answer>{};
    if (in.query.empty() && appsIn.empty())
        return out;
    std::vector<const Result*> apps, settings, folders, files;
    for (const Result& r : appsIn)
        if ((r.kind == Kind::Setting ? Scope::Settings : Scope::Apps) == in.scope || in.scope == Scope::All)
            (r.kind == Kind::Setting ? settings : apps).push_back(&r);
    if ((in.scope == Scope::All && answersIn.empty()) || in.scope == Scope::Files) // a sum or a conversion is not a name
        for (const Result& r : filesIn)
            (r.kind == Kind::Folder ? folders : files).push_back(&r);
    AddAnswers(out, in.query, answersIn);
    const bool all = in.scope == Scope::All;
    const bool moreFilesBeyondLoaded = in.fileTotal > filesIn.size();
    const Result* top = all ? TopHit(in.query, apps, settings, filesIn, !answersIn.empty()) : nullptr;
    if (top) {
        out.rows.push_back({true, Tr(L"Top Hit"), {}, -1, 0, {}});
        out.results.push_back(*top);
        out.rows.push_back({false, {}, {}, int(out.results.size()) - 1, 0, {}});
    }
    AddSection(out, in.scope, in.expanded, L"Applications", kSecApps, apps, all ? kMaxApps : kScopedApps, top, false);
    AddSection(out, in.scope, in.expanded, L"System Settings", kSecSettings, settings, all ? kMaxSettings : kScopedSettings, top, false);
    AddSection(out, in.scope, in.expanded, L"Folders", kSecFolders, folders, all ? kMaxFolders : kScopedFolders, top, moreFilesBeyondLoaded);
    AddSection(out, in.scope, in.expanded, L"Documents", kSecFiles, files, all ? kMaxFiles : kScopedFiles, top, moreFilesBeyondLoaded);
    // The rows that carry the file search on: only under files asked for by name.
    const bool filesAsked = (all && answersIn.empty()) || in.scope == Scope::Files;
    if (!in.query.empty() && filesAsked)
        AddFileActions(out, in, filesIn.empty(), moreFilesBeyondLoaded);
    return out;
}

std::wstring RowKey(std::span<const Result> results, std::span<const Row> rows, int row)
{
    if (row < 0 || row >= int(rows.size()) || rows[size_t(row)].header)
        return {};
    const Result& r = results[size_t(rows[size_t(row)].result)];
    return r.path.empty() ? r.app.id : r.path;
}

int SelectFirst(const Built& b, const std::wstring& wasKey)
{
    // The row that was picked stays picked; else the first result.
    for (int i = 0; i < int(b.rows.size()) && !wasKey.empty(); ++i)
        if (RowKey(b, i) == wasKey)
            return i;
    for (int i = 0; i < int(b.rows.size()); ++i)
        if (!b.rows[size_t(i)].header)
            return i;
    return -1;
}

int MoveTarget(const std::vector<Row>& rows, int sel, int delta)
{
    if (delta == 0 || rows.empty())
        return -1;
    const int step = delta > 0 ? 1 : -1;
    int remaining = std::abs(delta);
    int target = -1;
    for (int i = sel + step; i >= 0 && i < int(rows.size()); i += step) {
        if (!rows[size_t(i)].header) {
            target = i;
            if (--remaining == 0)
                break;
        }
    }
    return target;
}

size_t ShownCount(const std::vector<Result>& results)
{
    size_t shown = 0;
    for (const Result& r : results)
        if (r.kind != Kind::ShowAll && r.kind != Kind::Enhance)
            ++shown;
    return shown;
}

} // namespace atrium::spotlight
