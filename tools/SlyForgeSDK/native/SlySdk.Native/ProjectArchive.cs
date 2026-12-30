using System;
using System.Collections.Generic;
using System.Globalization;
using System.IO;
using System.IO.Compression;
using System.Linq;
using System.Security.Cryptography;
using System.Text;
using System.Text.Json;
using System.Text.Json.Nodes;
using System.Text.RegularExpressions;
using System.Threading;

namespace SlySdk.Native;

public sealed partial class ProjectArchive
{
    private const string ManifestPath = "mod.json";
    internal const int MaxManifestSize = 512 * 1024;
    internal const int MaxEntrySize = 128 * 1024 * 1024;
    internal const long MaxArchiveSize = 512L * 1024 * 1024;
    internal const int MaxEntryCount = 8192;
    private static readonly UTF8Encoding Utf8 = new(false, true);
    private static readonly JsonSerializerOptions ManifestJson = new() { WriteIndented = true };
    private static readonly DateTimeOffset PackageDate = new(1980, 1, 1, 0, 0, 0, TimeSpan.Zero);
    private static readonly Regex DeviceName = new(
        @"\A(?:con|prn|aux|nul|conin\$|conout\$|(?:com|lpt)[1-9¹²³])\z",
        RegexOptions.IgnoreCase | RegexOptions.CultureInvariant);
    private static readonly Regex ModId = new(@"\A[a-zA-Z0-9_-][a-zA-Z0-9_.-]{0,63}\z");
    private static readonly Regex ModVersion = new(
        @"\A(?:0|[1-9][0-9]*)\.(?:0|[1-9][0-9]*)\.(?:0|[1-9][0-9]*)(?:-[0-9A-Za-z-]+(?:\.[0-9A-Za-z-]+)*)?(?:\+[0-9A-Za-z-]+(?:\.[0-9A-Za-z-]+)*)?\z");
    private static readonly Regex CoverPath = new(@"\Aassets/project/cover-[0-9a-f]{1,64}\.(?:png|jpe?g)\z");
    private static readonly uint[] CrcTable = Enumerable.Range(0, 256).Select(index =>
    {
        var value = (uint)index;
        for (var bit = 0; bit < 8; bit++)
            value = (value & 1) == 1 ? 0xedb88320u ^ (value >> 1) : value >> 1;
        return value;
    }).ToArray();

    private ProjectArchive(JsonObject manifest, Dictionary<string, byte[]> entries)
    {
        Manifest = manifest;
        Entries = entries;
    }

    public JsonObject Manifest { get; }
    public Dictionary<string, byte[]> Entries { get; }
    internal ProjectArchive Snapshot() => new((JsonObject)Manifest.DeepClone(), new Dictionary<string, byte[]>(Entries, Entries.Comparer));
    public string Name => Text(Manifest["name"]) ?? string.Empty;
    public string Author => Text(Manifest["author"]) ?? string.Empty;
    public string Version => Text(Manifest["version"]) ?? string.Empty;
    public string Description => Text(Manifest["description"]) ?? string.Empty;
    public string Category => Text(Manifest["category"]) ?? "custom";
    public string Cover => Text(Manifest["cover"]) ?? string.Empty;
    public string Game => Text(Manifest["game"]) ?? string.Empty;
    public IReadOnlyList<string> Regions => Manifest["regions"] is JsonArray values
        ? values.Select(Text).OfType<string>().ToArray()
        : Array.Empty<string>();

    public bool UpdateMetadata(string name, string author, string version, string description)
        => UpdateMetadata(name, author, version, description, null);

    internal bool UpdateMetadata(string name, string author, string version, string description, CoverChange? cover,
        string? category = null, bool validateOnly = false)
    {
        var proposed = (JsonObject)Manifest.DeepClone();
        AssignMetadata(proposed, name.Trim(), author.Trim(), version.Trim(), description);
        if (category is not null) proposed["category"] = category;
        ValidateEditableMetadata(proposed);
        return ApplyChanges(proposed, cover, validateOnly);
    }

    public bool SetCover(string path, byte[] bytes)
    {
        ArgumentNullException.ThrowIfNull(path);
        ArgumentNullException.ThrowIfNull(bytes);
        return ApplyChanges((JsonObject)Manifest.DeepClone(), new CoverChange(path, bytes));
    }

    public bool RemoveCover() => ApplyChanges((JsonObject)Manifest.DeepClone(), new CoverChange(null, null));

    internal sealed record CoverChange(string? Path, byte[]? Bytes);

    private bool ApplyChanges(JsonObject proposed, CoverChange? cover, bool validateOnly = false)
    {
        var previousPath = Cover;
        var newPath = cover?.Path;
        byte[]? newBytes = null;
        if (cover is not null)
        {
            if (newPath is null) proposed.Remove("cover");
            else
            {
                ValidatePath(newPath);
                if (!CoverPath.IsMatch(newPath))
                    throw new InvalidDataException("Een cover moet als assets/project/cover-{hash}.png of .jpg worden opgeslagen.");
                if (cover.Bytes is not { Length: > 0 and <= MaxEntrySize } bytes)
                    throw new InvalidDataException("De cover valt buiten de projectlimiet.");
                if (!Entries.TryGetValue(newPath, out var existing))
                    newBytes = bytes;
                else if (!bytes.AsSpan().SequenceEqual(existing))
                    throw new InvalidDataException($"Het coverpad '{newPath}' bevat al een ander bestand.");
                proposed["cover"] = newPath;
            }
        }
        if (newBytes is null && JsonNode.DeepEquals(Manifest, proposed)) return false;

        var discardPrevious = cover is not null && previousPath != newPath && CoverPath.IsMatch(previousPath);
        IEnumerable<KeyValuePair<string, byte[]>> entries = Entries;
        if (discardPrevious) entries = entries.Where(entry => entry.Key != previousPath);
        if (newPath is not null && newBytes is not null) entries = entries.Append(KeyValuePair.Create(newPath, newBytes));
        ValidateEntries(entries, EncodeManifest(proposed).Length);
        if (validateOnly) return true;

        if (newPath is not null && newBytes is not null) Entries.Add(newPath, (byte[])newBytes.Clone());
        if (discardPrevious) Entries.Remove(previousPath);
        if (cover is not null)
        {
            if (newPath is null) Manifest.Remove("cover");
            else Manifest["cover"] = newPath;
        }
        AssignMetadata(Manifest, Text(proposed["name"])!, Text(proposed["author"])!,
            Text(proposed["version"])!, Text(proposed["description"])!);
        if (Text(proposed["category"]) is { } category) Manifest["category"] = category;
        return true;
    }

    public static ProjectArchive Create(string name, string author, string description)
    {
        var displayName = name.Trim();
        var normalized = displayName.Normalize(NormalizationForm.FormKD);
        var slugInput = new string(normalized.Where(c =>
            char.GetUnicodeCategory(c) is not UnicodeCategory.NonSpacingMark).ToArray()).ToLowerInvariant();
        var id = Regex.Replace(slugInput, "[^a-z0-9]+", "-").Trim('-');
        if (id.Length > 64)
            id = id[..64].TrimEnd('-');
        if (id.Length == 0)
            id = "mod";
        if (DeviceName.IsMatch(id))
            id = "mod-" + id;

        var manifest = new JsonObject
        {
            ["format"] = "slymod",
            ["formatVersion"] = 1,
            ["apiVersion"] = 1,
            ["id"] = id,
            ["name"] = displayName,
            ["author"] = string.IsNullOrWhiteSpace(author) ? "Creator" : author.Trim(),
            ["description"] = description,
            ["version"] = "1.0.0",
            ["game"] = "sly3",
            // The test installation is a preview choice. Only edition-bound assets narrow an export.
            ["regions"] = new JsonArray("Europe", "USA"),
            ["changes"] = new JsonArray()
        };
        ValidateManifest(manifest);
        return new ProjectArchive(manifest, new Dictionary<string, byte[]>(StringComparer.Ordinal));
    }

    // The WPF editor can also import standalone worlds. Review-only tools
    // link this file without the level editor and keep their original path.
    static partial void ReadLevelPackage(ZipArchive archive, long length, JsonObject manifest, ref ProjectArchive? level);
    static partial void CheckGuestEntry(JsonObject manifest, string name, long size);
    partial void CheckGuestFiles();

    public static ProjectArchive Load(string file)
    {
        using var source = File.OpenRead(file);
        if (source.Length > MaxArchiveSize)
            throw new InvalidDataException("Het projectarchief overschrijdt 512 MiB.");

        using var archive = new ZipArchive(source, ZipArchiveMode.Read);
        if (archive.Entries.Count > MaxEntryCount)
            throw new InvalidDataException("Het projectarchief bevat te veel bestanden.");

        var paths = new EntryPaths();
        var files = new Dictionary<string, ZipArchiveEntry>(StringComparer.Ordinal);
        long expandedSize = 0;
        foreach (var entry in archive.Entries)
        {
            var directory = entry.FullName.EndsWith('/');
            var name = directory ? entry.FullName[..^1] : entry.FullName;
            paths.Add(name, directory);
            var attributes = unchecked((uint)entry.ExternalAttributes);
            var unixType = (attributes >> 28) & 15;
            if ((attributes & (uint)FileAttributes.ReparsePoint) != 0
                || (unixType != 0 && unixType != (directory ? 4u : 8u))
                || entry.IsEncrypted)
            {
                throw new InvalidDataException($"Niet-ondersteund ZIP-bestandstype voor '{name}'.");
            }

            expandedSize += entry.Length;
            if (entry.Length > MaxEntrySize || expandedSize > MaxArchiveSize || (directory && entry.Length != 0))
                throw new InvalidDataException($"Bestand '{name}' overschrijdt de projectlimiet.");
            if (!directory)
                files.Add(name, entry);
        }

        var prefix = ManifestPrefix(files);
        var metadata = files[prefix + ManifestPath];
        if (metadata.Length > MaxManifestSize)
            throw new InvalidDataException("Het manifest overschrijdt 512 KiB.");

        JsonObject manifest;
        try
        {
            manifest = JsonNode.Parse(DecodeText(ReadEntry(metadata))) as JsonObject
                ?? throw new InvalidDataException("mod.json moet een JSON-object bevatten.");
        }
        catch (Exception error) when (error is JsonException or DecoderFallbackException)
        {
            throw new InvalidDataException("Ongeldig UTF-8- of JSON-manifest in mod.json.", error);
        }
        ProjectArchive? level = null;
        if (Path.GetExtension(file).Equals(".sly3mod", StringComparison.OrdinalIgnoreCase))
            ReadLevelPackage(archive, source.Length, manifest, ref level);
        if (level != null) return level;
        ValidateManifest(manifest);

        var contents = new Dictionary<string, byte[]>(StringComparer.Ordinal);
        foreach (var (name, entry) in files)
        {
            var relative = name[prefix.Length..];
            CheckGuestEntry(manifest, relative, entry.Length);
            if (relative != ManifestPath)
                contents.Add(relative, ReadEntry(entry));
        }
        ValidateCover(manifest, contents.ContainsKey);
        var result = new ProjectArchive(manifest, contents);
        result.CheckGuestFiles();
        return result;
    }

    public string ReadText(string path)
    {
        ValidatePath(path);
        return Entries.TryGetValue(path, out var contents) ? DecodeText(contents) : string.Empty;
    }

    public void SetText(string path, string text)
    {
        ValidatePath(path);
        if (string.Equals(path, ManifestPath, StringComparison.OrdinalIgnoreCase))
            throw new InvalidDataException("Gebruik het aparte projectmanifest om mod.json te bewerken.");
        Entries[path] = Utf8.GetBytes(text);
    }

    internal bool ReplaceEntries(string folder, IReadOnlyDictionary<string, byte[]> updated)
    {
        var current = Entries.Where(entry => entry.Key.StartsWith(folder, StringComparison.Ordinal)).ToArray();
        if (updated.Count == current.Length && current.All(entry => updated.TryGetValue(entry.Key, out var bytes)
            && entry.Value.AsSpan().SequenceEqual(bytes))) return false;
        ValidateEntries(Entries.Where(entry => !entry.Key.StartsWith(folder, StringComparison.Ordinal))
            .Concat(updated), EncodeManifest(Manifest).Length);
        foreach (var entry in current) Entries.Remove(entry.Key);
        foreach (var entry in updated) Entries.Add(entry.Key, entry.Value);
        return true;
    }

    public void Save(string file, bool includeEditor = true) => SaveCore(file, includeEditor, null, false);

    // Check once more after compression. A slow save must not overwrite edits made while it ran.
    internal string SaveChecked(string file, string? expectedHash)
        => SaveCore(file, true, expectedHash, true)!;

    internal static string FileHash(string file)
    {
        using var input = File.OpenRead(file);
        if (input.Length > MaxArchiveSize) throw new InvalidDataException("Project archive exceeds 512 MiB.");
        return Convert.ToHexString(SHA256.HashData(input));
    }

    private string? SaveCore(string file, bool includeEditor, string? expectedHash, bool checkDisk)
    {
        ValidateManifest(Manifest);
        CheckGuestFiles();
        var metadata = EncodeManifest(Manifest);

        var files = Entries
            .Where(item => includeEditor || !item.Key.StartsWith("editor/", StringComparison.OrdinalIgnoreCase))
            .OrderBy(item => item.Key, StringComparer.Ordinal).ToArray();
        ValidateEntries(files, metadata.Length);
        ValidateCover(Manifest, cover => files.Any(item => item.Key == cover));

        var destination = Path.GetFullPath(file);
        var directory = Path.GetDirectoryName(destination)!;
        Directory.CreateDirectory(directory);
        var temporary = Path.Combine(directory, $".sly-project-{Guid.NewGuid():N}.tmp");
        try
        {
            using (var stream = new FileStream(temporary, FileMode.CreateNew, FileAccess.Write, FileShare.None))
            {
                using (var archive = new ZipArchive(stream, ZipArchiveMode.Create, leaveOpen: true))
                {
                    WriteEntry(archive, ManifestPath, metadata);
                    foreach (var (name, body) in files)
                        WriteEntry(archive, name, body);
                }
                if (stream.Length > MaxArchiveSize)
                    throw new InvalidDataException("Het projectarchief overschrijdt 512 MiB.");
                stream.Flush(flushToDisk: true);
            }
            if (!checkDisk)
            {
                File.Move(temporary, destination, overwrite: true);
                return null;
            }
            var hash = FileHash(temporary);
            if (expectedHash is null) File.Move(temporary, destination, overwrite: false);
            else
            {
                // Serialize SDK writers to this path, even between independent editor processes.
                var key = Convert.ToHexString(SHA256.HashData(Utf8.GetBytes(destination.ToUpperInvariant())));
                using var gate = new Mutex(false, "SlyForgeSave-" + key);
                try { if (!gate.WaitOne(TimeSpan.FromSeconds(3))) throw new IOException("Project is being saved."); }
                catch (AbandonedMutexException) { /* Check the file left by the previous writer. */ }
                try
                {
                    using var original = File.Open(destination, FileMode.Open, FileAccess.Read, FileShare.Read | FileShare.Delete);
                    if (original.Length > MaxArchiveSize || Convert.ToHexString(SHA256.HashData(original)) != expectedHash)
                        throw new IOException("External change to the project. Save a copy or reopen it.");
                    File.Replace(temporary, destination, null);
                }
                finally { gate.ReleaseMutex(); }
            }
            return hash;
        }
        finally
        {
            if (File.Exists(temporary))
                File.Delete(temporary);
        }
    }

    private static byte[] EncodeManifest(JsonObject manifest)
    {
        var bytes = Utf8.GetBytes(manifest.ToJsonString(ManifestJson) + "\n");
        if (bytes.Length > MaxManifestSize)
            throw new InvalidDataException("Het manifest overschrijdt 512 KiB.");
        return bytes;
    }

    private static void ValidateEntries(IEnumerable<KeyValuePair<string, byte[]>> files, int metadataSize)
    {
        var paths = new EntryPaths();
        paths.Add(ManifestPath);
        var entryCount = 1;
        long expandedSize = metadataSize;
        foreach (var (name, bytes) in files)
        {
            if (++entryCount > MaxEntryCount)
                throw new InvalidDataException("Het projectarchief bevat te veel bestanden.");
            paths.Add(name);
            expandedSize += bytes.LongLength;
            if (bytes.Length > MaxEntrySize || expandedSize > MaxArchiveSize)
                throw new InvalidDataException($"Bestand '{name}' overschrijdt de projectlimiet.");
        }
    }

    private static void WriteEntry(ZipArchive archive, string name, byte[] contents)
    {
        var entry = archive.CreateEntry(name, CompressionLevel.Fastest);
        entry.LastWriteTime = PackageDate;
        using var output = entry.Open();
        output.Write(contents);
    }

    private static byte[] ReadEntry(ZipArchiveEntry entry)
    {
        var contents = new byte[checked((int)entry.Length)];
        using var input = entry.Open();
        try
        {
            input.ReadExactly(contents);
        }
        catch (EndOfStreamException error)
        {
            throw new InvalidDataException($"Onvolledig ZIP-bestand '{entry.FullName}'.", error);
        }
        if (input.ReadByte() != -1)
            throw new InvalidDataException($"ZIP-bestand '{entry.FullName}' heeft een onjuiste lengte.");

        var crc = uint.MaxValue;
        foreach (var value in contents)
            crc = CrcTable[(crc ^ value) & 255] ^ (crc >> 8);
        if (~crc != entry.Crc32)
            throw new InvalidDataException($"Ongeldige ZIP-CRC voor '{entry.FullName}'.");
        return contents;
    }

    private static string ManifestPrefix(Dictionary<string, ZipArchiveEntry> files)
    {
        if (files.ContainsKey(ManifestPath))
            return string.Empty;
        var first = files.Keys.FirstOrDefault();
        if (first is not null && first.IndexOf('/') is var slash && slash >= 0)
        {
            var prefix = first[..(slash + 1)];
            if (files.ContainsKey(prefix + ManifestPath)
                && files.Keys.All(name => name.StartsWith(prefix, StringComparison.Ordinal)))
                return prefix;
        }
        throw new InvalidDataException("Het projectarchief bevat geen mod.json.");
    }

    private static string DecodeText(byte[] contents)
    {
        var text = Utf8.GetString(contents);
        return text.StartsWith('\uFEFF') ? text[1..] : text;
    }

    private static string? Text(JsonNode? node) =>
        node is JsonValue value && value.TryGetValue<string>(out var text) ? text : null;

    private static int? Number(JsonNode? node) =>
        node is JsonValue value && value.TryGetValue<int>(out var number) ? number : null;

    private static string RequiredText(JsonObject manifest, string property, int limit, bool allowEmpty = false)
    {
        var text = Text(manifest[property]);
        if (text is null || text.Length > limit || (!allowEmpty && string.IsNullOrWhiteSpace(text)))
            throw new InvalidDataException($"Ongeldig manifestveld '{property}'.");
        return text;
    }

    private static void ValidateManifest(JsonObject manifest)
    {
        var format = Text(manifest["format"]);
        if (format == "safehouse-mod")
            throw new InvalidDataException("Dit is een native SafeHouse-mod. Open de mod in SafeHouse of een Mod Manager.");
        if (format != "slymod" || Number(manifest["formatVersion"]) != 1)
            throw new InvalidDataException("Dit project gebruikt een onbekend Sly SDK-pakketformaat.");
        if (Number(manifest["apiVersion"]) is not >= 1)
            throw new InvalidDataException("Ongeldige apiVersion in het projectmanifest.");
        var id = RequiredText(manifest, "id", 64);
        if (!ModId.IsMatch(id) || id.EndsWith('.') || IsDevicePath(id))
            throw new InvalidDataException("Ongeldige id in het projectmanifest.");
        ValidateEditableMetadata(manifest);
        RequiredText(manifest, "game", 32);
        if (manifest["regions"] is not JsonArray regions
            || regions.Any(region => Text(region) is not { Length: > 0 and <= 32 } name || string.IsNullOrWhiteSpace(name)))
            throw new InvalidDataException("Het projectmanifest verwacht een lijst met regio's.");
    }

    private static void AssignMetadata(JsonObject manifest, string name, string author, string version, string description)
    {
        manifest["name"] = name;
        manifest["author"] = author;
        manifest["version"] = version;
        manifest["description"] = description;
    }

    internal static bool ValidMetadataVersion(string version) => version.Length <= 64 && ModVersion.IsMatch(version);

    private static void ValidateEditableMetadata(JsonObject manifest)
    {
        if (!ValidMetadataVersion(RequiredText(manifest, "version", 64)))
            throw new InvalidDataException("De modversie moet major.minor.patch gebruiken.");
        RequiredText(manifest, "name", 120);
        RequiredText(manifest, "author", 120);
        RequiredText(manifest, "description", 16000, allowEmpty: true);
    }

    private static void ValidateCover(JsonObject manifest, Func<string, bool> exists)
    {
        if (!manifest.ContainsKey("cover"))
            return;
        var cover = Text(manifest["cover"]);
        if (cover is null)
            throw new InvalidDataException("Ongeldig coverpad in het projectmanifest.");
        if (cover.Length == 0)
            return;
        ValidatePath(cover);
        if (!exists(cover))
            throw new InvalidDataException($"De cover ontbreekt in het project: '{cover}'.");
    }

    private static bool IsDevicePath(string component)
    {
        var firstDot = component.IndexOf('.');
        var device = firstDot < 0 ? component : component[..firstDot];
        return DeviceName.IsMatch(device.TrimEnd(' '));
    }

    internal static string[] ValidatePath(string path)
    {
        if (path.Length is 0 or > 512 || path.Any(c => char.IsControl(c) || "\\<>:\"|?*".Contains(c)))
            throw new InvalidDataException($"Ongeldig projectpad '{path}'.");
        var parts = path.Split('/');
        if (parts.Any(part => part.Length is 0 or > 255 || part.EndsWith('.') || part.EndsWith(' ') || IsDevicePath(part)))
            throw new InvalidDataException($"Ongeldig projectpad '{path}'.");
        return parts;
    }

    private sealed class EntryPaths
    {
        private readonly Dictionary<string, (string Name, bool Directory, bool Explicit)> _paths =
            new(StringComparer.OrdinalIgnoreCase);

        public void Add(string path, bool directory = false)
        {
            var parts = ValidatePath(path);
            var prefix = string.Empty;
            for (var index = 0; index < parts.Length; index++)
            {
                prefix = index == 0 ? parts[index] : prefix + "/" + parts[index];
                var canonical = prefix.Normalize(NormalizationForm.FormC);
                var exact = index == parts.Length - 1;
                var isDirectory = !exact || directory;
                var exists = _paths.TryGetValue(canonical, out var prior);
                if (exists && (prior.Name != prefix || prior.Directory != isDirectory || (exact && prior.Explicit)))
                    throw new InvalidDataException($"Dubbel of dubbelzinnig projectpad '{path}'.");
                if (!exists || exact)
                    _paths[canonical] = (prefix, isDirectory, exact);
            }
        }
    }
}
