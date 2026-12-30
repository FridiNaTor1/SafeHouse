using System.Globalization;
using System.IO;
using System.Numerics;
using System.Text;
using System.Text.Json;

namespace SlySdk.Native;

// The release is a reviewed snapshot, never a path into the project's mutable dist folder.
internal sealed record ReleaseManager(ProjectArchive Source, GuestLibrary.Info Info, string Hash, byte[] Package)
{
    internal static string Bump(string current, int component)
    {
        if (!GuestLibrary.ValidVersion(current) || component is < 0 or > 2)
            throw new InvalidDataException("manifest.json · major.minor.patch");
        var parts = current.Split('.');
        parts[component] = (BigInteger.Parse(parts[component], CultureInfo.InvariantCulture) + 1)
            .ToString(CultureInfo.InvariantCulture);
        for (var index = component + 1; index < parts.Length; ++index) parts[index] = "0";
        var next = string.Join(".", parts);
        if (!GuestLibrary.ValidVersion(next)) throw new InvalidDataException("manifest.json · version > 64");
        return next;
    }

    // Only replace the root version token. Preserve the author's formatting, escapes and other versions.
    internal static string EditVersion(string original, string current, string next)
    {
        var utf8 = Encoding.UTF8.GetBytes(original);
        var doc = GuestLibrary.Object(utf8, 6);
        if (!GuestLibrary.ValidVersion(next) || doc["version"]?.GetValue<string>() != current)
            throw new InvalidDataException("manifest.json · version");
        var reader = new Utf8JsonReader(utf8);
        while (reader.Read())
        {
            if (reader.CurrentDepth != 1 || reader.TokenType != JsonTokenType.PropertyName ||
                !reader.ValueTextEquals("version") || !reader.Read()) continue;
            var updated = Encoding.UTF8.GetString(utf8.AsSpan(0, (int)reader.TokenStartIndex)) +
                "\"" + next + "\"" + Encoding.UTF8.GetString(utf8.AsSpan((int)reader.BytesConsumed));
            if (updated.Length > 16384) throw new InvalidDataException("manifest.json > 16 KiB");
            return updated;
        }
        throw new InvalidDataException("manifest.json · version");
    }

    internal static async Task<ReleaseManager> Build(ProjectArchive source, CancellationToken token, Action<string> log)
    {
        token.ThrowIfCancellationRequested();
        var temp = Directory.CreateTempSubdirectory("slyforge-release-");
        try
        {
            var file = GuestWorkspace.CreateRecovered(source, Path.Combine(temp.FullName, "work", "Mod.slyn"));
            var copy = ProjectDisk.Open(file);
            var build = await GuestBuild.Build(copy.Guest!, copy.Archive, token, log);
            token.ThrowIfCancellationRequested();
            var info = GuestLibrary.InspectBuild(build);
            var bytes = File.ReadAllBytes(build.Package);
            if (GuestWorkspace.Hash(bytes) != build.Sha256 || info.Id != source.Manifest["id"]?.ToString() ||
                info.Version != source.Version)
                throw new InvalidDataException("Build output changed. Rebuild before exporting.");
            return new(source, info, build.Sha256, bytes);
        }
        finally { temp.Delete(true); }
    }

    internal string Stem => $"{Info.Id}-{Info.Version}";
    internal string FileName => Stem + ".sly3mod";

    internal string Export(string folder, string notes, Func<string, string, string> t, Action checkCurrent)
    {
        if (!Path.IsPathFullyQualified(folder) || folder.StartsWith(@"\\") || folder.StartsWith("//") ||
            new DriveInfo(Path.GetPathRoot(folder)!).DriveType == DriveType.Network || !Directory.Exists(folder))
            throw new IOException(t("Kies een bestaande lokale map.", "Choose an existing local folder."));
        var target = Path.Combine(folder, Stem);
        var final = Path.Combine(target, FileName);
        ProjectDisk.CheckDestination(final, export: true);
        if (Path.Exists(target))
            throw new IOException(t("Deze release bestaat al. Kies een andere map of verhoog de versie.",
                "This release already exists. Choose another folder or increase the version.") + "\n" + target);

        // A same-volume directory rename publishes all three verified files at once, without replacing anything.
        var stage = Path.Combine(folder, ".release-" + Guid.NewGuid().ToString("N"));
        var archive = Path.Combine(stage, FileName);
        var checksum = archive + ".sha256";
        var details = Path.Combine(stage, "release.txt");
        var requirements = Info.Dependencies.Select(dep => $"{dep.Id} {dep.Version}".TrimEnd());
        var text = string.Join(Environment.NewLine, new[] {
            $"{Info.Name} · v{Info.Version}", Info.Author, "", FileName, "SHA-256 " + Hash,
            $"Sly 3 · {string.Join(" / ", Info.Regions)} · {Info.Abi}",
            t("Vereiste mods", "Required mods"), Info.Dependencies.Length == 0 ? t("Geen", "None") : string.Join(Environment.NewLine, requirements),
            t("Gevraagde rechten", "Requested permissions"), string.Join(", ", Info.Permissions), "",
            t("Open het pakket in de Modbibliotheek. Controleer de rechten van elke mod afzonderlijk.",
              "Open the package in Mod Library. Review each mod's permissions separately."), "", notes.Trim(), ""
        });
        if (Path.Exists(stage)) throw new IOException(stage);
        Directory.CreateDirectory(stage);
        try
        {
            GuestWorkspace.Write(archive, Package, false);
            var hashText = $"{Hash}  {FileName}\n";
            GuestWorkspace.Write(checksum, Encoding.UTF8.GetBytes(hashText), false);
            GuestWorkspace.Write(details, Encoding.UTF8.GetBytes(text), false);
            if (ProjectArchive.FileHash(archive) != Hash || File.ReadAllText(checksum) != hashText ||
                File.ReadAllText(details) != text)
                throw new InvalidDataException(t("Controle van de releasebestanden mislukt.", "Release file verification failed."));
            checkCurrent();
            Directory.Move(stage, target);
            return final;
        }
        finally
        {
            if (Directory.Exists(stage))
            {
                File.Delete(archive);
                File.Delete(checksum);
                File.Delete(details);
                Directory.Delete(stage);
            }
        }
    }
}
