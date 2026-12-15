using System.IO;
using System.Text.Json;
using System.Text.Json.Nodes;
using static System.Buffers.Binary.BinaryPrimitives;

namespace SlySdk.Native;

// glTF extras carry the edition-specific local lookup and sparse edits. The binary
// chunk stays the author's standalone model. These bytes are part of the normal
// package digest. They cannot name a file, opt into a permission or select an EXE.
internal sealed record GuestVehicleLink(string Kind, string Mode, string World, byte[] Reference, byte[] Edits)
{
    internal const string Body = "files/assets/models/vehicles/body.glb";
    internal const string RefKey = "editor/vehicle-reference.json";
    internal const string EditKey = "editor/vehicle-edits.json";
    private const string Extension = "slyforgeVehicle";
    private const int Limit = 1024 * 1024;
    private static InvalidDataException Invalid() => new("Invalid local vehicle link. Check the game, region and model.");

    private static int JsonLength(byte[] glb)
    {
        if (glb.Length is < 24 or > Limit || !glb.AsSpan().StartsWith("glTF"u8) ||
            ReadInt32LittleEndian(glb.AsSpan(4)) != 2 || ReadInt32LittleEndian(glb.AsSpan(8)) != glb.Length ||
            !glb.AsSpan(16, 4).SequenceEqual("JSON"u8)) throw Invalid();
        int n = ReadInt32LittleEndian(glb.AsSpan(12));
        if (n < 4 || n > glb.Length - 20 || n % 4 != 0) throw Invalid();
        return n;
    }

    private static GuestVehicleLink Decode(JsonObject link, string[] regions, string mode)
    {
        if (link.Count != 4 || link["version"]?.GetValue<int>() != 1 ||
            link["kind"]?.GetValue<string>() is not { } kind ||
            link["reference"] is not JsonObject reference || reference.Count != 8 ||
            reference["version"]?.GetValue<int>() != 1 || regions.Length != 1 ||
            reference["region"]?.GetValue<string>() != regions[0] ||
            reference["world"]?.GetValue<string>() is not { Length: >0 and <=64 } world ||
            !world.All(c => char.IsAsciiLetterOrDigit(c) || c == '_') ||
            reference["worldHash"]?.GetValue<string>() is not { Length:16 } hash || !hash.All(char.IsAsciiHexDigit) ||
            link["edits"] is not JsonObject edits || edits["Version"]?.GetValue<int>() != 1) throw Invalid();
        foreach (var key in new[] {"worldRecord","groupIndex","oid","classId"})
            if (reference[key]?.GetValue<int>() is not >= 0) throw Invalid();
        if (mode != (kind switch {
            "ship" => "water", "biplane" or "rc-helicopter" => "air",
            "rc-car" or "dump-truck" => "ground", _ => throw Invalid()
        })) throw Invalid();
        return new(kind, mode, world, JsonSerializer.SerializeToUtf8Bytes(reference), JsonSerializer.SerializeToUtf8Bytes(edits));
    }

    internal static GuestVehicleLink? Read(byte[] glb, string[] regions, string mode)
    {
        int n = JsonLength(glb);
        using var json = JsonDocument.Parse(glb.AsMemory(20,n));
        var root = json.RootElement;
        if (!root.TryGetProperty("extras", out var extra) || extra.ValueKind != JsonValueKind.Object ||
            !extra.TryGetProperty(Extension, out var link)) return null;
        if (root.EnumerateObject().Count(f => f.NameEquals("extras")) != 1 ||
            extra.EnumerateObject().Count(f => f.NameEquals(Extension)) != 1) throw Invalid();
        return Decode(GuestLibrary.Object(JsonSerializer.SerializeToUtf8Bytes(link), 32), regions, mode);
    }

    internal static byte[] ForPackage(ProjectArchive project, byte[] glb)
    {
        if (!project.Entries.TryGetValue(EditKey, out var edits)) return glb;
        if (!project.Entries.TryGetValue(RefKey, out var reference) || reference.Length > 2048 ||
            edits.Length > Limit || project.Manifest["objectSample"]?.GetValue<string>() is not { } kind) throw Invalid();
        int n = JsonLength(glb);
        var root = JsonNode.Parse(glb.AsSpan(20,n))!.AsObject();
        var extra = root["extras"]?.AsObject() ?? new JsonObject();
        if (extra.ContainsKey(Extension)) throw Invalid();
        if (root["extras"] == null) root["extras"] = extra;
        var link = new JsonObject {
            ["version"] = 1, ["kind"] = kind,
            ["reference"] = GuestLibrary.Object(reference,2), ["edits"] = GuestLibrary.Object(edits,32)
        };
        var settings = GuestLibrary.Object(project.Entries["files/vehicles.json"],32);
        Decode(link, GuestLibrary.ReadRegions(project.Manifest), settings["object"]?["mode"]?.GetValue<string>() ?? "ground");
        extra[Extension] = link;
        byte[] json = JsonSerializer.SerializeToUtf8Bytes(root);
        int padded = (json.Length+3) & ~3;
        if (glb.Length - n + padded > Limit)
            throw new InvalidDataException("Model and linked changes exceed 1 MiB. Reduce custom textures or mesh edits.");
        byte[] result = new byte[glb.Length - n + padded];
        glb.AsSpan(0,20).CopyTo(result);
        WriteInt32LittleEndian(result.AsSpan(8),result.Length);
        WriteInt32LittleEndian(result.AsSpan(12),padded);
        json.CopyTo(result,20);
        result.AsSpan(20+json.Length,padded-json.Length).Fill(0x20);
        glb.AsSpan(20+n).CopyTo(result.AsSpan(20+padded));
        return result;
    }
}
