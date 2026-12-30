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
        private readonly byte[] manifest,changes;
        internal string Id { get; }
        internal string Entry => $"files/SlyForge/Animations/{Id}/Motion.json";
        internal string Regions { get; }
        internal int TrackCount { get; }
        internal int Aseg { get; }

        internal MotionPackage(MotionOverlay.Payload motion,string actor,bool english)
        {
            changes = MotionOverlay.Encode(motion);
            var fingerprint = Convert.ToHexStringLower(SHA256.HashData(changes))[..12];
            Id = $"motion-{motion.Aseg}-{fingerprint}";
            Aseg = motion.Aseg;
            TrackCount = motion.Tracks.Length;
            var regions = motion.Targets.Select(t => t.Region).ToArray();
            Regions = string.Join(" + ",regions.Select(r => r == "Europe" ? "PAL" : r));
            var label = new string(actor.Where(c => !char.IsControl(c)).Take(64).ToArray()).Trim();
            manifest = JsonSerializer.SerializeToUtf8Bytes(new JsonObject
            {
                ["format"]="safehouse-mod", ["format_version"]=1, ["game"]="sly3",
                ["id"]=Id, ["name"]=$"{label} · ASEG {Aseg}", ["author"]="SlyForge Studio",
                ["version"]="1.0.0", ["regions"]=JsonSerializer.SerializeToNode(regions),
                ["category"]="animation", ["motion_overlay"]=1,
                ["description"]=english ? $"Local animation edits for {label} · {Regions}" :
                    $"Lokale animatiewijzigingen voor {label} · {Regions}"
            });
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
