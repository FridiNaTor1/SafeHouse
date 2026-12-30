using System.Diagnostics;
using System.Globalization;
using System.IO;
using System.Numerics;
using System.Security.Cryptography;
using System.Text;
using System.Text.Json;
using System.Text.Json.Nodes;
using Actor = SlySdk.Native.SafeHouseCharacterIndex.Actor;
using Game = SlySdk.Native.SafeHouseInstallations.Installation;
using Channel = SlySdk.Native.GltfAnimation.ChannelPath;

namespace SlySdk.Native;

// Reads only the user's selected actor. The list stores record offsets. Decode a single
// motion on demand and keep the original model and its other authored tracks intact.
internal sealed partial class LevelMotions
{
    internal sealed record Motion(int Id, int Offset, int Ticks, float Rate, int? Graph = null, int[]? References = null,
        bool Pose = false);
    internal sealed record Notice(uint Id, int Offset, int Reason);
    private sealed record Index(int[] Parents, float[][] Rest, Motion[] Clips, int Skipped = 0, Notice[]? Notices = null)
    {
        internal HashSet<int> AmbiguousIds() => Clips.Select(c => c.Id)
            .Concat((Notices ?? []).Select(n => unchecked((int)n.Id)))
            .GroupBy(id => id).Where(g => g.Count() > 1).Select(g => g.Key).ToHashSet();
    }
    private sealed record Samples(int Id, int Ticks, float Rate, float[][][] Frames, bool Pose = false);
    private static readonly JsonSerializerOptions Json = new() { PropertyNameCaseInsensitive = true };
    private static string Reader => Path.Combine(AppContext.BaseDirectory, "SlyMotionReader.exe");
    private static string LegacyBinder => Path.Combine(AppContext.BaseDirectory, "GuestRuntime", "SlySkinReader.exe");
    internal static bool Available => File.Exists(Reader);
    private readonly string[] input;
    private readonly LevelMotionSource source;
    private readonly Motion[] records;
    private readonly Motion[] sourceRecords;
    private readonly HashSet<int> ambiguousIds;
    private readonly int[] parents;
    private readonly Game sourceGame;
    private readonly string motionCacheRoot;
    private readonly Actor sourceActor;
    private readonly float[][] originalRest;
    private readonly int first;
    private readonly Matrix4x4[] rest;
    private readonly long modified;
    internal readonly GltfRig.Rig Rig;
    internal readonly int Embedded;
    internal readonly byte[] Model;
    internal readonly bool Bound;
    internal readonly int ReaderAvailable, ReaderSkipped, AlreadyEmbedded, IdenticalPayloads;

    private LevelMotions(string[] input, long modified, byte[] model, GltfRig.Rig rig, Motion[] records,
        Matrix4x4[] rest, int first, bool bound, string label, LevelMotionSource source, Index index,
        LevelMotionSource.Clip[] verified, Game game, Actor actor, string cacheRoot)
    {
        this.input = input;
        this.source = source;
        // A draft can still be saved if the source drive was removed during editing.
        // Reopening and exporting both re-verify the actual installation independently.
        ProjectRecords = verified.ToDictionary(clip => clip.Offset);
        sourceRecords = index.Clips;
        ambiguousIds = index.AmbiguousIds();
        parents = index.Parents;
        sourceGame = game;
        motionCacheRoot = cacheRoot;
        sourceActor = actor;
        originalRest = index.Rest;
        ReaderAvailable = verified.Length;
        ReaderSkipped = index.Skipped;
        AlreadyEmbedded = verified.Length - records.Length;
        IdenticalPayloads = verified.Length - verified.Select(c => c.PayloadHash).Distinct(StringComparer.Ordinal).Count();
        this.modified = modified;
        this.records = records;
        this.first = first;
        this.rest = rest;
        Model = model;
        Bound = bound;
        Embedded = rig.Clips.Length;
        var names = records.Select(m => FormattableString.Invariant($"{label} · ASEG {m.Id} · {m.Ticks / (60 * m.Rate):0.00} s")
            + (m.Pose ? " · Pose" : "")
            + (ambiguousIds.Contains(m.Id) ? FormattableString.Invariant($" · {actor.World} @{m.Offset}") : ""));
        Rig = rig with {
            Clips = [..rig.Clips, ..names],
            ClipCategories = [..rig.ClipCategories ?? new string?[Embedded], ..records.Select(_ => "level")],
            Skins = bound ? rig.Skins : 0
        };
    }

    private static async Task<byte[]> Run(string file, string[] args, int seconds, CancellationToken token)
    {
        using var limit = CancellationTokenSource.CreateLinkedTokenSource(token);
        limit.CancelAfter(TimeSpan.FromSeconds(seconds));
        var start = new ProcessStartInfo(file) {
            WorkingDirectory = Path.GetDirectoryName(file)!, UseShellExecute = false, CreateNoWindow = true,
            RedirectStandardOutput = true, RedirectStandardError = true
        };
        foreach (var arg in args) start.ArgumentList.Add(arg);
        token.ThrowIfCancellationRequested();
        using var p = Process.Start(start) ?? throw new IOException("Motion reader could not start.");
        using var registration = limit.Token.Register(() => {
            try { if (!p.HasExited) p.Kill(); }
            catch (Exception ex) when (ex is InvalidOperationException or System.ComponentModel.Win32Exception) { }
        });
        try
        {
            var error = p.StandardError.ReadToEndAsync(limit.Token);
            using var output = new MemoryStream();
            var chunk = new byte[65536];
            int count;
            while ((count = await p.StandardOutput.BaseStream.ReadAsync(chunk, limit.Token)) != 0)
            {
                if (output.Length + count > 32L * 1024 * 1024)
                {
                    limit.Cancel();
                    throw new InvalidDataException("Animation record is too large.");
                }
                output.Write(chunk, 0, count);
            }
            await p.WaitForExitAsync(limit.Token);
            var message = await error;
            if (p.ExitCode != 0)
                throw new InvalidDataException(string.IsNullOrWhiteSpace(message) ? "No compatible actor data." : message.Trim());
            return output.ToArray();
        }
        catch (OperationCanceledException) when (!token.IsCancellationRequested)
        {
            throw new IOException("Motion preview timed out.");
        }
    }

    // Cache the small source index and vertex bindings, never full animation sequences.
    // Atomic writes and a checksum make an interrupted write equivalent to a cache miss.
    private static async Task<byte[]> Cached(string file, Func<Task<byte[]>> read, CancellationToken token)
    {
        try
        {
            if (File.Exists(file) && new FileInfo(file).Length is > 32 and <= 8388608)
            {
                var old = await File.ReadAllBytesAsync(file, token);
                if (old.Length > 32 && SHA256.HashData(old.AsSpan(32)).AsSpan().SequenceEqual(old.AsSpan(0, 32)))
                    return old[32..];
            }
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException) { }
        var result = await read();
        token.ThrowIfCancellationRequested();
        if (result.Length is > 0 and < 8388576)
        {
            try
            {
                Directory.CreateDirectory(Path.GetDirectoryName(file)!);
                var temp = file + "." + Guid.NewGuid().ToString("N") + ".tmp";
                try
                {
                    await File.WriteAllBytesAsync(temp, [..SHA256.HashData(result), ..result], token);
                    File.Move(temp, file, true);
                }
                finally { File.Delete(temp); }
            }
            catch (Exception ex) when (ex is IOException or UnauthorizedAccessException) { }
        }
        return result;
    }

    private static string FileKey(string file)
    {
        var info = new FileInfo(file);
        return info.Exists ? $"{info.FullName}|{info.Length}|{info.LastWriteTimeUtc.Ticks}" : file;
    }

    private sealed record CheckedIndex(string File, long Stamp, string[] Arguments, string Key,
        Index Data, LevelMotionSource Source, LevelMotionSource.Clip[] Verified);

    private static string CacheId(string cacheRoot, string key) => Path.Combine(cacheRoot, "Character Previews", "Motions",
        Convert.ToHexString(SHA256.HashData(Encoding.UTF8.GetBytes(key))) + ".bin");

    // Both the all-level browser and the editor resolve the same verified source.
    // Listing a clip never extracts its mesh or asks the game to bind a skin.
    private static async Task<CheckedIndex> ReadIndex(Game game, Actor actor, string cacheRoot, CancellationToken token)
    {
        static string Num(int i) => i.ToString(CultureInfo.InvariantCulture);
        var file = Path.GetFullPath(Path.Combine(game.DataDirectory, actor.Part));
        if (!Path.GetRelativePath(game.DataDirectory, file).StartsWith("Worlds" + Path.DirectorySeparatorChar,
            StringComparison.OrdinalIgnoreCase) || !File.Exists(file)) throw new IOException("Level data unavailable.");
        string[] input = [file, Num(actor.Oid), Num(actor.ClassId)];
        token.ThrowIfCancellationRequested();
        var source = LevelMotionSource.Capture(file, actor.Oid, actor.ClassId);
        var stamp = File.GetLastWriteTimeUtc(file).Ticks;
        var actorKey = $"v2|{game.ManifestPath}|{actor.Identity}|{actor.ClassId}|{FileKey(file)}|{source.Fingerprint}";
        var index = await Cached(CacheId(cacheRoot, actorKey + "|" + FileKey(Reader)), () => Run(Reader, input, 25, token), token);
        var data = JsonSerializer.Deserialize<Index>(index, Json)
            ?? throw new InvalidDataException("No actor index.");
        if (data.Parents == null || data.Rest == null || data.Clips == null || data.Parents.Length != data.Rest.Length
            || data.Rest.Length is < 1 or > 512 || data.Skipped < 0 || data.Skipped > 4096 - data.Clips.Length
            || data.Parents.Where((p, i) => p < -1 || p >= i).Any()) throw new InvalidDataException("Invalid actor rig.");
        if (data.Rest.Any(row => row == null || row.Length != 12 || row.Any(v => !float.IsFinite(v))))
            throw new InvalidDataException("Invalid actor bind pose.");
        if (data.Clips.Any(c => c == null) ||
            data.Notices is { } notices && (notices.Length != data.Skipped ||
                notices.Any(n => n == null || n.Reason is < 1 or > 13)))
            throw new InvalidDataException("Invalid motion record index.");
        var verified = source.VerifyIndex(data.Clips, data.Notices);
        return new(file, stamp, input, actorKey, data, source, verified);
    }

    internal static async Task<(Motion[] Clips, int Skipped, int Slots, Notice[] Notices)> Catalog(Game game, Actor actor,
        string cacheRoot, CancellationToken token)
    {
        var read = await ReadIndex(game, actor, cacheRoot, token).ConfigureAwait(false);
        return (read.Data.Clips, read.Data.Skipped, read.Data.Parents.Length, read.Data.Notices ?? []);
    }

    internal int OrdinalForOffset(int offset)
    {
        int index = Array.FindIndex(records, c => c.Offset == offset);
        if (index >= 0) return Embedded + index;
        var row = Array.Find(sourceRecords, c => c.Offset == offset);
        if (row == null) return -1;
        int found = -1;
        for (int i = 0; i < Embedded; ++i)
        {
            if (EmbeddedId(Rig.Clips[i]) != row.Id) continue;
            if (found >= 0) return -1;
            found = i;
        }
        return found;
    }

    private static int? EmbeddedId(string name)
    {
        var at = name.LastIndexOf("_ASEG", StringComparison.Ordinal);
        return at >= 0 && int.TryParse(name.AsSpan(at + 5), NumberStyles.None, CultureInfo.InvariantCulture, out var id)
            ? id : null;
    }

    internal static async Task<LevelMotions?> Open(Game game, Actor actor, byte[] model, GltfRig.Rig? rig, string label,
        string cacheRoot, CancellationToken token)
    {
        static string Num(int i) => i.ToString(CultureInfo.InvariantCulture);
        var (file, stamp, input, actorKey, data, source, verified) = await ReadIndex(game, actor, cacheRoot, token);
        var embedded = new HashSet<int>();
        // A duplicate GLB name cannot select a native record. Leave its native
        // entry in the list so the caller can still decode it by exact offset.
        foreach (var ids in (rig?.Clips ?? []).Select(EmbeddedId).OfType<int>().GroupBy(id => id))
            if (ids.Count() == 1) embedded.Add(ids.Key);
        embedded.ExceptWith(data.AmbiguousIds());
        // A pre-existing GLB preview can collapse a held pose to a single key.
        // Keep the native interval addressable even when the name already exists.
        embedded.ExceptWith(data.Clips.Where(c => c.Pose).Select(c => c.Id));
        // Keep the first moving preview stable. A held pose remains independently
        // selectable by its exact source offset, including in an actor with only holds.
        var records = LevelMotionSource.Select(data.Clips, embedded).OrderBy(c => c.Pose).ToArray();
        if (records.Length == 0 && rig?.Clips.Length is not > 0) return null;
        var rest = data.Rest.Select(Matrix).ToArray();
        token.ThrowIfCancellationRequested();
        int first = 0;
        bool bound = rig != null;
        if (rig == null)
        {
            byte[]? sfb = null;
            // A standalone reader is present in older Studio distributions. New kits use
            // the bundled game to get exactly the same mesh and outfit as the level.
            bool legacy = File.Exists(LegacyBinder);
            var binder = legacy ? LegacyBinder : SafeHouseInstallations.GuestRuntimePath;
            if (File.Exists(binder))
            {
                var path = Path.Combine(Path.GetTempPath(), $"sly-{Guid.NewGuid():N}.sfb");
                try
                {
                    string[] request = [game.DataDirectory, Num(actor.WorldRecord), Num(actor.GroupIndex), Num(actor.Oid), Num(actor.ClassId), path];
                    if (actor.OutfitId is int outfit) request = [..request, Num(outfit)];
                    var key = actorKey + "|" + FileKey(binder) + "|" + FileKey(Path.Combine(Path.GetDirectoryName(file)!, "Graphics.bin"))
                        + "|" + Convert.ToHexString(SHA256.HashData(model));
                    sfb = await Cached(CacheId(cacheRoot, key), async () =>
                    {
                        if (!legacy)
                        {
                            await Task.Run(() => SafeHousePlaytest.RequireBundledRuntime(binder, "GuestRuntime"), token);
                            request = ["--editor-skin-read", ..request];
                        }
                        await Run(binder, request, 45, token);
                        if (new FileInfo(path).Length > 3_000_000) throw new InvalidDataException("Oversized skin metadata.");
                        return await File.ReadAllBytesAsync(path, token);
                    }, token);
                }
                catch (Exception ex) when (ex is IOException or InvalidDataException or System.ComponentModel.Win32Exception
                    or CryptographicException or UnauthorizedAccessException)
                {
                    Debug.WriteLine(ex.Message);
                }
                finally { File.Delete(path); }
            }
            token.ThrowIfCancellationRequested();
            model = LevelSkin.Attach(model, sfb, actor.Oid, actor.ClassId, data.Parents, rest, out first, out bound);
            rig = GltfRig.Read(new MemoryStream(model, false)) ?? throw new InvalidDataException("Rig is missing.");
        }
        else
        {
            var nodes = GltfMaterialEdit.ReadDocument(model, out _)["nodes"]!.AsArray();
            if (nodes.Count < rest.Length) throw new InvalidDataException("Mismatched joint count.");
            var parents = Enumerable.Repeat(-1, rest.Length).ToArray();
            for (int i = 0; i < rest.Length; ++i)
            {
                var node = nodes[i]!;
                if (node["name"]?.GetValue<string>()?.EndsWith("_XF_" + Num(i), StringComparison.Ordinal) != true)
                    throw new InvalidDataException("Mismatched actor joint.");
                if (node["children"] is JsonArray children)
                    foreach (var child in children)
                        if (child!.GetValue<int>() is int c && (uint)c < parents.Length) parents[c] = i;
                var m = GltfModels.NodeTransform(node.Deserialize<JsonElement>());
                if (!LevelMotionSource.MatchesBindPose(m, rest[i]))
                    throw new InvalidDataException($"Mismatched bind pose at node {i}.");
            }
            if (!parents.SequenceEqual(data.Parents)) throw new InvalidDataException("Mismatched joint hierarchy.");
        }
        return new LevelMotions(input, stamp, model, rig, records, rest, first, bound, label, source, data, verified,
            game, actor, cacheRoot);
    }

    // Game centimetres (Z up) to glTF metres (Y up), including the change of basis for rotations.
    private static Matrix4x4 Matrix(float[] a)
    {
        if (a.Length != 12 || a.Any(f => !float.IsFinite(f))) throw new InvalidDataException("Invalid motion transform.");
        return new(a[0], a[2], -a[1], 0, a[6], a[8], -a[7], 0, -a[3], -a[5], a[4], 0,
            a[9] * .01f, a[11] * .01f, -a[10] * .01f, 1);
    }

    private readonly record struct Pose(Vector4 Translation, Vector4 Rotation, Vector4 Scale)
    {
        internal static Pose From(Matrix4x4 m)
        {
            if (!Matrix4x4.Decompose(m, out var s, out var q, out var t))
                throw new InvalidDataException("Unsupported sheared transform in motion.");
            q = Quaternion.Normalize(q);
            return new(new(t, 0), new(q.X, q.Y, q.Z, q.W), new(s, 0));
        }
    }

    internal async Task<byte[]> Decode(int ordinal, CancellationToken token)
    {
        token.ThrowIfCancellationRequested();
        if (ordinal < Embedded || ordinal >= Rig.Clips.Length) throw new InvalidDataException("Unknown level motion.");
        if (File.GetLastWriteTimeUtc(input[0]).Ticks != modified)
            throw new InvalidDataException("The level changed. Reopen this character.");
        source.Verify();
        var row = records[ordinal - Embedded];
        var bytes = await Run(Reader, [..input, row.Offset.ToString(CultureInfo.InvariantCulture)], 20, token);
        source.Verify();
        var data = JsonSerializer.Deserialize<Samples>(bytes, Json) ?? throw new InvalidDataException("Missing actor frames.");
        if (data.Id != row.Id || data.Ticks != row.Ticks || data.Rate != row.Rate || data.Pose != row.Pose ||
            data.Frames.Length != data.Ticks + 1 || data.Frames.Any(frame => frame.Length != rest.Length))
            throw new InvalidDataException("Motion does not match the selected actor.");
        if (row.Pose && data.Frames.Skip(1).Any(frame =>
            frame.Where((node, slot) => !node.SequenceEqual(data.Frames[0][slot])).Any()))
            throw new InvalidDataException("A fixed source pose changed during evaluation.");
        var copy = GltfMaterialEdit.ReadDocument(Model, out var size);
        var clip = new JsonObject { ["name"] = Rig.Clips[ordinal], ["extras"] = new JsonObject { ["slyForgeCategory"] = "level" },
            ["channels"] = new JsonArray(), ["samplers"] = new JsonArray() };
        (copy["animations"] ??= new JsonArray()).AsArray().Add(clip);
        var times = Enumerable.Range(0, data.Frames.Length).Select(i => i / (60f * data.Rate)).ToArray();
        var t = new Vector4[times.Length];
        var r = new Vector4[times.Length];
        var s = new Vector4[times.Length];
        for (int j = 0; j < rest.Length; j++)
        {
            token.ThrowIfCancellationRequested();
            if (data.Frames.All(frame => Matrix(frame[j]) == rest[j])) continue;
            var bind = Pose.From(rest[j]);
            for (int k = 0; k < times.Length; ++k)
            {
                var pose = Pose.From(Matrix(data.Frames[k][j]));
                t[k] = pose.Translation;
                r[k] = Vector4.Dot(k == 0 ? bind.Rotation : r[k - 1], pose.Rotation) < 0 ? -pose.Rotation : pose.Rotation;
                s[k] = pose.Scale;
            }
            var node = first + j;
            var target = copy["nodes"]![node]!.AsObject();
            bool moved = t.Any(x => Vector4.DistanceSquared(x, bind.Translation) > 1e-12f);
            bool rotated = r.Any(x => Vector4.DistanceSquared(x, bind.Rotation) > 1e-12f);
            bool scaled = s.Any(x => Vector4.DistanceSquared(x, bind.Scale) > 1e-12f);
            if (!moved && !rotated && !scaled) continue;
            if (target.Remove("matrix"))
            {
                target["translation"] = new JsonArray(bind.Translation.X, bind.Translation.Y, bind.Translation.Z);
                target["rotation"] = new JsonArray(bind.Rotation.X, bind.Rotation.Y, bind.Rotation.Z, bind.Rotation.W);
                target["scale"] = new JsonArray(bind.Scale.X, bind.Scale.Y, bind.Scale.Z);
            }
            if (moved) RigWorkshopDocument.AddTrack(copy, clip, node, Channel.Translation, times, t);
            if (rotated) RigWorkshopDocument.AddTrack(copy, clip, node, Channel.Rotation, times, r);
            if (scaled) RigWorkshopDocument.AddTrack(copy, clip, node, Channel.Scale, times, s);
        }
        if (clip["channels"]!.AsArray().Count == 0) throw new InvalidDataException("Motion contains no body movement.");
        return GltfMaterialEdit.WriteDocument(Model, size, copy);
    }
}
