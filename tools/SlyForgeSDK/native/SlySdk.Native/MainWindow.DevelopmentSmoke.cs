using System.IO;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Threading;

namespace SlySdk.Native;

public partial class MainWindow
{
    private async Task SmokeWorkbenchV1(string output)
    {
        void Require(bool ok, string step)
        {
            if (!ok) throw new InvalidDataException("Studio workflow · " + step + "\n" + Status.Text);
            File.AppendAllText(Path.Combine(output, "checks.txt"), "PASS " + step + Environment.NewLine);
        }
        async Task Shot(string name)
        {
            await Dispatcher.Yield(DispatcherPriority.ApplicationIdle);
            UpdateLayout();
            await Capture(Path.Combine(output, name + ".png"));
        }
        void Fits(FrameworkElement child, FrameworkElement container, string label)
        {
            var top = child.TranslatePoint(new Point(), container);
            Require(child.IsVisible && child.ActualHeight > 10 && child.ActualWidth > 10 &&
                top.X >= -1 && top.Y >= -1 && top.X + child.ActualWidth <= container.ActualWidth + 1 &&
                top.Y + child.ActualHeight <= container.ActualHeight + 1, label);
        }
        foreach (var language in new[] { "nl", "en" })
        {
            Run("language-" + language);
            Run("home");
            Width = language == "nl" ? MinWidth : 1440;
            Height = language == "nl" ? MinHeight : 900;
            FontSize = language == "nl" ? 16 : 13;
            await Shot("home-" + language);
            Require(WelcomeActions.Children.OfType<Button>().Select(b => b.Tag as string)
                .SequenceEqual(new[] { "level-design-new", "pick-level", "campaign-studio", "builder", "rig-workshop",
                    "mobility-studio", "shader-studio", "blank-sdk", "component-builder" }) && WelcomeOpenButton.IsVisible && WelcomeNewButton.IsVisible && BuildToolsMenu.Visibility == Visibility.Collapsed, "home navigation " + language);
            foreach (var label in new[] { HubWorldsText, HubExamplesText, HubLibraryText, HubGameCaption, HubBuilderText })
            {
                var button = (Button)((FrameworkElement)label.Parent).Parent;
                var origin = label.TranslatePoint(new Point(),button);
                Require(origin.X + label.ActualWidth <= button.ActualWidth - 3, "navigation label " + label.Text);
            }
            foreach (var child in WelcomeActions.Children.OfType<Button>()) Fits(child, this, language + " · " + child.Tag);
        }
        var root = Directory.CreateDirectory(Path.Combine(output, "project")).FullName;
        var file = new ComponentProject(ComponentChoice.Message | ComponentChoice.Speed, "Harbor run", 15, false)
            .Create(root, "Harbor Run", "Workshop");
        Open(file);
        Require(IsGuestProject && HasEventEntryPoint && CanUseIdeActions, "builder opens editable entry point");
        var entry = CodeEditor.Text;
        foreach (var language in new[] { "en", "nl" })
        {
            Run("language-" + language);
            Run("overview");
            Width = language == "nl" ? MinWidth : 1440;
            Height = language == "nl" ? MinHeight : 900;
            FontSize = language == "nl" ? 16 : 13;
            await Shot("overview-" + language);
            var actions = OverviewPane.DevelopmentStrip;
            Require(DevelopmentMenus().All(item => item.Icon != null && item.Header is string { Length: >0 } && item.IsEnabled) &&
                actions.Children.Count == 5 && OverviewPane.ModuleCards.Items.Count == 6, "linked tools " + language);
            foreach (Button b in actions.Children) Fits(b, actions, language + " · " + b.Tag);
            Require(CreatePackageActions(guestWorkspace!).Items.OfType<MenuItem>().Any(item => Equals(item.Header, ReleaseWorkflowMenu.Header)) &&
                ExplorerSourceMenu().Items.OfType<MenuItem>().Any(item => Equals(item.Header, EventBindingMenu.Header)), "package and explorer actions " + language);
            ((Button)actions.Children[0]).RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
            Require(current == "scripts" && sourcePath == GuestWorkspace.CppMain && CodeEditor.Text == entry, "open main from overview " + language);
        }
        Run("language-en");
        var before = project!.ReadText(GuestWorkspace.Manifest);
        var assist = CreateRuntimeAssist();
        assist.ShowActivated = false;
        assist.Show();
        try
        {
            assist.World.IsChecked = false;
            assist.Tick.IsChecked = true;
            assist.Trigger.SelectedIndex = 1;
            assist.Hud.IsChecked = true;
            Require(assist.Insert.IsEnabled, "component C++ supports event generation");
            ApplyRuntimeAssist(assist);
        }
        finally { assist.Close(); }
        var source = CodeEditor.Text;
        Require(source.Contains("SLY_EVENT(") && source.Contains("return show_message();"), "original component kept alongside callback");
        var build = await BuildActiveGuest() ?? throw new InvalidOperationException(Status.Text);
        Require(permissionProposal?.Hints.Codes.SequenceEqual(["events.subscribe", "input.read"]) == true &&
            project.ReadText(GuestWorkspace.Manifest) == before, "linked WASM suggests only missing permissions");
        OpenText(GuestWorkspace.Manifest);
        var review = CreateGuestDependenciesEditor(before);
        review.ShowActivated = false;
        review.Show();
        try
        {
            review.SelectPermissions.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
            ApplyGuestDependencies(before, review.Result);
        }
        finally { review.Close(); }
        var approved = await BuildActiveGuest() ?? throw new InvalidOperationException(Status.Text);
        Require(permissionProposal == null && !GuestLibrary.InspectBuild(approved).Enabled, "review updates manifest without auto-enabling");
        var target = Directory.CreateDirectory(Path.Combine(output, "release")).FullName;
        var manager = CreateReleaseManager(T);
        manager.ShowActivated = false;
        manager.Show();
        try
        {
            manager.Notes.Text = "Watch your running speed in km/h. Jump to see your current jump button in the HUD.";
            await manager.Compile();
            Require(manager.Export.IsEnabled, "reviewed project builds for release · " + manager.Feedback.Text);
            await manager.Publish(target);
            var package = Directory.EnumerateFiles(target, "*.sly3mod", SearchOption.AllDirectories).Single();
            var info = await Task.Run(() => GuestLibrary.Inspect(package));
            Require(!info.Enabled && info.Permissions.Contains("ui.draw") && info.Permissions.Contains("input.read") &&
                info.Permissions.Contains("events.subscribe") && ProjectArchive.FileHash(package).Equals(manager.Fingerprint.Text, StringComparison.OrdinalIgnoreCase),
                "package independently inspected · " + manager.Fingerprint.Text);
        }
        finally { manager.Close(); }
        Open(file);
        Require(project!.ReadText(GuestWorkspace.CppMain) == source && project.Entries.ContainsKey("src/dashboard.cpp"),
            "reopened source preserves both components and binding");
        var shaderFile = Path.Combine(output, "glsl", "Studio Look.slyn");
        Open(GuestWorkspace.CreateRecovered(GuestShaders.Starter("Studio Look", "SlyForge"), shaderFile));
        OpenText(GuestShaders.Fragment);
        foreach (var language in new[] { "nl", "en" })
        {
            Run("language-" + language);
            Width = language == "nl" ? MinWidth : 1440;
            Height = language == "nl" ? MinHeight : 900;
            FontSize = language == "nl" ? 16 : 13;
            OpenText(GuestShaders.Fragment);
            // A shader opens in Visual. Test both views through the same buttons as the user.
            if (language == "en") ShaderPreviewButton.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
            await Shot("glsl-visual-" + language);
            CheckShaderViewBounds(language == "nl");
            Require(ShaderStage.IsVisible && ShaderStage.ActualHeight > 60 && !CodeEditor.IsVisible,
                "Visual shader workspace " + language);
            ShaderCodeButton.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
            await Shot("glsl-" + language);
            Require(IsGuestProject && GuestShaders.Stages.All(path => VisibleScriptFiles().Contains(path)),
                "GLSL project tabs " + string.Join(", ", VisibleScriptFiles().Take(8)));
            Require(CodeEditor.SyntaxHighlighting == glslHighlighting && !CodeEditor.IsReadOnly && CodeEditor.Text.Contains("sfShade"),
                $"GLSL source {language} · {sourcePath} · {CodeEditor.SyntaxHighlighting?.Name} · read-only={CodeEditor.IsReadOnly}");
            Require(CodeEditor.IsVisible && !ShaderStage.IsVisible && CodeEditor.ActualWidth > 60 &&
                CodeEditor.ActualHeight > 60, $"GLSL workspace {language} · {CodeEditor.ActualWidth} × {CodeEditor.ActualHeight}");
            foreach (var button in new[] { CheckShaderButton, ShaderExamplesButton, ShaderHelpButton })
                Fits(button, ShaderBar, "GLSL " + button.Content);
        }
        var builtShader = await GuestBuild.Build(guestWorkspace!, project!.Snapshot(), CancellationToken.None, _ => {});
        Require(builtShader.RequiresLibrary && builtShader.BuiltInfo?.Id == GuestShaders.Id
            && GuestLibrary.Inspect(builtShader.Package).Permissions.Contains("world.read")
            && File.ReadAllBytes(builtShader.Wasm).AsSpan().IndexOf("slyforge.shaders.1"u8) >= 0,
            "GLSL travels in the approved module");
        ReportShaderError("common.glsl:2: example diagnostic");
        Require(sourcePath == GuestShaders.Common && CodeEditor.TextArea.Caret.Line == 2, "GLSL diagnostic selects its source line");
        // A missing model used to go unnoticed on upgrades because the previous
        // install left its copy in Assets. Exercise the clean template itself.
        StartProject("Harbor Workshop", "SlyForge", true);
        Require(scene.Count == 7 && scene.Select(item => item.Asset).Distinct().Count() == 6 &&
                scene.All(item => project!.Entries.ContainsKey(item.Asset)),
            "Harbor Workshop loads all seven placements from six packaged GLB models");
    }
}
