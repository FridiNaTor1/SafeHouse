using System.IO;
using System.IO.Compression;
using System.Security.Cryptography;
using System.Text.Json;
using System.Text.Json.Nodes;

namespace SlySdk.Native;

public sealed partial class ProjectArchive
{
    // Do not call Save(project) for a native animation. The standalone package
    // deliberately has no references to ProjectArchive.Entries or a model buffer.
    internal sealed class MotionPackage
    {
        internal const int MaxMotions = 64;
        private readonly byte[] manifest,changes;
        internal string Id { get; }
        internal string Entry => $"files/SlyForge/Animations/{Id}/Motion.json";
        internal string Regions { get; }
        internal int TrackCount { get; }
        internal int Aseg { get; }
        internal int[] ClipIds { get; }
        internal int Bytes => changes.Length;
        internal int Version { get; }
        internal bool OneEdition { get; }

        internal MotionPackage(MotionOverlay.Payload motion,string actor,bool english)
            : this([motion], actor, english) { }

        internal MotionPackage(MotionOverlay.Payload[] set, string actor, bool english,
            MotionOverlay.ExactTarget[][]? bindings = null, string? catalogLabel = null)
        {
            if (set.Length is < 1 or > MaxMotions ||
                (bindings == null && set.Select(m => m.Aseg).Distinct().Count() != set.Length) ||
                set.Any(m => m.V != 1 || m.Aseg <= 0 || m.Slots != set[0].Slots || !m.Targets.SequenceEqual(set[0].Targets)))
                throw new InvalidDataException(english ? "Select up to 64 different clips from the same actor and level." :
                    "Kies maximaal 64 verschillende clips van hetzelfde personage in hetzelfde level.");
            if (bindings != null)
            {
                var invalid = new InvalidDataException(english ? "Missing or conflicting animation variants." :
                    "Ontbrekende of tegenstrijdige animatievarianten.");
                if (bindings.Length != set.Length || set[0].Targets.Length is < 1 or > 2) throw invalid;
                var used = new HashSet<(string Region, int Offset)>();
                for (int i = 0; i < set.Length; ++i)
                {
                    if (!bindings[i].Select(t => t.Site).SequenceEqual(set[i].Targets) ||
                        !bindings[i].Any(t => t.Aseg == set[i].Aseg && t.Hash == set[i].Hash)) throw invalid;
                    foreach (var target in bindings[i])
                        if (target.Aseg <= 0 || target.BodyOffset is < 13 or >= 8388608 ||
                            target.Hash.Length != 64 || target.Hash.Any(c => !char.IsAsciiHexDigitLower(c)) ||
                            !used.Add((target.Site.Region, target.BodyOffset))) throw invalid;
                }
            }
            var motions = bindings == null ? set.OrderBy(m => m.Aseg).ToArray() : set;
            var motion = motions[0];
            var version = Version = bindings != null ? 3 : motions.Length == 1 ? 1 : 2;
            var regions = motion.Targets.Select(t => t.Region).ToArray();
            OneEdition = regions.Length == 1;
            if (version >= 2 && (regions is not (["Europe"] or ["USA"] or ["Europe", "USA"]) ||
                motions.SelectMany(m => m.Tracks).GroupBy(t => t.Slot)
                    .Any(slots => slots.Select(t => t.Parent).Distinct().Skip(1).Any())))
                throw new InvalidDataException(english ? "The bundle has incompatible regions or joint parents." :
                    "De edities of bovenliggende botten komen niet overeen in de bundel.");
            changes = bindings != null ? EncodeBundle(motions.Select((m,i) =>
                new MotionOverlay.ExactClip(3, m.Ticks, m.Slots, bindings[i], m.Tracks))
                .OrderBy(c => c.Targets[0].BodyOffset), 3, english) :
                version == 1 ? MotionOverlay.Encode(motion) : EncodeBundle(motions, 2, english);
            var fingerprint = Convert.ToHexStringLower(SHA256.HashData(changes))[..12];
            Id = version == 1 ? $"motion-{motion.Aseg}-{fingerprint}" :
                version == 3 ? $"motion-exact-{motions.Length}-{fingerprint}" : $"motion-set-{motions.Length}-{fingerprint}";
            ClipIds = motions.Select(m => m.Aseg).ToArray();
            Aseg = motion.Aseg;
            TrackCount = motions.Sum(m => m.Tracks.Length);
            Regions = string.Join(" + ",regions.Select(r => r == "Europe" ? "PAL" : r));
            var label = new string(actor.Where(c => !char.IsControl(c)).Take(64).ToArray()).Trim();
            manifest = JsonSerializer.SerializeToUtf8Bytes(new JsonObject
            {
                ["format"]="safehouse-mod", ["format_version"]=1, ["game"]="sly3",
                ["id"]=Id, ["name"]=motions.Length == 1 ? $"{label} · ASEG {catalogLabel ?? Aseg.ToString()}"
                    : $"{label} · {motions.Length} clips",
                ["author"]="SlyForge Studio",
                ["version"]="1.0.0", ["regions"]=JsonSerializer.SerializeToNode(regions),
                ["category"]="animation", ["motion_overlay"]=version,
                ["description"]=english ? $"Local animation edits for {label} · {Regions}" :
                    $"Lokale animatiewijzigingen voor {label} · {Regions}"
            });
        }

        private static byte[] EncodeBundle<T>(IEnumerable<T> motions, int version, bool english)
        {
            using var stream = new MemoryStream();
            using var writer = new Utf8JsonWriter(stream);
            writer.WriteStartObject();
            writer.WriteNumber("v", version);
            writer.WriteStartArray("motions");
            foreach (var item in motions)
            {
                JsonSerializer.Serialize(writer, item, MotionOverlay.Encoding);
                // Include the two closing delimiters. Stop before serializing
                // further clips if the complete package could no longer fit.
                if (writer.BytesCommitted + writer.BytesPending + 2 > MotionOverlay.MaxBytes)
                    throw new InvalidDataException(english ? "Animation edits exceed 1 MiB. Select fewer clips." :
                        "De animatiewijzigingen zijn groter dan 1 MiB. Kies minder clips.");
            }
            writer.WriteEndArray();
            writer.WriteEndObject();
            writer.Flush();
            return stream.ToArray();
        }

        internal void Save(string file)
        {
            var destination = Path.GetFullPath(file);
            if (!string.Equals(Path.GetExtension(destination),".sly3mod",StringComparison.OrdinalIgnoreCase))
                throw new InvalidDataException("Choose a .sly3mod destination.");
            ProjectDisk.CheckDestination(destination,export:true);
            string? before = File.Exists(destination) ? FileHash(destination) : null;
            var temp = Path.Combine(Path.GetDirectoryName(destination)!,$".sly-motion-{Guid.NewGuid():N}.sly3mod");
            try
            {
                using (var stream = new FileStream(temp,FileMode.CreateNew,FileAccess.Write,FileShare.None))
                {
                    using (var zip = new ZipArchive(stream,ZipArchiveMode.Create,leaveOpen:true))
                    {
                        WriteEntry(zip,ManifestPath,manifest);
                        WriteEntry(zip,Entry,changes);
                    }
                    stream.Flush(flushToDisk:true);
                }
                using (var zip = ZipFile.OpenRead(temp))
                {
                    if (zip.Entries.Count != 2 || zip.GetEntry(ManifestPath) is not { } info ||
                        zip.GetEntry(Entry) is not { } payload ||
                        !ReadEntry(info).AsSpan().SequenceEqual(manifest) || !ReadEntry(payload).AsSpan().SequenceEqual(changes))
                        throw new InvalidDataException("Motion package verification failed.");
                }
                ProjectDisk.CheckDestination(destination,export:true);
                if (before == null) File.Move(temp,destination);
                else
                {
                    if (FileHash(destination) != before) throw new IOException("Destination changed during export.");
                    File.Replace(temp,destination,null);
                }
            }
            finally { if (File.Exists(temp)) File.Delete(temp); }
        }
    }
}
