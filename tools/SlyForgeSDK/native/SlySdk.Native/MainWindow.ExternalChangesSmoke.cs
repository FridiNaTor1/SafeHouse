using System.IO;
using System.Text.Json;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Threading;

namespace SlySdk.Native;

public partial class MainWindow
{
    private async Task SmokeExternalChanges(string output)
    {
        var root = Directory.CreateDirectory(Path.Combine(output, Guid.NewGuid().ToString("N"))).FullName;
        recoveryFolder = Path.Combine(root, "Recovery");
        var checks = new List<string>();
        void Require(bool good, string description)
        {
            if (!good) throw new InvalidOperationException(description);
            checks.Add(description);
        }

        static async Task WaitFor(Func<bool> done)
        {
            using var timeout = new CancellationTokenSource(TimeSpan.FromSeconds(15));
            while (!done()) await Task.Delay(70, timeout.Token);
        }

        void Choose(string? shot, Action? beforeDiscard, params FileDecision[] choices)
        {
            var answers = new Queue<FileDecision>(choices);
            Exception? failure = null;
            var timer = new DispatcherTimer(DispatcherPriority.ApplicationIdle) { Interval = TimeSpan.FromMilliseconds(90) };
            timer.Tick += (_, _) =>
            {
                var dialog = OwnedWindows.OfType<Window>().FirstOrDefault(w => w.IsVisible && w.Title == "SlyForge");
                if (dialog == null) return;
                try
                {
                    var choice = answers.Dequeue();
                    var button = FormElements<Button>(dialog).Single(b => b.Tag is FileDecision tag && tag == choice);
                    if (answers.Count == 0 && shot != null) CaptureValueForm(dialog, output, shot + ".png");
                    if (choice == FileDecision.Discard) beforeDiscard?.Invoke();
                    button.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
                }
                catch (Exception issue) { failure = issue; dialog.Close(); }
            };
            timer.Start();
            try { ResolveDiskChange(); }
            finally { timer.Stop(); }
            if (failure != null) throw failure;
            if (answers.Count != 0) throw new InvalidOperationException("Missing external change decision.");
        }

        Run("language-en");
        var folder = Path.Combine(root, "Guest");
        var file = GuestWorkspace.Create(Path.Combine(folder, "Guest.slyn"));
        var source = Path.Combine(folder, "src", "main.cpp");
        var header = Path.Combine(folder, "include", "message.hpp");
        Open(file);
        await WaitFor(() => !diskCheck.IsEnabled && !checkingDisk);
        Require(!diskConflict && projectWatcher != null, "A new checkout starts without a warning");
        var baseline = File.ReadAllBytes(source);
        var originalHash = ProjectArchive.FileHash(file);
        var replaced = (byte[])baseline.Clone();
        replaced[^1] = replaced[^1] == (byte)' ' ? (byte)'\n' : (byte)' ';
        var stage = Path.Combine(folder, "staged.cpp");
        File.WriteAllBytes(stage, replaced);
        File.Move(stage, source, overwrite: true);
        await WaitFor(() => diskConflict);
        Require(DiskConflictButton.IsVisible && !modified, "Atomic, same-size loose file replacement is reported without auto-reloading");
        File.WriteAllBytes(source, baseline);
        await WaitFor(() => !diskConflict && !checkingDisk);
        Require(!DiskConflictButton.IsVisible, "Restoring the exact revision clears the warning");

        using (var locked = File.Open(source, FileMode.Open, FileAccess.Read, FileShare.None))
        {
            QueueExternalCheck();
            await WaitFor(() => busyChecks > 0);
            Require(!diskConflict, "A temporary sharing violation is retried");
        }
        await WaitFor(() => busyChecks == 0 && !checkingDisk);
        Require(!diskConflict, "A lock release without a file event is detected");

        var failed = projectWatcher!;
        ExternalWatcherFailed(failed);
        await WaitFor(() => projectWatcher != null && !checkingDisk && !diskCheck.IsEnabled);
        Require(failed != projectWatcher, "A failed watcher is replaced");
        ExternalWatcherFailed(failed);
        Require(projectWatcher != null, "A stale error cannot detach the replacement");

        OpenText("include/message.hpp");
        CodeEditor.AppendText("\n// local header\n");
        OpenText("src/main.cpp");
        CodeEditor.AppendText("\n// local source\n");
        bool Local() => modified && CodeEditor.Text.Contains("// local source") &&
            project!.ReadText("include/message.hpp").Contains("// local header");
        File.AppendAllText(source, "\n// external source\n");
        await WaitFor(() => diskConflict);
        try { WriteProject(file, false); throw new InvalidOperationException("Overwrote an external change."); }
        catch (IOException) { }
        Require(Local() && File.ReadAllText(source).Contains("// external source") && originalHash == ProjectArchive.FileHash(file),
            "Save refuses the conflict and preserves both open buffers and disk files");
        Choose("options-en", null, FileDecision.Cancel);
        Require(Local() && diskConflict, "Cancel leaves both versions in place");

        var copy = Path.Combine(root, "Rescue", "Copy.slyn");
        await SaveDetachedProject(copy);
        var independent = ProjectDisk.Open(copy);
        Require(independent.Session.ProjectId != documentSession!.ProjectId &&
            independent.Archive.ReadText("src/main.cpp").Contains("// local source") &&
            independent.Archive.ReadText("include/message.hpp").Contains("// local header") &&
            !independent.Archive.ReadText("src/main.cpp").Contains("// external source") &&
            File.ReadAllText(source).Contains("// external source") && Local(), "Save a copy isolates both local buffers");

        var missing = Path.Combine(root, "missing.hpp");
        File.Move(header, missing);
        Choose(null, null, FileDecision.Reopen);
        Require(Local() && diskConflict, "Missing input refuses reload before a discard prompt");
        File.Move(missing, header);
        Run("language-nl");
        Choose("discard-nl", null, FileDecision.Reopen, FileDecision.Cancel);
        Require(Local() && diskConflict, "Cancelling discard preserves both edits");
        Choose(null, () => File.AppendAllText(source, "\n// changed again\n"), FileDecision.Reopen, FileDecision.Discard);
        Require(Local() && diskConflict, "A second change during confirmation cancels reload");
        Choose(null, null, FileDecision.Reopen, FileDecision.Discard);
        Require(!modified && !diskConflict && !CodeEditor.Text.Contains("// local source") &&
            project!.ReadText("src/main.cpp").Contains("// changed again") &&
            !Directory.EnumerateFiles(recoveryFolder, "*.draft").Any(), "Explicit reload accepts the latest revision and releases the rescue copy");

        var oldWatcher = projectWatcher!;
        var classic = Path.Combine(root, "Classic.slyn");
        ProjectArchive.Create("Classic", "SlyForge", "").Save(classic);
        Open(classic);
        ExternalWatcherFailed(oldWatcher);
        await WaitFor(() => !diskCheck.IsEnabled && !checkingDisk);
        Require(projectWatcher != null && !diskConflict, "Switching projects ignores late watcher failures");
        var saved = File.ReadAllBytes(classic);
        File.WriteAllText(classic, "incomplete");
        await WaitFor(() => diskConflict);
        Choose(null, null, FileDecision.Reopen);
        Require(project?.Name == "Classic" && diskConflict, "An invalid archive does not displace the active project");
        File.WriteAllBytes(classic, saved);
        await WaitFor(() => !diskConflict && !checkingDisk);
        projectWatcher!.EnableRaisingEvents = false;
        ProjectArchive.Create("Replacement", "SlyForge", "").Save(classic);
        QueueExternalCheck();
        await WaitFor(() => diskConflict);
        Choose(null, null, FileDecision.Reopen);
        Require(project?.Name == "Replacement" && !modified && !diskConflict, "Focus recheck detects missed updates and reloads a clean project");
        EndDocument(discard: true);
        QueueExternalCheck();
        Require(projectWatcher == null && !diskCheck.IsEnabled, "A late activation cannot restart a closed project watcher");
        File.WriteAllText(Path.Combine(output, "external-changes-pass.json"), JsonSerializer.Serialize(new { root, checks }));
    }
}
