// Restore taskbar changes Atrium owns in system.json.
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
#include <thread>

namespace atrium {

struct ChromeRecord {
    bool taskbarHidden = false;
    bool autoHide = false;

    bool Empty() const { return !taskbarHidden && !autoHide; }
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

struct UndoLeftoverOps {
    std::function<void()> showTaskbars;
    std::function<bool(bool)> setAutoHide;
    std::function<bool(const ChromeRecord&)> saveRecord;
};

[[nodiscard]] bool SaveChromeRecord(const std::wstring& path, const ChromeRecord& record);
void ApplyTaskbarHidden(bool hidden, TaskbarChromeState& state, const TaskbarChromeOps& ops);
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
    static constexpr ULONGLONG kCoalesceMs = 40;
    static constexpr size_t kThreshold = 8;

    bool ShouldBackOff(ULONGLONG now) const { return backedOff_ && now < backoffUntil_; }

    bool Record(ULONGLONG now)
    {
        if (ShouldBackOff(now))
            return false;
        if (backedOff_)
            Reset();
        if (count_ > 0 && now >= lastRecorded_ && now - lastRecorded_ < kCoalesceMs)
            return false;
        while (count_ > 0 && now - stamps_[head_] > kWindowMs) {
            head_ = (head_ + 1) % kThreshold;
            --count_;
        }
        lastRecorded_ = now;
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
        lastRecorded_ = 0;
        backedOff_ = false;
        backoffUntil_ = 0;
    }

private:
    std::array<ULONGLONG, kThreshold> stamps_{};
    size_t head_ = 0;
    size_t count_ = 0;
    ULONGLONG lastRecorded_ = 0;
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
    // Recover taskbar changes from system.json; false if no record was found.
    // COM must be initialized for Windows.Data.Json.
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
    [[nodiscard]] bool SaveRecord(const ChromeRecord& record) const;
    static void CALLBACK OnShow(HWINEVENTHOOK, DWORD, HWND, LONG, LONG, DWORD, DWORD);

    std::atomic_bool autoHideOurs_ = false; // Atrium switched the taskbar to auto-hide
    // Serializes taskbar state and recovery record updates.
    std::mutex chromeMutex_;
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
