// DESIGN.md §12: bottom-bar slots touch, each with half the fixed visible gap inset on both sides.
// The geometry mirrors bar_right_ink.h and bar_right_layout.h.
namespace Atrium.Settings;

internal static class DockInk
{
    private const double GlyphPart = 0.54;

    private static double Round(double v) => Math.Floor(v + 0.5);

    private static double SymbolInk(Icon icon, double iconPx) => Icons.InkWidth(icon, iconPx * GlyphPart);

    public static double TrayChevronInk(double iconPx) => SymbolInk(Icon.ChevronUp, iconPx);
    public static double BellInk(double iconPx) => SymbolInk(Icon.Bell, iconPx);
    public static double StacksInk(double iconPx)
    {
        double s = iconPx * 0.74;
        return s + Math.Max(1, s * 0.075);
    }
    public static double MusicInk(double iconPx) => iconPx * 0.80 * (5 * 0.11 + 4 * 0.0925);
    public static double ImeInk(double iconPx) => iconPx * 0.64 * 0.834;
    public static double StatusRingInk(double iconPx) => iconPx * 0.88 + Math.Max(1.5, iconPx * 0.07);
    private static double WifiFanInk(double radius) => 2 * 0.905 * radius * 0.62932039 + 0.19 * radius;
    public static double SpeakerInk(double plate) => 0.90 * GlyphPart * plate;
    public static double BatteryInk(double plate) => 0.96 * GlyphPart * plate;

    // The status entry's ink: the ring or one network glyph, or in the icons style the group's span
    // to its last glyph's right edge (bar_right_ink.h StatusInk).
    public static double StatusInk(string style, bool connected, bool wifi, bool audio, bool battery, double iconPx, double plate, double pitch)
    {
        if (style != "icons")
        {
            if (style == "ring" && (audio || battery))
                return StatusRingInk(iconPx);
            if (connected && wifi)
                return WifiFanInk(iconPx * 0.62);
            return Icons.InkWidth(connected ? Icon.Ethernet : Icon.Plane, iconPx * 0.62);
        }
        double glyph = plate * GlyphPart;
        double widest = WifiFanInk(glyph * 0.46);
        if (audio) widest = Math.Max(widest, SpeakerInk(plate));
        if (battery) widest = Math.Max(widest, BatteryInk(plate));
        int slots = 1 + (audio ? 1 : 0) + (battery ? 1 : 0);
        return (slots - 1) * pitch + widest;
    }


    public static double SlotForInk(double ink, bool bottom, double plate, double icon, double statusGap) =>
        bottom ? Math.Ceiling(ink) + statusGap : Round(ink) + plate - icon;

    public static double FitDividerGap(double requested, double room) => Math.Min(requested, Math.Max(0, Math.Floor(room / 2)));
}
