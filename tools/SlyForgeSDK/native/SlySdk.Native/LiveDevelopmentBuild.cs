using System.IO;
using System.IO.Compression;

namespace SlySdk.Native;

// Neither a watcher nor a rejected build may change an editor buffer, the published
// package in dist/, the library or an earlier approved Test World.
internal sealed record LiveDevelopmentBuild(DirectoryInfo Work, GuestWorkspace Source, string Revision,
    GuestBuild.Result Full, GuestLibrary.Info Info, GuestBuild.Result? Code, GuestLibrary.Info? CodeInfo,
    string[] Deferred, string[] Files) : IDisposable
{
    internal sealed record Target(string Library, GuestLibrary.Info Initial, string Region, bool ReloadAssets = false,
        IReadOnlyDictionary<string,byte[]>? ActiveAssets = null);

    internal IReadOnlyDictionary<string,byte[]>? Baseline { get; init; }
    internal IReadOnlyDictionary<string,byte[]>? Replacement { get; init; }

    internal static LiveDevelopmentBuild ReviewPublished(GuestWorkspace source, GuestBuild.Result build, Target target)
    {
        var work = Directory.CreateTempSubdirectory("slyforge-live-");
        try { return GuestLibrary.PrepareLiveCode(source, source.Revision(), work, build, target); }
        catch { Remove(work); throw; }
    }

    internal static async Task<LiveDevelopmentBuild> Compile(ProjectDisk disk, Target? target, CancellationToken token)
    {
        if (disk.Guest is not { HasInterruptedSave: false } source)
            throw new InvalidDataException("Open a saved C/C++ project and resolve any interrupted save first.");
        token.ThrowIfCancellationRequested();
        var work = Directory.CreateTempSubdirectory("slyforge-live-");
        try
        {
            var copy = GuestWorkspace.CreateRecovered(disk.Archive, Path.Combine(work.FullName, "copy", "live.slyn"));
            var snapshot = ProjectDisk.Open(copy);
            var build = await GuestBuild.Build(snapshot.Guest!, snapshot.Archive, token, _ => { }).ConfigureAwait(false);
            token.ThrowIfCancellationRequested();
            var result = GuestLibrary.PrepareLiveCode(source, disk.Revision, work, build, target);
            source.CheckDisk();
            token.ThrowIfCancellationRequested();
            return result;
        }
        catch { Remove(work); throw; }
    }

    private static void Remove(DirectoryInfo work)
    {
        if (work.Parent?.FullName != Path.TrimEndingDirectorySeparator(Path.GetFullPath(Path.GetTempPath())) ||
            !work.Name.StartsWith("slyforge-live-", StringComparison.Ordinal)) return;
        try { work.Delete(recursive: true); }
        catch (Exception issue) when (issue is IOException or UnauthorizedAccessException) { }
    }

    public void Dispose() => Remove(Work);
}

internal static partial class GuestLibrary
{
    // Match the native contract: exact mod.json, non-WASM files and HUD ownership.
    // For a mixed edit we can review a separate code-only package retaining the
    // approved assets. The full candidate remains untouched for a fresh test.
    internal static LiveDevelopmentBuild PrepareLiveCode(GuestWorkspace source, string revision,
        DirectoryInfo work, GuestBuild.Result build, LiveDevelopmentBuild.Target? target)
    {
        var image = Archive(build.Package, build.Sha256);
        var info = image.Details;
        var files = image.Files.Keys.Where(k => k.StartsWith("files/", StringComparison.Ordinal)).Order().ToArray();
        LiveDevelopmentBuild Result(GuestBuild.Result? code, Info? codeInfo, string[] held) =>
            new(work, source, revision, build, info, code, codeInfo, held, files) { Baseline = target?.ActiveAssets };
        if (target == null) return Result(null, null, []);
        GuestReload.ValidateCandidate(info, target.Region);
        var root = Root(target.Library);
        var original = Folder(Child(root, "Packages", target.Initial.Id), target.Initial.Id);
        Check(original.Details.Digest == target.Initial.Digest && Granted(root, original.Details),
            "The original test or its approval changed. Start a new test.");
        if (!image.Files["mod.json"].AsSpan().SequenceEqual(original.Files["mod.json"]) ||
            info.IndependentUi != original.Details.IndependentUi)
            return Result(null, null, []);
        // The temporary library is the immutable startup package. A previously
        // accepted asset update now takes precedence over that startup version.
        bool canReplace = target.ReloadAssets && build.UsesCommands &&
            GuestReload.AllowsPrivateAssets(original.Details) && GuestReload.AllowsPrivateAssets(info);
        if (target.ActiveAssets != null)
        {
            Check(canReplace && target.ActiveAssets.Keys.ToHashSet(StringComparer.Ordinal).SetEquals(info.Assets),
                "The approved private asset list changed. Restart the test.");
            foreach (var (key, bytes) in target.ActiveAssets) original.Files[key] = bytes;
        }
        var held = files.Where(k => !image.Files[k].AsSpan().SequenceEqual(original.Files[k])).ToArray();
        if (held.Length == 0) return Result(build, info, []);

        using var buffer = new MemoryStream();
        using (var zip = new ZipArchive(buffer, ZipArchiveMode.Create, leaveOpen: true))
        {
            foreach (var (name, bytes) in original.Files)
            {
                var entry = zip.CreateEntry(name, CompressionLevel.NoCompression);
                entry.LastWriteTime = new DateTimeOffset(1980, 1, 1, 0, 0, 0, TimeSpan.Zero);
                using var output = entry.Open();
                output.Write(name == GuestBuild.Module ? image.Files[name] : bytes);
            }
        }
        var content = buffer.ToArray();
        var path = Path.Combine(work.FullName, $"code-{Guid.NewGuid():N}.sly3mod");
        GuestWorkspace.Write(path, content, false);
        var code = build with { Package = path, Sha256 = GuestWorkspace.Hash(content) };
        var inspected = InspectBuild(code);
        GuestReload.ValidateCandidate(inspected, target.Region);
        var result = Result(code, inspected, held);
        if (!canReplace || held.Any(k => !AssetName(k) || !info.Assets.Contains(k))) return result;
        // Cache only private, declared, validated bytes from the exact reviewed
        // package. Do not retain source paths or files from a later disk revision.
        return result with { Replacement = info.Assets.ToDictionary(k => k, k => image.Files[k], StringComparer.Ordinal) };
    }
}
