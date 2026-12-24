namespace Atrium.Settings;

// One pinned app of the bar. Either Path (.lnk / .exe) or Aumid identifies it.
internal sealed record PinnedApp(string Name, string Path, string Args, string Aumid, bool? MultipleWindows = null, string TrayGuid = "")
{
    internal static bool SameTrayPin(PinnedApp a, PinnedApp b) =>
        a.TrayGuid.Length > 0 && b.TrayGuid.Length > 0 ? a.TrayGuid == b.TrayGuid :
        (a.Path.Length > 0 || a.Aumid.Length > 0) && a.Path.Equals(b.Path, StringComparison.OrdinalIgnoreCase) &&
        a.Aumid.Equals(b.Aumid, StringComparison.OrdinalIgnoreCase);

    internal static bool SameStoredTrayIdentity(PinnedApp a, PinnedApp b) =>
        a.TrayGuid.Length > 0 || b.TrayGuid.Length > 0 ? a.TrayGuid == b.TrayGuid : SameTrayPin(a, b);

    internal static List<PinnedApp> DeduplicateTrayPins(IEnumerable<PinnedApp> pins, Func<PinnedApp, PinnedApp, bool>? same = null)
    {
        same ??= SameTrayPin;
        List<PinnedApp> unique = [];
        foreach (var pin in pins)
        {
            int index = unique.FindIndex(existing => same(existing, pin));
            if (index < 0) unique.Add(pin);
            else if (unique[index].TrayGuid.Length == 0 && pin.TrayGuid.Length > 0) unique[index] = pin;
        }
        return unique;
    }

    public bool AllowsMultipleWindows(string? resolvedPath = null)
    {
        if (MultipleWindows is bool multiple) return multiple;
        string exe = System.IO.Path.GetFileNameWithoutExtension(resolvedPath ?? Path).ToLowerInvariant();
        return exe is "explorer" or "chrome" or "msedge" or "firefox" or "brave" or "opera" or "vivaldi" or "chromium" ||
               Aumid.Equals("Microsoft.Windows.Explorer", StringComparison.OrdinalIgnoreCase);
    }
}
