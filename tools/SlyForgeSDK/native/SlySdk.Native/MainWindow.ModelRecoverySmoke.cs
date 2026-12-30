using System.Diagnostics;
using System.IO;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Threading;

namespace SlySdk.Native;

public partial class MainWindow
{
    private async Task SmokeModelRecovery(string output)
    {
        var root = Path.GetFullPath(output);
        recoveryFolder = Path.Combine(root, "Recovery");
        var expected = Path.Combine(root, "expected.json");
        var checks = Path.Combine(root, "checks.txt");
        void Require(bool good, string description)
        {
            if (!good) throw new InvalidOperationException(description);
            File.AppendAllText(checks, description + Environment.NewLine);
        }
        async Task WaitFor(Func<bool> done)
        {
            using var timeout = new CancellationTokenSource(TimeSpan.FromSeconds(25));
            while (!done()) await Task.Delay(80, timeout.Token);
        }
        if (Environment.GetCommandLineArgs().Contains("--model-draft-writer"))
        {
            Run("language-en");
            using var sample = typeof(MainWindow).Assembly.GetManifestResourceStream("SlySdk.VehicleSample.CanalCoupe.json")!;
            using var source = new MemoryStream();
            sample.CopyTo(source);
            var model = ModelBuilderDocument.Read(source.ToArray());
            var window = new ModelBuilderWindow(model, true, ReadEditPng, false)
            {
                Owner = this, ShowInTaskbar = false, ShowActivated = false
            };
            using var autosaveModel = new ModelDraft(this, window, null);
            window.Show();
            window.UpdateLayout();
            Require(project == null && !Directory.Exists(ModelDraftFolder), "No project or draft created at opening");
            window.VertexList.SelectedIndex = 1;
            window.VertexList.SelectedIndex = 0;
            window.ColorHex.Text = "#5081ab";
            await WaitFor(() => window.Title.Contains("Recovery copy"));
            var draftFile = Directory.GetFiles(ModelDraftFolder, "*.draft").Single();
            var colorTitle = window.Title;
            Require(project == null && File.Exists(draftFile), "Pending material alone triggered an isolated draft");
            window.ModelName.Text = "Coupe recovery";
            window.PartPivotX.Text = "0.12";
            window.VertexY.Text = "0.11";
            window.AttachmentPosY.Text = "0.84";
            window.DoorMotionSeconds.Text = "0.72";
            await WaitFor(() => window.Title != colorTitle && window.Title.Contains("Recovery copy"));
            var valid = ProjectArchive.FileHash(draftFile);
            Require(!ProjectRecovery.Pending(ModelDraftFolder).Any() && project == null, "Active lease excluded, project unchanged");
            File.WriteAllBytes(expected, window.CaptureRecoveryModel()!.Encode());
            window.ModelName.Text = "";
            await WaitFor(() => window.Title.Contains("Draft not updated"));
            Require(valid == ProjectArchive.FileHash(draftFile), "Invalid input retained previous checkpoint");
            // Simulate process loss with modal state still live. The OS, not Closed, must release the lease.
            Environment.Exit(0);
        }

        var start = new ProcessStartInfo(Path.Combine(AppContext.BaseDirectory, "SlySdk.exe"))
        {
            UseShellExecute = false, CreateNoWindow = true, WindowStyle = ProcessWindowStyle.Hidden,
            ArgumentList = { "--smoke-model-recovery", root, "--model-draft-writer" }
        };
        using var child = Process.Start(start)!;
        using var token = new CancellationTokenSource(TimeSpan.FromSeconds(65));
        await child.WaitForExitAsync(token.Token);
        Require(child.ExitCode == 0 && File.Exists(expected), "SlySdk draft writer exited before close");
        var bytes = File.ReadAllBytes(expected);
        var candidate = ModelBuilderDocument.Read(bytes);
        Require(candidate.Parts.Length == 78 && candidate.AttachmentPoints?.Length == 12 && candidate.DoorMotions?.Length == 2 &&
            candidate.Parts[0].Hex == "#5081ab" && candidate.Parts[0].Pivot?.X == .12 && candidate.Parts[0].Vertices[0].Y == .11 &&
            candidate.AttachmentPoints[0].Position.Y == .84 && candidate.DoorMotions[0].Seconds == .72,
            "Unconfirmed material, pivot, vertex, mount and door motion present");
        using (var unlocked = ProjectRecovery.Pending(ModelDraftFolder).Single())
        {
            var archive = unlocked.Read().Archive;
            Require(archive.Entries.Count == 2 && archive.Entries[ModelDraftEntry].SequenceEqual(bytes),
                "Crash released the lease, intact model and session only");
        }
        var originalDraft = Directory.GetFiles(ModelDraftFolder, "*.draft").Single();
        var interrupted = File.ReadAllBytes(originalDraft);
        var invalid = Path.Combine(ModelDraftFolder, Guid.NewGuid().ToString("N") + ".draft");
        File.WriteAllText(invalid, "broken");
        File.SetLastWriteTimeUtc(invalid, DateTime.UtcNow.AddSeconds(5));
        void Decide(bool apply, string shot)
        {
            bool popupSeen = false, builderSeen = false;
            Exception? error = null;
            Dispatcher.InvokeAsync(() =>
            {
                var popup = OwnedWindows.OfType<Window>().SingleOrDefault(w => w.FindName("ModelLater") != null);
                if (popup == null) return;
                try
                {
                    popup.Width = popup.MinWidth;
                    popup.FontSize = 16;
                    popup.UpdateLayout();
                    CaptureValueForm(popup, output, shot + ".png");
                    popupSeen = true;
                    if (apply) Dispatcher.InvokeAsync(() =>
                    {
                        var builder = OwnedWindows.OfType<ModelBuilderWindow>().SingleOrDefault();
                        if (builder == null) return;
                        try
                        {
                            builder.UpdateLayout();
                            builderSeen = true;
                            Require(builder.CaptureRecoveryModel()!.Encode().SequenceEqual(bytes), "Recovered modal preserved model data");
                            Require(!modified && !ProjectRecovery.Pending(ModelDraftFolder).Any(lease =>
                            {
                                using (lease) { try { lease.Read(); return true; } catch { return false; } }
                            }), "No project mutation before explicit apply and lease held");
                            builder.SaveModel.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
                        }
                        catch (Exception issue) { error = issue; builder.Close(); }
                    }, DispatcherPriority.ApplicationIdle);
                    ((Button)popup.FindName(apply ? "ModelRestore" : "ModelLater")).RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
                }
                catch (Exception issue) { error = issue; popup.Close(); }
            }, DispatcherPriority.ApplicationIdle);
            var offered = OfferModelRecovery();
            if (error != null) throw error;
            Require(offered && popupSeen && builderSeen == apply, "Model decision routed " + shot);
        }

        Run("language-nl");
        Decide(false,"later-nl");
        Require(project == null && Directory.GetFiles(ModelDraftFolder,"*.draft").Length == 2, "Later preserved the latest valid model and skipped corrupt draft");
        Decide(true,"standalone-nl");
        Require(modified && projectPath == null && project != null && project.Entries.Keys.Any(path => path.EndsWith(".glb")),
            "Explicit standalone restore created only an in-memory model project");
        WriteProject(Path.Combine(root,"standalone.slyn"),false);
        Require(!File.Exists(originalDraft) && !OfferModelRecovery(), "Manual save cleared the draft and preserved invalid entries");
        Run("language-en");
        StartProject("Recovery target", "SlyForge", false, false);
        var original = CommitBuilderModel(candidate, candidate.BuildGlb());
        var missing = ModelBuilderSourcePath(original.Replace(".glb", "-2.glb").ToUpperInvariant());
        project!.Entries[missing] = "{}"u8.ToArray();
        var file = Path.Combine(root, "target.slyn");
        WriteProject(file, false);
        File.WriteAllBytes(originalDraft, interrupted);
        File.SetLastWriteTimeUtc(invalid, DateTime.UtcNow.AddSeconds(5));
        bool unexpected = false;
        var guard = Dispatcher.InvokeAsync(() =>
        {
            foreach (var dialog in OwnedWindows.OfType<Window>().Where(w => w.FindName("ModelLater") != null).ToArray())
            {
                unexpected = true;
                dialog.Close();
            }
        }, DispatcherPriority.ApplicationIdle);
        OpenAtStartup(file);
        await guard;
        Require(!unexpected && projectPath == file && File.Exists(originalDraft), "Opening a specific project skips unrelated model recovery");
        var before = ProjectArchive.FileHash(file);
        var oldGlb = project.Entries[original];
        var oldJson = project.Entries[ModelBuilderSourcePath(original)];
        Decide(true,"copy-en");
        var copy = original.Replace(".glb","-3.glb");
        Require(modified && project.Entries.ContainsKey(copy) && ProjectArchive.FileHash(file) == before &&
            oldGlb == project.Entries[original] && oldJson == project.Entries[ModelBuilderSourcePath(original)] &&
            project.Entries[missing].Length == 2, "GLB, editable source and original project remain untouched");
        Require(project.Entries[copy].SequenceEqual(candidate.BuildGlb()), "Recovered model exported identical GLB");
        await WaitFor(() => lastDraftUtc != null && appliedModels.Count == 0);
        Require(Directory.GetFiles(ModelDraftFolder, "*.draft").Single() == invalid && File.ReadAllText(invalid) == "broken",
            "Project checkpoint assumed ownership, corrupt draft retained");
        WriteProject(file,false);
        Open(file);
        Require(project!.Entries.ContainsKey(copy) && !modified, "Saved and reopened both models");
        File.WriteAllText(Path.Combine(root,"model-recovery-pass.txt"),File.ReadAllText(checks));
    }
}
