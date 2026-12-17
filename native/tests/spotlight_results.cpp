#include "ui/spotlight_results.h"

#include <gtest/gtest.h>

#include <set>
#include <string>
#include <vector>

using namespace atrium;
using namespace atrium::spotlight;

namespace {

CatalogApp MakeCatalogApp(std::wstring name, std::wstring id, bool searchOnly = false, std::wstring target = {})
{
    CatalogApp a;
    a.name = std::move(name);
    a.id = std::move(id);
    a.searchOnly = searchOnly;
    a.target = std::move(target);
    return a;
}

Result MakeAppResult(std::wstring name, std::wstring id)
{
    CatalogApp a = MakeCatalogApp(name, std::move(id), false);
    return {Kind::App, std::move(name), {}, std::move(a), {}};
}

Result MakeSettingResult(std::wstring name, std::wstring id)
{
    CatalogApp a = MakeCatalogApp(name, std::move(id), true);
    return {Kind::Setting, std::move(name), {}, std::move(a), {}};
}

Result MakeFileResult(std::wstring name, std::wstring path, bool folder = false)
{
    return {folder ? Kind::Folder : Kind::File, std::move(name), L"dir", {}, std::move(path)};
}

std::vector<std::wstring> HeaderTitles(const Built& b)
{
    std::vector<std::wstring> out;
    for (const Row& r : b.rows)
        if (r.header)
            out.push_back(r.text);
    return out;
}

const Row* FindHeader(const Built& b, const std::wstring& title)
{
    for (const Row& r : b.rows)
        if (r.header && r.text == title)
            return &r;
    return nullptr;
}

size_t CountRowsInSection(const Built& b, const std::wstring& title)
{
    bool inSection = false;
    size_t count = 0;
    for (const Row& r : b.rows) {
        if (r.header) {
            if (inSection)
                break;
            inSection = r.text == title;
            continue;
        }
        if (inSection) {
            const Kind k = b.results[size_t(r.result)].kind;
            if (k == Kind::ShowAll || k == Kind::Enhance)
                break;
            ++count;
        }
    }
    return count;
}

TEST(SpotlightResultsTest, AllScopeSectionOrder)
{
    const std::vector<Result> apps = {
        MakeAppResult(L"Notes", L"app.notes"),
        MakeAppResult(L"Notepad", L"app.notepad"),
        MakeSettingResult(L"Notifications", L"set.notif"),
    };
    const std::vector<Result> files = {
        MakeFileResult(L"notes_dir", L"C:\\work\\notes_dir", true),
        MakeFileResult(L"notes.txt", L"C:\\work\\notes.txt", false),
    };
    const Built b = BuildRows({Scope::All, L"not", &apps, &files, nullptr, files.size(), 0, true, FileHint::None});
    const std::vector<std::wstring> expectedHeaders = {L"Top Hit", L"Applications", L"System Settings", L"Folders", L"Documents"};
    EXPECT_EQ(HeaderTitles(b), expectedHeaders);
    ASSERT_FALSE(b.rows.empty());
    const Row& last = b.rows.back();
    EXPECT_FALSE(last.header);
    EXPECT_EQ(b.results[size_t(last.result)].kind, Kind::ShowAll);
    EXPECT_EQ(b.results[size_t(last.result)].title, L"Search in File Explorer");
}

TEST(SpotlightResultsTest, AnswersAppearFirstAndSuppressFiles)
{
    const std::vector<Result> apps = {MakeAppResult(L"CalcHelper", L"app.calc")};
    const std::vector<Result> files = {
        MakeFileResult(L"12_folder", L"C:\\12_folder", true),
        MakeFileResult(L"12_file.txt", L"C:\\12_file.txt", false),
    };
    const std::vector<quick::Answer> calcAnswers = {{L"84", L"12*(3+4)"}};
    const Built calc = BuildRows({Scope::All, L"12*(3+4)", &apps, &files, &calcAnswers, files.size(), 0, true, FileHint::EnableEnhanced});
    const std::vector<std::wstring> calcHeaders = HeaderTitles(calc);
    ASSERT_FALSE(calcHeaders.empty());
    EXPECT_EQ(calcHeaders.front(), L"Calculator");
    EXPECT_EQ(FindHeader(calc, L"Folders"), nullptr);
    EXPECT_EQ(FindHeader(calc, L"Documents"), nullptr);
    for (const Result& r : calc.results) {
        EXPECT_NE(r.kind, Kind::Folder);
        EXPECT_NE(r.kind, Kind::File);
        EXPECT_NE(r.kind, Kind::ShowAll);
        EXPECT_NE(r.kind, Kind::Enhance);
    }

    const std::vector<quick::Answer> convAnswers = {{L"3.107 mi", L"5 km"}};
    const Built conv = BuildRows({Scope::All, L"5 km", nullptr, &files, &convAnswers, files.size(), 0, true, FileHint::None});
    const std::vector<std::wstring> convHeaders = HeaderTitles(conv);
    ASSERT_EQ(convHeaders.size(), 1u);
    EXPECT_EQ(convHeaders.front(), L"Conversion");
    ASSERT_EQ(conv.results.size(), 1u);
    EXPECT_EQ(conv.results.front().kind, Kind::Answer);
    EXPECT_EQ(conv.results.front().title, L"3.107 mi");
    EXPECT_EQ(conv.results.front().detail, L"5 km");
}

TEST(SpotlightResultsTest, TopHitPriorityAndDeduplication)
{
    // 1. App wins over setting and file; promoted app is excluded before applying the 7-item cap.
    std::vector<Result> apps;
    for (int i = 0; i < 8; ++i)
        apps.push_back(MakeAppResult(L"App" + std::to_wstring(i), L"app." + std::to_wstring(i)));
    apps.push_back(MakeSettingResult(L"Appearance", L"set.app"));
    const std::vector<Result> files = {MakeFileResult(L"apple.txt", L"C:\\apple.txt")};
    const Built withApp = BuildRows({Scope::All, L"app", &apps, &files, nullptr, files.size(), 0, true, FileHint::None});
    ASSERT_EQ(CountRowsInSection(withApp, L"Top Hit"), 1u);
    EXPECT_EQ(withApp.results[0].app.id, L"app.0");
    EXPECT_EQ(CountRowsInSection(withApp, L"Applications"), 7u);
    const Row* appsHeader = FindHeader(withApp, L"Applications");
    ASSERT_NE(appsHeader, nullptr);
    EXPECT_EQ(appsHeader->section, 0u) << "7 remaining apps fit cap without expansion";
    EXPECT_TRUE(appsHeader->actionText.empty());
    int app0Count = 0;
    for (const Result& r : withApp.results)
        if (r.kind == Kind::App && r.app.id == L"app.0")
            ++app0Count;
    EXPECT_EQ(app0Count, 1);

    // 2. Without apps, prefix-matching setting becomes Top Hit; non-prefix setting does not.
    const std::vector<Result> settingsPrefix = {MakeSettingResult(L"Bluetooth", L"set.bt")};
    const Built withSetting = BuildRows({Scope::All, L"blue", &settingsPrefix, &files, nullptr, files.size(), 0, true, FileHint::None});
    ASSERT_EQ(CountRowsInSection(withSetting, L"Top Hit"), 1u);
    EXPECT_EQ(withSetting.results[0].app.id, L"set.bt");
    EXPECT_EQ(FindHeader(withSetting, L"System Settings"), nullptr);

    const std::vector<Result> settingsNonPrefix = {MakeSettingResult(L"Add Bluetooth", L"set.addbt")};
    const std::vector<Result> filesPrefix = {MakeFileResult(L"blueprint.pdf", L"C:\\blueprint.pdf")};
    const Built fileWins = BuildRows({Scope::All, L"blue", &settingsNonPrefix, &filesPrefix, nullptr, filesPrefix.size(), 0, true, FileHint::None});
    ASSERT_EQ(CountRowsInSection(fileWins, L"Top Hit"), 1u);
    EXPECT_EQ(fileWins.results[0].path, L"C:\\blueprint.pdf");
    EXPECT_EQ(FindHeader(fileWins, L"Documents"), nullptr);

    // 3. With answers present, no file is promoted to Top Hit.
    const std::vector<quick::Answer> answers = {{L"4", L"2+2"}};
    const std::vector<Result> mathFiles = {MakeFileResult(L"2+2.txt", L"C:\\2+2.txt")};
    const Built withAnswer = BuildRows({Scope::All, L"2+2", nullptr, &mathFiles, &answers, mathFiles.size(), 0, true, FileHint::None});
    EXPECT_EQ(FindHeader(withAnswer, L"Top Hit"), nullptr);
}

TEST(SpotlightResultsTest, CapsExpansionAndScopedLimits)
{
    std::vector<Result> apps;
    for (int i = 0; i < 90; ++i)
        apps.push_back(MakeAppResult(L"Tool" + std::to_wstring(i), L"app." + std::to_wstring(i)));
    for (int i = 0; i < 70; ++i)
        apps.push_back(MakeSettingResult(L"Setting" + std::to_wstring(i), L"set." + std::to_wstring(i)));
    std::vector<Result> files;
    for (int i = 0; i < 210; ++i)
        files.push_back(MakeFileResult(L"Dir" + std::to_wstring(i), L"C:\\d\\Dir" + std::to_wstring(i), true));
    for (int i = 0; i < 210; ++i)
        files.push_back(MakeFileResult(L"Doc" + std::to_wstring(i), L"C:\\f\\Doc" + std::to_wstring(i), false));

    // All scope collapsed, fileTotal == files.size() -> "Show all (N)".
    const Built allExact = BuildRows({Scope::All, L"x", &apps, &files, nullptr, files.size(), 0, true, FileHint::None});
    EXPECT_EQ(CountRowsInSection(allExact, L"Applications"), kMaxApps);
    EXPECT_EQ(CountRowsInSection(allExact, L"System Settings"), kMaxSettings);
    EXPECT_EQ(CountRowsInSection(allExact, L"Folders"), kMaxFolders);
    EXPECT_EQ(CountRowsInSection(allExact, L"Documents"), kMaxFiles);
    EXPECT_EQ(FindHeader(allExact, L"Applications")->actionText, L"Show all (89)");
    EXPECT_EQ(FindHeader(allExact, L"Applications")->section, kSecApps);
    EXPECT_EQ(FindHeader(allExact, L"System Settings")->actionText, L"Show all (70)");
    EXPECT_EQ(FindHeader(allExact, L"Folders")->actionText, L"Show all (210)");
    EXPECT_EQ(FindHeader(allExact, L"Documents")->actionText, L"Show all (210)");

    // fileTotal > files.size() -> "Show more (N)" on file sections and "(N total)" on ShowAll.
    const Built allMore = BuildRows({Scope::All, L"x", &apps, &files, nullptr, 1500, 0, true, FileHint::None});
    EXPECT_EQ(FindHeader(allMore, L"Folders")->actionText, L"Show more (210)");
    EXPECT_EQ(FindHeader(allMore, L"Documents")->actionText, L"Show more (210)");
    EXPECT_EQ(allMore.results[size_t(allMore.rows.back().result)].title, L"Search in File Explorer (1,500 total)");

    // Expanded bit -> "Show less" and all items shown.
    const uint8_t expanded = uint8_t((1u << kSecSettings) | (1u << kSecFiles));
    const Built allExpanded = BuildRows({Scope::All, L"x", &apps, &files, nullptr, 1500, expanded, true, FileHint::None});
    EXPECT_EQ(FindHeader(allExpanded, L"System Settings")->actionText, L"Show less");
    EXPECT_EQ(CountRowsInSection(allExpanded, L"System Settings"), 70u);
    EXPECT_EQ(FindHeader(allExpanded, L"Documents")->actionText, L"Show less");
    EXPECT_EQ(CountRowsInSection(allExpanded, L"Documents"), 210u);

    // Scoped limits: 80 / 60 / 200 / 200 and not expandable.
    const Built appsOnly = BuildRows({Scope::Apps, L"x", &apps, &files, nullptr, 1500, 0, true, FileHint::None});
    EXPECT_EQ(CountRowsInSection(appsOnly, L"Applications"), kScopedApps);
    EXPECT_EQ(FindHeader(appsOnly, L"Applications")->section, 0u);
    EXPECT_TRUE(FindHeader(appsOnly, L"Applications")->actionText.empty());

    const Built settingsOnly = BuildRows({Scope::Settings, L"x", &apps, &files, nullptr, 1500, 0, true, FileHint::None});
    EXPECT_EQ(CountRowsInSection(settingsOnly, L"System Settings"), kScopedSettings);
    EXPECT_EQ(FindHeader(settingsOnly, L"System Settings")->section, 0u);

    const Built filesOnly = BuildRows({Scope::Files, L"x", &apps, &files, nullptr, 1500, 0, true, FileHint::None});
    EXPECT_EQ(CountRowsInSection(filesOnly, L"Folders"), kScopedFolders);
    EXPECT_EQ(CountRowsInSection(filesOnly, L"Documents"), kScopedFiles);
    EXPECT_EQ(FindHeader(filesOnly, L"Folders")->section, 0u);
    EXPECT_EQ(FindHeader(filesOnly, L"Documents")->section, 0u);
}

TEST(SpotlightResultsTest, WslQueryHintsAndEmptyStates)
{
    const Built missing = BuildRows({Scope::All, L"wsl:foo", nullptr, nullptr, nullptr, 0, 0, false, FileHint::WslMissing});
    EXPECT_TRUE(missing.results.empty());
    ASSERT_EQ(missing.rows.size(), 1u);
    EXPECT_TRUE(missing.rows[0].header);
    EXPECT_EQ(missing.rows[0].text, L"WSL is not installed");

    const Built disabled = BuildRows({Scope::All, L"wsl:foo", nullptr, nullptr, nullptr, 0, 0, false, FileHint::EnableWsl});
    ASSERT_EQ(disabled.rows.size(), 1u);
    EXPECT_FALSE(disabled.rows[0].header);
    ASSERT_EQ(disabled.results.size(), 1u);
    EXPECT_EQ(disabled.results[0].kind, Kind::Enhance);
    EXPECT_EQ(disabled.results[0].title, L"Turn on WSL search in Settings");

    const Built searching = BuildRows({Scope::All, L"wsl:foo", nullptr, nullptr, nullptr, 0, 0, false, FileHint::None});
    EXPECT_TRUE(searching.results.empty());
    ASSERT_EQ(searching.rows.size(), 1u);
    EXPECT_TRUE(searching.rows[0].header);
    EXPECT_EQ(searching.rows[0].text, L"Searching WSL…");

    const Built empty = BuildRows({Scope::All, L"wsl:foo", nullptr, nullptr, nullptr, 0, 0, true, FileHint::None});
    EXPECT_TRUE(empty.results.empty());
    ASSERT_EQ(empty.rows.size(), 1u);
    EXPECT_TRUE(empty.rows[0].header);
    EXPECT_EQ(empty.rows[0].text, L"No WSL matches. Check that a distribution is running.");

    const std::vector<Result> wslFiles = {MakeFileResult(L"foo.conf", L"\\\\wsl.localhost\\Ubuntu\\etc\\foo.conf")};
    const Built found = BuildRows({Scope::All, L"wsl:foo", nullptr, &wslFiles, nullptr, 1, 0, true, FileHint::None});
    for (const Result& r : found.results)
        EXPECT_NE(r.kind, Kind::ShowAll);
    EXPECT_EQ(FindHeader(found, L"Documents")->text, L"Documents");
}

TEST(SpotlightResultsTest, NonWslEnableEnhancedHint)
{
    const Built b = BuildRows({Scope::All, L"report", nullptr, nullptr, nullptr, 0, 0, true, FileHint::EnableEnhanced});
    ASSERT_EQ(b.rows.size(), 2u);
    ASSERT_EQ(b.results.size(), 2u);
    EXPECT_EQ(b.results[0].kind, Kind::ShowAll);
    EXPECT_EQ(b.results[0].title, L"Search in File Explorer");
    EXPECT_EQ(b.results[1].kind, Kind::Enhance);
    EXPECT_EQ(b.results[1].title, L"Turn on enhanced search in Settings to search every drive");
}

TEST(SpotlightResultsTest, EmptyQueryListsScopedCatalogSorted)
{
    const std::vector<CatalogApp> catalog = {
        MakeCatalogApp(L"Zed", L"app.zed", false),
        MakeCatalogApp(L"Alpha", L"app.alpha", false),
        MakeCatalogApp(L"Sound", L"set.sound", true),
        MakeCatalogApp(L"Display", L"set.display", true),
    };
    EXPECT_TRUE(MatchApps(catalog, L"", Scope::All).empty());
    const Built allEmpty = BuildRows({Scope::All, L"", nullptr, nullptr, nullptr, 0, 0, false, FileHint::None});
    EXPECT_TRUE(allEmpty.rows.empty());
    EXPECT_TRUE(allEmpty.results.empty());

    const std::vector<Result> apps = MatchApps(catalog, L"", Scope::Apps);
    ASSERT_EQ(apps.size(), 2u);
    EXPECT_EQ(apps[0].title, L"Alpha");
    EXPECT_EQ(apps[1].title, L"Zed");
    const Built appsBuilt = BuildRows({Scope::Apps, L"", &apps, nullptr, nullptr, 0, 0, false, FileHint::None});
    EXPECT_EQ(HeaderTitles(appsBuilt), std::vector<std::wstring>{L"Applications"});
    EXPECT_EQ(appsBuilt.results.size(), 2u);

    const std::vector<Result> settings = MatchApps(catalog, L"", Scope::Settings);
    ASSERT_EQ(settings.size(), 2u);
    EXPECT_EQ(settings[0].title, L"Display");
    EXPECT_EQ(settings[1].title, L"Sound");
    const Built settingsBuilt = BuildRows({Scope::Settings, L"", &settings, nullptr, nullptr, 0, 0, false, FileHint::None});
    EXPECT_EQ(HeaderTitles(settingsBuilt), std::vector<std::wstring>{L"System Settings"});
    EXPECT_EQ(settingsBuilt.results.size(), 2u);
}

TEST(SpotlightResultsTest, IncrementalFileBackfillKeepsSelectionAndExpansion)
{
    std::vector<Result> batch1;
    for (int i = 0; i < 12; ++i)
        batch1.push_back(MakeFileResult(L"my_doc_" + std::to_wstring(i), L"C:\\docs\\my_doc_" + std::to_wstring(i)));
    const uint8_t expanded = uint8_t(1u << kSecFiles);
    const Built b1 = BuildRows({Scope::All, L"doc", nullptr, &batch1, nullptr, batch1.size(), expanded, true, FileHint::None});
    EXPECT_EQ(FindHeader(b1, L"Documents")->actionText, L"Show less");

    // Pick item 10 (only visible because Documents is expanded).
    int sel1 = -1;
    for (int i = 0; i < int(b1.rows.size()); ++i)
        if (RowKey(b1, i) == L"C:\\docs\\my_doc_10")
            sel1 = i;
    ASSERT_GE(sel1, 0);
    const std::wstring wasKey = RowKey(b1, sel1);

    // Second merged batch inserts new entries ahead of my_doc_10.
    std::vector<Result> batch2 = {
        MakeFileResult(L"extra_doc_a", L"C:\\docs\\extra_doc_a"),
        MakeFileResult(L"extra_doc_b", L"C:\\docs\\extra_doc_b"),
    };
    batch2.insert(batch2.end(), batch1.begin(), batch1.end());
    const Built b2 = BuildRows({Scope::All, L"doc", nullptr, &batch2, nullptr, batch2.size(), expanded, true, FileHint::None});
    EXPECT_EQ(FindHeader(b2, L"Documents")->actionText, L"Show less");
    EXPECT_EQ(CountRowsInSection(b2, L"Documents"), 14u);

    std::set<std::wstring> seenPaths;
    for (const Result& r : b2.results)
        if (!r.path.empty())
            EXPECT_TRUE(seenPaths.insert(r.path).second) << "no duplicate file rows";

    const int sel2 = SelectFirst(b2, wasKey);
    ASSERT_GE(sel2, 0);
    EXPECT_EQ(RowKey(b2, sel2), wasKey);
    EXPECT_NE(sel2, sel1);

    // Third batch drops the previously selected file -> falls back to the first non-header row.
    const std::vector<Result> batch3 = {MakeFileResult(L"other_doc", L"C:\\docs\\other_doc")};
    const Built b3 = BuildRows({Scope::All, L"doc", nullptr, &batch3, nullptr, 1, expanded, true, FileHint::None});
    const int sel3 = SelectFirst(b3, wasKey);
    ASSERT_GE(sel3, 0);
    EXPECT_FALSE(b3.rows[size_t(sel3)].header);
    EXPECT_EQ(RowKey(b3, sel3), L"C:\\docs\\other_doc");
}

TEST(SpotlightResultsTest, SelectionTracksFilePromotedToTopHit)
{
    const std::vector<Result> batch1 = {
        MakeFileResult(L"note_first.txt", L"C:\\notes\\note_first.txt"),
        MakeFileResult(L"note_target.txt", L"C:\\notes\\note_target.txt"),
    };
    const Built b1 = BuildRows({Scope::All, L"note", nullptr, &batch1, nullptr, 2, 0, true, FileHint::None});
    int sel1 = -1;
    for (int i = 0; i < int(b1.rows.size()); ++i)
        if (RowKey(b1, i) == L"C:\\notes\\note_target.txt")
            sel1 = i;
    ASSERT_GT(sel1, 1) << "note_target.txt starts in Documents, below Top Hit";
    const std::wstring wasKey = RowKey(b1, sel1);

    // Second batch ranks note_target.txt first so it promotes from Documents into Top Hit.
    const std::vector<Result> batch2 = {
        MakeFileResult(L"note_target.txt", L"C:\\notes\\note_target.txt"),
        MakeFileResult(L"note_first.txt", L"C:\\notes\\note_first.txt"),
    };
    const Built b2 = BuildRows({Scope::All, L"note", nullptr, &batch2, nullptr, 2, 0, true, FileHint::None});
    const int sel2 = SelectFirst(b2, wasKey);
    ASSERT_EQ(sel2, 1) << "row 0 is Top Hit header, row 1 is promoted Top Hit";
    EXPECT_EQ(RowKey(b2, sel2), wasKey);
}

TEST(SpotlightResultsTest, MoveTargetSkipsHeadersAndClamps)
{
    const std::vector<Row> rows = {
        {true, L"Top Hit", {}, -1, 0, {}}, {false, {}, {}, 0, 0, {}}, {true, L"Applications", {}, -1, 0, {}},
        {false, {}, {}, 1, 0, {}},         {false, {}, {}, 2, 0, {}}, {true, L"Documents", {}, -1, 0, {}},
        {false, {}, {}, 3, 0, {}},
    };
    EXPECT_EQ(MoveTarget(rows, 1, 1), 3);
    EXPECT_EQ(MoveTarget(rows, 3, -1), 1);
    EXPECT_EQ(MoveTarget(rows, 1, 8), 6);
    EXPECT_EQ(MoveTarget(rows, 6, -8), 1);
    EXPECT_EQ(MoveTarget(rows, 6, 1), -1);
    EXPECT_EQ(MoveTarget(rows, 1, -1), -1);
    EXPECT_EQ(MoveTarget(rows, 1, 0), -1);

    const std::vector<Row> headersOnly = {{true, L"Searching WSL…", {}, -1, 0, {}}};
    EXPECT_EQ(MoveTarget(headersOnly, -1, 1), -1);
    EXPECT_EQ(MoveTarget({}, -1, 1), -1);
}

TEST(SpotlightResultsTest, ShownCountAndFormatCount)
{
    const std::vector<Result> results = {
        MakeAppResult(L"A", L"a"),
        MakeSettingResult(L"S", L"s"),
        MakeFileResult(L"F", L"C:\\F", true),
        MakeFileResult(L"D", L"C:\\D", false),
        {Kind::Answer, L"4", L"2+2", {}, {}},
        {Kind::ShowAll, L"Search in File Explorer", {}, {}, {}},
        {Kind::Enhance, L"Turn on enhanced search", {}, {}, {}},
    };
    EXPECT_EQ(ShownCount(results), 5u);

    EXPECT_EQ(FormatCount(0), L"0");
    EXPECT_EQ(FormatCount(9), L"9");
    EXPECT_EQ(FormatCount(999), L"999");
    EXPECT_EQ(FormatCount(1000), L"1,000");
    EXPECT_EQ(FormatCount(12345), L"12,345");
    EXPECT_EQ(FormatCount(1234567), L"1,234,567");
}

TEST(SpotlightResultsTest, MatchAppsPrefixPartitionAndSystemDeduplication)
{
    const std::vector<CatalogApp> catalog = {
        MakeCatalogApp(L"My Task Tool", L"app.mytask", false),
        MakeCatalogApp(L"Task Alias", L"sys.task.alias", true, L"C:\\Windows\\System32\\taskmgr.exe"),
        MakeCatalogApp(L"Task Manager", L"app.taskmgr", false, L"C:\\Windows\\System32\\taskmgr.exe"),
        MakeCatalogApp(L"Taskbar Helper", L"app.taskbar", false),
        MakeCatalogApp(L"Other Task", L"app.othertask", false),
    };
    const std::vector<Result> matched = MatchApps(catalog, L"task", Scope::All);
    // "Task Alias" (searchOnly) shares taskmgr.exe target with ordinary "Task Manager" and is deduplicated.
    ASSERT_EQ(matched.size(), 4u);
    EXPECT_EQ(matched[0].title, L"Task Manager");
    EXPECT_EQ(matched[1].title, L"Taskbar Helper");
    EXPECT_EQ(matched[2].title, L"My Task Tool");
    EXPECT_EQ(matched[3].title, L"Other Task");
}

TEST(SpotlightResultsTest, FileResultsSplitsPathAndUsesNamer)
{
    std::vector<filesearch::Result> found = {
        {L"C:\\Users\\demo\\report.pdf", false, 100, {}},
        {L"C:\\Projects", true, 0, {}},
        {L"plain", false, 0, {}},
    };
    const std::vector<Result> out = FileResults(std::move(found), [](const std::wstring& folder) { return L"[" + folder + L"]"; });
    ASSERT_EQ(out.size(), 3u);
    EXPECT_EQ(out[0].kind, Kind::File);
    EXPECT_EQ(out[0].title, L"report.pdf");
    EXPECT_EQ(out[0].detail, L"[C:\\Users\\demo]");
    EXPECT_EQ(out[0].path, L"C:\\Users\\demo\\report.pdf");
    EXPECT_EQ(out[1].kind, Kind::Folder);
    EXPECT_EQ(out[1].title, L"Projects");
    EXPECT_EQ(out[1].detail, L"[C:\\]");
    EXPECT_EQ(out[2].title, L"plain");
    EXPECT_EQ(out[2].detail, L"[]");
}

} // namespace
