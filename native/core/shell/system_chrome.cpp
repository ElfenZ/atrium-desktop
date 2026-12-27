#include "shell/system_chrome.h"
#include "shell/taskbar_visibility.h"

#include "bar_edge.h"
#include "log.h"
#include "shell/shell_taskbar.h"
#include "settings.h"

#include <dwmapi.h>
#include <shellapi.h>

#include <winrt/Windows.Data.Json.h>
#include <winrt/Windows.Foundation.Collections.h>

#include <algorithm>
#include <chrono>
#include <optional>
#include <thread>
#include <vector>

namespace json = winrt::Windows::Data::Json;

namespace atrium {

namespace {

SystemChrome* g_chrome = nullptr;
TaskbarVisibility g_taskbarVisibility;

std::wstring StatePath()
{
    std::wstring p = SettingsPath();
    return p.substr(0, p.find_last_of(L'\\')) + L"\\system.json";
}

std::vector<HWND> Taskbars()
{
    std::vector<HWND> out;
    if (HWND main = ShellTaskbar())
        out.push_back(main);
    for (HWND w = nullptr; (w = FindWindowExW(nullptr, w, L"Shell_SecondaryTrayWnd", nullptr)) != nullptr;)
        out.push_back(w);
    return out;
}

bool IsTaskbar(HWND w)
{
    wchar_t cls[32] = {};
    GetClassNameW(w, cls, 32);
    return wcscmp(cls, L"Shell_TrayWnd") == 0 || wcscmp(cls, L"Shell_SecondaryTrayWnd") == 0;
}

std::optional<bool> QueryAutoHide()
{
    APPBARDATA abd{sizeof(abd)};
    UINT_PTR state = 0;
    if (!TryAppBarMessage(ABM_GETSTATE, abd, state))
        return std::nullopt;
    return (state & ABS_AUTOHIDE) != 0;
}

bool SetAutoHide(bool on, UINT timeoutMs = 1500, UINT sendFlags = SMTO_ABORTIFHUNG)
{
    APPBARDATA abd{sizeof(abd)};
    abd.hWnd = ShellTaskbar();
    abd.lParam = on ? ABS_AUTOHIDE : ABS_ALWAYSONTOP;
    UINT_PTR unused = 0;
    return TryAppBarMessage(ABM_SETSTATE, abd, unused, timeoutMs, sendFlags, on);
}

// Windows maximized while the taskbar still held its strip of the work area keep that gap when the
// area grows: not every app lays itself out again. Each one is stretched to its work area, its
// invisible borders outside it as Windows places a maximized window. A moment later: the shell
// moves the work area after the call returns.
void RefitMaximized()
{
    EnumWindows(
        [](HWND w, LPARAM) -> BOOL {
            MONITORINFO mi{sizeof(mi)};
            RECT r{}, f{};
            if (!IsWindowVisible(w) || !IsZoomed(w) || !GetMonitorInfoW(MonitorFromWindow(w, MONITOR_DEFAULTTONEAREST), &mi) || !GetWindowRect(w, &r) ||
                FAILED(DwmGetWindowAttribute(w, DWMWA_EXTENDED_FRAME_BOUNDS, &f, sizeof(f))))
                return TRUE;
            const RECT& a = mi.rcWork;
            if (f.left <= a.left + 1 && f.top <= a.top + 1 && f.right >= a.right - 1 && f.bottom >= a.bottom - 1)
                return TRUE;
            Log(L"chrome: a maximized window stopped short of the work area (%ld,%ld,%ld,%ld); fitted", f.left, f.top, f.right, f.bottom);
            SetWindowPos(w, nullptr, r.left + a.left - f.left, r.top + a.top - f.top, (r.right + a.right - f.right) - (r.left + a.left - f.left),
                         (r.bottom + a.bottom - f.bottom) - (r.top + a.top - f.top), SWP_NOZORDER | SWP_NOACTIVATE | SWP_ASYNCWINDOWPOS);
            return TRUE;
        },
        0);
}

bool TaskbarHoldsExactWorkEdge(HWND w, RECT* workOut = nullptr)
{
    RECT tb{};
    MONITORINFO mi{sizeof(mi)};
    const HMONITOR mon = MonitorFromWindow(w, MONITOR_DEFAULTTONULL);
    if (!mon || !GetMonitorInfoW(mon, &mi) || !GetWindowRect(w, &tb))
        return false;
    if (workOut)
        *workOut = mi.rcWork;
    return WorkHoldsTaskbarEdge(tb, mi.rcMonitor, mi.rcWork);
}

std::vector<TaskbarWorkSnapshot> SnapshotTaskbarWork(bool requireDockedEdge)
{
    std::vector<TaskbarWorkSnapshot> out;
    for (HWND w : Taskbars()) {
        RECT tb{};
        MONITORINFO mi{sizeof(mi)};
        const HMONITOR mon = MonitorFromWindow(w, MONITOR_DEFAULTTONULL);
        if (mon && GetMonitorInfoW(mon, &mi) && GetWindowRect(w, &tb))
            if (auto snap = MakeTaskbarSnapshot(mon, tb, mi.rcMonitor, mi.rcWork, requireDockedEdge))
                out.push_back(*snap);
    }
    return out;
}

template<class Done> void WaitTaskbarStep(int attempts, int stepMs, const Done& done)
{
    for (int i = 0; i < attempts && !g_taskbarVisibility.stopping && !done(); ++i)
        std::this_thread::sleep_for(std::chrono::milliseconds(stepMs));
}

void WaitWorkAreaSync(const std::vector<TaskbarWorkSnapshot>& before, bool release)
{
    const HWND shell = ShellTaskbar();
    if (before.empty() || !ShellResponsive(shell, 200))
        return;
    WaitTaskbarStep(24, 15, [&] {
        return (release && !g_taskbarVisibility.ShouldHide()) || !ShellResponsive(shell, 150) || std::ranges::all_of(before, [&](const TaskbarWorkSnapshot& s) {
                   MONITORINFO mi{sizeof(mi)};
                   return !GetMonitorInfoW(s.monitor, &mi) || WorkAreaSnapshotSynced(s, mi.rcWork, release);
               });
    });
}

bool SetAutoHideSynced(bool on, bool wait)
{
    const auto before = wait ? SnapshotTaskbarWork(on) : std::vector<TaskbarWorkSnapshot>{};
    const bool ok = SetAutoHide(on);
    if (ok && wait)
        WaitWorkAreaSync(before, on);
    return ok;
}

void WaitTaskbarsVisible(bool visible)
{
    WaitTaskbarStep(20, 10, [&] {
        return (!visible && !g_taskbarVisibility.ShouldHide()) ||
               std::ranges::none_of(Taskbars(), [&](HWND w) { return (IsWindowVisible(w) != FALSE) != visible && WindowResponsive(w, 150); });
    });
}

} // namespace

bool SaveChromeRecord(const std::wstring& path, const ChromeRecord& record)
{
    if (record.Empty()) {
        if (DeleteFileW(path.c_str()) != 0)
            return true;
        const DWORD err = GetLastError();
        if (err == ERROR_FILE_NOT_FOUND || err == ERROR_PATH_NOT_FOUND)
            return true;
        Log(L"chrome: could not remove %s (%lu)", path.c_str(), err);
        return false;
    }
    json::JsonObject o;
    o.SetNamedValue(L"taskbarHidden", json::JsonValue::CreateBooleanValue(record.taskbarHidden));
    o.SetNamedValue(L"autoHide", json::JsonValue::CreateBooleanValue(record.autoHide));
    if (!WriteTextFile(path, std::wstring(o.Stringify()))) {
        Log(L"chrome: could not write %s (%lu)", path.c_str(), GetLastError());
        return false;
    }
    return true;
}

void ApplyTaskbarHidden(bool hidden, TaskbarChromeState& state, const TaskbarChromeOps& ops)
{
    if (hidden == state.hidden && (hidden || !state.autoHideOurs))
        return;
    if (hidden) {
        const auto autoHide = ops.queryAutoHide();
        const bool needAutoHide = autoHide.has_value() && !*autoHide;
        ChromeRecord intended{.taskbarHidden = true, .autoHide = state.autoHideOurs || needAutoHide};
        if (!ops.saveRecord(intended)) {
            Log(L"chrome: could not save recovery record; system taskbar left visible");
            return;
        }
        state.hidden = true;
        ops.setHidden(true);
        if (needAutoHide) {
            if (ops.setAutoHide(true)) {
                state.autoHideOurs = true;
                ops.scheduleRefit();
            } else {
                intended.autoHide = state.autoHideOurs;
                if (!ops.saveRecord(intended))
                    Log(L"chrome: could not update recovery record after SetAutoHide failed");
            }
        }
        ops.hideTaskbars();
        ops.watch();
    } else {
        state.hidden = false;
        ops.setHidden(false);
        ops.stopWatch();
        ops.showTaskbars();
        if (state.autoHideOurs && (ops.setAutoHide(false) || !ops.hasShellTaskbar()))
            state.autoHideOurs = false;
        if (!ops.saveRecord({.autoHide = state.autoHideOurs}))
            Log(L"chrome: could not update recovery record after restoring taskbar");
    }
    Log(L"chrome: system taskbar %s", hidden ? L"hidden" : L"shown");
}

SystemChrome::SystemChrome()
{
    g_chrome = this;
    g_taskbarVisibility.stopping = false;
    // Recover previous changes, retaining any failed obligations for clean exit or the guard.
    ChromeRecord leftover{};
    UndoLeftover(&leftover);
    autoHideOurs_ = leftover.autoHide;
}

bool ApplyUndoLeftover(const std::wstring& statePath, const UndoLeftoverOps& ops, ChromeRecord* remainingOut)
{
    if (remainingOut)
        *remainingOut = {};
    const std::wstring left = ReadTextFile(statePath);
    if (left.empty())
        return false;
    json::JsonObject o{nullptr};
    if (!json::JsonObject::TryParse(left, o)) {
        // A corrupt record cannot tell us whether the taskbar was hidden.
        ops.showTaskbars();
        if (!ops.saveRecord({}))
            Log(L"chrome: could not remove corrupt recovery record");
        return true;
    }
    auto flag = [&](const wchar_t* key) { return o.HasKey(key) && o.GetNamedValue(key).ValueType() == json::JsonValueType::Boolean && o.GetNamedBoolean(key); };
    // Only taskbar fields can trigger recovery. Other keys are discarded on save.
    const bool autoHide = flag(L"autoHide");
    if (flag(L"taskbarHidden") || autoHide)
        ops.showTaskbars();
    ChromeRecord remaining{};
    if (autoHide && !ops.setAutoHide(false)) {
        remaining.autoHide = true;
        Log(L"chrome: could not restore taskbar auto-hide");
    }
    if (!ops.saveRecord(remaining))
        Log(L"chrome: could not update recovery record after UndoLeftover");
    if (remainingOut)
        *remainingOut = remaining;
    return true;
}

bool SystemChrome::UndoLeftover(ChromeRecord* remainingOut)
{
    const std::wstring path = StatePath();
    UndoLeftoverOps ops{
        .showTaskbars = ShowTaskbars,
        .setAutoHide = [](bool on) { return SetAutoHide(on); },
        .saveRecord = [&path](const ChromeRecord& record) { return SaveChromeRecord(path, record); },
    };
    return ApplyUndoLeftover(path, ops, remainingOut);
}

void SystemChrome::ShowTaskbarsNow() { ShowTaskbars(); }

// Both the event hook and the periodic/settings hide paths honour this lease.
// No mutex is held across cross-thread ShowWindowAsync calls. The state outlives
// SystemChrome, so a worker finishing during shutdown cannot use a freed owner.
bool SystemChrome::RevealForClick()
{
    if (g_taskbarVisibility.stopping)
        return false;
    ++g_taskbarVisibility.reveals;
    ShowTaskbars();
    const HWND shell = ShellTaskbar();
    for (int i = 0; i < 20 && shell && !IsWindowVisible(shell) && !g_taskbarVisibility.stopping; ++i)
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    if (g_taskbarVisibility.stopping) {
        ConcealAfterClick();
        return false;
    }
    return true;
}

void SystemChrome::ConcealAfterClick()
{
    if (--g_taskbarVisibility.reveals == 0)
        HideTaskbars();
}

SystemChrome::~SystemChrome()
{
    RestoreForExit();
    g_chrome = nullptr;
}

void SystemChrome::RestoreForExit()
{
    {
        std::lock_guard lock(chromeMutex_);
        if (exiting_)
            return;
        exiting_ = true;
    }
    g_taskbarVisibility.stopping = true;
    SetTaskbarHidden(false);
    StopRefit(true);
}

void SystemChrome::SetTaskbarHidden(bool hidden)
{
    std::lock_guard lock(chromeMutex_);
    if (hidden && exiting_)
        return;
    if (!hidden)
        resyncedWork_.clear(), enforcePolicy_.Reset();
    if (!hidden || !g_taskbarVisibility.hidden.load())
        reshowGuard_.Reset();
    TaskbarChromeState state{g_taskbarVisibility.hidden.load(), autoHideOurs_.load()};
    TaskbarChromeOps ops{
        .queryAutoHide = QueryAutoHide,
        .setAutoHide = [this](bool on) { return SetAutoHideSynced(on, on || !exiting_); },
        .hasShellTaskbar = [] { return ShellTaskbar() != nullptr; },
        .hideTaskbars = [this] { HideTaskbars(), ResyncStuckWorkArea(); },
        .showTaskbars = [this] { ShowTaskbars(), (!exiting_ ? WaitTaskbarsVisible(true) : void()); },
        .watch = [this] { Watch(); },
        .stopWatch =
            [this] {
                StopRefit(false);
                StopWatching();
            },
        .scheduleRefit = [this] { ScheduleRefit(); },
        .setHidden = [](bool on) { g_taskbarVisibility.hidden = on; },
        .saveRecord = [this](const ChromeRecord& record) { return SaveRecord(record); },
    };
    ApplyTaskbarHidden(hidden, state, ops);
    autoHideOurs_ = state.autoHideOurs;
}

void SystemChrome::SetTaskbarClear(bool clear)
{
    if (g_taskbarVisibility.clear.exchange(clear) != clear && g_taskbarVisibility.ShouldHide()) {
        Watch();
        Log(L"chrome: taskbar hidden by %s", clear ? L"an empty region" : L"hiding its window");
        ShowTaskbars();
        HideTaskbars();
    }
}

void SystemChrome::OnShellRestart()
{
    if (exiting_)
        return;
    resyncedWork_.clear();
    enforcePolicy_.OnShellRestart(GetTickCount64(), reinterpret_cast<uintptr_t>(ShellTaskbar()));
    if (g_taskbarVisibility.hidden.load())
        Watch();
}

void SystemChrome::EnforceAutoHide(const ULONGLONG tickNow)
{
    std::lock_guard lock(chromeMutex_);
    // Hidden but not auto-hide, the taskbar keeps its strip of the work area and maximized
    // windows stop its height short of the bottom. Auto-hide can be lost after it was set:
    // set before Explorer's taskbar was ready at sign-in, Explorer restarted, another program.
    const auto autoHide = QueryAutoHide();
    if (!autoHide.has_value())
        return;
    enforcePolicy_.RecordAutoHideObserved(*autoHide, tickNow);
    if (*autoHide)
        return;
    ChromeRecord intended{.taskbarHidden = g_taskbarVisibility.hidden.load(), .autoHide = true};
    if (!SaveRecord(intended)) {
        Log(L"chrome: could not save recovery record; taskbar auto-hide not re-applied");
        return;
    }
    const bool applied = SetAutoHideSynced(true, true);
    const auto verified = applied ? QueryAutoHide() : std::optional<bool>{false};
    const bool ok = applied && verified.value_or(false);
    const ULONGLONG backoffMs = enforcePolicy_.RecordAutoHideApply(ok, tickNow);
    if (!applied) {
        intended.autoHide = autoHideOurs_.load();
        if (!SaveRecord(intended))
            Log(L"chrome: could not update recovery record after SetAutoHide failed");
        if (enforcePolicy_.failures <= 2)
            Log(L"chrome: SetAutoHide failed during enforce; backing off %llu ms", backoffMs);
        return;
    }
    autoHideOurs_ = true;
    if (backoffMs == 0)
        Log(L"chrome: the taskbar was no longer auto-hide; set again");
    else if (enforcePolicy_.failures <= 2)
        Log(L"chrome: taskbar auto-hide did not stick; backing off %llu ms", backoffMs);
    ScheduleRefit();
}

void SystemChrome::Enforce()
{
    if (exiting_)
        return;
    const ULONGLONG tickNow = GetTickCount64();
    const HWND shell = ShellTaskbar();
    if (g_taskbarVisibility.ShouldHide() && !reshowGuard_.ShouldBackOff(tickNow) && enforcePolicy_.CanEnforce(tickNow, reinterpret_cast<uintptr_t>(shell))) {
        EnforceAutoHide(tickNow);
        HideTaskbars();
        ResyncStuckWorkArea();
        Watch(); // Explorer may have been restarted
    }
}

void SystemChrome::EmergencyRestore()
{
    g_taskbarVisibility.stopping = true;
    if (!g_chrome || !g_taskbarVisibility.hidden.exchange(false))
        return;
    // Stop OnShow/Enforce hiding Explorer again before making it visible.
    // The exception can be on a worker, so these flags are atomic. Do not
    // log or save here; system.json is available for taskbar recovery.
    ShowTaskbars();
    if (g_chrome->autoHideOurs_.exchange(false))
        SetAutoHide(false, 250, SMTO_ABORTIFHUNG | SMTO_BLOCK);
}

void SystemChrome::HideTaskbars()
{
    if (!g_taskbarVisibility.ShouldHide())
        return;
    WaitTaskbarStep(16, 15, [] {
        return !g_taskbarVisibility.ShouldHide() ||
               std::ranges::none_of(Taskbars(), [](HWND w) { return IsWindowVisible(w) && WindowResponsive(w, 150) && TaskbarHoldsExactWorkEdge(w); });
    });
    for (HWND w : Taskbars())
        if (g_taskbarVisibility.ShouldHide() && g_taskbarVisibility.clear)
            ClearTaskbar(w);
        else if (g_taskbarVisibility.ShouldHide() && IsWindowVisible(w))
            ShowWindowAsync(w, SW_HIDE);
    if (g_taskbarVisibility.ShouldHide() && !g_taskbarVisibility.clear)
        WaitTaskbarsVisible(false);
    // A concurrent reveal or exit can restore the taskbar mid-flight; restoration wins.
    if (!g_taskbarVisibility.ShouldHide())
        ShowTaskbars();
}

void SystemChrome::ResyncStuckWorkArea()
{
    if (exiting_ || !g_taskbarVisibility.ShouldHide())
        return;
    std::erase_if(resyncedWork_, [](const auto& kv) { return !IsWindow(kv.first); });
    bool needResync = false;
    for (HWND w : Taskbars()) {
        RECT work{};
        if (!WindowResponsive(w, 150) || !TaskbarHoldsExactWorkEdge(w, &work))
            continue;
        if (const auto it = resyncedWork_.find(w); it == resyncedWork_.end() || !EqualRect(&it->second, &work)) {
            resyncedWork_[w] = work;
            needResync = true;
        }
    }
    if (!needResync)
        return;
    if (const auto before = SnapshotTaskbarWork(true); SetAutoHide(false)) {
        if (!SetAutoHide(true))
            SetAutoHide(true);
        WaitWorkAreaSync(before, true), ScheduleRefit(), HideTaskbars();
        Log(L"chrome: resynced taskbar work area");
    }
}

void SystemChrome::StopWatching()
{
    if (hook_)
        UnhookWinEvent(hook_);
    if (locationHook_)
        UnhookWinEvent(locationHook_);
    hook_ = locationHook_ = nullptr;
    hookedPid_ = 0;
}

void SystemChrome::Watch()
{
    // Explorer shows its taskbar again by itself now and then: hide it the
    // moment it does.
    DWORD pid = 0;
    GetWindowThreadProcessId(ShellTaskbar(), &pid);
    const bool clear = g_taskbarVisibility.clear.load();
    if (!pid || (pid == hookedPid_ && clear == (locationHook_ != nullptr)))
        return;
    StopWatching();
    // In keep-window mode Explorer can replace the empty region during layout
    // without ever hiding or showing the taskbar.
    if (clear)
        locationHook_ = SetWinEventHook(EVENT_OBJECT_LOCATIONCHANGE, EVENT_OBJECT_LOCATIONCHANGE, nullptr, OnShow, pid, 0, WINEVENT_OUTOFCONTEXT);
    hook_ = SetWinEventHook(EVENT_OBJECT_SHOW, EVENT_OBJECT_SHOW, nullptr, OnShow, pid, 0, WINEVENT_OUTOFCONTEXT);
    hookedPid_ = hook_ ? pid : 0;
}

void CALLBACK SystemChrome::OnShow(HWINEVENTHOOK, DWORD event, HWND w, LONG obj, LONG child, DWORD, DWORD)
{
    // In the clear mode a shown taskbar is as intended while it stays cleared.
    if (obj != OBJID_WINDOW || child != CHILDID_SELF || !g_taskbarVisibility.ShouldHide() || !w || !IsTaskbar(w) || (g_taskbarVisibility.clear && IsCleared(w)))
        return;
    if (g_chrome) {
        const ULONGLONG now = GetTickCount64();
        if (g_taskbarVisibility.clear && g_chrome->enforcePolicy_.InSettlePeriod(now, reinterpret_cast<uintptr_t>(ShellTaskbar())))
            return;
        if (g_chrome->reshowGuard_.ShouldBackOff(now))
            return;
        // Explorer resets the secondary taskbar's region on each animation frame.
        // Counting those moves as separate shows leaves it visible for the backoff (#473).
        // Forwarding a Shell_NotifyIcon burst (e.g. Task Manager registering hidden icons)
        // can also briefly re-show Shell_TrayWnd; re-hide it without tripping backoff.
        if (event == EVENT_OBJECT_SHOW && !InTrayNotifyForwardGrace(now) && g_chrome->reshowGuard_.Record(now)) {
            Log(L"chrome: taskbar re-shown %zu times in %llu ms; backing off %llu ms", TaskbarReshowGuard::kThreshold, TaskbarReshowGuard::kWindowMs,
                TaskbarReshowGuard::kBackoffMs);
            return;
        }
    }
    // Clear the affected window immediately on both show and move.
    if (g_taskbarVisibility.clear) {
        ClearTaskbar(w);
        return;
    }
    if (event != EVENT_OBJECT_SHOW)
        return;
    // Explorer may show its bar again while it is still starting. Only post
    // a hide for that window here. Enforce handles work-area changes after
    // settling, without waiting on Explorer inside its show notification.
    if (g_taskbarVisibility.ShouldHide() && IsWindowVisible(w))
        ShowWindowAsync(w, SW_HIDE);
}

void SystemChrome::ScheduleRefit()
{
    {
        std::lock_guard lock(refitMutex_);
        if (refitStop_)
            return;
        refitPending_ = true;
        refitAt_ = std::chrono::steady_clock::now() + std::chrono::milliseconds(500);
        if (!refitThread_.joinable())
            refitThread_ = std::thread([this] { RefitWorker(); });
    }
    refitCv_.notify_one();
}

void SystemChrome::StopRefit(bool stop)
{
    {
        std::lock_guard lock(refitMutex_);
        refitStop_ = refitStop_ || stop;
        refitPending_ = false;
    }
    refitCv_.notify_all();
    if (stop && refitThread_.joinable())
        refitThread_.join();
}

void SystemChrome::RefitWorker()
{
    for (;;) {
        std::unique_lock lock(refitMutex_);
        refitCv_.wait(lock, [this] { return refitStop_ || refitPending_; });
        if (refitStop_)
            break;
        const auto deadline = refitAt_;
        if (refitCv_.wait_until(lock, deadline, [this, deadline] { return refitStop_ || !refitPending_ || refitAt_ != deadline; }))
            continue;
        refitPending_ = false;
        lock.unlock();
        if (g_taskbarVisibility.hidden && !g_taskbarVisibility.stopping)
            RefitMaximized();
    }
}

bool SystemChrome::SaveRecord(const ChromeRecord& record) const { return SaveChromeRecord(StatePath(), record); }

} // namespace atrium
