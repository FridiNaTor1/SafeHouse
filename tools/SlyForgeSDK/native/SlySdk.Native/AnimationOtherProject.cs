using System.IO;
using System.IO.Compression;
using System.Text.Json;
using System.Text.Json.Nodes;
using Game = SlySdk.Native.SafeHouseInstallations.Installation;

namespace SlySdk.Native;

internal static partial class AnimationOther
{
    private const string NativeRoot = "editor/native-worlds/";
    private const string Marker = "slyForgeLevelMotion";

    private static byte[] VerifiedPart(Game game, Part part)
    {
        var bytes = Read(game, part.File);
        if (Digest(bytes) != part.Hash) throw new InvalidDataException($"Source changed. Reopen the catalogue.  {part.File}");
        return bytes;
    }

    // Preserve relative event order and bounds. An event's payload and target
    // are intentionally opaque. Duplicate timestamps are legitimate.
    internal static bool ValidFrame(Entry entry, Lane lane, int i, float value)
        => value >= (i == 0 ? 0 : lane.Values[i - 1].Value)
            && value <= (i + 1 == lane.Values.Count ? entry.Frames : lane.Values[i + 1].Value);

    private static void CheckEvents(Entry e, Func<Field, float> value)
    {
        foreach (var lane in e.Lanes.Where(l => l.Values[0].Encoding == Storage.Frame))
        {
            float previous = 0;
            foreach (var f in lane.Values)
            {
                float frame = value(f);
                Require(frame >= previous && frame <= e.Frames);
                previous = frame;
            }
        }
    }

    private static ProjectArchive Project(Game game, Index index, string title)
    {
        using var installation = JsonDocument.Parse(File.ReadAllBytes(game.ManifestPath));
        int format = installation.RootElement.GetProperty("format_version").GetInt32();
        var project = ProjectArchive.Create(title, "Creator", "Level motion · " + game.Region);
        project.Manifest["regions"] = new JsonArray(game.Region);
        project.Manifest[Marker] = 1;
        var files = new Dictionary<string, byte[]>(StringComparer.Ordinal);
        long total = 0;
        foreach (var world in index.Entries.Where(e => e.Changed).GroupBy(e => e.Part.World.Record))
        {
            var source = world.First().Part;
            var folder = NativeRoot + game.Region + "/" + FormattableString.Invariant($"{world.Key:D3}/");
            var manifest = SafeHouseTexturePack.CreateManifest(project.Manifest);
            manifest["files_format"] = format;
            manifest["worlds"] = new JsonArray(new JsonObject
            {
                ["record"] = world.Key, ["path"] = source.Index, ["fnv64"] = source.WorldHash
            });
            files.Add(folder + "mod.json", JsonSerializer.SerializeToUtf8Bytes(manifest));
            foreach (var part in world.GroupBy(e => e.Part))
            {
                var bytes = VerifiedPart(game, part.Key);
                total += bytes.Length;
                Require(total <= ProjectArchive.MaxArchiveSize);
                foreach (var e in part)
                {
                    CheckEvents(e, f => f.Value);
                    foreach (var f in e.Fields.Where(f => f.Changed))
                    {
                        Require(f.Read(bytes) == f.Original);
                        f.Write(bytes);
                        Require(f.Read(bytes) == f.Value);
                    }
                }
                files.Add(folder + "files/" + part.Key.File, bytes);
            }
        }
        Require(files.Count > 0);
        project.ReplaceEntries(NativeRoot, files);
        // Verify all original world hashes, region and extraction format using
        // the Map Editor's existing checks before saving either output format.
        SafeHouseNativeWorldProject.Read(project, game);
        return project;
    }

    // Return a validated edit set. No source bytes or current edits are
    // replaced on failure. Reject unrelated changes instead of losing them.
    internal static Dictionary<Field, float> Reopen(Game game, Index index, string path)
    {
        var project = ProjectArchive.Load(path);
        Require(project.Manifest[Marker]?.GetValue<int>() == 1 && project.Regions.SequenceEqual([game.Region]));
        var snapshots = SafeHouseNativeWorldProject.Read(project, game);
        Require(snapshots.Length > 0 && project.Entries.Count == snapshots.Sum(s => s.Parts.Count + 1));
        var entries = index.Entries.ToLookup(e => e.Part.File, StringComparer.Ordinal);
        var edits = new Dictionary<Field, float>();
        foreach (var source in snapshots)
        foreach (var (file, changed) in source.Parts)
        {
            var group = entries[file].ToArray();
            Require(group.Length > 0 && group[0].Part.World == source.World);
            var expected = VerifiedPart(game, group[0].Part);
            Require(expected.Length == changed.Length);
            foreach (var entry in group)
            {
                foreach (var f in entry.Fields)
                {
                    float value = f.Read(changed);
                    if (value == f.Original) continue;
                    Require(f.TryValue(value, out float rounded) && rounded == value);
                    edits.Add(f, value);
                    changed.AsSpan(f.Offset, f.Size).CopyTo(expected.AsSpan(f.Offset));
                }
                CheckEvents(entry, f => edits.GetValueOrDefault(f, f.Original));
            }
            Require(expected.AsSpan().SequenceEqual(changed));
        }
        Require(edits.Count != 0);
        return edits;
    }

    internal static void VerifyDestination(Game game, string path, bool package)
    {
        Require(Path.GetExtension(path).Equals(package ? ".sly3mod" : ".slyn", StringComparison.OrdinalIgnoreCase));
        var rel = Path.GetRelativePath(game.DataDirectory, Path.GetFullPath(path));
        Require(Path.IsPathRooted(rel) || rel.StartsWith(".." + Path.DirectorySeparatorChar, StringComparison.Ordinal));
        Require(!Path.Exists(path));
    }

    internal static async Task Save(Game game, Index index, string path, bool package)
    {
        VerifyDestination(game, path, package);
        var name = Path.GetFileNameWithoutExtension(path);
        var project = Project(game, index, name.Length <= 120 ? name : name[..120]);
        if (!package)
        {
            project.SaveChecked(path, null);
            return;
        }
        var temp = path + $".{Guid.NewGuid():N}.building";
        try
        {
            await SafeHouseWorldMods.Build(game, [], project.Manifest, new Dictionary<string, byte[]>(), temp,
                nativeWorlds: SafeHouseNativeWorldProject.Read(project, game)).ConfigureAwait(false);
            File.Move(temp, path, false);
        }
        finally { File.Delete(temp); }
    }

    internal static async Task Smoke(Game game, string directory)
    {
        var index = Scan(game, true, CancellationToken.None);
        if (index.Issues.Count != 0) throw new InvalidDataException(string.Join("\n", index.Issues.Take(10)));
        Require(index.WorldsRead == game.Worlds.Count && index.Entries.Count > 0);
        var records = index.Entries;
        var lanes = (from entry in records from lane in entry.Lanes select (entry, lane)).ToArray();
        // One change per major representation, including an SM child, a
        // packed track and a second value in the same part.
        var tests = new[]
        {
            lanes.First(x => x.entry.Cid == 130 && x.entry.Parent == null && x.lane.Values[0].Encoding == Storage.Float),
            lanes.First(x => x.entry.Cid == 130 && x.entry.Parent != null && x.lane.Values[0].Encoding == Storage.Float),
            lanes.First(x => x.lane.Values[0].Encoding is Storage.Fixed16 or Storage.Fixed1024),
            lanes.First(x => x.entry.Cid == 9 && x.entry.Lanes.Count == 9),
            lanes.First(x => x.entry.Cid == 5),
            lanes.First(x => x.lane.Values[0].Encoding == Storage.Seconds),
            lanes.First(x => x.lane.Values[0].Encoding == Storage.Byte)
        };
        foreach (var (_, lane) in tests)
        {
            var f = lane.Values[0];
            float delta = f.Encoding == Storage.Byte ? 1 : .125f;
            Require((f.TryValue(f.Original + delta, out float value) || f.TryValue(f.Original - delta, out value))
                && value != f.Original && !f.TryValue(float.NaN, out _));
            f.Value = value;
        }
        var folder = Path.Combine(directory, "motion-other-" + Guid.NewGuid().ToString("N"));
        var project = Path.Combine(folder, "motion.slyn");
        var package = Path.Combine(folder, "motion.sly3mod");
        VerifyDestination(game, project, false);
        Directory.CreateDirectory(folder);
        await Save(game, index, project, false).ConfigureAwait(false);
        var fields = tests.Select(test => test.lane.Values[0]).ToDictionary(f => f, f => f.Value);
        foreach (var f in fields.Keys) f.Value = f.Original;
        var restore = Reopen(game, index, project);
        Require(restore.Count == fields.Count && fields.All(p => restore.TryGetValue(p.Key, out float v) && v == p.Value));
        foreach (var (f, value) in restore) f.Value = value;
        await Save(game, index, package, true).ConfigureAwait(false);
        using var archive = ZipFile.OpenRead(package);
        using var info = archive.GetEntry("mod.json")!.Open();
        using var manifest = JsonDocument.Parse(info);
        Require(manifest.RootElement.GetProperty("regions").EnumerateArray().Single().GetString() == game.Region);
        foreach (var group in tests.GroupBy(x => x.entry.Part))
        {
            var original = VerifiedPart(game, group.Key);
            foreach (var test in group) test.lane.Values[0].Write(original);
            using var stream = archive.GetEntry("files/" + group.Key.File)!.Open();
            using var buffer = new MemoryStream();
            stream.CopyTo(buffer);
            Require(original.AsSpan().SequenceEqual(buffer.ToArray()));
        }
        var report = $"motion-other ok {game.Region} worlds={index.WorldsRead} entries={records.Count} " +
            $"segments={records.Count(e => e.Cid == 130)} nested={records.Count(e => e.Parent.HasValue)} " +
            $"paths={records.Count(e => e.IsPath)} fades={records.Count(e => e.Cid == 138)} " +
            $"cameras={records.Count(e => e.Cid == 5)} edits={fields.Count}";
        Console.WriteLine(report);
        File.WriteAllText(Path.Combine(folder, "result.txt"), report);
    }
}
