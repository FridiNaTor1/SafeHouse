using System.Globalization;
using System.IO;
using System.Text.Json;
using Actor = SlySdk.Native.SafeHouseCharacterIndex.Actor;
using Game = SlySdk.Native.SafeHouseInstallations.Installation;

namespace SlySdk.Native;

internal sealed partial class LevelMotions
{
    // Offsets and group numbers are local to an edition. Resolve by the exact
    // level, group name and class. Never infer a different object or clip ID.
    private static Actor? UniqueActor(Game game, Actor actor)
    {
        var worlds = game.Worlds.Where(w => w.Code == actor.World).Take(2).ToArray();
        if (worlds.Length != 1) return null;
        var rows = SafeHouseCharacterIndex.Read(game with { Worlds = worlds })
            .Where(a => a.Group == actor.Group && a.ClassId == actor.ClassId).Take(2).ToArray();
        if (rows.Length != 1 || rows[0].Oid != actor.Oid ||
            (actor.OutfitId is int outfit && !rows[0].Outfits.Contains(outfit))) return null;
        return rows[0] with { OutfitId = actor.OutfitId };
    }

    private static bool SameActor(Actor? a, Actor b) => a != null &&
        a.Identity == b.Identity && a.ClassId == b.ClassId && a.Group == b.Group &&
        a.WorldRecord == b.WorldRecord && a.Part == b.Part;

    // A caller can use the returned regional actor as a package selector.
    // Check the bytes of both copies and their decoded skeletons at export time.
    // A missing or ambiguous match is distinct from a stale or unreadable source.
    internal async Task<Actor?> CompatibleActorAsync(Game other, Actor actor, int offset, CancellationToken token)
    {
        token.ThrowIfCancellationRequested();
        if (!SameActor(actor, sourceActor) ||
            (sourceGame.Region, other.Region) is not (("Europe", "USA") or ("USA", "Europe")) ||
            StringComparer.OrdinalIgnoreCase.Equals(sourceGame.ManifestPath, other.ManifestPath) ||
            StringComparer.OrdinalIgnoreCase.Equals(sourceGame.DataDirectory, other.DataDirectory)) return null;
        var clip = Array.Find(sourceRecords, c => c.Offset == offset);
        if (clip == null || clip.Id <= 0 || sourceRecords.Count(c => c.Id == clip.Id) != 1) return null;

        var target = await Task.Run(() =>
        {
            source.Verify();
            if (!SameActor(UniqueActor(sourceGame, actor), sourceActor)) return null;
            token.ThrowIfCancellationRequested();
            return UniqueActor(other, actor);
        }, token).ConfigureAwait(false);
        if (target == null) return null;
        token.ThrowIfCancellationRequested();
        var file = Path.GetFullPath(Path.Combine(other.DataDirectory, target.Part));
        if (!Path.GetRelativePath(other.DataDirectory, file).StartsWith("Worlds" + Path.DirectorySeparatorChar,
            StringComparison.OrdinalIgnoreCase) || !File.Exists(file) ||
            StringComparer.OrdinalIgnoreCase.Equals(input[0], file)) return null;
        var partner = LevelMotionSource.Capture(file, target.Oid, target.ClassId);
        string[] args = [file, target.Oid.ToString(CultureInfo.InvariantCulture), target.ClassId.ToString(CultureInfo.InvariantCulture)];
        var data = JsonSerializer.Deserialize<Index>(await Run(Reader, args, 25, token).ConfigureAwait(false), Json);
        if (data?.Clips == null || data.Parents == null || data.Rest == null ||
            !parents.SequenceEqual(data.Parents) || originalRest.Length != data.Rest.Length ||
            !originalRest.Zip(data.Rest).All(p => p.Second != null && p.First.SequenceEqual(p.Second))) return null;
        var matches = data.Clips.Where(c => c.Id == clip.Id).Take(2).ToArray();
        if (matches.Length != 1 || matches[0].Ticks != clip.Ticks || matches[0].Rate != clip.Rate) return null;
        token.ThrowIfCancellationRequested();
        var remote = partner.VerifyIndex(data.Clips).Single(c => c.Offset == matches[0].Offset);
        var local = source.VerifyIndex(sourceRecords).Single(c => c.Offset == offset);
        if (remote.PayloadHash != local.PayloadHash || remote.RecordHash != local.RecordHash) return null;
        return target;
    }
}
