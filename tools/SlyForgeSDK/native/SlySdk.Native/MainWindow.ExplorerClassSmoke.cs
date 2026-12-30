using System.IO;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Threading;

namespace SlySdk.Native;

public partial class MainWindow
{
    private async Task SmokeExplorerClass(string output)
    {
        Width = 1280;
        Height = 760;
        var report = new List<string>();
        foreach (var language in new[] { "en", "nl" })
        {
            Run("language-" + language);
            bool cEntry = language == "nl";
            var starter = GuestWorkspace.CreateStarter("Class example", cGuest: cEntry);
            var main = GuestWorkspace.MainSource(starter);
            if (cEntry) starter.SetText(main, starter.ReadText(main).Replace("seconds", "dt"));
            else
            {
                starter.SetText("include/OnlyHeader.hpp", "#pragma once\n");
                starter.SetText("src/OnlySource.cpp", "// Existing source\n");
            }
            var directory = Path.GetFullPath(Path.Combine(output, $"Class-{language}-{Guid.NewGuid():N}"));
            var file = GuestWorkspace.CreateRecovered(starter, Path.Combine(directory, "Example.slyn"));
            Open(file);
            var archive = project!;
            var original = archive.ReadText(main);
            var manifest = archive.ReadText(GuestWorkspace.Manifest);
            CodeEditor.AppendText("\n// unsaved draft\n");
            var draftText = CodeEditor.Text;
            var count = archive.Entries.Count;
            var pair = new ExplorerClassFiles(cEntry ? "RondeTimer" : "RaceTimer");
            var usage = "";
            ExplorerSearch.Text = "main";
            await WithWizard(dialog =>
            {
                if (dialog.Title != (cEntry ? "Nieuwe C++-klasse" : "New C++ class") ||
                    !dialog.Create.IsDefault || !dialog.Cancel.IsCancel)
                    throw new InvalidOperationException("Wrong wizard language or keyboard actions.");
                foreach (var bad in new[] { "", "class", "char8_t", "co_return", "aux", "COM2", "_Foo", "A__B",
                    "../New", "9Test", "Test.hpp", "A B", "update", "elapsed", new string('A', 65) })
                    Reject(dialog, bad);
                if (!cEntry)
                {
                    Reject(dialog, "oNlyHeader");
                    Reject(dialog, "ONLYSource");
                }
                // A competing file can appear between typing the name and clicking Create.
                dialog.ClassName.Text = "NewOnDisk";
                using (new FileStream(guestWorkspace!.Safe("src/NewOnDisk.cpp"), FileMode.CreateNew, FileAccess.Write,
                    FileShare.Read | FileShare.Delete, 4096, FileOptions.DeleteOnClose))
                {
                    dialog.Create.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
                    if (!dialog.IsVisible || dialog.Create.IsEnabled || archive.Entries.Count != count)
                        throw new InvalidOperationException("A disk collision produced a partial class.");
                }
                dialog.ClassName.Text = pair.Name;
                if (cEntry) { dialog.Width = 380; dialog.MaxHeight = 450; }
                dialog.UpdateLayout();
                usage = dialog.Usage.Text.ReplaceLineEndings("\n");
                var corner = dialog.Create.TranslatePoint(new Point(dialog.Create.ActualWidth, dialog.Create.ActualHeight), dialog);
                if (!dialog.Create.IsEnabled || dialog.HeaderFile.Text != pair.Header || dialog.SourceFile.Text != pair.Source ||
                    !usage.Contains(cEntry ? "updateRondeTimer(dt);" : "myRaceTimer.update(seconds);") ||
                    dialog.Body.ScrollableWidth > 1 || corner.X > dialog.ActualWidth || corner.Y > dialog.ActualHeight)
                    throw new InvalidOperationException("Incomplete class preview or clipped wizard controls.");
                CaptureValueForm(dialog, output, $"explorer-class-{language}.png");
                dialog.Create.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
            });

            if (sourcePath != pair.Source || CodeEditor.IsReadOnly || CodeEditor.SyntaxHighlighting is null ||
                ProjectTree.SelectedItem is not TreeViewItem node || !Equals(node.Tag, ScriptFileAction + pair.Source) ||
                ExplorerSearch.Text.Length != 0 || !modified || archive.Entries.Count != count + 2 ||
                archive.ReadText(main) != draftText || archive.ReadText(GuestWorkspace.Manifest) != manifest ||
                !archive.ReadText(pair.Header).Contains("class " + pair.Name) ||
                !CodeEditor.Text.Contains($"#include \"{pair.Name}.hpp\"") || !CodeEditor.Text.Contains(pair.Name + "::update"))
                throw new InvalidOperationException("Pair creation changed the wrong document or failed to open the source.");
            await WithWizard(dialog =>
            {
                Reject(dialog, pair.Name.ToUpperInvariant());
                dialog.ClassName.Text = "Cancelled";
                dialog.DialogResult = false;
            });
            if (archive.Entries.Count != count + 2) throw new InvalidOperationException("Cancel changed the project.");
            OpenText(main);
            CodeEditor.Undo();
            if (CodeEditor.Text != original) throw new InvalidOperationException("Lost the previous document's undo history.");
            CodeEditor.Redo();
            OpenText(pair.Source);
            WriteProject(file, false);
            Open(file);
            if (sourcePath != pair.Source || project!.ReadText(main) != draftText || project.ReadText(GuestWorkspace.Manifest) != manifest)
                throw new InvalidOperationException("Reopening lost the active source, edited entry point or manifest.");
            var saved = ProjectArchive.Load(file);
            foreach (var path in new[] { pair.Header, pair.Source })
                if (saved.ReadText(path) != archive.ReadText(path) || project.ReadText(path) != archive.ReadText(path) ||
                    File.ReadAllText(guestWorkspace!.Safe(path)) != archive.ReadText(path))
                    throw new InvalidOperationException("Saved class mismatch in " + path);
            await Capture(Path.Combine(output, $"explorer-class-source-{language}.png"));

            // Connect the actual preview in this isolated fixture only so the linker also has to resolve update().
            OpenText(main);
            var lines = usage.Split('\n');
            var start = CodeEditor.Text.IndexOf("void sly_mod_update(", StringComparison.Ordinal);
            var brace = CodeEditor.Text.IndexOf('{', start);
            CodeEditor.Document.Insert(brace + 1, "\n    " + string.Join("\n    ", lines.Skip(4)) + "\n");
            CodeEditor.Document.Insert(0, lines[1] + "\n");
            var result = await BuildActiveGuest();
            if (result == null || !File.Exists(result.Package) || project.ReadText(GuestWorkspace.Manifest) != manifest)
                throw new InvalidOperationException("The generated class and usage example failed to build for " + main);
            report.Add($"{language} · {main} · {pair.Header} + {pair.Source} · {result.Package} · SHA-256 {result.Sha256}");
        }
        File.WriteAllLines(Path.Combine(output, "explorer-class-pass.txt"), report);

        async Task WithWizard(Action<ExplorerClassWindow> inspect)
        {
            var check = Dispatcher.InvokeAsync(() =>
            {
                var dialog = OwnedWindows.OfType<ExplorerClassWindow>().Single(window => window.IsVisible);
                try { inspect(dialog); }
                finally { if (dialog.IsVisible) dialog.Close(); }
            }, DispatcherPriority.ApplicationIdle);
            NewExplorerClass();
            await check.Task;
        }

        static void Reject(ExplorerClassWindow dialog, string name)
        {
            dialog.ClassName.Text = name;
            if (dialog.Create.IsEnabled || string.IsNullOrWhiteSpace(dialog.Feedback.Text))
                throw new InvalidOperationException("Invalid or conflicting class name accepted · " + name);
        }
    }
}
