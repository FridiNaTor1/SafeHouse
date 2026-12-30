using System.Diagnostics;
using System.IO;
using System.Text.Json;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Threading;

namespace SlySdk.Native;

public partial class MainWindow
{
    // A separate SDK process exits without WPF's Close/Closed callbacks. Never
    // use production preferences, the real recovery folder, or an existing project.
    private async Task SmokeRecoveryWriter(string output, bool guest)
    {
        recoveryFolder = Path.Combine(output, "Recovery");
        if (guest)
        {
            var starter = GuestWorkspace.CreateStarter("Header", author: "SlyForge");
            starter.Manifest["regions"] = new System.Text.Json.Nodes.JsonArray("Europe", "USA");
            Open(GuestWorkspace.CreateRecovered(starter, Path.Combine(output, "Header", "Header.slyn")));
            OpenText("include/message.hpp");
            CodeEditor.AppendText("\n// restored header\n");
            OpenText("src/message.cpp");
            CodeEditor.Text = CodeEditor.Text.Replace("Hello from SlyForge", "Harbor restored", StringComparison.Ordinal);
            CodeEditor.AppendText("\n// restored implementation\n");
        }
        else
        {
            StartProject("Harbor", "SlyForge", true);
            Show("scene");
            WriteProject(Path.Combine(output, "Harbor.slyn"), false);
            var crate = scene.Single(s => s.Name == "Wooden crate");
            ApplyTransform(crate, crate.Place with { X = 7.25 });
            DuplicateSceneObject(crate);
            ChangeHistory(false);
            if (scene.Count != 7) throw new InvalidOperationException("Scene undo failed.");
            ChangeHistory(true);
        }
        if (!modified) throw new InvalidOperationException("The edit was not tracked.");
        using var limit = new CancellationTokenSource(TimeSpan.FromSeconds(25));
        while (lastDraftUtc == null || writingDraft || firstDirtyTick != 0) await Task.Delay(60, limit.Token);
        if (ProjectRecovery.Pending(recoveryFolder).Any())
            throw new InvalidOperationException("An active editor draft was recoverable.");
        File.WriteAllText(Path.Combine(output, "saved.txt"), ProjectArchive.FileHash(projectPath!));
        Environment.Exit(0);
    }

    private async Task SmokeRecovery(string output)
    {
        var root = Directory.CreateDirectory(Path.Combine(output, Guid.NewGuid().ToString("N"))).FullName;
        var checks = new List<string>();
        void Require(bool good, string description)
        {
            if (!good) throw new InvalidOperationException(description);
            checks.Add(description);
            File.AppendAllText(Path.Combine(output, "checks.txt"), description + Environment.NewLine);
        }
        async Task WaitFor(Func<bool> done)
        {
            using var timeout = new CancellationTokenSource(TimeSpan.FromSeconds(15));
            while (!done()) await Task.Delay(100, timeout.Token);
        }
        async Task SimulateInterruption(string location, bool guest)
        {
            var start = new ProcessStartInfo(Path.Combine(AppContext.BaseDirectory, "SlySdk.exe"))
            {
                UseShellExecute = false, CreateNoWindow = true, WindowStyle = ProcessWindowStyle.Hidden,
                ArgumentList = { "--smoke-recovery-writer", location, guest ? "guest" : "scene" }
            };
            using var child = Process.Start(start)!;
            using var token = new CancellationTokenSource(TimeSpan.FromSeconds(80));
            await child.WaitForExitAsync(token.Token);
            var error = Path.Combine(location, "smoke-error.txt");
            Require(child.ExitCode == 0 && File.Exists(Path.Combine(location, "saved.txt")),
                File.Exists(error) ? File.ReadAllText(error) : "Timer wrote the " + (guest ? "C++" : "scene") + " draft before interruption");
        }

        // Exercise the real startup scan and modal decision through routed button events.
        void Choose(string file, string button, string shot, bool conflict = false)
        {
            Exception? failure = null;
            bool clicked = false;
            Dispatcher.InvokeAsync(() =>
            {
                var popup = OwnedWindows.OfType<Window>().SingleOrDefault(w => w.FindName("RecoveryLater") is Button);
                if (popup == null) return;
                try
                {
                    if (conflict) { popup.Width = popup.MinWidth; popup.FontSize = 16; }
                    popup.UpdateLayout();
                    Require((popup.FindName("RecoveryRestore") == null) == conflict, "Conflict routing for " + shot);
                    CaptureValueForm(popup, output, shot + ".png");
                    var action = (Button)popup.FindName(button)!;
                    Require(action.IsVisible && action.IsEnabled && action.ActualHeight > 0, button + " available");
                    action.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
                    clicked = true;
                }
                catch (Exception issue) { failure = issue; popup.Close(); }
            }, DispatcherPriority.ApplicationIdle);
            bool recovered = OfferRecovery(file, automatic:true);
            if (failure != null) throw failure;
            Require(clicked && recovered == (button == "RecoveryRestore"), "Decision applied for " + shot);
        }

        void Answer(FileDecision decision, string screenshot)
        {
            Dispatcher.InvokeAsync(() =>
            {
                var popup = OwnedWindows.OfType<Window>().Single(w => w.IsVisible && w.Title == "SlyForge");
                CaptureValueForm(popup, output, screenshot + ".png");
                var action = FormElements<Button>(popup).Single(b => b.Tag is FileDecision tag && tag == decision);
                action.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
            }, DispatcherPriority.ApplicationIdle);
        }

        Run("language-nl");
        string classic = Path.Combine(root, "scene");
        string guest = Path.Combine(root, "code");
        await SimulateInterruption(classic, false);
        await SimulateInterruption(guest, true);
        recoveryFolder = Path.Combine(root, "Recovery");
        Directory.CreateDirectory(recoveryFolder);
        foreach (var location in new[] { guest, classic })
        {
            var isolated = Directory.GetFiles(Path.Combine(location, "Recovery"), "*.draft").Single();
            File.Move(isolated, Path.Combine(recoveryFolder, Path.GetFileName(isolated)));
        }
        var sceneFile = Path.Combine(classic,"Harbor.slyn");
        var codeFile = Path.Combine(guest,"Header","Header.slyn");
        string Saved(string directory) => File.ReadAllText(Path.Combine(directory, "saved.txt"));
        Require(ProjectArchive.FileHash(sceneFile) == Saved(classic) && ProjectArchive.FileHash(codeFile) == Saved(guest),
            "Interruption did not save either project");
        Require(!OfferRecovery(Path.Combine(root,"other.slyn"),automatic:true), "No recovery for unrelated file");
        Choose(sceneFile, "RecoveryLater", "later-nl");
        Require(Directory.GetFiles(recoveryFolder,"*.draft").Length == 2, "Later preserves both drafts");
        Choose(sceneFile,"RecoveryRestore","scene-nl");
        Require(modified && scene.Count == 8 && current == "scene" && scene.Count(s => s.Place.X == 7.25) == 2 &&
            scene.Select(s => s.Id).Distinct().Count() == 8 && ProjectArchive.FileHash(sceneFile) == Saved(classic),
            "Scene edit, duplicate and IDs restored in memory only");
        var originalId = documentSession!.ProjectId;
        using (var locked = File.OpenRead(sceneFile))
        {
            try { WriteProject(sceneFile,false); throw new InvalidOperationException("Write to locked project succeeded"); }
            catch (IOException) { }
        }
        Require(modified && draft != null && ProjectArchive.FileHash(sceneFile) == Saved(classic), "Failed save retains edits and draft");
        WriteProject(sceneFile,false);
        Open(sceneFile);
        Require(!modified && scene.Count == 8 && documentSession!.ProjectId == originalId &&
            Directory.GetFiles(recoveryFolder,"*.draft").Length == 1, "Save and reopen remove only the scene draft");
        Run("language-en");
        Choose(codeFile,"RecoveryRestore","code-en");
        var source = Path.Combine(guest,"Header","src","message.cpp");
        Require(projectPath == codeFile && modified && current == "scripts" && sourcePath == "src/message.cpp" &&
            CodeEditor.Text.Contains("Harbor restored") && CodeEditor.Text.Contains("// restored implementation") && project!.ReadText("include/message.hpp").Contains("// restored header") &&
            !File.ReadAllText(source).Contains("// restored") && ProjectArchive.FileHash(codeFile) == Saved(guest), "Both unsaved sources and active tab recovered");
        WriteProject(codeFile,false);
        Require(File.ReadAllText(source).Contains("// restored implementation") && !Directory.GetFiles(recoveryFolder,"*.draft").Any(),
            "Explicit save updates checkout and consumes its draft");
        var build = await BuildActiveGuest();
        Require(build != null && File.Exists(build.Package), "Recovered C++ project compiled to WASM and packaged");
        OpenText("src/message.cpp");
        CodeEditor.AppendText("\n// only in copy\n");
        await WaitFor(() => lastDraftUtc != null && !writingDraft);
        var baseline = File.ReadAllText(source);
        File.WriteAllText(source, baseline + "\n// external update\n");
        await WaitFor(() => diskConflict);
        Require(DiskConflictButton.IsVisible, "Watcher detected external source edit");
        await Capture(Path.Combine(output, "changed-on-disk.png"));
        try { WriteProject(codeFile,false); throw new InvalidOperationException("Overwrote newer source"); }
        catch (IOException) { }
        Require(File.ReadAllText(source).Contains("// external update") && modified, "Save refused a newer source file");
        EndDocument(discard:false);
        Choose(codeFile,"RecoveryLater","conflict-en",conflict:true);
        using (var pending = ProjectRecovery.Pending(recoveryFolder).Single())
        {
            var snapshot = pending.Read();
            try { RestoreDraft(pending, snapshot); throw new InvalidOperationException("Conflict did not prevent direct restore"); }
            catch (IOException) { }
            var copy = Path.Combine(root,"copy","Header.slyn");
            WriteCopy(snapshot.Archive, copy);
            var result = ProjectDisk.Open(copy);
            Require(result.Guest != null && result.Session.ProjectId != documentSession!.ProjectId &&
                result.Archive.ReadText("src/message.cpp").Contains("// only in copy") &&
                !result.Archive.ReadText("src/message.cpp").Contains("// external update") &&
                File.ReadAllText(source).Contains("// external update"), "Independent recovered C++ checkout, original untouched");
            pending.Discard();
        }
        var legacy = ProjectArchive.Create("Legacy", "SlyForge", "");
        legacy.SetText("editor/session.json", "{\"workspace\":\"overview\",\"version\":1}");
        var legacyPath = Path.Combine(root,"legacy.slyn");
        legacy.Save(legacyPath);
        var oldHash = ProjectArchive.FileHash(legacyPath);
        Open(legacyPath);
        Require(needsBackup && ProjectArchive.FileHash(legacyPath) == oldHash, "Legacy open leaves disk unchanged");
        Answer(FileDecision.Cancel, "preflight-en");
        try { WriteProject(legacyPath,false); throw new InvalidOperationException("Cancelled migration committed"); }
        catch (OperationCanceledException) { }
        Require(ProjectArchive.FileHash(legacyPath) == oldHash && !Directory.GetFiles(root,"*.bak").Any(),
            "Cancellation keeps the original and creates no backup");
        Run("language-nl");
        Answer(FileDecision.Migrate, "preflight-nl");
        WriteProject(legacyPath,false);
        var backup = Directory.GetFiles(root,"legacy.slyn.*.bak").Single();
        Require(ProjectArchive.FileHash(backup) == oldHash && !ProjectDisk.Open(legacyPath).Session.NeedsMigration, "Exact backup before session migration");
        var future = Path.Combine(root,"future.slyn");
        legacy.SetText("editor/session.json", "{\"workspace\":\"overview\",\"version\":99}");
        legacy.Save(future);
        try { Open(future); throw new InvalidOperationException("Future schema accepted"); }
        catch (InvalidDataException) { }
        Require(projectPath == legacyPath, "Unsupported session did not replace active project");
        var external = ProjectArchive.Create("External","SlyForge","");
        external.Save(legacyPath);
        await WaitFor(() => diskConflict);
        Answer(FileDecision.Cancel, "conflict-options-nl");
        ResolveDiskChange();
        try { WriteProject(legacyPath,false); throw new InvalidOperationException("Overwrote an external archive"); }
        catch (IOException) { }
        Require(ProjectArchive.Load(legacyPath).Name == "External", "External archive modification preserved");
        StartProject("New draft", "SlyForge", false);
        OpenText(ScriptFiles[0]);
        CodeEditor.AppendText("\n-- unsaved\n");
        await WaitFor(() => lastDraftUtc != null && !writingDraft);
        Answer(FileDecision.Cancel, "dirty-nl");
        Require(!ConfirmClose() && modified && draft != null, "Cancelling close keeps the dirty working copy");
        EndDocument(discard:false);
        using (var pending = ProjectRecovery.Pending(recoveryFolder).Single())
        {
            Require(RestoreDraft(pending, pending.Read()) && projectPath == null && modified &&
                CodeEditor.Text.Contains("-- unsaved"), "Untitled project recovered");
            WriteProject(Path.Combine(root,"untitled.slyn"),false);
        }
        Require(!Directory.GetFiles(recoveryFolder).Any(), "No remaining leases or drafts after clean save");
        File.WriteAllText(Path.Combine(output, "recovery-pass.json"), JsonSerializer.Serialize(new { root, checks, build!.Sha256, build.Package }));
    }
}
