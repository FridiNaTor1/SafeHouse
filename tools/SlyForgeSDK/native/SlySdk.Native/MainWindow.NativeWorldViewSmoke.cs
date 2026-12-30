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
    private async Task SmokeSceneTools(string output, string edition)
    {
        static string? ReadMarker(NativeWorldSession session, string name) => ReadNativeIndicator(session.Link(name));
        Run(edition == "Europe" ? "language-en" : "language-nl");
        var game = installedGames.Single(item => item.Region == edition) with { RuntimePath = null };
        UseInstallation(game);
        Width = edition == "Europe" ? 1660 : 1130;
        Height = edition == "Europe" ? 950 : 725;
        StartProject("Scene tools", "SlyForge", demo: false, includeSourceExamples: false);
        Run("worlds");
        var level = game.Worlds.Single(item => item.Code == "m_ext");
        var commands = $"dock:1;tab:create;wait:8;shot:{output}/place.png;palette:guards;wait:4;shot:{output}/guards.png;tab:lighting;wait:5;shot:{output}/lights.png;select:8683;wait:4;shot:{output}/lamp.png;tab:water;wait:6;shot:{output}/water.png;dock:0;wait:3;shot:{output}/scene.png";
        OpenWorldSelection(level, preferEditor: true);
        var cancelled = nativeWorldSession ?? throw new InvalidOperationException("The level did not start loading.");
        await WaitForNativeWorld(cancelled, () => cancelled.Execution != null, TimeSpan.FromSeconds(110));
        UpdateLayout();
        if (!WorldLoadingPanel.IsVisible || !WorldLoadingLevel.Text.Contains(level.Code) || !CancelWorldLoading.IsVisible ||
            IsWindowVisible(WorldEditorSurface.Handle) || WorldEditorSurface.IsVisible ||
            !GetClientRect(WorldEditorSurface.Handle, out var prepared) || prepared.Right < 320 || prepared.Bottom < 180)
            throw new InvalidOperationException($"Expected a hidden, full-sized viewport and visible loading controls ({WorldEditorSurface.ActualWidth} x {WorldEditorSurface.ActualHeight}).");
        var dpi = VisualTreeHelper.GetDpi(Shell);
        var image = new RenderTargetBitmap((int)Math.Ceiling(Shell.ActualWidth * dpi.DpiScaleX),
            (int)Math.Ceiling(Shell.ActualHeight * dpi.DpiScaleY), dpi.PixelsPerInchX, dpi.PixelsPerInchY, PixelFormats.Pbgra32);
        image.Render(Shell);
        var encoder = new PngBitmapEncoder();
        encoder.Frames.Add(BitmapFrame.Create(image));
        using (var stream = File.Create(Path.Combine(output, "loading.png"))) encoder.Save(stream);
        CancelWorldLoading.RaiseEvent(new System.Windows.RoutedEventArgs(Button.ClickEvent));
        if (nativeWorldSession != null || activeWorld != null || WorldLoadingPanel.IsVisible || IsWindowVisible(WorldEditorSurface.Handle))
            throw new InvalidOperationException("Cancelling left the level attached.");
        OpenWorldSelection(level, commands);
        var session = nativeWorldSession ?? throw new InvalidOperationException("Could not reopen the level after cancelling.");
        if (session == cancelled || !WorldLoadingPanel.IsVisible || IsWindowVisible(WorldEditorSurface.Handle))
            throw new InvalidOperationException("The cancelled viewport was reused before the replacement frame was ready.");
        await WaitForNativeWorld(session, () =>
        {
            if (!session.Ready && (!WorldLoadingPanel.IsVisible || IsWindowVisible(WorldEditorSurface.Handle)))
                throw new InvalidOperationException("The level viewport became visible before the first frame.");
            return session.Ready && File.Exists(Path.Combine(output,"scene.png"));
        }, TimeSpan.FromSeconds(155));
        var child = RequireSdkEditorWindow(session);
        if (!IsWindowVisible(child) || !IsWindowVisible(WorldEditorSurface.Handle) || !WorldEditorSurface.IsVisible ||
            WorldLoadingPanel.IsVisible || cancelled.Ready || Directory.Exists(cancelled.Scratch.FullName))
            throw new InvalidOperationException("The first native frame did not replace the loading view cleanly.");
        File.WriteAllText(Path.Combine(output, "loading-pass.txt"), $"{edition} {level.Code} · hidden host {prepared.Right} x {prepared.Bottom} · cancelled and reopened · first frame shown");
        if (CompactLevel) LevelHeaderPanels.RaiseEvent(new System.Windows.RoutedEventArgs(Button.ClickEvent));
        await WaitForNativeWorld(session, () => ReadMarker(session, "canvas.txt") == "docked", TimeSpan.FromSeconds(12));
        Run("focus-editor");
        RunNativeWorldTool(session,"world-water");
        await WaitForNativeWorld(session, () => ReadMarker(session,"canvas.txt") == "full" && ReadMarker(session,"panel.txt") == "world-water",TimeSpan.FromSeconds(12));
        Run("focus-editor");
        await WaitForNativeWorld(session, () => ReadMarker(session,"canvas.txt") == "docked" && ReadMarker(session,"panel.txt") == "world-water",TimeSpan.FromSeconds(12));
        File.WriteAllText(Path.Combine(output,"scene-tools-pass.txt"),"m_ext: native module, tools, expanded and restored with water visible.");
    }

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
        var missions = await RequestNativeMissions(session, "list", 0, null, null, null);
        if (missions.Missions is not { Length: > 0 })
            throw new InvalidOperationException("The built-in mission workspace did not read any live Outback missions.");
        Run("browse-worlds");
        if (BrowserDock.IsVisible || gameLevelsTree is not { IsExpanded: true }
            || gameLevelsTree.Items.Count != pal.Worlds.Count)
            throw new InvalidOperationException("The level chooser is not in Project Explorer.");
        await WaitForNativeWorld(session, () => ReadMarker(session, "ui-language.txt") == "en", TimeSpan.FromSeconds(10));
        Run("language-nl");
        await WaitForNativeWorld(session, () => ReadMarker(session, "ui-language.txt") == "nl", TimeSpan.FromSeconds(10));
        if (RequireSdkEditorWindow(session) != child)
            throw new InvalidOperationException("Changing the SDK language replaced the open viewport.");
        var rotate = WorldEditorTools.Children.OfType<Button>().Single(button => (string)button.Tag == "rotate");
        rotate.RaiseEvent(new System.Windows.RoutedEventArgs(Button.ClickEvent));
        await WaitForNativeWorld(session, () => ReadMarker(session, "tool.txt") == "rotate", TimeSpan.FromSeconds(10));
        var place = WorldEditorTools.Children.OfType<Button>().Single(button => (string)button.Tag == "world-create");
        place.RaiseEvent(new System.Windows.RoutedEventArgs(Button.ClickEvent));
        await WaitForNativeWorld(session, () => ReadMarker(session, "panel.txt") == "world-create", TimeSpan.FromSeconds(10));
        Run("focus-editor");
        await WaitForNativeWorld(session, () => ReadMarker(session, "canvas.txt") == "full"
            && ReadMarker(session, "panel.txt") == "world-create", TimeSpan.FromSeconds(10));
        Run("focus-editor");
        await WaitForNativeWorld(session, () => ReadMarker(session, "canvas.txt") == "docked"
            && ReadMarker(session, "panel.txt") == "world-create", TimeSpan.FromSeconds(10));
        if (RequireSdkEditorWindow(session) != child)
            throw new InvalidOperationException("The level viewport restarted while toggling focus.");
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
        var usaLevel = gameLevelsTree?.Items.OfType<TreeViewItem>().Single(item => Equals(item.Tag, usaCave))
            ?? throw new InvalidOperationException("The selected USA edition has no Cave entry in Project Explorer.");
        usaLevel.IsSelected = true;
        var usaSession = nativeWorldSession ?? throw new InvalidOperationException("Selecting a level in Project Explorer did not open the editor.");
        await WaitForNativeWorld(usaSession, () => usaSession.Ready, TimeSpan.FromSeconds(110));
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
        await SmokeWorldObjectBrowser(output, pal, usa);
        File.WriteAllText(Path.Combine(output, "native-world-view-pass.txt"),
            "PASS · PAL → USA → PAL in the SDK process with no linked executable · live missions in SlyForge · live English/Dutch · WPF gizmo and Place toolbars · full viewport focus preserves docks · search preserves edits · tabs reuse viewport · duplicate and recolour a real Cave light · saved edits restored · original logo · .slyn/.sly3mod with cover · game playtest · extraction unchanged · real v_canal object browser in both releases");

        static string ReadMarker(NativeWorldSession session, string name) =>
            File.Exists(session.Link(name)) ? File.ReadAllText(session.Link(name)).Trim() : "";
    }

    private async Task SmokeWorldObjectBrowser(string output, SafeHouseInstallations.Installation pal,
        SafeHouseInstallations.Installation usa)
    {
        Run("language-en");
        var width = Width;
        var height = Height;
        Width = 1280;
        Height = 720;
        try
        {
            foreach (var (game, targetOid) in new[] { (pal, 149400), (usa, 149392) })
            {
                UseInstallation(game);
                var world = game.Worlds.Single(item => item.Code == "v_canal");
                Run("worlds");
                DisplayWorld(world);
                Run("world-objects");
                await worldIndexTask;
                var groups = openWorld?.Groups ?? throw new InvalidOperationException("The canal object index is missing.");
                WorldGroups.SelectedItem = groups.Single(group => group.Index == 4);
                var proxies = WorldObjects.Items.OfType<WorldObjectRow>().ToArray();
                if (proxies is not [_, _, _, _] || proxies.Any(row => row.Object.ClassId != 0x08
                    || !row.Name.StartsWith("Canal tile slide right · Instance ", StringComparison.Ordinal))
                    || proxies.Select(row => row.Name).Distinct().Count() != 4)
                    throw new InvalidOperationException("The Canal slide group did not expose identifiable PROXY instances.");
                WorldObjects.SelectedItem = proxies[0];
                Run("language-nl");
                if (WorldObjects.SelectedItem is not WorldObjectRow translated || translated.Object.Oid != proxies[0].Object.Oid
                    || !translated.Name.Contains("Exemplaar ", StringComparison.Ordinal)
                    || !Equals(WorldShowObject3D.Content, "Open 3D-editor") || WorldEditFields.IsVisible)
                    throw new InvalidOperationException("Switching language lost the selected instance or the shared OID action.");
                Run("language-en");
                if (game == pal) await Capture(Path.Combine(output, "canal-proxy-instances-1280.png"));
                var console = Shell.RowDefinitions[4].Height;
                WorldShowObject3D.RaiseEvent(new System.Windows.RoutedEventArgs(Button.ClickEvent));
                var session = nativeWorldSession ?? throw new InvalidOperationException("The shared PROXY did not open the editor.");
                await WaitForNativeWorld(session, () => session.Ready, TimeSpan.FromSeconds(110));
                var viewport = RequireSdkEditorWindow(session);
                await SmokeLiveSceneHierarchy(output, session);
                Run("world-objects");
                if (Shell.RowDefinitions[4].Height != console || !OutputWorkspace.IsVisible)
                    throw new InvalidOperationException("Returning to objects did not restore the normal output panel.");
                if ((WorldObjects.SelectedItem as WorldObjectRow)?.Object.Oid != proxies[0].Object.Oid)
                    throw new InvalidOperationException("Returning to Objects lost the selected instance.");

                WorldObjectQuery.Text = targetOid.ToString(CultureInfo.InvariantCulture);
                WorldObjects.SelectedItem = WorldObjects.Items.OfType<WorldObjectRow>().Single(row => row.Object.Oid == targetOid);
                if (!Equals(WorldShowObject3D.Content, "Show in 3D") || !InspectorDetails.Text.Contains($"OID {targetOid}"))
                    throw new InvalidOperationException("Searching by a unique object ID did not expose the selected record.");
                var unblockFocus = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
                session.Commands = unblockFocus.Task;
                WorldShowObject3D.RaiseEvent(new System.Windows.RoutedEventArgs(Button.ClickEvent));
                var focusQueued = session.Commands != unblockFocus.Task;
                unblockFocus.SetResult();
                if (!focusQueued || RequireSdkEditorWindow(session) != viewport)
                    throw new InvalidOperationException("The unique PROXY did not queue focus in the same viewport.");
                await session.Commands.WaitAsync(TimeSpan.FromSeconds(15));
                await WaitForNativeWorld(session, () => !File.Exists(session.Link("action.txt")), TimeSpan.FromSeconds(15));

                Run("world-objects");
                WorldObjectQuery.Clear();
                WorldGroups.SelectedItem = groups.Single(group => group.Index == 5);
                var sky = WorldObjects.Items.OfType<WorldObjectRow>().ToArray();
                if (sky.Length != 2 || sky.Any(row => row.Object.ClassId != 0x6E)
                    || !sky.Select(row => row.Object.Oid).ToHashSet().SetEquals([43391, 43386]))
                    throw new InvalidOperationException("The SKY records are missing or grouped incorrectly.");
                WorldObjects.SelectedItem = sky.Single(row => row.Object.Oid == 43386);
                if (!Equals(WorldShowObject3D.Content, "View sky") || !InspectorDetails.Text.Contains("OID 43386")
                    || WorldEditFields.IsVisible)
                    throw new InvalidOperationException("Choosing the second SKY record did not show its exact metadata.");
                if (game == pal) await Capture(Path.Combine(output, "canal-sky-dome-1280.png"));
                var previous = session.Commands;
                WorldShowObject3D.RaiseEvent(new System.Windows.RoutedEventArgs(Button.ClickEvent));
                if (nativeWorldSession != session || RequireSdkEditorWindow(session) != viewport
                    || session.Commands != previous || session.Dirty)
                    throw new InvalidOperationException("Viewing the sky replaced or edited the active original world.");
                Run("world-objects");
                if ((WorldObjects.SelectedItem as WorldObjectRow)?.Object.Oid != 43386)
                    throw new InvalidOperationException("Returning from the level lost the selected SKY record.");
                await SmokeLevelPlacement(output, session);
                var closed = nativeWorldTask;
                StopNativeWorld();
                await closed.WaitAsync(TimeSpan.FromSeconds(15));
            }
        }
        finally
        {
            Width = width;
            Height = height;
        }
    }

    private nint RequireSdkEditorWindow(NativeWorldSession session, bool dataOnly = true)
    {
        if (!long.TryParse(File.ReadAllText(session.Link("ready.txt")).Trim(), NumberStyles.None, CultureInfo.InvariantCulture, out var handle))
            throw new InvalidOperationException("The editor did not return a Win32 child handle.");
        var child = new IntPtr(handle);
        if (GetParent(child) != WorldEditorSurface.Handle || GetWindowThreadProcessId(child, out uint process) == 0
            || process != Environment.ProcessId || !LiveWorldVisible)
            throw new InvalidOperationException("The World Editor is not running inside the SDK.");
        if (dataOnly && session.Game.RuntimePath is not null)
            throw new InvalidOperationException("Expected only extracted data for this editor check.");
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
                "--editor-size", FormattableString.Invariant($"{width}x{height}"), "--editor-hidden", "--editor-do", "quit" })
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
    [return: MarshalAs(UnmanagedType.Bool)]
    private static extern bool IsWindowVisible(nint window);

    [DllImport("user32.dll")]
    private static extern uint GetWindowThreadProcessId(nint window, out uint process);

    [DllImport("user32.dll")]
    [return: MarshalAs(UnmanagedType.Bool)]
    private static extern bool GetClientRect(nint window, out ClientRect bounds);

    [StructLayout(LayoutKind.Sequential)]
    private struct ClientRect { internal int Left, Top, Right, Bottom; }
}
