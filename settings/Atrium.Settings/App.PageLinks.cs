namespace Atrium.Settings;

public partial class App
{
    internal const int MonitorCapsuleLink = 21; // after the Sidebar page (20)

    internal static int? PageFromArgs(string[] args) => PageFromArgs(args, out _);

    internal static int? PageFromArgs(string[] args, out bool capsule)
    {
        capsule = false;
        int i = Array.IndexOf(args, "--page");
        if (i < 0 || i + 1 >= args.Length) return null;
        capsule = args[i + 1] == "monitor";
        return args[i + 1] switch
        {
            "material" => 0,
            "shape" => 1,
            "dock" => 2,
            "notify" => 3,
            "widgets" or "monitor" => 4,
            "stage" => 5,
            "displays" => 6,
            "system" => 7,
            "design" => 8,
            "about" => 9,
            "start" => 10,
            "tray" => 11,
            "status" => 12,
            "clock" => 13,
            "nowplaying" => 15,
            "stacks" => 16,
            "launchpad" => 17,
            "menubar" => 18,
            "spotlight" => 19,
            "sidebar" => 20,
            "ime" => 14,
            _ => null,
        };
    }
}
