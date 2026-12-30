using System.IO;
using System.Text;
using System.Text.Json;

namespace SlySdk.Native;

// Only F5 can issue a link. The immutable package and user mod store are
// outside the loose staging area. A single rename publishes one full revision.
// Closing F5 removes this entire directory through SafeHousePlaytest.
internal sealed class ShaderPlaySession
{
    private readonly DirectoryInfo session;
    private readonly string mods, selection;
    private readonly CancellationToken lifetime;
    private byte[] prior;
    private readonly byte[] initial;
    private int revision;

    private readonly string manifest;
    private readonly string? packagedPipeline;
    private string? pendingPipeline;
    internal bool Pipeline => packagedPipeline != null;
    internal bool Confirmed => !Pipeline || pendingPipeline == null;
    internal bool IsClosed => lifetime.IsCancellationRequested;
    internal string Selected { get; private set; } = GuestShaders.Effect;

    internal ShaderPlaySession(DirectoryInfo session, string staged, ProjectArchive approved, CancellationToken lifetime)
    {
        this.session = session;
        this.lifetime = lifetime;
        if (!ShaderLiveSource.Allowed(approved)) throw new InvalidDataException("Expected the Studio starter.");
        manifest = approved.ReadText(GuestWorkspace.Manifest);
        if (approved.Entries.ContainsKey(GuestShaders.Pipeline))
            packagedPipeline = pendingPipeline = ShaderLiveSource.Hash(GuestShaders.Read(approved)["pipeline.json"]);
        mods = Path.Combine(session.FullName, "Profile", "Mods");
        if (!Path.GetFullPath(staged).Equals(mods, StringComparison.OrdinalIgnoreCase) ||
            session.Parent?.FullName.Equals(Path.TrimEndingDirectorySeparator(Path.GetFullPath(Path.GetTempPath())),
                StringComparison.OrdinalIgnoreCase) != true ||
            !session.Name.StartsWith("sly-sdk-playtest-", StringComparison.Ordinal))
            throw new InvalidOperationException("Expected an isolated F5 profile.");
        selection = Path.Combine(mods, ".slyforge", "shader-engine.json");
        prior = initial = ReadChoice();
        using var config = JsonDocument.Parse(initial);
        if (config.RootElement.GetProperty("selected").GetString() != Selected ||
            config.RootElement.GetProperty("watch").GetBoolean() ||
            config.RootElement.GetProperty("paths").GetInt32() != 0)
            throw new InvalidDataException("Expected the approved Studio Look.");
    }

    private static void Plain(string path)
    {
        if ((File.GetAttributes(path) & FileAttributes.ReparsePoint) != 0)
            throw new IOException("Unexpected link in F5 profile.");
    }

    private byte[] ReadChoice()
    {
        lifetime.ThrowIfCancellationRequested();
        Plain(session.FullName);
        Plain(Path.Combine(session.FullName, "Profile"));
        Plain(mods);
        Plain(Path.GetDirectoryName(selection)!);
        Plain(selection);
        using var file = File.OpenRead(selection);
        if (file.Length is < 1 or > 512) throw new InvalidDataException("Invalid F5 shader selection.");
        var bytes = new byte[(int)file.Length];
        file.ReadExactly(bytes);
        return bytes;
    }

    private void CheckChoice()
    {
        if (!ReadChoice().AsSpan().SequenceEqual(prior))
            throw new InvalidOperationException("Selection changed in game.");
    }

    internal bool Accepts(ProjectArchive p) => Pipeline == p.Entries.ContainsKey(GuestShaders.Pipeline) &&
        manifest == p.ReadText(GuestWorkspace.Manifest) && ShaderLiveSource.Allowed(p);

    // Older v2 hosts can still play the approved package. Do not send changes
    // until the host identifies the pipeline it actually bound.
    internal bool Confirm(string id, string hash)
    {
        if (IsClosed || pendingPipeline == null || Selected != id || pendingPipeline != hash) return false;
        pendingPipeline = null;
        return true;
    }

    internal void Apply(ProjectArchive verified)
    {
        CheckChoice();
        if (!Confirmed || !Accepts(verified)) throw new InvalidOperationException("The approved shader session changed.");
        _ = GuestShaders.SectionBytes(verified);
        var sources = GuestShaders.Read(verified);
        string? hash = Pipeline ? ShaderLiveSource.Hash(sources["pipeline.json"]) : null;
        if (revision >= 128) throw new InvalidOperationException("Restart F5 after 128 development previews.");
        string id = $"studio-live-{++revision}";
        string folder = Path.Combine(mods, "ShaderPacks");
        Directory.CreateDirectory(folder);
        Plain(folder);
        string target = Path.Combine(folder, id);
        if (Path.Exists(target)) throw new IOException("The preview slot is already occupied.");
        Directory.CreateDirectory(target);
        Plain(target);
        foreach (var (name, source) in sources)
        {
            lifetime.ThrowIfCancellationRequested();
            if (Path.GetFileName(name) != name || !GuestShaders.Source("src/" + name))
                throw new InvalidDataException("Invalid preview source.");
            using var file = new FileStream(Path.Combine(target, name), FileMode.CreateNew, FileAccess.Write, FileShare.None);
            file.Write(Encoding.UTF8.GetBytes(source));
        }
        GuestShaderImages.Stage(verified, target, lifetime);
        // The game reads the selection and swaps compiled programs only on
        // success. Never enable the player's continuous loose-file watcher.
        Select(id, JsonSerializer.SerializeToUtf8Bytes(new { selected = id, watch = false, paths = 0 }));
        pendingPipeline = hash;
    }

    internal void Restore()
    {
        Select(GuestShaders.Effect, initial);
        pendingPipeline = packagedPipeline;
    }

    private void Select(string id, byte[] bytes)
    {
        CheckChoice();
        var temp = selection + "." + Guid.NewGuid().ToString("N") + ".tmp";
        using (var file = new FileStream(temp, FileMode.CreateNew, FileAccess.Write, FileShare.None)) file.Write(bytes);
        try
        {
            CheckChoice();
            File.Move(temp, selection, overwrite: true);
            prior = bytes;
            Selected = id;
        }
        finally { if (File.Exists(temp)) File.Delete(temp); }
    }
}
