using System.Globalization;
using System.IO;
using System.Text.Json;
using Clip = SlySdk.Native.GltfAnimation.Clip;
using Game = SlySdk.Native.SafeHouseInstallations.Installation;

namespace SlySdk.Native;

internal sealed partial class LevelMotions
{
    // One instance per open workshop. Keep the unmodified track objects in memory only.
    // The exported values are always relative to this session's verified native clip.
    internal sealed class WorkshopSource(LevelMotions level,IReadOnlyList<Game> installed)
    {
        private readonly Dictionary<int,Clip> originals = [];
        internal bool CanBind => level.Bound;
        internal string World => level.sourceActor.World;
        internal string? DisplayName { get; init; }

        internal Clip? Original(int ordinal) => originals.GetValueOrDefault(ordinal);

        internal void Remember(int ordinal,Clip clip)
        {
            if ((uint)ordinal < level.Rig.Clips.Length && clip.Error == null && level.Rig.Clips[ordinal] == clip.Name)
                originals.TryAdd(ordinal,clip);
        }

        private Motion? Resolve(int ordinal,Clip clip)
        {
            if (ordinal >= level.Embedded)
                return (uint)(ordinal-level.Embedded) < level.records.Length ? level.records[ordinal-level.Embedded] : null;
            var at = clip.Name.LastIndexOf("_ASEG",StringComparison.Ordinal);
            return at >= 0 && int.TryParse(clip.Name.AsSpan(at+5),NumberStyles.None,CultureInfo.InvariantCulture,out var id)
                ? Array.Find(level.sourceRecords,m => m.Id==id) : null;
        }

        internal bool Available(int ordinal)
        {
            if (!CanBind || !originals.TryGetValue(ordinal,out var clip) || Resolve(ordinal,clip) is not { Id: >0 } source)
                return false;
            return level.sourceRecords.Count(m => m.Id == source.Id)==1 &&
                Math.Abs(clip.Duration*60*source.Rate-source.Ticks) < .02;
        }

        internal async Task<ProjectArchive.MotionPackage> CreateAsync(RigWorkshopDocument doc,int index,int ordinal,
            bool english,CancellationToken token)
        {
            if (!Available(ordinal) || (uint)index>=doc.Animation.Clips.Length)
                throw new InvalidDataException(english ? "Select an original clip with a unique, matching game binding." :
                    "Kies een originele animatie met een unieke koppeling aan het spel.");
            token.ThrowIfCancellationRequested();
            var original = originals[ordinal];
            var source = Resolve(ordinal,original)!;
            var changes = MotionOverlay.Changes(doc,original,doc.Animation.Clips[index],level.parents,level.first,source.Ticks,english);
            var fingerprint = level.source.VerifyIndex(level.sourceRecords).Single(c => c.Offset == source.Offset);
            var actor = level.sourceActor;
            var targets = new List<MotionOverlay.Target> { new(level.sourceGame.Region,actor.WorldRecord,actor.GroupIndex,
                actor.Oid,actor.ClassId,level.source.ActorHash) };
            foreach (var other in installed.Where(g => g.Region != level.sourceGame.Region && g.Region is "Europe" or "USA"))
            {
                token.ThrowIfCancellationRequested();
                var match = await level.CompatibleActorAsync(other,actor,source.Offset,token).ConfigureAwait(false);
                if (match == null) continue;
                var counterpart = LevelMotionSource.Capture(Path.Combine(other.DataDirectory,match.Part),match.Oid,match.ClassId);
                targets.Add(new(other.Region,match.WorldRecord,match.GroupIndex,match.Oid,match.ClassId,counterpart.ActorHash));
                break;
            }
            level.source.Verify();
            token.ThrowIfCancellationRequested();
            var payload = new MotionOverlay.Payload(1,source.Id,source.Ticks,level.parents.Length,
                fingerprint.PayloadHash.ToLowerInvariant(),targets.OrderBy(t => t.Region,StringComparer.Ordinal).ToArray(),changes);
            return new(payload,$"{DisplayName ?? actor.Group} · {actor.World}",english);
        }
    }
}
