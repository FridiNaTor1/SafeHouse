using System.Diagnostics;
using System.IO;
using System.IO.Compression;
using System.Text;
using System.Text.Json;
using Map = SlySdk.Native.SafeHouseNativeWorldProject;

namespace SlySdk.Native;

public partial class MainWindow
{
    private async Task SmokeAtmosphere(string output)
    {
        if (Directory.EnumerateFileSystemEntries(output).Any()) throw new IOException("Use a new empty smoke directory.");
        var game = installedGames.Single(g => g.Region == "Europe") with { RuntimePath = null };
        var canal = game.Worlds.Single(w => w.Code == "v_canal" && w.Record == 4);
        var other = game.Worlds.Single(w => w.Code == "v_ext");
        installedGames = [game];
        UseInstallation(game);
        StartProject("Atmosphere", "SlyForge", demo: false, includeSourceExamples: false);
        var archive = project!;
        var source = Path.Combine(output, "Native editor");
        var first = JsonSerializer.SerializeToUtf8Bytes(new
        {
            version = 1, world = canal.Record, sky = true, zenith = new[] { .05, .12, .25 },
            water = true, waterFlow = new[] { 22, 0 }, fog = true, fogDensity = .4
        });
        static void Check(bool ok, string issue)
        {
            if (!ok) throw new InvalidDataException(issue);
        }
        var path = Map.WriteAtmosphere(source, canal, first);
        Check(path == Path.Combine(source, "atmosphere", "4.json") && Map.Capture(archive, game, canal, source)
            && !Map.Capture(archive, game, canal, source) && Map.HasAuthoringData(archive, game, canal)
            && !Map.HasSaved(archive) && Map.Read(archive, game).Length == 0,
            "An atmosphere-only save must be idempotent and produce no level parts.");
        var file = Path.Combine(output, "Canal.slyn");
        WriteProject(file, false);
        Open(file);
        archive = project!;
        var restored = Path.Combine(output, "Restored");
        Map.Restore(archive, game, canal, restored);
        Check(File.ReadAllBytes(Map.AtmospherePath(restored, canal)).SequenceEqual(first)
            && !File.Exists(Path.Combine(restored, "mod.json")) && !Map.HasAtmosphere(archive, game, other)
            && !Map.HasAtmosphere(archive, game with { Region = "USA" }, canal),
            "Reopening an atmosphere-only project changed its bytes, region or target.");
        var unrelated = Path.Combine(output, "Unrelated");
        Map.Restore(archive, game, other, unrelated);
        Check(File.ReadAllBytes(Map.AtmospherePath(unrelated, canal)).SequenceEqual(first)
            && !File.Exists(Map.AtmospherePath(unrelated, other))
            && Map.ReadEditorAtmosphere(game, other, unrelated) == null
            && !Map.HasAuthoringData(archive, game, other),
            "An available sky must be an opt-in source only.");

        var second = JsonSerializer.SerializeToUtf8Bytes(new { version = 1, world = other.Record, moon = true });
        Map.WriteAtmosphere(source, other, second);
        var both = archive.Snapshot();
        Check(Map.Capture(both, game, other, source), "A second world was ignored.");
        var reset = JsonSerializer.SerializeToUtf8Bytes(new { version = 1, world = canal.Record, sky = false });
        File.WriteAllBytes(path, reset);
        Check(Map.Capture(both, game, canal, source), "An explicit reset was ignored.");
        var combined = Path.Combine(output, "Two levels.slyn");
        both.Save(combined);
        both = ProjectArchive.Load(combined);
        Check(Map.LoadAtmosphere(both, game, canal)!.SequenceEqual(reset)
            && Map.LoadAtmosphere(both, game, other)!.SequenceEqual(second), "Independent atmosphere settings were lost.");
        static string Areas(int count) => JsonSerializer.Serialize(new
        {
            version = 1, world = 4,
            waterAreas = Enumerable.Repeat(new[] { -500000, 500000, 0, 25, 100000 }, count).SelectMany(a => a).ToArray()
        });
        foreach (var count in new[] { 0, 64 })
            Check(Map.CaptureAtmosphere(both.Snapshot(), game, canal, Encoding.UTF8.GetBytes(Areas(count))),
                "A valid water area count was rejected.");

        foreach (var bad in new[]
        {
            "{", "{}", "{\"version\":2,\"world\":4}", "{\"version\":1,\"world\":3}",
            "{\"version\":1,\"world\":4,\"world\":4}", "{\"version\":1,\"world\":4,\"sky\":1}",
            "{\"version\":1,\"world\":4,\"waterFlow\":[1]}", "{\"version\":1,\"world\":4,\"zenith\":[2,0,0]}",
            "{\"version\":1,\"world\":4,\"fogNear\":200,\"fogFar\":10}",
            "{\"version\":1,\"world\":4,\"waterAreas\":[0,0,0,25]}",
            "{\"version\":1,\"world\":4,\"waterAreas\":[0,0,0,25,24]}",
            "{\"version\":1,\"world\":4,\"waterAreas\":[0,0,0,25,25,0,-500001,0,25,25]}", Areas(65),
            "{\"version\":1,\"world\":4,\"file\":\"other.json\"}", new string(' ', 16385)
        })
        {
            File.WriteAllText(path, bad, new UTF8Encoding(false));
            try { Map.Capture(both, game, canal, source); throw new InvalidOperationException("Bad settings accepted."); }
            catch (InvalidDataException) { }
            Check(Map.LoadAtmosphere(both, game, canal)!.SequenceEqual(reset), "A failed save damaged the previous profile.");
        }
        File.WriteAllBytes(path, first);

        DisplayWorld(other);
        Check(!LevelBoundTest && !DescribePlaytestAction().Enabled, "An unrelated world inherited the atmosphere runtime.");
        DisplayWorld(canal);
        var action = DescribePlaytestAction();
        Check(LevelBoundTest && !action.Original && action.Enabled && DefaultModPlaytestWorld(game) == canal,
            "F5 did not choose the saved atmosphere world and bundled runtime.");
        const string variable = SafeHousePlaytest.AtmosphereVariable;
        var probe = new ProcessStartInfo(Path.Combine(output, "unsupported.bin"));
        probe.Environment[variable] = "inherited";
        SafeHousePlaytest.ApplyRuntimeDependencyPath(probe, game);
        Check(!probe.Environment.ContainsKey(variable), "Playtest inherited an outside atmosphere profile.");
        File.WriteAllText(probe.FileName, "old runtime");
        var stage = Directory.CreateDirectory(Path.Combine(output, "Staging"));
        try { await SafeHousePlaytest.StageAtmosphere(probe, stage, canal, first, "unsupported"); }
        catch (InvalidOperationException e) when (e.Message == "unsupported") { }
        Check(!probe.Environment.ContainsKey(variable), "Older runtime incorrectly accepted atmosphere staging.");
        var clean = SafeHousePlaytest.Prepare(PlaytestInstallation(game, false), canal, stage, null, new Dictionary<string, byte[]>());
        Check(!clean.ArgumentList.Contains("--renderer") && !clean.Environment.ContainsKey(variable),
            "An unmodified production playtest was forced onto a different renderer.");
        await SafeHousePlaytest.StageAtmosphere(clean, stage, canal, Map.LoadAtmosphere(archive, game, canal)!, "Missing atmosphere support.");
        Check(clean.Environment[variable] == Map.AtmospherePath(stage.FullName, canal)
            && !clean.ArgumentList.Contains("--renderer")
            && File.ReadAllBytes(clean.Environment[variable]!).SequenceEqual(first), "F5 staged the wrong atmosphere file.");

        // A gesture can finish between two polls, even with an unchanged filesystem timestamp.
        // Exercise the real F5 command against a scratch editor, without changing the saved .slyn.
        var latest = JsonSerializer.SerializeToUtf8Bytes(new
        {
            version = 1, world = canal.Record, sky = true, horizon = new[] { .95, .15, .55 }, fog = true, fogDensity = .55,
            water = true, waterAreas = new[] { 0, 0, 0, 100, 200, 300, 500, 10, 50, 75 }, waterFlow = new[] { 62, 0 }
        });
        var proof = Directory.CreateDirectory(Path.Combine(output, "F5")).FullName;
        var editor = new NativeWorldSession(game, canal, Directory.CreateDirectory(Path.Combine(output, "Gesture"))) { Ready = true };
        var latestPath = Map.WriteAtmosphere(editor.ProjectDirectory, canal, latest);
        editor.AtmosphereStamp = File.GetLastWriteTimeUtc(latestPath);
        Check(nativeWorldSession == null, "Expected no live editor in the isolated test.");
        nativeWorldSession = editor;
        try { await SendPlaytestShortcut(proof); }
        finally { nativeWorldSession = null; editor.Stop.Dispose(); }
        Check(modified && Map.LoadAtmosphere(archive, game, canal)!.SequenceEqual(latest)
            && Map.LoadAtmosphere(ProjectArchive.Load(file), game, canal)!.SequenceEqual(first),
            "F5 lost the latest gesture or changed the saved .slyn.");
        var args = File.ReadAllLines(Path.Combine(proof, "arguments.txt"));
        var index = Array.IndexOf(args, "--world");
        Check(index >= 0 && args[index + 1] == "4" && args.Contains("--no-mod-packages")
            && !args.Contains("--renderer")
            && !args.Contains("--mod-package") && !args.Contains("--mod-test-world")
            && File.ReadAllText(Path.Combine(proof, "game.log")).Contains("studio: atmosphere applied world=4")
            && File.Exists(Path.Combine(proof, "flight.png")), "The game did not confirm the requested atmosphere in v_canal.");

        Check(ExportPlayableMenu.Visibility == System.Windows.Visibility.Visible
            && DescribeProjectBuild(archive, "PAL") is { RuntimeOutput: true, ExportIssue: null },
            "Environment-only edits must enable a playable classic export.");
        var package = Path.Combine(output, "Canal.sly3mod");
        await SafeHouseWorldMods.Build(game, [], archive.Manifest, new Dictionary<string, byte[]>(), package, assetEntries: archive.Entries);
        const string packagedPath = "files/levels/4/atmosphere.json";
        static byte[] ReadEntry(ZipArchive zip, string name)
        {
            using var entry = (zip.GetEntry(name) ?? throw new InvalidDataException("Missing " + name)).Open();
            using var buffer = new MemoryStream();
            entry.CopyTo(buffer);
            return buffer.ToArray();
        }
        using (var zip = ZipFile.OpenRead(package))
        using (var manifest = JsonDocument.Parse(ReadEntry(zip, "mod.json")))
            Check(zip.Entries.Count == 2 && ReadEntry(zip, packagedPath).SequenceEqual(latest)
                && manifest.RootElement.GetProperty("regions").EnumerateArray().Single().GetString() == "Europe"
                && manifest.RootElement.GetProperty("worlds").GetArrayLength() == 0,
                "The classic mod did not preserve the exact edited environment, region or file layout.");
        var lua = Path.Combine(output, "Two levels with Lua.sly3mod");
        both.SetText(SafeHouseLuaMods.ProjectSource, SafeHouseLuaMods.HelloWorldSource);
        await SafeHouseLuaMods.Build(both, game, [], new Dictionary<string, byte[]>(), lua);
        using (var zip = ZipFile.OpenRead(lua))
            Check(ReadEntry(zip, packagedPath).SequenceEqual(reset) && ReadEntry(zip, "files/levels/3/atmosphere.json").SequenceEqual(second)
                && zip.GetEntry("scripts/main.lua") != null, "Lua export lost a level environment.");
        Check(!Map.AtmospherePackageEntries(game with { Region = "USA" }, archive.Entries).Any(),
            "A different edition inherited a PAL environment.");

        var floor = Directory.CreateDirectory(Path.Combine(output, "TestWorld")).FullName;
        await PlaytestAsync(testWorld: true, dependencyProof: floor);
        var floorArgs = File.ReadAllLines(Path.Combine(floor, "arguments.txt"));
        var floorLog = File.ReadAllText(Path.Combine(floor, "game.log"));
        Check(floorArgs.Contains("--mod-test-world") && !floorArgs.Contains("--world") && floorArgs.Contains("--no-mod-packages")
            && floorArgs.Contains("--renderer") && floorArgs[Array.IndexOf(floorArgs, "--renderer") + 1] == "opengl"
            && floorLog.Contains("OpenGL: ") && floorLog.Contains("studio: atmosphere applied world=4")
            && File.Exists(Path.Combine(floor, "flight.png")), "The OpenGL test floor did not apply the v_canal environment.");

        var standalone = Directory.CreateDirectory(Path.Combine(output, "Standalone"));
        var copy = Path.Combine(standalone.FullName, "copy.sly3mod");
        File.Copy(package, copy);
        var start = SafeHousePlaytest.Prepare(PlaytestInstallation(game, false), canal, standalone, null,
            new Dictionary<string, byte[]>(), worldArchive: copy);
        Check(start.ArgumentList.Contains("--mod-package") && !start.Environment.ContainsKey(variable),
            "The standalone export test must be independent of Studio's temporary profile.");
        ConfigureLibraryCapture(start, standalone.FullName, renderer: "vulkan");
        using var process = Process.Start(start) ?? throw new InvalidOperationException("The standalone mod did not launch.");
        await ReadLibraryOutput(process, standalone.FullName);
        var packageLog = File.ReadAllLines(Path.Combine(standalone.FullName, "game.log"));
        Check(packageLog.Any(line => line.Contains("Renderer: Vulkan (chosen)")) && packageLog.Any(line =>
                line.Contains("studio: atmosphere applied world=4") && line.Contains("source=package"))
            && File.Exists(Path.Combine(standalone.FullName, "flight.png")), "Vulkan did not load the exported environment.");
        File.WriteAllText(Path.Combine(output, "atmosphere-v1.txt"),
            "PASS · .slyn without level parts · reset and two worlds · 0 to 64 water areas · bad data rejected atomically · old runtime refused · unsaved F5 using game renderer in PAL v_canal · OpenGL Test World · classic and Lua export · standalone Vulkan mod");
    }
}
