#include "ui/display_setup.h"
#include "app_runtime.h"

#include "app_handlers.h"
#include "app_launch.h"
#include "bar.h"
#include "bar_edge.h"
#include "bar_tray_tasks.h"
#include "desktop_helpers.h"
#include "extras_host.h"
#include "guard_process.h"
#include "host_messages.h"
#include "localization.h"
#include "log.h"
#include "render/capture.h"
#include "render/genie_mesh.h"
#include "render/shutdown_wait.h"
#include "settings_server.h"
#include "shell/app_catalog.h"
#include "shell/desktop_agent_client.h"
#include "shell/desktop_icons.h"
#include "shell/displays.h"
#include "shell/drop_paths.h"
#include "shell/feishu_source.h"
#include "shell/game_pause.h"
#include "shell/games.h"
#include "shell/icon_pack.h"
#include "shell/icon_pack_loader.h"
#include "shell/ime_status.h"
#include "shell/messengers.h"
#include "shell/notification_listener.h"
#include "shell/shell_launch.h"
#include "shell/system_chrome.h"
#include "shell/task_model.h"
#include "shell/task_split.h"
#include "shell/tray_model.h"
#include "shell/update_checker.h"
#include "shell/wechat_source.h"
#include "shell/win_key.h"
#include "ui/calendar_panel.h"
#include "ui/control_center.h"
#include "ui/desktop_widgets.h"
#include "ui/widget_stacking.h"
#include "ui/genie_minimize.h"
#include "ui/glass_menu.h"
#include "ui/menu_bar.h"
#include "ui/monitor_capsule.h"
#include "ui/ime_bubble.h"
#include "ui/moonrise.h"
#include "ui/notifications.h"
#include "ui/popup_theme.h"
#include "ui/stage_host.h"
#include "ui/start_menu.h"
#include "ui/surface.h"
#include "ui/tray_panel.h"
#include "ui/window_preview.h"
#include "win32_path.h"

#include <shellscalingapi.h>

#include <algorithm>
#include <iterator>
#include <optional>

namespace atrium {

RECT CapsuleWorkArea(HMONITOR monitor, const MONITORINFO& info);

namespace {

void ApplyImeSettings(const Settings& s)
{
    const bool barIme = s.bar && s.imeStatus;
    const bool menuBarIme = MenuBarShowsIme(s.menuBar, s.menuBarItems);
    g_app.imeOn = ShouldEnableImeWatcher(s.bar, s.imeStatus, s.menuBar, s.menuBarItems);
    // The menu bar can keep the watcher alive independently of the taskbar indicator.
    g_app.imeBubble = s.ImeBubbleEnabled();
    g_app.imeBubbleWithBar = s.imeBubbleWithBar;
    if (!g_app.imeBubble && g_app.ime)
        g_app.ime->Cancel();
    if (g_app.imeOn && !g_app.imeWatcher) {
        g_app.imeWatcher = std::make_unique<ImeWatcher>(g_app.host, WM_IME_STATE);
        g_app.imeWatch.Reset();
    } else if (!g_app.imeOn && g_app.imeWatcher) {
        g_app.imeWatcher.reset();
        g_app.imeWatch.Reset();
        ForBars([](Bar& bar) { bar.SetIme(L""); });
        ForMenuBars([](MenuBar& bar) { bar.SetIme(L""); });
    }
    if (!barIme) {
        ForBars([](Bar& bar) { bar.SetIme(L""); });
    } else if (!g_app.imeWatch.State().Empty()) {
        const std::wstring glyph = ImeGlyph(g_app.imeWatch.State());
        ForBars([&](Bar& bar) { bar.SetIme(glyph); });
    }
    if (!menuBarIme) {
        ForMenuBars([](MenuBar& bar) { bar.SetIme(L""); });
    } else if (!g_app.imeWatch.State().Empty()) {
        const std::wstring glyph = ImeGlyph(g_app.imeWatch.State());
        ForMenuBars([&](MenuBar& bar) { bar.SetIme(glyph); });
    }
}

// Moonrise follows the bubble's rule: the setting takes effect at once, and
// a live buoy is retuned by the next host rebuild.
void ApplyMoonriseSettings(const Settings& s)
{
    g_app.moonriseOn = s.moonrise;
    if (!g_app.moonrise)
        return;
    if (!s.moonrise) {
        g_app.moonrise->CancelAll();
        return;
    }
    MoonConfig config;
    config.buoy.noAutoFall = s.moonNoAutoFall;
    config.buoy.maxFps = 60;
    if (s.moonQuality == L"best") {
        config.sea.samples = 72;
        config.sea.specularDensity = 72;
        config.buoy.breakthroughParticles = 24;
        config.buoy.breakthroughBubbles = 10;
    } else if (s.moonQuality == L"none") {
        config.buoy.maxFps = 30;
        config.sea.samples = 16;
        config.sea.specularDensity = 0;
        config.sea.contours = 0;
        config.sea.rainbowStrength = 0;
        config.buoy.breakthroughParticles = 0;
        config.buoy.breakthroughBubbles = 0;
        config.buoy.particleGlowEnabled = false;
    }
    config.clickThrough = s.moonClickThrough;
    config.followDock = s.moonEdge != L"bottom";
    g_app.moonrise->SetConfig(config);
}

bool ForegroundGameInFront(HMONITOR monitor)
{
    if (!g_app.userSettings.moonriseGameHide)
        return false;
    if (g_app.gamePause.paused)
        return true;
    const HWND foreground = GetForegroundWindow();
    return GameInFront(monitor) || (foreground && IsGameWindow(foreground));
}

void AnnounceMoonrise(Bar& bar, const std::wstring& key)
{
    if (!g_app.moonrise || !g_app.moonriseOn || !g_app.userSettings.bar || !bar.Visible() || bar.ShownOnScreen())
        return;
    if (ForegroundGameInFront(bar.Monitor())) {
        Log(L"moonrise: quiet over a game");
        return;
    }
    Log(L"moonrise: %s on the hidden bar", key.c_str());
    g_app.moonrise->Announce(bar, key);
}

void ApplyNotificationSources(const Settings& s, bool badgesChanged)
{
    const bool toasts = s.notifyListener || s.notifyQQ || s.notifyKiki || s.barBadges;
    if (s.bar && toasts && !g_app.listener)
        g_app.listener = std::make_unique<NotificationListener>(g_app.host, WM_WINDOWS_NOTICES, WM_TOAST_ACTIVATED, s.notifyAlways);
    else if (!(s.bar && toasts) && g_app.listener) {
        g_app.listener.reset();
        // Stop prevents more completions; discard those already queued before a new listener starts.
        MSG completion{};
        while (PeekMessageW(&completion, g_app.host, WM_TOAST_ACTIVATED, WM_TOAST_ACTIVATED, PM_REMOVE)) {}
        g_app.notes->CancelToastActivations();
    }
    if (g_app.listener)
        g_app.listener->SetAlways(s.notifyAlways);
    const bool needWeChat = s.bar && (s.notifyWeChat || s.barBadges);
    if (needWeChat && !g_app.wechat)
        g_app.wechat = std::make_unique<WeChatSource>(g_app.host, WM_NOTICE, WM_BADGES);
    else if (!needWeChat && g_app.wechat)
        g_app.wechat.reset();
    if (g_app.wechat) {
        g_app.wechat->SetBlockOfficial(s.wechatBlockOfficial);
        g_app.wechat->SetPostCards(s.notifyWeChat);
        g_app.wechat->SetReadDb(s.wechatReadDb);
    }
    if (badgesChanged) {
        if (!s.barBadges) {
            g_app.messengerBadges.ClearAll();
            g_app.appBadges.ClearAll();
            g_app.noticeBadges.ClearAll();
        }
        if (g_app.tasks && g_app.bar) {
            const std::vector<TaskItem> items = BarItems();
            ForBars([&](Bar& bar) { bar.SetItems(items); });
        }
    }
    if (s.bar && s.notifyFeishu && !g_app.feishu)
        g_app.feishu = std::make_unique<FeishuSource>(g_app.host, WM_NOTICE);
    else if (!(s.bar && s.notifyFeishu) && g_app.feishu)
        g_app.feishu.reset();
}

// Desktop icons clear of where the bar may be, on each display it may come to.
void ApplyDesktopIcons(const Settings& s, const std::vector<DisplayInfo>& displays)
{
    std::vector<RECT> blocked;
    if (s.bar && s.desktopIconsAvoid) {
        for (const DisplayInfo& d : displays) {
            const DisplayView view = ConnectedView(s, d, displays);
            if (!view.taskbar && !BarFollowsPointer(s))
                continue;
            UINT dpi = 96, dpiY = 96;
            GetDpiForMonitor(d.monitor, MDT_EFFECTIVE_DPI, &dpi, &dpiY);
            blocked.push_back(BarFootprint(view.edge, d.bounds, float(dpi) / 96.f, s.height, s.margin, s.autoWidth, s.width));
        }
    }
    if (blocked.empty() && !g_app.desktopIcons)
        return;
    if (!g_app.desktopIcons)
        g_app.desktopIcons = std::make_unique<DesktopIconAvoider>();
    g_app.desktopIcons->Set(std::move(blocked));
}

std::vector<WidgetDisplay> BuildWidgetDisplays(const Settings& s, const std::vector<DisplayInfo>& displays)
{
    std::vector<WidgetDisplay> out;
    out.reserve(displays.size());
    for (const DisplayInfo& d : displays) {
        const DisplayView view = ConnectedView(s, d, displays);
        const bool hasBar = s.bar && (view.taskbar || BarFollowsPointer(s));
        RECT dock{}, menu{};
        if (s.bar)
            ForBars([&](const Bar& bar) {
                if (bar.Monitor() == d.monitor)
                    dock = bar.BarRect(); // the logical footprint is unchanged when tucked
            });
        if (s.menuBar)
            ForMenuBars([&](const MenuBar& bar) {
                if (bar.On() && bar.Monitor() == d.monitor)
                    menu = bar.BarRect();
            });
        const MONITORINFO info{sizeof(info), d.bounds, d.work};
        out.push_back({d.id,
                       d.monitor,
                       d.bounds,
                       CapsuleWorkArea(d.monitor, info),
                       d.primary,
                       g_app.stage ? g_app.stage->StageSideOnMonitor(d.monitor) : 0,
                       hasBar ? std::optional<BarEdge>(view.edge) : std::nullopt,
                       0.f,
                       s.menuBar && view.menuBar,
                       view.widgets,
                       view.widgetsOnRight,
                       dock,
                       menu,
                       {},
                       d.work});
        for (const auto& capsule : g_app.monitorCapsules)
            if (capsule->monitor == d.monitor)
                out.back().capsule = capsule->Bounds();
    }
    return out;
}

void ApplyDesktopAndSystemSettings(const Settings& s)
{
    const auto& displays = CachedDisplays();
    SetUserGames(s.stageExcluded);
    Settings stageSettings = s;
    stageSettings.stageManager = g_app.userSettings.stageManager;
    g_app.stage->ApplySettings(stageSettings, displays, g_app.gamePause.paused);
    g_app.widgets->SetDisplays(BuildWidgetDisplays(s, displays), WidgetLayoutDisplayId(s, displays), true);
    const GenieTiming gt = GenieTimingForSpeed(s.genieSpeed);
    g_app.genie->SetTiming(gt.flightMs, gt.dissolveMs);
    g_app.genie->SetEnabled(s.genieMinimize && s.bar);
    g_app.preview->SetPeek(s.windowPeek);
    g_app.control->SetStage(g_app.userSettings.stageManager, s.stageOnRight);
    g_app.control->SetModules(s.controlRows, s.controlButtonSize);
    g_app.widgets->SetMaterial(s.widgetMaterial == L"dusk"  ? WidgetMaterial::Dusk :
                               s.widgetMaterial == L"color" ? WidgetMaterial::Color :
                                                              WidgetMaterial::Glass);
    WidgetLocationConfig widgetLoc;
    widgetLoc.manual = s.widgetLocationMode == L"manual";
    widgetLoc.country = s.widgetLocationCountry;
    widgetLoc.region = s.widgetLocationRegion;
    widgetLoc.city = s.widgetLocationCity;
    widgetLoc.coords = s.widgetLocationCoords;
    widgetLoc.timezone = s.widgetLocationTimezone;
    g_app.widgets->SetLocation(widgetLoc);
    SyncWidgetFullscreen(s);
    g_app.widgets->SetAtriumLyrics(s.nowPlayingLyrics == L"atrium" ? std::optional(s.desktopLyrics) : std::nullopt);
    g_app.widgets->SetEnabled(s.widgets);
    g_app.widgetsOn = s.widgets;
    ApplyDesktopIcons(s, displays);

    const bool keyStart = s.bar && s.winKeyStart && !LowIntegrity(), keyNumbers = s.bar && s.winNumbers && !LowIntegrity();
    if (keyStart != g_app.winKeyStart || keyNumbers != g_app.winNumbers || bool(g_app.winKey) != (keyStart || keyNumbers)) {
        g_app.winKey.reset();
        if (keyStart || keyNumbers) {
            g_app.winKey = std::make_unique<WinKey>(g_app.host, WM_WIN_KEY, WM_WIN_KEY_FALLBACK, keyStart, keyNumbers);
            if (g_app.start)
                g_app.winKey->SetStartMenuOpen(g_app.start->Visible());
        }
        g_app.winKeyStart = keyStart;
        g_app.winNumbers = keyNumbers;
    }
    ApplyShellSettings(s);
    if (s.remoteVisible != RemoteVisible()) {
        SetRemoteVisible(s.remoteVisible);
        RefreshCaptureExclusion();
        Log(L"core: remote-control mode %s", s.remoteVisible ? L"on: Atrium shows in every capture, the glass shows the wallpaper" : L"off");
    }
}

Messenger ItemMessenger(const TaskItem& t, const PinnedApp& pin, std::wstring& exeLower)
{
    exeLower = FoldCase(pin.path);
    if (!exeLower.empty()) {
        if (const Messenger m = MessengerOfProgram(exeLower); m != Messenger::None)
            return m;
    }
    const std::wstring& identity = pin.aumid.empty() ? t.key : pin.aumid;
    if (identity.empty())
        return Messenger::None;
    if (const Messenger m = MessengerOfProgram(std::wstring(StripTaskKeyPid(identity))); m != Messenger::None)
        return m;
    if (IsWeChatAumidOrKey(identity))
        return Messenger::WeChat;
    if (IsQqAumidOrKey(identity))
        return Messenger::QQ;
    // Keep exact display names, but don't use the looser toast AUMID matching for QQ or WeChat.
    if (const Messenger m = MessengerOfNotice(L"windows", t.name, identity); m != Messenger::QQ && m != Messenger::WeChat)
        return m;
    return MessengerOfNotice(L"windows", t.name, {});
}

void CALLBACK GameProcessExited(PVOID context, BOOLEAN)
{
    if (auto* host = static_cast<HWND>(context))
        PostMessageW(host, WM_GAME_WATCH, 0, 0);
}

void WatchGameProcess(std::uint32_t pid)
{
    if (pid == 0) {
        ClearGamePauseWatch();
        return;
    }
    const ULONGLONG now = GetTickCount64();
    if (g_app.gameWatchPid != pid || !g_app.gameProcess) {
        if (!ShouldAttemptGameProcessOpen(g_app.gameWatchPoll, g_app.gameWatchPid, g_app.gameProcess != nullptr, pid))
            return;
        ClearGamePauseWatch();
        HANDLE h = OpenProcess(SYNCHRONIZE, FALSE, static_cast<DWORD>(pid));
        if (!h) {
            const DWORD err = GetLastError();
            if (err == ERROR_ACCESS_DENIED) {
                g_app.gameWatchPoll.deniedPid = pid;
                g_app.gameWatchPoll.lastPollAt = now;
            }
            Log(L"game-pause: cannot open pid %lu for wait (err=%lu); polling on timer", static_cast<unsigned long>(pid), err);
            return;
        }
        g_app.gameWatchPid = pid;
        g_app.gameProcess = h;
    }
    if (!g_app.gameWait && !RegisterWaitForSingleObject(&g_app.gameWait, g_app.gameProcess, GameProcessExited, g_app.host, INFINITE, WT_EXECUTEONLYONCE))
        Log(L"game-pause: RegisterWaitForSingleObject failed for pid %lu (err=%lu); polling on timer", static_cast<unsigned long>(pid), GetLastError());
}

std::vector<HWND> CollectTrackedWindows(const std::vector<TaskItem>* allTasks = nullptr)
{
    std::vector<HWND> windows;
    if (allTasks) {
        for (const TaskItem& item : *allTasks)
            windows.insert(windows.end(), item.windows.begin(), item.windows.end());
        return windows;
    }
    if (!g_app.tasks)
        return windows;
    for (const TaskItem& item : g_app.tasks->Snapshot(true))
        windows.insert(windows.end(), item.windows.begin(), item.windows.end());
    return windows;
}

GamePauseStep StepAndWatchGamePause(bool manualResume, bool fromTimer, const std::vector<TaskItem>* allTasks = nullptr)
{
    const bool enabled = g_app.userSettings.pauseDuringGames;
    const ULONGLONG now = GetTickCount64();
    bool watchedAlive = false;
    if (g_app.gamePause.gamePid != 0) {
        if (ShouldPollGamePidLiveness(g_app.gameWatchPoll, g_app.gamePause.gamePid, g_app.gameProcess != nullptr, fromTimer, manualResume, now)) {
            if (g_app.gameWatchPoll.deniedPid == g_app.gamePause.gamePid)
                g_app.gameWatchPoll.lastPollAt = now;
            watchedAlive = IsProcessAlive(g_app.gamePause.gamePid, g_app.gameProcess);
        } else {
            watchedAlive = true;
        }
    }
    const bool skipScan = g_app.gamePause.paused && !manualResume && watchedAlive;
    const std::uint32_t detectedPid = (enabled && !skipScan) ? FindRunningGamePid(CollectTrackedWindows(allTasks)) : 0;
    const GamePauseStep step = StepGamePause(g_app.gamePause, enabled, detectedPid, watchedAlive, manualResume);
    if (step.watchProcess)
        WatchGameProcess(step.watchPid);
    else
        ClearGamePauseWatch();
    return step;
}

void PrepareForGamePauseTransition()
{
    CloseBarPopups();
    if (g_app.moonrise)
        g_app.moonrise->CancelAll();
    if (g_app.notes)
        g_app.notes->DismissPopup();
    if (g_app.winKey)
        g_app.winKey->SetStartMenuOpen(false);
}

struct ScopedFlag {
    bool& flag;
    bool active = false;
    explicit ScopedFlag(bool& f) : flag(f), active(!f)
    {
        if (active)
            flag = true;
    }
    ~ScopedFlag()
    {
        if (active)
            flag = false;
    }
    ScopedFlag(const ScopedFlag&) = delete;
    ScopedFlag& operator=(const ScopedFlag&) = delete;
};

void FinishGamePauseResume()
{
    UpdateStatus();
    if (g_app.tasks && g_app.bar) {
        const std::vector<TaskItem> items = BarItems();
        ForBars([&](Bar& bar) { bar.SetItems(items); });
    }
    if (g_app.host)
        PostMessageW(g_app.host, WM_UPDATE_READY, 0, 0);
}

bool RemoteForSession(const Settings& s)
{
    const bool enabled = s.remoteAuto && !s.remoteVisible && s.trayHost;
    const bool present = enabled && g_app.tray && std::ranges::any_of(g_app.tray->Icons(), [](const TrayIcon& icon) {
                             return !icon.hostKey.empty() && icon.trustedIdentity && RustDeskSessionTip(icon.exe, icon.tip);
                         });
    const bool previous = g_app.rustDesk.active;
    const bool automatic = g_app.rustDesk.Update(enabled, present, GetTickCount64());
    if (previous != automatic)
        Log(L"core: RustDesk indicator %s", automatic ? L"on" : L"off");
    return s.remoteVisible || automatic || (s.remoteAuto && g_app.uu.active);
}

void ApplyIconPackToSurfaces()
{
    if (g_app.tasks) {
        g_app.tasks->SetIconPack(g_app.iconPack);
        g_app.tasks->ReloadIcons();
    }
    if (g_app.catalog)
        g_app.catalog->SetIconPack(g_app.iconPack);
    ForMenuBars([&](MenuBar& bar) { bar.SetIconPack(g_app.iconPack); });
    if (g_app.control)
        g_app.control->SetIconPack(g_app.iconPack);
    if (g_app.bar)
        ForBars([](Bar& bar) { bar.Relayout(); });
}

void RequestIconPack(const std::wstring& id)
{
    if (id == g_app.iconPackRequested)
        return;
    g_app.iconPackRequested = id;
    g_app.iconPackRequest = 0;
    if (id.empty()) {
        g_app.iconPack.reset();
        ApplyIconPackToSurfaces();
        return;
    }
    if (!g_app.iconPackLoader)
        return;
    g_app.iconPackRequest = g_app.iconPackLoader->Request(IconPackRoot(DataDirectory()), id);
}

void ApplyEffectiveSettings(Settings s, bool refreshDisplays)
{
    ApplyNotificationRuntimePolicy(s, IsDevelopmentBuild());
    const bool pollUu = s.remoteAuto && !s.remoteVisible;
    if (pollUu != g_app.pollUu) {
        if (pollUu) {
            g_app.pollUu = SetTimer(g_app.host, kUuTimer, 1000, nullptr) != 0;
            if (g_app.pollUu)
                g_app.uu.Update(UuWindows::Present(), GetTickCount64());
            else
                Log(L"core: UU detection timer unavailable");
        } else {
            KillTimer(g_app.host, kUuTimer);
            g_app.pollUu = false;
            if (g_app.uu.active)
                Log(L"core: UU indicator off (disabled)");
            g_app.uu = {};
        }
    }
    s.remoteVisible = RemoteForSession(s); // never save a transient connection as a manual override
    if (SetLanguage(s.language)) {
        if (g_app.widgets)
            g_app.widgets->ReloadLanguage();
        ForMenuBars([](MenuBar& bar) { bar.ReloadLanguage(); });
    }
    ApplyImeSettings(s);
    ApplyMoonriseSettings(s);
    const bool badgesChanged = g_app.displaySettings.barBadges != s.barBadges;
    const bool iconPackChanged = g_app.displaySettings.iconPack != s.iconPack;
    const bool combineChanged = g_app.displaySettings.barCombine != s.barCombine;
    if (refreshDisplays)
        RebindDisplaySetupIfNeeded(&s, true);
    g_app.displaySettings = s;
    Theme::SetGlass(s.tint, s.transparency);
    const float radius = float(std::clamp(s.cornerRadius, 8.0, std::max(8.0, s.height / 2)));
    g_app.start->SetRadius(radius), g_app.trayPanel->SetRadius(radius), g_app.extras->Apply(s, radius);
    g_app.control->SetRadius(radius), g_app.control->SetBarHeight(float(s.height));
    g_app.calendar->SetRadius(radius), g_app.calendar->SetBarHeight(float(s.height));
    g_app.start->SetBarHeight(float(s.height)), g_app.start->SetShowTray(s.startTray), g_app.start->SetShowStatus(s.startStatus);
    g_app.start->SetHideLabels(s.startHideLabels);
    g_app.start->SetCentered(s.startCentered), g_app.start->SetPreferredSize(s.startSize), g_app.start->SetPreferredIcon(s.startIcon);
    g_app.notes->SetRadius(radius),
        g_app.notes->SetOptions(s.notifyTimeout, s.notifyHideBody, s.notifyPlacement, s.notifyFullscreen, s.notifyAlways, s.notifyShowIcon);
    ApplyNotificationSources(s, badgesChanged);
    g_app.tasks->SetPins(s.pins.value_or(std::vector<PinnedApp>{}));
    g_app.tasks->SetShowRunning(s.showRunning);
    if (iconPackChanged && g_app.tasks)
        RequestIconPack(s.iconPack);
    ApplyDesktopAndSystemSettings(s);
    SyncDisplayBars(s, refreshDisplays);
    if (combineChanged && g_app.tasks && g_app.bar) {
        const std::vector<TaskItem> items = BarItems();
        ForBars([&](Bar& bar) { bar.SetItems(items); });
    }
    g_app.widgets->CapsulePlacement(s);
    if (g_app.barOn != s.bar) {
        g_app.barOn = s.bar;
        if (!s.bar)
            CloseBarPopups();
        Log(L"modules: bar %s", s.bar ? L"on" : L"off");
    }
    if (refreshDisplays)
        UpdateDesktopMonitor(true);
}

} // namespace

void HandleIconPackReadyMessage()
{
    if (!g_app.iconPackLoader)
        return;
    auto result = g_app.iconPackLoader->TakeResult();
    if (!result)
        return;
    if (result->sequence != g_app.iconPackRequest || result->id != g_app.iconPackRequested)
        return;
    if (result->pack)
        Log(L"icons: pack %s, %zu app icons", result->pack->Name().c_str(), result->pack->IconCount());
    else
        Log(L"icons: %s (pack %s)", result->error.c_str(), result->id.c_str());
    g_app.iconPack = std::move(result->pack);
    ApplyIconPackToSurfaces();
}

void SyncWidgetFullscreen(const Settings& s)
{
    if (!g_app.widgets)
        return;
    g_app.widgets->SetTopmost(
        s.widgetAlwaysOnTop,
        WidgetFullscreenDisplays(CachedDisplays(), s.widgetAlwaysOnTop, s.autoHide != L"never" || s.barFullscreenHide, FullScreenInFront, ExclusiveD3dInFront));
}

void SyncWidgetBars()
{
    if (!g_app.widgets || !g_app.displaysReady)
        return;
    const auto& s = g_app.displaySettings;
    const auto& displays = CachedDisplays();
    g_app.widgets->SetDisplays(BuildWidgetDisplays(s, displays), WidgetLayoutDisplayId(s, displays), true);
}

const std::vector<DisplayInfo>& CachedDisplays(bool refresh)
{
    if (refresh || g_app.cachedDisplays.empty())
        g_app.cachedDisplays = ConnectedDisplays();
    return g_app.cachedDisplays;
}

void InvalidateCachedDisplays() { g_app.cachedDisplays.clear(); }

std::wstring_view StripTaskKeyPid(std::wstring_view key)
{
    const size_t pos = key.rfind(L"#pid:");
    if (pos == std::wstring_view::npos || pos + 5 >= key.size())
        return key;
    for (size_t i = pos + 5; i < key.size(); ++i)
        if (key[i] < L'0' || key[i] > L'9')
            return key;
    return key.substr(0, pos);
}

DWORD ParseTaskKeyPid(std::wstring_view key)
{
    const size_t pos = key.rfind(L"#pid:");
    if (pos == std::wstring_view::npos || pos + 5 >= key.size())
        return 0;
    DWORD pid = 0;
    for (size_t i = pos + 5; i < key.size(); ++i) {
        if (key[i] < L'0' || key[i] > L'9')
            return 0;
        pid = pid * 10 + DWORD(key[i] - L'0');
    }
    return pid;
}

void ClearGamePauseWatch()
{
    if (g_app.gameWait) {
        UnregisterWaitEx(g_app.gameWait, INVALID_HANDLE_VALUE);
        g_app.gameWait = nullptr;
    }
    if (g_app.gameProcess) {
        CloseHandle(g_app.gameProcess);
        g_app.gameProcess = nullptr;
    }
    g_app.gameWatchPid = 0;
    g_app.gameWatchPoll = {};
}

bool AnyDisplayGameInFront()
{
    return std::ranges::any_of(CachedDisplays(), [](const DisplayInfo& d) { return d.monitor && GameInFront(d.monitor); });
}

void SyncDesktopBackdropPause()
{
    if (!g_app.bar || !g_app.displaysReady)
        return;
    const bool paused = g_app.gamePause.paused || AnyDisplayGameInFront();
    ForBars([paused](Bar& bar) { bar.SetDesktopBackdropPaused(paused); });
}

void SyncGamePause(bool manualResume, bool fromTimer, const std::vector<TaskItem>* allTasks)
{
    if (!g_app.displaysReady || g_app.gamePauseUpdating)
        return;
    SyncDesktopBackdropPause();
    if (!manualResume && !g_app.userSettings.pauseDuringGames && !g_app.gamePause.paused && !g_app.gamePause.manualResumePending &&
        g_app.gamePause.gamePid == 0)
        return;

    const GamePauseStep step = StepAndWatchGamePause(manualResume, fromTimer, allTasks);
    if (step.action == GamePauseAction::None)
        return;

    ScopedFlag updating(g_app.gamePauseUpdating);
    if (step.action == GamePauseAction::EnterPause) {
        Log(L"game-pause: pausing Atrium for game pid %lu", static_cast<unsigned long>(g_app.gamePause.gamePid));
        PrepareForGamePauseTransition();
        ApplyEffectiveSettings(EffectiveSettingsForRuntime(g_app.userSettings, g_app.gamePause), false);
    } else {
        const bool refresh = g_app.displayChangedWhilePaused;
        g_app.displayChangedWhilePaused = false;
        Log(L"game-pause: resuming Atrium%s", manualResume ? L" (manual)" : L" (game exited)");
        ApplyEffectiveSettings(EffectiveSettingsForRuntime(g_app.userSettings, g_app.gamePause), refresh);
        FinishGamePauseResume();
    }
    SyncDesktopBackdropPause();
}

void ResumeFromGamePause() { SyncGamePause(true); }

void SyncRemoteCompatibility()
{
    if (!g_app.displaysReady || (!g_app.userSettings.remoteAuto || g_app.userSettings.remoteVisible) || g_app.gamePauseUpdating || g_app.gamePause.paused)
        return;
    const bool remote = RemoteForSession(g_app.userSettings);
    if (remote == RemoteVisible())
        return;
    g_app.displaySettings.remoteVisible = remote;
    SetRemoteVisible(remote);
    RefreshCaptureExclusion();
    SyncDisplayBars(g_app.displaySettings);
    Log(L"core: automatic compatibility %s (RustDesk=%d UU=%d)", remote ? L"on" : L"off", g_app.rustDesk.active, g_app.uu.active);
}

void ApplyShellSettings(const Settings& s)
{
    const bool wantTrayHost = s.trayHost && g_app.shellReady;
    const bool wantHideTaskbar =
        s.bar && s.hideTaskbar && g_app.shellReady && (BarFollowsPointer(s) || !DisplaysShowing(s, CachedDisplays(), &DisplayView::taskbar).empty());
    const ShellTrayHostOrder trayOrder = PlanShellTrayHostOrder(wantTrayHost);
    // Atrium's own icon goes back to Explorer's tray once Atrium stops hosting it. A host that missed the
    // stop steps back by itself when Explorer's taskbar comes first; the status timer sends the stop again.
    const bool handOver = trayOrder.stopBeforeChrome && g_app.tray && g_app.tray->Hosting();
    if (trayOrder.stopBeforeChrome)
        ApplyTrayHostSetting(g_app.tray.get(), false);
    if (g_app.chrome) {
        g_app.chrome->SetTaskbarClear(s.hideTaskbarKeepWindow);
        g_app.chrome->SetTaskbarHidden(wantHideTaskbar);
        if ((s.bar && s.hideTaskbar) || s.trayHost)
            EnsureGuard(g_app.guard);
    }
    if (g_app.host && handOver)
        AddTrayIcon();
    if (trayOrder.startAfterChrome)
        ApplyTrayHostSetting(g_app.tray.get(), true);
}

// Applies settings to the bar and the task model.
void ApplySettings(const Settings& s)
{
    ScopedFlag updating(g_app.gamePauseUpdating);
    // The settings wire fields remain the editor and rollback mirror. Only a committed
    // display change updates the authoritative widget record; preview stays in memory.
    static std::pair<std::wstring, std::wstring> committedDisplay{s.monitorCapsuleDisplayMode, s.monitorCapsuleDisplay};
    if (g_app.server && g_app.widgets) {
        const auto saved = g_app.server->Saved();
        auto display = std::pair{saved.monitorCapsuleDisplayMode, saved.monitorCapsuleDisplay};
        if (display != committedDisplay) {
            auto placement = g_app.widgets->CapsulePlacement(saved);
            placement.displayMode = display.first;
            placement.display = display.second;
            g_app.widgets->SetCapsulePlacement(std::move(placement));
            committedDisplay = std::move(display);
        }
    }
    g_app.userSettings = s;
    SystemTelemetry::Shared().SetNetworkAdapter(s.monitorCapsuleNetworkAdapter);
    SetUserGames(s.stageExcluded);
    const GamePauseStep step = StepAndWatchGamePause(false, false);
    if (step.action == GamePauseAction::EnterPause) {
        Log(L"game-pause: pausing Atrium for game pid %lu", static_cast<unsigned long>(g_app.gamePause.gamePid));
        PrepareForGamePauseTransition();
    } else if (step.action == GamePauseAction::ExitPause) {
        Log(L"game-pause: resuming Atrium (settings)");
    }
    const bool refresh = !g_app.gamePause.paused && g_app.displayChangedWhilePaused;
    if (!g_app.gamePause.paused)
        g_app.displayChangedWhilePaused = false;
    ApplyEffectiveSettings(EffectiveSettingsForRuntime(g_app.userSettings, g_app.gamePause), refresh);
    if (step.action == GamePauseAction::ExitPause)
        FinishGamePauseResume();
}

// A popup of the bar's is open: the notification cards keep clear of it.
bool BarPopupOpen()
{
    return g_app.start->Visible() || g_app.trayPanel->Visible() || g_app.control->Visible() || g_app.calendar->Visible() || g_app.extras->AnyPopupVisible();
}

void CloseBarPopups()
{
    g_app.extras->ClosePopups();
    g_app.start->Close(false);
    g_app.trayPanel->Close();
    g_app.control->Close();
    g_app.calendar->Close();
    g_app.menu->Close();
    g_app.preview->Close();
    if (g_app.notes->CenterVisible())
        g_app.notes->ToggleCenter();
}

namespace {

// The window an item of the bar stands for when each window has its own icon (barCombine off).
HWND OwnWindow(const Bar& bar, const std::wstring& key)
{
    if (g_app.displaySettings.barCombine)
        return nullptr;
    const auto& items = bar.Items();
    const auto it = std::ranges::find_if(items, [&](const TaskItem& t) { return t.key == key; });
    return it != items.end() && it->windows.size() == 1 ? it->windows[0] : nullptr;
}

void ActivateBarItem(Bar& bar, const std::wstring& key)
{
    if (HWND w = OwnWindow(bar, key))
        g_app.tasks->ToggleWindow(w);
    else
        g_app.tasks->Activate(key, bar.TaskMonitor());
}

} // namespace

void ConfigureBar(Bar& bar)
{
    bar.onInteract = [&bar] {
        if (g_app.activeBar == &bar)
            return;
        CloseBarPopups();
        g_app.activeBar = &bar;
        g_app.switchedBarAt = GetTickCount64();
        g_app.notes->PanelsChanged();
    };
    bar.iconProvider = [](const std::wstring& key, int px) { return g_app.tasks->Icon(AppKeyOf(key), px); };
    bar.builtinIconProvider = [](const std::wstring& key, int px) {
        if (!g_app.iconPack || !g_app.tasks)
            return IconImage{};
        std::wstring name;
        if (key == kStartKey)
            name = L"start";
        else if (key == kLaunchpadKey)
            name = L"launchpad";
        else if (key == kSpotlightKey)
            name = L"spotlight";
        else if (key == kTrayKey)
            name = L"tray";
        else if (key == kNotifyKey)
            name = L"notifications";
        else if (key == kStacksKey)
            name = L"stacks";
        IconPackSlot slot;
        if (name.empty() || !ParseIconPackSlot(name, slot))
            return IconImage{};
        return g_app.tasks->EntryIcon(key, slot, px);
    };
    bar.onActivate = [&bar](const std::wstring& key) { ActivateBarItem(bar, key); };
    bar.onAttentionRise = [&bar](const std::wstring& key) { AnnounceMoonrise(bar, AppKeyOf(key)); };
    bar.onShown = [&bar] {
        if (g_app.moonrise)
            g_app.moonrise->CancelFor(bar);
    };
    bar.onLaunch = [](const std::wstring& key) { g_app.tasks->Launch(AppKeyOf(key)); };
    bar.audioTargets = [](const std::wstring& key) { return g_app.tasks->AudioTargets(AppKeyOf(key)); };
    bar.onAppAudioChanged = [] {
        if (g_app.control)
            g_app.control->AudioChanged();
    };
    bar.onItemMenu = ShowItemMenu;
    bar.onClockClick = ToggleCalendar;
    bar.onReorder = Reorder;
    bar.onOverflow = ShowOverflow;
    bar.onStartClick = ToggleStart;
    bar.onStartMenu = ShowStartMenu;
    bar.onNotifyClick = [](RECT) { g_app.notes->ToggleCenter(); };
    bar.onTrayClick = ToggleTray;
    bar.resolveTrayPins = [](const std::vector<PinnedApp>&) { return ResidentTrayIcons(); };
    bar.trayBadge = [](const TrayIcon& icon) { return TrayIconBadge(icon); };
    bar.onTrayPinDrag = DragTrayIcon;
    bar.onTrayPinDrop = [](const TrayIcon& icon, POINT at) { DropTrayIcon(icon, at); };
    bar.onTrayPinDragCancel = CancelTrayDrag;
    bar.onTraySourcesChanged = [] {
        QueueSecondTraySync();
        QueueBadgeSnapshot();
    };
    bar.removeHeldByTray = RemoveHeldByTray;
    bar.onTrayPinClick = [](const TrayIcon& icon, RECT cell, bool right, HWND fallbackWindow) {
        if (g_app.menu)
            g_app.menu->Close(); // a pinned icon has no Atrium context-menu command
        if (g_app.trayPanel)
            g_app.trayPanel->ActivateIcon(icon, cell, right, fallbackWindow);
    };
    bar.onDesktopClick = [] { SendWinShortcut('D'); }; // the system's Show Desktop: a second click brings the windows back
    bar.onStatusClick = ToggleControl;
    g_app.extras->ConfigureBar(bar);
    bar.onImeClick = ToggleIme;
    if (!g_app.imeWatch.State().Empty())
        bar.SetIme(ImeGlyph(g_app.imeWatch.State()));
    bar.keepShown = [&bar] { return g_app.activeBar == &bar && (BarPopupOpen() || g_app.notes->CenterVisible() || g_app.menu->Visible()); };
    bar.onStatusWheel = [](int notches) {
        AdjustVolume(2 * notches);
        UpdateStatus();
    };
    bar.onFileDragHover = [&bar](const std::wstring& key) {
        if (HWND w = OwnWindow(bar, key))
            TaskModel::ActivateWindow(w);
        else
            g_app.tasks->Show(key);
    };
    bar.canOpenFiles = [](const std::wstring& key) { return g_app.tasks->CanOpenFiles(AppKeyOf(key)); };
    bar.onDropFiles = [](const std::wstring& key, const std::vector<std::wstring>& files) {
        if (key != kStacksKey) {
            g_app.tasks->OpenFiles(AppKeyOf(key), files);
            return;
        }
        g_app.server->Modify([&](Settings& s) {
            std::ranges::copy_if(files, std::back_inserter(s.folderStacks), IsFolderPath);
            s.showFolderStacks = true;
        });
    };
    bar.onContextMenu = ShowMenu;
    bar.onPreview = [&bar](const std::wstring& key, const std::vector<HWND>& windows, POINT anchor) {
        g_app.preview->Show(key, windows, anchor, bar.BarRect(), g_app.tasks->Icon(AppKeyOf(key), 64));
    };
    bar.onPreviewLeave = [&bar] {
        if (g_app.activeBar == &bar)
            g_app.preview->Leave();
    };
    bar.onPreviewClose = [&bar] {
        if (g_app.activeBar == &bar)
            g_app.preview->Close();
    };
    bar.onBlankPress = [&bar] {
        if (g_app.activeBar == &bar && (BarPopupOpen() || g_app.notes->CenterVisible() || g_app.menu->Visible())) {
            CloseBarPopups();
            g_app.notes->PanelsChanged();
        }
    };
    bar.previewOpen = [&bar] { return g_app.activeBar == &bar && g_app.preview->Visible(); };
    bar.onMonitorChanged = [&bar] {
        if (g_app.activeBar == &bar) {
            CloseBarPopups();
            g_app.notes->PanelsChanged();
        }
    };
    bar.onItemsChanged = [&bar] {
        if (g_app.activeBar == &bar)
            g_app.preview->Refresh(bar.Items());
        if (g_app.trayPanel && g_app.trayPanel->IsDockOverflowFor(bar.DropBarId()))
            g_app.trayPanel->SyncDockOverflow(bar.DropBarId(), bar.TrayEntryRect(), bar.BarRect(), bar.VisibleTrayTargets());
    };
    bar.onCloseRequest = [] { PostMessageW(g_app.host, WM_CLOSE, 0, 0); };
    bar.onDropLayoutChanged = [] {
        SyncDesktopDropBars();
        if (g_app.displaysReady)
            PostMessageW(g_app.host, WM_MONITOR_CAPSULE_REFRESH, 0, 0);
        QueueBadgeSnapshot();
    };
}

std::vector<DWORD> TaskItemPids(const TaskItem& t)
{
    std::vector<DWORD> pids;
    auto addPid = [&](DWORD pid) {
        if (pid != 0 && std::ranges::find(pids, pid) == pids.end())
            pids.push_back(pid);
    };
    addPid(ParseTaskKeyPid(t.key));
    addPid(t.pid);
    for (HWND hw : t.windows) {
        DWORD pid = 0;
        if (GetWindowThreadProcessId(hw, &pid))
            addPid(pid);
    }
    return pids;
}

bool ContainsPid(const std::vector<DWORD>& pids, DWORD pid) { return std::ranges::find(pids, pid) != pids.end(); }

int WeChatBadgeForItem(const AppState& app, const std::vector<DWORD>& pids, const std::vector<DWORD>& otherWeChatPids, bool claimUnclaimed, bool wechatLive,
                       int wechatUnread, std::vector<DWORD>& readers)
{
    int total = 0;
    std::set<DWORD> summed;
    const auto read = [&](DWORD pid, int count) {
        if (count > 0)
            readers.push_back(pid);
        return count;
    };
    for (DWORD pid : pids) {
        summed.insert(pid);
        total += (app.wechat && app.wechat->ReadingPid(pid)) ? read(pid, app.wechat->UnreadForPid(pid)) :
                                                               app.messengerBadges.ExactCount(Messenger::WeChat, pid);
    }
    if (!claimUnclaimed)
        return total;
    auto unclaimed = [&](DWORD pid) { return pid != 0 && !summed.contains(pid) && !ContainsPid(otherWeChatPids, pid); };
    if (app.wechat) {
        for (const auto& [pid, cnt] : app.wechat->UnreadSnapshot())
            if (unclaimed(pid) && summed.insert(pid).second)
                total += read(pid, cnt);
    } else if (pids.empty() && wechatLive) {
        total += wechatUnread;
    }
    for (DWORD pid : app.messengerBadges.Pids(Messenger::WeChat))
        if (unclaimed(pid) && summed.insert(pid).second && !(app.wechat && app.wechat->ReadingPid(pid)))
            total += app.messengerBadges.ExactCount(Messenger::WeChat, pid);
    return total + app.messengerBadges.ExactCount(Messenger::WeChat, 0);
}

int MessengerBadgeForItem(const MessengerBadgeTracker& badges, Messenger messenger, const std::vector<DWORD>& pids,
                          const std::vector<DWORD>& allMessengerPids, bool claimUnclaimed)
{
    if (pids.empty())
        return claimUnclaimed ? badges.Count(messenger) : 0;
    int total = 0;
    for (DWORD pid : pids)
        total += badges.ExactCount(messenger, pid);
    if (claimUnclaimed) {
        for (DWORD pid : badges.Pids(messenger))
            if (pid != 0 && !ContainsPid(allMessengerPids, pid))
                total += badges.ExactCount(messenger, pid);
        total += badges.ExactCount(messenger, 0);
    }
    return total;
}

bool FlashMatchesMessengerItem(const FlashingTrayIcon& f, Messenger messenger, const std::wstring& exe, const std::vector<DWORD>& itemPids,
                               const std::vector<DWORD>& allMessengerPids)
{
    const bool sameProgram = (!exe.empty() && f.exe == exe) || (messenger != Messenger::None && MessengerOfProgram(f.exe) == messenger);
    if (!sameProgram)
        return false;
    if (f.pid != 0) {
        if (!itemPids.empty())
            return ContainsPid(itemPids, f.pid);
        return !ContainsPid(allMessengerPids, f.pid);
    }
    return allMessengerPids.size() <= itemPids.size();
}

void ApplyBarItemStatus(const AppState& app, TaskItem& t, Messenger messenger, const std::wstring& exe, const std::vector<DWORD>& itemPids,
                        const std::vector<FlashingTrayIcon>& flashing, bool badgesOn, bool wechatLive, int wechatUnread,
                        const std::vector<DWORD>& allMessengerPids, bool claimUnclaimed, std::vector<DWORD>& readers)
{
    if (!t.attention && !flashing.empty()) {
        for (const FlashingTrayIcon& f : flashing)
            if (FlashMatchesMessengerItem(f, messenger, exe, itemPids, allMessengerPids)) {
                t.attention = true;
                break;
            }
    }
    if (!badgesOn || messenger == Messenger::None)
        return;
    int msgBadge = 0;
    if (messenger != Messenger::WeChat) {
        msgBadge = MessengerBadgeForItem(app.messengerBadges, messenger, itemPids, allMessengerPids, claimUnclaimed);
    } else {
        std::vector<DWORD> otherPids = allMessengerPids;
        for (DWORD pid : itemPids)
            std::erase(otherPids, pid);
        msgBadge = WeChatBadgeForItem(app, itemPids, otherPids, claimUnclaimed, wechatLive, wechatUnread, readers);
    }
    if (msgBadge > 0)
        t.badge = std::max(t.badge, msgBadge);
}

int BadgeCountForAppItem(const AppBadgeTracker& badges, const TaskItem& item, const PinnedApp& pin)
{
    BadgeApp ba = BadgeAppOfKeyOrPin(item.key, pin.path, pin.aumid);
    if (ba == BadgeApp::None && !item.windows.empty())
        ba = BadgeAppOfWindow(item.windows.front());
    return ba != BadgeApp::None ? badges.Count(ba) : 0;
}

namespace {

std::vector<TaskItem> SelectBaseBarItems(const std::vector<TaskItem>* allTasks, bool badgesOn)
{
    std::vector<TaskItem> items;
    if (allTasks) {
        if (g_app.displaySettings.showRunning) {
            items = *allTasks;
        } else {
            for (const TaskItem& t : *allTasks)
                if (t.pinned)
                    items.push_back(t);
        }
    } else {
        items = g_app.tasks->Snapshot();
    }
    if (!badgesOn) {
        for (TaskItem& t : items)
            t.badge = 0;
    }
    return items;
}

void ApplyAllBarBadges(const AppState& app, const std::function<PinnedApp(const std::wstring&)>& pinFor, std::vector<TaskItem>& items,
                       const std::vector<FlashingTrayIcon>& flashing, bool badgesOn, bool wechatLive, int wechatUnread, bool anyAppBadges,
                       std::map<std::wstring, std::vector<DWORD>>& readers)
{
    const bool anyNoticeBadges = badgesOn && !app.noticeBadges.Empty();
    std::map<Messenger, std::vector<DWORD>> messengerPids;
    std::map<Messenger, size_t> unclaimedOwner;
    struct Meta {
        Messenger messenger = Messenger::None;
        std::wstring exe;
        std::vector<DWORD> pids;
    };
    std::vector<Meta> itemMeta;
    itemMeta.reserve(items.size());
    for (size_t i = 0; i < items.size(); ++i) {
        const PinnedApp pin = pinFor(items[i].key);
        if (anyAppBadges)
            items[i].badge = std::max(items[i].badge, BadgeCountForAppItem(app.appBadges, items[i], pin));
        if (anyNoticeBadges)
            items[i].badge = std::max(items[i].badge, app.noticeBadges.CountFor(items[i].key));
        std::wstring exe;
        const Messenger messenger = ItemMessenger(items[i], pin, exe);
        std::vector<DWORD> pids = TaskItemPids(items[i]);
        if (messenger != Messenger::None) {
            auto& bucket = messengerPids[messenger];
            for (DWORD pid : pids)
                if (!ContainsPid(bucket, pid))
                    bucket.push_back(pid);
            if (!unclaimedOwner.contains(messenger) || (!pids.empty() && itemMeta[unclaimedOwner[messenger]].pids.empty()))
                unclaimedOwner[messenger] = i;
        }
        itemMeta.push_back({messenger, std::move(exe), std::move(pids)});
    }
    static const std::vector<DWORD> kNoPids;
    for (size_t i = 0; i < items.size(); ++i) {
        const Messenger m = itemMeta[i].messenger;
        const auto pidsIt = messengerPids.find(m);
        const auto ownerIt = unclaimedOwner.find(m);
        const bool claimUnclaimed = (ownerIt != unclaimedOwner.end() && ownerIt->second == i);
        std::vector<DWORD> read;
        ApplyBarItemStatus(app, items[i], m, itemMeta[i].exe, itemMeta[i].pids, flashing, badgesOn, wechatLive, wechatUnread,
                           pidsIt != messengerPids.end() ? pidsIt->second : kNoPids, claimUnclaimed, read);
        if (!read.empty())
            readers.emplace(items[i].key, std::move(read));
    }
}

// Each window its own icon, in the order the windows came (barCombine off).
std::vector<TaskItem> SplitBarWindows(const std::vector<TaskItem>& items)
{
    static std::unordered_map<HWND, uint64_t> seen;
    static uint64_t next = 0;
    std::erase_if(seen, [](const auto& kv) { return !IsWindow(kv.first); });
    return SplitTaskWindows(
        items, [](HWND w) { return seen.try_emplace(w, ++next).first->second; },
        [](HWND w) {
            wchar_t text[256] = {};
            InternalGetWindowText(w, text, ARRAYSIZE(text)); // never sends WM_GETTEXT: a hung window cannot block
            return std::wstring(text);
        });
}

} // namespace

// The bar's items, lit for attention also where an app's tray icon flashes (QQ and WeChat flash
// theirs for a new message while they sit in the tray, with no window to flash).
int TrayIconBadge(const TrayIcon& icon, std::vector<DWORD>* readers)
{
    if (!icon.trustedIdentity)
        return 0;
    const DWORD pid = icon.OwnerPid();
    const auto messenger = MessengerOfProgram(icon.exe);
    int messages = 0;
    if (messenger == Messenger::WeChat && pid && g_app.wechat && g_app.wechat->ReadingPid(pid)) {
        messages = g_app.wechat->UnreadForPid(pid);
        if (readers && messages > 0)
            readers->push_back(pid);
    } else {
        messages = g_app.messengerBadges.TrayCount(messenger, pid, HasOnlyMessengerTrayIcon(messenger));
    }
    return messages + notice_badges::TrayBadgeCount(g_app.noticeBadges, icon) + g_app.appBadges.Count(BadgeAppOfProgram(icon.exe));
}

// Attention also where an app's tray icon flashes (QQ and WeChat flash theirs for a new message
// while they sit in the tray, with no window to flash), and the unread numbers.
std::vector<TaskItem> BadgedTasks(const std::vector<TaskItem>& all, std::map<std::wstring, std::vector<DWORD>>& readers)
{
    return BadgedTasks(g_app, all, readers, [](const std::wstring& key) { return g_app.tasks->PinFor(key); });
}

std::vector<TaskItem> BadgedTasks(const AppState& app, const std::vector<TaskItem>& all, std::map<std::wstring, std::vector<DWORD>>& readers,
                                  const std::function<PinnedApp(const std::wstring&)>& pinFor)
{
    std::vector<TaskItem> items = all;
    const bool badgesOn = app.displaySettings.barBadges;
    if (!badgesOn) {
        for (TaskItem& t : items)
            t.badge = 0;
    }
    readers.clear();
    const std::vector<FlashingTrayIcon> flashing = app.tray && !IsDevelopmentBuild() ? app.tray->FlashingIcons() : std::vector<FlashingTrayIcon>{};
    const bool wechatLive = badgesOn && app.wechat && app.wechat->Reading();
    const int wechatUnread = wechatLive ? app.wechat->Unread() : 0;
    const bool anyMessengerBadges =
        badgesOn &&
        (wechatUnread > 0 || std::ranges::any_of(std::array{Messenger::WeChat, Messenger::QQ, Messenger::Feishu, Messenger::WeCom, Messenger::DingTalk},
                                                 [&](Messenger m) { return app.messengerBadges.Count(m) > 0; }));
    const bool anyAppBadges = badgesOn && app.appBadges.Any();
    if (!flashing.empty() || anyMessengerBadges || anyAppBadges || (badgesOn && !app.noticeBadges.Empty()))
        ApplyAllBarBadges(app, pinFor, items, flashing, badgesOn, wechatLive, wechatUnread, anyAppBadges, readers);
    return items;
}

// The bar's items.
std::vector<TaskItem> BarItems(const std::vector<TaskItem>* allTasks)
{
    const bool badgesOn = g_app.displaySettings.barBadges;
    const std::vector<TaskItem> items = BadgedTasks(SelectBaseBarItems(allTasks, badgesOn), g_app.wechatReaders);
    QueueBadgeSnapshot();
    if (g_app.displaySettings.barCombine)
        return items;
    return SplitBarWindows(items);
}

void PublishGlassPanel(const GlassPanel& panel)
{
    // Use the bar already capturing this output. Desktop widgets continue
    // sharing the primary renderer's single desktop backdrop.
    Bar* owner = g_app.bar.get();
    if (panel.visible && !panel.desktop && !g_app.secondaryBars.empty()) {
        const HMONITOR monitor = MonitorFromRect(&panel.window, MONITOR_DEFAULTTONEAREST);
        for (const auto& bar : g_app.secondaryBars)
            if (bar->Monitor() == monitor) {
                owner = bar.get();
                break;
            }
    }
    // A popup can move across displays without hiding first.
    ForBars([&](Bar& bar) { bar.SetPanel(panel, &bar == owner); });
}

void SyncDisplayBars(const Settings& s, bool refresh, bool workAreaOnly)
{
    const auto& displays = CachedDisplays(refresh);
    // The main bar follows the pointer, or stands on the first display with a taskbar (it is hidden with none).
    const bool all = s.bar && !BarFollowsPointer(s);
    const std::vector<DisplayInfo> shown = DisplaysShowing(s, displays, &DisplayView::taskbar);
    Settings settings = s;
    if (all) {
        settings.dockDisplayMode = L"fixed";
        settings.dockDisplay = shown.empty() ? std::wstring{} : shown.front().id;
    }
    const std::wstring& mainId = settings.dockDisplay;
    const bool visible = s.bar && (!all || !shown.empty());
    // Hot-plug also runs without a settings change. Hand Explorer back its bar if no target remains.
    if (refresh && !workAreaOnly && s.bar && s.hideTaskbar && g_app.shellReady && visible != g_app.bar->Visible())
        g_app.chrome->SetTaskbarHidden(visible);
    // Keep existing renderers when changing appearance; only retire disconnected or unused bars.
    std::vector<std::unique_ptr<Bar>> retired;
    bool closeActive = false;
    std::erase_if(g_app.secondaryBars, [&](auto& bar) {
        if (all && std::ranges::any_of(shown, [&](const DisplayInfo& d) { return d.id != mainId && d.id == bar->DisplayOverride(); }))
            return false;
        if (g_app.activeBar == bar.get())
            g_app.activeBar = g_app.bar.get(), closeActive = true;
        retired.push_back(std::move(bar));
        return true;
    });
    if (closeActive)
        CloseBarPopups();
    for (const auto& bar : retired)
        g_app.extras->OnBarRetiring(bar.get());
    std::ranges::for_each(retired, [](const auto& bar) { bar->SetVisible(false), bar->DetachInput(), bar->SignalStopRendering(); });
    bool remapPanels = (refresh && !workAreaOnly) || !retired.empty();
    const size_t beforeSlow = g_app.drainingBars.size();
    // During a display notification DXGI may still be waiting on the display
    // change itself. The status timer already reaps detached renderers.
    CollectSlowWithinDeadline(retired, g_app.drainingBars, refresh ? 0 : 200, [](const auto& bar, DWORD ms) { return bar->WaitStopRendering(ms); });
    if (!refresh && g_app.drainingBars.size() > beforeSlow)
        Log(L"core: %zu secondary display renderer(s) slow during removal; draining", g_app.drainingBars.size() - beforeSlow);
    if (all)
        for (const DisplayInfo& display : shown) {
            if (display.id == mainId || std::ranges::any_of(g_app.secondaryBars, [&](const auto& bar) { return bar->DisplayOverride() == display.id; }))
                continue;
            auto bar = std::make_unique<Bar>(g_app.instance, g_app.capturable, display.id);
            ConfigureBar(*bar);
            bar->Apply(settings);
            bar->SetStatus(g_app.lastStatus);
            bar->SetUnread(g_app.notes->Unread()), bar->SetDoNotDisturb(g_app.notes->DoNotDisturb());
            g_app.secondaryBars.push_back(std::move(bar));
            remapPanels = true;
        }
    const auto items = BarItems();
    ForBars([&](Bar& bar) {
        if (refresh)
            bar.RefreshDisplays(workAreaOnly);
        bar.Apply(settings);
        bar.SetItems(items);
        // At sign-in Explorer keeps its taskbar until ApplyShellSettings can take over.
        bar.SetVisible(visible && (!settings.hideTaskbar || g_app.shellReady));
    });
    if (remapPanels)
        Surface::SetGlassHost(PublishGlassPanel);
    if (!workAreaOnly)
        SyncMenuBars(settings, refresh);
    SyncWidgetBars();
    g_app.widgets->SetEnabled(settings.widgets);
    SyncMonitorCapsules();
    SyncSecondTray();
    SyncWidgetBars();
    SyncDesktopBackdropPause();
    g_app.notes->PanelsChanged();
    SyncDesktopDropBars();
}

RECT CapsuleWorkArea(HMONITOR monitor, const MONITORINFO& info)
{
    RECT work = info.rcWork;
    // The Dock and menu bar can both reserve the top edge. Restore in work-boundary
    // order, regardless of which of the two Explorer granted the innermost strip.
    RECT previous;
    do {
        previous = work;
        ForBars([&](const Bar& bar) { bar.RestoreAppBarWorkArea(monitor, info.rcMonitor, work); });
        ForMenuBars([&](const MenuBar& bar) { bar.RestoreAppBarWorkArea(monitor, info.rcMonitor, work); });
    } while (!EqualRect(&previous, &work));
    return work;
}

void SyncMonitorCapsules()
{
    QueueSecondTraySync(); // it steps aside and comes back with the capsule (foreground, full screen)
    const Settings& s = g_app.displaySettings;
    if (!g_app.widgets)
        return;
    if (!s.monitorCapsule || s.monitorCapsuleItems == 0 || g_app.gamePause.paused) {
        g_app.widgets->SetCapsuleWindows({});
        g_app.monitorCapsules.clear();
        return;
    }
    const auto& displays = CachedDisplays();
    auto placement = g_app.widgets->CapsulePlacement(s);
    if (g_app.server) {
        const auto saved = g_app.server->Saved();
        if (s.monitorCapsuleDisplayMode != saved.monitorCapsuleDisplayMode || s.monitorCapsuleDisplay != saved.monitorCapsuleDisplay) {
            placement.displayMode = s.monitorCapsuleDisplayMode;
            placement.display = s.monitorCapsuleDisplay;
        }
    }
    const HMONITOR fixed = placement.displayMode == L"fixed" ? ResolveDisplay(displays, placement.display) : nullptr;
    const auto selected = [&](const DisplayInfo& d) { return placement.displayMode == L"all" || (fixed ? d.monitor == fixed : d.primary); };
    std::erase_if(g_app.monitorCapsules, [&](const auto& capsule) {
        return std::ranges::none_of(displays, [&](const DisplayInfo& d) { return d.monitor == capsule->monitor && selected(d); });
    });
    const auto fullscreen =
        WidgetFullscreenDisplays(displays, placement.alwaysOnTop, s.autoHide != L"never" || s.barFullscreenHide, FullScreenInFront, ExclusiveD3dInFront);
    std::vector<std::pair<HMONITOR, HWND>> desktopCapsules;
    const auto sample = SystemTelemetry::Shared().TryLatest();
    for (const auto& d : displays) {
        if (!selected(d))
            continue;
        auto it = std::ranges::find_if(g_app.monitorCapsules, [&](const auto& capsule) { return capsule->monitor == d.monitor; });
        if (it == g_app.monitorCapsules.end()) {
            auto capsule = std::make_unique<MonitorCapsule>(g_app.instance);
            capsule->monitor = d.monitor;
            capsule->onRefresh = [] { PostMessageW(g_app.host, WM_MONITOR_CAPSULE_REFRESH, 0, 0); };
            capsule->onMenu = [monitor = d.monitor](POINT at) {
                auto& widgets = *g_app.widgets;
                const auto state = widgets.CapsulePlacement(g_app.userSettings);
                widgets.CapsuleMenu(at, g_app.displaySettings.monitorCapsuleRows == L"double", state.alwaysOnTop,
                                    [monitor](DesktopWidgets::CapsuleCommand command) {
                                        using C = DesktopWidgets::CapsuleCommand;
                                        if (command == C::Add) {
                                            OpenSettingsForWidgetDisplay(monitor);
                                        } else if (command == C::Topmost || command == C::Reset) {
                                            auto state = g_app.widgets->CapsulePlacement(g_app.userSettings);
                                            if (command == C::Topmost)
                                                state.alwaysOnTop = !state.alwaysOnTop;
                                            else {
                                                state.anchor = {};
                                                if (g_app.server)
                                                    g_app.server->Modify([](Settings& settings) {
                                                        settings.monitorCapsuleCorner = L"left";
                                                        settings.monitorCapsuleVertical = L"bottom";
                                                        settings.monitorCapsuleX = settings.monitorCapsuleY = 0;
                                                    });
                                            }
                                            g_app.widgets->SetCapsulePlacement(std::move(state));
                                            PostMessageW(g_app.host, WM_MONITOR_CAPSULE_REFRESH, 0, 0);
                                        } else if (g_app.server) {
                                            g_app.server->Modify([command](Settings& settings) {
                                                if (command == C::Single || command == C::Double)
                                                    settings.monitorCapsuleRows = command == C::Single ? L"single" : L"double";
                                                else if (command == C::Remove)
                                                    settings.monitorCapsule = false;
                                            });
                                        }
                                    });
            };
            capsule->onPlace = [](MonitorPosition position) {
                auto state = g_app.widgets->CapsulePlacement(g_app.userSettings);
                state.anchor = position;
                g_app.widgets->SetCapsulePlacement(std::move(state));
                if (g_app.server)
                    g_app.server->Modify([position](Settings& settings) {
                        settings.monitorCapsuleCorner = position.right ? L"right" : L"left";
                        settings.monitorCapsuleVertical = position.top ? L"top" : L"bottom";
                        settings.monitorCapsuleX = position.x;
                        settings.monitorCapsuleY = position.y;
                    });
                PostMessageW(g_app.host, WM_MONITOR_CAPSULE_REFRESH, 0, 0);
                return true;
            };
            it = g_app.monitorCapsules.insert(it, std::move(capsule));
        }
        MONITORINFO info{sizeof(info)};
        if (!GetMonitorInfoW(d.monitor, &info))
            continue;
        UINT dpi = 96, dpiY = 96;
        GetDpiForMonitor(d.monitor, MDT_EFFECTIVE_DPI, &dpi, &dpiY);
        RECT dock{};
        if (s.bar)
            ForBars([&](Bar& bar) {
                if (bar.Monitor() == d.monitor)
                    dock = bar.BarRect();
            });
        RECT menuBar{};
        ForMenuBars([&](const MenuBar& bar) {
            if (bar.On() && bar.Monitor() == d.monitor)
                menuBar = bar.BarRect();
        });
        const bool covered = std::ranges::find(fullscreen, d.monitor) != fullscreen.end();
        (*it)->Update(CapsuleWorkArea(d.monitor, info), dock, menuBar, dpi, s, placement.anchor, placement.alwaysOnTop, covered,
                      g_app.widgets->GridRects(d.monitor), sample);
        if (!placement.alwaysOnTop && (*it)->Visible())
            desktopCapsules.emplace_back(d.monitor, (*it)->Hwnd());
    }
    g_app.widgets->SetCapsuleWindows(std::move(desktopCapsules));
}

void SyncDesktopDropBars()
{
    if (!g_app.desktopAgent || !g_app.bar || g_app.desktopAgentStopping.load())
        return;
    std::vector<AgentBarRect> bars;
    ForBars([&](Bar& bar) {
        const RECT r = bar.DropBarRect();
        if (!IsRectEmpty(&r))
            bars.push_back({bar.DropBarId(), r, true});
    });
    g_app.desktopAgent->SyncDropBars(bars);
}

bool RebindDisplaySetupIfNeeded(Settings* targetSettings, bool refreshDisplays)
{
    Settings& target = targetSettings ? *targetSettings : g_app.displaySettings;
    const auto& displays = CachedDisplays(refreshDisplays);
    std::vector<std::pair<std::wstring, std::wstring>> rebound;
    if (!RebindDisplaySettings(target, displays, &rebound))
        return false;
    for (const auto& [oldId, newId] : rebound)
        Log(L"core: display setup rebound %s -> %s", oldId.c_str(), newId.c_str());
    if (&target != &g_app.displaySettings)
        ApplyDisplayIdRebinds(g_app.displaySettings, rebound);
    ApplyDisplayIdRebinds(g_app.userSettings, rebound);
    if (g_app.server)
        g_app.server->Modify([rebound](Settings& s) { ApplyDisplayIdRebinds(s, rebound); });
    return true;
}

void UpdateDesktopMonitor(bool notify)
{
    const auto& displays = CachedDisplays();
    g_app.stage->SyncDisplays(displays, true);
    const auto& s = g_app.displaySettings;
    g_app.widgets->SetDisplays(BuildWidgetDisplays(s, displays), WidgetLayoutDisplayId(s, displays), true, true);
    if (notify)
        g_app.notes->PanelsChanged();
}

} // namespace atrium
