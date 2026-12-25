using System.Globalization;
using System.Text.Json.Nodes;

namespace Atrium.Settings;

internal sealed partial class BarSettings
{
    public JsonObject ToJson()
    {
        var o = new JsonObject
        {
            ["version"] = CurrentVersion,
            ["preset"] = Preset,
            ["transparency"] = Transparency,
            ["cornerRadius"] = CornerRadius,
            ["blur"] = Blur,
            ["refraction"] = Refraction,
            ["edge"] = Edge,
            ["dispersion"] = Dispersion,
            ["highlight"] = Highlight,
            ["shadow"] = Shadow,
            ["tint"] = "#" + Tint.ToString("X6", CultureInfo.InvariantCulture),
            ["width"] = Width,
            ["height"] = Height,
            ["margin"] = Margin,
            ["iconSize"] = IconSize,
            ["iconSpacing"] = IconSpacing,
            ["statusSpacing"] = StatusSpacing,
            ["groupSpacing"] = GroupSpacing,
            ["magnify"] = Magnify,
            ["hoverRise"] = HoverRise,
            ["riseNear"] = RiseNear,
            ["magnifyNear"] = MagnifyNear,
            ["nearEnter"] = NearEnter,
            ["nearLeave"] = NearLeave,
            ["showClock"] = ShowClock,
            ["showClockSeconds"] = ShowClockSeconds,
            ["showTray"] = ShowTray,
            ["mergePinnedTrayTasks"] = MergePinnedTrayTasks,
            ["trayHost"] = TrayHost,
            ["showStart"] = ShowStart,
            ["startTray"] = StartTray,
            ["startStatus"] = StartStatus,
            ["startCentered"] = StartCentered,
            ["startWithBar"] = StartWithBar,
            ["startHideLabels"] = StartHideLabels,
            ["showStatus"] = ShowStatus,
            ["showNotifications"] = ShowNotifications,
            ["showDesktop"] = ShowDesktop,
            ["autoWidth"] = AutoWidth,
            ["showRunning"] = ShowRunning,
            ["barCombine"] = BarCombine,
            ["launchpad"] = Launchpad,
            ["showLaunchpad"] = ShowLaunchpad,
            ["launchpadMaterial"] = LaunchpadMaterial,
            ["launchpadLayout"] = LaunchpadLayout,
            ["launchpadShortcut"] = LaunchpadShortcut,
            ["launchpadHideLabels"] = LaunchpadHideLabels,
            ["spotlight"] = Spotlight,
            ["showSpotlight"] = ShowSpotlight,
            ["spotlightWsl"] = SpotlightWsl,
            ["spotlightShortcut"] = SpotlightShortcut,
            ["sidebar"] = Sidebar,
            ["sidebarOnLeft"] = SidebarOnLeft,
            ["sidebarClipboard"] = SidebarClipboard,
            ["sidebarRecent"] = SidebarRecent,
            ["sidebarShelf"] = SidebarShelf,
            ["sidebarShortcut"] = SidebarShortcut,
            ["sidebarClipboardSource"] = SidebarClipboardSource,
            ["sidebarClipboardLimit"] = SidebarClipboardLimit,
            ["sidebarClipboardPaused"] = SidebarClipboardPaused,
            ["sidebarRecentLimit"] = SidebarRecentLimit,
            ["iconPack"] = IconPack,
            ["showNowPlaying"] = ShowNowPlaying,
            ["nowPlayingShowPaused"] = NowPlayingShowPaused,
            ["nowPlayingOpenOnHover"] = NowPlayingOpenOnHover,
            ["nowPlayingMotion"] = NowPlayingMotion,
            ["nowPlayingRhythm"] = NowPlayingRhythm,
            ["nowPlayingAppMode"] = NowPlayingAppMode,
            ["nowPlayingLyrics"] = NowPlayingLyrics,
            ["desktopLyrics"] = DesktopLyrics,
            ["desktopLyricsLocked"] = DesktopLyricsLocked,
            ["desktopLyricsTranslation"] = DesktopLyricsTranslation,
            ["desktopLyricsSize"] = DesktopLyricsSize,
            ["desktopLyricsStyle"] = DesktopLyricsStyle,
            ["desktopLyricsFont"] = DesktopLyricsFont,
            ["desktopLyricsImmersive"] = DesktopLyricsImmersive,
            ["desktopLyricsX"] = (double)DesktopLyricsX,
            ["desktopLyricsY"] = (double)DesktopLyricsY,
            ["desktopLyricsDisplay"] = DesktopLyricsDisplay,
            ["showFolderStacks"] = ShowFolderStacks,
            ["folderStackLayout"] = FolderStackLayout,
            ["folderStackMax"] = (double)FolderStackMax, // as the other numbers: read back as a double in memory too
            ["textColor"] = TextColor,
            ["language"] = Language,
            ["autoHide"] = AutoHide,
            ["barDodge"] = BarDodge,
            ["barReserve"] = BarReserve,
            ["barFullscreenHide"] = BarFullscreenHide,
            ["desktopIconsAvoid"] = DesktopIconsAvoid,
            ["barEdge"] = BarEdge,
            ["statusStyle"] = StatusStyle,
            ["menuBar"] = MenuBar,
            ["menuBarAutoHide"] = MenuBarAutoHide,
            ["menuBarDodge"] = MenuBarDodge,
            ["menuBarFullscreenHide"] = MenuBarFullscreenHide,
            ["menuBarMonochrome"] = MenuBarMonochrome,
            ["menuBarStyle"] = MenuBarStyle,
            ["monitorCapsule"] = MonitorCapsule,
            ["monitorCapsuleCorner"] = MonitorCapsuleCorner,
            ["monitorCapsuleVertical"] = MonitorCapsuleVertical,
            ["monitorCapsuleDisplayMode"] = MonitorCapsuleDisplayMode,
            ["monitorCapsuleDisplay"] = MonitorCapsuleDisplay,
            ["monitorCapsuleX"] = MonitorCapsuleX,
            ["monitorCapsuleY"] = MonitorCapsuleY,
            ["monitorCapsuleItems"] = (double)MonitorCapsuleItems,
            ["monitorCapsuleNetworkAdapter"] = MonitorCapsuleNetworkAdapter,
            ["monitorCapsuleNetworkUnit"] = MonitorCapsuleNetworkUnit,
            ["monitorCapsuleFontSize"] = MonitorCapsuleFontSize,
            ["monitorCapsulePadding"] = MonitorCapsulePadding,
            ["monitorCapsuleHeight"] = MonitorCapsuleHeight,
            ["monitorCapsuleLayout"] = MonitorCapsuleLayout,
            ["monitorCapsuleInk"] = MonitorCapsuleInk,
            ["monitorCapsuleInkColor"] = (double)MonitorCapsuleInkColor,
            ["monitorCapsuleThresholds"] = MonitorCapsuleThresholds,
            ["monitorCapsuleNormalColor"] = (double)MonitorCapsuleNormalColor,
            ["monitorCapsuleWarningColor"] = (double)MonitorCapsuleWarningColor,
            ["monitorCapsuleCriticalColor"] = (double)MonitorCapsuleCriticalColor,
            ["monitorCapsuleLoadWarning"] = MonitorCapsuleLoadWarning,
            ["monitorCapsuleLoadCritical"] = MonitorCapsuleLoadCritical,
            ["monitorCapsuleTemperatureWarning"] = MonitorCapsuleTemperatureWarning,
            ["monitorCapsuleTemperatureCritical"] = MonitorCapsuleTemperatureCritical,
            ["monitorCapsuleDiskWarning"] = MonitorCapsuleDiskWarning,
            ["monitorCapsuleDiskCritical"] = MonitorCapsuleDiskCritical,
            ["monitorCapsuleUploadWarning"] = MonitorCapsuleUploadWarning,
            ["monitorCapsuleUploadCritical"] = MonitorCapsuleUploadCritical,
            ["monitorCapsuleDownloadWarning"] = MonitorCapsuleDownloadWarning,
            ["monitorCapsuleDownloadCritical"] = MonitorCapsuleDownloadCritical,
            ["monitorCapsuleRows"] = MonitorCapsuleRows,
            ["monitorCapsuleRowBreak"] = MonitorCapsuleRowBreak,
            ["dockDisplayMode"] = DockDisplayMode,
            ["dockDisplayDelay"] = DockDisplayDelay,
            ["dockDisplay"] = DockDisplay,
            ["desktopDisplay"] = DesktopDisplay,
            ["taskbarApps"] = TaskbarApps,
            ["taskbarRightPrimaryOnly"] = TaskbarRightPrimaryOnly,
            ["windowsContextMenu"] = WindowsContextMenu,
            ["clickWindowPicker"] = ClickWindowPicker,
            ["taskbarAppVolume"] = TaskbarAppVolume,
            ["taskbarAppVolumeStep"] = TaskbarAppVolumeStep,
            ["touchGestures"] = TouchGestures,
            ["notifyTimeout"] = NotifyTimeout,
            ["notifyAlways"] = NotifyAlways,
            ["notifyPlacement"] = NotifyPlacement,
            ["notifyHideBody"] = NotifyHideBody,
            ["notifyShowIcon"] = NotifyShowIcon,
            ["notifyFullscreen"] = NotifyFullscreen,
            ["imeStatus"] = ImeStatus,
            ["imeBubble"] = ImeBubble,
            ["imeBubbleWithBar"] = ImeBubbleWithBar,
            ["notifyListener"] = NotifyListener,
            ["notifyWeChat"] = NotifyWeChat,
            ["wechatBlockOfficial"] = WeChatBlockOfficial,
            ["wechatReadDb"] = WeChatReadDb,
            ["notifyFeishu"] = NotifyFeishu,
            ["notifyKiki"] = NotifyKiki,
            ["notifyQQ"] = NotifyQQ,
            ["notifyWeCom"] = NotifyWeCom,
            ["notifyDingTalk"] = NotifyDingTalk,
            ["attentionLight"] = AttentionLight,
            ["attentionBounce"] = AttentionBounce,
            ["moonrise"] = Moonrise,
            ["moonriseGameHide"] = MoonriseGameHide,
            ["moonClickThrough"] = MoonClickThrough,
            ["moonNoAutoFall"] = MoonNoAutoFall,
            ["moonQuality"] = MoonQuality,
            ["moonEdge"] = MoonEdge,
            ["barBadges"] = BarBadges,
            ["bar"] = Bar,
            ["widgets"] = Widgets,
            ["widgetDisplayMode"] = WidgetDisplayMode,
            ["widgetsOnRight"] = WidgetsOnRight,
            ["widgetBackdrop"] = WidgetBackdrop,
            ["stageManager"] = StageManager,
            ["stageDisplayMode"] = StageDisplayMode,
            ["stageOnRight"] = StageOnRight,
            ["stageOuterEdge"] = StageOuterEdge,
            ["stageAutoHide"] = StageAutoHide,
            ["stageMinimize"] = StageMinimize,
            ["stageDragMerge"] = StageDragMerge,
            ["stageAvoid"] = StageAvoid,
            ["stageCloseButton"] = StageCloseButton,
            ["stageScrollWrap"] = StageScrollWrap,
            ["stageNotFullscreen"] = StageNotFullscreen,
            ["widgetAlwaysOnTop"] = WidgetAlwaysOnTop,
            ["widgetMaterial"] = WidgetMaterial,
            ["widgetLocationMode"] = WidgetLocationMode,
            ["widgetLocationCountry"] = WidgetLocationCountry,
            ["widgetLocationRegion"] = WidgetLocationRegion,
            ["widgetLocationCity"] = WidgetLocationCity,
            ["widgetLocationCoords"] = WidgetLocationCoords,
            ["widgetLocationTimezone"] = WidgetLocationTimezone,
            ["hideTaskbar"] = HideTaskbar,
            ["hideTaskbarKeepWindow"] = HideTaskbarKeepWindow,
            ["genieMinimize"] = GenieMinimize,
            ["genieSpeed"] = GenieSpeed,
            ["windowPeek"] = WindowPeek,
            ["hideBanners"] = HideBanners,
            ["remoteVisible"] = RemoteVisible,
            ["remoteAuto"] = RemoteAuto,
            ["pauseDuringGames"] = PauseDuringGames,
            ["winKeyStart"] = WinKeyStart,
            ["winNumbers"] = WinNumbers,
            ["startOnLogin"] = StartOnLogin,
            ["startupMode"] = StartupMode,
            ["autoUpdate"] = AutoUpdate,
        };
        static JsonArray ToStringArray(List<string> list)
        {
            var array = new JsonArray();
            foreach (string item in list)
                array.Add(item);
            return array;
        }
        o["stageExcluded"] = ToStringArray(StageExcluded);
        o["nowPlayingApps"] = ToStringArray(NowPlayingApps);
        o["folderStacks"] = ToStringArray(FolderStacks);
        o["folderStackFiles"] = ToStringArray(FolderStackFiles);
        o["controlRows"] = ToStringArray(ControlRows);
        o["controlButtonSize"] = (double)ControlButtonSize; // as the other numbers: read back as a double in memory too
        o["monitorCapsuleOrder"] = ToStringArray(MonitorCapsuleOrder);
        o["monitorCapsuleLabels"] = ToStringArray(MonitorCapsuleLabels);
        o["monitorCapsuleUnits"] = ToStringArray(MonitorCapsuleUnits);
        o["dockRightOrder"] = ToStringArray(DockRightOrder);
        o["menuBarItems"] = ToStringArray(MenuBarItems);
        if (StartSize.Length > 0)
            o["startSize"] = StartSize;
        if (StartIcon.Length > 0)
            o["startIcon"] = StartIcon;
        if (Pins != null) o["pins"] = PinsJson(Pins);
        if (Displays != null) o["displays"] = DisplaysJson(Displays);
        o["menuBarApps"] = PinsJson(MenuBarApps);
        o["menuBarAppsRunningOnly"] = MenuBarAppsRunningOnly;
        o["trayPins"] = PinsJson(TrayPins, trayPins: true);
        o["trayHiddenOrder"] = PinsJson(TrayHiddenOrder, trayPins: true);
        o["secondTrayPins"] = PinsJson(SecondTrayPins, trayPins: true);
        o["secondTray"] = SecondTray;
        o["secondTrayVertical"] = SecondTrayVertical;
        o["secondTrayDisplay"] = SecondTrayDisplay;
        o["secondTrayX"] = (double)SecondTrayX;
        o["secondTrayY"] = (double)SecondTrayY;
        o["secondTrayLength"] = SecondTrayLength;
        o["secondTrayBreadth"] = SecondTrayBreadth;
        o["secondTrayIconSize"] = SecondTrayIconSize;
        o["secondTrayIconSpacing"] = SecondTrayIconSpacing;
        o["secondTrayCornerRadius"] = SecondTrayCornerRadius;
        // Every surface's key, null while it takes the global material (a patch then says so too).
        for (int i = 1; i < MaterialKeys.Length; i++)
            o[MaterialKeys[i]!] = Materials[i] is { } m ? MaterialJson(m) : null;
        return o;
    }

    private static JsonObject MaterialJson(GlassMaterial m) => new()
    {
        ["preset"] = m.Preset,
        ["transparency"] = m.Transparency,
        ["blur"] = m.Blur,
        ["refraction"] = m.Refraction,
        ["edge"] = m.Edge,
        ["dispersion"] = m.Dispersion,
        ["highlight"] = m.Highlight,
        ["shadow"] = m.Shadow,
        ["tint"] = "#" + m.Tint.ToString("X6", CultureInfo.InvariantCulture),
    };

    private static bool TryReadTint(JsonObject? o, out uint tint)
    {
        tint = 0;
        return o?["tint"] is JsonValue t && t.TryGetValue(out string? ts) && ts is { Length: 7 } && ts[0] == '#' &&
               ts.Skip(1).All(char.IsAsciiHexDigit) &&
               uint.TryParse(ts.AsSpan(1), NumberStyles.HexNumber, CultureInfo.InvariantCulture, out tint);
    }

    // A surface's own material: an object (its missing values the global material's), null (none: the
    // global one), anything else or no key keeps `fallback`'s. Clamped to the global material's ranges.
    private static void ReadMaterialsJson(JsonObject? o, BarSettings s, BarSettings f)
    {
        for (int i = 1; i < MaterialKeys.Length; i++)
        {
            string key = MaterialKeys[i]!;
            s.Materials[i] = f.Materials[i];
            if (o == null || !o.TryGetPropertyValue(key, out var node)) continue;
            if (node == null) { s.Materials[i] = null; continue; }
            if (node is not JsonObject m) continue;
            var g = s.GlobalMaterial;
            double Num(string k, double d) => m[k] is JsonValue v && v.TryGetValue(out double x) && double.IsFinite(x) ? x : d;
            string preset = m["preset"] is JsonValue pv && pv.TryGetValue(out string? p) && p != null ? p : g.Preset;
            s.Materials[i] = new GlassMaterial(
                preset is "liquid" or "frosted" ? preset : "custom",
                Math.Clamp(Num("transparency", g.Transparency), 0, 1),
                Math.Clamp(Num("blur", g.Blur), 0, 1),
                Math.Clamp(Num("refraction", g.Refraction), 0, 60),
                Math.Clamp(Num("edge", g.Edge), 1, 80),
                Math.Clamp(Num("dispersion", g.Dispersion), 0, 0.5),
                Math.Clamp(Num("highlight", g.Highlight), 0, 1),
                Math.Clamp(Num("shadow", g.Shadow), 0, 1),
                (TryReadTint(m, out uint tint) ? tint : g.Tint) & 0xFFFFFFu);
        }
    }

    // Only what was chosen for a display.
    private static JsonArray DisplaysJson(IEnumerable<DisplaySetup> displays)
    {
        var list = new JsonArray();
        foreach (var d in displays)
        {
            var o = new JsonObject { ["id"] = d.Id };
            foreach (var (key, on) in new[] { ("taskbar", d.Taskbar), ("right", d.Right), ("menuBar", d.MenuBar), ("sidebar", d.Sidebar),
                                              ("sidebarOnLeft", d.SidebarOnLeft), ("stage", d.Stage),
                                              ("stageRight", d.StageRight), ("widgets", d.Widgets),
                                              ("widgetsOnRight", d.WidgetsOnRight) })
            {
                if (on is bool value) o[key] = value;
            }
            if (d.BarEdge.Length > 0) o["barEdge"] = d.BarEdge;
            if (d.Apps.Length > 0) o["apps"] = d.Apps;
            list.Add(o);
        }
        return list;
    }

    private static List<DisplaySetup> ReadDisplays(JsonArray list)
    {
        var displays = new List<DisplaySetup>();
        foreach (var o in list.OfType<JsonObject>())
        {
            bool? Flag(string key) => o[key] is JsonValue v && v.TryGetValue(out bool on) ? on : null;
            string Text(string key) => o[key] is JsonValue v && v.TryGetValue(out string? s) ? s ?? "" : "";
            string id = Text("id");
            if (id.Length == 0 || displays.Any(d => d.Id == id)) continue;
            string edge = Text("barEdge"), apps = Text("apps");
            displays.Add(new(id)
            {
                Taskbar = Flag("taskbar"),
                Right = Flag("right"),
                MenuBar = Flag("menuBar"),
                Sidebar = Flag("sidebar"),
                SidebarOnLeft = Flag("sidebarOnLeft"),
                Stage = Flag("stage"),
                StageRight = Flag("stageRight"),
                Widgets = Flag("widgets"),
                WidgetsOnRight = Flag("widgetsOnRight"),
                BarEdge = edge is "bottom" or "top" or "left" or "right" ? edge : "",
                Apps = apps is "window" or "all" ? apps : "",
            });
            if (displays.Count == 32) break;
        }
        return displays;
    }

    private static JsonArray PinsJson(IEnumerable<PinnedApp> pins, bool trayPins = false)
    {
        var a = new JsonArray();
        foreach (var p in pins)
        {
            var pin = new JsonObject { ["name"] = p.Name, ["path"] = p.Path, ["args"] = p.Args, ["aumid"] = p.Aumid };
            if (p.MultipleWindows is bool multiple) pin["multipleWindows"] = multiple;
            if (trayPins && p.TrayGuid.Length > 0) pin["trayGuid"] = p.TrayGuid;
            a.Add(pin);
        }
        return a;
    }

    // Only tray pins may use a GUID without a launch path or AUMID.
    private static List<PinnedApp> ReadPins(JsonArray arr, bool trayPins = false)
    {
        var pins = new List<PinnedApp>();
        foreach (var node in arr)
        {
            if (node is not JsonObject e) continue;
            string PinStr(string k) => e[k] is JsonValue v && v.TryGetValue(out string? x) && x != null ? x : "";
            bool? multiple = e["multipleWindows"] is JsonValue flag && flag.TryGetValue(out bool value) ? value : null;
            string trayGuid = "";
            if (trayPins && e.ContainsKey("trayGuid"))
            {
                string storedGuid = PinStr("trayGuid");
                if (storedGuid.Length != 38 || !Guid.TryParseExact(storedGuid, "B", out var guid) || guid == Guid.Empty) continue;
                string canonical = guid.ToString("B");
                // Keep only the canonical lowercase B form; do not normalize persisted input.
                if (!string.Equals(storedGuid, canonical, StringComparison.Ordinal)) continue;
                trayGuid = canonical;
            }
            var pin = new PinnedApp(PinStr("name"), PinStr("path"), PinStr("args"), PinStr("aumid"), multiple, trayGuid);
            if (pin.Path.Length > 0 || pin.Aumid.Length > 0 || trayGuid.Length > 0) pins.Add(pin);
        }
        return pins;
    }

    // Missing or malformed keys keep the values of `fallback`.
    public static BarSettings FromJson(JsonObject? o, BarSettings fallback)
    {
        var s = new BarSettings();
        var f = fallback;
        double Num(string k, double d) => o?[k] is JsonValue v && v.TryGetValue(out double x) && double.IsFinite(x) ? x : d;
        string Str(string key, string value) => o?[key] is JsonValue v && v.TryGetValue(out string? text) && text != null ? text : value;
        string preset = Str("preset", f.Preset);
        s.Preset = preset is "liquid" or "frosted" ? preset : "custom";
        s.Transparency = Math.Clamp(Num("transparency", f.Transparency), 0, 1);
        s.CornerRadius = Math.Clamp(Num("cornerRadius", f.CornerRadius), 0, 200);
        s.Blur = Math.Clamp(Num("blur", f.Blur), 0, 1);
        s.Refraction = Math.Clamp(Num("refraction", f.Refraction), 0, 60);
        s.Edge = Math.Clamp(Num("edge", f.Edge), 1, 80);
        s.Dispersion = Math.Clamp(Num("dispersion", f.Dispersion), 0, 0.5);
        s.Highlight = Math.Clamp(Num("highlight", f.Highlight), 0, 1);
        s.Shadow = Math.Clamp(Num("shadow", f.Shadow), 0, 1);
        s.Width = Math.Clamp(Num("width", f.Width), 200, 8000);
        s.Height = Math.Clamp(Num("height", f.Height), 32, 160);
        s.Margin = Math.Clamp(Num("margin", f.Margin), 0, 400);
        s.IconSize = Math.Clamp(Num("iconSize", f.IconSize), 16, 64);
        s.IconSpacing = Math.Clamp(Num("iconSpacing", f.IconSpacing), 2, 40);
        s.GroupSpacing = Math.Clamp(Num("groupSpacing", f.GroupSpacing), 0, 40);
        s.StatusSpacing = Math.Clamp(Num("statusSpacing", f.StatusSpacing), 0, 40);
        s.Magnify = Math.Clamp(Num("magnify", f.Magnify), 1, 2);
        s.Tint = (TryReadTint(o, out uint tint) ? tint : f.Tint) & 0xFFFFFFu;
        ReadMaterialsJson(o, s, f); // after the global material: theirs start from it

        bool Flag(string k, bool d) => o?[k] is JsonValue v && v.TryGetValue(out bool b) ? b : d;
        s.HoverRise = Flag("hoverRise", f.HoverRise);
        s.RiseNear = Flag("riseNear", f.RiseNear);
        s.MagnifyNear = Flag("magnifyNear", f.MagnifyNear);
        s.NearEnter = Math.Clamp(Num("nearEnter", f.NearEnter), 2, 160);
        s.NearLeave = Math.Clamp(Num("nearLeave", f.NearLeave), 2, 200);
        s.ShowClock = Flag("showClock", f.ShowClock);
        s.ShowClockSeconds = Flag("showClockSeconds", f.ShowClockSeconds);
        s.ShowTray = Flag("showTray", f.ShowTray);
        s.MergePinnedTrayTasks = Flag("mergePinnedTrayTasks", f.MergePinnedTrayTasks);
        s.TrayHost = Flag("trayHost", f.TrayHost);
        s.ShowStart = Flag("showStart", f.ShowStart);
        s.StartTray = Flag("startTray", f.StartTray);
        s.StartStatus = Flag("startStatus", f.StartStatus);
        s.StartCentered = Flag("startCentered", f.StartCentered);
        s.StartWithBar = Flag("startWithBar", f.StartWithBar);
        s.StartHideLabels = Flag("startHideLabels", f.StartHideLabels);
        string startSize = Str("startSize", f.StartSize);
        s.StartSize = startSize is "small" or "medium" or "large" or "xlarge" ? startSize : "";
        string startIcon = Str("startIcon", f.StartIcon);
        s.StartIcon = startIcon is "small" or "medium" or "large" or "xlarge" ? startIcon : "";
        s.ShowStatus = Flag("showStatus", f.ShowStatus);
        s.ShowNotifications = Flag("showNotifications", f.ShowNotifications);
        s.ShowDesktop = Flag("showDesktop", f.ShowDesktop);
        s.AutoWidth = Flag("autoWidth", f.AutoWidth);
        s.ShowRunning = Flag("showRunning", f.ShowRunning);
        s.BarCombine = Flag("barCombine", f.BarCombine);
        s.NotifyTimeout = Math.Clamp(Num("notifyTimeout", f.NotifyTimeout), 3, 30);
        s.NotifyAlways = Flag("notifyAlways", f.NotifyAlways);
        s.NotifyHideBody = Flag("notifyHideBody", f.NotifyHideBody);
        s.NotifyShowIcon = Flag("notifyShowIcon", f.NotifyShowIcon);
        s.NotifyFullscreen = Flag("notifyFullscreen", f.NotifyFullscreen);
        s.ImeStatus = Flag("imeStatus", f.ImeStatus);
        s.ImeBubble = Flag("imeBubble", f.ImeBubble);
        s.ImeBubbleWithBar = Flag("imeBubbleWithBar", f.ImeBubbleWithBar);
        // Version 1 files saved the old default (off): from version 2 it is on (as in the core).
        bool v1 = o?["version"] is JsonValue ver && ver.TryGetValue(out double vn) && vn < 2;
        s.NotifyListener = v1 ? f.NotifyListener : Flag("notifyListener", f.NotifyListener);
        s.NotifyWeChat = Flag("notifyWeChat", f.NotifyWeChat);
        s.WeChatBlockOfficial = Flag("wechatBlockOfficial", f.WeChatBlockOfficial);
        s.WeChatReadDb = Flag("wechatReadDb", f.WeChatReadDb);
        s.NotifyFeishu = Flag("notifyFeishu", f.NotifyFeishu);
        s.NotifyKiki = Flag("notifyKiki", f.NotifyKiki);
        s.NotifyQQ = Flag("notifyQQ", f.NotifyQQ);
        s.NotifyWeCom = Flag("notifyWeCom", f.NotifyWeCom);
        s.NotifyDingTalk = Flag("notifyDingTalk", f.NotifyDingTalk);
        s.AttentionLight = Flag("attentionLight", f.AttentionLight);
        s.AttentionBounce = Flag("attentionBounce", f.AttentionBounce);
        s.Moonrise = Flag("moonrise", f.Moonrise);
        s.MoonriseGameHide = Flag("moonriseGameHide", f.MoonriseGameHide);
        s.MoonClickThrough = Flag("moonClickThrough", f.MoonClickThrough);
        s.MoonNoAutoFall = Flag("moonNoAutoFall", f.MoonNoAutoFall);
        string moonQuality = Str("moonQuality", f.MoonQuality);
        s.MoonQuality = moonQuality is "best" or "none" ? moonQuality : "balanced";
        s.MoonEdge = Str("moonEdge", f.MoonEdge) == "bottom" ? "bottom" : "dock";
        s.BarBadges = Flag("barBadges", f.BarBadges);
        s.Bar = Flag("bar", f.Bar);
        s.Widgets = Flag("widgets", f.Widgets);
        string widgetDisplayMode = Str("widgetDisplayMode", f.WidgetDisplayMode);
        s.WidgetDisplayMode = widgetDisplayMode == "desktop" ? "desktop" : "all";
        s.WidgetsOnRight = Flag("widgetsOnRight", f.WidgetsOnRight);
        string widgetBackdrop = Str("widgetBackdrop", f.WidgetBackdrop);
        s.WidgetBackdrop = widgetBackdrop == "wallpaper" ? "wallpaper" : "desktop";
        s.StageManager = Flag("stageManager", f.StageManager);
        string stageDisplayMode = Str("stageDisplayMode", f.StageDisplayMode);
        s.StageDisplayMode = stageDisplayMode == "all" ? "all" : "desktop";
        s.StageOnRight = Flag("stageOnRight", f.StageOnRight);
        s.StageOuterEdge = Flag("stageOuterEdge", f.StageOuterEdge);
        s.StageAutoHide = Flag("stageAutoHide", f.StageAutoHide);
        s.StageMinimize = Flag("stageMinimize", f.StageMinimize);
        s.StageDragMerge = Flag("stageDragMerge", f.StageDragMerge);
        s.StageAvoid = Flag("stageAvoid", f.StageAvoid);
        s.StageCloseButton = Flag("stageCloseButton", f.StageCloseButton);
        s.StageScrollWrap = Flag("stageScrollWrap", f.StageScrollWrap);
        s.StageNotFullscreen = Flag("stageNotFullscreen", f.StageNotFullscreen);
        s.StageExcluded = ReadStringArray(o, "stageExcluded", f.StageExcluded);
        ReadExtrasJson(o, s, f);
        s.WidgetAlwaysOnTop = Flag("widgetAlwaysOnTop", f.WidgetAlwaysOnTop);
        string widgetMaterial = Str("widgetMaterial", f.WidgetMaterial);
        s.WidgetMaterial = widgetMaterial is "dusk" or "color" ? widgetMaterial : "glass";
        s.WidgetLocationMode = Str("widgetLocationMode", f.WidgetLocationMode) == "manual" ? "manual" : "auto";
        s.WidgetLocationCountry = Str("widgetLocationCountry", f.WidgetLocationCountry);
        s.WidgetLocationRegion = Str("widgetLocationRegion", f.WidgetLocationRegion);
        s.WidgetLocationCity = Str("widgetLocationCity", f.WidgetLocationCity);
        s.WidgetLocationCoords = Str("widgetLocationCoords", f.WidgetLocationCoords);
        s.WidgetLocationTimezone = Str("widgetLocationTimezone", f.WidgetLocationTimezone);
        s.HideTaskbar = Flag("hideTaskbar", f.HideTaskbar);
        s.HideTaskbarKeepWindow = Flag("hideTaskbarKeepWindow", f.HideTaskbarKeepWindow);
        s.GenieMinimize = Flag("genieMinimize", f.GenieMinimize);
        s.GenieSpeed = NormalizeGenieSpeed(Str("genieSpeed", f.GenieSpeed));
        s.WindowPeek = Flag("windowPeek", f.WindowPeek);
        s.HideBanners = Flag("hideBanners", f.HideBanners);
        s.RemoteVisible = Flag("remoteVisible", f.RemoteVisible);
        s.RemoteAuto = o != null && !o.ContainsKey("remoteAuto") && (o.ContainsKey("rustDeskAuto") || o.ContainsKey("uuAuto"))
            ? Flag("rustDeskAuto", false) || Flag("uuAuto", false) : Flag("remoteAuto", f.RemoteAuto);
        s.PauseDuringGames = Flag("pauseDuringGames", f.PauseDuringGames);
        s.WinKeyStart = Flag("winKeyStart", f.WinKeyStart);
        s.WinNumbers = Flag("winNumbers", f.WinNumbers);
        s.StartOnLogin = Flag("startOnLogin", f.StartOnLogin);
        s.StartupMode = Str("startupMode", f.StartupMode) == "task" ? "task" : "run";
        s.AutoUpdate = Flag("autoUpdate", f.AutoUpdate);
        s.MonitorCapsule = Flag("monitorCapsule", f.MonitorCapsule);
        s.MonitorCapsuleVertical = Str("monitorCapsuleVertical", f.MonitorCapsuleVertical) == "top" ? "top" : "bottom";
        s.MonitorCapsuleCorner = Str("monitorCapsuleCorner", f.MonitorCapsuleCorner) == "right" ? "right" : "left";
        string monitorDisplayMode = Str("monitorCapsuleDisplayMode", f.MonitorCapsuleDisplayMode);
        s.MonitorCapsuleDisplayMode = monitorDisplayMode is "fixed" or "all" ? monitorDisplayMode : "primary";
        s.MonitorCapsuleDisplay = Str("monitorCapsuleDisplay", f.MonitorCapsuleDisplay);
        s.MonitorCapsuleX = Math.Clamp(Num("monitorCapsuleX", f.MonitorCapsuleX), 0, 5000);
        s.MonitorCapsuleY = Math.Clamp(Num("monitorCapsuleY", f.MonitorCapsuleY), 0, 5000);
        s.MonitorCapsuleItems = (int)Math.Clamp(Num("monitorCapsuleItems", f.MonitorCapsuleItems), 0, 131071);
        s.MonitorCapsuleNetworkAdapter = Str("monitorCapsuleNetworkAdapter", f.MonitorCapsuleNetworkAdapter);
        string networkUnit = Str("monitorCapsuleNetworkUnit", f.MonitorCapsuleNetworkUnit);
        s.MonitorCapsuleNetworkUnit = networkUnit is "kb" or "mb" ? networkUnit : "auto";
        s.MonitorCapsuleFontSize = Math.Clamp(Num("monitorCapsuleFontSize", f.MonitorCapsuleFontSize), 10, 18);
        s.MonitorCapsulePadding = Math.Clamp(Num("monitorCapsulePadding", f.MonitorCapsulePadding), 2, 14);
        string monitorCapsuleHeight = Str("monitorCapsuleHeight", f.MonitorCapsuleHeight);
        s.MonitorCapsuleHeight = monitorCapsuleHeight is "standard" or "spacious" ? monitorCapsuleHeight : "compact";
        string monitorCapsuleLayout = Str("monitorCapsuleLayout", f.MonitorCapsuleLayout);
        s.MonitorCapsuleLayout = monitorCapsuleLayout is "stacked" ? monitorCapsuleLayout : "inline";
        string monitorCapsuleInk = Str("monitorCapsuleInk", f.MonitorCapsuleInk);
        s.MonitorCapsuleInk = monitorCapsuleInk is "light" or "dark" or "custom" ? monitorCapsuleInk : "taskbar";
        s.MonitorCapsuleInkColor = (int)Math.Clamp(Num("monitorCapsuleInkColor", f.MonitorCapsuleInkColor), 0, 16777215);
        s.MonitorCapsuleThresholds = Flag("monitorCapsuleThresholds", f.MonitorCapsuleThresholds);
        s.MonitorCapsuleNormalColor = (int)Math.Clamp(Num("monitorCapsuleNormalColor", f.MonitorCapsuleNormalColor), 0, 16777215);
        s.MonitorCapsuleWarningColor = (int)Math.Clamp(Num("monitorCapsuleWarningColor", f.MonitorCapsuleWarningColor), 0, 16777215);
        s.MonitorCapsuleCriticalColor = (int)Math.Clamp(Num("monitorCapsuleCriticalColor", f.MonitorCapsuleCriticalColor), 0, 16777215);
        s.MonitorCapsuleLoadWarning = Math.Clamp(Num("monitorCapsuleLoadWarning", f.MonitorCapsuleLoadWarning), 0, 100);
        s.MonitorCapsuleLoadCritical = Math.Clamp(Num("monitorCapsuleLoadCritical", f.MonitorCapsuleLoadCritical), 0, 100);
        s.MonitorCapsuleTemperatureWarning = Math.Clamp(Num("monitorCapsuleTemperatureWarning", f.MonitorCapsuleTemperatureWarning), 0, 125);
        s.MonitorCapsuleTemperatureCritical = Math.Clamp(Num("monitorCapsuleTemperatureCritical", f.MonitorCapsuleTemperatureCritical), 0, 125);
        s.MonitorCapsuleDiskWarning = Math.Clamp(Num("monitorCapsuleDiskWarning", f.MonitorCapsuleDiskWarning), 0, 10000);
        s.MonitorCapsuleDiskCritical = Math.Clamp(Num("monitorCapsuleDiskCritical", f.MonitorCapsuleDiskCritical), 0, 10000);
        s.MonitorCapsuleUploadWarning = Math.Clamp(Num("monitorCapsuleUploadWarning", f.MonitorCapsuleUploadWarning), 0, 10000);
        s.MonitorCapsuleUploadCritical = Math.Clamp(Num("monitorCapsuleUploadCritical", f.MonitorCapsuleUploadCritical), 0, 10000);
        s.MonitorCapsuleDownloadWarning = Math.Clamp(Num("monitorCapsuleDownloadWarning", f.MonitorCapsuleDownloadWarning), 0, 10000);
        s.MonitorCapsuleDownloadCritical = Math.Clamp(Num("monitorCapsuleDownloadCritical", f.MonitorCapsuleDownloadCritical), 0, 10000);
        s.MonitorCapsuleLabels = MonitorOverrides(ReadStringArray(o, "monitorCapsuleLabels", f.MonitorCapsuleLabels));
        s.MonitorCapsuleUnits = MonitorOverrides(ReadStringArray(o, "monitorCapsuleUnits", f.MonitorCapsuleUnits));
        var defaults = new BarSettings();
        if (s.MonitorCapsuleLoadWarning >= s.MonitorCapsuleLoadCritical)
            (s.MonitorCapsuleLoadWarning, s.MonitorCapsuleLoadCritical) = (defaults.MonitorCapsuleLoadWarning, defaults.MonitorCapsuleLoadCritical);
        if (s.MonitorCapsuleTemperatureWarning >= s.MonitorCapsuleTemperatureCritical)
        {
            (s.MonitorCapsuleTemperatureWarning, s.MonitorCapsuleTemperatureCritical) =
                (defaults.MonitorCapsuleTemperatureWarning, defaults.MonitorCapsuleTemperatureCritical);
        }
        if (s.MonitorCapsuleDiskWarning >= s.MonitorCapsuleDiskCritical)
            (s.MonitorCapsuleDiskWarning, s.MonitorCapsuleDiskCritical) = (defaults.MonitorCapsuleDiskWarning, defaults.MonitorCapsuleDiskCritical);
        if (s.MonitorCapsuleUploadWarning >= s.MonitorCapsuleUploadCritical)
            (s.MonitorCapsuleUploadWarning, s.MonitorCapsuleUploadCritical) = (defaults.MonitorCapsuleUploadWarning, defaults.MonitorCapsuleUploadCritical);
        if (s.MonitorCapsuleDownloadWarning >= s.MonitorCapsuleDownloadCritical)
        {
            (s.MonitorCapsuleDownloadWarning, s.MonitorCapsuleDownloadCritical) =
                (defaults.MonitorCapsuleDownloadWarning, defaults.MonitorCapsuleDownloadCritical);
        }
        s.MonitorCapsuleRows = Str("monitorCapsuleRows", f.MonitorCapsuleRows) == "double" ? "double" : "single";
        string rowBreak = Str("monitorCapsuleRowBreak", f.MonitorCapsuleRowBreak);
        s.MonitorCapsuleRowBreak = MonitorMetricIds.Contains(rowBreak) ? rowBreak : "";
        s.MonitorCapsuleOrder = [.. ReadStringArray(o, "monitorCapsuleOrder", f.MonitorCapsuleOrder)
            .Where(id => MonitorMetricIds.Contains(id)).Concat(MonitorMetricIds).Distinct()];
        string mode = Str("dockDisplayMode", f.DockDisplayMode);
        s.DockDisplayMode = mode is "primary" or "fixed" or "all" ? mode : "follow";
        s.DockDisplayDelay = Math.Clamp(Num("dockDisplayDelay", f.DockDisplayDelay), 100, 2000);
        s.DockDisplay = Str("dockDisplay", f.DockDisplay);
        s.DesktopDisplay = Str("desktopDisplay", f.DesktopDisplay);
        string apps = Str("taskbarApps", f.TaskbarApps);
        s.TaskbarApps = apps is "primaryAndWindow" or "window" ? apps : "all";
        s.TaskbarRightPrimaryOnly = Flag("taskbarRightPrimaryOnly", f.TaskbarRightPrimaryOnly);
        s.WindowsContextMenu = Flag("windowsContextMenu", f.WindowsContextMenu);
        s.ClickWindowPicker = Flag("clickWindowPicker", f.ClickWindowPicker);
        s.TaskbarAppVolume = Flag("taskbarAppVolume", f.TaskbarAppVolume);
        s.TaskbarAppVolumeStep = Math.Round(Math.Clamp(Num("taskbarAppVolumeStep", f.TaskbarAppVolumeStep), 1, 20), MidpointRounding.AwayFromZero);
        s.TouchGestures = Flag("touchGestures", f.TouchGestures);
        string placement = Str("notifyPlacement", f.NotifyPlacement);
        s.NotifyPlacement = NotifyCorners.Contains(placement) ? placement : "dock";
        string textColor = Str("textColor", f.TextColor);
        s.TextColor = textColor is "light" or "dark" ? textColor : "auto";
        string autoHide = Str("autoHide", f.AutoHide);
        s.AutoHide = autoHide is "never" or "always" ? autoHide : "fullscreen";
        s.BarDodge = Flag("barDodge", autoHide == "dodge" && o?["barDodge"] == null || f.BarDodge);
        s.BarReserve = Flag("barReserve", f.BarReserve);
        s.BarFullscreenHide = Flag("barFullscreenHide", f.BarFullscreenHide);
        s.DesktopIconsAvoid = Flag("desktopIconsAvoid", f.DesktopIconsAvoid);
        string barEdge = Str("barEdge", f.BarEdge);
        s.BarEdge = barEdge is "top" or "left" or "right" ? barEdge : "bottom";
        string language = Str("language", f.Language);
        s.Language = !LocalizationValidation.ValidTag(language) ? "auto" : language == "zh" ? "zh-Hans" : language;
        string statusStyle = Str("statusStyle", f.StatusStyle);
        s.StatusStyle = statusStyle is "icons" or "ring" ? statusStyle : "wifi";
        s.DockRightOrder = NormalizeDockRightOrder(ReadStringArray(o, "dockRightOrder", f.DockRightOrder));
        s.MenuBar = Flag("menuBar", f.MenuBar);
        string menuBarAutoHide = Str("menuBarAutoHide", f.MenuBarAutoHide);
        s.MenuBarAutoHide = menuBarAutoHide is "fullscreen" or "always" ? menuBarAutoHide : "never";
        s.MenuBarDodge = Flag("menuBarDodge", f.MenuBarDodge);
        s.MenuBarFullscreenHide = Flag("menuBarFullscreenHide", f.MenuBarFullscreenHide);
        s.MenuBarMonochrome = Flag("menuBarMonochrome", f.MenuBarMonochrome);
        string menuBarStyle = Str("menuBarStyle", f.MenuBarStyle);
        s.MenuBarStyle = menuBarStyle is "dark" or "transparent" or "system" ? menuBarStyle : "light";
        var menuBarItems = ReadStringArray(o, "menuBarItems", f.MenuBarItems);
        s.MenuBarItems = [.. MenuBarItemIds.Where(id => MenuBarFixedItemIds.Contains(id) || menuBarItems.Contains(id))];
        double rawButton = o?["controlButtonSize"] is JsonValue bv && bv.TryGetValue(out double bx) && double.IsFinite(bx) ? bx : f.ControlButtonSize;
        s.ControlButtonSize = (int)Math.Round(Math.Clamp(rawButton, 56, 72), MidpointRounding.AwayFromZero);
        // The rows; before them, a list of modules two to a row (controlModules), read into rows.
        if (o?.ContainsKey("controlRows") == true)
            s.ControlRows = Settings.ControlRows.Normalize(ReadStringArray(o, "controlRows", f.ControlRows));
        else if (o?.ContainsKey("controlModules") == true)
            s.ControlRows = Settings.ControlRows.FromModules(ReadStringArray(o, "controlModules", ["stage"]));
        else
            s.ControlRows = Settings.ControlRows.Normalize(f.ControlRows);
        s.Pins = f.Pins == null ? null : [.. f.Pins];
        if (o?["pins"] is JsonArray arr) s.Pins = ReadPins(arr);
        s.Displays = o?["displays"] is JsonArray displays ? ReadDisplays(displays) : f.Displays == null ? null : [.. f.Displays];
        if (s.Pins is { Count: > 64 }) s.Pins.RemoveRange(64, s.Pins.Count - 64);
        s.MenuBarApps = o?["menuBarApps"] is JsonArray menuApps ? ReadPins(menuApps) : [.. f.MenuBarApps];
        if (s.MenuBarApps.Count > MaxMenuBarApps) s.MenuBarApps.RemoveRange(MaxMenuBarApps, s.MenuBarApps.Count - MaxMenuBarApps);
        s.MenuBarAppsRunningOnly = Flag("menuBarAppsRunningOnly", f.MenuBarAppsRunningOnly);
        s.TrayPins = PinnedApp.DeduplicateTrayPins(o?["trayPins"] is JsonArray trayPins ? ReadPins(trayPins, trayPins: true) : f.TrayPins);
        s.TrayHiddenOrder = PinnedApp.DeduplicateTrayPins(
            o?["trayHiddenOrder"] is JsonArray hiddenOrder ? ReadPins(hiddenOrder, trayPins: true) : f.TrayHiddenOrder, PinnedApp.SameStoredTrayIdentity);
        s.SecondTrayPins = PinnedApp.DeduplicateTrayPins(
            o?["secondTrayPins"] is JsonArray secondPins ? ReadPins(secondPins, trayPins: true) : f.SecondTrayPins, PinnedApp.SameStoredTrayIdentity);
        s.Clamp();
        return s;
    }

    private static List<string> MonitorOverrides(List<string> entries)
    {
        var result = new List<string>();
        foreach (string entry in entries)
        {
            int equals = entry.IndexOf('=');
            if (equals < 1) continue;
            string id = entry[..equals].Trim(' ');
            if (!MonitorMetricIds.Contains(id)) continue;
            string value = new string([.. entry[(equals + 1)..].Where(c => !char.IsControl(c))]).Trim(' ');
            if (value.Length > 24) value = value[..(char.IsHighSurrogate(value[23]) ? 23 : 24)].TrimEnd(' ');
            if (value.Length > 0) result.Add(id + "=" + value);
        }
        return result;
    }

    private static List<string> ReadStringArray(JsonObject? o, string key, List<string>? fallback, int maxCount = int.MaxValue)
    {
        const string AsciiWs = " \t\r\n\v\f";
        var result = new List<string>();
        void AddTrimmed(string? raw)
        {
            if (raw == null || result.Count >= maxCount) return;
            string trimmed = raw.AsSpan().Trim(AsciiWs).ToString();
            if (trimmed.Length > 0) result.Add(trimmed);
        }
        if (o?[key] is JsonArray array)
        {
            foreach (var node in array)
            {
                if (node is JsonValue value && value.TryGetValue(out string? item))
                    AddTrimmed(item);
            }
        }
        else if (fallback != null)
        {
            foreach (string item in fallback)
                AddTrimmed(item);
        }
        return result;
    }

    private static bool IsFolderRootSlash(ReadOnlySpan<char> path)
    {
        if (path.Length == 1) return path[0] is '\\' or '/';
        if (path.Length == 2) return path[0] == '\\' && path[1] == '\\';
        if (path.Length == 3) return char.IsAsciiLetter(path[0]) && path[1] == ':' && path[2] is '\\' or '/';
        if (path.Length == 7 && (path.StartsWith(@"\\?\") || path.StartsWith(@"\\.\")))
            return char.IsAsciiLetter(path[4]) && path[5] == ':' && path[6] is '\\' or '/';
        return false;
    }

    private static List<string> ReadUniquePaths(JsonObject? o, string key, List<string>? fallback, bool trimTrailingSlashes, int maxCount = 32)
    {
        var raw = ReadStringArray(o, key, fallback);
        var result = new List<string>(Math.Min(raw.Count, maxCount));
        var seen = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
        foreach (string item in raw)
        {
            var span = item.AsSpan();
            if (trimTrailingSlashes)
            {
                while (span.Length > 0 && span[^1] is '\\' or '/' && !IsFolderRootSlash(span))
                    span = span[..^1];
                if (span.Length == 0) continue;
            }
            string norm = span.ToString();
            string dedupeKey = norm.Replace('/', '\\');
            if (seen.Add(dedupeKey))
            {
                result.Add(norm);
                if (result.Count >= maxCount) break;
            }
        }
        return result;
    }

    private static void ReadExtrasJson(JsonObject? o, BarSettings s, BarSettings f)
    {
        bool Flag(string k, bool d) => o?[k] is JsonValue v && v.TryGetValue(out bool b) ? b : d;
        string Str(string k, string d) => o?[k] is JsonValue v && v.TryGetValue(out string? t) && t != null ? t : d;
        s.Launchpad = Flag("launchpad", f.Launchpad);
        s.ShowLaunchpad = Flag("showLaunchpad", f.ShowLaunchpad);
        s.LaunchpadMaterial = Str("launchpadMaterial", f.LaunchpadMaterial) == "tint" ? "tint" : "bar";
        s.LaunchpadLayout = Str("launchpadLayout", f.LaunchpadLayout) == "fullscreen" ? "fullscreen" : "window";
        s.LaunchpadShortcut = Str("launchpadShortcut", f.LaunchpadShortcut) switch
        {
            "alt+l" => "alt+l",
            "off" => "off",
            _ => "alt+backquote",
        };
        s.LaunchpadHideLabels = Flag("launchpadHideLabels", f.LaunchpadHideLabels);
        s.Spotlight = Flag("spotlight", f.Spotlight);
        s.ShowSpotlight = Flag("showSpotlight", f.ShowSpotlight);
        s.SpotlightWsl = Flag("spotlightWsl", f.SpotlightWsl);
        s.SpotlightShortcut = Str("spotlightShortcut", f.SpotlightShortcut) switch { "ctrl+space" => "ctrl+space", "off" => "off", _ => "alt+space" };
        s.Sidebar = Flag("sidebar", f.Sidebar);
        s.SidebarOnLeft = Flag("sidebarOnLeft", f.SidebarOnLeft);
        s.SidebarClipboard = Flag("sidebarClipboard", f.SidebarClipboard);
        s.SidebarRecent = Flag("sidebarRecent", f.SidebarRecent);
        s.SidebarShelf = Flag("sidebarShelf", f.SidebarShelf);
        s.SidebarShortcut = Str("sidebarShortcut", f.SidebarShortcut) switch { "alt+v" => "alt+v", "off" => "off", _ => "ctrl+alt+v" };
        s.SidebarClipboardSource = Str("sidebarClipboardSource", f.SidebarClipboardSource) == "atrium" ? "atrium" : "system";
        s.SidebarClipboardLimit = Str("sidebarClipboardLimit", f.SidebarClipboardLimit) switch { "100" => "100", "500" => "500", "1000" => "1000", _ => "200" };
        s.SidebarClipboardPaused = Flag("sidebarClipboardPaused", f.SidebarClipboardPaused);
        s.SidebarRecentLimit = Str("sidebarRecentLimit", f.SidebarRecentLimit) switch { "50" => "50", "200" => "200", _ => "100" };
        // A pack id is a folder under Icons: trimmed, never a path of its own.
        s.IconPack = Str("iconPack", f.IconPack).Trim(' ', '\t', '\r', '\n', '\v', '\f') is { Length: > 0 and <= 64 } pack &&
                     pack[0] != '.' && !pack.Any(ch => ch is < ' ' or '\\' or '/' or ':') ? pack : "";
        s.ShowNowPlaying = Flag("showNowPlaying", f.ShowNowPlaying);
        s.NowPlayingShowPaused = Flag("nowPlayingShowPaused", f.NowPlayingShowPaused);
        s.NowPlayingOpenOnHover = Flag("nowPlayingOpenOnHover", f.NowPlayingOpenOnHover);
        string motion = Str("nowPlayingMotion", f.NowPlayingMotion);
        s.NowPlayingMotion = motion is "off" or "subtle" or "vivid" ? motion : "normal";
        s.NowPlayingRhythm = Str("nowPlayingRhythm", f.NowPlayingRhythm) == "loop" ? "loop" : "live";
        string appMode = Str("nowPlayingAppMode", f.NowPlayingAppMode);
        s.NowPlayingAppMode = appMode is "allow" or "block" ? appMode : "all";
        s.NowPlayingApps = ReadStringArray(o, "nowPlayingApps", f.NowPlayingApps, 64);
        s.NowPlayingLyrics = Str("nowPlayingLyrics", f.NowPlayingLyrics) == "atrium" ? "atrium" : "player";
        s.DesktopLyrics = Flag("desktopLyrics", f.DesktopLyrics);
        s.DesktopLyricsLocked = Flag("desktopLyricsLocked", f.DesktopLyricsLocked);
        s.DesktopLyricsTranslation = Flag("desktopLyricsTranslation", f.DesktopLyricsTranslation);
        s.DesktopLyricsSize = Str("desktopLyricsSize", f.DesktopLyricsSize) switch { "small" => "small", "large" => "large", _ => "medium" };
        s.DesktopLyricsStyle = Str("desktopLyricsStyle", f.DesktopLyricsStyle) == "skyline" ? "skyline" : "flow";
        s.DesktopLyricsFont = Str("desktopLyricsFont", f.DesktopLyricsFont) == "serif" ? "serif" : "sans";
        s.DesktopLyricsImmersive = Flag("desktopLyricsImmersive", f.DesktopLyricsImmersive);
        s.DesktopLyricsDisplay = Str("desktopLyricsDisplay", f.DesktopLyricsDisplay);
        int Place(string key, int fallback) =>
            o?[key] is JsonValue v && v.TryGetValue(out double at) && double.IsFinite(at) ? (int)Math.Clamp(at, 0, 1000) : fallback;
        s.DesktopLyricsX = Place("desktopLyricsX", f.DesktopLyricsX);
        s.DesktopLyricsY = Place("desktopLyricsY", f.DesktopLyricsY);
        s.SecondTray = Flag("secondTray", f.SecondTray);
        s.SecondTrayVertical = Flag("secondTrayVertical", f.SecondTrayVertical);
        s.SecondTrayDisplay = Str("secondTrayDisplay", f.SecondTrayDisplay);
        s.SecondTrayX = Place("secondTrayX", f.SecondTrayX);
        s.SecondTrayY = Place("secondTrayY", f.SecondTrayY);
        double Sized(string key, double value, double low, double high) =>
            o?[key] is JsonValue v && v.TryGetValue(out double x) && double.IsFinite(x) ? Math.Clamp(x, low, high) : value;
        s.SecondTrayLength = Sized("secondTrayLength", f.SecondTrayLength, 0, 4000);
        s.SecondTrayBreadth = Sized("secondTrayBreadth", f.SecondTrayBreadth, 0, 4000);
        s.SecondTrayIconSize = Sized("secondTrayIconSize", f.SecondTrayIconSize, 16, 64);
        s.SecondTrayIconSpacing = Sized("secondTrayIconSpacing", f.SecondTrayIconSpacing, 2, 40);
        s.SecondTrayCornerRadius = Sized("secondTrayCornerRadius", f.SecondTrayCornerRadius, 0, 80);
        s.ShowFolderStacks = Flag("showFolderStacks", f.ShowFolderStacks);
        string stackLayout = Str("folderStackLayout", f.FolderStackLayout);
        s.FolderStackLayout = stackLayout == "column" ? "column" : "fan";
        double rawMax = o?["folderStackMax"] is JsonValue mv && mv.TryGetValue(out double mx) && double.IsFinite(mx) ? mx : f.FolderStackMax;
        s.FolderStackMax = (int)Math.Round(Math.Clamp(rawMax, 4, 24), MidpointRounding.AwayFromZero);
        s.FolderStacks = ReadUniquePaths(o, "folderStacks", f.FolderStacks, trimTrailingSlashes: true, 32);
        s.FolderStackFiles = ReadUniquePaths(o, "folderStackFiles", f.FolderStackFiles, trimTrailingSlashes: false, 32);
    }
}
