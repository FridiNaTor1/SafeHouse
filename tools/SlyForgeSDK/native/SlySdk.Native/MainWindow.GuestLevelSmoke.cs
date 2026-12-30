using System.IO;
using System.IO.Compression;
using System.Text.Json;
using System.Text.Json.Nodes;

namespace SlySdk.Native;

public partial class MainWindow
{
    // Use a clean copy of the real brush fixture, including its project-only templates.
    private async Task SmokeGuestLevel(string output, string source)
    {
        bool usa = Environment.GetCommandLineArgs().Contains("--usa");
        Run(usa ? "language-nl" : "language-en");
        var game = installedGames.Single(item => item.Region == (usa ? "USA" : "Europe"));
        var other = installedGames.FirstOrDefault(item => item.Region != game.Region);
        UseInstallation(game);
        recoveryFolder = Path.Combine(output, "drafts");
        var cave = game.Worlds.Single(item => item.Code == "o_cave_a");
        var original = ProjectArchive.FileHash(source);
        var pattern = ProjectArchive.Load(source);
        var copy = Path.Combine(output, "Project", "Lanterns.slyn");
        var stock = SafeHouseNativeWorldProject.Read(pattern, game, cave).Single().Parts.Single();
        var installed = Path.Combine(game.DataDirectory, stock.Key);
        var stockHash = ProjectArchive.FileHash(installed);
        Open(CreateGuestLevelCopy(pattern, game, copy));
        var archive = project ?? throw new InvalidOperationException("Failed to open the C++ level project.");
        var ws = guestWorkspace ?? throw new InvalidOperationException("Expected a writable C++ checkout.");
        if (archive.ReadText(GuestWorkspace.CppMain).Trim() != BlankCpp.Trim() ||
            archive.Entries.ContainsKey("src/message.cpp") || archive.Entries.ContainsKey("include/message.hpp"))
            throw new InvalidOperationException("Converting a level to C++ added unrelated sample behaviour.");
        if (archive.Regions.Single() != game.Region || sourcePath != "src/main.cpp" || CodeEditor.IsReadOnly ||
            !LevelBoundTest || PreferFreeRoam || DefaultModPlaytestWorld(game) != cave || !GameToolbarButton.IsEnabled ||
            ModTestWorldButton.IsEnabled || GuestReloadButton.IsEnabled || FreeRoamMenu.IsEnabled ||
            SafeHouseNativeWorldProject.PrefabCount(archive, game, cave) != 1)
            throw new InvalidOperationException("The level did not control the C++ project destination.");
        var both = archive.Snapshot();
        both.Manifest["regions"] = new JsonArray("Europe", "USA");
        if (!GuestEditionMatches(both, game) || other != null && GuestEditionMatches(both, other))
            throw new InvalidOperationException("Mixed-region project ignored the saved level edition.");

        Show("worlds");
        var shot = Path.Combine(output, "edit.png");
        OpenWorldSelection(cave, $"select:33726;opt:160=252,240,200;opt:161=45;wait:8;shot:{shot}");
        var session = nativeWorldSession ?? throw new InvalidOperationException("The C++ project lost the editor.");
        var f5 = Directory.CreateDirectory(Path.Combine(output, "f5")).FullName;
        var package = ws.Safe("dist/lanterns.sly3mod");
        try
        {
            await WaitForNativeWorld(session, () => session.Ready && session.RuntimeDirty && File.Exists(shot), TimeSpan.FromSeconds(110));
            RequireSdkEditorWindow(session, dataOnly: false);
            Run("guestMain");
            if (!session.RuntimeDirty || guestWorkspace != ws || project != archive)
                throw new InvalidOperationException("Navigation replaced the dirty level or C++ workspace.");
            CodeEditor.Text += "\n// Level edit regression\n";
            await SendPlaytestShortcut(f5);
            if (!File.Exists(package) || session.Dirty || modified)
                throw new InvalidOperationException("F5 missed the dirty level. " + Status.Text);
        }
        finally
        {
            var closing = nativeWorldTask;
            StopNativeWorld();
            await closing.WaitAsync(TimeSpan.FromSeconds(20));
        }
        var info = GuestLibrary.Inspect(package);
        var saved = ProjectArchive.Load(copy);
        var edited = SafeHouseNativeWorldProject.Read(saved, game, cave).Single().Parts[stock.Key];
        var colour = new[] { 252f, 240f, 200f }.SelectMany(BitConverter.GetBytes).ToArray();
        if (edited.AsSpan().SequenceEqual(stock.Value) || edited.AsSpan().IndexOf(colour) < 0 ||
            !saved.ReadText("src/main.cpp").Contains("Level edit regression") ||
            SafeHouseNativeWorldProject.PrefabCount(saved, game, cave) != 1 ||
            info.LevelParts.Single().Path != stock.Key || info.Permissions.Last() != GuestLevelParts.Permission ||
            info.Regions.Single() != game.Region)
            throw new InvalidOperationException("The build omitted level data, C++ changes, authoring groups or the grant.");
        using (var zip = ZipFile.OpenRead(package))
        {
            if (zip.Entries.Count != 3 || zip.GetEntry("mod.json") == null ||
                zip.GetEntry(GuestBuild.Module) is not { Length: > 8 } || zip.GetEntry("files/" + stock.Key) is not { } entry)
                throw new InvalidDataException("A mixed package must contain only the manifest, module and baked object data.");
            using var contents = new MemoryStream();
            using (var read = entry.Open()) read.CopyTo(contents);
            if (!contents.ToArray().AsSpan().SequenceEqual(edited))
                throw new InvalidDataException("Objects.bin differs from the saved editor data.");
        }
        try
        {
            GuestReload.ValidateCandidate(info, game.Region);
            throw new InvalidOperationException("Live reload accepted level parts.");
        }
        catch (InvalidDataException error) when (error.Message.Contains("F5")) { }
        CheckRun(f5);
        Open(copy);
        Show("overview");
        if (!OverviewPane.BuildPayload.Text.Contains(GuestLevelParts.Permission) ||
            !OverviewPane.BuildPayload.Text.Contains(cave.Code) || DefaultModPlaytestWorld(game) != cave)
            throw new InvalidOperationException("The reopened overview lost the level binding or permission.");
        await Capture(Path.Combine(output, "overview.png"));

        var library = Directory.CreateDirectory(Path.Combine(output, "Mods")).FullName;
        var review = new GuestLibraryWindow(this, T, game.Region);
        review.Show();
        try
        {
            // A loose replacement in a different scratch library must block this package before activation.
            var occupied = Directory.CreateDirectory(Path.Combine(output, "Overlaps")).FullName;
            var overlap = Path.Combine(occupied, stock.Key);
            Directory.CreateDirectory(Path.GetDirectoryName(overlap)!);
            File.WriteAllText(overlap, "conflict fixture");
            await review.LoadFolder(occupied);
            await review.Review(package);
            await CaptureLibraryWindow(review, output, "overlap");
            if (!review.Blockers.IsVisible || review.Blockers.Text.Length == 0 || review.Launch.IsEnabled)
                throw new InvalidOperationException("The level overlap was absent from package review. " + review.Feedback.Text +
                    " · " + review.Blockers.Text);
            await review.LoadFolder(library);
            await review.Review(package);
            await CaptureLibraryWindow(review, output, "review");
            if (!review.Install.IsEnabled || !review.Install.IsVisible || review.Blockers.IsVisible ||
                review.Fingerprint.Text != info.Digest || !review.Rights.Text.Contains(GuestLevelParts.Permission) ||
                !review.Rights.Text.Contains(cave.Code))
                throw new InvalidOperationException("Invalid package review. " + review.Feedback.Text);
            await review.Apply(review.Install);
            review.UpdateLayout();
            if (review.Launch.IsEnabled || !review.Grant.IsVisible || !review.Grant.IsEnabled)
                throw new InvalidOperationException("Expected a disabled level mod waiting for permission.");
            await review.Apply(review.Grant);
            if (!review.Launch.IsEnabled || review.Launch.Content is not System.Windows.Controls.TextBlock caption ||
                !caption.Text.Contains(cave.Code) ||
                review.Launch.ToolTip?.ToString()?.Contains(cave.Code) != true ||
                review.TargetRegion != game.Region)
                throw new InvalidOperationException("Mod library launch lost the level or region.");
            review.Width = 680;
            review.Height = 460;
            review.FontSize = 15;
            await CaptureLibraryWindow(review, output, "active-compact");
        }
        finally { review.Close(); }
        var libraryTest = Directory.CreateDirectory(Path.Combine(output, "library")).FullName;
        await StartLibraryPlaytest(library, game.Region, libraryTest);
        CheckRun(libraryTest);
        if (ProjectArchive.FileHash(source) != original || ProjectArchive.FileHash(installed) != stockHash)
            throw new InvalidOperationException("The source project or game data changed.");
        File.WriteAllText(Path.Combine(output, "guest-level-pass.json"), JsonSerializer.Serialize(new
        {
            game.Region, cave.Code, cave.Record, count = 3725, info.Permissions, info.LevelParts, info.Digest,
            sourceHash = original, stockHash, bakedHash = GuestWorkspace.Hash(edited), packageHash = ProjectArchive.FileHash(package)
        }, new JsonSerializerOptions { WriteIndented = true }));

        void CheckRun(string path)
        {
            var args = File.ReadAllLines(Path.Combine(path, "arguments.txt"));
            var log = File.ReadAllLines(Path.Combine(path, "game.log"));
            var world = Array.IndexOf(args, "--world");
            var mods = Array.IndexOf(args, "--mods");
            if (world < 0 || args[world + 1] != "11" || mods < 0 || Directory.Exists(args[mods + 1]) ||
                args.Any(arg => arg is "--no-mod-packages" or "--mod-package" or "--mod-free-roam" or "--mod-test-world" or "--guest-library") ||
                !log.Any(s => s.StartsWith($"sly-runtime: active {info.Id} ")) ||
                !log.Any(s => s.Contains($"approved level part {info.Id} world {cave.Record} {stock.Key}")) ||
                !log.Any(s => s.Contains($"applied 1 level parts to {info.LevelParts.Single().Index}")) ||
                !log.Any(s => s.Contains("world 11 o_cave_a loaded") && s.Contains("3725 objects")) ||
                log.Any(s => s.Contains("quarantined") || s.Contains("guest rejected")) ||
                !File.Exists(Path.Combine(path, "flight.png")))
                throw new InvalidOperationException("No combined level and WASM activation in an isolated profile. See " + path);
        }
    }
}
