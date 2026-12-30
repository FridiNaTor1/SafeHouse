using System.Buffers.Binary;
using System.IO;
using Actor = SlySdk.Native.SafeHouseCharacterIndex.Actor;
using Game = SlySdk.Native.SafeHouseInstallations.Installation;

namespace SlySdk.Native;

internal sealed partial class LevelMotions
{
    // Keep in sync with s_aoidEurope in Sly3-Release/regionids.cpp. Accept
    // only reversible pairs. These are object IDs, not script option IDs.
    private static readonly (int First, int Delta)[] EuropeIds =
    [
        (51504,1), (51506,2), (51508,3), (64670,4), (64730,6), (140114,7),
        (140841,8), (157860,7), (163269,8), (165008,9)
    ];

    internal static int? EditionId(int value, string from, string to)
    {
        static int? ToEurope(int id)
        {
            if (id > int.MaxValue - 9) return null;
            for (int i = EuropeIds.Length-1; i >= 0; --i)
                if (id >= EuropeIds[i].First) return id + EuropeIds[i].Delta;
            return id;
        }
        static int? ToUsa(int id)
        {
            for (int i = EuropeIds.Length-1; i >= 0; --i)
            {
                var canonical = id - EuropeIds[i].Delta;
                if (canonical >= EuropeIds[i].First)
                    return i+1 == EuropeIds.Length || canonical < EuropeIds[i+1].First ? canonical : null;
            }
            return id < EuropeIds[0].First ? id : null;
        }
        if (from is not ("Europe" or "USA") || to is not ("Europe" or "USA")) return null;
        if (value < 0 || from == to) return value;
        if (from == "Europe")
            return ToUsa(value) is int usa && ToEurope(usa) == value ? usa : null;
        return ToEurope(value) is int pal && ToUsa(pal) == value ? pal : null;
    }

    private static Actor? UniqueActor(Game game, Actor actor, string original)
    {
        var worlds = game.Worlds.Where(w => w.Code == actor.World).Take(2).ToArray();
        if (worlds.Length != 1) return null;
        var rows = SafeHouseCharacterIndex.Read(game with { Worlds = worlds })
            .Where(a => a.Group == actor.Group && a.ClassId == actor.ClassId).Take(2).ToArray();
        if (rows.Length != 1 || rows[0].Oid != EditionId(actor.Oid, original, game.Region)) return null;
        var look = actor.OutfitId is int outfit ? EditionId(outfit, original, game.Region) : null;
        if (actor.OutfitId != null && (look == null || !rows[0].Outfits.Contains(look.Value))) return null;
        return rows[0] with { OutfitId = look };
    }

    private static bool SameActor(Actor? a, Actor b) => a != null &&
        a.Identity == b.Identity && a.ClassId == b.ClassId && a.Group == b.Group &&
        a.WorldRecord == b.WorldRecord && a.Part == b.Part;

    // A caller can use the returned regional actor as a package selector.
    // Check the bytes of both copies and their decoded skeletons at export time.
    // A missing or ambiguous match is distinct from a stale or unreadable source.
    internal async Task<Actor?> CompatibleActorAsync(Game other, Actor actor, int offset, CancellationToken token) =>
        (await CompatibleSetAsync(other, actor, [offset], token).ConfigureAwait(false))?.Owner;

    // Validate the partner index once for a set. No member may infer its regional
    // counterpart from another animation having the same rig or number.
    private sealed record Partner(Actor Owner, LevelMotionSource Source, Dictionary<int, LevelMotionSource.Clip> Clips);

    private async Task<Partner?> CompatibleSetAsync(Game other, Actor actor,
        IReadOnlyList<int> offsets, CancellationToken token)
    {
        token.ThrowIfCancellationRequested();
        if (!SameActor(actor, sourceActor) ||
            (sourceGame.Region, other.Region) is not (("Europe", "USA") or ("USA", "Europe")) ||
            StringComparer.OrdinalIgnoreCase.Equals(sourceGame.ManifestPath, other.ManifestPath) ||
            StringComparer.OrdinalIgnoreCase.Equals(sourceGame.DataDirectory, other.DataDirectory)) return null;
        if (offsets.Count == 0) return null;

        var target = await Task.Run(() =>
        {
            source.Verify();
            if (!SameActor(UniqueActor(sourceGame, actor, sourceGame.Region), sourceActor)) return null;
            token.ThrowIfCancellationRequested();
            return UniqueActor(other, actor, sourceGame.Region);
        }, token).ConfigureAwait(false);
        if (target == null) return null;
        token.ThrowIfCancellationRequested();
        var file = Path.GetFullPath(Path.Combine(other.DataDirectory, target.Part));
        if (!Path.GetRelativePath(other.DataDirectory, file).StartsWith("Worlds" + Path.DirectorySeparatorChar,
            StringComparison.OrdinalIgnoreCase) || !File.Exists(file) ||
            StringComparer.OrdinalIgnoreCase.Equals(input[0], file)) return null;
        var partner = await ReadIndex(other, target, motionCacheRoot, token).ConfigureAwait(false);
        var data = partner.Data;
        if (!parents.SequenceEqual(data.Parents) || originalRest.Length != data.Rest.Length ||
            !originalRest.Zip(data.Rest).All(p => p.Second != null && p.First.SequenceEqual(p.Second))) return null;
        var localClips = source.VerifyIndex(sourceRecords).ToDictionary(c => c.Offset);
        var otherAmbiguous = data.AmbiguousIds();
        var paired = new Dictionary<int, LevelMotionSource.Clip>();
        foreach (var offset in offsets)
        {
            token.ThrowIfCancellationRequested();
            var clip = Array.Find(sourceRecords, c => c.Offset == offset);
            if (clip == null || clip.Id <= 0 || EditionId(clip.Id, sourceGame.Region, other.Region) is not int id)
                return null;
            var local = localClips[offset];
            bool repeated = ambiguousIds.Contains(clip.Id);
            if (repeated != otherAmbiguous.Contains(id)) return null;
            var matches = data.Clips.Where(c => c.Id == id && (!repeated ||
                partner.Verified.Any(r => r.Offset == c.Offset && r.BodyOffset == local.BodyOffset))).Take(2).ToArray();
            if (matches.Length != 1 || matches[0].Ticks != clip.Ticks || matches[0].Rate != clip.Rate ||
                matches[0].Pose != clip.Pose) return null;
            var remote = partner.Verified.Single(c => c.Offset == matches[0].Offset);
            if ((repeated || remote.RecordHash != local.RecordHash) &&
                !SameRecord(source, local, clip, sourceGame.Region, partner.Source, remote, matches[0], other.Region))
                return null;
            if (!paired.TryAdd(offset, remote)) return null;
        }
        partner.Source.Verify();
        return new(target, partner.Source, paired);
    }

    private static bool SameRecord(LevelMotionSource left, LevelMotionSource.Clip local, Motion a, string origin,
        LevelMotionSource right, LevelMotionSource.Clip remote, Motion b, string destination)
    {
        if (a.Graph is not int ga || b.Graph is not int gb || EditionId(ga, origin, destination) != gb ||
            a.References == null || b.References == null || !a.References.SequenceEqual(b.References) ||
            local.Body - local.Offset != remote.Body - remote.Offset ||
            local.End - local.Body != remote.End - remote.Body) return false;
        var first = left.CheckedRecord(local);
        var second = right.CheckedRecord(remote);
        // Compare only parsed reference fields through the regional ID map.
        // Times, interpolation, flags, scripts and every other byte must
        // match exactly. Neither source buffer is ever modified.
        int body = local.Body - local.Offset, previousEnd = 0;
        if (!MatchField(body - 10)) return false;
        foreach (var field in a.References)
            if (field < 0 || field > first.Length - body - 4 || !MatchField(body + field)) return false;
        return first.AsSpan(previousEnd).SequenceEqual(second.AsSpan(previousEnd));

        bool MatchField(int at)
        {
            if (at < previousEnd || at > first.Length - 4 ||
                !first.AsSpan(previousEnd, at-previousEnd).SequenceEqual(second.AsSpan(previousEnd, at-previousEnd)))
                return false;
            var from = BinaryPrimitives.ReadInt32LittleEndian(first.AsSpan(at));
            var to = BinaryPrimitives.ReadInt32LittleEndian(second.AsSpan(at));
            previousEnd = at + 4;
            return EditionId(from, origin, destination) == to;
        }
    }
}
