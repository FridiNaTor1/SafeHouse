using System.IO;
using System.IO.Compression;
using System.Text.Json;
using System.Text.Json.Nodes;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Controls.Primitives;

namespace SlySdk.Native;

public partial class MainWindow
{
    private async Task SmokeLiveV1(string output)
    {
        var root = Directory.CreateDirectory(Path.Combine(output, Guid.NewGuid().ToString("N"))).FullName;
        var mod = GuestWorkspace.CreateStarter("Harbor signals");
        mod.Manifest["regions"] = new JsonArray("Europe");
        var manifest = JsonNode.Parse(mod.ReadText("manifest.json"))!.AsObject();
        manifest["permissions"]!.AsArray().Add("assets.read");
        manifest["assets"] = new JsonObject { ["signal"] = "wav", ["tile"] = "png" };
        mod.SetText("manifest.json", manifest.ToJsonString());
        const string asset = "files/assets/mod/signal.wav";
        byte[] wave = Convert.FromHexString("524946462600000057415645666D74201000000001000100401F0000803E00000200100064617461020000000000");
        mod.Entries[asset] = wave;
        const string tile = "files/assets/mod/tile.png";
        mod.Entries[tile] = CreateBeginnerTilePng();
        var file = GuestWorkspace.CreateRecovered(mod, Path.Combine(root, "Project", "signals.slyn"));
        var archiveHash = ProjectArchive.FileHash(file);
        Open(file);
        Run("language-nl");
        OpenLiveDevelopment();
        var panel = liveDevelopment!;
        var view = panel.View;
        var source = guestWorkspace!.Safe("src/message.cpp");
        var audio = guestWorkspace.Safe(asset);
        var original = File.ReadAllText(source);
        var checks = new List<string>();
        void Require(bool good, string description)
        {
            if (!good) throw new InvalidOperationException(description + " · " + view.State.Text + " · " + view.Error.Text);
            checks.Add(description);
        }
        async Task Wait(Func<bool> done)
        {
            using var timeout = new CancellationTokenSource(TimeSpan.FromSeconds(60));
            while (!done())
            {
                if (timeout.IsCancellationRequested)
                    throw new TimeoutException($"Live development #{panel.Builds} · {view.State.Text} · {view.Description.Text} · {view.Error.Text}");
                await Task.Delay(60);
            }
        }
        void CapturePanel(string name)
        {
            view.UpdateLayout();
            foreach (var control in new FrameworkElement[] { view.Apply, view.Rebuild, view.Auto, view.State, view.World, view.Heading })
            {
                var bounds = control.TransformToAncestor(view).TransformBounds(new Rect(control.RenderSize));
                if (!control.IsVisible || bounds.Width <= 0 || bounds.Right > view.ActualWidth ||
                    bounds.Bottom > view.ActualHeight || LayoutInformation.GetLayoutClip(control) != null)
                    throw new InvalidOperationException($"Live panel clipped: {control.Name} · {bounds}");
            }
            CaptureValueForm(view, output, name + ".png");
        }

        string? work = null;
        try
        {
            await Wait(() => panel.Last != null || panel.Failed);
            Require(!panel.Failed && panel.Last is { Files: [asset, tile] } && panel.Builds == 1,
                "Initial C++, PNG and WAV validation");
            Require(view.Thumbnail.Source != null && view.Files.Text.Contains("128 × 128") && view.Files.Text.Contains("Hz"),
                "Real project thumbnail, image dimensions and WAV sample rate");
            var first = panel.Last!;
            var rights = first.Info;
            Require(GuestReload.AllowsPrivateAssets(rights) &&
                !GuestReload.AllowsPrivateAssets(rights with { Permissions = ["runtime.basic", "hud.write"] }) &&
                !GuestReload.AllowsPrivateAssets(rights with { Permissions = ["runtime.basic", "hud.write", "assets.write"] }) &&
                !GuestReload.AllowsPrivateAssets(rights with { Assets = [] }) &&
                !GuestReload.AllowsPrivateAssets(rights with { Assets = [GuestVehicleLink.Body] }),
                "Only declared private files with assets.read may opt in");
            Require(!GuestReload.AllowsPrivateAssets(rights with { LevelParts = [new(4, "Index", "0", "Objects.bin", 3)] }) &&
                !GuestReload.AllowsPrivateAssets(rights with { Dependencies = [new("support", "1.0.0")] }) &&
                !GuestReload.AllowsPrivateAssets(rights with { Permissions = [.. rights.Permissions, "services.provide"] }),
                "Level parts, dependencies and service providers cannot opt in");
            var before = first.Full with { Package = Path.Combine(root, "before.sly3mod") };
            File.Copy(first.Full.Package, before.Package);
            var library = Path.Combine(root, "Test");
            var empty = Directory.CreateDirectory(Path.Combine(root, "Empty")).FullName;
            await Task.Run(() => GuestLibrary.StageTest(empty, first.Full, "Europe", library));
            var target = new LiveDevelopmentBuild.Target(library, first.Info, "Europe");
            CapturePanel("live-v1-nl");

            File.AppendAllText(source, "\nmissing_type broken;\n");
            await Wait(() => panel.Failed);
            Require(panel.Last == first && File.Exists(first.Full.Package) && !view.Apply.IsEnabled && panel.Builds == 2,
                "Invalid C++ never offers an earlier build or removes its files");
            Run("language-en");
            panel.Tick();
            CapturePanel("live-v1-error-en");

            var nextWave = (byte[])wave.Clone();
            nextWave[^2] = 35;
            var replacement = original.Replace("Hello from SlyForge", "Ready at the harbor");
            Require(replacement != original, "Test fixture changes executable code");
            File.WriteAllText(source, replacement);
            File.WriteAllBytes(audio + ".ready", nextWave);
            File.Move(audio + ".ready", audio, overwrite:true);
            await Wait(() => panel.Last != first || panel.Builds >= 3 && panel.Failed);
            Require(!panel.Failed && panel.Builds == 3 && panel.Last != first && !Directory.Exists(first.Work.FullName) &&
                view.Files.Text.Contains(asset) && view.Files.Text.Contains("src/message.cpp"),
                "Rapid source and atomic asset saves coalesce into one checked build");
            var latest = panel.Last!;
            work = latest.Work.FullName;
            var mixed = await Task.Run(() => GuestLibrary.PrepareLiveCode(latest.Source, latest.Revision, latest.Work, latest.Full, target));
            Require(mixed.Code != null && mixed.Replacement == null && mixed.Deferred is [asset] && mixed.CodeInfo!.Digest != mixed.Info.Digest &&
                mixed.CodeInfo.Digest != first.Info.Digest, "Code-only candidate has its own reviewed digest");
            static byte[] ReadEntry(string zip, string name)
            {
                using var archive = ZipFile.OpenRead(zip);
                using var entry = archive.GetEntry(name)!.Open();
                using var result = new MemoryStream();
                entry.CopyTo(result);
                return result.ToArray();
            }
            Require(ReadEntry(mixed.Full.Package, asset).SequenceEqual(nextWave) &&
                ReadEntry(mixed.Code!.Package, asset).SequenceEqual(wave) &&
                ReadEntry(mixed.Code.Package, GuestBuild.Module).SequenceEqual(ReadEntry(mixed.Full.Package, GuestBuild.Module)),
                "Only the new WASM and the original approved WAV are in the code-only candidate");
            var request = await Task.Run(() => GuestLibrary.StageReload(library, mixed.Code!.Package, mixed.CodeInfo!.Digest, "Europe"));
            GuestLibrary.ReleaseReload(library, request.Stage);
            Require(File.ReadAllBytes(Path.Combine(library, "Packages", first.Info.Id, asset)).SequenceEqual(wave),
                "Staging and cleanup leave the original Test World library intact");
            var supported = target with { ReloadAssets = true };
            var noCommands = await Task.Run(() => GuestLibrary.PrepareLiveCode(latest.Source, latest.Revision, latest.Work,
                latest.Full with { UsesCommands = false }, supported));
            Require(noCommands.Replacement == null && noCommands.CodeInfo?.Digest == mixed.CodeInfo?.Digest,
                "A build without command support falls back to the code-only candidate");
            var full = await Task.Run(() => GuestLibrary.PrepareLiveCode(latest.Source, latest.Revision, latest.Work,
                latest.Full, supported));
            Require(full.Replacement?[asset].SequenceEqual(nextWave) == true && full.CodeInfo?.Digest == mixed.CodeInfo?.Digest,
                "Only an opted-in runtime offers the full changed private asset set");
            var accepted = supported with { ActiveAssets = full.Replacement };
            var revert = await Task.Run(() => GuestLibrary.PrepareLiveCode(latest.Source, latest.Revision, latest.Work,
                before, accepted));
            Require(revert.Replacement?[asset].SequenceEqual(wave) == true && revert.Deferred is [asset] &&
                ReadEntry(revert.Code!.Package, asset).SequenceEqual(nextWave),
                "Code-only recovery retains the last accepted bytes even when disk reverts to the initial asset");
            FontSize = 16;
            view.Width = view.MinWidth;
            view.Height = 650;
            panel.Tick();
            CapturePanel("live-v1-compact-en");

            view.Auto.IsChecked = false;
            view.Auto.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
            manifest["version"] = "5.4.3";
            File.WriteAllText(guestWorkspace.Safe("manifest.json"), manifest.ToJsonString());
            await Task.Delay(1000);
            Require(panel.Builds == 3, "Pausing prevents automatic rebuilds");
            bool stale = false;
            try { latest.Source.CheckDisk(); }
            catch (IOException) { stale = true; }
            Require(stale, "A changed manifest invalidates the previously checked revision");
            using (var changed = await Task.Run(() => LiveDevelopmentBuild.Compile(ProjectDisk.Open(file), accepted, CancellationToken.None)))
                Require(changed.Code == null && changed.CodeInfo == null && changed.Replacement == null,
                    "A manifest change requires a fresh test even on an asset-capable runtime");
            OpenText("src/message.cpp");
            CodeEditor.AppendText("\n// local unsaved work\n");
            view.Auto.IsChecked = true;
            view.Auto.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
            await Task.Delay(1000);
            Require(panel.Builds == 3 && !view.Apply.IsEnabled && modified && CodeEditor.Text.Contains("// local unsaved work") &&
                File.ReadAllText(source) == replacement && File.ReadAllBytes(audio).SequenceEqual(nextWave) &&
                ProjectArchive.FileHash(file) == archiveHash && !Directory.Exists(guestWorkspace.Safe("dist")),
                "Unsaved editor text, external changes, source archive and export location are protected");
        }
        finally { view.Close(); }
        Require(liveDevelopment == null && work != null && !Directory.Exists(work), "Closing removes the private build");
        File.WriteAllText(Path.Combine(output, "live-v1-pass.json"), JsonSerializer.Serialize(new { checks, panel.Builds },
            new JsonSerializerOptions { WriteIndented = true }));
    }
}
