using System.IO;
using System.Text.Json;
using System.Text.Json.Nodes;
using System.Windows;
using System.Windows.Automation;
using System.Windows.Controls;
using System.Windows.Threading;

namespace SlySdk.Native;

public partial class MainWindow
{
    // Called only for a freshly opened, private Studio Look v2 copy. Never export,
    // start a game, install a package or write back to the bundled project.
    private async Task SmokeStudioProfiles(string output, string file, ProjectArchive starter)
    {
        if (!IsSmokeTest() || !SameProject(projectPath, file) || !ShaderEditing || project is not { } copy ||
            copy.Manifest["projectGuid"]?.ToString() == starter.Manifest["projectGuid"]?.ToString())
            throw new InvalidOperationException("Studio Look v2 · expected private copy");
        static void Need(bool ok, string detail)
        {
            if (!ok) throw new InvalidDataException("Studio Look v2 · " + detail);
        }
        JsonObject Read() => GuestShaderPipeline.Parse(copy.ReadText(GuestShaders.Pipeline));
        static string Identify(JsonObject pipe) => CurrentStudioProfile(PassIds(pipe), GuestShaderPipeline.Values(pipe));
        static double Value(JsonObject pipe, string key) => GuestShaderPipeline.Values(pipe)[key];
        var original = Read();
        var originalText = copy.ReadText(GuestShaders.Pipeline);
        var originalPasses = PassIds(original);
        Need(Identify(original) == "balanced" && originalText == starter.ReadText(GuestShaders.Pipeline),
            "unchanged starter opens on Balanced");
        var button = studioProfileButton ?? throw new InvalidDataException("No profile action");
        Need(AutomationProperties.GetAutomationId(button) == "ShaderEffectProfile", "profile button");
        var geometry = new List<object>();

        async Task<ContextMenu> OpenMenu()
        {
            button.BringIntoView();
            await System.Windows.Threading.Dispatcher.Yield(DispatcherPriority.ApplicationIdle);
            button.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
            await System.Windows.Threading.Dispatcher.Yield(DispatcherPriority.ApplicationIdle);
            var menu = button.ContextMenu ?? throw new InvalidDataException("Missing profile menu");
            menu.UpdateLayout();
            Need(menu.IsOpen && menu.Items.Count == 3, "three profile choices");
            return menu;
        }
        async Task Pick(string id)
        {
            var menu = await OpenMenu();
            var option = menu.Items.OfType<MenuItem>().Single(x => x.Tag as string == id);
            try
            {
                Need(option.IsEnabled && option.IsVisible, "available " + id);
                option.RaiseEvent(new RoutedEventArgs(MenuItem.ClickEvent));
            }
            finally { menu.IsOpen = false; }
            await System.Windows.Threading.Dispatcher.Yield(DispatcherPriority.ApplicationIdle);
            Need(Identify(Read()) == id && AutomationProperties.GetName(button).EndsWith(StudioProfileName(id),
                StringComparison.Ordinal), "profile applied " + id);
        }

        foreach (var language in new[] { "nl", "en" })
        {
            bool nl = language == "nl";
            Run("language-" + language);
            Width = nl ? MinWidth : 1440;
            Height = nl ? MinHeight : 910;
            FontSize = nl ? 16 : 13;
            await System.Windows.Threading.Dispatcher.Yield(DispatcherPriority.ApplicationIdle);
            button.BringIntoView();
            await System.Windows.Threading.Dispatcher.Yield(DispatcherPriority.ApplicationIdle);
            UpdateLayout();
            CheckShaderViewBounds(nl);
            var label = (TextBlock)button.Content;
            var expected = nl ? "Profiel · Gebalanceerd" : "Profile · Balanced";
            var origin = button.TranslatePoint(new Point(), InspectorDock);
            var measured = new TextBlock { Text = label.Text, TextWrapping = label.TextWrapping,
                FontSize = label.FontSize, FontFamily = label.FontFamily, FontWeight = label.FontWeight };
            measured.Measure(new Size(label.ActualWidth, double.PositiveInfinity));
            Need(button.IsVisible && button.IsEnabled && button.Focusable && label.Text == expected + " ▾" &&
                label.ActualWidth > 35 && measured.DesiredSize.Height <= label.ActualHeight + 1 &&
                origin.X >= -1 && origin.Y >= -1 && origin.X + button.ActualWidth <= InspectorDock.ActualWidth + 1 &&
                origin.Y + button.ActualHeight <= InspectorDock.ActualHeight + 1, language + " · profile label clipped");
            CaptureValueForm(this, output, $"profiles-{language}.png");
            var menu = await OpenMenu();
            try
            {
                var titles = nl ? new[] { "Snel", "Gebalanceerd", "Kwaliteit" } : new[] { "Fast", "Balanced", "Quality" };
                for (int i = 0; i < titles.Length; ++i)
                {
                    var item = (MenuItem)menu.Items[i];
                    var pos = item.TranslatePoint(new Point(), menu);
                    var width = new TextBlock { Text = titles[i], FontFamily = item.FontFamily,
                        FontWeight = item.FontWeight, FontSize = item.FontSize };
                    width.Measure(new Size(double.PositiveInfinity, double.PositiveInfinity));
                    Need(item.IsVisible && item.IsEnabled && item.IsChecked == (i == 1) &&
                        item.Header as string == titles[i] && item.ActualWidth >= width.DesiredSize.Width + 10 &&
                        item.ActualHeight >= width.DesiredSize.Height - 1 && pos.X >= -1 && pos.Y >= -1 &&
                        pos.X + item.ActualWidth <= menu.ActualWidth + 1 && pos.Y + item.ActualHeight <= menu.ActualHeight + 1,
                        language + " · menu bounds " + titles[i]);
                }
                CaptureCinematicMenu(menu, Path.Combine(output, $"profiles-menu-{language}.png"));
                geometry.Add(new { language, button.ActualWidth, button.ActualHeight, measuredHeight = measured.DesiredSize.Height,
                    labelHeight = label.ActualHeight, menuWidth = menu.ActualWidth, menuHeight = menu.ActualHeight });
            }
            finally { menu.IsOpen = false; }
            Need(copy.ReadText(GuestShaders.Pipeline) == originalText, "opening menu cannot edit the pipeline");
        }

        // Prove that a custom fragment and a non-profile numeric edit survive all three actions.
        const string note = "\n// private profile check\n";
        var fragment = CodeEditor.Document;
        fragment.Insert(fragment.TextLength, note);
        var custom = copy.ReadText(GuestShaders.Fragment);
        Need(custom == starter.ReadText(GuestShaders.Fragment) + note, "custom fragment");
        ShaderPreviewButton.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
        var fog = shaderFields[PipelineFieldPrefix + "airFog"].Slider;
        Need(ShaderStage.IsVisible && !CodeEditor.IsVisible && fog.IsEnabled, "visual pipeline controls");
        fog.Value = .02;
        Need(Value(Read(), "airFog") == .02, "visual slider writes to the open copy");
        string before = copy.ReadText(GuestShaders.Pipeline);
        var untouched = Read();
        OpenPipelineSource(this, new RoutedEventArgs());
        var pipeline = CodeEditor.Document;
        Need(sourcePath == GuestShaders.Pipeline && pipeline != fragment && pipeline.Text == before,
            "visual edit reaches the pipeline source");
        pipeline.Insert(pipeline.TextLength, "\n");
        ShaderPreviewButton.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
        ShaderCodeButton.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
        Need(sourcePath == GuestShaders.Fragment && CodeEditor.Document == fragment && fragment.Text == custom &&
            copy.ReadText(GuestShaders.Pipeline) == before + "\n" && fog.Value == .02,
            "GLSL returns to the same fragment without discarding the dirty pipeline tab");
        UndoShader(ShaderUndo, new RoutedEventArgs());
        Need(pipeline.Text == before && fragment.Text == custom && copy.ReadText(GuestShaders.Pipeline) == before,
            "cross-document undo restores only the JSON edit");
        ShaderPreviewButton.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
        await Pick("fast");
        var fast = Read();
        Need(PassIds(fast).SequenceEqual(originalPasses.Where(k => k is not ("occlusion" or "reflection"))) &&
            Value(fast, "aaMode") == 1 && Value(fast, "airLamp") == 0 &&
            Value(fast, "ssrReach") == Value(original, "ssrReach") && Value(fast, "aoStrength") == Value(original, "aoStrength"),
            "Fast disables only the costliest two screen passes and retains their values");
        UndoShader(ShaderUndo, new RoutedEventArgs());
        Need(copy.ReadText(GuestShaders.Pipeline) == before && Identify(Read()) == "balanced", "one undo restores previous JSON");
        UndoShader(ShaderRedo, new RoutedEventArgs());
        Need(Identify(Read()) == "fast", "redo restores Fast");
        await Pick("quality");
        var quality = Read();
        Need(PassIds(quality).SequenceEqual(originalPasses) && Value(quality, "aaMode") == 3 &&
            Value(quality, "aaJitter") == 1 && Value(quality, "ssrReach") == 1800 &&
            Value(quality, "ssrStrength") == .34, "Quality restores pass order and requests TAA");
        await Pick("balanced");
        Need(JsonNode.DeepEquals(Read(), untouched), "Balanced restores authored starter values without changing unrelated controls");
        EditPipeline(pipe => pipe["params"]!["contact"] = 0.13);
        Need(Identify(Read()) == "custom" && AutomationProperties.GetName(button).EndsWith("Custom", StringComparison.Ordinal),
            "manual effect change shows Custom");
        UndoShader(ShaderUndo, new RoutedEventArgs());
        Need(Identify(Read()) == "balanced", "undo manual value");

        // A debug buffer cannot silently disappear. The other choices remain available.
        EditPipeline(pipe => pipe["debug"] = "ssrConfidence");
        var inspect = await OpenMenu();
        try { Need(!((MenuItem)inspect.Items[0]).IsEnabled && ((MenuItem)inspect.Items[2]).IsEnabled, "protect SSR output"); }
        finally { inspect.IsOpen = false; }
        UndoShader(ShaderUndo, new RoutedEventArgs());
        Need(JsonNode.DeepEquals(Read(), untouched), "debug selection restored");

        await Pick("quality");
        Need(modified && !playtestRunning && shaderLink == null && SameProject(projectPath, file), "manual project edit only");
        Save(false);
        var saved = ProjectArchive.Load(file);
        var savedPipe = GuestShaderPipeline.Parse(saved.ReadText(GuestShaders.Pipeline));
        Need(!modified && Identify(savedPipe) == "quality" && JsonNode.DeepEquals(savedPipe, quality) &&
            Value(savedPipe, "airFog") == .02 && saved.ReadText(GuestShaders.Fragment) == custom &&
            saved.ReadText(GuestWorkspace.Manifest) == starter.ReadText(GuestWorkspace.Manifest) &&
            saved.ReadText(GuestShaders.Vertex) == starter.ReadText(GuestShaders.Vertex) &&
            saved.ReadText(GuestShaders.Common) == starter.ReadText(GuestShaders.Common), "saved profile and custom sources");
        File.WriteAllText(Path.Combine(output, "profiles-pass.json"), JsonSerializer.Serialize(new
        {
            profiles = StudioProfileIds, initial = Identify(original), persisted = Identify(savedPipe),
            undo = true, redo = true, customFragment = true, preservedPipelineTab = true, noPlaytest = true, geometry
        }));
    }
}
