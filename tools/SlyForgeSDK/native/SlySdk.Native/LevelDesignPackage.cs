using System.IO;
using System.IO.Compression;
using System.Text.Json;
using System.Text.Json.Nodes;

namespace SlySdk.Native;

// v1 is data only. Keep the SDK source entry separate from the launcher's
// id-scoped files/ payload. Never extract an imported archive into a profile.
public sealed partial class ProjectArchive
{
    private static string LevelPayload(string id) => $"files/SlyForge/Levels/{id}/LevelDesign.json";

    private static JsonObject CheckLevelManifest(JsonObject data)
    {
        if (data.Count != 11 || Text(data["format"]) != "safehouse-mod" || Number(data["format_version"]) != 1
            || Number(data["level_design"]) != 1 || Text(data["category"]) != "world" || Text(data["game"]) != "sly3"
            || data["regions"] is not JsonArray { Count:2 } regions
            || !regions.Any(node => Text(node) == "Europe") || !regions.Any(node => Text(node) == "USA"))
            throw new InvalidDataException("Expected a SafeHouse level v1 for PAL and USA.");

        var id = RequiredText(data,"id",64);
        string device = id.Split('.')[0];
        if (id.EndsWith(".disabled",StringComparison.OrdinalIgnoreCase)
            || device.Equals("com0",StringComparison.OrdinalIgnoreCase)
            || device.Equals("lpt0",StringComparison.OrdinalIgnoreCase)
            || RequiredText(data,"name",120).Any(char.IsControl)
            || RequiredText(data,"author",120).Any(char.IsControl)
            || RequiredText(data,"description",16000,true).Any(c => char.IsControl(c) && c is not ('\t' or '\r' or '\n')))
            throw new InvalidDataException("Invalid level id, name, author or description.");

        var sdk = (JsonObject)data.DeepClone();
        sdk.Remove("format_version");
        sdk.Remove("level_design");
        sdk["format"] = "slymod";
        sdk["formatVersion"] = 1;
        sdk["apiVersion"] = 1;
        sdk["changes"] = new JsonArray();
        ValidateManifest(sdk);
        return sdk;
    }

    static partial void ReadLevelPackage(ZipArchive archive, long length, JsonObject manifest, ref ProjectArchive? level)
    {
        try
        {
            if (Text(manifest["format"]) != "safehouse-mod") return;
            if (!manifest.ContainsKey("level_design"))
            {
                level=ReadEnvironmentPackage(archive,length,manifest);
                return;
            }
            if (length > 1024*1024 || archive.Entries.Count is not (2 or 3) || archive.GetEntry(ManifestPath) == null)
                throw new InvalidDataException("Expected a manifest, a level and an optional environment.");
            JsonObject sdk = CheckLevelManifest(manifest);
            var entry = archive.GetEntry(LevelPayload(Text(sdk["id"])!));
            if (entry == null || entry.Length is <= 0 or > LevelDesign.MaxBytes)
                throw new InvalidDataException("Missing or oversized LevelDesign.json.");
            var bytes = LevelDesign.Read(ReadEntry(entry),false,playable:true).Encode();
            var entries = new Dictionary<string,byte[]>(StringComparer.Ordinal) { [LevelDesign.Entry] = bytes };
            if (archive.Entries.Count == 3)
            {
                var profile = archive.GetEntry(LevelAtmosphere.Payload(Text(sdk["id"])!));
                if (profile == null || profile.Length is <= 0 or > SafeHouseNativeWorldProject.AtmosphereLimit)
                    throw new InvalidDataException("Unexpected file or oversized level environment.");
                entries.Add(LevelAtmosphere.Entry,LevelAtmosphere.Validate(ReadEntry(profile)));
            }
            level = new ProjectArchive(sdk,entries);
        }
        catch (Exception issue) when (issue is ArgumentException or JsonException or InvalidOperationException)
        {
            throw new InvalidDataException("Invalid or ambiguous level manifest.",issue);
        }
    }

    internal LevelPackage BuildLevelPackage(bool dutch)
    {
        if (Category != "world" || Game != "sly3" || !Entries.TryGetValue(LevelDesign.Entry,out var bytes))
            throw new InvalidDataException(dutch ? "Open eerst een levelproject." : "Open a level project first.");
        var level = LevelDesign.Read(bytes,dutch,playable:true);
        var profile = LevelAtmosphere.Read(this);
        try
        {
            ValidateManifest(Manifest);
            var data = SafeHouseTexturePack.CreateManifest(Manifest);
            data["regions"] = new JsonArray("Europe","USA");
            data["level_design"] = 1;
            CheckLevelManifest(data);
            return new LevelPackage(Text(data["id"])!,EncodeManifest(data),level.Encode(),level.Npcs.Count,profile);
        }
        catch (InvalidDataException cause)
        {
            throw new InvalidDataException(dutch
                ? "Controleer de pakket-id, naam, auteur, versie en beschrijving van het level."
                : "Check the level package id, name, author, version and description.",cause);
        }
    }

    internal sealed class LevelPackage(string id, byte[] manifest, byte[] payload, int npcCount, byte[]? profile)
    {
        internal int NpcCount { get; } = npcCount;
        internal bool HasAtmosphere => profile != null;

        // Only write bytes rebuilt from validated project data. The game gets
        // a fresh directory even when the project came from a downloaded ZIP.
        internal string Stage(DirectoryInfo session, bool native)
        {
            if (!native && HasAtmosphere)
                throw new InvalidOperationException("The selected runtime cannot play a custom level environment.");
            string root = Path.Combine(session.FullName,"Level-"+Guid.NewGuid().ToString("N"));
            Directory.CreateDirectory(root);
            if (!native)
            {
                string map = Path.Combine(root,"level.json");
                File.WriteAllBytes(map,payload);
                return map;
            }
            string package = Path.Combine(root,id);
            string file = Path.Combine(package,LevelPayload(id));
            Directory.CreateDirectory(Path.GetDirectoryName(file)!);
            File.WriteAllBytes(Path.Combine(package,ManifestPath),manifest);
            File.WriteAllBytes(file,payload);
            if (profile != null) File.WriteAllBytes(Path.Combine(package,LevelAtmosphere.Payload(id)),profile);
            return package;
        }

        internal void Save(string destination)
        {
            ProjectDisk.CheckDestination(destination,export:true);
            string? before = File.Exists(destination) ? FileHash(destination) : null;
            string directory = Path.GetDirectoryName(destination)!;
            string temporary = Path.Combine(directory,$".sly-level-{Guid.NewGuid():N}.sly3mod");
            try
            {
                using (var stream = new FileStream(temporary,FileMode.CreateNew,FileAccess.Write,FileShare.None))
                {
                    using (var zip = new ZipArchive(stream,ZipArchiveMode.Create,leaveOpen:true))
                    {
                        WriteEntry(zip,ManifestPath,manifest);
                        WriteEntry(zip,LevelPayload(id),payload);
                        if (profile != null) WriteEntry(zip,LevelAtmosphere.Payload(id),profile);
                    }
                    stream.Flush(flushToDisk:true);
                }
                var reopened = Load(temporary);
                if (!reopened.Entries[LevelDesign.Entry].AsSpan().SequenceEqual(payload) ||
                    !LevelAtmosphere.Same(profile,LevelAtmosphere.Read(reopened)))
                    throw new InvalidDataException("Level export verification failed.");
                ProjectDisk.CheckDestination(destination,export:true);
                if (before == null) File.Move(temporary,destination);
                else
                {
                    if (FileHash(destination) != before) throw new IOException("Destination changed during export.");
                    File.Replace(temporary,destination,null);
                }
            }
            finally { if (File.Exists(temporary)) File.Delete(temporary); }
        }
    }
}
