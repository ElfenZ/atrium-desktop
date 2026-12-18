using System.Collections.ObjectModel;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;

namespace Atrium.Settings;

public sealed partial class MainWindow
{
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
}
