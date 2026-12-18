// Restore the taskbar and any legacy notification changes Atrium owns in system.json.
#pragma once

#include <windows.h>

#include <array>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <functional>
#include <map>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <thread>

namespace atrium {

// The shell's Do Not Disturb profiles Atrium uses.
inline constexpr wchar_t kQuietProfile[] = L"Microsoft.QuietHoursProfile.AlarmsOnly";
inline constexpr wchar_t kQuietProfileOff[] = L"Microsoft.QuietHoursProfile.Unrestricted";

// Windows 11 22H2 replaced Focus Assist with Do Not Disturb. Its selectable
// on-profile is PriorityOnly. Writing the legacy AlarmsOnly can crash WPN (#464).
inline constexpr wchar_t kPriorityProfile[] = L"Microsoft.QuietHoursProfile.PriorityOnly";
inline const wchar_t* QuietTarget(DWORD build) { return build >= 22621 ? kPriorityProfile : kQuietProfile; }
const wchar_t* QuietProfileOn();
std::wstring QuietProfile();
bool SetQuietProfile(const wchar_t* profile);

inline bool QuietProfileChangedByUser(std::wstring_view current, std::wstring_view target, bool ours)
{
    return !current.empty() && current != target && (ours || current != kQuietProfile);
}

// Reads QuietProfile() on a worker thread that owns an MTA COM apartment so
// periodic enforcement on the UI thread never blocks on out-of-proc COM.
class QuietProfilePoller {
public:
    using QueryFn = std::function<std::wstring()>;

    explicit QuietProfilePoller(QueryFn query = QuietProfile, bool initCom = true);
    ~QuietProfilePoller();
    QuietProfilePoller(const QuietProfilePoller&) = delete;
    QuietProfilePoller& operator=(const QuietProfilePoller&) = delete;

    void Request();
    std::optional<std::wstring> TakeLatest();
    void Invalidate();
    void Stop();

private:
    void Run();

    QueryFn query_;
    bool initCom_ = true;
    std::mutex mutex_;
    std::condition_variable cv_;
    bool stop_ = false;
    bool pending_ = false;
    bool inFlight_ = false;
    uint64_t generation_ = 0;
    std::optional<std::wstring> latest_;
    std::thread thread_;
};

struct ChromeRecord {
    bool taskbarHidden = false;
    bool autoHide = false;
    bool quiet = false;
    std::wstring quietRestore;
    bool autoPlayBanner = false;
    bool quietPriority = false; // absent in older recovery records: those wrote AlarmsOnly

    bool Empty() const { return !taskbarHidden && !autoHide && !quiet && !autoPlayBanner; }
    bool operator==(const ChromeRecord&) const = default;
};

struct TaskbarChromeState {
    bool hidden = false;
    bool autoHideOurs = false;
};

struct TaskbarChromeOps {
    std::function<std::optional<bool>()> queryAutoHide;
    std::function<bool(bool)> setAutoHide;
    std::function<bool()> hasShellTaskbar;
    std::function<void()> hideTaskbars;
    std::function<void()> showTaskbars;
    std::function<void()> watch;
    std::function<void()> stopWatch;
    std::function<void()> scheduleRefit;
    std::function<void(bool)> setHidden;
    std::function<bool(const ChromeRecord&)> saveRecord;
};

struct NotificationRecoveryOps {
    std::function<std::wstring()> quietProfile;
    std::function<bool(const wchar_t*)> restoreQuietProfile;
    std::function<bool()> restoreAutoPlayBanner;
};

struct UndoLeftoverOps {
    std::function<void()> showTaskbars;
    std::function<bool(bool)> setAutoHide;
    NotificationRecoveryOps notifications;
    bool restoreNotifications = true;
    std::function<bool(const ChromeRecord&)> saveRecord;
};

[[nodiscard]] bool SaveChromeRecord(const std::wstring& path, const ChromeRecord& record);
void ApplyTaskbarHidden(bool hidden, TaskbarChromeState& state, const ChromeRecord& bannerRecord, const TaskbarChromeOps& ops);
void RestoreNotificationChrome(ChromeRecord& record, const NotificationRecoveryOps& ops, bool restoreQuiet = true);
struct QuietChoiceResult {
    bool confirmed = false;
    std::optional<bool> active;
};
// When a legacy record remains, retireRecovery must durably clear it before a choice that the guard could undo.
QuietChoiceResult SelectQuietProfile(bool on, const NotificationRecoveryOps& ops, const std::function<bool()>& retireRecovery = {},
                                     const wchar_t* target = kQuietProfile, const wchar_t* recoveryTarget = kQuietProfile);
bool ApplyUndoLeftover(const std::wstring& statePath, const UndoLeftoverOps& ops, ChromeRecord* remainingOut = nullptr);

class SystemChrome;

struct ShellEnforcePolicy {
    static constexpr ULONGLONG kSettleMs = 3000;
    static constexpr ULONGLONG kReapplyWindowMs = 15000;

    static constexpr ULONGLONG DelayMs(int failures)
    {
        if (failures <= 1)
            return 6000;
        if (failures == 2)
            return 12000;
        if (failures == 3)
            return 30000;
        return 60000;
    }

    void OnShellRestart(ULONGLONG now, uintptr_t shellHwnd)
    {
        lastShellHwnd = shellHwnd;
        settledAt = now + kSettleMs;
    }

    bool InSettlePeriod(ULONGLONG now, uintptr_t shellHwnd)
    {
        if (shellHwnd == 0) {
            lastShellHwnd = 0;
            return true;
        }
        if (shellHwnd != lastShellHwnd) {
            lastShellHwnd = shellHwnd;
            settledAt = now + kSettleMs;
            return true;
        }
        return now < settledAt;
    }

    bool CanEnforce(ULONGLONG now, uintptr_t shellHwnd) { return !InSettlePeriod(now, shellHwnd) && now >= retryAt; }

    void RecordAutoHideObserved(bool autoHideOn, ULONGLONG now)
    {
        if (autoHideOn && (lastApplyAt == 0 || (now >= lastApplyAt && now - lastApplyAt > kReapplyWindowMs))) {
            failures = 0;
            retryAt = 0;
            lastApplyAt = 0;
        }
    }

    ULONGLONG RecordAutoHideApply(bool verified, ULONGLONG now)
    {
        const bool repeatedSoon = lastApplyAt != 0 && now >= lastApplyAt && now - lastApplyAt <= kReapplyWindowMs;
        lastApplyAt = now;
        if (verified && !repeatedSoon) {
            failures = 0;
            retryAt = 0;
            return 0;
        }
        failures = (std::min)(failures + 1, 10);
        const ULONGLONG delay = DelayMs(failures);
        retryAt = now + delay;
        return delay;
    }

    void Reset()
    {
        lastShellHwnd = 0;
        settledAt = 0;
        retryAt = 0;
        lastApplyAt = 0;
        failures = 0;
    }

    uintptr_t lastShellHwnd = 0;
    ULONGLONG settledAt = 0;
    ULONGLONG retryAt = 0;
    ULONGLONG lastApplyAt = 0;
    int failures = 0;
};

// Rate-limits repeated taskbar re-hides (e.g. StartAllBack re-showing Shell_TrayWnd).
struct TaskbarReshowGuard {
    static constexpr ULONGLONG kWindowMs = 2000;
    static constexpr ULONGLONG kBackoffMs = 5000;
    static constexpr size_t kThreshold = 8;

    bool ShouldBackOff(ULONGLONG now) const { return backedOff_ && now < backoffUntil_; }

    bool Record(ULONGLONG now)
    {
        if (ShouldBackOff(now))
            return false;
        if (backedOff_)
            Reset();
        while (count_ > 0 && now - stamps_[head_] > kWindowMs) {
            head_ = (head_ + 1) % kThreshold;
            --count_;
        }
        stamps_[(head_ + count_) % kThreshold] = now;
        if (count_ < kThreshold)
            ++count_;
        else
            head_ = (head_ + 1) % kThreshold;
        if (count_ >= kThreshold) {
            backedOff_ = true;
            backoffUntil_ = now + kBackoffMs;
            return true;
        }
        return false;
    }

    void Reset()
    {
        stamps_.fill(0);
        head_ = 0;
        count_ = 0;
        backedOff_ = false;
        backoffUntil_ = 0;
    }

private:
    std::array<ULONGLONG, kThreshold> stamps_{};
    size_t head_ = 0;
    size_t count_ = 0;
    bool backedOff_ = false;
    ULONGLONG backoffUntil_ = 0;
};

class SystemChrome {
public:
    SystemChrome();
    ~SystemChrome(); // puts everything back
    SystemChrome(const SystemChrome&) = delete;
    SystemChrome& operator=(const SystemChrome&) = delete;

    void SetTaskbarHidden(bool hidden);
    // How the taskbars are hidden: false hides their windows, true leaves them visible with an
    // empty window region (invisible and click-through). Takes effect at once while hidden.
    void SetTaskbarClear(bool clear);
    std::optional<bool> SetUserQuietProfile(bool on); // control-center worker; reports the observed state
    // Hides the taskbars again if Explorer has shown them (a restart of
    // Explorer, a display change).
    void Enforce();
    void OnShellRestart();
    // Irreversible for this instance: disable every hide entry point, then
    // restore Windows before joining workers or waiting for the renderer.
    void RestoreForExit();
    // From a crash handler: stops hiding, restores our auto-hide change and
    // shows the taskbars (no allocation, no COM).
    static void EmergencyRestore();
    // What a run that did not end cleanly left changed (system.json), put back; false if nothing
    // was. COM must be initialised (Do Not Disturb).
    static bool UndoLeftover(ChromeRecord* remainingOut = nullptr);
    // The taskbars shown, nothing else changed (Atrium is not responding).
    static void ShowTaskbarsNow();
    // Around one real mouse click on a tray icon the taskbars must be visible;
    // the shell's own show-hook must not hide them again in between. Reveal
    // shows them (no-op flags otherwise), Conceal hides them back only when
    // Atrium had hidden them.
    static bool RevealForClick(); // false once exit restoration has started
    static void ConcealAfterClick();

private:
    static void HideTaskbars();
    void EnforceAutoHide(ULONGLONG tickNow);
    void ResyncStuckWorkArea();
    void ScheduleRefit();
    void StopRefit(bool stop);
    void RefitWorker();
    void Watch();
    void StopWatching();
    ChromeRecord CurrentRecord() const;
    [[nodiscard]] bool SaveRecord(const ChromeRecord& record) const;
    static void CALLBACK OnShow(HWINEVENTHOOK, DWORD, HWND, LONG, LONG, DWORD, DWORD);

    std::atomic_bool autoHideOurs_ = false; // Atrium switched the taskbar to auto-hide
    // Serializes shared record updates, not the control-center COM call itself.
    std::mutex notificationMutex_;
    bool quietWritePending_ = false;
    bool quietPriority_ = false;
    bool quietOurs_ = false; // recovery obligation left by an older version
    std::wstring quietBefore_;
    bool autoPlayBannerOurs_ = false;
    bool RetireQuietRecovery(); // notificationMutex_ is held
    QuietProfilePoller quietPoller_;
    bool exiting_ = false;
    TaskbarReshowGuard reshowGuard_;
    ShellEnforcePolicy enforcePolicy_;
    HWINEVENTHOOK hook_ = nullptr, locationHook_ = nullptr;
    DWORD hookedPid_ = 0;
    std::map<HWND, RECT> resyncedWork_;
    std::mutex refitMutex_;
    std::condition_variable refitCv_;
    bool refitStop_ = false;
    bool refitPending_ = false;
    std::chrono::steady_clock::time_point refitAt_;
    std::thread refitThread_;
};

} // namespace atrium
