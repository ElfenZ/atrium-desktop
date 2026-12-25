// Isolated notification checks: no Atrium, WPN, IM, or actual shell settings.
#include "log.h"
#include "notice_actions.h"
#include "shell/notice_badges.h"
#include "settings.h"
#include "shell/messengers.h"
#include "shell/notification_inbox.h"
#include "shell/pipe_io.h"
#include "shell/system_chrome.h"
#include "shell/toast_activation.h"
#include "ui/notification_layout.h"
#include "ui/notifications.h"

#include <winrt/base.h>

#include <cstdio>
#include <thread>

namespace atrium {

// The centre's view and clicks without any window on screen: nothing here shows a surface, except the
// popup-beside-the-tray check, on a desktop of its own.
struct NotificationsTestAccess {
    using Mode = Notifications::Mode;
    static std::vector<uint64_t> Listed(const Notifications& n) { return n.ListedIds(); }
    static const std::vector<Notice>& Inbox(const Notifications& n) { return n.notices_; }
    static std::vector<uint64_t>& Popup(Notifications& n) { return n.popupIds_; }
    static void SetFront(Notifications& n, uint64_t id) { n.popup_.frontId = id; }
    static bool Compact(const Notifications& n) { return n.compact_; }
    static void Open(Notifications& n) { n.MarkListedRead(), n.Changed(); }
    static void Click(Notifications& n, Mode mode, const std::wstring& id) { n.Click(mode, id); }
    static D2D1_SIZE_F Card(Notifications& n)
    {
        n.RefreshPrivacy();
        return {n.CardWidth(), n.CardHeight()};
    }
    static void Presenting(Notifications& n, bool on)
    {
        n.presentationQuery_ = [on] { return on; };
    }
    static void PrivacyTick(Notifications& n) { n.OnPrivacyTimer(); }
    static bool PopupShown(const Notifications& n) { return n.popup_.surface->Visible(); }
    static RECT PopupRect(const Notifications& n) { return n.popup_.surface->Rect(); }
    static bool Beside(const Notifications& n) { return n.popup_.beside.has_value(); }
    // One stack hit as the popup paints it, with `front` showing; no window is involved.
    static void Stack(Notifications& n, uint64_t front, UINT message)
    {
        n.popup_.hits = {{D2D1::RectF(0, 0, 320, 104), L"stack"}};
        n.popup_.frontId = front;
        LRESULT result = 0;
        n.Message(Mode::Popup, message, 0, MAKELPARAM(40, 40), result);
    }
};

} // namespace atrium

namespace {

using namespace atrium;
using Access = NotificationsTestAccess;
constexpr DWORD kWaitMs = 2000;
constexpr UINT kWake = WM_APP + 1;
constexpr UINT kActivated = WM_APP + 2;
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
    Check(!MessengerFlashUsesPopup(Messenger::Feishu) && MessengerNoticeIsSilent(Messenger::Feishu) && !MessengerNoticeIsSilent(Messenger::QQ) &&
              MessengerFlashUsesPopup(Messenger::WeChat) && !MessengerFlashUsesPopup(Messenger::QQ) && !MessengerFlashUsesPopup(Messenger::DingTalk),
          "Feishu is silent on detail and flash paths, WeChat preserves fallback popups");
    Check(NoticeExeWordsMatch(L"com.kiki.desktop", L"kiki-desktop") && !NoticeExeWordsMatch(L"com.kiki.desktop", L"kiki") &&
              !NoticeExeWordsMatch(L"com.kiki.desktop", L"kiki-launcher"),
          "only two or more matching executable tokens count");
    UniqueNoticeTask match;
    match.Add(L"one");
    match.Add(L"one");
    Check(match.Match() == L"one", "multiple matched windows of one task agree");
    match.Add(L"two");
    Check(match.Match().empty(), "two matching tasks are ambiguous");
    notice_badges::NoticeBadgeCounts counts;
    const auto flashBadge = [&](bool rising, Messenger m = Messenger::None) { return counts.AddFlash(L"test", BadgeApp::None, m, rising, false); };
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

struct BlockedAction {
    winrt::handle entered{CreateEventW(nullptr, TRUE, FALSE, nullptr)};
    winrt::handle release{CreateEventW(nullptr, TRUE, FALSE, nullptr)};
    bool continuationDenied = false;
};

ToastActivationWork BlockUntilReleased(std::shared_ptr<BlockedAction> blocked)
{
    return [blocked = std::move(blocked)](const ToastCanContinue& canContinue) {
        SetEvent(blocked->entered.get());
        WaitForSingleObject(blocked->release.get(), 3 * kWaitMs);
        blocked->continuationDenied = !canContinue();
        return ToastActivationResult::Activated;
    };
}

bool ExpectActivation(HWND host, uint64_t id, ToastActivationResult result)
{
    const auto deadline = GetTickCount64() + kWaitMs;
    MSG message{};
    do {
        if (PeekMessageW(&message, host, kActivated, kActivated, PM_REMOVE))
            return message.wParam == id && message.lParam == static_cast<LPARAM>(result);
        const auto now = GetTickCount64();
        if (now >= deadline)
            break;
        MsgWaitForMultipleObjects(0, nullptr, FALSE, DWORD(deadline - now), QS_POSTMESSAGE);
    } while (true);
    return false;
}

ToastActivationRequest StartWhenAvailable(const std::shared_ptr<NotificationInbox>& session, uint64_t id, const ToastActivationWork& work, DWORD timeout = 3000)
{
    const auto deadline = GetTickCount64() + kWaitMs;
    do {
        const auto request = StartToastActivation(session, kActivated, id, work, timeout);
        if (request != ToastActivationRequest::Busy)
            return request;
        // A completed action can still be draining its timer.
        if (Signalled(session->StopEvent(), 10))
            return ToastActivationRequest::Unavailable;
    } while (GetTickCount64() < deadline);
    return ToastActivationRequest::Busy;
}

bool CompleteNextActivation(HWND host, const std::shared_ptr<NotificationInbox>& session, uint64_t id)
{
    return StartWhenAvailable(session, id, [](const ToastCanContinue&) { return ToastActivationResult::Activated; }) == ToastActivationRequest::Started &&
           ExpectActivation(host, id, ToastActivationResult::Activated);
}

void ActivationTimeout(HWND host)
{
    auto session = std::make_shared<NotificationInbox>(host, kWake);
    const auto blocked = std::make_shared<BlockedAction>();
    const auto started = StartToastActivation(session, kActivated, 11, BlockUntilReleased(blocked), 500);
    const bool entered = started == ToastActivationRequest::Started && Signalled(blocked->entered.get());
    Check(entered, "original toast action runs on its own worker");
    Check(entered && ExpectActivation(host, 11, ToastActivationResult::Indeterminate), "a blocked action reports an unknown result by the deadline");
    const auto busy = StartToastActivation(session, kActivated, 12, [](const ToastCanContinue&) { return ToastActivationResult::Activated; });
    Check(busy == ToastActivationRequest::Busy, "a timed-out action keeps the slot occupied without queueing another click");
    SetEvent(blocked->release.get());
    const bool next = CompleteNextActivation(host, session, 13);
    Check(next, "the next action starts only after the old call returns, without a late success from the old action");
    Check(next && blocked->continuationDenied, "the expired action cannot proceed to external dispatch after the deadline");
    session->Stop();
}

void ActivationDoesNotHoldReaderSlot(HWND host)
{
    auto retired = std::make_shared<NotificationInbox>(host, kWake);
    auto current = std::make_shared<NotificationInbox>(host, kWake);
    const auto reading = std::make_shared<WpnReadCompletion>();
    const auto delivered = std::make_shared<WpnReadCompletion>();
    const auto blocked = std::make_shared<BlockedAction>();
    const bool reader = StartNotificationWorker(retired,
                                                [reading](NotificationInbox& inbox) {
                                                    reading->Signal();
                                                    WaitForSingleObject(inbox.StopEvent(), 3 * kWaitMs);
                                                }) &&
                        reading->Wait(retired->StopEvent(), kWaitMs) == WAIT_OBJECT_0 + 1;
    const auto started = StartWhenAvailable(retired, 21, BlockUntilReleased(blocked), 4 * kWaitMs);
    const bool entered = started == ToastActivationRequest::Started && Signalled(blocked->entered.get());
    retired->Stop();
    const bool restarted = StartNotificationWorker(current, [delivered](NotificationInbox& inbox) {
        if (inbox.Post(Notice{.source = L"windows", .title = L"reader restarted", .externalId = 21}))
            delivered->Signal();
    });
    Check(reader && entered && restarted && delivered->Wait(current->StopEvent(), kWaitMs) == WAIT_OBJECT_0 + 1 && current->Take().size() == 1,
          "stopping and restarting notification delivery needs no wait for the blocked action");
    SetEvent(blocked->release.get());
    const bool next = CompleteNextActivation(host, current, 22);
    Check(next && blocked->continuationDenied, "a stopped session cannot dispatch or post its old result to the reused host");
    current->Stop();
}

// A centre that records what it reads (badge credits spent) and what a click activates.
struct Centre {
    Notifications notes{GetModuleHandleW(nullptr)};
    std::vector<uint64_t> spent, activated;
    int count = 0;

    Centre()
    {
        Access::Presenting(notes, false);
        notes.onRead = [this](const Notice& n) { spent.insert(spent.end(), n.badgeCredits.begin(), n.badgeCredits.end()); };
        notes.onActivate = [this](const Notice& n) {
            activated.push_back(n.id);
            return true;
        };
        notes.onUnread = [this](int unread) { count = unread; };
    }
    uint64_t Chat(const wchar_t* key, const wchar_t* name, uint64_t credit, const wchar_t* body = L"hello")
    {
        Notice n{.source = L"wechat", .app = L"WeChat", .title = name, .body = body, .pid = 11};
        n.conversationKey = key, n.conversationName = name, n.wechatInstance = 7, n.wechatBadgeCredit = credit;
        notes.Post(std::move(n), true);
        return Access::Inbox(notes).front().id;
    }
    uint64_t Toast(const wchar_t* title, uint32_t external, uint64_t credit, int64_t created, const wchar_t* body = L"body", bool actionable = true)
    {
        Notice n{.source = L"windows", .app = L"Mail", .appId = L"mail", .title = title, .body = body, .externalId = external};
        n.sourceCreated = created;
        n.toastCreated = actionable ? created : 0;
        if (credit)
            n.badgeCredits = {credit};
        notes.Post(std::move(n));
        return Access::Inbox(notes).front().id;
    }
    const Notice* Find(uint64_t id) const
    {
        for (const Notice& n : Access::Inbox(notes))
            if (n.id == id)
                return &n;
        return nullptr;
    }
};

void CardText()
{
    Notice n{.app = L"WeChat", .title = L"the secret is 1234"};
    Check(notification::CompactLabel(n, true) == L"WeChat", "a title is never shown as a sender on the one-line card");
    n.conversationName = L"Zhang\nSan";
    Check(notification::CompactLabel(n, true) == L"WeChat \u00B7 Zhang San", "a source-named conversation follows the app on one line");
    Check(notification::CompactLabel(n, false) == L"WeChat", "a presentation shows the app name only");
    n.title = L"Zhang";
    Check(notification::CardHeading(n, true) == L"Zhang" && notification::CardHeading(n, false) == L"WeChat \u00B7 Zhang",
          "a detailed card without its icon still names the app");

    const Notice fallback = BuildMessengerCardNotice(Messenger::WeChat, 11, {});
    bool named = true;
    for (const bool icon : {true, false}) {
        const auto lines = notification::DetailLines(fallback, icon);
        named &= !fallback.app.empty() && lines.heading == fallback.app && lines.message == fallback.title;
    }
    Check(named, "a textless fallback names the app first and says what happened under it");
    Check(notification::CompactLabel(fallback, true) == fallback.app, "a one-line fallback shows the app name only");
    const Notice bare{.app = L"Backup", .title = L"Done"};
    Check(notification::DetailLines(bare, true).heading == L"Done" && notification::DetailLines(bare, true).message.empty() &&
              notification::DetailLines(bare, false).heading == L"Backup \u00B7 Done" && notification::DetailLines(bare, false).message.empty(),
          "another notice without a message keeps its heading alone");
    const Notice full{.app = L"WeChat", .title = L"Zhang", .body = L"hello"};
    Check(notification::DetailLines(full, true).heading == L"Zhang" && notification::DetailLines(full, true).message == L"hello",
          "a notice with a message keeps its title over it");

    Centre c;
    auto size = Access::Card(c.notes);
    Check(size.width == 320 && size.height == 88, "a detailed card is 320 x 88 DIP");
    c.notes.SetOptions(6, true, L"bell");
    size = Access::Card(c.notes);
    Check(size.width == 280 && size.height == 56, "details off gives the 280 x 56 card");
    c.notes.SetOptions(6, false, L"bell");
    Access::Presenting(c.notes, true);
    size = Access::Card(c.notes);
    Check(size.width == 280 && size.height == 56, "a presentation gives the one-line card with details on");

    Centre live;
    Access::Card(live.notes);
    Access::Presenting(live.notes, true);
    Access::PrivacyTick(live.notes);
    Check(Access::Compact(live.notes), "a presentation that starts under resting cards switches them on the next tick");
    Access::Presenting(live.notes, false);
    Access::PrivacyTick(live.notes);
    Check(!Access::Compact(live.notes), "and back when it ends");
}

// Two chats accounted for by a badge and two other notices: the centre lists the two others.
void BadgeFilteredCentre()
{
    Centre c;
    const uint64_t a = c.Chat(L"a", L"A", 501), b = c.Chat(L"b", L"B", 502);
    const uint64_t mail = c.Toast(L"one", 1, 41, 100), other = c.Toast(L"two", 2, 42, 200);
    const NoticeBadgeCoverage visible{.wechat = {501, 502}};
    c.notes.SetVisibleNoticeBadges(visible);
    Check(Access::Listed(c.notes) == std::vector<uint64_t>{other, mail} && c.notes.Unread() == 2 && c.count == 2 && Access::Inbox(c.notes).size() == 4 &&
              c.spent.empty(),
          "cards a visible badge accounts for leave the list and the count, not the inbox");
    c.notes.SetVisibleNoticeBadges({});
    Check(Access::Listed(c.notes).size() == 4 && c.notes.Unread() == 4 && Access::Popup(c.notes).empty() && !c.notes.CenterVisible(),
          "they come back with the badge gone, without popping up again");

    c.notes.SetVisibleNoticeBadges(visible);
    Access::Click(c.notes, Access::Mode::Center, L"card:" + std::to_wstring(a));
    Access::Click(c.notes, Access::Mode::Center, L"close:" + std::to_wstring(b));
    Check(c.activated.empty() && c.Find(a) && c.Find(b) && c.spent.empty(), "a stale hit on a card that left the list does nothing");
    c.notes.MarkMessengerRead(Messenger::WeChat, 11);
    Check(c.Find(a)->unread && c.Find(b)->unread && c.spent.empty(), "opening the app alone does not read the hidden cards");
    Access::Open(c.notes);
    Check(c.spent == std::vector<uint64_t>{42, 41} && c.Find(a)->unread && c.Find(b)->unread && c.Find(a)->coverage.front().wechatBadgeCredit == 501 &&
              !c.Find(mail)->unread && c.notes.Unread() == 0,
          "opening the centre reads only what it lists");
    c.notes.Clear();
    Check(Access::Inbox(c.notes).size() == 2 && c.Find(a) && c.Find(b) && !c.Find(other), "clear all keeps the cards it does not list");
    c.notes.SetVisibleNoticeBadges({});
    Check(Access::Listed(c.notes) == std::vector<uint64_t>{b, a} && c.notes.Unread() == 2, "the kept cards are still unread when their badge goes");

    Notice read{.source = L"wechat", .title = L"A", .unread = false, .pid = 11};
    read.conversationKey = L"a", read.conversationName = L"A", read.wechatInstance = 7;
    c.notes.SetVisibleNoticeBadges(visible);
    c.notes.Post(read, true);
    c.notes.SetVisibleNoticeBadges({});
    Check(Access::Listed(c.notes) == std::vector<uint64_t>{b}, "a source that reports a hidden chat read removes it for good");
}

void ClicksFollowTheirCard()
{
    Centre c;
    const uint64_t a = c.Toast(L"one", 1, 41, 100), b = c.Toast(L"two", 2, 42, 200);
    const std::wstring first = L"card:" + std::to_wstring(a);
    const uint64_t late = c.Toast(L"three", 3, 43, 300);
    Access::Click(c.notes, Access::Mode::Center, first);
    Check(c.activated == std::vector<uint64_t>{a} && !c.Find(a) && c.Find(b) && c.Find(late), "a click reaches its own card after others arrived");
    Access::Click(c.notes, Access::Mode::Center, L"close:" + std::to_wstring(late));
    Check(!c.Find(late) && c.Find(b) && c.spent == std::vector<uint64_t>{41, 43}, "closing takes exactly that card and its credit");

    const uint64_t hidden = c.Chat(L"a", L"A", 501), sibling = c.Chat(L"b", L"B", 502);
    c.notes.SetVisibleNoticeBadges({.wechat = {501, 502}});
    Access::Popup(c.notes) = {sibling, hidden};
    Access::SetFront(c.notes, sibling);
    Access::Click(c.notes, Access::Mode::Popup, L"stack");
    Check(c.activated.back() == sibling && c.Find(hidden) && c.Find(hidden)->unread,
          "a popup stack whose front card the centre cannot list opens that card and reads no other");

    const uint64_t front = c.Chat(L"c", L"C", 503), next = c.Chat(L"d", L"D", 504);
    c.notes.SetVisibleNoticeBadges({.wechat = {501, 503, 504}});
    Access::Popup(c.notes) = {front, next};
    c.activated.clear();
    Access::Stack(c.notes, front, WM_LBUTTONDOWN);
    Access::Stack(c.notes, next, WM_LBUTTONUP);
    Check(c.activated.empty() && c.Find(front) && c.Find(next), "a stack whose front card changed under the press activates nothing");
    Access::Stack(c.notes, next, WM_LBUTTONDOWN);
    Access::Stack(c.notes, next, WM_LBUTTONUP);
    Check(c.activated == std::vector<uint64_t>{next} && c.Find(front), "an unchanged stack press activates its front card");
    Access::Popup(c.notes) = {front};
    Access::Click(c.notes, Access::Mode::Popup, L"clear");

    Access::Popup(c.notes) = {hidden};
    Access::Click(c.notes, Access::Mode::Popup, L"clear");
    Check(!c.Find(hidden) && !c.Find(b) && Access::Inbox(c.notes).empty(), "a popup's clear all takes its cards and the listed ones");
}

void MergeAndWithdraw()
{
    Centre c;
    const uint64_t first = c.Chat(L"a", L"Zhang", 501), again = c.Chat(L"a", L"Zhang", 502, L"again");
    Check(first == again && c.Find(first)->count == 2 && c.Find(first)->coverage.size() == 2 && c.Find(first)->conversationName == L"Zhang",
          "one conversation's burst keeps a proof per message and its name");
    c.notes.SetVisibleNoticeBadges({.wechat = {501}});
    Check(Access::Listed(c.notes).size() == 1, "a merged card stays while any member lacks a visible badge");
    c.notes.SetVisibleNoticeBadges({.wechat = {501, 502}});
    Check(Access::Listed(c.notes).empty(), "and leaves once every member has one");
    const uint64_t namesake = c.Chat(L"b", L"Zhang", 503);
    Check(namesake != first && Access::Listed(c.notes) == std::vector<uint64_t>{namesake}, "a namesake conversation is a separate card");

    Centre w;
    const uint64_t card = w.Toast(L"thread", 1, 41, 100, L"first", false);
    const uint64_t merged = w.Toast(L"thread", 2, 42, 200, L"second", false);
    Check(card == merged && w.Find(card)->coverage.size() == 2, "same-title Windows notices share one card");
    w.Toast(L"thread", 2, 43, 200, L"edited", false);
    Check(w.Find(card)->count == 2 && w.spent == std::vector<uint64_t>{43}, "an update keeps the member's credit and consumes the second one");
    w.spent.clear();
    Notice gone{.source = L"windows", .appId = L"mail", .externalId = 2, .unread = false};
    gone.sourceCreated = 200;
    w.notes.Post(gone);
    Check(w.Find(card) && w.Find(card)->count == 1 && w.Find(card)->body == L"first" && w.spent == std::vector<uint64_t>{42},
          "withdrawing one member spends only its credit and shows the one left");
    const uint64_t reused = w.Toast(L"reused", 1, 44, 900);
    Check(reused != card && w.Find(card), "a reused Windows id with a new creation time is a new card");
}

// Lets the popup's own timers and glass callbacks run; true once `done` holds.
bool Pump(DWORD ms, const std::function<bool()>& done = [] { return false; })
{
    const ULONGLONG until = GetTickCount64() + ms;
    for (;;) {
        MSG msg;
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
        if (done())
            return true;
        const ULONGLONG now = GetTickCount64();
        if (now >= until)
            return false;
        MsgWaitForMultipleObjects(0, nullptr, FALSE, DWORD(std::min<ULONGLONG>(until - now, 50)), QS_ALLINPUT);
    }
}

// A preview that resends unchanged options must not restart a card's clock, and a stack expanded
// beside the second tray stays until the list shows.
void PopupLifetime(Centre& c, std::optional<notification::TrayAnchor>& tray, RECT work)
{
    const auto arrive = [&c](const wchar_t* title) { c.notes.Post(Notice{.source = L"atrium", .app = L"Atrium", .title = title, .body = L"body"}); };
    const auto gone = [&c] { return !Access::PopupShown(c.notes); };
    const auto fresh = [&] {
        if (c.notes.CenterVisible())
            c.notes.ToggleCenter();
        c.notes.Clear();
        Pump(400);
    };
    const LONG mid = (work.left + work.right) / 2;
    const notification::TrayAnchor anchor{{mid - 80, work.top + 40, mid + 80, work.top + 88}, false};
    tray = anchor;
    c.notes.SetOptions(3, false, L"bell");

    fresh();
    arrive(L"clock");
    Pump(2000);
    c.notes.SetOptions(3, false, L"bell");
    Check(Pump(1800, gone), "unchanged options leave a popup its remaining time");

    fresh();
    c.notes.SetOptions(30, false, L"bell");
    arrive(L"retimed");
    c.notes.SetOptions(3, false, L"bell");
    Check(Pump(4500, gone), "a changed timeout applies to the popup on screen");

    for (const bool beside : {true, false}) {
        fresh();
        tray = beside ? std::optional(anchor) : std::nullopt;
        c.notes.TrayChanged();
        arrive(L"one");
        arrive(L"two");
        Access::Click(c.notes, Access::Mode::Popup, L"stack");
        const bool waiting = !gone();
        c.notes.SetOptions(30, false, L"bell");
        c.notes.PanelsChanged();
        c.notes.TrayChanged();
        Check(c.notes.CenterVisible() && waiting && !gone(),
              beside ? "a stack expanded beside the tray stays until the list is ready" : "an expanded stack stays until the list is ready");
        Check(Pump(3000, gone) && c.notes.CenterVisible(), "the ready list takes the popup over");
    }

    fresh();
    arrive(L"one");
    arrive(L"two");
    Access::Click(c.notes, Access::Mode::Popup, L"stack");
    c.notes.ToggleCenter();
    Check(Pump(2000, gone) && !c.notes.CenterVisible(), "closing the list before it is ready takes the popup with it");
}

// The popup follows the second tray. The windows live on a desktop of their own, so nothing shows.
void BesideTheSecondTray()
{
    const HDESK desktop = CreateDesktopW(L"AtriumNoticeTest", nullptr, nullptr, 0, GENERIC_ALL, nullptr);
    if (!desktop) {
        Check(false, "create a private desktop for the popup");
        return;
    }
    std::thread([desktop] {
        if (!SetThreadDesktop(desktop)) {
            Check(false, "move the popup's thread to the private desktop");
            return;
        }
        winrt::init_apartment(winrt::apartment_type::single_threaded);
        {
            Centre c;
            MONITORINFO mi{sizeof(mi)};
            GetMonitorInfoW(MonitorFromPoint(POINT{}, MONITOR_DEFAULTTOPRIMARY), &mi);
            const RECT work = mi.rcWork;
            std::optional<notification::TrayAnchor> tray;
            c.notes.barRect = [work] { return RECT{work.left, work.bottom, work.right, work.bottom + 48}; };
            c.notes.besideTray = [&] { return tray; };
            const auto apart = [](const RECT& a, const RECT& b) {
                RECT hit{};
                return !IntersectRect(&hit, &a, &b);
            };

            const auto arrive = [&c](const wchar_t* title) { c.notes.Post(Notice{.source = L"atrium", .app = L"Atrium", .title = title, .body = L"body"}); };
            arrive(L"usual");
            if (!Access::PopupShown(c.notes)) {
                std::printf("skipped: no popup is accepted here (a full screen app or quiet hours)\n");
                return;
            }
            const RECT usual = Access::PopupRect(c.notes);
            Check(!Access::Beside(c.notes), "without the second tray the popup keeps its usual place");

            const LONG mid = (work.left + work.right) / 2;
            tray = notification::TrayAnchor{{mid - 80, work.top + 40, mid + 80, work.top + 88}, false};
            c.notes.TrayChanged();
            RECT at = Access::PopupRect(c.notes);
            Check(Access::Beside(c.notes) && at.top >= tray->tray.bottom && apart(at, tray->tray), "a second tray that appears takes the shown popup under it");
            Check(Access::Popup(c.notes).size() == 1 && Access::Inbox(c.notes).size() == 1, "moving the popup adds no card");

            tray = notification::TrayAnchor{{work.right - 60, work.top + 200, work.right - 12, work.top + 360}, true};
            c.notes.TrayChanged();
            at = Access::PopupRect(c.notes);
            Check(at.right <= tray->tray.left && apart(at, tray->tray), "a moved and turned tray takes the popup beside it");

            arrive(L"next");
            const RECT next = Access::PopupRect(c.notes);
            Check(EqualRect(&next, &at) && Access::Popup(c.notes).size() == 2, "a new card arrives beside the tray, once");

            tray.reset();
            c.notes.TrayChanged();
            at = Access::PopupRect(c.notes);
            Check(!Access::Beside(c.notes) && EqualRect(&at, &usual), "a hidden tray gives the popup back to its usual place");

            c.notes.SetOptions(6, false, L"topLeft");
            tray = notification::TrayAnchor{{work.left + 8, work.bottom - 56, work.left + 172, work.bottom - 8}, false};
            arrive(L"column");
            at = Access::PopupRect(c.notes);
            Check(Access::Beside(c.notes) && at.bottom <= tray->tray.top && at.top <= work.top + 40,
                  "a corner column stands beside the tray too, whatever corner was chosen");
            PopupLifetime(c, tray, work);
        }
        winrt::uninit_apartment();
    }).join();
    CloseDesktop(desktop);
}

} // namespace

int main()
{
    ShutdownLog(); // failure scenarios must never create or append to the installed app log
    winrt::init_apartment();
    Recovery();
    UserDndPersistence();
    SourcePolicy();
    CardText();
    BadgeFilteredCentre();
    ClicksFollowTheirCard();
    MergeAndWithdraw();
    BesideTheSecondTray();
    const HWND host = CreateWindowExW(0, L"STATIC", L"", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, nullptr, nullptr);
    if (host) {
        Worker(host);
        MissingCompletion(host);
        ActivationTimeout(host);
        ActivationDoesNotHoldReaderSlot(host);
        DestroyWindow(host);
    } else {
        Check(false, "create a private message-only test window");
    }
    winrt::uninit_apartment();
    return failures == 0 ? 0 : 1;
}
