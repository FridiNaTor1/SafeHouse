using System.IO;
using System.Windows.Threading;

namespace SlySdk.Native;

public partial class MainWindow
{
    // Use the supplied snapshot as a read-only fixture. All writes stay in the smoke folder.
    private async Task SmokeCGuest(string output, string file)
    {
        const string main = GuestWorkspace.CMain;
        var snapshot = ProjectArchive.Load(Path.GetFullPath(file));
        if (!GuestWorkspace.IsGuest(snapshot) || GuestWorkspace.MainSource(snapshot) != main ||
            snapshot.Entries.Keys.Any(path => path.EndsWith(".cpp", StringComparison.Ordinal)))
            throw new InvalidDataException("Pass a C-only .slyn created with SlyForge.Cli new c.");

        var root = Path.Combine(output, "C Guest");
        var copy = GuestWorkspace.CreateRecovered(snapshot, Path.Combine(root, "Example.slyn"));
        Open(copy);
        await Dispatcher.Yield(DispatcherPriority.ApplicationIdle);
        CheckEditor();
        Run("guestManifest");
        if (sourcePath != GuestWorkspace.Manifest)
            throw new InvalidOperationException("The C project could not open manifest.json.");
        Run("guestMain");
        CheckEditor();

        const string marker = "\n// C-only SDK save\n";
        CodeEditor.AppendText(marker);
        var expected = CodeEditor.Text;
        Save(false);
        var saved = ProjectArchive.Load(copy);
        if (saved.ReadText(main) != expected || File.ReadAllText(Path.Combine(root, main)) != expected ||
            saved.Entries.ContainsKey(GuestWorkspace.CppMain) || File.Exists(Path.Combine(root, GuestWorkspace.CppMain)))
            throw new InvalidOperationException("Saving must update both copies of main.c without creating main.cpp.");

        Open(copy);
        await Dispatcher.Yield(DispatcherPriority.ApplicationIdle);
        CheckEditor();
        if (CodeEditor.Text != expected) throw new InvalidOperationException("Reopening lost the C edit.");
        var result = await BuildActiveGuest();
        if (result == null || !File.Exists(result.Package))
            throw new InvalidOperationException("The reopened C project did not build a .sly3mod.");
        await Capture(Path.Combine(output, "c-guest.png"));
        File.WriteAllText(Path.Combine(output, "c-guest-ok.txt"), $"{copy}\n{result.Package}\n{result.Sha256}\n");

        void CheckEditor()
        {
            if (!IsGuestProject || platformDeveloperMode || sourcePath != main || CodeEditor.IsReadOnly ||
                CodeEditor.SyntaxHighlighting == null || CodeSourceLanguage.Text != "C · WebAssembly" ||
                !VisibleScriptFiles().Contains(main) || CanGenerateModelBindings)
                throw new InvalidOperationException($"C workspace mismatch. Opened {sourcePath}, language {CodeSourceLanguage.Text}, " +
                    $"read-only {CodeEditor.IsReadOnly}, C++ bindings {CanGenerateModelBindings}.");
        }
    }
}
