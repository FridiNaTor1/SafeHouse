using System.Diagnostics;
using System.Globalization;
using System.IO;
using System.IO.Compression;
using System.Runtime.InteropServices;
using System.Security.Cryptography;
using System.Windows.Controls;
using System.Windows.Media;
using System.Windows.Media.Imaging;
using System.Windows.Threading;

namespace SlySdk.Native;

public partial class MainWindow
{
    private async Task SmokeNativeWorldView(string output, string executable)
    {
        Run("language-en");
        var pal = installedGames.Single(game => game.Region == "Europe") with { RuntimePath = null };
        var usa = installedGames.Single(game => game.Region == "USA") with { RuntimePath = null };
        var cave = pal.Worlds.Single(world => world.Code == "o_cave_a");
        const string part = "Worlds/o_cave_a/World/166 o_cave_a/Objects.bin";
        var original = Path.Combine(pal.DataDirectory, part);
        var originalBytes = File.ReadAllBytes(original);
        var hash = SHA256.HashData(originalBytes);
        var authoredColour = new[] { 252f, 240f, 200f }.SelectMany(BitConverter.GetBytes).ToArray();
        UseInstallation(pal);
        StartProject("Outback Lanterns", "SlyForge SDK", demo: false, includeSourceExamples: false);
        project!.UpdateMetadata(project.Name, project.Author, "1.0.0",
            "Adds a violet accent light beside an existing lamp in the Outback cave.", null, "world");
        Run("worlds");
        if (activeWorld is not null || nativeWorldSession is not null || worldRender is not null)
            throw new InvalidOperationException("Opening the level list started a level without a selection.");
        var imagePath = Path.Combine(output, "outback-cave-live-editor.png");
        var opening = Stopwatch.StartNew();
        OpenWorldSelection(cave, $"select:33726;dup;opt:160=252,240,200;opt:161=45;shot:{imagePath}");
        var session = nativeWorldSession!;
        await WaitForNativeWorld(session, () => session.Ready, TimeSpan.FromSeconds(110));
        opening.Stop();
        await WaitForNativeWorld(session, () => session.Dirty && File.Exists(imagePath), TimeSpan.FromSeconds(30));
        var child = RequireSdkEditorWindow(session);
        if (BrowserDock.IsVisible) throw new InvalidOperationException("The level chooser still covers the editing workspace.");
        if (openWorld is not null || worldRender is not null || !worldIndexTask.IsCompleted)
            throw new InvalidOperationException("The 3D viewport started a redundant index or screenshot renderer.");
        GetClientRect(child, out var client);
        Run("browse-worlds");
        if (BrowserDock.Visibility != System.Windows.Visibility.Visible)
            throw new InvalidOperationException("The level chooser cannot be opened from the workspace.");
        await WaitForNativeWorld(session, () => ReadMarker(session, "ui-language.txt") == "en", TimeSpan.FromSeconds(10));
        Run("language-nl");
        await WaitForNativeWorld(session, () => ReadMarker(session, "ui-language.txt") == "nl", TimeSpan.FromSeconds(10));
        if (RequireSdkEditorWindow(session) != child)
            throw new InvalidOperationException("Changing the SDK language replaced the open viewport.");
        var rotate = WorldEditorTools.Children.OfType<Button>().Single(button => (string)button.Tag == "rotate");
        rotate.RaiseEvent(new System.Windows.RoutedEventArgs(Button.ClickEvent));
        await WaitForNativeWorld(session, () => ReadMarker(session, "tool.txt") == "rotate", TimeSpan.FromSeconds(10));
        BrowserQuery.Text = "does-not-match-a-world";
        if (BrowserRows.Items.Count != 0 || nativeWorldSession != session || !session.Dirty)
            throw new InvalidOperationException("Filtering the level list closed the active editor or lost unsaved work.");
        BrowserQuery.Clear();
        var stopped = nativeWorldTask;
        Run("scripts");
        await Dispatcher.Yield(DispatcherPriority.ApplicationIdle);
        if (current != "scripts" || WorldLivePane.IsVisible || nativeWorldSession != session || !session.Dirty)
            throw new InvalidOperationException("Opening the script editor did not preserve the active world.");
        if (!await SaveNativeWorldEdits() || session.Dirty || !SafeHouseNativeWorldProject.HasSaved(project))
            throw new InvalidOperationException("The SDK did not capture the active world while the viewport was hidden.");
        var reopening = Stopwatch.StartNew();
        var level = activeLevelBranch ?? throw new InvalidOperationException("The open level is missing from the project tree.");
        level.Items.OfType<TreeViewItem>().Single(item => (string?)item.Tag == "world-live").IsSelected = true;
        await Dispatcher.Yield(DispatcherPriority.Loaded);
        reopening.Stop();
        if (current != "worlds" || !WorldLivePane.IsVisible || nativeWorldSession != session || RequireSdkEditorWindow(session) != child)
            throw new InvalidOperationException("Returning to the world started a second editor.");
        level.Items.OfType<TreeViewItem>().Single(item => (string?)item.Tag == "world-objects").IsSelected = true;
        await worldIndexTask;
        if (openWorld?.Code != cave.Code || !WorldContents.IsVisible || nativeWorldSession != session)
            throw new InvalidOperationException("The project tree did not reach the on-demand world objects.");
        Run("world-live");
        var archive = project!;
        var cover = SafeHouseModCover.Import(imagePath);
        archive.UpdateMetadata(archive.Name, archive.Author, archive.Version, archive.Description,
            new ProjectArchive.CoverChange(SafeHouseModCover.ProjectPath(cover), cover), category: "world");
        var source = Path.Combine(output, "Outback Lanterns.slyn");
        WriteProject(source, false);
        var snapshots = SafeHouseNativeWorldProject.Read(ProjectArchive.Load(source), pal, cave);
        if (snapshots is not [{ Parts: var parts }] || !parts.TryGetValue(part, out var updated)
            || updated.Length <= originalBytes.Length || updated.AsSpan().IndexOf(authoredColour) < 0
            || originalBytes.AsSpan().IndexOf(authoredColour) >= 0)
            throw new InvalidOperationException("The duplicated Cave light and its new colour were not persisted in the portable project.");

        Run("overview");
        await Capture(Path.Combine(output, "project-overview.png"));
        if (OverviewPane.FindName("HeroMark") is not Border
            { Background: ImageBrush { ImageSource: BitmapSource { PixelWidth: 1672, PixelHeight: 941 } } })
            throw new InvalidOperationException("The project header lost the supplied SlyForge logo.");
        Width = 1110;
        Height = 720;
        await Capture(Path.Combine(output, "project-overview-compact.png"));
        UseInstallation(usa);
        if (activeInstallation != usa) throw new InvalidOperationException("The SDK did not activate USA after saving PAL.");
        await stopped.WaitAsync(TimeSpan.FromSeconds(15));
        var usaCave = usa.Worlds.Single(item => item.Code == cave.Code);
        Run("worlds");
        var usaImage = Path.Combine(output, "outback-cave-usa-editor.png");
        OpenWorldSelection(usaCave, $"shot:{usaImage}");
        var usaSession = nativeWorldSession!;
        await WaitForNativeWorld(usaSession, () => usaSession.Ready && File.Exists(usaImage), TimeSpan.FromSeconds(110));
        RequireSdkEditorWindow(usaSession);

        UseInstallation(pal);
        if (activeInstallation != pal) throw new InvalidOperationException("Browsing an unmodified USA level prevented returning to PAL.");
        var reopenedImage = Path.Combine(output, "outback-cave-reopened.png");
        OpenWorldSelection(cave, $"select:33726;shot:{reopenedImage}");
        var reopened = nativeWorldSession!;
        await WaitForNativeWorld(reopened, () => reopened.Ready && File.Exists(reopenedImage), TimeSpan.FromSeconds(110));
        RequireSdkEditorWindow(reopened);
        if (!File.ReadAllBytes(Path.Combine(reopened.ProjectDirectory, "files", part)).AsSpan().SequenceEqual(updated))
            throw new InvalidOperationException("Returning to PAL failed to restore the saved original-world changes.");
        var closed = nativeWorldTask;
        StopNativeWorld();
        await closed.WaitAsync(TimeSpan.FromSeconds(15));
        var runtime = pal with { RuntimePath = executable };
        var standalone = await MeasureStandaloneEditor(runtime, cave, client.Right, client.Bottom);
        File.WriteAllText(Path.Combine(output, "native-world-load-ms.txt"),
            $"PAL {cave.Code} · {client.Right}x{client.Bottom} viewport\n" +
            $"SDK selection to rendered frame (in-process DLL): {opening.ElapsedMilliseconds} ms\n" +
            $"Return from Scripts to the same editor: {reopening.ElapsedMilliseconds} ms\n" +
            $"Standalone editor from the same sources, measured after SDK runs: {standalone} ms\n");
        var package = Path.Combine(output, "Outback Lanterns.sly3mod");
        await SafeHouseWorldMods.Build(pal, [], archive.Manifest, new Dictionary<string, byte[]>(), package, cover: cover, nativeWorlds: snapshots);
        var packed = Directory.CreateTempSubdirectory("sly-sdk-playtest-");
        try
        {
            ZipFile.ExtractToDirectory(package, packed.FullName);
            var image = await SafeHouseWorldPreview.Render(runtime, cave, CancellationToken.None, packed.FullName);
            var encoder = new PngBitmapEncoder();
            encoder.Frames.Add(BitmapFrame.Create(image));
            using var png = File.Create(Path.Combine(output, "outback-cave-playtest.png"));
            encoder.Save(png);
        }
        finally { SafeHousePlaytest.RemoveSession(packed); }
        if (!SHA256.HashData(File.ReadAllBytes(original)).AsSpan().SequenceEqual(hash))
            throw new InvalidOperationException("The original Cave object part changed.");
        File.WriteAllText(Path.Combine(output, "native-world-view-pass.txt"),
            "PASS · PAL → USA → PAL in the SDK process with no linked executable · live English/Dutch · WPF gizmo toolbar · search preserves edits · tabs reuse viewport · duplicate and recolour a real Cave light · saved edits restored · original logo · .slyn/.sly3mod with cover · game playtest · extraction unchanged");

        static string ReadMarker(NativeWorldSession session, string name) =>
            File.Exists(session.Link(name)) ? File.ReadAllText(session.Link(name)).Trim() : "";
    }

    private nint RequireSdkEditorWindow(NativeWorldSession session)
    {
        if (!long.TryParse(File.ReadAllText(session.Link("ready.txt")).Trim(), NumberStyles.None, CultureInfo.InvariantCulture, out var handle))
            throw new InvalidOperationException("The editor did not return a Win32 child handle.");
        var child = new IntPtr(handle);
        if (GetParent(child) != WorldEditorSurface.Handle || GetWindowThreadProcessId(child, out uint process) == 0
            || process != Environment.ProcessId || !LiveWorldVisible || session.Game.RuntimePath is not null)
            throw new InvalidOperationException("The World Editor is not running inside the SDK with only extracted data.");
        return child;
    }

    private static async Task<long> MeasureStandaloneEditor(SafeHouseInstallations.Installation game,
        SafeHouseInstallations.World world, int width, int height)
    {
        var scratch = Directory.CreateTempSubdirectory("sly-sdk-playtest-");
        try
        {
            var start = SafeHousePlaytest.Prepare(game, null, scratch, null, new Dictionary<string, byte[]>());
            foreach (var argument in new[] { "--editor", world.Record.ToString(CultureInfo.InvariantCulture),
                "--editor-size", FormattableString.Invariant($"{width}x{height}"), "--editor-do", "quit" })
                start.ArgumentList.Add(argument);
            start.Environment["CANE_GL_PRESENT"] = "native";
            start.Environment["SLY2N_EDFRAMES"] = "1";
            using var timeout = new CancellationTokenSource(TimeSpan.FromSeconds(110));
            var timer = Stopwatch.StartNew();
            using var runtime = Process.Start(start) ?? throw new InvalidOperationException("SafeHouse did not start.");
            var output = SafeHousePlaytest.ReadOutput(runtime.StandardOutput);
            try
            {
                string? line;
                while ((line = await runtime.StandardError.ReadLineAsync(timeout.Token)) is not null)
                    if (line.StartsWith("editor frame ", StringComparison.Ordinal))
                    {
                        timer.Stop();
                        await runtime.WaitForExitAsync(timeout.Token);
                        if (runtime.ExitCode != 0) break;
                        return timer.ElapsedMilliseconds;
                    }
                throw new InvalidOperationException("The standalone editor did not render a frame.");
            }
            finally
            {
                if (!runtime.HasExited) runtime.Kill();
                await runtime.WaitForExitAsync();
                await output;
            }
        }
        finally { SafeHousePlaytest.RemoveSession(scratch); }
    }

    [DllImport("user32.dll")]
    private static extern nint GetParent(nint window);

    [DllImport("user32.dll")]
    private static extern uint GetWindowThreadProcessId(nint window, out uint process);

    [DllImport("user32.dll")]
    [return: MarshalAs(UnmanagedType.Bool)]
    private static extern bool GetClientRect(nint window, out ClientRect bounds);

    [StructLayout(LayoutKind.Sequential)]
    private struct ClientRect { internal int Left, Top, Right, Bottom; }
}
