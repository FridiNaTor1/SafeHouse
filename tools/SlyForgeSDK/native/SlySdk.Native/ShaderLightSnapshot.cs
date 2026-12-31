using System.Text.Json;

namespace SlySdk.Native;

// Host measurements for a single camera and frame. No resources are opened
// from the payload and no scene data is serialized into the user's project.
internal sealed record ShaderLamp(string Id, double X, double Y, double Z, double Radius);
internal sealed record ShaderLightSnapshot(int Requested, int Capacity, int Collected, int Eligible, int Culled,
    int Submitted, int Overflow, int MaxTile, int? Shadowed, int Contact, string Fallback, int[] Tiles, ShaderLamp[] Lamps,
    int Invalid, int? Shaded, ShaderLampShadows? Shadows)
{
    internal const int Columns = 16, Rows = 9;
    internal const string Prefix = "studio-v2: lights ";

    internal static ShaderLightSnapshot? Read(string line)
    {
        if (line.Length > 65536 || !line.StartsWith(Prefix, StringComparison.Ordinal)) return null;
        try
        {
            using var json = JsonDocument.Parse(line.AsMemory(Prefix.Length), new JsonDocumentOptions { MaxDepth = 4 });
            var data = json.RootElement;
            if (data.ValueKind != JsonValueKind.Object) return null;
            var names = new HashSet<string>(StringComparer.Ordinal);
            if (data.EnumerateObject().Any(field => !names.Add(field.Name))) return null;
            int Count(string key)
            {
                int value = data.GetProperty(key).GetInt32();
                return value < 0 ? throw new FormatException() : value;
            }
            var grid = data.GetProperty("tiles");
            if (grid.GetArrayLength() != Columns * Rows) return null;
            var tiles = grid.EnumerateArray().Select(t => t.GetInt32()).ToArray();
            if (tiles.Any(n => n < 0)) return null;
            var records = data.GetProperty("lights");
            if (records.GetArrayLength() > 128) return null;
            var lamps = new List<ShaderLamp>();
            var ids = new HashSet<string>(StringComparer.Ordinal);
            foreach (var record in records.EnumerateArray())
            {
                if (record.GetArrayLength() != 5) return null;
                string? id = record[0].ValueKind == JsonValueKind.Number ? record[0].GetRawText() : record[0].GetString();
                if (id is not { Length: > 0 and <= 72 } || !ids.Add(id) ||
                    id.Any(c => !char.IsAsciiLetterOrDigit(c) && !"_.:-".Contains(c))) return null;
                var lamp = new ShaderLamp(id, record[1].GetDouble(), record[2].GetDouble(), record[3].GetDouble(), record[4].GetDouble());
                if (!(double.IsFinite(lamp.X) && double.IsFinite(lamp.Y) && double.IsFinite(lamp.Z) &&
                      double.IsFinite(lamp.Radius) && lamp.Radius > 0)) return null;
                lamps.Add(lamp);
            }
            string? fallback = data.GetProperty("fallback").GetString();
            if (fallback == null) return null;
            // Do not surface arbitrary paths or strings from a guest log line.
            if (fallback.Length > 96 || fallback.Any(c => !char.IsAsciiLetterOrDigit(c) && !" .,_-".Contains(c)))
                fallback = "…";
            int submitted = Count("submitted");
            int contact = Count("contact");
            var shadows = ShaderLampShadows.Read(data, submitted, capture: false);
            if (shadows != null && submitted != lamps.Count) return null;
            int? shadowed = data.GetProperty("shadowed").ValueKind == JsonValueKind.Null ? null : Count("shadowed");
            return new(Count("requested"), Count("capacity"), Count("collected"), Count("eligible"), Count("culled"),
                submitted, Count("overflow"), Count("maxTile"), shadowed, contact,
                fallback, tiles, lamps.ToArray(), data.TryGetProperty("invalid", out _) ? Count("invalid") : 0,
                data.TryGetProperty("shaded", out var shaded) && shaded.ValueKind != JsonValueKind.Null ? Count("shaded") : null,
                shadows);
        }
        catch (Exception issue) when (issue is JsonException or InvalidOperationException or FormatException or KeyNotFoundException)
        {
            return null;
        }
    }
}
