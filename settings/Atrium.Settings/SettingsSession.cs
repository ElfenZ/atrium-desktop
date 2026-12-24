using System.Text.Json.Nodes;

namespace Atrium.Settings;

// Pure state machine for the Settings window's saved baseline, editable draft,
// optimistic concurrency metadata (InstanceId / Revision), and 3-way merges.
internal sealed class SettingsSession
{
    public const int MaxPins = 64;

    public BarSettings Saved { get; private set; } = new();
    public BarSettings Draft { get; private set; } = new();
    public string? InstanceId { get; private set; }
    public ulong Revision { get; private set; }
    public long DraftVersion { get; private set; }
    public bool Initialized { get; private set; }
    public bool Closed { get; private set; }

    public bool HasUnsavedChanges => !Draft.SameAs(Saved);
    public bool HasPinOverflow => Draft.Pins is { Count: > MaxPins };

    public IReadOnlyList<PinnedApp> OverflowPins
    {
        get
        {
            if (Draft.Pins is not { Count: > MaxPins } draftPins) return [];
            int excess = draftPins.Count - MaxPins;
            var savedKeys = new HashSet<PinKey>(PinKeyComparer.Instance);
            if (Saved.Pins != null)
            {
                foreach (var pin in Saved.Pins) savedKeys.Add(KeyOf(pin));
            }
            var unsaved = new List<PinnedApp>();
            foreach (var pin in draftPins)
            {
                if (!savedKeys.Contains(KeyOf(pin))) unsaved.Add(pin);
            }
            return unsaved.Count >= excess
                ? unsaved.GetRange(unsaved.Count - excess, excess)
                : draftPins.GetRange(MaxPins, excess);
        }
    }

    public void MarkEdited()
    {
        if (Closed) return;
        DraftVersion++;
    }

    public void Revert()
    {
        if (Closed) return;
        Draft = Saved.Clone();
        DraftVersion++;
    }

    public void Close() => Closed = true;

    public bool ApplyInitialState(
        BarSettings saved,
        BarSettings current,
        string? instanceId,
        ulong revision,
        BarSettings? pendingSaved = null,
        BarSettings? pendingCurrent = null)
    {
        if (Closed) return false;
        Initialized = true;
        Saved = saved.Clone();
        InstanceId = instanceId;
        Revision = revision;
        if (pendingSaved != null && pendingCurrent != null)
        {
            Draft = MergeThreeWay(pendingSaved, saved, pendingCurrent);
            if (!Draft.SameAs(Saved)) DraftVersion++;
        }
        else
        {
            Draft = current.Clone();
        }
        return HasUnsavedChanges;
    }

    public bool ApplyReconnectSnapshot(
        BarSettings saved,
        BarSettings current,
        string? instanceId,
        ulong revision,
        long draftVersionBeforeAwait)
    {
        if (Closed) return false;
        Initialized = true;
        InstanceId = instanceId;
        Revision = revision;
        bool keepDraft = DraftVersion != draftVersionBeforeAwait || !Draft.SameAs(Saved);
        Draft = keepDraft ? MergeThreeWay(Saved, saved, Draft) : current.Clone();
        Saved = saved.Clone();
        return HasUnsavedChanges;
    }

    public bool ApplyCommitSuccess(BarSettings sent, string? instanceId, ulong revision)
    {
        if (Closed) return false;
        Saved = sent.Clone();
        if (instanceId != null) InstanceId = instanceId;
        if (revision > 0) Revision = revision;
        return true;
    }

    public bool ApplyExternalChange(BarSettings newSaved, ulong revision = 0)
    {
        if (Closed) return false;
        if (revision > 0) Revision = revision;
        if (newSaved.SameAs(Saved)) return false;
        Draft = MergeThreeWay(Saved, newSaved, Draft);
        Saved = newSaved.Clone();
        return true;
    }

    public bool ApplyConflict(BarSettings serverSaved, ulong serverRevision, string? serverInstanceId)
    {
        if (Closed) return false;
        Draft = MergeThreeWay(Saved, serverSaved, Draft);
        Saved = serverSaved.Clone();
        Revision = serverRevision;
        if (serverInstanceId != null) InstanceId = serverInstanceId;
        DraftVersion++;
        return true;
    }

    private const string AsciiWs = " \t\r\n\v\f";

    private readonly record struct PinKey(string Path, string Aumid, string Args);

    private static PinKey KeyOf(PinnedApp p) => new(p.Path, p.Aumid, p.Args);

    private sealed class PinKeyComparer : IEqualityComparer<PinKey>
    {
        public static readonly PinKeyComparer Instance = new();

        public bool Equals(PinKey x, PinKey y) =>
            string.Equals(x.Path, y.Path, StringComparison.OrdinalIgnoreCase) &&
            string.Equals(x.Aumid, y.Aumid, StringComparison.OrdinalIgnoreCase) &&
            string.Equals(x.Args, y.Args, StringComparison.Ordinal);

        public int GetHashCode(PinKey obj) => HashCode.Combine(
            StringComparer.OrdinalIgnoreCase.GetHashCode(obj.Path),
            StringComparer.OrdinalIgnoreCase.GetHashCode(obj.Aumid),
            StringComparer.Ordinal.GetHashCode(obj.Args));
    }

    private static BarSettings MergeThreeWay(BarSettings baseSaved, BarSettings targetSaved, BarSettings draft)
    {
        var baseJson = baseSaved.ToJson();
        var targetJson = targetSaved.ToJson();
        var draftJson = draft.ToJson();
        var merged = new JsonObject();
        var keys = new HashSet<string>(baseJson.Select(kv => kv.Key), StringComparer.Ordinal);
        foreach (var kv in targetJson) keys.Add(kv.Key);
        foreach (var kv in draftJson) keys.Add(kv.Key);
        foreach (string key in keys)
        {
            if (key is "pins" or "stageExcluded" or "nowPlayingApps" or "folderStacks" or "folderStackFiles" or
                "trayPins" or "trayHiddenOrder" or "secondTrayPins")
            {
                continue;
            }
            baseJson.TryGetPropertyValue(key, out var baseVal);
            draftJson.TryGetPropertyValue(key, out var draftVal);
            bool draftChanged = !JsonNode.DeepEquals(draftVal, baseVal);
            var chosen = draftChanged ? draftVal : (targetJson.TryGetPropertyValue(key, out var targetVal) ? targetVal : null);
            if (chosen != null)
                merged[key] = chosen.DeepClone();
        }
        var result = BarSettings.FromJson(merged, new());
        result.Pins = MergePins(baseSaved.Pins, targetSaved.Pins, draft.Pins);
        (result.SecondTrayPins, result.TrayPins, result.TrayHiddenOrder) = MergeTrayRegions(baseSaved, targetSaved, draft);
        result.StageExcluded = MergeStringList(baseSaved.StageExcluded, targetSaved.StageExcluded, draft.StageExcluded, TrimAsciiKey);
        result.NowPlayingApps = MergeStringList(baseSaved.NowPlayingApps, targetSaved.NowPlayingApps, draft.NowPlayingApps, TrimAsciiKey, 64);
        result.FolderStacks = MergeStringList(baseSaved.FolderStacks, targetSaved.FolderStacks, draft.FolderStacks, NormalizeFolderKey, 32);
        result.FolderStackFiles = MergeStringList(
            baseSaved.FolderStackFiles, targetSaved.FolderStackFiles, draft.FolderStackFiles, NormalizeFileKey, 32);
        return result;
    }

    private readonly record struct TrayIdentity(string Guid, string Path, string Aumid)
    {
        internal static TrayIdentity Legacy(PinnedApp pin) => new("", pin.Path.ToUpperInvariant(), pin.Aumid.ToUpperInvariant());
        internal static TrayIdentity Registered(PinnedApp pin) => new(pin.TrayGuid, "", "");
    }

    private sealed record TrayPlacement(PinnedApp Pin, int Region, int Index);

    private static (List<PinnedApp> Second, List<PinnedApp> Resident, List<PinnedApp> Hidden) MergeTrayRegions(
        BarSettings baseSaved, BarSettings targetSaved, BarSettings draft)
    {
        // This is also the ownership priority when an older file contains duplicate claims.
        static List<PinnedApp>[] Regions(BarSettings s) => [s.SecondTrayPins, s.TrayPins, s.TrayHiddenOrder];
        var baseline = Regions(baseSaved);
        var target = Regions(targetSaved);
        var local = Regions(draft);
        if (local.Zip(baseline).All(pair => pair.First.SequenceEqual(pair.Second))) return ([.. target[0]], [.. target[1]], [.. target[2]]);
        if (target.Zip(baseline).All(pair => pair.First.SequenceEqual(pair.Second))) return ([.. local[0]], [.. local[1]], [.. local[2]]);

        // A move can upgrade a legacy path/AUMID to a GUID. Associate only a unique
        // candidate, and never collapse a legacy entry and a GUID stored side by side.
        var aliases = new Dictionary<TrayIdentity, TrayIdentity?>();
        foreach (var layout in new[] { baseline, target, local })
        {
            var entries = layout.SelectMany(list => list);
            var legacy = entries.Where(pin => pin.TrayGuid.Length == 0).Select(TrayIdentity.Legacy).ToHashSet();
            foreach (var pin in entries.Where(pin => pin.TrayGuid.Length != 0 && (pin.Path.Length != 0 || pin.Aumid.Length != 0)))
            {
                var key = TrayIdentity.Legacy(pin);
                var identity = TrayIdentity.Registered(pin);
                if (legacy.Contains(key) || (aliases.TryGetValue(key, out var found) && found != identity)) aliases[key] = null;
                else aliases[key] = identity;
            }
        }

        Dictionary<TrayIdentity, TrayPlacement> Index(List<PinnedApp>[] layout)
        {
            var map = new Dictionary<TrayIdentity, TrayPlacement>();
            for (int region = 0; region < layout.Length; region++)
            {
                for (int index = 0; index < layout[region].Count; index++)
                {
                    var pin = layout[region][index];
                    var legacy = TrayIdentity.Legacy(pin);
                    var key = pin.TrayGuid.Length != 0 ? TrayIdentity.Registered(pin) : aliases.GetValueOrDefault(legacy) ?? legacy;
                    map.TryAdd(key, new(pin, region, index));
                }
            }
            return map;
        }

        var old = Index(baseline);
        var remote = Index(target);
        var draftEdits = Index(local);
        var placements = new Dictionary<TrayIdentity, TrayPlacement>();
        foreach (var key in remote.Keys.Concat(draftEdits.Keys).Distinct())
        {
            var original = old.GetValueOrDefault(key);
            var saved = remote.GetValueOrDefault(key);
            var edited = draftEdits.GetValueOrDefault(key);
            // Moves and deletions conflict only for the same identity. The draft's
            // explicit change wins; a local reorder alone does not undo a remote move.
            var chosen = edited?.Region != original?.Region ? edited : saved;
            if (chosen == null) continue;
            if (edited != null && saved != null)
            {
                var pin = edited.Pin != original?.Pin ? edited.Pin : saved.Pin;
                if (pin.TrayGuid.Length == 0 && key.Guid.Length != 0)
                    pin = pin with { TrayGuid = key.Guid };
                chosen = chosen with { Pin = pin };
            }
            placements.Add(key, chosen);
        }

        List<PinnedApp> MergeOrder(int region)
        {
            List<TrayIdentity> Order(Dictionary<TrayIdentity, TrayPlacement> layout) => [.. layout
                .Where(entry => entry.Value.Region == region && placements.TryGetValue(entry.Key, out var place) && place.Region == region)
                .OrderBy(entry => entry.Value.Index).Select(entry => entry.Key)];
            var remoteOrder = Order(remote);
            var localOrder = Order(draftEdits);
            var oldPositions = Order(old).Select((key, index) => (key, index)).ToDictionary(pair => pair.key, pair => pair.index);
            var unchanged = UnmovedTrayIdentities(localOrder, oldPositions);
            var moved = localOrder.Where(key => !unchanged.Contains(key)).ToHashSet();
            remoteOrder.RemoveAll(moved.Contains);
            // Replay locally moved runs by their neighbours so unrelated remote
            // additions and reorders retain their relative order, including offline slots.
            for (int i = 0; i < localOrder.Count;)
            {
                if (!moved.Contains(localOrder[i])) { i++; continue; }
                int start = i++;
                while (i < localOrder.Count && moved.Contains(localOrder[i])) i++;
                int anchor = i == localOrder.Count ? remoteOrder.Count : start == 0 ? remoteOrder.IndexOf(localOrder[i]) :
                    remoteOrder.IndexOf(localOrder[start - 1]) + 1;
                remoteOrder.InsertRange(anchor, localOrder.GetRange(start, i - start));
            }
            // Keep both edits if their union exceeds capacity. Saving enforces the
            // limit, while the user can still move a draft entry to another region.
            return [.. remoteOrder.Select(key => placements[key].Pin)];
        }

        return (MergeOrder(0), MergeOrder(1), MergeOrder(2));
    }

    // Longest subsequence that kept its relative order against the baseline.
    private static HashSet<TrayIdentity> UnmovedTrayIdentities(List<TrayIdentity> draft, Dictionary<TrayIdentity, int> oldPositions)
    {
        var tails = new List<int>();
        int[] end = new int[draft.Count];
        int[] previous = new int[draft.Count];
        for (int i = 0; i < draft.Count; i++)
        {
            if (!oldPositions.TryGetValue(draft[i], out int position)) continue;
            int length = ~tails.BinarySearch(position); // positions are unique
            previous[i] = length == 0 ? -1 : end[length - 1];
            if (length == tails.Count) tails.Add(position);
            else tails[length] = position;
            end[length] = i;
        }
        HashSet<TrayIdentity> unchanged = [];
        for (int i = tails.Count == 0 ? -1 : end[tails.Count - 1]; i >= 0; i = previous[i])
            unchanged.Add(draft[i]);
        return unchanged;
    }

    private static bool PinsListEqual(List<PinnedApp>? a, List<PinnedApp>? b) =>
        ReferenceEquals(a, b) || (a != null && b != null && a.SequenceEqual(b));

    private static List<PinnedApp>? MergePins(List<PinnedApp>? basePins, List<PinnedApp>? targetPins, List<PinnedApp>? draftPins)
    {
        List<PinnedApp>? merged;
        if (PinsListEqual(draftPins, basePins))
            merged = targetPins == null ? null : [.. targetPins];
        else if (PinsListEqual(targetPins, basePins))
            merged = draftPins == null ? null : [.. draftPins];
        else if (draftPins == null)
            merged = targetPins == null ? null : [.. targetPins];
        else if (targetPins == null)
            merged = [.. draftPins];
        else if (basePins == null)
            merged = draftPins.Count == 0 ? [] : MergePinLists([], targetPins, draftPins);
        else
            merged = MergePinLists(basePins, targetPins, draftPins);
        return merged;
    }

    private static List<PinnedApp> MergePinLists(List<PinnedApp> basePins, List<PinnedApp> targetPins, List<PinnedApp> draftPins) =>
        MergeThreeWayList(
            basePins, targetPins, draftPins,
            KeyOf,
            PinKeyComparer.Instance,
            static (b, t, d) => b == null ? d : new PinnedApp(
                d.Name != b.Name ? d.Name : t.Name,
                d.Path != b.Path ? d.Path : t.Path,
                d.Args != b.Args ? d.Args : t.Args,
                d.Aumid != b.Aumid ? d.Aumid : t.Aumid,
                d.MultipleWindows != b.MultipleWindows ? d.MultipleWindows : t.MultipleWindows));

    private static string TrimAsciiKey(string s) => s.AsSpan().Trim(AsciiWs).ToString();

    private static string NormalizeFileKey(string s) => s.AsSpan().Trim(AsciiWs).ToString().Replace('/', '\\');

    private static bool IsFolderRootSlash(ReadOnlySpan<char> path)
    {
        if (path.Length == 1) return path[0] is '\\' or '/';
        if (path.Length == 2) return path[0] == '\\' && path[1] == '\\';
        if (path.Length == 3) return char.IsAsciiLetter(path[0]) && path[1] == ':' && path[2] is '\\' or '/';
        if (path.Length == 7 && (path.StartsWith(@"\\?\") || path.StartsWith(@"\\.\")))
            return char.IsAsciiLetter(path[4]) && path[5] == ':' && path[6] is '\\' or '/';
        return false;
    }

    private static string NormalizeFolderKey(string s)
    {
        var span = s.AsSpan().Trim(AsciiWs);
        while (span.Length > 0 && span[^1] is '\\' or '/' && !IsFolderRootSlash(span))
            span = span[..^1];
        return span.ToString().Replace('/', '\\');
    }

    private static List<string> MergeStringList(
        List<string> baseList, List<string> targetList, List<string> draftList, Func<string, string> keyOf, int maxCount = int.MaxValue)
    {
        if (draftList.SequenceEqual(baseList, StringComparer.Ordinal))
            return targetList.Count <= maxCount ? [.. targetList] : [.. targetList.Take(maxCount)];
        if (targetList.SequenceEqual(baseList, StringComparer.Ordinal))
            return draftList.Count <= maxCount ? [.. draftList] : [.. draftList.Take(maxCount)];
        var merged = MergeThreeWayList(
            baseList, targetList, draftList,
            keyOf,
            StringComparer.OrdinalIgnoreCase,
            static (b, t, d) => b == null || d != b ? d : t);
        if (merged.Count > maxCount)
            merged.RemoveRange(maxCount, merged.Count - maxCount);
        return merged;
    }

    private static List<T> MergeThreeWayList<T, TKey>(
        IReadOnlyList<T> baseList,
        IReadOnlyList<T> targetList,
        IReadOnlyList<T> draftList,
        Func<T, TKey> keyOf,
        IEqualityComparer<TKey> comparer,
        Func<T?, T, T, T> mergeItem) where T : class where TKey : notnull
    {
        static (List<TKey> Keys, Dictionary<TKey, T> Map) Dedupe(IReadOnlyList<T> items, Func<T, TKey> keyOf, IEqualityComparer<TKey> cmp)
        {
            var keys = new List<TKey>(items.Count);
            var map = new Dictionary<TKey, T>(items.Count, cmp);
            foreach (var item in items)
            {
                var k = keyOf(item);
                if (map.TryAdd(k, item)) keys.Add(k);
            }
            return (keys, map);
        }

        var (baseKeys, baseMap) = Dedupe(baseList, keyOf, comparer);
        var (targetKeys, targetMap) = Dedupe(targetList, keyOf, comparer);
        var (draftKeys, draftMap) = Dedupe(draftList, keyOf, comparer);

        var survived = new HashSet<TKey>(comparer);
        foreach (var k in baseKeys)
            if (targetMap.ContainsKey(k) && draftMap.ContainsKey(k)) survived.Add(k);
        foreach (var k in targetKeys)
            if (!baseMap.ContainsKey(k)) survived.Add(k);
        foreach (var k in draftKeys)
            if (!baseMap.ContainsKey(k)) survived.Add(k);

        var baseS = baseKeys.Where(survived.Contains).ToList();
        var draftS = draftKeys.Where(k => baseMap.ContainsKey(k) && survived.Contains(k)).ToList();
        bool draftReordered = !draftS.SequenceEqual(baseS, comparer);
        var primaryKeys = draftReordered ? draftKeys : targetKeys;
        var secondaryKeys = draftReordered ? targetKeys : draftKeys;

        var resultKeys = new List<TKey>();
        var primarySet = new HashSet<TKey>(comparer);
        foreach (var k in primaryKeys)
        {
            if (survived.Contains(k)) resultKeys.Add(k);
            primarySet.Add(k);
        }

        var secSurvived = secondaryKeys.Where(survived.Contains).ToList();
        for (int i = 0; i < secSurvived.Count;)
        {
            var k = secSurvived[i];
            if (baseMap.ContainsKey(k) || primarySet.Contains(k)) { i++; continue; }
            int start = i;
            while (i < secSurvived.Count && !baseMap.ContainsKey(secSurvived[i]) && !primarySet.Contains(secSurvived[i])) i++;
            var run = secSurvived.GetRange(start, i - start);
            if (i >= secSurvived.Count) { resultKeys.AddRange(run); }
            else if (start == 0) { resultKeys.InsertRange(0, run); }
            else
            {
                var prev = secSurvived[start - 1];
                int anchor = resultKeys.FindIndex(x => comparer.Equals(x, prev));
                if (anchor >= 0) resultKeys.InsertRange(anchor + 1, run);
                else resultKeys.AddRange(run);
            }
        }

        var result = new List<T>(resultKeys.Count);
        foreach (var k in resultKeys)
        {
            if (baseMap.TryGetValue(k, out var b))
                result.Add(mergeItem(b, targetMap[k], draftMap[k]));
            else if (draftMap.TryGetValue(k, out var d))
                result.Add(targetMap.TryGetValue(k, out var t) ? mergeItem(null, t, d) : d);
            else
                result.Add(targetMap[k]);
        }
        return result;
    }
}
