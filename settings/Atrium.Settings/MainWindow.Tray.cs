using System.Collections.ObjectModel;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Automation;
using Microsoft.UI.Xaml.Controls;

namespace Atrium.Settings;

public sealed partial class MainWindow
{
    private List<TrayApp>? _trayApps;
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

    private static string TrayPinName(PinnedApp pin) => pin.Name.Length > 0 ? pin.Name :
        pin.Path.Length > 0 ? Path.GetFileNameWithoutExtension(pin.Path) :
        pin.Aumid.Length > 0 ? pin.Aumid : Loc.T("Tray icon");

    private void LoadTrayPage()
    {
        MergePinnedTrayTasksSwitch.IsOn = CurrentSettings.MergePinnedTrayTasks;
        RefreshTrayPins(TrayPinsList.SelectedIndex);
    }

    private void OnMergePinnedTrayTasksToggled(object sender, RoutedEventArgs e)
    {
        if (!_loading) Set(s => s.MergePinnedTrayTasks = MergePinnedTrayTasksSwitch.IsOn);
    }

    private void RefreshTrayPins(int selectedIndex)
    {
        var pins = CurrentSettings.TrayPins;
        var live = _trayApps ?? [];
        TrayPinsList.Items.Clear();
        for (int i = 0; i < pins.Count; i++)
        {
            int index = i;
            var pin = pins[i];
            var app = live.FirstOrDefault(app => app.Matches(pin));
            AddTrayRow(pin, app, true, () => RemoveTrayPin(index));
        }
        foreach (var app in live.Where(app => !pins.Any(pin => app.Matches(pin))))
            AddTrayRow(app.Pin, app, false, () => AddTrayPins([app.Pin]));
        TrayPinsList.SelectedIndex = pins.Count == 0 || selectedIndex < 0 ? -1 : Math.Min(selectedIndex, pins.Count - 1);
        TrayAppsStatus.Text = Loc.T(_trayApps == null ? "Tray list unavailable. You can still add an app manually." :
            _trayApps.Count == 0 ? "No running tray apps can be pinned." : "");
        TrayAppsStatus.Visibility = TrayAppsStatus.Text.Length == 0 ? Visibility.Collapsed : Visibility.Visible;
        UpdateTrayPinButtons();
    }

    private void AddTrayRow(PinnedApp pin, TrayApp? app, bool isPinned, Action toggle)
    {
        string label = app is { Label.Length: > 0 } ? app.Label : TrayPinName(pin);
        var box = new CheckBox
        {
            MinWidth = 0,
            IsChecked = isPinned,
            IsEnabled = isPinned || CurrentSettings.TrayPins.Count < BarSettings.MaxTrayPins,
        };
        AutomationProperties.SetName(box, label);
        var title = new TextBlock { Text = label, TextWrapping = TextWrapping.Wrap, VerticalAlignment = VerticalAlignment.Center };
        var content = new Grid { ColumnSpacing = 8 };
        content.ColumnDefinitions.Add(new ColumnDefinition { Width = GridLength.Auto });
        content.ColumnDefinitions.Add(new ColumnDefinition());
        Grid.SetColumn(title, 1);
        content.Children.Add(box);
        content.Children.Add(title);
        // The checkbox toggles the pin; the label and the rest of the row select it for reordering.
        var row = new ListViewItem { Content = content, HorizontalContentAlignment = HorizontalAlignment.Stretch };
        AutomationProperties.SetName(row, label);
        box.Click += (_, _) => toggle();
        TrayPinsList.Items.Add(row);
    }

    private async Task LoadTrayAppsAsync()
    {
        if (!RefreshTrayAppsButton.IsEnabled) return;
        RefreshTrayAppsButton.IsEnabled = false;
        try
        {
            _trayApps = await _client.GetTrayAppsAsync();
            if (!_session.Closed)
            {
                var pins = PinnedApp.DeduplicateTrayPins(CurrentSettings.TrayPins, SameTrayItem);
                if (pins.Count != CurrentSettings.TrayPins.Count) Set(s => s.TrayPins = pins);
                RefreshTrayPins(TrayPinsList.SelectedIndex);
            }
        }
        finally { if (!_session.Closed) RefreshTrayAppsButton.IsEnabled = true; }
    }

    private async void OnRefreshTrayApps(object sender, RoutedEventArgs e) => await LoadTrayAppsAsync();

    private void UpdateTrayPinButtons()
    {
        int index = TrayPinsList.SelectedIndex;
        int count = CurrentSettings.TrayPins.Count;
        TrayPinUp.IsEnabled = index > 0 && index < count;
        TrayPinDown.IsEnabled = index >= 0 && index < count - 1;
    }

    private void OnTrayPinSelectionChanged(object sender, SelectionChangedEventArgs e) => UpdateTrayPinButtons();

    private async void OnAddTrayApps(object sender, RoutedEventArgs e)
    {
        AddTrayAppsButton.IsEnabled = false;
        List<PickedApp>? picked;
        try { picked = await _client.PickAppsAsync("tray"); }
        finally { if (!_session.Closed) AddTrayAppsButton.IsEnabled = true; }
        if (_session.Closed || picked is not { Count: > 0 }) return;

        AddTrayPins(picked.Select(app => app.Pin with { TrayGuid = app.TrayGuid }));
        await LoadTrayAppsAsync();
    }

    private void OnBrowseTrayApp(object sender, RoutedEventArgs e)
    {
        nint hwnd = WinRT.Interop.WindowNative.GetWindowHandle(this);
        string? path = NativeFileDialog.PickProgram(hwnd, Loc.T("Apps"), App.LogCrash);
        if (path != null && !_session.Closed)
            AddTrayPins([new PinnedApp(Path.GetFileNameWithoutExtension(path), path, "", "")]);
    }

    private void AddTrayPins(IEnumerable<PinnedApp> proposed)
    {
        List<PinnedApp> pins = [.. CurrentSettings.TrayPins];
        int firstNew = pins.Count;
        foreach (var pin in proposed)
        {
            if (pins.Count >= BarSettings.MaxTrayPins) break;
            if (!pins.Any(existing => SameTrayItem(existing, pin)))
                pins.Add(pin);
        }
        if (pins.Count == firstNew) return;
        Set(s => s.TrayPins = pins);
        RefreshTrayPins(firstNew);
    }

    private void MoveTrayPin(int delta)
    {
        int from = TrayPinsList.SelectedIndex, to = from + delta;
        List<PinnedApp> pins = [.. CurrentSettings.TrayPins];
        if (from < 0 || from >= pins.Count || to < 0 || to >= pins.Count) return;
        (pins[from], pins[to]) = (pins[to], pins[from]);
        Set(s => s.TrayPins = pins);
        RefreshTrayPins(to);
    }

    private void OnMoveTrayPinUp(object sender, RoutedEventArgs e) => MoveTrayPin(-1);
    private void OnMoveTrayPinDown(object sender, RoutedEventArgs e) => MoveTrayPin(1);

    private void RemoveTrayPin(int index)
    {
        List<PinnedApp> pins = [.. CurrentSettings.TrayPins];
        if (index < 0 || index >= pins.Count) return;
        var selected = pins[index];
        pins.RemoveAll(pin => SameTrayItem(pin, selected));
        Set(s => s.TrayPins = pins);
        RefreshTrayPins(index);
    }
}
