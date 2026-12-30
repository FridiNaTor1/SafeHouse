using System.IO;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Input;
using System.Windows.Threading;

namespace SlySdk.Native;

public partial class MainWindow
{
    private async Task SmokeNativeSource(string output, string build, bool editFixture)
    {
        Width = 1280;
        Height = 720;
        CreateModProject("Survey Jetpack · C++ build", "SlyForge", ModKinds().Single(template => template.Id == "gadgets"));
        Run("platform-mode");
        var config = SafeHouseNativeBuild.ReadConfiguration(build);
        if (!LinkNativeCheckout(config.SourceDirectory, config.BuildDirectory))
            throw new InvalidOperationException("Could not link the C++ build.");
        var archiveSource = AddProjectSource("gadget", ".cpp", "int sdk_project_fixture() { return 1; }\n");
        var savedProject = Path.Combine(output, "cpp-project.slyn");
        var sourcePackage = Path.Combine(output, "cpp-source-package.sly3mod");
        var file = ResolveCheckoutSource(JetpackEngineFile)!;
        var diskSource = File.ReadAllText(file);
        WriteProject(savedProject, export: false);
        Run("language-nl");
        Width = MinWidth;
        OpenText(archiveSource);
        RequireVisibleActions(NativeProjectSaveButton, NativeProjectExportButton);
        if (NativeCompileButton.IsVisible || NativeContextOutput.IsVisible
            || !NativeContextSourcePath.Text.Contains(archiveSource, StringComparison.Ordinal)
            || NativeContextSourcePath.ToolTip is not string sourceLocation || !sourceLocation.StartsWith(savedProject, StringComparison.Ordinal))
            throw new InvalidOperationException("Archived C++ does not show its .slyn storage target.");
        const string editedProjectSource = "int sdk_project_fixture() { return 2; }\n";
        CodeEditor.Text = editedProjectSource;
        Run("save");
        WriteProject(sourcePackage, export: true);
        if (ProjectArchive.Load(savedProject).ReadText(archiveSource) != editedProjectSource
            || ProjectArchive.Load(sourcePackage).ReadText(archiveSource) != editedProjectSource
            || File.ReadAllText(file) != diskSource)
            throw new InvalidOperationException("Project C++ did not save and export independently from the engine checkout.");
        await Capture(Path.Combine(output, "cpp-project-source-narrow.png"));

        OpenJetpackEngine();
        if (current != "scripts" || sourcePath != JetpackEngineFile || CodeEditor.IsReadOnly
            || CodeEditor.SyntaxHighlighting is null || !NativeCompileButton.IsVisible || !NativeSaveButton.IsVisible
            || JetpackRuntimeSource.FindEntry(CodeEditor.Text) < 0)
            throw new InvalidOperationException("Jetpack did not open the editable C++ in Scripts.");
        Run("language-en");
        RequireVisibleActions(NativeSaveButton, NativeCompileButton, NativeContextBuildFolder);
        if (NativeProjectSaveButton.IsVisible || NativeProjectExportButton.IsVisible
            || NativeContextSourcePath.Text != file || !NativeContextBuild.Text.Contains(config.Target, StringComparison.Ordinal)
            || !NativeContextBuild.Text.Contains(config.BuildDirectory, StringComparison.Ordinal)
            || !NativeContextOutput.IsVisible || !NativeContextTitle.Text.Contains("checkout", StringComparison.Ordinal))
            throw new InvalidOperationException("Linked C++ does not show its file, CMake build information, or output.");
        await Capture(Path.Combine(output, "cpp-engine-source-narrow.png"));
        Width = 1280;
        await Capture(Path.Combine(output, "cpp-source.png"));
        var original = CodeEditor.Text;

        if (editFixture)
        {
            if (!File.Exists(Path.Combine(config.SourceDirectory, "slyforge-smoke-fixture")))
                throw new InvalidOperationException("Use an isolated CMake fixture for an intentional compiler failure.");
            try
            {
                CodeEditor.Text = "#error SLYFORGE_SMOKE_EXPECTED_ERROR\n" + original;
                if (!NativeSaveButton.IsEnabled || project!.Entries.ContainsKey(JetpackEngineFile))
                    throw new InvalidOperationException("The C++ buffer got stored in the .slyn project.");
                await CompileNativeSource();
                await Dispatcher.Yield(DispatcherPriority.ApplicationIdle);
                if (builtRuntime is not null) throw new InvalidOperationException("A failing C++ build was accepted.");
                var rows = (ListBox)OutputPane.FindName("Entries");
                var diagnostic = rows.Items.Cast<object>().FirstOrDefault(row => row.ToString() is { } entry
                    && entry.Contains("SLYFORGE_SMOKE_EXPECTED_ERROR", StringComparison.Ordinal)
                    && entry.Contains(JetpackEngineFile, StringComparison.OrdinalIgnoreCase));
                if (diagnostic is null) throw new InvalidOperationException("The real compiler error had no navigation target.");
                EditorJump(2);
                rows.SelectedItem = diagnostic;
                rows.RaiseEvent(new KeyEventArgs(Keyboard.PrimaryDevice, PresentationSource.FromVisual(rows), 0, Key.Enter)
                    { RoutedEvent = Keyboard.KeyDownEvent });
                if (sourcePath != JetpackEngineFile || CodeEditor.TextArea.Caret.Line != 1)
                    throw new InvalidOperationException("The compiler error did not open its C++ source line.");
                await Capture(Path.Combine(output, "cpp-compiler-error.png"));
            }
            finally
            {
                CodeEditor.Text = original;
                SaveCurrentCheckoutSource();
            }
        }

        await CompileNativeSource();
        await Dispatcher.Yield(DispatcherPriority.ApplicationIdle);
        if (!File.Exists(builtRuntime) || !NativeTestButton.IsVisible || File.ReadAllText(file) != original)
            throw new InvalidOperationException("The build did not return a runnable executable or modify only its own source.");
        if (NativeContextOutput.ToolTip is not string runtimeTip || runtimeTip != builtRuntime)
            throw new InvalidOperationException("The linked source context does not show the actual compiled executable.");
        if (!editFixture && activeInstallation is { } game && File.Exists(Path.Combine(config.SourceDirectory, "Sly3-Release", "modgadget.cpp")))
        {
            var compiledGame = game with { RuntimePath = builtRuntime, RuntimeDependencyDirectories = builtRuntimeDependencies };
            await SafeHousePlaytest.RequireCapability(compiledGame, SafeHouseGadgetModels.VersionArgument,
                SafeHouseGadgetModels.Version, "Could not start the compiled runtime with its own DLL dependencies.", CancellationToken.None);
        }
        await Capture(Path.Combine(output, "cpp-build-succeeded.png"));
        Width = MinWidth;
        RequireVisibleActions(NativeSaveButton, NativeCompileButton, NativeTestButton, NativeContextBuildFolder);
        await Capture(Path.Combine(output, "cpp-engine-build-narrow.png"));
        OpenText(archiveSource);
        if (CodeEditor.Text != editedProjectSource || NativeCompileButton.IsVisible || NativeContextOutput.IsVisible)
            throw new InvalidOperationException("Switching between equally named C++ sources lost an archive or checkout context.");
        OpenJetpackDefinition();
        if (CodeEditor.IsReadOnly || sourcePath is null || !SafeHouseGadgetDefinitions.IsSource(sourcePath) || NativeSourceContext.IsVisible)
            throw new InvalidOperationException("Returning to project JSON did not restore the script workspace.");
        File.WriteAllText(Path.Combine(output, "native-source-pass.txt"),
            $"PASS · archived C++ save and source-package export · compact NL/EN context · separate linked C++ · actual CMake output · JSON return\n"
            + (editFixture ? "PASS · actual compiler error opens the original source at line 1\n" : "")
            + $"Build target: {builtRuntime}\n");

        void RequireVisibleActions(params Button[] actions)
        {
            UpdateLayout();
            if (!NativeSourceContext.IsVisible || NativeContextSourcePath.ActualWidth < 35 || CodeEditor.ActualHeight < 120)
                throw new InvalidOperationException("The compact C++ context leaves insufficient space for navigation or source.");
            foreach (var button in actions)
            {
                if (!button.IsVisible) throw new InvalidOperationException($"Missing context action: {button.Name}");
                var bounds = button.TransformToAncestor(NativeSourceContext).TransformBounds(new Rect(button.RenderSize));
                if (bounds.Right > NativeSourceContext.ActualWidth + 1 || bounds.Bottom > NativeSourceContext.ActualHeight + 1)
                    throw new InvalidOperationException($"Clipped C++ context action: {button.Name}");
            }
        }
    }
}
