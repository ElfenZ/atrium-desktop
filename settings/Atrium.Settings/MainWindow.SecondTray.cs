using System.Runtime.InteropServices.WindowsRuntime;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;
using Microsoft.UI.Xaml.Media;
using Microsoft.UI.Xaml.Media.Imaging;

namespace Atrium.Settings;

// The second tray's own options (the tray page's inspector) and its illustration: the direction, the
// sizes, the place on the chosen display (thousandths of the room left in the work area) and its own
// glass, which the material page borrows. The body is drawn as the core lays it out (SecondTrayLayout).
public sealed partial class MainWindow
{
    private sealed record SecondTrayJob(BarSettings Material, double W, double H, double Rs, GlassTile Tile, Lazy<Photo> Photo, int Id);

    private SliderTile? _secondTrayX, _secondTrayY;
    private SliderTile? _secondTrayWidth, _secondTrayHeight, _secondTrayIconSize, _secondTraySpacing, _secondTrayRadius;
    private List<DesktopDisplay> _secondTrayDisplays = [];
    private bool _loadingSecondTray;
    private LatestWorker<SecondTrayJob>? _secondTrayWorker;
    private readonly Image _secondTrayGlass = new() { Stretch = Stretch.Fill, IsHitTestVisible = false };
    private readonly Canvas _secondTrayIcons = new() { IsHitTestVisible = false };
    private string _secondTrayIconKey = "", _secondTrayGlassKey = "";
    private int _secondTrayPosted;

    private bool SecondTrayPreviewShown => _windowLoaded &&
        (ReferenceEquals(_sides[_page], SideTray) || (_page == MaterialPage && _materialSurface == MaterialSurface.SecondTray));

    private void InitSecondTray()
    {
        SliderTile Position(string title, Action<BarSettings, int> save)
        {
            var tile = new SliderTile { Flat = true };
            tile.Configure(title, 0, 100, 1, "%");
            tile.UserValueChanged += value =>
            {
                if (_loading || _loadingSecondTray) return;
                save(CurrentSettings, (int)Math.Clamp(Math.Round(value * 10), 0, 1000));
                Changed();
            };
            SecondTrayPositionRows.Children.Add(tile);
            return tile;
        }
        _secondTrayX = Position(Loc.T("Horizontal position"), (s, v) => s.SecondTrayX = v);
        _secondTrayY = Position(Loc.T("Vertical position"), (s, v) => s.SecondTrayY = v);

        SliderTile Size(string title, double min, double max, Action<BarSettings, double> save)
        {
            var tile = new SliderTile { Flat = true };
            tile.Configure(title, min, max, 1, "px");
            tile.UserValueChanged += value =>
            {
                if (_loading || _loadingSecondTray) return;
                save(CurrentSettings, Math.Round(value));
                Changed(); // redraws the preview: what is automatic follows
            };
            SecondTraySizeRows.Children.Add(tile);
            return tile;
        }
        // Width and height are kept by the axis they run on, so turning the tray swaps them.
        _secondTrayWidth = Size(Loc.T("Width"), MinSecondTraySide, 4000, (s, v) => SetSecondTraySide(s, true, v));
        _secondTrayHeight = Size(Loc.T("Height"), MinSecondTraySide, 4000, (s, v) => SetSecondTraySide(s, false, v));
        _secondTrayIconSize = Size(Loc.T("Icon size"), 16, 64, (s, v) => s.SecondTrayIconSize = v);
        _secondTraySpacing = Size(Loc.T("Icon spacing"), 2, 40, (s, v) => s.SecondTrayIconSpacing = v);
        _secondTrayRadius = Size(Loc.T("Corner radius"), 0, 80, (s, v) => s.SecondTrayCornerRadius = v);
        _secondTrayWidth.AutoRequested += () => AutomaticSecondTraySide(true);
        _secondTrayHeight.AutoRequested += () => AutomaticSecondTraySide(false);
        SecondTrayCanvas.Children.Add(_secondTrayGlass);
        SecondTrayCanvas.Children.Add(_secondTrayIcons);
    }

    private void LoadSecondTray()
    {
        _loadingSecondTray = true;
        var s = CurrentSettings;
        SecondTraySwitch.IsOn = s.SecondTray;
        (s.SecondTrayVertical ? SecondTrayUpright : SecondTrayFlat).IsChecked = true;
        LoadSecondTrayDisplays();
        _secondTrayX?.SetValue(s.SecondTrayX / 10.0);
        _secondTrayY?.SetValue(s.SecondTrayY / 10.0);
        UpdateSecondTrayOptions();
        _loadingSecondTray = false;
        SyncSecondTraySize(TrayRows());
    }

    private const double MinSecondTraySide = 24;

    private static void SetSecondTraySide(BarSettings s, bool width, double value)
    {
        if (width != s.SecondTrayVertical) s.SecondTrayLength = value;
        else s.SecondTrayBreadth = value;
    }

    private void AutomaticSecondTraySide(bool width)
    {
        SetSecondTraySide(CurrentSettings, width, 0);
        Changed();
        (width ? _secondTrayWidth : _secondTrayHeight)?.Focus(FocusState.Programmatic);
    }

    // The work area the tray goes to, DIP.
    private (double Width, double Height) SecondTrayScreen()
    {
        var s = CurrentSettings;
        var display = _secondTrayDisplays.FirstOrDefault(d => d.Id == s.SecondTrayDisplay) ??
                      _secondTrayDisplays.FirstOrDefault(d => d.Primary);
        return display is { WorkWidth: > 0, WorkHeight: > 0, Scale: > 0 }
            ? (display.WorkWidth / display.Scale, display.WorkHeight / display.Scale)
            : (1920, 1040);
    }

    // The tray as the desktop would draw it: its running icons, or four samples while none runs.
    private (SecondTrayLayout Layout, List<TrayRow> Running, int Count) SecondTrayNow(Dictionary<TrayZone, List<TrayRow>> rows)
    {
        var running = rows[TrayZone.Second].Where(row => row.Live != null).Take(BarSettings.MaxTrayPins).ToList();
        int count = running.Count == 0 ? 4 : running.Count;
        var (screenWidth, screenHeight) = SecondTrayScreen();
        return (SecondTrayLayout.Arrange(CurrentSettings, count, screenWidth, screenHeight), running, count);
    }

    // The sliders only show the settings: a value the screen or the icons overrule is not written back.
    private void SyncSecondTraySize(Dictionary<TrayZone, List<TrayRow>> rows)
    {
        if (_secondTrayWidth == null) return;
        bool was = _loadingSecondTray;
        _loadingSecondTray = true;
        var s = CurrentSettings;
        var layout = SecondTrayNow(rows).Layout;
        var (screenWidth, screenHeight) = SecondTrayScreen();
        void Side(SliderTile tile, bool width, string back)
        {
            double saved = width != s.SecondTrayVertical ? s.SecondTrayLength : s.SecondTrayBreadth;
            double limit = Math.Floor((width ? screenWidth : screenHeight) - 2 * SecondTrayLayout.Margin);
            tile.SetRange(MinSecondTraySide, Math.Clamp(limit, MinSecondTraySide + 1, 4000));
            tile.SetValue(saved > 0 ? saved : width ? layout.Width : layout.Height);
            tile.ShowAuto(saved <= 0, back);
        }
        Side(_secondTrayWidth, true, Loc.T("Use automatic width"));
        Side(_secondTrayHeight!, false, Loc.T("Use automatic height"));
        _secondTrayIconSize!.SetValue(s.SecondTrayIconSize);
        _secondTraySpacing!.SetValue(s.SecondTrayIconSpacing);
        _secondTrayRadius!.SetValue(s.SecondTrayCornerRadius);
        _loadingSecondTray = was;
    }

    private void LoadSecondTrayDisplays()
    {
        bool was = _loadingSecondTray;
        _loadingSecondTray = true;
        string current = CurrentSettings.SecondTrayDisplay;
        _secondTrayDisplays = DesktopDisplay.Read();
        var choices = _secondTrayDisplays.Select(d => (d.Id, d.Name)).ToList();
        if (current.Length > 0 && choices.All(d => d.Id != current))
            choices.Add((current, Loc.T("Disconnected display (using the primary until it returns)")));
        choices.Insert(0, ("", Loc.T("Primary monitor")));
        SecondTrayDisplayBox.Items.Clear();
        foreach (var (id, name) in choices) SecondTrayDisplayBox.Items.Add(new ComboBoxItem { Content = name, Tag = id });
        SecondTrayDisplayBox.SelectedItem = SecondTrayDisplayBox.Items.OfType<ComboBoxItem>().FirstOrDefault(i => (string)i.Tag == current);
        _loadingSecondTray = was;
    }

    // A display or its work area changed: the slider ranges and the preview follow; nothing is saved.
    private void RefreshSecondTrayDisplays()
    {
        LoadSecondTrayDisplays();
        SyncSecondTraySize(TrayRows());
        if (SecondTrayPreviewShown) DrawSecondTrayPreview();
    }

    private void UpdateSecondTrayOptions()
    {
        bool on = CurrentSettings.SecondTray;
        SecondTrayOptions.Opacity = on ? 1 : Design.ControlDisabledContent;
        SecondTrayDisplayBox.IsEnabled = SecondTrayResetButton.IsEnabled = SecondTraySizeResetButton.IsEnabled = on;
        SecondTrayFlat.IsEnabled = SecondTrayUpright.IsEnabled = on;
        foreach (var tile in new[] { _secondTrayX, _secondTrayY, _secondTrayWidth, _secondTrayHeight, _secondTrayIconSize,
                     _secondTraySpacing, _secondTrayRadius })
        {
            tile?.IsEnabled = on;
        }
    }

    private void OnSecondTrayToggled(object sender, RoutedEventArgs e)
    {
        if (_loading || _loadingSecondTray) return;
        CurrentSettings.SecondTray = SecondTraySwitch.IsOn;
        UpdateSecondTrayOptions();
        Changed();
        RefreshTrayZones();
    }

    private void OnSecondTrayDirectionChecked(object sender, RoutedEventArgs e)
    {
        if (_loading || _loadingSecondTray || sender is not RadioButton { Tag: string tag }) return;
        CurrentSettings.SecondTrayVertical = tag == "vertical";
        Changed();
    }

    private void OnSecondTrayDisplayChanged(object sender, SelectionChangedEventArgs e)
    {
        if (_loading || _loadingSecondTray || SecondTrayDisplayBox.SelectedItem is not ComboBoxItem { Tag: string id }) return;
        CurrentSettings.SecondTrayDisplay = id;
        Changed();
    }

    private void OnResetSecondTrayPosition(object sender, RoutedEventArgs e)
    {
        var defaults = new BarSettings();
        CurrentSettings.SecondTrayX = defaults.SecondTrayX;
        CurrentSettings.SecondTrayY = defaults.SecondTrayY;
        LoadSecondTray();
        Changed();
    }

    private void OnResetSecondTraySize(object sender, RoutedEventArgs e)
    {
        var defaults = new BarSettings();
        CurrentSettings.SecondTrayLength = defaults.SecondTrayLength;
        CurrentSettings.SecondTrayBreadth = defaults.SecondTrayBreadth;
        CurrentSettings.SecondTrayIconSize = defaults.SecondTrayIconSize;
        CurrentSettings.SecondTrayIconSpacing = defaults.SecondTrayIconSpacing;
        CurrentSettings.SecondTrayCornerRadius = defaults.SecondTrayCornerRadius;
        Changed();
    }

    private void OnAdjustSecondTrayMaterial(object sender, RoutedEventArgs e)
    {
        MaterialSecondTrayTarget.IsChecked = true;
        SelectPage(MaterialPage);
    }

    private void OnSecondTrayStageSizeChanged(object sender, SizeChangedEventArgs e)
    {
        double height = Math.Clamp(Math.Round(e.NewSize.Width * 0.56), 160, 360);
        if (SecondTrayStage.Height != height) SecondTrayStage.Height = height;
        if (SecondTrayPreviewShown) DrawSecondTrayPreview();
    }

    private void DrawSecondTrayPreview()
    {
        double w = SecondTrayStage.ActualWidth, h = SecondTrayStage.ActualHeight;
        if (w < 80 || h < 80) return;
        if (ContinuousCorners.Original(SecondTrayStage) is not ImageBrush) SecondTrayStage.Background = PhotoBrush();
        SecondTrayCanvas.Clip = new RectangleGeometry { Rect = new Windows.Foundation.Rect(0, 0, w, h) };

        var s = CurrentSettings;
        var rows = TrayRows();
        SyncSecondTraySize(rows);
        var (layout, running, count) = SecondTrayNow(rows);
        bool sample = running.Count == 0;
        // The body at its size on the display, shrunk only when the stage is smaller; the place is illustrative.
        double zoom = layout.Width > 0 ? Math.Min(1, Math.Min((w - 16) / layout.Width, (h - 16) / layout.Height)) : 1;
        double width = layout.Width * zoom, height = layout.Height * zoom, icon = layout.Icon * zoom;
        double x = s.SecondTrayX / 1000.0 * Math.Max(0, w - width), y = s.SecondTrayY / 1000.0 * Math.Max(0, h - height);

        string icons = $"{icon}|{zoom}|{sample}|{string.Join("|", layout.Icons)}|{string.Join("|", running.Select(row => ShellIcons.ParsingName(row.Pin)))}";
        if (icons != _secondTrayIconKey)
        {
            _secondTrayIconKey = icons;
            _secondTrayIcons.Children.Clear();
            Icon[] samples = [Icon.Cloud, Icon.Message, Icon.Shield, Icon.Folder];
            for (int i = 0; i < layout.Icons.Count; i++)
            {
                var slot = new Grid { Width = icon, Height = icon };
                var fallback = new IconView
                {
                    Icon = sample ? samples[i] : Icon.AppWindow,
                    Size = IconSize.Sm,
                    Foreground = Tokens.Brush("InkBrush"),
                };
                var fit = new Viewbox { Child = fallback };
                var image = new Image();
                slot.Children.Add(fit);
                slot.Children.Add(image);
                if (!sample) _ = ShowTrayIconAsync(running[i].Pin, image, fit);
                Canvas.SetLeft(slot, layout.Icons[i].X * zoom);
                Canvas.SetTop(slot, layout.Icons[i].Y * zoom);
                _secondTrayIcons.Children.Add(slot);
            }
        }
        Canvas.SetLeft(_secondTrayIcons, x);
        Canvas.SetTop(_secondTrayIcons, y);
        var note = new List<string>();
        if (!s.SecondTray) note.Add(Loc.T("The second tray is off. Its icons and order are kept."));
        else if (sample) note.Add(Loc.T("Sample icons. The second tray stays hidden until one of its icons is running."));
        note.Add(Loc.F("{0} × {1} px on the display, shown at {2}%. The place is an illustration.",
            Math.Round(layout.Width), Math.Round(layout.Height), Math.Round(zoom * 100)));
        if (layout.Icons.Count < count)
            note.Add(Loc.F("Only {0} of {1} icons fit on this display.", layout.Icons.Count, count));
        SecondTrayPreviewNote.Text = string.Join("\n", note);

        double rs = Math.Clamp(Content.XamlRoot?.RasterizationScale ?? 1, 1, 2);
        var material = s.ForSurface(MaterialSurface.SecondTray);
        var tile = new GlassTile(x, y, width, height, layout.Radius * zoom);
        string glass = $"{w}x{h}|{rs}|{tile}|{Photo.Generation}|{GlassSpec.For(material, rs)}";
        if (glass == _secondTrayGlassKey) return;
        _secondTrayGlassKey = glass;
        _secondTrayWorker ??= new LatestWorker<SecondTrayJob>(RenderSecondTray);
        _secondTrayWorker.Post(new(material, w, h, rs, tile, Photo.Capture(), ++_secondTrayPosted));
    }

    private void RenderSecondTray(SecondTrayJob job)
    {
        var backdrop = Backdrop.Create((int)Math.Round(job.W * job.Rs), (int)Math.Round(job.H * job.Rs), job.W, job.H, 0, 0, job.Rs, job.Photo.Value);
        var overlay = GlassRenderer.CardOverlays(backdrop, job.Material, job.Rs, [job.Tile])[0];
        DispatcherQueue.TryEnqueue(() =>
        {
            if (_session.Closed || job.Id != _secondTrayPosted) return;
            var bitmap = new WriteableBitmap(overlay.Width, overlay.Height);
            using (var stream = bitmap.PixelBuffer.AsStream()) stream.Write(overlay.Pixels, 0, overlay.Pixels.Length);
            bitmap.Invalidate();
            _secondTrayGlass.Source = bitmap;
            double width = overlay.Width / job.Rs, height = overlay.Height / job.Rs;
            _secondTrayGlass.Width = width;
            _secondTrayGlass.Height = height;
            Canvas.SetLeft(_secondTrayGlass, job.Tile.X + job.Tile.W / 2 - width / 2);
            Canvas.SetTop(_secondTrayGlass, job.Tile.Y + job.Tile.H / 2 - height / 2);
            var ink = new SolidColorBrush(overlay.Luma > 0.5f ? Microsoft.UI.Colors.Black : Microsoft.UI.Colors.White);
            foreach (var view in _secondTrayIcons.Children.OfType<Grid>().SelectMany(slot => slot.Children.OfType<Viewbox>())
                         .Select(fit => fit.Child).OfType<IconView>())
            {
                view.Foreground = ink;
            }
        });
    }
}
