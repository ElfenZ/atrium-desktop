using Microsoft.UI.Xaml.Controls;

namespace Atrium.Settings;

// The parts of one tray region's card; MainWindow.Tray.cs fills them.
public sealed partial class TrayZoneCard : UserControl
{
    public TrayZoneCard()
    {
        InitializeComponent();
    }

    internal ListView List => RowList;
    internal TextBlock Heading => HeadingText;
    internal TextBlock Count => CountText;
    internal Button HeaderAdd => HeaderAddButton;
    internal Button EmptyAdd => EmptyAddButton;
    internal StackPanel Empty => EmptyPanel;
    internal TextBlock EmptyTitle => EmptyTitleText;
    internal TextBlock EmptyNote => EmptyNoteText;
    internal TextBlock Note => NoteText;
}
