using System.IO;
using System.Windows;
using System.Windows.Controls;

namespace SlySdk.Native;

public partial class MainWindow
{
    private async Task SmokePlatformMode(string output)
    {
        Width = MinWidth;
        Height = 720;
        var root = Directory.CreateDirectory(Path.Combine(output, Guid.NewGuid().ToString("N"))).FullName;
        var engine = Directory.CreateDirectory(Path.Combine(root, "Sly3-Release")).FullName;
        var file = Path.Combine(engine, "gadget.cpp");
        const string original = "void StartJetpack() {} // engine_only_fixture\n";
        const string draft = "// pending_platform_change\n";
        File.WriteAllText(file, original);
        settings.NativeSourceDirectory = root; // simulate an existing Alpha preference
        try
        {
            CreateModProject("Jetpack", "Smoke", ModKinds().Single(kind => kind.Id == "gadgets"));
            Run("scripts");
            AssertIsolated();
            var json = sourcePath;
            if (json is null || !SafeHouseGadgetDefinitions.IsSource(json)) throw new InvalidOperationException("Expected Jetpack JSON.");
            var edited = CodeEditor.Text + "\n ";
            CodeEditor.Text = edited;
            foreach (var route in new[] { "jetpack-engine", "vehicle-engine", "native-open", "native-build",
                         "native-save", "native-test", "native-configure", "native-build-settings", "help-gadget-runtime",
                         ScriptFileAction + JetpackEngineFile, ScriptFileAction + JetpackRuntimeSource.ReferenceKey })
                Run(route);
            await CompileNativeSource();
            OpenText(JetpackEngineFile);
            UseText(JetpackRuntimeSource.ReferenceKey);
            if (sourcePath != json || CodeEditor.Text != edited || CurrentCppCheckout() is not null
                || checkoutDocuments.Count != 0 || nativeBuildCancellation is not null || ResolveCheckoutSource(JetpackEngineFile) is not null)
                throw new InvalidOperationException("Engine command bypassed mode or changed the project buffer.");
            await Capture(Path.Combine(output, "jetpack-nl.png"));

            PlatformModeMenu.RaiseEvent(new RoutedEventArgs(MenuItem.ClickEvent));
            Run("jetpack-engine");
            Run("language-en");
            if (!platformDeveloperMode || sourcePath != JetpackEngineFile || CodeEditor.IsReadOnly || CodeEditor.Text != original
                || !NativeCompileButton.IsVisible || !NativeSaveButton.IsVisible)
                throw new InvalidOperationException("Explicit mode did not open the fixture.");
            CodeEditor.Text += draft;
            await Capture(Path.Combine(output, "engine-en.png"));
            Run("platform-mode");
            AssertIsolated();
            if (sourcePath != json || CodeEditor.Text != edited || !modified) throw new InvalidOperationException("Lost project draft.");
            var projectId = documentSession!.ProjectId;
            var archive = Path.Combine(output, Guid.NewGuid().ToString("N"), "Jetpack.slyn");
            foreach (var export in new[] { false, true })
            {
                var forbiddenFile = Path.Combine(root, "Jetpack" + (export ? ".sly3mod" : ".slyn"));
                try { WriteProject(forbiddenFile, export); throw new InvalidOperationException("Wrote inside engine checkout."); }
                catch (InvalidDataException) when (!File.Exists(forbiddenFile)) { }
            }
            if (documentSession!.ProjectId != projectId || projectPath != null || !modified || CodeEditor.Text != edited)
                throw new InvalidOperationException("Refusing a project destination disturbed the working copy.");
            WriteProject(archive, false);
            Run("save");
            if (File.ReadAllText(file) != original || ProjectArchive.Load(archive).ReadText(json) != edited
                || project!.Entries.Keys.Any(IsEngine))
                throw new InvalidOperationException("Project and platform storage mixed.");
            Run("platform-mode");
            if (CodeEditor.Text != original + draft) throw new InvalidOperationException("Lost engine draft.");
            Open(archive);
            Run("scripts");
            AssertIsolated();
            if (CodeEditor.Text != edited) throw new InvalidOperationException("Lost saved project source.");
            Run("platform-mode");
            if (CodeEditor.Text != original + draft) throw new InvalidOperationException("Project reopen discarded engine draft.");
            Run("save");
            if (File.ReadAllText(file) != original + draft) throw new InvalidOperationException("Explicit save failed.");
            CreateModProject("Coupe", "Smoke", ModKinds().Single(kind => kind.Id == "rc-vehicle"));
            Run("overview");
            var modules = (ItemsControl)OverviewPane.FindName("ModuleCards");
            if (!HasVehicleAddon || modules.Items.Cast<object>().Any(item => item.ToString()!.Contains("vehicle-engine")))
                throw new InvalidOperationException("Unexpected vehicle overview.");
            Run("scripts");
            Run("vehicle-engine");
            AssertIsolated();
            await Capture(Path.Combine(output, "coupe-en.png"));
            var forbidden = Path.Combine(engine, "Forbidden", "Bad.slyn");
            try
            {
                GuestWorkspace.Create(forbidden);
                throw new InvalidOperationException("Guest project creation entered the checkout.");
            }
            catch (InvalidDataException) when (!Directory.Exists(Path.GetDirectoryName(forbidden))) { }
            var guestPath = GuestWorkspace.Create(Path.GetFullPath(Path.Combine(output, Guid.NewGuid().ToString("N"), "Smoke.slyn")));
            Run("platform-mode");
            Open(guestPath);
            Run("platform-mode");
            Run("native-build");
            Run(ScriptFileAction + JetpackEngineFile);
            AssertIsolated();
            if (!IsGuestProject || PlatformModeMenu.IsEnabled || sourcePath != "src/main.cpp" || !GuestCompileButton.IsVisible)
                throw new InvalidOperationException("The C++ mod route did not stay in guest mode.");
            var header = AddProjectSource("local", ".hpp", "#pragma once\n");
            var code = AddProjectSource("local", ".cpp", "int f() { return 7; }\n");
            Run("save");
            Open(guestPath);
            AssertIsolated();
            if (header != "include/local.hpp" || code != "src/local.cpp" || !ProjectScriptPaths().Contains("manifest.json")
                || project?.ReadText(code) != "int f() { return 7; }\n" || project.ReadText(header) != "#pragma once\n"
                || File.ReadAllText(file) != original + draft) throw new InvalidOperationException("Guest roundtrip altered unrelated data.");
            await Capture(Path.Combine(output, "guest-en.png"));
            File.WriteAllText(Path.Combine(output, "platform-mode-pass.txt"),
                "PASS synthetic checkout | Jetpack JSON | guarded commands/search/tabs/tree/help | explicit editor | draft restoration | separate disk saves | project reopen | Coupe | engine overlap rejected | guest .cpp and .hpp");
        }
        finally { checkoutDocuments.Clear(); }

        static bool IsEngine(string file) => IsCheckoutSource(file) || IsRuntimeReference(file);
        static IEnumerable<string> Tags(ItemsControl parent) => parent.Items.OfType<TreeViewItem>()
            .SelectMany(node => Tags(node).Prepend(node.Tag as string ?? ""));
        void AssertIsolated()
        {
            UpdateLayout();
            foreach (var button in ScriptActions.Children.OfType<Button>().Where(button => button.IsVisible))
            {
                var bounds = button.TransformToAncestor(ScriptActions).TransformBounds(new Rect(button.RenderSize));
                if (bounds.Left < -1 || bounds.Right > ScriptActions.ActualWidth + 1
                    || bounds.Bottom > ScriptActions.ActualHeight + 1 || button.ActualWidth + 1 < button.DesiredSize.Width - button.Margin.Left - button.Margin.Right)
                    throw new InvalidOperationException($"Clipped script action: {button.Name}");
            }
            if (platformDeveloperMode || NativeSourceButton.IsVisible || NativeCompileButton.IsVisible
                || NativeBuildMenu.Visibility != Visibility.Collapsed || HelpChapters.Any(chapter => chapter.Id == "GadgetRuntime")
                || VisibleScriptFiles().Any(IsEngine) || ScriptTabItems.Items.Cast<SourceTab>().Any(tab => IsEngine(tab.Value))
                || Tags(ProjectTree).Any(tag => tag == "jetpack-engine" || tag.StartsWith(ScriptFileAction) && IsEngine(tag[ScriptFileAction.Length..]))
                || FindScriptLines(text => text.Contains("engine_only_fixture"), 1).Any())
                throw new InvalidOperationException($"Engine source leaked into {project?.Category}.");
        }
    }
}
