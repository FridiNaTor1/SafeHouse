using System.Globalization;
using System.IO;
using System.Text.Json;
using System.Text.Json.Nodes;
using System.Text.RegularExpressions;

namespace SlySdk.Native;

internal static partial class GuestAtmosphere
{
    internal const string Root = "editor/native-atmosphere/";
    private const int WorldCount = 40; // Sly 3 records 0 through CWORLD - 1.
    internal const int MaxCount = 2 * WorldCount;

    internal sealed record Entry(string Region, int Record)
    {
        internal string ArchivePath => FormattableString.Invariant($"files/Regional/{Region}/levels/{Record}/atmosphere.json");
    }

    internal static bool IsProfile(string name) =>
        name.StartsWith("files/Regional/", StringComparison.Ordinal) && name.EndsWith("/atmosphere.json", StringComparison.Ordinal);

    internal static Entry[] Parse(JsonObject doc, string[] regions)
    {
        if (!doc.TryGetPropertyValue("atmospheres", out var value)) return [];
        if (value is not JsonObject map || map.Count is < 1 or > 2)
            throw new InvalidDataException("Expected an atmosphere map by edition.");
        var entries = new List<Entry>();
        foreach (var (region, records) in map.OrderBy(item => item.Key, StringComparer.Ordinal))
        {
            if (!regions.Contains(region) || records is not JsonArray list || list.Count is < 1 or > WorldCount)
                throw new InvalidDataException("Missing or unsupported atmosphere edition.");
            int previous = -1;
            foreach (var item in list)
            {
                if (item is not JsonValue id || !id.TryGetValue<int>(out int record) || record <= previous || record >= WorldCount)
                    throw new InvalidDataException("Expected unique atmosphere world records in ascending order.");
                entries.Add(new(region, record));
                previous = record;
            }
        }
        return entries.ToArray();
    }

    internal static Entry[] Saved(ProjectArchive project) => project.Entries.Keys
        .Where(path => path.StartsWith(Root, StringComparison.OrdinalIgnoreCase))
        .Select(path =>
        {
            var match = Regex.Match(path, @"\Aeditor/native-atmosphere/(Europe|USA)/(0|[1-9][0-9]?)\.json\z");
            if (!match.Success || !int.TryParse(match.Groups[2].Value, NumberStyles.None, CultureInfo.InvariantCulture, out int id) || id >= WorldCount)
                throw new InvalidDataException($"Invalid saved atmosphere path: {path}");
            return new Entry(match.Groups[1].Value, id);
        }).OrderBy(entry => entry.Region, StringComparer.Ordinal).ThenBy(entry => entry.Record).ToArray();

    // Derived permissions are requested in the package, never granted by the editor.
    internal static string[] RequestPermissions(string[] grants)
    {
        if (grants.Length < 2 || grants[0] != "runtime.basic" || grants[1] != "hud.write")
            throw new InvalidDataException("World lighting requires a standalone ABI 0.1 mod with world.read and level.write.");
        var list = grants.ToList();
        if (!list.Contains("world.read")) list.Insert(2, "world.read");
        if (!list.Contains("level.write"))
        {
            int index = list.FindIndex(key => key == GuestLevelParts.Permission || key?.StartsWith("services.", StringComparison.Ordinal) == true);
            list.Insert(index < 0 ? list.Count : index, "level.write");
        }
        if (list.Count > 39 + (list.Contains(GuestLevelParts.Permission) ? 1 : 0))
            throw new InvalidDataException("Too many guest permissions for the runtime.");
        return list.ToArray();
    }

    internal static void Collect(ProjectArchive project, JsonObject package, SortedDictionary<string, byte[]> files)
    {
        var saved = Saved(project);
        if (saved.Length == 0) return;
        // Level edits may have narrowed the package. Reject a mismatch rather
        // than copying water object IDs or dropping an explicit edition.
        var regions = GuestLibrary.ReadRegions(package);
        foreach (var item in saved)
        {
            if (!regions.Contains(item.Region))
                throw new InvalidDataException($"The saved atmosphere for {item.Region} is outside the packaged editions. Check the project and saved levels.");
            var path = FormattableString.Invariant($"{Root}{item.Region}/{item.Record}.json");
            files.Add(item.ArchivePath, Check(project.Entries[path], item.Record, path));
        }
        package["permissions"] = JsonSerializer.SerializeToNode(RequestPermissions(package["permissions"]?.Deserialize<string[]>() ?? []));
        package["atmospheres"] = JsonSerializer.SerializeToNode(saved.GroupBy(e => e.Region)
            .ToDictionary(g => g.Key, g => g.Select(e => e.Record).ToArray(), StringComparer.Ordinal));
    }

    internal static string Summary(Entry[] entries, Func<string, string, string> translate)
    {
        var rows = entries.GroupBy(item => item.Region).ToArray();
        var text = string.Join(" · ", rows.Select(row =>
            (row.Key == "Europe" ? "PAL" : row.Key) + " " + string.Join(", ", row.Select(item => item.Record))));
        if (rows.Length == 1)
        {
            string other = rows[0].Key == "Europe" ? "USA" : "PAL";
            text += translate($" · Geen lichtwijzigingen voor {other}", $" · No lighting changes for {other}");
        }
        else if (rows.Length == 2 && !rows[0].Select(e => e.Record).ToHashSet().SetEquals(rows[1].Select(e => e.Record)))
            text += translate(" · Verschillende levels per editie", " · Different levels per edition");
        return translate("Licht en omgeving · ", "Lighting and environment · ") + text;
    }
}
