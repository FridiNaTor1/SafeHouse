using System.Diagnostics;
using System.IO;
using System.IO.Compression;
using System.Security.Cryptography;
using System.Text.Json.Nodes;
using System.Windows.Media.Imaging;

namespace SlySdk.Native;

public partial class MainWindow
{
    private static async Task SmokeLuaLibraryBundle(string output)
    {
        var lua=ProjectArchive.Create("Module probe","SlyForge","");
        lua.Manifest["regions"]=new JsonArray("Europe");
        lua.SetText(SafeHouseLuaMods.ProjectSource,
            "local hud=require('dashboard')\nreturn { on_world_ready=function(ctx) return hud.show(ctx.world) end }");
        lua.SetText(SafeHouseLuaLibraries.PathFor("dashboard"),
            "local fmt=require('fmt')\nreturn { show=function(name) return fmt.wrap(name) end }");
        lua.SetText(SafeHouseLuaLibraries.PathFor("fmt"),
            "return { wrap=function(name) return 'Module test '..name end }");
        var map=await SafeHouseLuaMods.Build(lua,null,[],new Dictionary<string,byte[]>(),Path.Combine(output,"modules.sly3mod"));
        if (!map.HasLibraries) throw new InvalidOperationException("Missing Lua libraries.");
    }

    private async Task SmokeLuaMod(string output, string executable, string coverFile)
    {
        Run("language-en");
        var pal = installedGames.Single(game => game.Region == "Europe") with { RuntimePath = executable };
        var usa = installedGames.Single(game => game.Region == "USA") with { RuntimePath = executable };
        await SafeHouseLuaMods.RequireRuntime(pal, "The selected test runtime does not expose Lua API 1.");
        UseInstallation(pal);
        StartProject("Venice Watch", "SlyForge SDK", false);
        Run("runtime-lua");
        var archive = project!;
        archive.Manifest["regions"] = new JsonArray("Europe", "USA");
        archive.UpdateMetadata(archive.Name, archive.Author, archive.Version,
            "Adds a lookout reminder to the original Venice canal when the level loads.");
        var cover = SafeHouseModCover.Import(coverFile);
        archive.SetCover(SafeHouseModCover.ProjectPath(cover), cover);
        WriteProject(Path.Combine(output, "Venice Watch.slyn"), false);
        var package = Path.Combine(output, "Venice Watch.sly3mod");
        await SafeHouseLuaMods.Build(archive, pal, [], new Dictionary<string, byte[]>(), package);
        using (var zip = ZipFile.OpenRead(package))
        using (var metadata = zip.GetEntry("mod.json")!.Open())
        {
            var manifest = JsonNode.Parse(metadata)!.AsObject();
            if (manifest["format_version"]?.GetValue<int>() != 2 || manifest["runtime"]?["api"]?.GetValue<int>() != 1
                || manifest["cover"]?.GetValue<string>() != "cover.png"
                || zip.GetEntry("cover.png") is null || zip.GetEntry("scripts/main.lua") is null)
                throw new InvalidDataException("The scripted package lost its runtime or cover metadata.");
        }

        var fixture = ProjectArchive.Create("Lua budget fixture", "SlyForge SDK", "");
        fixture.Manifest["regions"] = new JsonArray("Europe");
        fixture.SetText(SafeHouseLuaMods.ProjectSource,
            "return { on_world_ready = function() while true do end end }");
        var setup = Directory.CreateTempSubdirectory("sly-sdk-playtest-");
        const string expected = "Venice Watch: inspect the boats by the canal";
        try
        {
            var budget = Path.Combine(setup.FullName, "budget.sly3mod");
            await SafeHouseLuaMods.Build(fixture, pal, [], new Dictionary<string, byte[]>(), budget);
            foreach (var game in new[] { pal, usa })
            {
                var world = game.Worlds.Single(item => item.Code == "v_ext");
                var worldIndex = Path.Combine(game.DataDirectory, "Worlds", world.Code, world.Code + ".world.json");
                var original = SHA256.HashData(File.ReadAllBytes(worldIndex));
                var test = setup.CreateSubdirectory(game.Region);
                var packages = test.CreateSubdirectory("Profile/Mods/Packages");
                var modFolder = Path.Combine(packages.FullName, archive.Manifest["id"]!.GetValue<string>());
                ZipFile.ExtractToDirectory(package, modFolder);
                if (game.Region == "Europe")
                    ZipFile.ExtractToDirectory(budget, Path.Combine(packages.FullName, "budget-fixture"));

                var capture = Path.Combine(output, $"venice-watch-{game.Region}.png");
                var active = await CaptureLuaGame(game, world, test, capture);
                File.WriteAllText(Path.Combine(output, $"venice-watch-{game.Region}.log"), active);
                if (!active.Contains("world.ready v_ext: " + expected, StringComparison.Ordinal))
                    throw new InvalidOperationException($"The game did not run the Venice Lua callback in {game.Region}.");
                if (game.Region == "Europe")
                {
                    if (!active.Contains("instruction budget exceeded", StringComparison.Ordinal))
                        throw new InvalidOperationException("The PAL runtime did not stop the bounded faulty callback.");
                    Directory.Move(modFolder, modFolder + ".disabled");
                    var disabled = await CaptureLuaGame(game, world, test, Path.Combine(output, "venice-watch-disabled.png"));
                    File.WriteAllText(Path.Combine(output, "venice-watch-disabled.log"), disabled);
                    if (disabled.Contains(expected, StringComparison.Ordinal))
                        throw new InvalidOperationException("A disabled script package still reached the game.");
                }
                if (!SHA256.HashData(File.ReadAllBytes(worldIndex)).AsSpan().SequenceEqual(original))
                    throw new InvalidOperationException($"The {game.Region} installation was modified.");
            }
        }
        finally { SafeHousePlaytest.RemoveSession(setup); }

        File.WriteAllText(Path.Combine(output, "lua-mod-pass.txt"),
            "PASS · SDK Lua package with PNG and JSON · genuine PAL and USA world.ready HUD · disabled package ignored · fault budget · original source hashes unchanged");
    }

    private static async Task<string> CaptureLuaGame(SafeHouseInstallations.Installation game,
        SafeHouseInstallations.World world, DirectoryInfo session, string screenshot)
    {
        var start = SafeHousePlaytest.Prepare(game, world, session, null, new Dictionary<string, byte[]>());
        start.ArgumentList.Remove("--no-mod-packages");
        SafeHouseWorldPreview.ConfigureRenderer(start, world, "1200x720");
        foreach (var argument in new[] { "--frames", "120", "--screenshot", screenshot }) start.ArgumentList.Add(argument);
        start.Environment["SDL_AUDIODRIVER"] = "dummy";
        using var process = Process.Start(start) ?? throw new InvalidOperationException("The test game did not start.");
        var output = process.StandardOutput.ReadToEndAsync();
        var errors = process.StandardError.ReadToEndAsync();
        using var timeout = new CancellationTokenSource(TimeSpan.FromSeconds(35));
        try { await process.WaitForExitAsync(timeout.Token); }
        catch (OperationCanceledException)
        {
            if (!process.HasExited) process.Kill(entireProcessTree: true);
            await process.WaitForExitAsync();
            throw new TimeoutException($"SafeHouse did not finish its {game.Region} diagnostic snapshot.");
        }
        var logs = await output + await errors;
        if (process.ExitCode != 0 || !File.Exists(screenshot))
            throw new InvalidOperationException($"{game.Region}: SafeHouse exited with code {process.ExitCode}. {logs}");
        using var imageFile = File.OpenRead(screenshot);
        var image = BitmapFrame.Create(imageFile, BitmapCreateOptions.PreservePixelFormat, BitmapCacheOption.OnLoad);
        if (image is not { PixelWidth: 1200, PixelHeight: 720 })
            throw new InvalidOperationException("The runtime returned an invalid screenshot.");
        return logs;
    }
}
