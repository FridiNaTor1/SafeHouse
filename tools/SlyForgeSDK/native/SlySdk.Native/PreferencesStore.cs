using System.IO;
using System.Text;
using System.Text.Json;
using System.Text.Json.Serialization;

namespace SlySdk.Native;

internal sealed record Recent(string Name, string Path)
{
    [JsonExtensionData] public Dictionary<string, JsonElement>? Extra { get; set; }
}

internal sealed class Settings
{
    public List<Recent> Recent { get; set; } = [];
    public string? GameManifest { get; set; }
    public string? GameExecutable { get; set; }
    public string? ImageEditor { get; set; }
    public string? ClangdPath { get; set; }
    public string? NativeSourceDirectory { get; set; }
    public string? NativeCMakeSourceDirectory { get; set; }
    public string? NativeBuildDirectory { get; set; }
    public string? PalMeshDirectory { get; set; }
    public string? PersonalObjDirectory { get; set; }
    public string Language { get; set; } = "nl";
    public int FontSize { get; set; } = 12;
    public Dictionary<string, string> Shortcuts { get; set; } = new();
    public Dictionary<string, string[]> ExplorerPins { get; set; } = new();
    public Dictionary<string, int[]> PaneSizes { get; set; } = new();
    public Dictionary<string, string> PageLayouts { get; set; } = new() { ["assets"] = "model", ["textures"] = "material" };
    [JsonExtensionData] public Dictionary<string, JsonElement>? Extra { get; set; }
}

// Each window observes its own snapshot. Reading preferences never creates
// a file. Only a settings change publishes a separate Workshop document.
internal sealed class PreferencesStore(string directory)
{
    private const int MaxBytes = 4 * 1024 * 1024;
    private readonly string current = Path.Combine(directory, "workshop-settings.json");
    private readonly string legacy = Path.Combine(directory, "native-settings.json");
    private string Backup => current + ".bak";
    private readonly Dictionary<string, byte[]?> observed = [];
    private readonly Dictionary<string, Dictionary<string, JsonElement>> recentData = new(StringComparer.OrdinalIgnoreCase);
    private bool writable, damaged;

    internal Settings Load(out string? warning)
    {
        observed.Clear();
        recentData.Clear();
        writable = true;
        damaged = false;
        var settings = new Settings();
        var failed = new List<string>();
        string? source = null;
        foreach (var path in new[] { current, Backup, legacy })
        {
            try
            {
                var bytes = observed[path] = Read(path);
                if (bytes == null) continue;
                settings = Parse(bytes);
                source = path;
                break;
            }
            catch (JsonException)
            {
                failed.Add(Path.GetFileName(path));
                if (path == current) damaged = true;
            }
            catch (Exception e) when (e is IOException or UnauthorizedAccessException)
            {
                failed.Add(Path.GetFileName(path));
                writable = false; // Never replace a file we could not inspect.
            }
        }
        RememberRecent(settings);
        bool en = settings.Language == "en";
        string fallback = source == null
            ? (en ? "Using defaults." : "Standaardwaarden worden gebruikt.")
            : (en ? $"Using {Path.GetFileName(source)}." : $"{Path.GetFileName(source)} wordt gebruikt.");
        warning = failed.Count > 0
            ? (en ? $"Could not read {string.Join(", ", failed)}. " : $"Kan {string.Join(", ", failed)} niet lezen. ") + fallback
            : source == Backup ? fallback : null;
        return settings;
    }

    private static Settings Parse(ReadOnlyMemory<byte> bytes)
    {
        if (bytes.Span.StartsWith(Encoding.UTF8.Preamble)) bytes = bytes[Encoding.UTF8.Preamble.Length..];
        using var document = JsonDocument.Parse(bytes);
        var root = document.RootElement;
        // Check extension values too. JsonDocument decodes strings lazily and
        // duplicate names would silently discard the earlier value.
        static void Validate(JsonElement element)
        {
            switch (element.ValueKind)
            {
                case JsonValueKind.Object:
                    var names = new HashSet<string>(StringComparer.Ordinal);
                    foreach (var field in element.EnumerateObject())
                    {
                        if (!names.Add(field.Name)) throw new JsonException();
                        Validate(field.Value);
                    }
                    break;
                case JsonValueKind.Array:
                    foreach (var item in element.EnumerateArray()) Validate(item);
                    break;
                case JsonValueKind.String:
                    _ = element.GetString();
                    break;
            }
        }
        try { Validate(root); }
        catch (InvalidOperationException error) { throw new JsonException("Invalid Unicode in preferences.", error); }
        var value = root.Deserialize<Settings>();
        if (value == null || value.Language is not ("en" or "nl") || value.FontSize is < 10 or > 16 ||
            value.Shortcuts == null || value.PaneSizes == null || value.PageLayouts == null ||
            value.Recent == null || value.Recent.Any(r => r == null || string.IsNullOrWhiteSpace(r.Name)
                || string.IsNullOrWhiteSpace(r.Path) || r.Path.Contains('\0'))) throw new JsonException();
        return value;
    }

    private static byte[]? Read(string path)
    {
        try
        {
            if ((File.GetAttributes(path) & FileAttributes.ReparsePoint) != 0) throw new IOException();
            using var stream = new FileStream(path, FileMode.Open, FileAccess.Read, FileShare.Read | FileShare.Delete);
            if (stream.Length > MaxBytes) throw new IOException();
            var bytes = new byte[stream.Length];
            stream.ReadExactly(bytes);
            return bytes;
        }
        catch (FileNotFoundException) { return null; }
        catch (DirectoryNotFoundException) { return null; }
    }

    private void RememberRecent(Settings settings)
    {
        recentData.Clear();
        foreach (var item in settings.Recent)
            if (item.Extra != null) recentData[item.Path] = item.Extra;
    }

    internal string? Save(Settings settings)
    {
        bool en = settings.Language == "en";
        if (!writable)
            return en ? "Could not save preferences. Check file access and the 4 MiB size limit, then reopen SlyForge."
                      : "Kan de voorkeuren niet bewaren. Controleer de bestandstoegang en de limiet van 4 MiB en heropen SlyForge.";
        try
        {
            // RegisterRecent replaces the row when reopening a project.
            foreach (var item in settings.Recent)
                item.Extra ??= recentData.GetValueOrDefault(item.Path);
            var bytes = JsonSerializer.SerializeToUtf8Bytes(settings);
            if (bytes.Length > MaxBytes) throw new IOException();
            Parse(bytes); // Never publish a document that the next launch would reject.
            Directory.CreateDirectory(directory);
            string lockFile = current + ".lock";
            if (File.Exists(lockFile) && (File.GetAttributes(lockFile) & FileAttributes.ReparsePoint) != 0)
                throw new IOException();
            using var guard = new FileStream(lockFile, FileMode.OpenOrCreate, FileAccess.Write,
                FileShare.None, 1, FileOptions.DeleteOnClose);
            foreach (var (path, previous) in observed)
            {
                var actual = Read(path);
                if ((previous == null) != (actual == null) || !previous.AsSpan().SequenceEqual(actual))
                    return en ? "Preferences changed in another window. Reopen SlyForge before saving your changes."
                              : "De voorkeuren zijn in een ander venster gewijzigd. Heropen SlyForge voor je opnieuw bewaart.";
            }
            var original = observed[current];
            if (bytes.AsSpan().SequenceEqual(original)) return null;
            var temporary = current + "." + Guid.NewGuid().ToString("N") + ".tmp";
            try
            {
                using (var stream = new FileStream(temporary, FileMode.CreateNew, FileAccess.Write, FileShare.None))
                {
                    stream.Write(bytes);
                    stream.Flush(flushToDisk: true);
                }
                if (original == null) File.Move(temporary, current);
                else
                {
                    // A broken primary must never displace a usable .bak.
                    string previous = damaged ? current + ".corrupt-" + Guid.NewGuid().ToString("N") : Backup;
                    if (File.Exists(previous) && (File.GetAttributes(previous) & FileAttributes.ReparsePoint) != 0)
                        throw new IOException();
                    File.Replace(temporary, current, previous);
                }
            }
            finally { File.Delete(temporary); }
            observed.Clear();
            observed[current] = bytes;
            damaged = false;
            RememberRecent(settings);
            return null;
        }
        catch (Exception e) when (e is IOException or UnauthorizedAccessException or JsonException)
        {
            return en ? "Could not save workshop-settings.json. Check write access and disk space, then try again."
                      : "Kan workshop-settings.json niet bewaren. Controleer de schrijfrechten en vrije ruimte en probeer opnieuw.";
        }
    }
}
