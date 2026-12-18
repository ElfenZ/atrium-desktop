// Isolated notification checks: no Atrium, WPN, IM, or actual shell settings.
#include "log.h"
#include "notice_actions.h"
#include "shell/notice_badges.h"
#include "settings.h"
#include "shell/messengers.h"
#include "shell/notification_inbox.h"
#include "shell/pipe_io.h"
#include "shell/system_chrome.h"
#include "ui/notification_layout.h"

#include <winrt/base.h>

#include <cstdio>

namespace {

using namespace atrium;
constexpr DWORD kWaitMs = 2000;
constexpr UINT kWake = WM_APP + 1;
int failures = 0;

void Check(bool ok, const char* name)
{
    std::printf("%s %s\n", ok ? "PASS" : "FAIL", name);
    std::fflush(stdout);
    if (!ok)
        ++failures;
}

bool Signalled(HANDLE event, DWORD timeout = kWaitMs) { return WaitForSingleObject(event, timeout) == WAIT_OBJECT_0; }

void Recovery()
{
    constexpr wchar_t priority[] = L"Microsoft.QuietHoursProfile.PriorityOnly";
    std::wstring current;
    std::wstring requested;
    int reads = 0, writes = 0, autoPlay = 0;
    bool available = false;
    const NotificationRecoveryOps ops{
        .quietProfile =
            [&] {
                ++reads;
                return current;
            },
        .restoreQuietProfile =
            [&](const wchar_t* profile) {
                ++writes;
                requested = profile;
                return available;
            },
        .restoreAutoPlayBanner =
            [&] {
                ++autoPlay;
                return available;
            },
    };
    ChromeRecord record{};
    current = kQuietProfile;
    RestoreNotificationChrome(record, ops);
    Check(record.Empty() && reads == 0 && writes == 0 && autoPlay == 0, "user-owned AlarmsOnly without a record is untouched");

    record = {.quiet = true, .quietRestore = priority, .autoPlayBanner = true};
    current.clear();
    RestoreNotificationChrome(record, ops);
    Check(record.quiet && record.quietRestore == priority && record.autoPlayBanner && writes == 0 && autoPlay == 1,
          "unavailable DND and failed AutoPlay keep recovery obligations");
    current = kQuietProfile;
    RestoreNotificationChrome(record, ops);
    Check(record.quiet && record.autoPlayBanner && writes == 1 && requested == priority, "failed DND write remains retryable");
    available = true;
    RestoreNotificationChrome(record, ops);
    Check(record.Empty() && writes == 2 && autoPlay == 3 && requested == priority, "retry restores recorded profile and AutoPlay");

    record = {.quiet = true, .quietRestore = kQuietProfileOff};
    current = priority;
    RestoreNotificationChrome(record, ops);
    Check(record.Empty() && writes == 2, "a different user-selected profile wins over legacy recovery");
    record = {.quiet = true, .quietRestore = kQuietProfile};
    current = kQuietProfile;
    RestoreNotificationChrome(record, ops);
    Check(record.Empty() && writes == 3 && requested == kQuietProfileOff, "even malformed legacy records cannot apply AlarmsOnly");
    record = {.quiet = true, .quietRestore = priority, .autoPlayBanner = true};
    RestoreNotificationChrome(record, ops, false);
    Check(record.quiet && record.quietRestore == priority && !record.autoPlayBanner && writes == 3,
          "exit does not race a pending user DND write; AutoPlay recovery is independent");
}

void UserDndPersistence()
{
    wchar_t executable[32768]{};
    const DWORD length = GetModuleFileNameW(nullptr, executable, DWORD(std::size(executable)));
    if (length == 0 || length >= std::size(executable)) {
        Check(false, "resolve the executable's isolated fixture directory");
        return;
    }
    const std::wstring dir(executable, length);
    const std::wstring path = dir.substr(0, dir.find_last_of(L'\\') + 1) + L"notification-recovery-" + std::to_wstring(GetCurrentProcessId()) + L".json";
    const ChromeRecord original{.taskbarHidden = true, .quiet = true, .quietRestore = kQuietProfileOff, .autoPlayBanner = true};
    ChromeRecord record = original;
    if (!SaveChromeRecord(path, record)) {
        Check(false, "write the isolated recovery fixture");
        return;
    }
    const auto read = [&](const ChromeRecord& expected) {
        ChromeRecord parsed;
        const UndoLeftoverOps readOps{.showTaskbars = [] {}, .restoreNotifications = false, .saveRecord = [](const ChromeRecord&) { return true; }};
        return ApplyUndoLeftover(path, readOps, &parsed) && parsed.quiet == expected.quiet && parsed.quietRestore == expected.quietRestore &&
               parsed.autoPlayBanner == expected.autoPlayBanner;
    };
    int retireAttempts = 0;
    const auto retire = [&] {
        ++retireAttempts;
        ChromeRecord updated = record;
        updated.quiet = false;
        updated.quietRestore.clear();
        if (!SaveChromeRecord(path, updated))
            return false;
        record = std::move(updated);
        return true;
    };
    std::wstring actual = kQuietProfile;
    bool setterSucceeds = false;
    bool apply = false;
    int writes = 0;
    const NotificationRecoveryOps ops{
        .quietProfile = [&] { return actual; },
        .restoreQuietProfile =
            [&](const wchar_t* wanted) {
                ++writes;
                if (apply)
                    actual = wanted;
                return setterSucceeds;
            },
        .restoreAutoPlayBanner = [] { return false; },
    };
    auto result = SelectQuietProfile(false, ops, retire);
    Check(!result.confirmed && result.active == true && retireAttempts == 0 && record == original && read(original),
          "failed user write keeps durable legacy recovery and reports the unchanged Windows state");
    setterSucceeds = true;
    result = SelectQuietProfile(false, ops, retire);
    Check(!result.confirmed && result.active == true && retireAttempts == 0 && read(original),
          "a setter success without readback confirmation does not clear the legacy record");
    apply = true;
    result = SelectQuietProfile(true, ops, retire);
    Check(!result.confirmed && result.active == true && writes == 2 && retireAttempts == 0 && read(original),
          "AlarmsOnly with a live legacy obligation is not re-applied or transferred");

    const UndoLeftoverOps guard{
        .showTaskbars = [] {},
        .notifications = ops,
        .saveRecord = [&](const ChromeRecord& updated) { return SaveChromeRecord(path, updated); },
    };
    {
        // Allow the guard to read the fixture, but force the atomic replace to fail.
        winrt::handle lock{CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr)};
        Check(lock.get() != INVALID_HANDLE_VALUE, "lock the synthetic recovery file against replacement");
        result = SelectQuietProfile(false, ops, retire);
        Check(result.confirmed && result.active == false && record == original && read(original),
              "manual off survives record write failure and keeps the durable obligation");
        result = SelectQuietProfile(true, ops, retire);
        Check(!result.confirmed && result.active == false && writes == 3 && retireAttempts == 2 && read(original),
              "failed retirement blocks AlarmsOnly before a Windows write and returns the real state");
        ChromeRecord pending;
        Check(ApplyUndoLeftover(path, guard, &pending) && pending.quiet && pending.quietRestore == original.quietRestore && actual == kQuietProfileOff &&
                  writes == 3 && read(original),
              "guard leaves manual off alone and reports the quiet record still on disk when cleanup fails");
    }
    result = SelectQuietProfile(true, ops, retire);
    ChromeRecord expected = original;
    expected.quiet = false;
    expected.quietRestore.clear();
    Check(result.confirmed && result.active == true && record == expected && read(expected) && writes == 4,
          "confirmed manual choice durably clears only the quiet recovery field");
    Check(ApplyUndoLeftover(path, guard) && writes == 4 && actual == kQuietProfile, "a restarted crash guard does not undo the confirmed manual choice");
    Check(SaveChromeRecord(path, {}), "remove isolated recovery fixture");
}

void SourcePolicy()
{
    DWORD session = 0;
    ProcessIdToSessionId(GetCurrentProcessId(), &session);
    const auto suffix = std::to_wstring(session);
    Check(CoreSessionPipeName(L"Core", false) == LR"(\\.\pipe\Atrium.Core.)" + suffix &&
              CoreSessionPipeName(L"Lifecycle", false) == LR"(\\.\pipe\Atrium.Lifecycle.)" + suffix,
          "production settings and lifecycle keep their legacy pipe names");
    Check(CoreSessionPipeName(L"Core", true) == LR"(\\.\pipe\Atrium.Core.Development.)" + suffix &&
              CoreSessionPipeName(L"Lifecycle", true) == LR"(\\.\pipe\Atrium.Lifecycle.Development.)" + suffix,
          "development settings and lifecycle have separate session endpoints");
    Settings saved{};
    saved.bar = saved.trayHost = saved.hideBanners = saved.wechatReadDb = true;
    saved.notifyListener = saved.notifyQQ = saved.notifyWeChat = saved.notifyFeishu = saved.notifyWeCom = saved.notifyDingTalk = saved.barBadges = true;
    Settings effective = saved;
    ApplyNotificationRuntimePolicy(effective, true);
    Check(!effective.notifyListener && !effective.notifyQQ && !effective.notifyWeChat && !effective.notifyFeishu && !effective.notifyWeCom &&
              !effective.notifyDingTalk && !effective.barBadges && effective.bar && effective.trayHost && saved.wechatReadDb && saved.hideBanners,
          "Development overrides all live reader and badge switches without touching saved switches or the tray");
    effective = saved;
    ApplyNotificationRuntimePolicy(effective, false);
    Check(effective.notifyListener && effective.notifyQQ && effective.notifyWeChat && effective.notifyFeishu && effective.notifyWeCom &&
              effective.notifyDingTalk && effective.barBadges && effective.trayHost,
          "normal settings retain notification sources and badges");
    Check(DefaultDataDirectory(L"profile", true) == LR"(profile\AtriumDevelopment)" && DefaultDataDirectory(L"profile", false) == LR"(profile\Atrium)",
          "development default data path cannot reuse the installed store");
    Check(!MessengerFlashUsesPopup(Messenger::Feishu) && MessengerNoticeIsSilent(Messenger::Feishu) &&
              !MessengerNoticeIsSilent(Messenger::QQ) && MessengerFlashUsesPopup(Messenger::WeChat) && !MessengerFlashUsesPopup(Messenger::QQ) &&
              !MessengerFlashUsesPopup(Messenger::DingTalk),
          "Feishu is silent on detail and flash paths, WeChat preserves fallback popups");
    Check(NoticeExeWordsMatch(L"com.kiki.desktop", L"kiki-desktop") && !NoticeExeWordsMatch(L"com.kiki.desktop", L"kiki") &&
              !NoticeExeWordsMatch(L"com.kiki.desktop", L"kiki-launcher"), "only two or more matching executable tokens count");
    UniqueNoticeTask match;
    match.Add(L"one");
    match.Add(L"one");
    Check(match.Match() == L"one", "multiple matched windows of one task agree");
    match.Add(L"two");
    Check(match.Match().empty(), "two matching tasks are ambiguous");
    notice_badges::NoticeBadgeCounts counts;
    const auto flashBadge = [&](bool rising, Messenger m = Messenger::None) {
        return counts.AddFlash(L"test", BadgeApp::None, m, rising, false);
    };
    Check(flashBadge(true) && !flashBadge(false) && !flashBadge(true, Messenger::WeChat) && counts.CountFor(L"test") == 1,
          "generic flash counts only a non-chat rising edge");
    for (int i = 0; i < 100; ++i)
        flashBadge(true);
    Check(counts.CountFor(L"test") == 99 && counts.Clear(L"test") && counts.Empty(), "generic flash caps at 99 and clears");
    const Notice flash{.source = L"feishu", .time = 5000, .pid = 11, .flashFallback = true};
    Notice detail{.source = L"feishu", .time = 6500, .pid = 11};
    Check(notification::MatchesRecentFlashFallback(flash, detail, MessengerAlerts::kQuietMs), "a late Feishu detail replaces the same recent fallback");
    detail.pid = 12;
    Check(!notification::MatchesRecentFlashFallback(flash, detail, MessengerAlerts::kQuietMs), "one account cannot replace another account's popup");
    detail.pid = 11;
    detail.time = 15000;
    Check(!notification::MatchesRecentFlashFallback(flash, detail, MessengerAlerts::kQuietMs), "an unrelated later detail is not suppressed");
    const NoticeSourceSettings barOff{.bar = false, .notifyListener = true, .notifyQQ = true};
    Check(!NoticeSourceEnabled(L"windows", Messenger::QQ, barOff) && !MessengerEnabled(Messenger::QQ, barOff),
          "bar disabled blocks Windows and flash delivery");
    Check(!notification::AcceptsNotificationPopup(QUNS_QUIET_TIME, false, false, false) &&
              notification::AcceptsNotificationPopup(QUNS_ACCEPTS_NOTIFICATIONS, false, false, false),
          "quiet-time is respected and normal Atrium-native popups remain possible");
}

void Worker(HWND host)
{
    auto retired = std::make_shared<NotificationInbox>(host, kWake);
    auto active = std::make_shared<NotificationInbox>(host, kWake);
    struct Events {
        winrt::handle entered{CreateEventW(nullptr, TRUE, FALSE, nullptr)};
        winrt::handle release{CreateEventW(nullptr, TRUE, FALSE, nullptr)};
        winrt::handle lateRejected{CreateEventW(nullptr, TRUE, FALSE, nullptr)};
        winrt::handle delivered{CreateEventW(nullptr, TRUE, FALSE, nullptr)};
    };
    const auto events = std::make_shared<Events>();
    if (!StartNotificationWorker(retired,
                                 [events](NotificationInbox& inbox) {
                                     inbox.Post(Notice{.source = L"windows", .title = L"queued before disable", .externalId = 1});
                                     SetEvent(events->entered.get());
                                     WaitForSingleObject(events->release.get(), kWaitMs); // simulates a stuck external call that ignores stop
                                     if (!inbox.Post(Notice{.source = L"windows", .title = L"late completion", .externalId = 1}))
                                         SetEvent(events->lateRejected.get());
                                 }) ||
        !Signalled(events->entered.get())) {
        retired->Stop();
        SetEvent(events->release.get());
        Check(false, "blocked worker started");
        return;
    }
    WpnReadCompletion completion;
    retired->Stop();
    Check(retired->Take().empty() && completion.Wait(retired->StopEvent(), 0) == WAIT_OBJECT_0,
          "disable signals stop and drops queued payload while external call is still blocked");
    const bool started = StartNotificationWorker(active, [events](NotificationInbox& inbox) {
        if (inbox.Post(Notice{.source = L"windows", .title = L"new session", .externalId = 2}))
            SetEvent(events->delivered.get());
    });
    Check(started && !Signalled(events->delivered.get(), 30), "re-enable cannot start a second read while the retired worker is stuck");
    SetEvent(events->release.get());
    Check(Signalled(events->lateRejected.get()), "late completion from retired listener is discarded");
    Check(Signalled(events->delivered.get()), "new session starts after the old worker returns");
    completion.Signal();
    Check(completion.Wait(active->StopEvent(), 0) == WAIT_OBJECT_0 + 1, "normal completion is accepted without a timeout");
    const auto notices = active->Take();
    Check(notices.size() == 1 && notices.front().externalId == 2 && notices.front().title == L"new session", "only current-session data reaches the host");
    active->Stop();
}

void MissingCompletion(HWND host)
{
    auto oldReader = std::make_shared<NotificationInbox>(host, kWake);
    auto newReader = std::make_shared<NotificationInbox>(host, kWake);
    struct Events {
        winrt::handle expired{CreateEventW(nullptr, TRUE, FALSE, nullptr)};
        winrt::handle resumed{CreateEventW(nullptr, TRUE, FALSE, nullptr)};
        std::weak_ptr<WpnReadCompletion> lateCallback;
    };
    const auto events = std::make_shared<Events>();
    const bool started = StartNotificationWorker(oldReader, [events](NotificationInbox& inbox) {
        auto completion = std::make_shared<WpnReadCompletion>();
        events->lateCallback = completion;
        const DWORD status = completion->Wait(inbox.StopEvent(), 30);
        completion.reset();
        if (status == WAIT_TIMEOUT)
            SetEvent(events->expired.get());
    });
    const bool expired = started && Signalled(events->expired.get());
    Check(expired && events->lateCallback.expired(), "a missing completion times out and a late callback cannot acquire its event");
    oldReader->Stop();
    const bool reopened = StartNotificationWorker(newReader, [events](NotificationInbox&) { SetEvent(events->resumed.get()); });
    Check(reopened && Signalled(events->resumed.get()), "the worker slot is reusable even when the old completion never arrives");
    newReader->Stop();
}

} // namespace

int main()
{
    ShutdownLog(); // failure scenarios must never create or append to the installed app log
    winrt::init_apartment();
    Recovery();
    UserDndPersistence();
    SourcePolicy();
    const HWND host = CreateWindowExW(0, L"STATIC", L"", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, nullptr, nullptr);
    if (host) {
        Worker(host);
        MissingCompletion(host);
        DestroyWindow(host);
    } else {
        Check(false, "create a private message-only test window");
    }
    winrt::uninit_apartment();
    return failures == 0 ? 0 : 1;
}
