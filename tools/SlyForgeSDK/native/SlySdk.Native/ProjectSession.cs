using System.IO;
using System.Security.Cryptography;
using System.Text;
using System.Text.Json;
using System.Text.Json.Nodes;

namespace SlySdk.Native;

// Immutable save baseline. Adopt Read(snapshot) only after that snapshot was saved successfully.
internal sealed class ProjectSession
{
    private const string SessionPath = "editor/session.json";
    private const int Version = 2;
    private sealed record FileState(string Path, Guid Id, long Revision, string Sha256);
    private readonly Dictionary<string, FileState> files = new(StringComparer.OrdinalIgnoreCase);
    private readonly long revision;
    private readonly string? manifestHash;

    internal bool NeedsMigration => revision == 0;
    internal Guid ProjectId { get; }
    internal string Workspace { get; }
    internal string? ActiveDocument { get; }

    private ProjectSession(Guid id, string workspace, long revision = 0, string? manifestHash = null, string? active = null)
    {
        ProjectId = id;
        Workspace = CheckWorkspace(workspace);
        this.revision = revision;
        this.manifestHash = manifestHash;
        ActiveDocument = active;
    }

    private static InvalidDataException Invalid(Exception? cause = null) =>
        new("Ongeldige projectgegevens in editor/session.json.", cause);

    private static string CheckWorkspace(string? value) => value is
        "home" or "overview" or "scene" or "assets" or "textures" or "worlds" or "scripts" or "docs"
        ? value : throw Invalid();

    private static Guid? ManifestId(ProjectArchive project)
    {
        if (!project.Manifest.TryGetPropertyValue("projectGuid", out var value)) return null;
        return value is JsonValue json && json.TryGetValue<string>(out var text) &&
            Guid.TryParseExact(text, "D", out var id) && id != Guid.Empty ? id : throw Invalid();
    }

    private static bool IsProjectFile(string path) =>
        !path.Equals(SessionPath, StringComparison.OrdinalIgnoreCase) &&
        !path.Equals("mod.json", StringComparison.OrdinalIgnoreCase) &&
        !path.StartsWith("safehouse/", StringComparison.OrdinalIgnoreCase) &&
        !path.StartsWith("reference/", StringComparison.OrdinalIgnoreCase) &&
        !path.StartsWith("Sly3-Release/", StringComparison.OrdinalIgnoreCase);

    private static void Fields(JsonElement item, params ReadOnlySpan<string> names)
    {
        if (item.ValueKind != JsonValueKind.Object || item.EnumerateObject().Count() != names.Length) throw Invalid();
        foreach (var name in names)
            if (!item.TryGetProperty(name, out _)) throw Invalid();
    }

    private static string HashField(JsonElement field) =>
        field.GetString() is { Length: 64 } hash && hash.All(char.IsAsciiHexDigit) ? hash.ToUpperInvariant() : throw Invalid();

    internal static ProjectSession Read(ProjectArchive project)
    {
        var guestId = ManifestId(project);
        if (project.Entries.Keys.Any(path => path != SessionPath && path.Equals(SessionPath, StringComparison.OrdinalIgnoreCase)))
            throw Invalid();
        if (!project.Entries.TryGetValue(SessionPath, out var bytes))
            return new(guestId ?? Guid.NewGuid(), "overview");
        // Even 8192 fully escaped project paths of 512 characters fit this budget.
        if (bytes.Length > 32 * 1024 * 1024) throw Invalid();
        try
        {
            var data = bytes.AsMemory();
            if (data.Span.StartsWith(Encoding.UTF8.Preamble)) data = data[Encoding.UTF8.Preamble.Length..];
            using var document = JsonDocument.Parse(data, new JsonDocumentOptions { MaxDepth = 4 });
            var root = document.RootElement;
            int version = root.GetProperty("version").GetInt32();
            if (version is not (1 or Version))
                throw new InvalidDataException($"Niet-ondersteunde projectversie {version} in editor/session.json.");
            string workspace = CheckWorkspace(root.GetProperty("workspace").GetString());
            if (version == 1)
            {
                Fields(root, "version", "workspace");
                return new(guestId ?? Guid.NewGuid(), workspace);
            }

            Fields(root, "version", "workspace", "projectId", "revision", "manifestSha256", "activeDocument", "files");
            Guid id = root.GetProperty("projectId").GetGuid();
            long revision = root.GetProperty("revision").GetInt64();
            var entries = root.GetProperty("files");
            if (id == Guid.Empty || (guestId.HasValue && id != guestId) || revision is < 1 or long.MaxValue ||
                entries.GetArrayLength() > ProjectArchive.MaxEntryCount - 2) throw Invalid();
            string? active = root.GetProperty("activeDocument").GetString();
            var session = new ProjectSession(id, workspace, revision, HashField(root.GetProperty("manifestSha256")),
                active != null && project.Entries.ContainsKey(active) ? active : null);
            var ids = new HashSet<Guid> { Guid.Empty, id };
            foreach (var entry in entries.EnumerateArray())
            {
                Fields(entry, "path", "id", "revision", "sha256");
                var path = entry.GetProperty("path").GetString() ?? throw Invalid();
                ProjectArchive.ValidatePath(path);
                var file = new FileState(path, entry.GetProperty("id").GetGuid(), entry.GetProperty("revision").GetInt64(),
                    HashField(entry.GetProperty("sha256")));
                if (!IsProjectFile(path) || file.Revision < 1 || file.Revision > revision ||
                    !ids.Add(file.Id) || !session.files.TryAdd(path.Normalize(), file)) throw Invalid();
            }
            // External C++ edits may have removed files since the last snapshot.
            if (active != null && (!session.files.TryGetValue(active.Normalize(), out var prior) || prior.Path != active))
                throw Invalid();
            return session;
        }
        catch (Exception ex) when (ex is JsonException or InvalidOperationException or FormatException or KeyNotFoundException or ArgumentException)
        {
            throw Invalid(ex);
        }
    }

    // A new file gets the same UUID in concurrent autosave and manual snapshots of the same revision.
    private Guid NewFileId(string path)
    {
        var hash = SHA256.HashData(Encoding.UTF8.GetBytes(FormattableString.Invariant($"{ProjectId:D}/{revision}/{path}")));
        hash[6] = (byte)((hash[6] & 15) | 0x80);
        hash[8] = (byte)((hash[8] & 63) | 0x80);
        return new Guid(hash.AsSpan(0, 16), bigEndian: true);
    }

    internal void Write(ProjectArchive project, string workspace, string? activeDocument)
    {
        CheckWorkspace(workspace);
        if (ManifestId(project) is Guid id && id != ProjectId) throw Invalid();
        string manifestSha256 = Convert.ToHexString(SHA256.HashData(JsonSerializer.SerializeToUtf8Bytes(project.Manifest)));
        var current = new Dictionary<string, (string Path, string Hash)>(StringComparer.OrdinalIgnoreCase);
        foreach (var (path, bytes) in project.Entries.OrderBy(pair => pair.Key, StringComparer.Ordinal))
        {
            if (!IsProjectFile(path)) continue;
            ProjectArchive.ValidatePath(path);
            if (!current.TryAdd(path.Normalize(), (path, Convert.ToHexString(SHA256.HashData(bytes))))) throw Invalid();
        }
        if (current.Count > ProjectArchive.MaxEntryCount - 2) throw Invalid();

        // Exact paths win. Only infer a move if there is exactly one unmatched path on each side.
        var removed = files.Where(p => !current.ContainsKey(p.Key)).ToLookup(p => p.Value.Sha256, p => p.Value);
        var added = current.Where(p => !files.ContainsKey(p.Key)).ToLookup(p => p.Value.Hash);
        bool changed = manifestSha256 != manifestHash || removed.Count != 0 || added.Count != 0;
        var next = new List<FileState>(current.Count);
        foreach (var (key, (path, hash)) in current)
        {
            if (!files.TryGetValue(key, out var prior) && removed[hash].Count() == 1 && added[hash].Count() == 1)
                prior = removed[hash].Single();
            bool edited = prior?.Path != path || prior.Sha256 != hash;
            changed |= edited;
            next.Add(new FileState(path, prior?.Id ?? NewFileId(path), (prior?.Revision ?? 0) + (edited ? 1 : 0), hash));
        }
        if (changed && revision == long.MaxValue - 1) throw Invalid();
        if (activeDocument != null && !next.Any(file => file.Path == activeDocument)) activeDocument = null;
        project.Entries[SessionPath] = JsonSerializer.SerializeToUtf8Bytes(new
        {
            version = Version, projectId = ProjectId, workspace, activeDocument, manifestSha256,
            revision = revision + (changed ? 1 : 0), files = next
        }, JsonSerializerOptions.Web);
    }
}
