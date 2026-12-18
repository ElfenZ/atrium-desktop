using System.Collections.ObjectModel;
using System.Globalization;
using Microsoft.UI.Input;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Automation;
using Microsoft.UI.Xaml.Controls;
using Microsoft.UI.Xaml.Input;
using Microsoft.UI.Xaml.Media;
using Microsoft.UI.Xaml.Shapes;
using Windows.System;
using Windows.UI.Core;

namespace Atrium.Settings;

// The monitor capsule page (DESIGN.md §19, grouped list): display, readings, appearance, thresholds
// and the folded network group. Each card is a grouped list; the readings are rows with a grip, the
// reading's name, its live value and a switch; the short label and unit are edited inline. The
// second row's start is a row of its own between the readings, dragged wherever it should go.
public sealed partial class MainWindow
{
    private const string MonitorRowBreakTag = "__rowbreak__";

    private StackPanel MonitorPanel => SideWidgets.CapsulePanel;
    private ListView _monitorReadings = null!;
    private readonly ObservableCollection<Grid> _monitorRows = [];
    private bool _loadingMonitor;
    private NumberBox _monitorSplitNumber = null!;
    private DispatcherTimer? _monitorLiveTimer;
    private readonly Dictionary<string, TextBlock> _monitorLiveValues = [];
    private bool _monitorLiveBusy;

    private static readonly string[] MonitorNamesKeys =
    [
        "CPU temperature", "GPU temperature", "CPU fan", "GPU fan", "Middle fan", "CPU package power (RAPL)", "GPU power",
        "Disk read", "Disk write", "Dedicated GPU memory", "Shared GPU memory", "CPU load", "CPU frequency",
        "Memory usage", "GPU load", "Download speed", "Upload speed",
    ];

    private static readonly string[] MonitorDefaultLabels =
        ["CPU°", "GPU°", "CFAN", "GFAN", "MFAN", "CPWR", "GPWR", "R", "W", "VRAM", "Shared VRAM", "CPU", "CCLK", "RAM", "GPU", "↓", "↑"];

    private static readonly string[] MonitorDefaultUnits = ["°C", "°C", "RPM", "RPM / %", "RPM", "W", "W", "", "", "", "", "%", "GHz", "", "%", "", ""];

    private void LoadMonitorPage()
    {
        if (!CurrentSettings.Widgets) return;
        _loadingMonitor = true;
        MonitorPanel.Children.Clear();
        _monitorLiveValues.Clear();
        var s = CurrentSettings;
        BuildMonitorDisplay(s);
        BuildMonitorReadings(s);
        BuildMonitorAppearance(s);
        BuildMonitorThresholds(s);
        BuildMonitorNetwork(s);
        _loadingMonitor = false;
    }

    // ---- Display ----

    private void BuildMonitorDisplay(BarSettings s)
    {
        var rows = MonitorGroup(Loc.T("Position"));
        rows.Children.Add(MonitorSwitchRow(Loc.T("Show monitor capsule"), s.MonitorCapsule,
            v =>
            {
                CurrentSettings.MonitorCapsule = v;
                RefreshCapsuleCard();
            }));
        var topmost = MonitorSwitchRow(Loc.T("Always on top"), true, null, out var topmostSwitch);
        topmostSwitch.IsEnabled = false;
        topmostSwitch.Toggled += async (_, _) =>
        {
            if (!topmostSwitch.IsEnabled) return;
            topmostSwitch.IsEnabled = false;
            bool requested = topmostSwitch.IsOn;
            bool? saved = await _client.MonitorCapsuleTopmostAsync(requested);
            topmostSwitch.IsOn = saved ?? !requested;
            topmostSwitch.IsEnabled = true;
        };
        topmost.Loaded += async (_, _) =>
        {
            topmostSwitch.IsEnabled = false;
            bool? value = await _client.MonitorCapsuleTopmostAsync();
            if (!value.HasValue || !_capsuleSelected || _session.Closed) return;
            topmostSwitch.IsOn = value.Value;
            topmostSwitch.IsEnabled = true;
        };
        rows.Children.Add(topmost);
        var picker = new ComboBox { HorizontalAlignment = HorizontalAlignment.Stretch, MinWidth = 200 };
        var displayChoices = DesktopDisplay.Read().Select(d => (d.Id, d.Name)).ToList();
        if (displayChoices.All(d => d.Id != s.MonitorCapsuleDisplay))
            displayChoices.Add((s.MonitorCapsuleDisplay, Loc.T("Disconnected display (using the primary until it returns)")));
        var mode = new SegmentTrack();
        AddSegment(mode, "monitordisplaymode", "primary", Loc.T("Primary monitor only"), s.MonitorCapsuleDisplayMode == "primary",
                   _ => { CurrentSettings.MonitorCapsuleDisplayMode = "primary"; picker.Visibility = Visibility.Collapsed; });
        AddSegment(mode, "monitordisplaymode", "all", Loc.T("All monitors"), s.MonitorCapsuleDisplayMode == "all",
                   _ => { CurrentSettings.MonitorCapsuleDisplayMode = "all"; picker.Visibility = Visibility.Collapsed; });
        AddSegment(mode, "monitordisplaymode", "fixed", Loc.T("Specific monitor"), s.MonitorCapsuleDisplayMode == "fixed",
                   _ => { CurrentSettings.MonitorCapsuleDisplayMode = "fixed"; picker.Visibility = Visibility.Visible; });
        rows.Children.Add(MonitorControlRow(Loc.T("Monitor display"), mode));
        AddCombo(picker, displayChoices, s.MonitorCapsuleDisplay, v => CurrentSettings.MonitorCapsuleDisplay = v);
        picker.Visibility = s.MonitorCapsuleDisplayMode == "fixed" ? Visibility.Visible : Visibility.Collapsed;
        rows.Children.Add(picker);

        MonitorPanel.Children.Add(new TextBlock
        {
            Text = Loc.T("Drag the capsule on the desktop to move it."),
            Style = (Style)Application.Current.Resources["FootnoteStyle"],
            Margin = new Thickness(4, 0, 0, 0),
        });
    }

    // ---- Readings ----

    private void BuildMonitorReadings(BarSettings s)
    {
        var toolbar = new Grid { Margin = new Thickness(0, 6, 0, 0) };
        toolbar.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(1, GridUnitType.Star) });
        toolbar.ColumnDefinitions.Add(new ColumnDefinition { Width = GridLength.Auto });
        toolbar.Children.Add(new TextBlock
        {
            Text = Loc.T("Monitor capsule readings"),
            Style = (Style)Application.Current.Resources["SectionStyle"],
            Margin = new Thickness(4, 0, 0, 0),
        });
        var tools = new StackPanel { Orientation = Orientation.Horizontal, Spacing = 8, VerticalAlignment = VerticalAlignment.Center };
        var rowCount = MonitorSegments("monitorrows", [("single", Loc.T("Single row")), ("double", Loc.T("Double row"))], s.MonitorCapsuleRows,
            v => { CurrentSettings.MonitorCapsuleRows = v; LoadMonitorPage(); });
        tools.Children.Add(rowCount);
        var reset = new Button
        {
            Style = (Style)Application.Current.Resources["IconButtonStyle"],
            Content = new IconView { Icon = Icon.RotateClockwise, Size = IconSize.Sm },
        };
        AutomationProperties.SetName(reset, Loc.T("Restore defaults"));
        ToolTipService.SetToolTip(reset, Loc.T("Restore defaults"));
        reset.Click += (_, _) =>
        {
            ChangeMonitor(() =>
            {
                CurrentSettings.MonitorCapsuleOrder = [.. BarSettings.MonitorMetricIds];
                CurrentSettings.MonitorCapsuleLabels.Clear();
                CurrentSettings.MonitorCapsuleUnits.Clear();
                CurrentSettings.MonitorCapsuleRowBreak = "";
            });
            LoadMonitorPage();
        };
        tools.Children.Add(reset);
        Grid.SetColumn(tools, 1);
        toolbar.Children.Add(tools);
        MonitorPanel.Children.Add(toolbar);
        _monitorSplitNumber = new NumberBox { Minimum = 2, SpinButtonPlacementMode = NumberBoxSpinButtonPlacementMode.Compact, Width = 86 };
        AutomationProperties.SetName(_monitorSplitNumber, Loc.T("Second row start index"));
        _monitorSplitNumber.ValueChanged += (_, e) =>
        {
            if (_loadingMonitor) return;
            string[] enabled = [.. CurrentSettings.MonitorCapsuleOrder.Where(IsMonitorEnabled)];
            if (enabled.Length < 2) return;
            if (!double.IsFinite(e.NewValue)) { SyncMonitorSplitNumber(); return; }
            int index = Math.Clamp((int)Math.Round(e.NewValue), 2, enabled.Length);
            ChangeMonitor(() => CurrentSettings.MonitorCapsuleRowBreak = enabled[index - 1]);
            UpdateMonitorSplit();
        };
        MonitorPanel.Children.Add(MonitorControlRow(Loc.T("Second row start index"), _monitorSplitNumber));

        _monitorReadings = new ListView
        {
            ItemsSource = _monitorRows,
            SelectionMode = ListViewSelectionMode.Single,
            CanReorderItems = true,
            CanDragItems = true,
            AllowDrop = true,
            ItemContainerStyle = (Style)Application.Current.Resources["PinItemStyle"],
        };
        AutomationProperties.SetName(_monitorReadings, Loc.T("Monitor capsule readings"));
        _monitorReadings.DragItemsCompleted += (_, e) =>
        {
            if (e.DropResult == Windows.ApplicationModel.DataTransfer.DataPackageOperation.Move)
                SaveMonitorRows();
            else
                LoadMonitorRows();
        };
        _monitorReadings.KeyDown += MoveMonitorReading;
        LoadMonitorRows();

        var table = new StackPanel();
        table.Children.Add(MonitorReadingHeader());
        table.Children.Add(_monitorReadings);
        var border = new Border { Style = (Style)Application.Current.Resources["GroupStyle"], Child = table };
        MonitorPanel.Children.Add(border);
    }

    private void LoadMonitorRows()
    {
        bool loading = _loadingMonitor;
        _loadingMonitor = true;
        _monitorRows.Clear();
        _monitorLiveValues.Clear();
        foreach (string id in CurrentSettings.MonitorCapsuleOrder)
        {
            int i = Array.IndexOf(BarSettings.MonitorMetricIds, id);
            if (i >= 0) _monitorRows.Add(MonitorReadingRow(id, i));
        }
        UpdateMonitorSplit();
        _loadingMonitor = loading;
    }

    private static Grid MonitorReadingGrid(int height) => new()
    {
        Height = height,
        ColumnSpacing = 8,
        Padding = new Thickness(16, 0, 16, 0),
        ColumnDefinitions =
        {
            new ColumnDefinition { Width = new GridLength(16) },
            new ColumnDefinition { Width = new GridLength(1, GridUnitType.Star) },
            new ColumnDefinition { Width = new GridLength(72) },
            new ColumnDefinition { Width = new GridLength(96) },
            new ColumnDefinition { Width = new GridLength(72) },
            new ColumnDefinition { Width = new GridLength(44) },
        },
    };

    private static void MonitorCell(Grid row, int column, FrameworkElement cell)
    {
        Grid.SetColumn(cell, column);
        cell.VerticalAlignment = VerticalAlignment.Center;
        row.Children.Add(cell);
    }

    private static Grid MonitorReadingHeader()
    {
        var row = MonitorReadingGrid(32);
        string[] labels = [Loc.T("Reading"), Loc.T("Current value"), Loc.T("Short label"), Loc.T("Unit"), Loc.T("Show")];
        for (int i = 0; i < labels.Length; ++i)
        {
            MonitorCell(row, i + 1, new TextBlock
            {
                Text = labels[i],
                FontSize = 11,
                Foreground = Tokens.Brush("InkSecondaryBrush"),
                TextTrimming = TextTrimming.CharacterEllipsis,
                TextAlignment = i == 1 ? TextAlignment.Right : TextAlignment.Left,
            });
        }
        return row;
    }

    private static IconView MonitorGrip() => new()
    {
        Icon = Icon.GripVertical,
        Size = IconSize.Sm,
        Foreground = Tokens.Brush("InkTertiaryBrush"),
        VerticalAlignment = VerticalAlignment.Center,
    };

    private Grid MonitorReadingRow(string id, int i)
    {
        int bit = 1 << i;
        string name = Loc.T(MonitorNamesKeys[i]);
        var row = MonitorReadingGrid(44);
        row.Tag = id;
        row.Background = new SolidColorBrush(Microsoft.UI.Colors.Transparent);
        var divider = new Rectangle { Height = 1, VerticalAlignment = VerticalAlignment.Top, Fill = Tokens.Brush("SeparatorBrush") };
        Grid.SetColumn(divider, 1);
        Grid.SetColumnSpan(divider, 5);
        row.Children.Add(divider);
        MonitorCell(row, 0, MonitorGrip());
        var title = new TextBlock { Text = name, FontSize = 15, TextTrimming = TextTrimming.CharacterEllipsis };
        ToolTipService.SetToolTip(title, name);
        MonitorCell(row, 1, title);
        var live = new TextBlock
        {
            Text = "--",
            Style = (Style)Application.Current.Resources["FootnoteStyle"],
            TextAlignment = TextAlignment.Right,
            TextTrimming = TextTrimming.CharacterEllipsis,
            FontFamily = new FontFamily("Consolas"),
        };
        _monitorLiveValues[id] = live;
        MonitorCell(row, 2, live);
        var label = MonitorOverride(id, MonitorDefaultLabels[i], Loc.T("Short label"), name, a => a.MonitorCapsuleLabels);
        MonitorCell(row, 3, label);
        FrameworkElement unit = MonitorDefaultUnits[i].Length == 0
            ? new TextBlock { Text = Loc.T("Automatic"), FontSize = 12, Foreground = Tokens.Brush("InkTertiaryBrush"), Margin = new Thickness(8, 0, 0, 0) }
            : MonitorOverride(id, MonitorDefaultUnits[i], Loc.T("Unit"), name, a => a.MonitorCapsuleUnits);
        MonitorCell(row, 4, unit);
        var toggle = new ToggleSwitch
        {
            Style = (Style)Application.Current.Resources["SwitchStyle"],
            IsOn = IsMonitorEnabled(id),
            HorizontalAlignment = HorizontalAlignment.Right,
        };
        AutomationProperties.SetName(toggle, name);
        void SetInk()
        {
            title.Foreground = Tokens.Brush(toggle.IsOn ? "InkBrush" : "InkTertiaryBrush");
            live.Foreground = Tokens.Brush(toggle.IsOn ? "InkSecondaryBrush" : "InkTertiaryBrush");
            label.Foreground = title.Foreground;
            if (unit is TextBox box) box.Foreground = title.Foreground;
        }
        SetInk();
        toggle.Toggled += (_, _) => ChangeMonitor(() =>
        {
            if (toggle.IsOn) CurrentSettings.MonitorCapsuleItems |= bit;
            else CurrentSettings.MonitorCapsuleItems &= ~bit;
            SetInk();
            UpdateMonitorSplit();
        });
        MonitorCell(row, 5, toggle);
        return row;
    }

    private static Grid MonitorBreakRow()
    {
        var row = new Grid
        {
            Tag = MonitorRowBreakTag,
            Height = 32,
            ColumnSpacing = 8,
            Padding = new Thickness(16, 0, 16, 0),
            Background = new SolidColorBrush(Microsoft.UI.Colors.Transparent),
            ColumnDefinitions =
            {
                new ColumnDefinition { Width = new GridLength(16) }, new ColumnDefinition(),
                new ColumnDefinition { Width = GridLength.Auto }, new ColumnDefinition(),
            },
        };
        static Rectangle Line() => new() { Height = 1, Fill = Tokens.Brush("AccentBrush"), Opacity = .24, IsHitTestVisible = false };
        MonitorCell(row, 0, MonitorGrip());
        MonitorCell(row, 1, Line());
        MonitorCell(row, 2, new TextBlock { Text = Loc.T("Second row"), Style = (Style)Application.Current.Resources["FootnoteStyle"] });
        MonitorCell(row, 3, Line());
        AutomationProperties.SetName(row, Loc.T("Second row starts here"));
        return row;
    }

    private TextBox MonitorOverride(string id, string placeholder, string field, string name, Func<BarSettings, List<string>> read)
    {
        string prefix = id + "=";
        var box = new TextBox
        {
            Style = (Style)Application.Current.Resources["CompactFieldStyle"],
            PlaceholderText = placeholder,
            MaxLength = 24,
            MinWidth = 0,
            Text = read(CurrentSettings).FirstOrDefault(a => a.StartsWith(prefix, StringComparison.Ordinal))?[prefix.Length..] ?? "",
        };
        AutomationProperties.SetName(box, name + ": " + field);
        box.LostFocus += (_, _) =>
        {
            string text = box.Text.Trim();
            box.Text = text;
            var entries = read(CurrentSettings);
            string? previous = entries.FirstOrDefault(a => a.StartsWith(prefix, StringComparison.Ordinal));
            if ((previous ?? prefix) == prefix + text) return;
            ChangeMonitor(() =>
            {
                entries.RemoveAll(a => a.StartsWith(prefix, StringComparison.Ordinal));
                if (text.Length > 0) entries.Add(prefix + text);
            });
        };
        return box;
    }

    private void MoveMonitorReading(object sender, KeyRoutedEventArgs e)
    {
        if ((InputKeyboardSource.GetKeyStateForCurrentThread(VirtualKey.Menu) & CoreVirtualKeyStates.Down) == 0 ||
            e.Key is not (VirtualKey.Up or VirtualKey.Down))
        {
            return;
        }
        int current = _monitorReadings.SelectedIndex;
        int next = current + (e.Key == VirtualKey.Up ? -1 : 1);
        if (current < 0 || next < 0 || next >= _monitorRows.Count) return;
        _monitorRows.Move(current, next);
        _monitorReadings.SelectedIndex = next;
        _monitorReadings.ScrollIntoView(_monitorRows[next]);
        e.Handled = true;
        SaveMonitorRows();
    }

    private void SaveMonitorRows()
    {
        var order = _monitorRows.Select(r => (string)r.Tag).Where(tag => tag != MonitorRowBreakTag).ToList();
        int before = _monitorRows.TakeWhile(r => (string)r.Tag != MonitorRowBreakTag).Count(r => IsMonitorEnabled((string)r.Tag));
        string[] enabled = [.. order.Where(IsMonitorEnabled)];
        bool hasBreak = _monitorRows.Any(r => (string)r.Tag == MonitorRowBreakTag);
        if (hasBreak && (before <= 0 || before >= enabled.Length))
        {
            LoadMonitorRows();
            return;
        }
        string nextBreak = hasBreak && order.SequenceEqual(CurrentSettings.MonitorCapsuleOrder)
            ? enabled[before] : CurrentSettings.MonitorCapsuleRowBreak;
        if (!order.SequenceEqual(CurrentSettings.MonitorCapsuleOrder) || nextBreak != CurrentSettings.MonitorCapsuleRowBreak)
        {
            ChangeMonitor(() =>
            {
                CurrentSettings.MonitorCapsuleOrder = order;
                CurrentSettings.MonitorCapsuleRowBreak = nextBreak;
            });
        }
        UpdateMonitorSplit();
    }

    private bool IsMonitorEnabled(string id)
    {
        int i = Array.IndexOf(BarSettings.MonitorMetricIds, id);
        return i >= 0 && (CurrentSettings.MonitorCapsuleItems & (1 << i)) != 0;
    }

    private void UpdateMonitorSplit()
    {
        var s = CurrentSettings;
        string? target = s.MonitorSecondRowStart();
        var divider = _monitorRows.FirstOrDefault(r => (string)r.Tag == MonitorRowBreakTag);
        if (target == null && divider != null) _monitorRows.Remove(divider);
        if (target != null)
        {
            if (divider == null) _monitorRows.Add(MonitorBreakRow());
            MoveMonitorBreak(target);
        }
        SyncMonitorSplitNumber();
    }

    private void MoveMonitorBreak(string id)
    {
        var divider = _monitorRows.FirstOrDefault(r => (string)r.Tag == MonitorRowBreakTag);
        if (divider == null) return;
        int from = _monitorRows.IndexOf(divider);
        int to = _monitorRows.IndexOf(_monitorRows.First(r => (string)r.Tag == id));
        if (from < to) --to;
        if (from != to) _monitorRows.Move(from, to);
    }

    private void SyncMonitorSplitNumber()
    {
        string[] enabled = [.. CurrentSettings.MonitorCapsuleOrder.Where(IsMonitorEnabled)];
        bool visible = enabled.Length >= 2 && CurrentSettings.MonitorCapsuleRows == "double";
        if (_monitorSplitNumber.Parent is Grid row)
            row.Visibility = visible ? Visibility.Visible : Visibility.Collapsed;
        if (!visible) return;
        bool loading = _loadingMonitor;
        _loadingMonitor = true;
        _monitorSplitNumber.Maximum = enabled.Length;
        int before = _monitorRows.TakeWhile(r => (string)r.Tag != MonitorRowBreakTag).Count(r => IsMonitorEnabled((string)r.Tag));
        _monitorSplitNumber.Value = Math.Clamp(before + 1, 2, enabled.Length);
        _loadingMonitor = loading;
    }

    // ---- Appearance ----

    private void BuildMonitorAppearance(BarSettings s)
    {
        var rows = MonitorGroup(Loc.T("Appearance"));
        var numbers = new Grid { ColumnSpacing = 12 };
        numbers.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(1, GridUnitType.Star) });
        numbers.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(1, GridUnitType.Star) });
        var font = MonitorNumber(Loc.T("Font size"), s.MonitorCapsuleFontSize, 10, 18, v => CurrentSettings.MonitorCapsuleFontSize = v);
        var padding = MonitorNumber(Loc.T("Inner padding"), s.MonitorCapsulePadding, 2, 14, v => CurrentSettings.MonitorCapsulePadding = v);
        Grid.SetColumn(padding, 1);
        numbers.Children.Add(font);
        numbers.Children.Add(padding);
        rows.Children.Add(new Border { Padding = new Thickness(16, 8, 16, 8), Child = numbers });

        rows.Children.Add(MonitorControlRow(Loc.T("Capsule height"), MonitorSegments("monitorheight",
            [("compact", Loc.T("Compact")), ("standard", Loc.T("Standard")), ("spacious", Loc.T("Spacious"))], s.MonitorCapsuleHeight,
            v => CurrentSettings.MonitorCapsuleHeight = v)));
        rows.Children.Add(MonitorControlRow(Loc.T("Reading layout"), MonitorSegments("monitorlayout",
            [("inline", Loc.T("Label beside value")), ("stacked", Loc.T("Label above value"))], s.MonitorCapsuleLayout,
            v => CurrentSettings.MonitorCapsuleLayout = v)));

        var colorBox = new TextBox
        {
            Text = $"#{s.MonitorCapsuleInkColor:X6}",
            MaxLength = 7,
            Header = Loc.T("Custom text color"),
            Visibility = s.MonitorCapsuleInk == "custom" ? Visibility.Visible : Visibility.Collapsed,
            Tag = s.MonitorCapsuleInkColor
        };
        colorBox.LostFocus += (_, _) => CommitHex(colorBox, () => CurrentSettings.MonitorCapsuleInkColor,
            v => CurrentSettings.MonitorCapsuleInkColor = v);
        var ink = MonitorSegments("monitorink",
            [("taskbar", Loc.T("Follow taskbar")), ("light", Loc.T("Light")), ("dark", Loc.T("Dark")), ("custom", Loc.T("Custom"))],
            s.MonitorCapsuleInk, v =>
            {
                CurrentSettings.MonitorCapsuleInk = v;
                colorBox.Visibility = v == "custom" ? Visibility.Visible : Visibility.Collapsed;
            });
        rows.Children.Add(MonitorControlRow(Loc.T("Text color"), ink));
        rows.Children.Add(colorBox);
    }

    // ---- Thresholds ----

    private void BuildMonitorThresholds(BarSettings s)
    {
        var rows = MonitorGroup(Loc.T("Thresholds"));
        rows.Children.Add(MonitorSwitchRow(Loc.T("Color values by threshold"), s.MonitorCapsuleThresholds, v => CurrentSettings.MonitorCapsuleThresholds = v));
        var colors = new Grid { ColumnSpacing = 12 };
        for (int i = 0; i < 3; ++i) colors.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(1, GridUnitType.Star) });
        var normal = MonitorHex(Loc.T("Normal color"), s.MonitorCapsuleNormalColor, v => CurrentSettings.MonitorCapsuleNormalColor = v);
        var warning = MonitorHex(Loc.T("Warning color"), s.MonitorCapsuleWarningColor, v => CurrentSettings.MonitorCapsuleWarningColor = v);
        var critical = MonitorHex(Loc.T("Critical color"), s.MonitorCapsuleCriticalColor, v => CurrentSettings.MonitorCapsuleCriticalColor = v);
        Grid.SetColumn(warning, 1);
        Grid.SetColumn(critical, 2);
        colors.Children.Add(normal);
        colors.Children.Add(warning);
        colors.Children.Add(critical);
        rows.Children.Add(new Border { Padding = new Thickness(16, 4, 16, 12), Child = colors });
        rows.Children.Add(MonitorLimitTable(s));
        MonitorPanel.Children.Add(new TextBlock
        {
            Text = Loc.T("Warning must be below critical."),
            Style = (Style)Application.Current.Resources["FootnoteStyle"],
            Margin = new Thickness(4, 0, 0, 0),
        });
    }

    private Border MonitorLimitTable(BarSettings s)
    {
        var table = new Grid { ColumnSpacing = 12, RowSpacing = 8 };
        table.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(1, GridUnitType.Star) });
        table.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(120) });
        table.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(120) });
        for (int row = 0; row <= 5; ++row)
            table.RowDefinitions.Add(new RowDefinition { Height = GridLength.Auto });
        void Cell(FrameworkElement e, int row, int column)
        {
            Grid.SetRow(e, row);
            Grid.SetColumn(e, column);
            table.Children.Add(e);
        }
        Cell(new TextBlock { Text = Loc.T("Reading"), Style = (Style)Application.Current.Resources["FootnoteStyle"] }, 0, 0);
        Cell(new TextBlock { Text = Loc.T("Warning"), Style = (Style)Application.Current.Resources["FootnoteStyle"] }, 0, 1);
        Cell(new TextBlock { Text = Loc.T("Critical"), Style = (Style)Application.Current.Resources["FootnoteStyle"] }, 0, 2);
        var limits = new (string Name, Func<BarSettings, double> Warning, Func<BarSettings, double> Critical,
            Action<BarSettings, double> SetWarning, Action<BarSettings, double> SetCritical, double Max)[]
        {
            (Loc.T("Load (%)"), a => a.MonitorCapsuleLoadWarning, a => a.MonitorCapsuleLoadCritical,
                (a, v) => a.MonitorCapsuleLoadWarning = v, (a, v) => a.MonitorCapsuleLoadCritical = v, 100),
            (Loc.T("Temperature (°C)"), a => a.MonitorCapsuleTemperatureWarning, a => a.MonitorCapsuleTemperatureCritical,
                (a, v) => a.MonitorCapsuleTemperatureWarning = v, (a, v) => a.MonitorCapsuleTemperatureCritical = v, 125),
            (Loc.T("Disk I/O (MiB/s)"), a => a.MonitorCapsuleDiskWarning, a => a.MonitorCapsuleDiskCritical,
                (a, v) => a.MonitorCapsuleDiskWarning = v, (a, v) => a.MonitorCapsuleDiskCritical = v, 10000),
            (Loc.T("Upload (MiB/s)"), a => a.MonitorCapsuleUploadWarning, a => a.MonitorCapsuleUploadCritical,
                (a, v) => a.MonitorCapsuleUploadWarning = v, (a, v) => a.MonitorCapsuleUploadCritical = v, 10000),
            (Loc.T("Download (MiB/s)"), a => a.MonitorCapsuleDownloadWarning, a => a.MonitorCapsuleDownloadCritical,
                (a, v) => a.MonitorCapsuleDownloadWarning = v, (a, v) => a.MonitorCapsuleDownloadCritical = v, 10000),
        };
        for (int i = 0; i < limits.Length; ++i)
        {
            var (name, warning, critical, setWarning, setCritical, max) = limits[i];
            int row = i + 1;
            var note = new TextBlock
            {
                Text = name,
                Style = (Style)Application.Current.Resources["RowNoteStyle"],
                VerticalAlignment = VerticalAlignment.Center,
            };
            Cell(note, row, 0);
            var w = MonitorNumber("", warning(s), 0, max, v => setWarning(CurrentSettings, v), v => v < critical(CurrentSettings));
            AutomationProperties.SetName(w, name + ": " + Loc.T("Warning"));
            var c = MonitorNumber("", critical(s), 0, max, v => setCritical(CurrentSettings, v), v => v > warning(CurrentSettings));
            AutomationProperties.SetName(c, name + ": " + Loc.T("Critical"));
            Cell(w, row, 1);
            Cell(c, row, 2);
        }
        return new Border { Padding = new Thickness(16, 4, 16, 12), Child = table };
    }

    // ---- Network (folded by default) ----

    private void BuildMonitorNetwork(BarSettings s)
    {
        var adapters = ConnectedMonitorAdapters().Select(a => (Value: a, Label: a)).ToList();
        if (s.MonitorCapsuleNetworkAdapter.Length > 0 && adapters.All(a => a.Value != s.MonitorCapsuleNetworkAdapter))
            adapters.Add((s.MonitorCapsuleNetworkAdapter, Loc.F("{0} (not connected)", s.MonitorCapsuleNetworkAdapter)));
        adapters.Insert(0, ("", Loc.T("Automatic")));
        var adapter = new ComboBox { HorizontalAlignment = HorizontalAlignment.Stretch, Header = Loc.T("Preferred network adapter") };
        AddCombo(adapter, adapters, s.MonitorCapsuleNetworkAdapter, v => CurrentSettings.MonitorCapsuleNetworkAdapter = v);
        var unit = MonitorSegments("monitornetunit", [("auto", Loc.T("Automatic")), ("kb", "KB/s"), ("mb", "MB/s")], s.MonitorCapsuleNetworkUnit,
            v => CurrentSettings.MonitorCapsuleNetworkUnit = v);
        var content = new StackPanel { Spacing = 12, Margin = new Thickness(0, 0, 0, 12) };
        content.Children.Add(adapter);
        content.Children.Add(MonitorControlRow(Loc.T("Network speed unit"), unit));

        var host = new Border
        {
            Visibility = Visibility.Collapsed,
            Opacity = 0,
            Padding = new Thickness(16, 0, 16, 0),
            Child = content
        };
        var chevronRotate = new RotateTransform();
        var chevron = new IconView
        {
            Icon = Icon.ChevronDown,
            Size = IconSize.Sm,
            Foreground = Tokens.Brush("InkSecondaryBrush"),
            VerticalAlignment = VerticalAlignment.Center,
            RenderTransform = chevronRotate,
            HorizontalAlignment = HorizontalAlignment.Right
        };
        var header = new Grid();
        header.Children.Add(new TextBlock
        {
            Text = Loc.T("Network"),
            Style = (Style)Application.Current.Resources["RowTitleStyle"],
            VerticalAlignment = VerticalAlignment.Center,
        });
        header.Children.Add(chevron);
        var button = new Button
        {
            HorizontalAlignment = HorizontalAlignment.Stretch,
            HorizontalContentAlignment = HorizontalAlignment.Stretch,
            Background = new SolidColorBrush(Microsoft.UI.Colors.Transparent),
            BorderThickness = new Thickness(0),
            Padding = new Thickness(16, 0, 12, 0),
            Height = 56,
            Content = header,
        };
        AutomationProperties.SetName(button, Loc.T("Network"));
        bool open = false;
        button.Click += (_, _) =>
        {
            open = !open;
            DisclosureAnimator.Toggle(host, content, chevronRotate, open);
        };
        var card = new Border { Style = (Style)Application.Current.Resources["GroupStyle"] };
        var stack = new StackPanel();
        stack.Children.Add(button);
        stack.Children.Add(host);
        card.Child = stack;
        MonitorPanel.Children.Add(card);
    }

    // ---- Live values ----

    private void StartMonitorLive()
    {
        StopMonitorLive();
        _monitorLiveTimer = new DispatcherTimer { Interval = TimeSpan.FromMilliseconds(1000) };
        _monitorLiveTimer.Tick += async (_, _) => await RefreshMonitorLiveAsync();
        _monitorLiveTimer.Start();
        _ = RefreshMonitorLiveAsync();
    }

    private void StopMonitorLive()
    {
        if (_monitorLiveTimer == null) return;
        _monitorLiveTimer.Stop();
        _monitorLiveTimer = null;
        _ = _client.TelemetryAsync(false);
    }

    private async Task RefreshMonitorLiveAsync()
    {
        if (_monitorLiveBusy || _loading) return;
        _monitorLiveBusy = true;
        try
        {
            var metrics = await _client.TelemetryAsync(true);
            if (metrics == null) return;
            for (int i = 0; i < BarSettings.MonitorMetricIds.Length; ++i)
            {
                string id = BarSettings.MonitorMetricIds[i];
                if (!_monitorLiveValues.TryGetValue(id, out var text)) continue;
                text.Text = metrics.TryGetValue(id, out double value) ? FormatMonitorValue(i, value) : "--";
            }
        }
        finally { _monitorLiveBusy = false; }
    }

    private static string FormatMonitorValue(int index, double value)
    {
        var inv = CultureInfo.InvariantCulture;
        static string Rate(double bps) => bps < 1024 ? $"{Math.Round(bps):0} B/s"
            : bps < 1048576 ? $"{bps / 1024:0.#} KB/s"
            : bps < 1073741824 ? $"{bps / 1048576:0.#} MB/s"
            : $"{bps / 1073741824:0.#} GB/s";
        return index switch
        {
            0 or 1 => Math.Round(value).ToString("0", inv) + " °C",
            2 or 3 or 4 => Math.Round(value).ToString("0", inv) + " RPM",
            5 or 6 => value.ToString("0.0", inv) + " W",
            7 or 8 or 15 or 16 => Rate(value),
            9 or 10 => (value / 1073741824.0).ToString("0.0", inv) + " GiB",
            11 or 13 or 14 => Math.Round(value).ToString("0", inv) + "%",
            12 => value.ToString("0.00", inv) + " GHz",
            _ => value.ToString("0.#", inv),
        };
    }

    // ---- Building blocks ----

    private StackPanel MonitorGroup(string name)
    {
        MonitorPanel.Children.Add(new TextBlock
        {
            Text = name,
            Style = (Style)Application.Current.Resources["SectionStyle"],
            Margin = new Thickness(4, 8, 0, 0),
        });
        var rows = new StackPanel();
        MonitorPanel.Children.Add(new Border { Style = (Style)Application.Current.Resources["GroupStyle"], Child = rows });
        return rows;
    }

    private void ChangeMonitor(Action apply)
    {
        if (_loading || _loadingMonitor) return;
        apply();
        Changed();
    }

    private Grid MonitorSwitchRow(string name, bool on, Action<bool> save) => MonitorSwitchRow(name, on, save, out _);

    private Grid MonitorSwitchRow(string name, bool on, Action<bool>? save, out ToggleSwitch toggle)
    {
        var control = new ToggleSwitch { Style = (Style)Application.Current.Resources["SwitchStyle"], IsOn = on, VerticalAlignment = VerticalAlignment.Center };
        toggle = control;
        AutomationProperties.SetName(control, name);
        if (save != null) control.Toggled += (_, _) => ChangeMonitor(() => save(control.IsOn));
        var row = new Grid { ColumnSpacing = 12, MinHeight = 56, Padding = new Thickness(16, 0, 12, 0) };
        row.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(1, GridUnitType.Star) });
        row.ColumnDefinitions.Add(new ColumnDefinition { Width = GridLength.Auto });
        var title = new TextBlock { Text = name, Style = (Style)Application.Current.Resources["RowTitleStyle"], VerticalAlignment = VerticalAlignment.Center };
        Grid.SetColumn(toggle, 1);
        row.Children.Add(title);
        row.Children.Add(toggle);
        return row;
    }

    private static Grid MonitorControlRow(string name, FrameworkElement control)
    {
        var row = new Grid { ColumnSpacing = 12, MinHeight = 56, Padding = new Thickness(16, 0, 12, 0) };
        row.ColumnDefinitions.Add(new ColumnDefinition { Width = GridLength.Auto });
        row.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(1, GridUnitType.Star) });
        var title = new TextBlock { Text = name, Style = (Style)Application.Current.Resources["RowTitleStyle"], VerticalAlignment = VerticalAlignment.Center };
        control.HorizontalAlignment = HorizontalAlignment.Right;
        control.VerticalAlignment = VerticalAlignment.Center;
        Grid.SetColumn(control, 1);
        row.Children.Add(title);
        row.Children.Add(control);
        return row;
    }

    private SegmentTrack MonitorSegments(string group, (string Value, string Label)[] options, string current, Action<string> save)
    {
        var track = new SegmentTrack();
        foreach (var (value, label) in options)
            AddSegment(track, group, value, label, current == value, save);
        return track;
    }

    private void AddSegment(SegmentTrack track, string group, string value, string label, bool selected, Action<string> save)
    {
        var button = new RadioButton
        {
            GroupName = group,
            Content = label,
            Tag = value,
            Style = (Style)Application.Current.Resources["SegmentStyle"],
            IsChecked = selected,
        };
        button.Checked += (_, _) => ChangeMonitor(() => save(value));
        track.Children.Add(button);
    }

    private void AddCombo(ComboBox box, IReadOnlyList<(string Value, string Label)> options, string current, Action<string> save)
    {
        foreach (var (value, label) in options) box.Items.Add(new ComboBoxItem { Content = label, Tag = value });
        box.SelectedItem = box.Items.OfType<ComboBoxItem>().FirstOrDefault(i => (string)i.Tag == current);
        box.SelectionChanged += (_, _) => { if (box.SelectedItem is ComboBoxItem { Tag: string value }) ChangeMonitor(() => save(value)); };
    }

    private NumberBox MonitorNumber(string name, double value, double minimum, double maximum, Action<double> save, Func<double, bool>? valid = null)
    {
        var box = new NumberBox
        {
            Header = name,
            Value = value,
            Minimum = minimum,
            Maximum = maximum,
            SpinButtonPlacementMode = NumberBoxSpinButtonPlacementMode.Compact,
            HorizontalAlignment = HorizontalAlignment.Stretch,
        };
        box.ValueChanged += (_, e) =>
        {
            if (e.NewValue == value) return;
            if (double.IsNaN(e.NewValue) || valid?.Invoke(e.NewValue) == false) box.Value = value;
            else ChangeMonitor(() => { value = e.NewValue; save(value); });
        };
        return box;
    }

    private static TextBox MonitorHex(string name, int value, Action<int> save)
    {
        var box = new TextBox
        {
            Header = name,
            Text = $"#{value:X6}",
            MaxLength = 7,
            Tag = value
        };
        box.LostFocus += (_, _) => CommitHex(box, () => (int)box.Tag, save);
        return box;
    }

    private static void CommitHex(TextBox box, Func<int> current, Action<int> save)
    {
        int before = current();
        if (box.Text.Length == 7 && box.Text[0] == '#' &&
            int.TryParse(box.Text.AsSpan(1), NumberStyles.AllowHexSpecifier, CultureInfo.InvariantCulture, out int rgb) && rgb != before)
        {
            box.Tag = rgb;
            save(rgb);
        }
        box.Text = $"#{current():X6}";
    }
}
