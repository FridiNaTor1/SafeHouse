using System.IO;
using System.Text.Json;
using System.Text.Json.Nodes;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Media;
using System.Windows.Media.Imaging;

namespace SlySdk.Native;

public partial class MainWindow
{
    private int liveReviews;
    private readonly List<GuestReload.Result> liveReplies = [];
    private bool liveAssetProof;
    private const string LiveTile = "files/assets/mod/tile.png";
    private const string TileMessage = "PNG 48x32 decoded";

    // All command imports run on update. A guest undergoing validation cannot
    // issue commands until its replacement transaction actually commits.
    private static ProjectArchive LivePngProject()
    {
        var archive = GuestWorkspace.CreateStarter("reload");
        var manifest = JsonNode.Parse(archive.ReadText(GuestWorkspace.Manifest))!.AsObject();
        manifest["permissions"] = new JsonArray("runtime.basic", "hud.write", "assets.read", "assets.write");
        manifest["assets"] = new JsonObject { ["tile"] = "png" };
        archive.SetText(GuestWorkspace.Manifest, manifest.ToJsonString());
        archive.Entries[LiveTile] = CreateBeginnerTilePng();
        const string update = "void sly_mod_update(float seconds) {}";
        var main = archive.ReadText(GuestWorkspace.CppMain);
        if (!main.Contains(update)) throw new InvalidDataException("Missing C++ starter update.");
        archive.SetText(GuestWorkspace.CppMain, main.Replace(update, $$"""
            #include <sly/assets.h>
            static sly::assets::Handle tile;
            static bool finished;
            void sly_mod_update(float) {
                if (finished) return;
                if (!tile) {
                    if (sly::assets::resolve("tile", sly::assets::Image, tile) != SLY_OK) return;
                    sly::command::Ticket ticket{};
                    if (sly::assets::request(tile, ticket) != SLY_OK) tile = 0;
                    return;
                }
                sly::assets::Info info{};
                if (sly::assets::getInfo(tile, info) != SLY_OK || !info.ready) return;
                finished = true;
                if (info.width == 128 && info.height == 128) sly::log(SLY_LOG_INFO, "live-tile 128x128 ready");
                else if (info.width == 48 && info.height == 32) {
                    sly::log(SLY_LOG_INFO, "live-tile 48x32 ready");
                    sly::hud::message("{{TileMessage}}");
                }
            }
            """));
        return archive;
    }

    private static byte[] UpdatedLiveTile()
    {
        var tile = new DrawingVisual();
        using (var c = tile.RenderOpen())
        {
            c.DrawRectangle(Brushes.MidnightBlue, null, new Rect(0,0,48,32));
            c.DrawEllipse(Brushes.Gold, null, new Point(24,16), 10,10);
        }
        var image = new RenderTargetBitmap(48,32,96,96,PixelFormats.Pbgra32);
        image.Render(tile);
        var png = new PngBitmapEncoder();
        png.Frames.Add(BitmapFrame.Create(image));
        using var buffer = new MemoryStream();
        png.Save(buffer);
        return buffer.ToArray();
    }

    private void ReviewSmokeBuild(LiveTestApproval dialog, GuestLibrary.Info info, string proof)
    {
        dialog.ShowActivated = false;
        dialog.ContentRendered += (_, _) =>
        {
            int number = ++liveReviews;
            string[] expected = liveAssetProof ? ["runtime.basic", "hud.write", "assets.read", "assets.write"] :
                ["runtime.basic", "hud.write"];
            if (info.Id != "reload" || dialog.Digest.Text != info.Digest ||
                !info.Permissions.SequenceEqual(expected) ||
                liveAssetProof && (!dialog.Note.Text.Contains(LiveTile) && number != 2 ||
                    number is 3 or 4 && !Equals(dialog.Approve.Content, "Reload package") ||
                    number == 5 && !Equals(dialog.Approve.Content, "Reload code")) ||
                !dialog.Approve.IsVisible || !dialog.Cancel.IsVisible)
            {
                dialog.Close();
                return;
            }
            CaptureValueForm(dialog, proof, $"approval-{number}.png");
            (number == 2 ? dialog.Cancel : dialog.Approve).RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
        };
    }

    private async Task SmokeLiveTest(string output, string manifest)
    {
        var installation = SafeHouseInstallations.Parse(manifest);
        installedGames = [installation];
        UseInstallation(installation);
        var selected = SafeHouseInstallations.GuestRuntime(installation);
        var runtime = selected.RuntimePath!;
        liveAssetProof = await SafeHousePlaytest.SupportsLiveAssets(selected);
        if (!liveAssetProof && Environment.GetCommandLineArgs().Contains("--require-live-assets"))
            throw new InvalidOperationException("The selected runtime did not prove private asset reload support.");
        var binary = GuestWorkspace.Hash(File.ReadAllBytes(runtime));
        var folder = Path.GetFullPath(Path.Combine(output, Guid.NewGuid().ToString("N")));
        var path = Path.Combine(folder, "Project", "reload.slyn");
        Open(liveAssetProof ? GuestWorkspace.CreateRecovered(LivePngProject(), path) : GuestWorkspace.Create(path));
        if (liveAssetProof) File.WriteAllBytes(Path.Combine(folder, "tile-before.png"), project!.Entries[LiveTile]);
        project!.Manifest["regions"] = new System.Text.Json.Nodes.JsonArray(installation.Region);
        UpdatePlaytestControls();
        Run("language-nl");
        Width = MinWidth;
        Height = MinHeight;
        FontSize = 16;
        UpdateLayout();
        if (OutputPane.EventTab.IsVisible || OutputPane.ProfileTab.IsVisible || GuestReloadButton.ToolTip == null ||
            GuestReloadButton.Content is not StackPanel { Children: [System.Windows.Shapes.Path { IsVisible:true }, ..] } ||
            !GuestReloadButton.IsVisible || !DevReloadMenu.IsEnabled || !GuestReloadButton.IsEnabled ||
            DevReloadMenu.Icon == null || !GameToolbarButton.IsEnabled)
            throw new InvalidOperationException("Missing live test action: " + GuestReloadButton.ToolTip);
        await Capture(Path.Combine(folder, "start-nl.png"));
        await PlaytestAsync(testWorld:true, inspect:true, liveReload:true, dependencyProof:folder);
        if (liveReviews == 0) throw new InvalidOperationException("Live test failed before initial approval: " + Status.Text);
        if (OutputPane.EventRefresh.IsEnabled || OutputPane.EventFollow.IsEnabled ||
            OutputPane.ProfileRefresh.IsEnabled || OutputPane.ProfileFollow.IsEnabled || OutputPane.ProfileSample == null ||
            OutputPane.EventHistory.Count(e => e.Kind.StartsWith("reload.")) != 3)
            throw new InvalidOperationException("Event history or disconnect state is incorrect.");
        OutputPane.EventTab.IsChecked = true;
        await Capture(Path.Combine(folder, "events-stopped-en.png"));
        if (playtestRunning || inspectorPid != null || liveTest != null || !GuestReloadButton.IsEnabled ||
            liveReviews != 5 || liveReplies.Count != 3 || lastInspection == null ||
            DevClient.Discover().Contains(lastInspection.Pid) || GuestWorkspace.Hash(File.ReadAllBytes(runtime)) != binary)
            throw new InvalidOperationException($"Live test did not finish cleanly ({liveReviews} reviews, {liveReplies.Count} replies).");
        var log = File.ReadAllText(Path.Combine(folder, "game.log"));
        var effects = new[] { "guest initialized, world 4, HUD 19 bytes",
            "reload reload applied at " + liveReplies[0].Frame + ", HUD 22 bytes",
            "reload reload rejected at " + liveReplies[1].Frame + $", HUD {(liveAssetProof ? TileMessage.Length : 22)} bytes",
            "reload reload applied at " + liveReplies[2].Frame + ", HUD 7 bytes",
            "guest stopped, HUD 0 bytes", "released reload" };
        int offset = 0;
        foreach (var effect in effects)
        {
            offset = log.IndexOf(effect, offset, StringComparison.Ordinal);
            if (offset < 0) throw new InvalidOperationException("Missing game effect: " + effect);
            offset += effect.Length;
        }
        if (log.Contains("quarantined") || log.Split("sly-runtime: reload reload ").Length != 4)
            throw new InvalidOperationException("Unexpected reload or guest failure.");
        var arguments = File.ReadAllLines(Path.Combine(folder, "arguments.txt"));
        if (arguments.Contains("--dev-reload-assets") != liveAssetProof)
            throw new InvalidOperationException("Runtime asset opt-in does not match the verified capability.");
        if (liveAssetProof)
        {
            var decoded = File.ReadLines(Path.Combine(folder, "game.log")).Where(line => line.Contains("live-tile ")).ToArray();
            if (decoded.Length != 3 || !decoded[0].EndsWith("live-tile 128x128 ready") ||
                decoded.Skip(1).Any(line => !line.EndsWith("live-tile 48x32 ready")))
                throw new InvalidOperationException("Missing live PNG decode evidence: " + string.Join(" / ", decoded));
            File.WriteAllText(Path.Combine(folder, "assets-reload-pass.json"), JsonSerializer.Serialize(new {
                decoded, rejectedHudBytes = TileMessage.Length, pid = lastInspection.Pid, lastInspection.WorldSerial,
                before = ProjectArchive.FileHash(Path.Combine(folder, "tile-before.png")),
                after = ProjectArchive.FileHash(Path.Combine(folder, "tile-after.png")), replies = liveReplies
            }));
        }
        File.WriteAllText(Path.Combine(folder, "runtime-sha256.txt"), binary);
        File.WriteAllText(Path.Combine(output, "dev-reload-pass.txt"), folder);
    }

    private async Task SmokeLiveChanges(LiveTest test, string proof)
    {
        UpdateLayout();
        if (lastInspection is not { World.Record:4, WorldSerial:>0, Frame:>0 } before ||
            !SupportsLiveReload(before) || before.Pid != test.Pid || OutputPane.CameraPanel.IsVisible ||
            !GuestReloadButton.IsEnabled || GuestReloadCaption.Text != "Herladen")
            throw new InvalidOperationException("Missing live connection: " + GuestReloadButton.ToolTip);
        OpenText("src/message.cpp");
        var source = CodeEditor.Text;
        await Capture(Path.Combine(proof, "connected-nl.png"));
        await SmokeEvents(before, proof);
        CodeEditor.AppendText("\nmissing_type broken;\n");
        if (await ClickReload() != null || lastValidationPassed != false || liveReviews != 1)
            throw new InvalidOperationException("Compile error offered a stale build.");
        Run("language-en");
        OpenText("src/message.cpp");
        CodeEditor.Text = source.Replace("Hello from SlyForge", "Reloaded in Test World");
        if (await ClickReload() != null || liveReviews != 2 || lastValidationPassed != true)
            throw new InvalidOperationException("Cancelled build was sent.");
        if (test.ReloadAssets != liveAssetProof)
            throw new InvalidOperationException("Live test capability changed during launch.");
        var initialTile = liveAssetProof ? project!.Entries[LiveTile] : [];
        var newTile = liveAssetProof ? UpdatedLiveTile() : [];
        if (liveAssetProof)
        {
            project!.Entries[LiveTile] = newTile;
            modified = true;
            WriteProject(test.Workspace.FileName, false);
            File.WriteAllBytes(Path.Combine(proof, "tile-after.png"), newTile);
        }
        OutputPane.EventTab.IsChecked = true;
        OpenLiveDevelopment();
        var panel = liveDevelopment!;
        try
        {
            for (int i = 0; i < 400 && !panel.View.Apply.IsEnabled && !panel.Failed; ++i)
                await Task.Delay(50, test.UntilExit);
            if (!panel.View.Apply.IsEnabled || panel.Last?.CodeInfo == null || !panel.View.Restart.IsEnabled)
                throw new InvalidOperationException("Live panel unavailable: " + panel.View.Description.Text + " " + panel.View.Error.Text);
            if (liveAssetProof && (!panel.View.CodeOnly.IsEnabled || panel.Last.Replacement == null ||
                !panel.View.Files.Text.Contains("48 × 32") || !panel.View.Apply.Content.Equals("Reload package…")))
                throw new InvalidOperationException("No reviewed PNG package available.");
            CaptureValueForm(panel.View, proof, "live-v1-connected-en.png");
            await Expect("applied", panel.View.Apply);
            panel.Tick();
            if (test.ConfirmedDigest != liveReplies[0].Digest || panel.View.Apply.IsEnabled ||
                liveAssetProof && test.ActiveAssets?[LiveTile].SequenceEqual(newTile) != true)
                throw new InvalidOperationException("The live panel did not recognize the confirmed digest.");
            CaptureValueForm(panel.View, proof, "live-v1-applied-en.png");
        }
        finally { panel.View.Close(); }
        await Capture(Path.Combine(proof, "applied-en.png"));
        if (liveAssetProof) project!.Entries[LiveTile] = initialTile;
        CodeEditor.Text = source.Replace("return sly::hud::message(\"Hello from SlyForge\");",
            "sly::hud::message(\"Must never appear\"); return 17;");
        await Expect("rejected");
        if (test.ConfirmedDigest != liveReplies[0].Digest ||
            liveAssetProof && test.ActiveAssets?[LiveTile].SequenceEqual(newTile) != true)
            throw new InvalidOperationException("The rejected package replaced the last confirmed digest.");
        CodeEditor.Text = source.Replace("Hello from SlyForge", "Working");
        OutputPane.ProfileTab.IsChecked = true;
        if (!liveAssetProof) await Expect("applied");
        else
        {
            WriteProject(test.Workspace.FileName, false);
            OpenLiveDevelopment();
            panel = liveDevelopment!;
            try
            {
                for (int i = 0; i < 400 && !panel.View.CodeOnly.IsEnabled && !panel.Failed; ++i)
                    await Task.Delay(50, test.UntilExit);
                if (!panel.View.CodeOnly.IsEnabled || panel.Last?.Replacement == null)
                    throw new InvalidOperationException("Code-only recovery unavailable: " + panel.View.Error.Text);
                await Expect("applied", panel.View.CodeOnly);
                panel.Tick();
                if (test.ActiveAssets?[LiveTile].SequenceEqual(newTile) != true || panel.View.CodeOnly.IsEnabled ||
                    !panel.View.Files.Text.Contains("pending") || !panel.View.Hint.Text.Contains("Only code") ||
                    !panel.View.Apply.IsEnabled || !File.ReadAllBytes(test.Workspace.Safe(LiveTile)).SequenceEqual(initialTile))
                    throw new InvalidOperationException("Code-only reload did not preserve the previously accepted PNG.");
                CaptureValueForm(panel.View, proof, "live-v1-code-only-en.png");
            }
            finally { panel.View.Close(); }
        }
        await ReadInspector(test.Pid, false, test.UntilExit);
        if (lastInspection is not { World.Record:4 } after || after.Frame < liveReplies[^1].Frame ||
            before.WorldSerial != after.WorldSerial || before.Pid != after.Pid ||
            liveReplies.Select(r => r.Digest).Append(test.Initial.Digest).Distinct().Count() != 4)
            throw new InvalidOperationException("Same-world recovery or package identity check failed.");
        File.WriteAllText(Path.Combine(proof, "receipts.json"), JsonSerializer.Serialize(new {
            test.Region, test.Pid, before.WorldSerial, initial = test.Initial.Digest, start = before.Frame,
            replies = liveReplies, events = OutputPane.EventHistory, end = after.Frame
        }));

        async Task<GuestReload.Result?> ClickReload(Button? panelAction = null)
        {
            test.UntilExit.ThrowIfCancellationRequested();
            var previous = test.Pending;
            if (!GuestReloadButton.IsEnabled || !DevReloadMenu.IsEnabled)
                throw new InvalidOperationException("Reload disabled: " + GuestReloadButton.ToolTip);
            (panelAction ?? GuestReloadButton).RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
            if (test.Pending == null || previous == test.Pending || GuestReloadButton.IsEnabled)
                throw new InvalidOperationException("Unexpected live reload action state.");
            return await test.Pending;
        }

        async Task Expect(string status, Button? panelAction = null)
        {
            var result = await ClickReload(panelAction);
            if (result?.Status != status || result.Frame <= before.Frame || !Status.Text.Contains(result.Digest))
                throw new InvalidOperationException($"Expected {status}: {Status.Text}");
            liveReplies.Add(result);
            await OutputPane.MonitorRead;
            if (liveReplies.Count == 3)
            {
                if (!OutputPane.ProfilePanel.IsVisible || OutputPane.ProfileSample is not { } latest ||
                    latest.Frame < result.Frame || latest.Mods is not [{ Active:true, ModId:"reload" }])
                    throw new InvalidOperationException("Live reload did not resume the profiler.");
                File.WriteAllText(Path.Combine(proof, "profile-recovery.json"), JsonSerializer.Serialize(latest));
                OutputPane.EventTab.IsChecked = true;
                await OutputPane.MonitorRead;
            }
            var changes = OutputPane.EventHistory.Where(e => e.Kind.StartsWith("reload.")).ToArray();
            if (!OutputPane.EventPanel.IsVisible || changes.Length != liveReplies.Count ||
                changes[^1].Kind != "reload." + status || changes[^1].Frame != result.Frame ||
                changes[^1].WorldSerial != before.WorldSerial || changes[^1].Record != 4 ||
                changes[^1].ModId != test.Initial.Id || OutputPane.EventHistory.Select(e => e.Sequence).Distinct().Count() != OutputPane.EventHistory.Count)
                throw new InvalidOperationException($"Reload event mismatch: {status}, {OutputPane.EventStatus.Text}.");
            OutputPane.EventQuery.Text = "reload.";
            if (OutputPane.EventList.Items.Count != liveReplies.Count) throw new InvalidOperationException("Reload event filter mismatch.");
            await Capture(Path.Combine(proof, $"events-{changes.Length}-{status}-en.png"));
            OutputPane.EventQuery.Clear();
        }
    }

    private async Task SmokeEvents(DevInspection state, string proof)
    {
        var dock = OutputPane;
        dock.EventTab.IsChecked = true;
        UpdateLayout();
        await dock.MonitorRead;
        UpdateLayout();
        if (!dock.EventPanel.IsVisible || !dock.EventPulse.IsVisible || dock.EventTab.ToolTip == null ||
            !dock.EventScope.Text.StartsWith($"PID {state.Pid} ") || !dock.EventRefresh.IsEnabled ||
            !dock.EventHistory.Any(e => e.Kind == "world.loaded" && e.WorldSerial == state.WorldSerial && e.Record == 4) ||
            !dock.EventHistory.Any(e => e.Kind == "mod.started" && e.ModId.Length > 0) ||
            dock.EventList.Items.Count != dock.EventHistory.Count)
            throw new InvalidOperationException($"Missing Test World events: {dock.EventScope.Text} {dock.EventStatus.Text}.");
        foreach (var control in new FrameworkElement[] { dock.EventTab, dock.EventRefresh, dock.EventClear,
            dock.EventFollow, dock.EventQuery, dock.EventStatus, dock.EventScope, GuestReloadButton })
        {
            var bounds = control.TransformToAncestor(this).TransformBounds(new Rect(control.RenderSize));
            if (!control.IsVisible || control.ActualHeight <= 0 || bounds.Right > ActualWidth || bounds.Bottom > ActualHeight ||
                System.Windows.Controls.Primitives.LayoutInformation.GetLayoutClip(control) != null)
                throw new InvalidOperationException($"Event control clipped: {control.Name} {bounds}.");
        }
        File.WriteAllText(Path.Combine(proof, "events.json"), JsonSerializer.Serialize(dock.EventHistory));
        await Capture(Path.Combine(proof, "events-connected.png"));
        dock.EventFollow.IsChecked = false;
        dock.EventFollow.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
        await dock.MonitorRead;
        dock.EventClear.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
        dock.EventRefresh.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
        await dock.MonitorRead;
        if (dock.EventList.Items.Count != 0 || dock.EventClear.IsEnabled)
            throw new InvalidOperationException("Cleared events replayed after refresh.");
        dock.EventFollow.IsChecked = true;
        dock.EventFollow.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
        // Change tabs immediately, while Events still owns the single development pipe.
        await SmokeProfile(state, proof);
    }
}
