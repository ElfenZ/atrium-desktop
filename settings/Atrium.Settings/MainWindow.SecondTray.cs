using System.Runtime.InteropServices.WindowsRuntime;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;
using Microsoft.UI.Xaml.Media;
using Microsoft.UI.Xaml.Media.Imaging;

namespace Atrium.Settings;

// The second tray's own options (the tray page's inspector) and its illustration: the direction, the
// place on the chosen display (thousandths of the room left in the work area) and its own glass, which
// the material page borrows. The icons are drawn legibly, not at the display's scale.
public sealed partial class MainWindow
{
    private sealed record SecondTrayJob(BarSettings Material, double W, double H, double Rs, GlassTile Tile, Lazy<Photo> Photo, int Id);

    private SliderTile? _secondTrayX, _secondTrayY;
    private bool _loadingSecondTray;
    private LatestWorker<SecondTrayJob>? _secondTrayWorker;
    private readonly Image _secondTrayGlass = new() { Stretch = Stretch.Fill, IsHitTestVisible = false };
    private readonly StackPanel _secondTrayIcons = new() { IsHitTestVisible = false };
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
    }

    private void LoadSecondTrayDisplays()
    {
        bool was = _loadingSecondTray;
        _loadingSecondTray = true;
        string current = CurrentSettings.SecondTrayDisplay;
        var choices = DesktopDisplay.Read().Select(d => (d.Id, d.Name)).ToList();
        if (current.Length > 0 && choices.All(d => d.Id != current))
            choices.Add((current, Loc.T("Disconnected display (using the primary until it returns)")));
        choices.Insert(0, ("", Loc.T("Primary monitor")));
        SecondTrayDisplayBox.Items.Clear();
        foreach (var (id, name) in choices) SecondTrayDisplayBox.Items.Add(new ComboBoxItem { Content = name, Tag = id });
        SecondTrayDisplayBox.SelectedItem = SecondTrayDisplayBox.Items.OfType<ComboBoxItem>().FirstOrDefault(i => (string)i.Tag == current);
        _loadingSecondTray = was;
    }

    private void UpdateSecondTrayOptions()
    {
        bool on = CurrentSettings.SecondTray;
        SecondTrayOptions.Opacity = on ? 1 : Design.ControlDisabledContent;
        SecondTrayDisplayBox.IsEnabled = SecondTrayResetButton.IsEnabled = on;
        SecondTrayFlat.IsEnabled = SecondTrayUpright.IsEnabled = on;
        foreach (var tile in new[] { _secondTrayX, _secondTrayY })
            tile?.IsEnabled = on;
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
        var running = TrayRows()[TrayZone.Second].Where(row => row.Live != null).Take(BarSettings.MaxTrayPins).ToList();
        bool sample = running.Count == 0, vertical = s.SecondTrayVertical;
        int count = sample ? 3 : running.Count;
        double room = (vertical ? h : w) - 16;
        double cell = Math.Min(w > 480 ? 36 : 24, room / (count + 0.5));
        double pad = cell / 4, icon = cell * 2 / 3, air = (cell - icon) / 2;
        double width = (vertical ? cell : count * cell) + 2 * pad, height = (vertical ? count * cell : cell) + 2 * pad;
        double x = s.SecondTrayX / 1000.0 * Math.Max(0, w - width), y = s.SecondTrayY / 1000.0 * Math.Max(0, h - height);

        string icons = $"{vertical}|{cell}|{sample}|{string.Join("|", running.Select(row => ShellIcons.ParsingName(row.Pin)))}";
        if (icons != _secondTrayIconKey)
        {
            _secondTrayIconKey = icons;
            _secondTrayIcons.Orientation = vertical ? Orientation.Vertical : Orientation.Horizontal;
            _secondTrayIcons.Children.Clear();
            Icon[] samples = [Icon.Cloud, Icon.Message, Icon.Shield];
            for (int i = 0; i < count; i++)
            {
                var slot = new Grid { Width = cell, Height = cell };
                var fallback = new IconView
                {
                    Icon = sample ? samples[i] : Icon.AppWindow,
                    Size = IconSize.Sm,
                    Foreground = Tokens.Brush("InkBrush"),
                };
                var image = new Image { Width = icon, Height = icon, Margin = new Thickness(air) };
                slot.Children.Add(fallback);
                slot.Children.Add(image);
                if (!sample) _ = ShowTrayIconAsync(running[i].Pin, image, fallback);
                _secondTrayIcons.Children.Add(slot);
            }
        }
        Canvas.SetLeft(_secondTrayIcons, x + pad);
        Canvas.SetTop(_secondTrayIcons, y + pad);
        SecondTrayPreviewNote.Text = Loc.T(!s.SecondTray ? "The second tray is off. Its icons and order are kept." :
            sample ? "Sample icons. The second tray stays hidden until one of its icons is running." :
            "Illustration of the direction and place on the chosen display. Not to scale.");

        double rs = Math.Clamp(Content.XamlRoot?.RasterizationScale ?? 1, 1, 2);
        var material = s.ForSurface(MaterialSurface.SecondTray);
        var tile = new GlassTile(x, y, width, height, Math.Min(width, height) / 2);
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
            foreach (var view in _secondTrayIcons.Children.OfType<Grid>().SelectMany(slot => slot.Children.OfType<IconView>()))
                view.Foreground = ink;
        });
    }
}
