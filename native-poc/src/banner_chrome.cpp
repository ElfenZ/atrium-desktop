// Banner hiding: the production state machine (shell/system_chrome.cpp ApplyBannersHidden -> enable /
// disable) driven by a stand-in for BannerChromeOps.
//
// Real production code exercised:
//   * ApplyBannersHidden, PlanQuiet, SaveChromeRecord, ApplyUndoLeftover, kQuietProfile/_Off, QuietAction
//     (compiled from native/core/shell/system_chrome.cpp into atrium_core_lib.lib).
//   * notification::AcceptsNotificationPopup (ui/notification_layout.h) - the rule that keeps Atrium's
//     own cards visible while Do Not Disturb is only there to hide the system's banners.
//
// Replica: the shell side. QuietProfile()/SetQuietProfile() talk to the undocumented
// IQuietHoursSettings COM service and SetAutoPlayBanner writes HKCU; the POC replaces them with
// in-memory fakes, and the recovery record goes to a file under native-poc/data instead of
// %LOCALAPPDATA%\Atrium\system.json. Nothing here reads or writes a real Windows setting.
#include "harness.h"

#include "shell/system_chrome.h"
#include "settings.h"
#include "ui/notification_layout.h"

#include <windows.h>
#include <shellapi.h>

#include <algorithm>
#include <string>
#include <vector>

using namespace atrium;

namespace {

// What system.json claims, obtained by letting production parsing decide: a copy of the record is run
// through ApplyUndoLeftover (Windows.Data.Json inside the library) with recording ops, so the POC never
// re-implements the file format. The original file is left untouched.
struct RecordProbe {
    bool somethingToUndo = false; // ApplyUndoLeftover returned true (a non-empty record)
    bool autoHide = false;        // the record claims the taskbar auto-hide
    bool quiet = false;           // the record claims Do Not Disturb
    std::wstring quietRestore;    // the profile it would put back
    bool autoPlay = false;        // the record claims the AutoPlay banner
};

RecordProbe ProbeRecord(const std::wstring& path, const std::wstring& currentQuiet = kQuietProfile)
{
    RecordProbe probe;
    const std::wstring copy = path + L".probe";
    DeleteFileW(copy.c_str());
    if (!CopyFileW(path.c_str(), copy.c_str(), FALSE))
        return probe;
    const UndoLeftoverOps ops{
        .showTaskbars = [] {},
        .setAutoHide = [&probe](bool) {
            probe.autoHide = true;
            return true;
        },
        .quietProfile = [currentQuiet] { return currentQuiet; },
        .setQuietProfile =
            [&probe](const wchar_t* p) {
                probe.quiet = true;
                probe.quietRestore = p;
                return true;
            },
        .setAutoPlayBanner = [&probe](bool) {
            probe.autoPlay = true;
            return true;
        },
        .saveRecord = [](const ChromeRecord&) { return true; },
    };
    probe.somethingToUndo = ApplyUndoLeftover(copy, ops, nullptr);
    DeleteFileW(copy.c_str());
    return probe;
}


// The fake shell: a DND profile string, the AutoPlay banner flag, and scripted failures.
struct FakeShell {
    std::wstring quiet = kQuietProfileOff;
    bool autoPlayShown = true;
    bool quietServiceAvailable = true;
    bool setQuietSucceeds = true;
    bool setAutoPlaySucceeds = true;
    bool saveSucceeds = true;
    int quietWrites = 0;
    int autoPlayWrites = 0;
    int saves = 0;
    std::vector<std::string> events;
    ChromeRecord lastSaved;
};

BannerChromeOps MakeOps(FakeShell& shell, const std::wstring& recordPath)
{
    return BannerChromeOps{
        .quietProfile = [&shell]() -> std::wstring { return shell.quietServiceAvailable ? shell.quiet : std::wstring{}; },
        .setQuietProfile =
            [&shell](const wchar_t* profile) {
                ++shell.quietWrites;
                shell.events.emplace_back("setQuietProfile:" + poc::Narrow(profile));
                if (!shell.setQuietSucceeds)
                    return false;
                shell.quiet = profile;
                return true;
            },
        .autoPlayBannerShown = [&shell]() { return shell.autoPlayShown; },
        .setAutoPlayBanner =
            [&shell](bool shown) {
                ++shell.autoPlayWrites;
                shell.events.emplace_back(std::string("setAutoPlayBanner:") + (shown ? "true" : "false"));
                if (!shell.setAutoPlaySucceeds)
                    return false;
                shell.autoPlayShown = shown;
                return true;
            },
        // Production writer: SaveChromeRecord creates or deletes system.json.
        .saveRecord =
            [&shell, recordPath](const ChromeRecord& record) {
                ++shell.saves;
                shell.events.emplace_back("saveRecord");
                shell.lastSaved = record;
                if (!shell.saveSucceeds)
                    return false;
                return SaveChromeRecord(recordPath, record);
            },
    };
}

std::wstring RecordPathFor(const wchar_t* name)
{
    const std::wstring dir = poc::ResetCaseDir(name);
    return dir.empty() ? std::wstring{} : dir + L"\\system.json";
}

bool FileExists(const std::wstring& path) { return GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES; }

int IndexOf(const std::vector<std::string>& events, const std::string& what)
{
    const auto it = std::ranges::find(events, what);
    return it == events.end() ? -1 : int(it - events.begin());
}

} // namespace

POC_TEST("banner-chrome", HideRecordsBeforeTouchingDndAndAutoPlay)
{
    FakeShell shell;
    const std::wstring record = RecordPathFor(L"banner_hide");
    BannerChromeOps ops = MakeOps(shell, record);
    BannerChromeState state;

    ApplyBannersHidden(true, state, {}, ops);
    CHECK_MSG(state.bannersHidden, "banners reported hidden");
    CHECK_MSG(state.quietOurs, "the DND change is Atrium's");
    CHECK_MSG(state.quietReady, "DND is alarms-only, so Atrium's own cards stay");
    CHECK_EQ(state.quietBefore, std::wstring(kQuietProfileOff));
    CHECK_MSG(state.autoPlayBannerOurs, "the AutoPlay banner change is Atrium's to restore");
    CHECK_MSG(state.autoPlayBannerReady, "AutoPlay banners are off");

    // The recovery record precedes the shell writes: a crash right after the DND write is undone by the
    // next start (SystemChrome's constructor -> UndoLeftover) or by the guard.
    const int save = IndexOf(shell.events, "saveRecord");
    const int quiet = IndexOf(shell.events, "setQuietProfile:Microsoft.QuietHoursProfile.AlarmsOnly");
    const int autoPlay = IndexOf(shell.events, "setAutoPlayBanner:false");
    CHECK_MSG(save >= 0 && quiet > save, "saveRecord precedes the DND write");
    CHECK_MSG(save >= 0 && autoPlay > save, "saveRecord precedes the AutoPlay registry write");
    CHECK(shell.lastSaved.quiet);
    CHECK_EQ(shell.lastSaved.quietRestore, std::wstring(kQuietProfileOff));
    CHECK(shell.lastSaved.autoPlayBanner);
    CHECK_EQ(shell.quiet, std::wstring(kQuietProfile));

    const RecordProbe onDisk = ProbeRecord(record);
    CHECK_MSG(onDisk.somethingToUndo, "system.json exists while the change is live");
    CHECK_MSG(onDisk.quiet, "system.json claims the DND change");
    CHECK_EQ(onDisk.quietRestore, std::wstring(kQuietProfileOff));
    CHECK_MSG(onDisk.autoPlay, "system.json claims the AutoPlay change");

    // A repeat with nothing changed touches nothing.
    const int quietBeforeSecond = shell.quietWrites;
    ApplyBannersHidden(true, state, {}, ops);
    CHECK_EQ(shell.quietWrites, quietBeforeSecond);

    // The production popup rule: quiet hours Atrium caused must not suppress Atrium's own card.
    CHECK_MSG(notification::AcceptsNotificationPopup(QUNS_QUIET_TIME, /*quietIsOurs=*/true, false, false, false),
              "quiet hours we caused still accepts Atrium's popup");
    CHECK_MSG(!notification::AcceptsNotificationPopup(QUNS_QUIET_TIME, /*quietIsOurs=*/false, false, false, false),
              "quiet hours the user chose suppresses it");
}

POC_TEST("banner-chrome", RestorePutsBackTheUsersProfile)
{
    FakeShell shell;
    shell.quiet = L"Microsoft.QuietHoursProfile.PriorityOnly";
    const std::wstring record = RecordPathFor(L"banner_restore");
    BannerChromeOps ops = MakeOps(shell, record);
    BannerChromeState state;

    ApplyBannersHidden(true, state, {}, ops);
    CHECK_EQ(shell.quiet, std::wstring(kQuietProfile));
    CHECK_EQ(state.quietBefore, std::wstring(L"Microsoft.QuietHoursProfile.PriorityOnly"));

    ApplyBannersHidden(false, state, {}, ops);
    CHECK_EQ(shell.quiet, std::wstring(L"Microsoft.QuietHoursProfile.PriorityOnly"));
    CHECK_MSG(!state.quietOurs, "ownership cleared after a successful restore");
    CHECK_MSG(state.quietBefore.empty(), "nothing left to restore");
    CHECK_MSG(shell.autoPlayShown, "AutoPlay banners restored");
    CHECK_MSG(!state.autoPlayBannerOurs, "AutoPlay ownership cleared");
    CHECK_MSG(!state.bannersHidden, "banners no longer reported hidden");
    CHECK_MSG(!FileExists(record), "an empty record removes system.json (nothing left to undo)");
}

POC_TEST("banner-chrome", UserChoiceWinsOverAtrium)
{
    FakeShell shell;
    const std::wstring record = RecordPathFor(L"banner_user_choice");
    BannerChromeOps ops = MakeOps(shell, record);
    BannerChromeState state;

    ApplyBannersHidden(true, state, {}, ops);
    CHECK_MSG(state.quietOurs, "Atrium owns the change at first");
    CHECK_EQ(shell.quietWrites, 1);

    // The user picks another profile in Windows while Atrium is hiding banners.
    shell.quiet = L"Microsoft.QuietHoursProfile.PriorityOnly";
    ApplyBannersHidden(false, state, {}, ops);
    CHECK_MSG(!state.quietOurs, "Atrium gives up ownership rather than overwrite the user");
    CHECK_EQ(shell.quiet, std::wstring(L"Microsoft.QuietHoursProfile.PriorityOnly"));
    CHECK_MSG(shell.quietWrites == 1, "no second DND write on the user's own choice");
    CHECK_MSG(!FileExists(record), "the recovery record is gone once nothing is Atrium's");
}

POC_TEST("banner-chrome", FailedRestoreKeepsTheRecoveryRecord)
{
    FakeShell shell;
    const std::wstring record = RecordPathFor(L"banner_restore_fail");
    BannerChromeOps ops = MakeOps(shell, record);
    BannerChromeState state;

    ApplyBannersHidden(true, state, {}, ops);
    CHECK(FileExists(record));

    shell.setQuietSucceeds = false;
    ApplyBannersHidden(false, state, {}, ops);
    CHECK_MSG(state.quietOurs, "a failed DND restore keeps ownership for a retry");
    CHECK_EQ(shell.quiet, std::wstring(kQuietProfile));
    CHECK_MSG(FileExists(record), "system.json still names the change, so the next start or the guard retries");
    const RecordProbe retry = ProbeRecord(record);
    CHECK_MSG(retry.somethingToUndo && retry.quiet, "the retry record still claims DND");
    CHECK_EQ(retry.quietRestore, std::wstring(kQuietProfileOff));

    shell.setQuietSucceeds = true;
    ApplyBannersHidden(false, state, {}, ops);
    CHECK_EQ(shell.quiet, std::wstring(kQuietProfileOff));
    CHECK_MSG(!state.quietOurs, "the retry clears ownership");
    CHECK_MSG(!FileExists(record), "and removes the record");
}

POC_TEST("banner-chrome", UnavailableServiceKeepsOnlyWhatChanged)
{
    FakeShell shell;
    shell.quietServiceAvailable = false; // QuietHoursSettings COM not registered
    const std::wstring record = RecordPathFor(L"banner_no_service");
    BannerChromeOps ops = MakeOps(shell, record);
    BannerChromeState state;

    ApplyBannersHidden(true, state, {}, ops);
    CHECK_MSG(!state.quietReady, "banners are not actually hidden without the DND service");
    CHECK_MSG(!state.quietOurs, "and it is not Atrium's change");
    CHECK_MSG(state.autoPlayBannerOurs, "the AutoPlay registry route works on its own");
    CHECK_EQ(shell.quietWrites, 0);

    const RecordProbe onDisk = ProbeRecord(record);
    CHECK_MSG(!onDisk.quiet, "no DND claim in the record");
    CHECK_MSG(onDisk.autoPlay, "the AutoPlay claim is there");
}

POC_TEST("banner-chrome", SaveFailureLeavesTheShellAlone)
{
    FakeShell shell;
    const std::wstring record = RecordPathFor(L"banner_save_fail");
    BannerChromeOps ops = MakeOps(shell, record);
    shell.saveSucceeds = false;
    BannerChromeState state;

    ApplyBannersHidden(true, state, {}, ops);
    CHECK_MSG(!state.bannersHidden, "a hide that cannot be recorded does not happen");
    CHECK_MSG(!state.quietOurs && !state.autoPlayBannerOurs, "nothing is claimed");
    CHECK_EQ(shell.quietWrites, 0);
    CHECK_EQ(shell.autoPlayWrites, 0);
    CHECK_EQ(shell.quiet, std::wstring(kQuietProfileOff));
    CHECK_MSG(shell.autoPlayShown, "AutoPlay banners untouched");
    CHECK_MSG(!FileExists(record), "and no half-written record");
}

POC_TEST("banner-chrome", UndoLeftoverRestoresACrashedRun)
{
    // A run that got far enough to write the record but not to restore: the next start reads system.json
    // through ApplyUndoLeftover before the settings hide anything again.
    const std::wstring record = RecordPathFor(L"banner_undo_leftover");
    const ChromeRecord left{.quiet = true, .quietRestore = L"Microsoft.QuietHoursProfile.PriorityOnly", .autoPlayBanner = true};
    CHECK(SaveChromeRecord(record, left));
    CHECK(FileExists(record));

    std::wstring quiet = kQuietProfile; // left in alarms-only by the crashed run
    bool autoPlayShown = false;         // and with the AutoPlay banner off
    int quietWrites = 0, playWrites = 0, saveCalls = 0;
    const UndoLeftoverOps ops{
        .showTaskbars = [] {},
        .setAutoHide = [](bool) { return true; },
        .quietProfile = [&quiet] { return quiet; },
        .setQuietProfile =
            [&quiet, &quietWrites](const wchar_t* p) {
                ++quietWrites;
                quiet = p;
                return true;
            },
        .setAutoPlayBanner =
            [&autoPlayShown, &playWrites](bool shown) {
                ++playWrites;
                autoPlayShown = shown;
                return true;
            },
        .saveRecord = [&saveCalls, record](const ChromeRecord& r) {
            ++saveCalls;
            return SaveChromeRecord(record, r);
        },
    };

    ChromeRecord remaining{};
    CHECK_MSG(ApplyUndoLeftover(record, ops, &remaining), "a non-empty record is undone");
    CHECK_EQ(quiet, std::wstring(L"Microsoft.QuietHoursProfile.PriorityOnly"));
    CHECK_MSG(autoPlayShown, "AutoPlay banners restored");
    CHECK_MSG(remaining.Empty(), "nothing was left un-restored");
    CHECK_MSG(!FileExists(record), "system.json removed after a complete undo");
    CHECK_EQ(quietWrites, 1);
    CHECK_EQ(playWrites, 1);

    // A record whose DND the user already changed is not overwritten.
    CHECK(SaveChromeRecord(record, ChromeRecord{.quiet = true, .quietRestore = L"Microsoft.QuietHoursProfile.PriorityOnly"}));
    quiet = kQuietProfileOff;
    quietWrites = 0;
    const int savesBefore = saveCalls;
    CHECK(ApplyUndoLeftover(record, ops, &remaining));
    CHECK_MSG(quietWrites == 0, "the user had already changed it; left alone");
    CHECK_MSG(remaining.Empty(), "and no longer tracked");
    CHECK_MSG(saveCalls > savesBefore, "the record was rewritten (empty -> removed)");
    CHECK_MSG(!FileExists(record), "and the file is gone");
}

POC_TEST("banner-chrome", CorruptRecordIsDroppedSafely)
{
    const std::wstring dir = poc::ResetCaseDir(L"banner_corrupt");
    CHECK_MSG(!dir.empty(), "a fresh directory for this test");
    const std::wstring record = dir + L"\\system.json";
    HANDLE h = CreateFileW(record.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    CHECK(h != INVALID_HANDLE_VALUE);
    if (h != INVALID_HANDLE_VALUE) {
        const char junk[] = "{ not json";
        DWORD wrote = 0;
        WriteFile(h, junk, DWORD(sizeof(junk) - 1), &wrote, nullptr);
        CloseHandle(h);
    }
    int saves = 0;
    const UndoLeftoverOps ops{
        .showTaskbars = [] {},
        .setAutoHide = [](bool) { return true; },
        .quietProfile = [] { return std::wstring(kQuietProfileOff); },
        .setQuietProfile = [](const wchar_t*) { return true; },
        .setAutoPlayBanner = [](bool) { return true; },
        .saveRecord = [&saves, record](const ChromeRecord& r) {
            ++saves;
            return SaveChromeRecord(record, r);
        },
    };
    CHECK_MSG(ApplyUndoLeftover(record, ops, nullptr), "a corrupt record still counts as leftover");
    CHECK_MSG(saves == 1, "and is cleared so it cannot be replayed");
    CHECK_MSG(!FileExists(record), "the corrupt file is gone");
    CHECK_MSG(!ApplyUndoLeftover(record, ops, nullptr), "a missing record reports nothing to undo");
}

POC_TEST("banner-chrome", PlanQuietRules)
{
    CHECK(PlanQuiet(kQuietProfileOff, true, false, {}).action == QuietAction::Hide);
    CHECK_EQ(PlanQuiet(kQuietProfileOff, true, false, {}).profile, std::wstring(kQuietProfile));
    CHECK_MSG(PlanQuiet(kQuietProfile, true, false, {}).action == QuietAction::None, "already alarms-only: nothing to do");
    CHECK_MSG(PlanQuiet(L"", true, false, {}).action == QuietAction::None, "no service: nothing to do");
    CHECK_EQ(PlanQuiet(kQuietProfile, false, true, L"Microsoft.QuietHoursProfile.PriorityOnly").profile,
             std::wstring(L"Microsoft.QuietHoursProfile.PriorityOnly"));
    CHECK_MSG(PlanQuiet(kQuietProfile, false, false, {}).action == QuietAction::None, "not ours: leave it");
    CHECK_EQ(PlanQuiet(kQuietProfile, false, true, L"").profile, std::wstring(kQuietProfileOff));
    // "Priority only" lets the AutoPlay toast through, which is why only alarms-only is used.
    CHECK_MSG(PlanQuiet(L"Microsoft.QuietHoursProfile.PriorityOnly", true, false, {}).action == QuietAction::Hide,
              "priority-only is not enough to hide system banners");
}
