using System.IO;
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
        // A library lookup must not decode every external clip or rely on its translated label.
        internal Motion? CatalogMotion(int ordinal) => ordinal < level.Embedded ? Source(ordinal) :
            (uint)(ordinal-level.Embedded) < level.records.Length ? level.records[ordinal-level.Embedded] : null;
        internal bool CanBind => level.Bound;
        internal LevelMotions ProjectSource => level;
        internal string World => level.sourceActor.World;
        internal Game Game => level.sourceGame;
        internal SafeHouseCharacterIndex.Actor Actor => level.sourceActor;
        internal int Skipped => level.ReaderSkipped;
        internal bool NeedsVariant(int ordinal) => Source(ordinal) is { } source && level.ambiguousIds.Contains(source.Id);
        internal bool ContainsNode(int node) => (uint)(node - level.first) < level.parents.Length;
        internal int OrdinalForOffset(int offset) => level.OrdinalForOffset(offset);
        internal Motion? Source(int ordinal) => originals.TryGetValue(ordinal, out var clip) ? Resolve(ordinal, clip) : null;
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
            if (EmbeddedId(clip.Name) is not int id || level.Rig.Clips.Take(level.Embedded).Count(n => EmbeddedId(n) == id) != 1)
                return null;
            return level.ambiguousIds.Contains(id) ? null : Array.Find(level.sourceRecords,m => m.Id==id);
        }

        internal bool Available(int ordinal)
        {
            if (!CanBind || !originals.TryGetValue(ordinal,out var clip) || Resolve(ordinal,clip) is not { Id: >0 } source)
                return false;
            return Math.Abs(clip.Duration*60*source.Rate-source.Ticks) < .02;
        }

        internal Task<ProjectArchive.MotionPackage> CreateAsync(RigWorkshopDocument doc,int index,int ordinal,
            bool english,CancellationToken token) => CreateSetAsync(doc, [(index, ordinal)], english, token);

        internal async Task<ProjectArchive.MotionPackage> CreateSetAsync(RigWorkshopDocument doc,
            IReadOnlyList<(int Index, int Ordinal)> selection, bool english, CancellationToken token)
        {
            if (selection.Count is < 1 or > ProjectArchive.MotionPackage.MaxMotions ||
                selection.Any(item => !Available(item.Ordinal) || (uint)item.Index >= doc.Animation.Clips.Length) ||
                selection.Select(item => Source(item.Ordinal)!.Offset).Distinct().Count() != selection.Count)
                throw new InvalidDataException(english ? "Select an original clip with a unique, matching game binding." :
                    "Kies een originele animatie met een unieke koppeling aan het spel.");
            token.ThrowIfCancellationRequested();
            var verified = level.source.VerifyIndex(level.sourceRecords).ToDictionary(c => c.Offset);
            var offsets = selection.Select(item => Source(item.Ordinal)!.Offset).ToArray();
            var actor = level.sourceActor;
            var targets = new List<MotionOverlay.Target> { new(level.sourceGame.Region,actor.WorldRecord,actor.GroupIndex,
                actor.Oid,actor.ClassId,level.source.ActorHash) };
            Partner? partner = null;
            foreach (var other in installed.Where(g => g.Region != level.sourceGame.Region && g.Region is "Europe" or "USA"))
            {
                token.ThrowIfCancellationRequested();
                if (await level.CompatibleSetAsync(other, actor, offsets, token).ConfigureAwait(false) is not { } pair) continue;
                var match = pair.Owner;
                partner = pair;
                targets.Add(new(other.Region,match.WorldRecord,match.GroupIndex,match.Oid,match.ClassId,partner.Source.ActorHash));
                break;
            }
            var regions = targets.OrderBy(t => t.Region,StringComparer.Ordinal).ToArray();
            var motions = new List<MotionOverlay.Payload>();
            var bindings = new List<MotionOverlay.ExactTarget[]>();
            bool precise = false;
            foreach (var (index, ordinal) in selection)
            {
                token.ThrowIfCancellationRequested();
                var source = Source(ordinal)!;
                var edited = doc.Animation.Clips[index];
                if (edited.Name != originals[ordinal].Name)
                    throw new InvalidDataException(english ? "Clip source mismatch." : "Deze clip hoort niet bij de bron.");
                var changes = MotionOverlay.Changes(doc, originals[ordinal], edited,
                    level.parents, level.first, source.Ticks, english);
                var local = verified[source.Offset];
                var other = partner?.Clips[source.Offset];
                precise |= NeedsVariant(ordinal) || other != null &&
                    (local.Id != other.Id || other.PayloadHash != local.PayloadHash);
                bindings.Add(regions.Select(site =>
                {
                    var exact = site.Region == level.sourceGame.Region ? local : other!;
                    return new MotionOverlay.ExactTarget(site, exact.Id, exact.PayloadHash.ToLowerInvariant(), exact.BodyOffset);
                }).ToArray());
                motions.Add(new(1, source.Id, source.Ticks, level.parents.Length,
                    verified[source.Offset].PayloadHash.ToLowerInvariant(), regions, changes));
            }
            level.source.Verify();
            partner?.Source.Verify();
            token.ThrowIfCancellationRequested();
            // The browser labels records by file offset. The overlay addresses their bodies
            // relative to the actor. Keep the two coordinates distinct, including on USA export.
            string? catalogLabel = null;
            if (precise && offsets.Length == 1)
            {
                catalogLabel = string.Join(" / ", regions.Select(site =>
                {
                    var row = site.Region == level.sourceGame.Region ? verified[offsets[0]] : partner!.Clips[offsets[0]];
                    return FormattableString.Invariant($"{(site.Region == "Europe" ? "PAL" : "USA")} {row.Id} @{row.Offset}");
                }));
            }
            return new(motions.ToArray(), $"{DisplayName ?? actor.Group} · {actor.World}", english,
                precise ? bindings.ToArray() : null, catalogLabel);
        }
    }
}
