using System.IO;
using System.Numerics;
using System.Security.Cryptography;
using System.Text.Json;
using System.Text.Json.Nodes;
using System.Text.Json.Serialization;
using Clip = SlySdk.Native.GltfAnimation.Clip;
using Lane = SlySdk.Native.GltfAnimation.ChannelPath;
using Channel = SlySdk.Native.GltfAnimation.Channel;

namespace SlySdk.Native;

// Editable studio state and a runtime overlay have different requirements. Preserve the exact
// authoring floats and deletes here. The mod exporter continues to receive verified local clips.
internal sealed record MotionProject(int Version, MotionProject.Binding Source, int ActiveOffset, int Joint,
    Lane Path, float Time, bool AutoKey, bool Snap, int Fps, MotionProject.Animation[] Clips)
{
    internal sealed record Binding(string Region, string World, int WorldRecord, string Group, int GroupIndex,
        int Oid, int ClassId, string Part, int? Outfit, string ActorHash, string ContainerHash, string ModelHash,
        int First, int Count);
    internal sealed record Animation(int Offset, int Aseg, string PayloadHash, string RecordHash,
        string RevisionHash, Track[] Tracks);
    internal sealed record Track(int Joint, Lane Path, bool Step, float[] Remove, Key[] Set);
    internal sealed record Key(float At, int? Sample, float[]? Value);

    internal const string Entry = "editor/animation.json";
    private const string Marker = "animationProject";
    private const int MaxBytes = 32 * 1024 * 1024;
    private static readonly JsonSerializerOptions Options = new()
    {
        PropertyNamingPolicy = JsonNamingPolicy.CamelCase, MaxDepth = 16,
        UnmappedMemberHandling = JsonUnmappedMemberHandling.Disallow,
        RespectRequiredConstructorParameters = true, RespectNullableAnnotations = true
    };
    internal static InvalidDataException Invalid() => new("Ongeldig animatieproject / Invalid animation project.");
    internal static string Hash(byte[] bytes) => Convert.ToHexString(SHA256.HashData(bytes));
    private static bool Digest(string s) => s is { Length:64 } && s.All(char.IsAsciiHexDigit);
    internal static bool Handles(ProjectArchive archive) => archive.Manifest.ContainsKey(Marker) ||
        archive.Entries.Keys.Contains(Entry, StringComparer.OrdinalIgnoreCase);

    internal static MotionProject Read(ProjectDisk disk)
    {
        var archive = disk.Archive;
        if (disk.Guest != null || disk.Session.ActiveDocument != Entry || archive.Entries.Count != 2 ||
            !System.IO.Path.GetExtension(disk.PathName).Equals(".slyn", StringComparison.OrdinalIgnoreCase) ||
            archive.Manifest[Marker] is not JsonValue version || !version.TryGetValue<int>(out var v) || v != 1 ||
            !archive.Entries.TryGetValue(Entry, out var bytes) || bytes.Length is 0 or > MaxBytes ||
            archive.Manifest["animationSha256"]?.GetValue<string>() != Hash(bytes))
            throw Invalid();
        var result = JsonSerializer.Deserialize<MotionProject>(bytes, Options) ?? throw Invalid();
        result.Validate();
        return result;
    }

    private void Validate()
    {
        if (Version != 1 || Source.Region is not ("Europe" or "USA") ||
            !Digest(Source.ActorHash) || !Digest(Source.ContainerHash) || !Digest(Source.ModelHash) ||
            Source.World.Length is 0 or > 100 || Source.Group.Length is 0 or > 1024 || Source.Part.Length is 0 or > 1024 ||
            Source.First < 0 || Source.Count is < 1 or > 65536 || Source.First > int.MaxValue - Source.Count ||
            !Enum.IsDefined(Path) || !float.IsFinite(Time) || Time < 0 || Joint < 0 ||
            Clips.Length is < 1 or > 4096) throw Invalid();
        var seen = new HashSet<int>();
        long total = 0;
        foreach (var clip in Clips)
        {
            if (clip == null || clip.Offset < 0 || !seen.Add(clip.Offset) || clip.Aseg <= 0 ||
                !Digest(clip.PayloadHash) || !Digest(clip.RecordHash) || !Digest(clip.RevisionHash)) throw Invalid();
            var channels = new HashSet<(int,Lane)>();
            foreach (var track in clip.Tracks)
            {
                if (track == null || (uint)track.Joint >= Source.Count || !Enum.IsDefined(track.Path) ||
                    !channels.Add((track.Joint,track.Path))) throw Invalid();
                total += 1L + track.Remove.Length + track.Set.Length;
                if (total > 500_000) throw Invalid();
                float last = -1;
                foreach (var t in track.Remove)
                {
                    if (!float.IsFinite(t) || t < 0 || t <= last) throw Invalid();
                    last = t;
                }
                last = -1;
                foreach (var item in track.Set)
                {
                    if (item == null || !float.IsFinite(item.At) || item.At < 0 || item.At <= last ||
                        (item.Sample == null) == (item.Value == null) || item.Sample < 0 ||
                        item.Value is { } v && (v.Length != 4 || !v.All(float.IsFinite) ||
                            track.Path != Lane.Rotation && v[3] != 0)) throw Invalid();
                    last = item.At;
                }
            }
        }
        if (!seen.Contains(ActiveOffset)) throw Invalid();
    }

    internal ProjectDisk Save(string file, ProjectDisk? previous, bool english)
    {
        ProjectDisk.CheckDestination(file);
        if (previous == null ? System.IO.Path.Exists(file) :
            !string.Equals(file, previous.PathName, StringComparison.OrdinalIgnoreCase) ||
            !ProjectDisk.Matches(file, previous.Revision, false))
            throw new IOException(english
                ? "That file already exists or changed on disk. Save a new copy with Ctrl+Shift+S."
                : "Dat bestand bestaat al of is gewijzigd op schijf. Bewaar een nieuwe kopie met Ctrl+Shift+S.");
        Validate();
        var bytes = JsonSerializer.SerializeToUtf8Bytes(this, Options);
        if (bytes.Length > MaxBytes) throw Invalid();
        var archive = previous?.Archive.Snapshot() ?? ProjectArchive.Create(
            System.IO.Path.GetFileNameWithoutExtension(file), Environment.UserName,
            $"{Source.Region} · {Source.World} · {Source.Group} · {Source.Oid}");
        archive.Manifest[Marker] = 1;
        archive.Manifest["category"] = "animation";
        archive.Manifest["animationSha256"] = Hash(bytes);
        archive.Manifest["regions"] = new JsonArray(Source.Region);
        archive.Entries[Entry] = bytes;
        (previous?.Session ?? ProjectSession.Read(archive)).Write(archive, "assets", Entry);
        var session = ProjectSession.Read(archive);
        var revision = archive.SaveChecked(file, previous?.Revision);
        return new ProjectDisk(file, archive, null, revision, session);
    }

    internal static string Revision(Clip clip)
    {
        using var buffer = new MemoryStream();
        using var writer = new BinaryWriter(buffer);
        // The source browser may prefix a local display label. Record offset, actor and
        // content hashes already bind the clip independently of the current UI language.
        writer.Write(clip.Channels.Length);
        foreach (var channel in clip.Channels)
        {
            writer.Write(channel.Node);
            writer.Write((int)channel.Path);
            writer.Write(channel.Step);
            writer.Write(channel.Times.Length);
            for (int i = 0; i < channel.Times.Length; i++)
            {
                writer.Write((float)channel.Times[i]);
                var v = channel.Stored[i];
                writer.Write(v.X); writer.Write(v.Y); writer.Write(v.Z); writer.Write(v.W);
            }
        }
        writer.Flush();
        return Convert.ToHexString(SHA256.HashData(buffer.GetBuffer().AsSpan(0, checked((int)buffer.Length))));
    }

    // Moved native samples refer to their source index. Store actual components only for new values.
    internal static Track[] Diff(Clip original, Clip edited, int first)
    {
        if (edited.Error != null || edited.Name != original.Name) throw Invalid();
        var remaining = original.Channels.ToDictionary(c => (c.Node,c.Path));
        var result = new List<Track>();
        foreach (var lane in edited.Channels)
        {
            remaining.Remove((lane.Node,lane.Path), out var old);
            if (old != null && old.Step != lane.Step) throw Invalid();
            if (old != null && old.Times.AsSpan().SequenceEqual(lane.Times) &&
                System.Runtime.InteropServices.MemoryMarshal.AsBytes(old.Stored.AsSpan()).SequenceEqual(
                System.Runtime.InteropServices.MemoryMarshal.AsBytes(lane.Stored.AsSpan()))) continue;
            var remove = old?.Times.Where(t => Array.BinarySearch(lane.Times,t) < 0).Select(t => (float)t).ToArray() ?? [];
            var set = new List<Key>();
            Dictionary<(int,int,int,int),int>? references = null;
            for (int i = 0; i < lane.Times.Length; ++i)
            {
                var t = (float)lane.Times[i];
                var v = lane.Stored[i];
                if (old != null)
                {
                    int prior = Array.BinarySearch(old.Times,(double)t);
                    if (prior >= 0 && Bits(old.Stored[prior]) == Bits(v)) continue;
                    if (references == null)
                    {
                        references = [];
                        for (int j = 0; j < old.Stored.Length; j++) references.TryAdd(Bits(old.Stored[j]), j);
                    }
                    if (references.TryGetValue(Bits(v), out var sample)) { set.Add(new(t,sample,null)); continue; }
                }
                set.Add(new(t,null,[v.X,v.Y,v.Z,v.W]));
            }
            result.Add(new(lane.Node-first,lane.Path,lane.Step,remove,set.ToArray()));
        }
        if (remaining.Count != 0) throw Invalid();
        return result.ToArray();

        static (int,int,int,int) Bits(Vector4 v) => (BitConverter.SingleToInt32Bits(v.X),
            BitConverter.SingleToInt32Bits(v.Y),BitConverter.SingleToInt32Bits(v.Z),BitConverter.SingleToInt32Bits(v.W));
    }

    internal static (float[] Times, Vector4[] Values) Rebuild(Channel? source, Track track)
    {
        var curve = new SortedDictionary<float,Vector4>();
        if (source != null)
        {
            if (source.Step != track.Step) throw Invalid();
            for (int i = 0; i < source.Times.Length; ++i) curve.Add((float)source.Times[i],source.Stored[i]);
        }
        foreach (var t in track.Remove) if (!curve.Remove(t)) throw Invalid();
        foreach (var key in track.Set)
        {
            if (key.Value is { Length: 4 } a) curve[key.At] = new(a[0],a[1],a[2],a[3]);
            else if (key.Sample is int sample && source != null && (uint)sample < source.Stored.Length)
                curve[key.At] = source.Stored[sample];
            else throw Invalid();
        }
        if (curve.Count == 0) throw Invalid();
        return (curve.Keys.ToArray(),curve.Values.ToArray());
    }
}

internal sealed partial class LevelMotions
{
    internal IReadOnlyDictionary<int, LevelMotionSource.Clip> ProjectRecords { get; }

    internal MotionProject.Binding ProjectIdentity() => new(sourceGame.Region,sourceActor.World,
        sourceActor.WorldRecord,sourceActor.Group,sourceActor.GroupIndex,sourceActor.Oid,sourceActor.ClassId,
        sourceActor.Part.Replace('\\','/'),sourceActor.OutfitId,source.ActorHash,source.Fingerprint,
        MotionProject.Hash(Model),first,parents.Length);

    internal Dictionary<int, LevelMotionSource.Clip> VerifyProjectSource() =>
        source.VerifyIndex(sourceRecords).ToDictionary(m => m.Offset);
    internal void CheckProjectSource() => source.Verify();
}
