using System.IO;
using System.Text.Json;
using System.Text.Json.Nodes;
using System.Windows.Media;

namespace SlySdk.Native;

// The Test World borrows the v_ext record, never the campaign's profile.
// Leave the optional sidecar absent until the author changes a setting.
internal static class LevelAtmosphere
{
    internal const string Entry = "data/LevelAtmosphere.json";
    internal static readonly SafeHouseInstallations.World World = new(3,"v_ext");
    internal static string Payload(string id) => $"files/SlyForge/Levels/{id}/atmosphere.json";

    internal static byte[] Validate(byte[] bytes)
    {
        SafeHouseNativeWorldProject.ValidateAtmosphere(World,bytes);
        using var doc = JsonDocument.Parse(bytes);
        var root = doc.RootElement;
        if ((root.TryGetProperty("waterOid",out var oid) && oid.GetInt32() != 0) ||
            (root.TryGetProperty("waterGroup",out var group) && group.GetInt32() != -1))
            throw new InvalidDataException("A generated map cannot reference a campaign water object.");
        return bytes;
    }

    internal static byte[]? Read(ProjectArchive project) =>
        project.Entries.TryGetValue(Entry,out var bytes) ? Validate(bytes) : null;

    internal static void Store(ProjectArchive project,byte[]? profile)
    {
        if (profile == null) project.Entries.Remove(Entry);
        else project.Entries[Entry] = Validate(profile);
    }

    internal static bool Same(byte[]? a, byte[]? b) => a == b || a != null && b != null && a.AsSpan().SequenceEqual(b);

    // Mirror the original generated level when its owner starts editing.
    // Imported partial profiles remain partial, with their original values.
    internal static JsonObject Draft(byte[]? profile,bool water) => profile != null
        ? JsonNode.Parse(Validate(profile))!.AsObject()
        : new JsonObject
        {
            ["version"]=1, ["world"]=World.Record, ["sky"]=true, ["clouds"]=true, ["water"]=water,
            ["waterOid"]=0, ["waterGroup"]=-1, ["waterCenter"]=new JsonArray(0d,0d,-95d),
            ["waterHalfSize"]=new JsonArray(24000d,24000d)
        };

    internal static bool Flag(JsonObject obj,string name) => obj[name]?.GetValue<bool>() ?? false;
    internal static double Number(JsonObject obj,string name,double fallback) =>
        obj[name]?.GetValue<double>() ?? fallback;
    internal static Color Tint(JsonObject obj,string name,Color fallback)
    {
        if (obj[name] is not JsonArray a) return fallback;
        byte C(int i) => (byte)Math.Round(a[i]!.GetValue<double>()*255);
        return Color.FromRgb(C(0),C(1),C(2));
    }

    internal static bool IsWater(LevelDesign map,byte[]? bytes) =>
        bytes == null ? map.Base == "water" : Flag(JsonNode.Parse(bytes)!.AsObject(),"water");
}
