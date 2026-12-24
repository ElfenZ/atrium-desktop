using System.Collections.ObjectModel;
using System.Runtime.InteropServices.WindowsRuntime;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Automation;
using Microsoft.UI.Xaml.Controls;
using Microsoft.UI.Xaml.Media;
using Microsoft.UI.Xaml.Media.Imaging;
using Rectangle = Microsoft.UI.Xaml.Shapes.Rectangle;

namespace Atrium.Settings;

public sealed partial class MainWindow
{
    // The tray's three regions (tray_zones.h): the settings keep each one's order; an icon none of them
    // names is in the hidden panel, in Windows' order.
    private enum TrayZone { Resident, Hidden, Second }
    private sealed record TrayRow(PinnedApp Pin, TrayApp? Live, TrayZone Zone);

    private List<TrayApp>? _trayApps;
    private bool _trayAppsRead, _trayPicking; // read: the core has answered once, with a list or without
    private bool TrayAppsUnreadable => _trayAppsRead && _trayApps == null;
    private readonly Dictionary<string, ImageSource?> _trayIconCache = new(StringComparer.OrdinalIgnoreCase);
    private readonly Dictionary<TrayZone, ObservableCollection<Grid>> _trayZoneRows = new()
    {
        [TrayZone.Resident] = [],
        [TrayZone.Hidden] = [],
        [TrayZone.Second] = [],
    };
    private sealed record DockRightRow(string Id, string Title);
    private readonly ObservableCollection<DockRightRow> _dockRightRows = [];

    private void LoadDockRightOrder()
    {
        _dockRightRows.Clear();
        foreach (string id in CurrentSettings.DockRightOrder)
        {
            _dockRightRows.Add(new DockRightRow(id, Loc.T(id switch
            {
                "tray" => "Tray",
                "nowplaying" => "Now Playing",
                "status" => "Network",
                "ime" => "Input method",
                "clock" => "Clock",
                "notifications" => "Notification Center",
                "desktop" => "Show Desktop",
                _ => "Folder stacks",
            })));
        }
        DockRightList.ItemsSource = _dockRightRows;
    }

    private void SaveDockRightOrder() => Set(s => s.DockRightOrder = [.. _dockRightRows.Select(row => row.Id)]);

    private void OnDockRightDragCompleted(ListViewBase sender, DragItemsCompletedEventArgs args) => SaveDockRightOrder();

    private void MoveDockRight(int delta)
    {
        int from = DockRightList.SelectedIndex, to = from + delta;
        if (from < 0 || to < 0 || to >= _dockRightRows.Count) return;
        _dockRightRows.Move(from, to);
        DockRightList.SelectedIndex = to;
        SaveDockRightOrder();
    }

    private void OnMoveDockRightUp(object sender, RoutedEventArgs e) => MoveDockRight(-1);
    private void OnMoveDockRightDown(object sender, RoutedEventArgs e) => MoveDockRight(1);

    private bool SameTrayItem(PinnedApp a, PinnedApp b) =>
        PinnedApp.SameTrayPin(a, b) || _trayApps?.Any(app => app.Matches(a) && app.Matches(b)) == true;

    // Whether a saved entry is this row's icon. A GUID names one registration, so it never matches by path alone.
    private static bool IsTrayEntryOf(PinnedApp entry, TrayRow row) =>
        PinnedApp.SameStoredTrayIdentity(entry, row.Pin) || row.Live?.Matches(entry) == true;

    private static string TrayPinName(PinnedApp pin) => pin.Name.Length > 0 ? pin.Name :
        pin.Path.Length > 0 ? Path.GetFileNameWithoutExtension(pin.Path) :
        pin.Aumid.Length > 0 ? pin.Aumid : Loc.T("Tray icon");

    private static string TrayRowName(TrayRow row) => row.Live is { Label.Length: > 0 } live ? live.Label : TrayPinName(row.Pin);

    private static string TrayZoneName(TrayZone zone) => Loc.T(zone switch
    {
        TrayZone.Resident => "On the taskbar",
        TrayZone.Second => "Second tray",
        _ => "Hidden panel",
    });

    private TrayZoneCard TrayCard(TrayZone zone) => zone switch
    {
        TrayZone.Resident => TrayResidentCard,
        TrayZone.Second => TraySecondCard,
        _ => TrayHiddenCard,
    };

    private List<PinnedApp> TrayList(TrayZone zone) => zone switch
    {
        TrayZone.Resident => CurrentSettings.TrayPins,
        TrayZone.Second => CurrentSettings.SecondTrayPins,
        _ => CurrentSettings.TrayHiddenOrder,
    };

    private void SetTrayList(TrayZone zone, List<PinnedApp> pins)
    {
        if (zone == TrayZone.Resident) CurrentSettings.TrayPins = pins;
        else if (zone == TrayZone.Second) CurrentSettings.SecondTrayPins = pins;
        else CurrentSettings.TrayHiddenOrder = pins;
    }

    // The two visible regions hold 16 saved icons each, offline ones included; the core refuses more.
    private bool TrayZoneFull(TrayZone zone) => zone != TrayZone.Hidden && TrayList(zone).Count >= BarSettings.MaxTrayPins;

    private bool TrayOverCapacity(TrayZone zone) => zone != TrayZone.Hidden && TrayList(zone).Count > BarSettings.MaxTrayPins;

    // Every icon once, where the core puts it: the second tray claims first, then the taskbar, then the hidden panel.
    private Dictionary<TrayZone, List<TrayRow>> TrayRows()
    {
        var rows = new Dictionary<TrayZone, List<TrayRow>>
        {
            [TrayZone.Resident] = [],
            [TrayZone.Hidden] = [],
            [TrayZone.Second] = [],
        };
        var live = _trayApps ?? [];
        var claimed = new HashSet<TrayApp>(ReferenceEqualityComparer.Instance);
        List<PinnedApp> offline = [];
        foreach (var zone in new[] { TrayZone.Second, TrayZone.Resident, TrayZone.Hidden })
        {
            foreach (var pin in TrayList(zone))
            {
                var app = live.FirstOrDefault(app => app.Matches(pin));
                if (app != null)
                {
                    if (!claimed.Add(app)) continue;
                }
                else
                {
                    if (offline.Any(other => PinnedApp.SameStoredTrayIdentity(other, pin))) continue;
                    offline.Add(pin);
                }
                rows[zone].Add(new(pin, app, zone));
            }
        }
        foreach (var app in live.Where(app => !claimed.Contains(app))
            .OrderBy(app => app.Zone == "hidden" && app.ZoneIndex >= 0 ? app.ZoneIndex : int.MaxValue))
        {
            rows[TrayZone.Hidden].Add(new(app.Pin, app, TrayZone.Hidden));
        }
        return rows;
    }

    private void InitTrayZones()
    {
        foreach (var zone in new[] { TrayZone.Second, TrayZone.Resident, TrayZone.Hidden })
        {
            var card = TrayCard(zone);
            card.Heading.Text = TrayZoneName(zone);
            AutomationProperties.SetName(card.List, TrayZoneName(zone));
            card.List.ItemsSource = _trayZoneRows[zone];
            card.List.DragItemsCompleted += (_, e) =>
            {
                if (e.DropResult == Windows.ApplicationModel.DataTransfer.DataPackageOperation.Move)
                    SaveTrayOrder(zone, [.. _trayZoneRows[zone].Select(row => (TrayRow)row.Tag)]);
                else
                    RefreshTrayZones();
            };
            if (zone == TrayZone.Hidden) // every other running icon is there already
            {
                card.HeaderAdd.Visibility = card.EmptyAdd.Visibility = Visibility.Collapsed;
                continue;
            }
            foreach (var button in new[] { card.HeaderAdd, card.EmptyAdd })
            {
                button.Content = Loc.T("Add icon…");
                AutomationProperties.SetName(button, Loc.F("Add an icon to {0}", TrayZoneName(zone)));
                button.Flyout = TrayAddFlyout(zone);
            }
        }
    }

    private void LoadTrayPage()
    {
        MergePinnedTrayTasksSwitch.IsOn = CurrentSettings.MergePinnedTrayTasks;
        LoadSecondTray();
        RefreshTrayZones();
    }

    private void OnMergePinnedTrayTasksToggled(object sender, RoutedEventArgs e)
    {
        if (!_loading) Set(s => s.MergePinnedTrayTasks = MergePinnedTrayTasksSwitch.IsOn);
    }

    private void RefreshTrayZones()
    {
        var rows = TrayRows();
        // Only a bottom taskbar keeps tray icons beside the entry (ShowsResidentTray, bar_tray_tasks.h).
        bool bottomBar = CurrentSettings.BarEdge == "bottom" || CurrentSettings.Displays?.Any(d => d.BarEdge == "bottom") == true;
        foreach (var zone in new[] { TrayZone.Second, TrayZone.Resident, TrayZone.Hidden })
        {
            var card = TrayCard(zone);
            var list = _trayZoneRows[zone];
            list.Clear();
            bool over16 = TrayOverCapacity(zone);
            card.List.CanReorderItems = card.List.CanDragItems = !over16;
            int running = 0; // only running icons take one of the 16 places on screen
            for (int i = 0; i < rows[zone].Count; i++)
            {
                bool over = zone != TrayZone.Hidden && rows[zone][i].Live != null && ++running > BarSettings.MaxTrayPins;
                list.Add(TrayZoneRow(rows[zone][i], i, rows[zone].Count, over));
            }

            bool empty = list.Count == 0, add = zone != TrayZone.Hidden;
            card.List.Visibility = empty ? Visibility.Collapsed : Visibility.Visible;
            card.Empty.Visibility = empty ? Visibility.Visible : Visibility.Collapsed;
            card.HeaderAdd.Visibility = add && !empty ? Visibility.Visible : Visibility.Collapsed;
            card.Count.Text = zone == TrayZone.Hidden ? Loc.F("{0} icons", list.Count) : $"{TrayList(zone).Count} / {BarSettings.MaxTrayPins}";
            card.EmptyTitle.Text = Loc.T(zone switch
            {
                TrayZone.Second => "The second tray is empty",
                TrayZone.Resident => "No icons stay on the taskbar",
                _ => "No icons in the hidden panel",
            });
            card.EmptyNote.Text = zone switch
            {
                TrayZone.Second or TrayZone.Resident when TrayAppsUnreadable =>
                    Loc.T("Running tray icons can’t be read right now. Check that Atrium is running, then refresh."),
                TrayZone.Second => Loc.T("Add the first one from the running tray icons."),
                TrayZone.Resident => Loc.T("Add a running tray icon to keep it beside the tray entry."),
                _ => "",
            };
            card.EmptyNote.Visibility = card.EmptyNote.Text.Length == 0 ? Visibility.Collapsed : Visibility.Visible;
            card.Note.Text = Loc.T(zone switch
            {
                _ when over16 => "More than 16 icons are saved here. Move some out before changing the order.",
                TrayZone.Second when !CurrentSettings.SecondTray => "The second tray is off. These icons follow the normal layout until you turn it on.",
                TrayZone.Second => "While one of these icons is running, only the second tray shows that app.",
                TrayZone.Resident when !CurrentSettings.ShowTray => "The tray is off on the taskbar, so these icons are not shown there.",
                TrayZone.Resident when !bottomBar => "Only a bottom taskbar keeps tray icons, so these are not shown there now.",
                TrayZone.Resident => "Shown beside the tray entry on the taskbar.",
                _ => "Every other icon is here. Icons that can’t be identified reliably aren’t listed, but stay in the hidden panel.",
            });
        }

        TrayAppsStatus.Text = !_trayAppsRead ? "" :
            _trayApps == null ? Loc.T("Tray list unavailable. You can still add an app manually.") :
            _trayApps.Count == 0 ? Loc.T("No running tray apps can be pinned.") : Loc.F("Running tray icons: {0}", _trayApps.Count);
        if (SecondTrayPreviewShown) DrawSecondTrayPreview();
    }

    private Grid TrayZoneRow(TrayRow row, int index, int count, bool over)
    {
        string name = TrayRowName(row);
        var grid = new Grid
        {
            MinHeight = 56,
            ColumnSpacing = 10,
            Padding = new Thickness(16, 4, 12, 4),
            Background = new SolidColorBrush(Microsoft.UI.Colors.Transparent),
            Tag = row,
        };
        foreach (var width in new[] { GridLength.Auto, GridLength.Auto, new GridLength(1, GridUnitType.Star), GridLength.Auto, GridLength.Auto })
            grid.ColumnDefinitions.Add(new ColumnDefinition { Width = width });
        if (index > 0)
        {
            var divider = new Rectangle
            {
                Height = 1,
                VerticalAlignment = VerticalAlignment.Top,
                Margin = new Thickness(0, -4, -12, 0),
                Fill = Tokens.Brush("SeparatorBrush"),
            };
            Grid.SetColumn(divider, 2);
            Grid.SetColumnSpan(divider, 3);
            grid.Children.Add(divider);
        }
        void Cell(FrameworkElement element, int column)
        {
            element.VerticalAlignment = VerticalAlignment.Center;
            Grid.SetColumn(element, column);
            grid.Children.Add(element);
        }

        Cell(MonitorGrip(), 0);
        var icon = new Grid { Width = 28, Height = 28 };
        var fallback = new IconView { Icon = Icon.AppWindow, Size = IconSize.Md, Foreground = Tokens.Brush("InkSecondaryBrush") };
        var image = new Image { Width = 24, Height = 24 };
        icon.Children.Add(fallback);
        icon.Children.Add(image);
        _ = ShowTrayIconAsync(row.Pin, image, fallback);
        Cell(icon, 1);

        // Names are the apps' own: never translated, and not a setting the search should list.
        var text = new StackPanel { Tag = Loc.Verbatim };
        var title = new TextBlock { Text = name, FontSize = 15, TextTrimming = TextTrimming.CharacterEllipsis };
        ToolTipService.SetToolTip(title, name);
        text.Children.Add(title);
        string state = over ? Loc.T("Over the limit of 16, so not shown here") :
            row.Live != null || !_trayAppsRead ? "" :
            Loc.T(_trayApps == null ? "Running state unknown" : "Not running, or can’t be identified right now");
        if (state.Length > 0)
        {
            text.Children.Add(new TextBlock
            {
                Text = state,
                Style = (Style)Application.Current.Resources["FootnoteStyle"],
                TextWrapping = TextWrapping.Wrap,
            });
        }
        Cell(text, 2);

        var zones = new ComboBox { MinWidth = 132, Tag = "zone" };
        AutomationProperties.SetName(zones, Loc.F("Where {0} is shown", name));
        foreach (var zone in new[] { TrayZone.Resident, TrayZone.Hidden, TrayZone.Second })
        {
            bool full = zone != row.Zone && TrayZoneFull(zone);
            var item = new ComboBoxItem
            {
                Content = full ? Loc.F("{0} (full)", TrayZoneName(zone)) : TrayZoneName(zone),
                Tag = zone,
                IsEnabled = !full,
            };
            zones.Items.Add(item);
            if (zone == row.Zone) zones.SelectedItem = item;
        }
        zones.SelectionChanged += (_, _) =>
        {
            // Rebuilding the lists removes this box; let its drop-down finish first.
            if (zones.SelectedItem is ComboBoxItem { Tag: TrayZone to } && to != row.Zone)
                DispatcherQueue.TryEnqueue(() => MoveTrayRow(row, to));
        };
        Cell(zones, 3);

        var buttons = new StackPanel { Orientation = Orientation.Horizontal, Spacing = 4 };
        Button Action(Icon glyph, string tag, string label, string tip, bool enabled, Action click)
        {
            var button = new Button
            {
                Style = (Style)Application.Current.Resources["IconButtonStyle"],
                Content = new IconView { Icon = glyph, Size = IconSize.Sm },
                Tag = tag,
                IsEnabled = enabled,
            };
            AutomationProperties.SetName(button, label);
            ToolTipService.SetToolTip(button, tip);
            button.Click += (_, _) => click();
            buttons.Children.Add(button);
            return button;
        }
        bool sortable = !TrayOverCapacity(row.Zone);
        Action(Icon.ChevronUp, "up", Loc.F("Move up {0}", name), Loc.T("Move up"), sortable && index > 0, () => ShiftTrayRow(row, -1));
        Action(Icon.ChevronDown, "down", Loc.F("Move down {0}", name), Loc.T("Move down"), sortable && index < count - 1,
            () => ShiftTrayRow(row, 1));
        if (row.Zone != TrayZone.Hidden)
        {
            Action(Icon.X, "remove", Loc.F("Move {0} back to the hidden panel", name), Loc.T("Move back to the hidden panel"), true,
                () => MoveTrayRow(row, TrayZone.Hidden));
        }
        else
        {
            // Only a saved icon that isn't running has anything to forget; the space stays so that the rows line up.
            bool forget = _trayApps != null && row.Live == null;
            var remove = Action(Icon.X, "remove", Loc.F("Remove {0}", name), Loc.T("Forget this icon"), forget, () => ForgetTrayRow(row));
            remove.Opacity = forget ? 1 : 0;
        }
        Cell(buttons, 4);
        return grid;
    }

    private async Task ShowTrayIconAsync(PinnedApp pin, Image image, UIElement fallback)
    {
        if (await TrayIconAsync(pin) is not { } source || _session.Closed) return;
        image.Source = source;
        fallback.Visibility = Visibility.Collapsed;
    }

    private async Task<ImageSource?> TrayIconAsync(PinnedApp pin)
    {
        if (pin.Path.Length == 0 && pin.Aumid.Length == 0) return null;
        string name = ShellIcons.ParsingName(pin);
        if (_trayIconCache.TryGetValue(name, out var cached)) return cached;
        var loaded = await ShellIcons.LoadAsync(name, 72);
        if (_session.Closed) return null;
        ImageSource? source = null;
        if (loaded != null)
        {
            var bitmap = new WriteableBitmap(loaded.Width, loaded.Height);
            using (var stream = bitmap.PixelBuffer.AsStream()) stream.Write(loaded.Bgra, 0, loaded.Bgra.Length);
            bitmap.Invalidate();
            source = bitmap;
        }
        return _trayIconCache[name] = source;
    }

    // Writes one region in the order shown. Entries another region claims stay saved, after the rest.
    private void SaveTrayOrder(TrayZone zone, IReadOnlyList<TrayRow> ordered)
    {
        List<PinnedApp> pins = [.. ordered.Select(row => row.Pin)];
        pins.AddRange(TrayList(zone).Where(entry => !ordered.Any(row => IsTrayEntryOf(entry, row))));
        if (!pins.SequenceEqual(TrayList(zone)))
        {
            SetTrayList(zone, pins);
            Changed();
        }
        RefreshTrayZones();
    }

    private void ShiftTrayRow(TrayRow row, int delta)
    {
        var rows = TrayRows()[row.Zone];
        int from = rows.FindIndex(other => other.Pin == row.Pin), to = from + delta;
        if (from < 0 || to < 0 || to >= rows.Count) return;
        (rows[from], rows[to]) = (rows[to], rows[from]);
        SaveTrayOrder(row.Zone, rows);
        FocusTrayRow(row, delta < 0 ? "up" : "down");
    }

    // As tray::MoveIcon: out of every region, then to the end of the chosen one.
    private void MoveTrayRow(TrayRow row, TrayZone to)
    {
        if (row.Zone == to) return;
        if (TrayZoneFull(to))
        {
            ShowTrayFull(to);
            RefreshTrayZones();
            return;
        }
        // The hidden panel's order is written out before an icon goes to its end, so that it does land there.
        List<PinnedApp> hidden = to == TrayZone.Hidden ? [.. TrayRows()[TrayZone.Hidden].Select(other => other.Pin)] : [];
        hidden = [.. hidden, .. CurrentSettings.TrayHiddenOrder.Where(entry => !hidden.Any(pin => PinnedApp.SameStoredTrayIdentity(pin, entry)))];
        CurrentSettings.TrayHiddenOrder = hidden;
        foreach (var zone in new[] { TrayZone.Resident, TrayZone.Hidden, TrayZone.Second })
            SetTrayList(zone, [.. TrayList(zone).Where(entry => !IsTrayEntryOf(entry, row))]);

        // A running icon is saved by its own identity, not by an older alias.
        var saved = row.Live == null ? row.Pin : row.Live.Pin with { Name = row.Pin.Name.Length > 0 ? row.Pin.Name : row.Live.Pin.Name };
        SetTrayList(to, [.. TrayList(to), saved]);
        Changed();
        RefreshTrayZones();
        FocusTrayRow(row with { Pin = saved, Zone = to }, "zone");
    }

    private void ForgetTrayRow(TrayRow row)
    {
        int at = TrayRows()[row.Zone].FindIndex(other => other.Pin == row.Pin);
        SetTrayList(row.Zone, [.. TrayList(row.Zone).Where(entry => !IsTrayEntryOf(entry, row))]);
        Changed();
        RefreshTrayZones();
        var rest = TrayRows()[row.Zone];
        if (rest.Count > 0) FocusTrayRow(rest[Math.Clamp(at, 0, rest.Count - 1)], "zone");
    }

    // Keyboard users keep their place when a row moves, also to another region.
    private void FocusTrayRow(TrayRow row, string tag)
    {
        var card = TrayCard(row.Zone);
        var target = _trayZoneRows[row.Zone].FirstOrDefault(grid => IsTrayEntryOf(row.Pin, (TrayRow)grid.Tag));
        if (target == null) return;
        DispatcherQueue.TryEnqueue(Microsoft.UI.Dispatching.DispatcherQueuePriority.Low, () =>
        {
            card.List.UpdateLayout();
            var controls = target.Children.OfType<Control>()
                .Concat(target.Children.OfType<StackPanel>().SelectMany(panel => panel.Children.OfType<Control>())).ToList();
            var wanted = controls.FirstOrDefault(c => c.IsEnabled && c.Tag as string == tag) ??
                controls.FirstOrDefault(c => c.Tag as string == "zone");
            wanted?.Focus(FocusState.Keyboard);
        });
    }

    private void ShowTrayFull(TrayZone zone) => ShowMessage(InfoBarSeverity.Warning, Loc.F("{0} is full", TrayZoneName(zone)),
        Loc.T("It holds at most 16 icons, including ones that aren’t running. Move one out first."));

    // The running icons elsewhere, then the two ways to name an app by hand.
    private MenuFlyout TrayAddFlyout(TrayZone zone)
    {
        var menu = new MenuFlyout { Placement = Microsoft.UI.Xaml.Controls.Primitives.FlyoutPlacementMode.BottomEdgeAlignedRight };
        menu.Opening += (_, _) =>
        {
            menu.Items.Clear();
            bool full = TrayZoneFull(zone);
            var candidates = TrayRows().Where(pair => pair.Key != zone).SelectMany(pair => pair.Value).Where(row => row.Live != null).ToList();
            if (full || candidates.Count == 0)
            {
                menu.Items.Add(new MenuFlyoutItem
                {
                    Text = Loc.T(full ? "Full: move an icon out first" :
                        TrayAppsUnreadable ? "Running tray icons can’t be read right now" : "No other running tray icons"),
                    IsEnabled = false,
                });
            }
            foreach (var row in candidates)
            {
                string name = TrayRowName(row);
                var item = new MenuFlyoutItem
                {
                    Text = name.Length > 48 ? name[..47] + "…" : name,
                    KeyboardAcceleratorTextOverride = TrayZoneName(row.Zone),
                    IsEnabled = !full,
                };
                item.Click += (_, _) => MoveTrayRow(row, zone);
                menu.Items.Add(item);
            }
            menu.Items.Add(new MenuFlyoutSeparator());
            // The picker is Atrium's own (Launchpad's), so it needs Atrium running.
            var pick = new MenuFlyoutItem { Text = Loc.T("Add app…"), IsEnabled = !full && !_trayPicking && _client.Connected };
            pick.Click += async (_, _) => await PickTrayAppsAsync(zone);
            menu.Items.Add(pick);
            var browse = new MenuFlyoutItem { Text = Loc.T("Browse…"), IsEnabled = !full };
            browse.Click += async (_, _) => await BrowseTrayApp(zone);
            menu.Items.Add(browse);
        };
        return menu;
    }

    private async Task LoadTrayAppsAsync()
    {
        if (!RefreshTrayAppsButton.IsEnabled) return;
        RefreshTrayAppsButton.IsEnabled = false;
        try
        {
            _trayApps = await _client.GetTrayAppsAsync();
            _trayAppsRead = true;
            if (!_session.Closed)
            {
                var pins = PinnedApp.DeduplicateTrayPins(CurrentSettings.TrayPins, SameTrayItem);
                if (pins.Count != CurrentSettings.TrayPins.Count) Set(s => s.TrayPins = pins);
                RefreshTrayZones();
            }
        }
        finally { if (!_session.Closed) RefreshTrayAppsButton.IsEnabled = true; }
    }

    private async void OnRefreshTrayApps(object sender, RoutedEventArgs e) => await LoadTrayAppsAsync();

    private async Task PickTrayAppsAsync(TrayZone zone)
    {
        if (_trayPicking) return;
        _trayPicking = true;
        List<PickedApp>? picked;
        try { picked = await _client.PickAppsAsync("tray"); }
        finally { _trayPicking = false; }
        if (_session.Closed || picked is not { Count: > 0 }) return;

        await AddTrayPinsAsync(zone, picked.Select(app => app.Pin with { TrayGuid = app.TrayGuid }));
    }

    private async Task BrowseTrayApp(TrayZone zone)
    {
        nint hwnd = WinRT.Interop.WindowNative.GetWindowHandle(this);
        string? path = NativeFileDialog.PickProgram(hwnd, Loc.T("Apps"), App.LogCrash);
        if (path == null || _session.Closed) return;
        await AddTrayPinsAsync(zone, [new PinnedApp(Path.GetFileNameWithoutExtension(path), path, "", "")]);
    }

    private async Task AddTrayPinsAsync(TrayZone zone, IEnumerable<PinnedApp> proposed)
    {
        List<PinnedApp> added = [];
        foreach (var pin in proposed)
        {
            // Only the core says which running icon a saved entry is (TrayApp.Matches); none is guessed from a path.
            var probe = new TrayRow(pin, _trayApps?.FirstOrDefault(app => app.Matches(pin)), TrayZone.Hidden);
            var existing = TrayRows().Values.SelectMany(list => list).FirstOrDefault(row => IsTrayEntryOf(pin, row) ||
                (probe.Live != null && ReferenceEquals(row.Live, probe.Live)));
            if (existing?.Zone == zone) continue;
            if (TrayZoneFull(zone))
            {
                ShowTrayFull(zone);
                break;
            }
            MoveTrayRow(existing ?? probe, zone);
            added.Add(existing?.Pin ?? pin);
        }

        // The core says which running icons the new entries are: it reads them from the preview.
        if (added.Count > 0 && _session.Initialized && !_session.HasPinOverflow) await _client.PreviewAsync(CurrentSettings.Clone());
        if (_session.Closed) return;
        await LoadTrayAppsAsync();
        if (!_session.Closed) SettleTrayPins(zone, added);
    }

    // An entry named by program that turns out to be a running icon keeps that icon's own identity, and
    // the icon's other entries go, so that it is saved in one region only.
    private void SettleTrayPins(TrayZone zone, IReadOnlyList<PinnedApp> added)
    {
        bool changed = false;
        foreach (var pin in added)
        {
            if (_trayApps?.FirstOrDefault(app => app.Matches(pin)) is not { } app || !TrayList(zone).Contains(pin)) continue;
            var saved = app.Pin with { Name = pin.Name.Length > 0 ? pin.Name : app.Pin.Name };
            var before = new[] { TrayZone.Resident, TrayZone.Hidden, TrayZone.Second }.Select(at => TrayList(at).ToList()).ToList();
            foreach (var at in new[] { TrayZone.Resident, TrayZone.Hidden, TrayZone.Second })
            {
                SetTrayList(at, [.. TrayList(at).Where(entry => (at == zone && entry == pin) || !app.Matches(entry))
                    .Select(entry => at == zone && entry == pin ? saved : entry)]);
                changed |= !before[(int)at].SequenceEqual(TrayList(at));
            }
        }
        if (!changed) return;
        Changed();
        RefreshTrayZones();
    }
}
