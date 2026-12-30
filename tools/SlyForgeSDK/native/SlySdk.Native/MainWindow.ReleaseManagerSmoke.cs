using System.IO;
using System.Text.Json.Nodes;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Threading;

namespace SlySdk.Native;

public partial class MainWindow
{
    private async Task SmokeReleaseV1(string output)
    {
        static void Expect(bool passed, string message)
        {
            if (!passed) throw new InvalidOperationException("Release Manager · " + message);
        }
        static void Click(Button button)
        {
            Expect(button.IsEnabled, "disabled action " + button.Content);
            button.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
        }

        Expect(ReleaseManager.Bump("1.9.9", 0) == "2.0.0" && ReleaseManager.Bump("1.9.9", 1) == "1.10.0" &&
            ReleaseManager.Bump("1.0.9999999999999999999", 2) == "1.0.10000000000000000000", "version rollover");
        var root = Path.GetFullPath(Path.Combine(output, "release-" + Guid.NewGuid().ToString("N")));
        var library = Directory.CreateDirectory(Path.Combine(root, "Mods")).FullName;
        var target = Directory.CreateDirectory(Path.Combine(root, "Releases")).FullName;
        var sample = GuestWorkspace.CreateStarter("Harbor Lights", author: "SlyForge");
        var doc = JsonNode.Parse(sample.ReadText(GuestWorkspace.Manifest))!.AsObject();
        doc["dependencies"] = new JsonArray(new JsonObject { ["id"] = "shared.lights", ["version"] = ">=1.0.0" });
        sample.SetText(GuestWorkspace.Manifest, doc.ToJsonString() + "\n");
        var file = GuestWorkspace.CreateRecovered(sample, Path.Combine(root, "Project", "Lights.slyn"));
        Open(file);
        var original = project!.ReadText(GuestWorkspace.Manifest);
        var id = project.Manifest["id"]!.ToString();
        var originalHash = ProjectArchive.FileHash(file);

        void Snapshot(ReleaseManagerWindow window, string name)
        {
            window.UpdateLayout();
            Expect(window.Page.ScrollableWidth == 0 && window.VersionChoice.ActualWidth >= 148, "version row clipped");
            foreach (var button in FormElements<Button>(window).Where(button => button.IsVisible))
            {
                var point = button.TranslatePoint(new Point(), window);
                Expect(point.X >= -1 && point.X + button.ActualWidth <= window.ActualWidth + 1,
                    "button clipped · " + button.Content);
            }
            CaptureValueForm(window, output, name + ".png");
        }

        var dialog = CreateReleaseManager((nl, en) => nl);
        dialog.ShowActivated = false;
        dialog.Show();
        try
        {
            dialog.Width = dialog.MinWidth;
            dialog.Height = 520;
            dialog.VersionChoice.SelectedIndex = 2;
            await Dispatcher.Yield(DispatcherPriority.ApplicationIdle);
            Expect(project.Version == "1.0.0" && !dialog.Export.IsEnabled && !dialog.Build.IsEnabled &&
                dialog.PackageName.Text == $"{id}-1.1.0.sly3mod", "preview changed project or enabled a stale build");
            Snapshot(dialog, "release-nl-narrow");
            Click(dialog.ApplyVersion);
            Expect(project.Version == "1.1.0" && JsonNode.Parse(CodeEditor.Text)!["dependencies"]![0]!["version"]!.ToString() == ">=1.0.0",
                "dependency changed during version bump");
            Click(dialog.UndoVersion);
            Expect(project.Version == "1.0.0" && CodeEditor.Text == original, "version undo lost formatting");
            dialog.VersionChoice.SelectedIndex = 1;
            Click(dialog.ApplyVersion);
            dialog.Width = 710;
            dialog.Height = 732;
            dialog.Notes.Text = "Lichtsterkte aangepast.";
            await dialog.Compile();
            Expect(dialog.Export.IsEnabled && dialog.Fingerprint.Text.Length == 64, "build · " + dialog.Feedback.Text);
            await dialog.Assess(library);
            Expect(dialog.Diagnostics.Text.Contains("shared.lights") && dialog.Diagnostics.Text.Contains("ontbreekt") &&
                !Directory.EnumerateFileSystemEntries(library).Any(), "missing dependency or library mutation");
            await dialog.Publish(target);
            await Dispatcher.Yield(DispatcherPriority.ApplicationIdle);
            Snapshot(dialog, "release-nl");
            var directory = Path.Combine(target, $"{id}-1.0.1");
            var package = Path.Combine(directory, $"{id}-1.0.1.sly3mod");
            var notes = Path.Combine(directory, "release.txt");
            Expect(File.Exists(package) && Directory.GetFiles(directory).Length == 3, "missing release · " + dialog.Feedback.Text);
            var info = await Task.Run(() => GuestLibrary.Inspect(package));
            var hash = ProjectArchive.FileHash(package);
            Expect(info.Id == id && info.Version == "1.0.1" && info.Dependencies.Single().Version == ">=1.0.0" &&
                hash == dialog.Fingerprint.Text && File.ReadAllText(package + ".sha256") == $"{hash}  {Path.GetFileName(package)}\n" &&
                File.ReadAllText(notes).Contains(dialog.Notes.Text), "package, notes or checksum mismatch");
            var changed = new ReleaseManager(CaptureProject(), info, hash, File.ReadAllBytes(package));
            changed.Package[^1] ^= 1;
            try
            {
                changed.Export(root, "", T, () => { });
                throw new InvalidOperationException("Tampered package published.");
            }
            catch (InvalidDataException) { }
            Expect(!Directory.Exists(Path.Combine(root, changed.Stem)) && !Directory.EnumerateDirectories(root, ".release-*").Any(),
                "failed package verification left output");
            dialog.Notes.Text = "Do not replace existing notes";
            await dialog.Publish(target);
            Expect(dialog.Feedback.Text.Contains("bestaat al") && !File.ReadAllText(notes).Contains(dialog.Notes.Text) &&
                Directory.GetDirectories(target).Length == 1, "version collision overwrote a release");
            CodeEditor.AppendText(" ");
            await dialog.Publish(root);
            Expect(!Directory.Exists(Path.Combine(root, $"{id}-1.0.1")) && dialog.Feedback.Text.Contains("gewijzigd"),
                "stale snapshot published");
            CodeEditor.Undo();
            Expect(project.Version == "1.0.1", "undo recent edit");
            CodeEditor.Undo();
            Expect(project.Version == "1.0.0" && CodeEditor.Text == original, "single editor undo");
            Expect(ProjectArchive.FileHash(file) == originalHash &&
                File.ReadAllText(Path.Combine(root, "Project", GuestWorkspace.Manifest)) == original &&
                !Directory.Exists(Path.Combine(root, "Project", "dist")), "overwrote the project or default build");
        }
        finally { dialog.Close(); }

        OpenText(GuestWorkspace.MainSource(project));
        CodeEditor.AppendText("\n#error Release regression test\n");
        var broken = CreateReleaseManager((nl, en) => en);
        broken.ShowActivated = false;
        broken.Show();
        try
        {
            Snapshot(broken, "release-en");
            await broken.Compile();
            Expect(!broken.Export.IsEnabled && broken.Feedback.Text.Contains("Release regression test") &&
                Directory.GetDirectories(target).Length == 1, "failed build enabled export · " + broken.Feedback.Text);
            Snapshot(broken, "release-error-en");
        }
        finally { broken.Close(); CodeEditor.Undo(); }
        File.WriteAllText(Path.Combine(output, "release-v1-pass.txt"),
            "PASS · version preview and undo · dependencies · real WASM build · validated .sly3mod and SHA-256 · tampering · no overwrite · stale edit · invalid C++\n" + target);
    }
}
