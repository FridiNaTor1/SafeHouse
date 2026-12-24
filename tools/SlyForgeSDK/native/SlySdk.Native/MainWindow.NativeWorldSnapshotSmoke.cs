using System.Buffers.Binary;
using System.Diagnostics;
using System.IO;
using System.IO.Compression;
using System.Security.Cryptography;
using System.Text.Json.Nodes;

namespace SlySdk.Native;

public partial class MainWindow
{
    private static async Task SmokeNativeWorldSnapshot(string output, string executable, string installation, string nativeProject)
    {
        var game = SafeHouseInstallations.Parse(installation, executable);
        var world = game.Worlds.Single(item => item.Code == "v_ext");
        const string unpackedPart = "World/002 v_bouncer/Objects.bin";
        const string part = "Worlds/v_ext/" + unpackedPart;
        const int positionX = 62; // Original PAL Venice Bouncer fixture, OID 30844.
        var originalFile = Path.Combine(game.DataDirectory, part);
        var original = SHA256.HashData(File.ReadAllBytes(originalFile));
        var archive = ProjectArchive.Create("Venice Native World", "SlyForge", "");
        if (!SafeHouseNativeWorldProject.Capture(archive, game, world, nativeProject)
            || SafeHouseNativeWorldProject.Capture(archive, game, world, nativeProject))
            throw new InvalidOperationException("The selected Map Editor save was not captured exactly once.");
        var saved = Path.Combine(output, "Native-Venice.slyn");
        archive.Save(saved);
        archive = ProjectArchive.Load(saved);
        var snapshot = SafeHouseNativeWorldProject.Read(archive, game, world).Single();
        var savedPart = snapshot.Parts[part];
        if (BinaryPrimitives.ReadSingleLittleEndian(savedPart.AsSpan(positionX)) != 125)
            throw new InvalidOperationException("The captured fixture is missing the native Bouncer position at X=125.");

        var session = Directory.CreateTempSubdirectory("sly-sdk-playtest-");
        try
        {
            var restored = Path.Combine(session.FullName, "world-overlay");
            SafeHouseNativeWorldProject.Restore(archive, game, world, restored);
            if (!File.ReadAllBytes(Path.Combine(restored, "files", part)).AsSpan().SequenceEqual(savedPart))
                throw new InvalidOperationException("Restoring .slyn changed the saved world's data.");

            var manifest = Path.Combine(restored, "mod.json");
            var data = JsonNode.Parse(File.ReadAllText(manifest))!;
            var worldSource = data["worlds"]![0]!;
            worldSource["fnv64"] = "0000000000000000";
            File.WriteAllText(manifest, data.ToJsonString());
            try
            {
                SafeHouseNativeWorldProject.Capture(archive, game, world, restored);
                throw new InvalidOperationException("The Map Editor accepted a mismatched world source hash.");
            }
            catch (InvalidDataException) { }
            if (!SafeHouseNativeWorldProject.Read(archive, game, world).Single().Parts[part].AsSpan().SequenceEqual(savedPart))
                throw new InvalidOperationException("Rejecting an invalid save damaged the previous snapshot.");

            var package = Path.Combine(output, "Native-Venice.sly3mod");
            await SafeHouseWorldMods.Build(game, [], archive.Manifest, new Dictionary<string, byte[]>(), package, nativeWorlds: [snapshot]);
            var unpack = await UnpackNativeWorldSnapshot(game, world, session, package, output, "snapshot");
            if (!File.ReadAllBytes(Path.Combine(unpack, unpackedPart)).AsSpan().SequenceEqual(savedPart))
                throw new InvalidOperationException("The native runtime did not load the saved Map Editor part from its package.");

            var combined = Path.Combine(output, "Native-Venice-Combined.sly3mod");
            var placements = new[] { new SafeHouseWorldMods.Draft(game.Region, world.Record, new(30844, 25, 0, 0)) };
            const string texture = "128x128_000daebd420aebeb.png";
            var replacements = new Dictionary<string, byte[]> { [texture] = File.ReadAllBytes(Path.Combine(game.DataDirectory, "Textures", texture)) };
            archive.SetText(SafeHouseLuaMods.ProjectSource, SafeHouseLuaMods.StarterSource);
            await SafeHouseLuaMods.Build(archive, game, placements, replacements, combined);
            using (var zip = ZipFile.OpenRead(combined))
            {
                if (zip.GetEntry("scripts/main.lua") is null || zip.GetEntry("files/Textures/" + texture) is null)
                    throw new InvalidOperationException("Native Map Editor export omitted the Lua hook or texture replacement.");
                using var objectPart = zip.GetEntry("files/" + part)!.Open();
                using var contents = new MemoryStream();
                objectPart.CopyTo(contents);
                if (BinaryPrimitives.ReadSingleLittleEndian(contents.ToArray().AsSpan(positionX)) != 150)
                    throw new InvalidOperationException("The queued SDK move did not advance the saved Map Editor position from X=125 to X=150.");
            }

            var combinedWorld = await UnpackNativeWorldSnapshot(game, world, session, combined, output, "combined");
            if (BinaryPrimitives.ReadSingleLittleEndian(File.ReadAllBytes(Path.Combine(combinedWorld, unpackedPart)).AsSpan(positionX)) != 150)
                throw new InvalidOperationException("The native runtime did not load the combined position at X=150.");
            if (!SHA256.HashData(File.ReadAllBytes(originalFile)).AsSpan().SequenceEqual(original))
                throw new InvalidOperationException("The original Venice object part changed.");
            File.WriteAllText(Path.Combine(output, "native-world-snapshot-pass.txt"),
                "PASS Europe v_ext · native Save captured · .slyn reopened · exact restored part · invalid hash rejected atomically · ordinary .sly3mod loaded Bouncer X=125 · same-part SDK move 125→150 merged with Lua and texture and loaded · extraction SHA-256 unchanged.");
        }
        finally { SafeHousePlaytest.RemoveSession(session); }
    }

    private static async Task<string> UnpackNativeWorldSnapshot(SafeHouseInstallations.Installation game,
        SafeHouseInstallations.World world, DirectoryInfo parent, string package, string report, string name)
    {
        var session = parent.CreateSubdirectory(name);
        var copy = Path.Combine(session.FullName, name + ".sly3mod");
        File.Copy(package, copy);
        var start = SafeHousePlaytest.Prepare(game, null, session, null, new Dictionary<string, byte[]>(), copy);
        var output = Path.Combine(session.FullName, "unpack");
        foreach (var argument in new[] { "--world-unpack", world.Record.ToString(System.Globalization.CultureInfo.InvariantCulture), output })
            start.ArgumentList.Add(argument);
        using var runtime = Process.Start(start) ?? throw new InvalidOperationException("The native package load check did not start.");
        var stdout = runtime.StandardOutput.ReadToEndAsync();
        var stderr = runtime.StandardError.ReadToEndAsync();
        using var timeout = new CancellationTokenSource(TimeSpan.FromSeconds(90));
        try { await runtime.WaitForExitAsync(timeout.Token); }
        catch (OperationCanceledException)
        {
            if (!runtime.HasExited) runtime.Kill(entireProcessTree: true);
            await runtime.WaitForExitAsync();
            throw;
        }
        var logs = await stdout + await stderr;
        File.WriteAllText(Path.Combine(report, $"native-world-{name}.log"), logs);
        if (runtime.ExitCode != 0 || !logs.Contains("mods: package ", StringComparison.Ordinal))
            throw new InvalidDataException($"SafeHouse did not load the {name} world package. {logs}");
        return output;
    }
}
