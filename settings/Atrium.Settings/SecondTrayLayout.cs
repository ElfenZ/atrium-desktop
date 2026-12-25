namespace Atrium.Settings;

// The second tray's size on screen, for the preview and the sliders: the same rules as the core's
// LayoutSecondTray (native/core/ui/second_tray.h); SettingsChecks and the native tests hold both to
// the same examples. DIP.
internal sealed record SecondTrayLayout(double Width, double Height, double Icon, double Spacing, double Radius,
    IReadOnlyList<(double X, double Y)> Icons)
{
    public const double Margin = 8; // kept from the work area's edges
    private const double PadAlong = 10, PadAcross = 6, RowMinPitch = 32, ColumnMinPitch = 24;
    private const double AutoBreadth = 48, MinIcon = 16, BadgeHeight = 16, BadgeMaxWidth = 30, BadgeOverlap = 4;

    // `length` runs along the row or column, `breadth` across it (0: automatic); `roomAlong` and
    // `roomAcross` are what the screen leaves.
    public static SecondTrayLayout Arrange(int count, bool vertical, double length, double breadth, double icon, double spacing,
        double radius, double roomAlong, double roomAcross)
    {
        double floor = vertical ? ColumnMinPitch : RowMinPitch, ends = 2 * PadAlong;
        double side = Math.Max(icon, MinIcon), pitch = Math.Max(side + spacing, floor);
        if (count > 0 && ends + count * pitch > roomAlong)
        {
            pitch = Math.Max((roomAlong - ends) / count, floor);
            side = Math.Clamp(side, MinIcon, pitch - 2);
            count = Math.Min(count, (int)Math.Max(0, Math.Floor((roomAlong - ends) / pitch + 0.001)));
        }
        if (count <= 0) return new(0, 0, 0, 0, 0, []);
        static double Corner(double size) => size >= 20 ? 8 : BadgeOverlap;
        bool beside = vertical && pitch - side < BadgeHeight - Corner(side);
        double Least(double size) => vertical
            ? size + (beside ? BadgeMaxWidth + 2 : 2 * PadAcross)
            : size + 2 * (BadgeHeight - Corner(size));
        double automatic = Math.Max(AutoBreadth, side + 16);
        double across = Math.Min(Math.Max(breadth > 0 ? breadth : automatic, Least(side)), roomAcross);
        while (side > MinIcon && Least(side) > across) side -= 1;
        double along = Math.Max(ends + count * pitch, Math.Min(length, roomAlong));
        double start = (along - count * pitch) / 2, inset = (across - side) / 2;
        if (beside) inset = Math.Max(2, Math.Min(inset, across - 1 - BadgeMaxWidth + BadgeOverlap - side));
        var icons = new (double, double)[count];
        for (int i = 0; i < count; i++)
        {
            double at = start + i * pitch + (pitch - side) / 2;
            icons[i] = vertical ? (inset, at) : (at, inset);
        }
        return new(vertical ? across : along, vertical ? along : across, side, pitch - side,
            Math.Clamp(radius, 0, Math.Min(along, across) / 2), icons);
    }

    public static SecondTrayLayout Arrange(BarSettings s, int count, double workWidth, double workHeight)
    {
        double width = workWidth - 2 * Margin, height = workHeight - 2 * Margin;
        bool vertical = s.SecondTrayVertical;
        return Arrange(count, vertical, s.SecondTrayLength, s.SecondTrayBreadth, s.SecondTrayIconSize, s.SecondTrayIconSpacing,
            s.SecondTrayCornerRadius, vertical ? height : width, vertical ? width : height);
    }
}
