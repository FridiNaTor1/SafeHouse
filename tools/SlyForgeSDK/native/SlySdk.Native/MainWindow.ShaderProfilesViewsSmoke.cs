using System.IO;
using System.Text.Json;
using System.Windows;
using System.Windows.Automation;
using System.Windows.Controls;
using System.Windows.Input;
using System.Windows.Threading;

namespace SlySdk.Native;

public partial class MainWindow
{
    private void CheckShaderViewBounds(bool nl)
    {
        void Check(Button control, string caption, string key)
        {
            var origin = control.TranslatePoint(new Point(), ShaderBar);
            var text = new TextBlock { Text = caption, FontFamily = control.FontFamily,
                FontSize = control.FontSize, FontWeight = control.FontWeight };
            text.Measure(new Size(double.PositiveInfinity, double.PositiveInfinity));
            if (!control.IsVisible || !control.Focusable || control.Content as string != caption ||
                AutomationProperties.GetAcceleratorKey(control) != key ||
                control.ActualWidth + 1 < text.DesiredSize.Width + control.Padding.Left + control.Padding.Right ||
                control.ActualHeight + 1 < text.DesiredSize.Height ||
                origin.X < -1 || origin.Y < -1 || origin.X + control.ActualWidth > ShaderBar.ActualWidth + 1 ||
                origin.Y + control.ActualHeight > ShaderBar.ActualHeight + 1)
                throw new InvalidDataException($"Shader view · {caption} · bounds, label or shortcut");
        }
        Check(ShaderPreviewButton, nl ? "Visueel" : "Visual", "Alt+1");
        Check(ShaderCodeButton, "GLSL", "Alt+2");
        if (ShaderSurface.ActualWidth >= 700) Check(ShaderSplitButton, nl ? "Beide" : "Split", "Alt+3");
        else if (ShaderSplitButton.IsVisible) throw new InvalidDataException("Split in narrow editor");
    }

    private async Task SmokeShaderViews(string output, string file)
    {
        static void Need(bool condition, string detail)
        {
            if (!condition) throw new InvalidDataException("Shader views · " + detail);
        }
        static void Click(Button button) => button.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
        if (!IsSmokeTest() || project is not { } p || !SameProject(projectPath, file) || !ShaderEditing ||
            HasPipeline(p) || playtestRunning || shaderLink != null || modified)
            throw new InvalidOperationException("Expected private, unmodified shader starter");
        var hash = ProjectArchive.FileHash(file);
        var original = GuestShaders.Stages.Append(GuestWorkspace.Manifest).ToDictionary(key => key, key => p.ReadText(key));
        var host = Environment.GetCommandLineArgs().Contains("--shader-host");
        var live = ShaderLive.IsChecked;
        LoadShaderExample("luna-notte");
        Click(ShaderCodeButton);
        var document = CodeEditor.Document;
        const string note = "\n// Unsaved · niet opgeslagen\n";
        document.Insert(document.TextLength, note);
        Click(ShaderPreviewButton);
        await System.Windows.Threading.Dispatcher.Yield(DispatcherPriority.ApplicationIdle);
        Need(ShaderStage.IsVisible && !CodeEditor.IsVisible && ShaderInspector.IsVisible, "visual editor");
        if (!stageImage) Click(StagePicture);
        Need(ShaderPreview.IsVisible, "still frame opt-in");
        shaderFields["radius"].Slider.Value = 4;
        shaderFields["intensity"].Slider.Value = 65;
        await ShaderPreview.Pending;
        var fragment = p.ReadText(GuestShaders.Fragment);
        var manifest = p.ReadText(GuestWorkspace.Manifest);
        var good = ShaderPreview.After.Source;
        Need(modified && fragment.EndsWith(note, StringComparison.Ordinal) && ShaderCatalog.Read(fragment)["radius"] == 4 &&
            ShaderStrength.Read(manifest)?.Value == .65 && ShaderPreview.IsCurrent &&
            ShaderPreview.CurrentLook == "luna-notte" && good != null, "hand edit plus live colour parameters");
        if (ShaderLive.IsEnabled) ShaderLive.IsChecked = true;
        var selection = ShaderLive.IsChecked;
        var history = shaderHistory;
        var send = ShaderSend.IsEnabled;
        var restore = ShaderRestore.IsEnabled;

        void Unchanged(string text, string? error, string context)
        {
            Need(project == p && SameProject(projectPath, file) && ProjectArchive.FileHash(file) == hash &&
                modified && sourcePath == GuestShaders.Fragment && CodeEditor.Document == document &&
                document.Text == text && p.ReadText(GuestShaders.Fragment) == text &&
                p.ReadText(GuestWorkspace.Manifest) == manifest && shaderHistory == history &&
                shaderFields["radius"].Slider.Value == 4 && shaderFields["intensity"].Slider.Value == 65 &&
                shaderError == error && ShaderLive.IsChecked == selection && ShaderSend.IsEnabled == send &&
                ShaderRestore.IsEnabled == restore && shaderLink == null && !playtestRunning, context);
        }

        Need(!TryShaderViewShortcut(Key.D2, ModifierKeys.Control) &&
            !TryShaderViewShortcut(Key.D2, ModifierKeys.Control | ModifierKeys.Alt) &&
            TryShaderViewShortcut(Key.D2, ModifierKeys.Alt) && CodeEditor.IsVisible && !ShaderStage.IsVisible,
            "Alt+2 only");
        Unchanged(fragment, null, "unsaved source and parameters in GLSL");
        bool split = ShaderSplitButton.IsVisible;
        Need(TryShaderViewShortcut(Key.D3, ModifierKeys.Alt) == split && CodeEditor.IsVisible &&
            ShaderStage.IsVisible == split, "split only when space permits");
        Need(TryShaderViewShortcut(Key.D1, ModifierKeys.Alt), "Alt+1");
        await ShaderPreview.Pending;
        Unchanged(fragment, null, "return to visual");
        Need(ShaderPreview.IsCurrent && ShaderPreview.After.Source == good, "reuse last valid preview");
        CaptureValueForm(this, output, "views-visual.png");
        Click(ShaderCodeButton);
        if (host) Need(await CheckShaderSources(), "valid GLSL · " + shaderError);

        const string invalid = "\nvec3 broken(";
        document.Insert(document.TextLength, invalid);
        if (host)
            Need(!await CheckShaderSources() && !shaderPassed && !string.IsNullOrEmpty(shaderError),
                "syntax rejected by shader host");
        else
            // This branch verifies presentation only. The optional host path above
            // checks the actual compiler and never substitutes this diagnostic.
            ReportShaderError($"src/post.frag:{document.LineCount}:13: incomplete function declaration");
        string? error = shaderError;
        string message = ShaderFeedback.Text;
        int count = ShaderDiagnostics.Children.Count;
        Need(!string.IsNullOrEmpty(error) && !string.IsNullOrEmpty(message) && (host || count == 1), "error visible");
        Click(ShaderPreviewButton);
        await System.Windows.Threading.Dispatcher.Yield(DispatcherPriority.ApplicationIdle);
        await ShaderPreview.Pending;
        Unchanged(fragment + invalid, error, "unsaved syntax error in visual");
        Need(!ShaderPreview.IsCurrent && ShaderPreview.After.Source == good && !ShaderPreview.ExportResult.IsEnabled &&
            ShaderPreview.ResultLabel.Text.StartsWith(T("Vorig resultaat", "Previous result"), StringComparison.Ordinal) &&
            ShaderFeedback.Text == message && ShaderDiagnostics.Children.Count == count, "stale preview is labelled and blocked");
        CaptureValueForm(this, output, "views-error-visual.png");
        Click(ShaderCodeButton);
        Unchanged(fragment + invalid, error, "syntax and diagnostic after return");
        Need(!shaderPassed && ShaderFeedback.Text == message && ShaderDiagnostics.Children.Count == count &&
            CodeEditor.IsVisible, "same error in GLSL");
        CaptureValueForm(this, output, "views-error-glsl.png");
        UndoShader(ShaderUndo, new RoutedEventArgs());
        Click(ShaderPreviewButton);
        await ShaderPreview.Pending;
        Unchanged(fragment, null, "one undo recovers the valid edit");
        Need(ShaderPreview.IsCurrent && ShaderPreview.CurrentLook == "luna-notte", "preview recovers");
        ShaderLive.IsChecked = live;
        for (int i = 0; i < 10 && shaderHistory?.CanUndo == true; i++) UndoShader(ShaderUndo, new RoutedEventArgs());
        Need(original.All(pair => pair.Value == p.ReadText(pair.Key)) && hash == ProjectArchive.FileHash(file),
            "all private edits reversible");
        shaderView = ShaderView.Split;
        LayoutShaderView(true);
        File.WriteAllText(Path.Combine(output, "views-pass.json"), JsonSerializer.Serialize(new
        {
            diagnostic = host ? "host" : "fixture", split, stalePreview = true, undo = true, unsaved = true,
            liveSelection = selection, launched = false
        }));
    }
}
