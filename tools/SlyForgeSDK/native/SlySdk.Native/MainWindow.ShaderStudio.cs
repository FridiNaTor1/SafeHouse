using System.Diagnostics;
using System.Windows;
using System.Windows.Automation;
using System.Windows.Controls;
using System.Windows.Controls.Primitives;
using System.Windows.Input;
using System.Windows.Media;

namespace SlySdk.Native;

public partial class MainWindow
{
    private enum ShaderView { Split, Code, Preview }
    private ShaderView shaderView = ShaderView.Preview;
    private double shaderRatio = .49;
    private bool shaderSplit;
    private string? shaderLanguage;
    private bool ShaderEditing => current == "scripts" && IsGuestProject && GuestShaders.Source(sourcePath);
    private Brush ShaderBrush(string key) => (Brush)FindResource(key);

    private void ResetShaderSession()
    {
        CancelShaderCheck();
        ResetShaderImages();
        ResetLutPanel();
        shaderHistory = null;
        shaderLanguage = null;
        shaderError = null;
        shaderPassed = false;
        shaderView = ShaderView.Preview;
        ResetShaderStage();
        shaderDrag = null;
        ResetShaderTest();
    }

    private void ShowShaderBar(bool visible)
    {
        visible &= IsGuestProject;
        ShaderBar.Visibility = ShaderSize.Visibility = visible ? Visibility.Visible : Visibility.Collapsed;
        // Reserve a stable gutter while the translated pass labels reflow.
        ShaderInspector.Visibility = visible && IsGuestProject ? Visibility.Visible : Visibility.Collapsed;
        ScriptToolbar.Visibility = visible ? Visibility.Collapsed : Visibility.Visible;
        if (current == "scripts") InspectorHeading.Text = visible ? "Shader Studio" : T("Symboolbrowser", "Symbol Browser");
        if (!visible)
        {
            CancelShaderCheck();
            CancelShaderImages();
            lutPanel?.Reading?.Cancel();
            LayoutShaderView(false);
            return;
        }

        ShaderExamplesButton.Content = T("Voorbeelden ▾", "Examples ▾");
        ShaderHelpButton.Content = T("Functies ▾", "Functions ▾");
        ShaderPreviewButton.Content = T("Visueel", "Visual");
        ShaderSplitButton.Content = T("Beide", "Split");
        Label(ShaderPreviewButton, T("Visueel · bekijk het voorbeeld en pas effecten aan", "Visual · preview and edit effects") + " · Alt+1");
        Label(ShaderCodeButton, T("GLSL · bewerk de broncode", "GLSL · edit source code") + " · Alt+2");
        Label(ShaderSplitButton, T("Beide · code en voorbeeld naast elkaar", "Split · code and preview side by side") + " · Alt+3");
        ShaderSymbolHeading.Text = T("Functies in dit bestand", "Functions in this file");
        ShaderLights.ConfigureLanguage(settings.Language != "en", HasPipeline(project));
        ShaderGuide.Content = T("Handleiding", "Studio guide");
        ShaderReset.Content = T("Herstel", "Reset");
        ShaderReset.ToolTip = T("Herstel de GLSL-waarden en intensiteit van dit voorbeeld.", "Reset the GLSL values and intensity for this example.");
        Label(ShaderUndo, T("Ongedaan maken", "Undo") + " · Ctrl+Z");
        Label(ShaderRedo, T("Opnieuw", "Redo") + " · Ctrl+Y");
        Label(ShaderSaveButton, T("Project opslaan", "Save project") + " · .slyn");
        Label(ShaderExportButton, T("Mod exporteren", "Export mod") + " · .sly3mod");
        Label(ShaderAuthor, T("Auteur en versie wijzigen", "Edit author and version"));
        ShaderPlayGuide.Text = ShortcutTip(
            "F5 bouwt in een tijdelijk profiel. Controleer de rechten. Vergelijk je stijl met Uit in Shaders. Sluit de test om terug te keren.",
            "F5 builds in a temporary profile. Review permissions. Compare your look with Off under Shaders. Close the test to return.");
        if (shaderLanguage != settings.Language)
        {
            BuildShaderControls();
            shaderLanguage = settings.Language;
        }
        LayoutShaderView(true);
        RefreshShaderEditor();

        static void Label(Button button, string text)
        {
            button.ToolTip = text;
            AutomationProperties.SetName(button, text);
        }
    }

    private void ResizeShaderView(object sender, SizeChangedEventArgs e)
    {
        if (e.WidthChanged && ShaderBar.Visibility == Visibility.Visible) LayoutShaderView(true);
        if (e.HeightChanged) LimitShaderConsole(ShaderEditing && ShaderSurface.IsVisible);
    }

    private void ShaderSurfaceVisibility(object sender, DependencyPropertyChangedEventArgs args) =>
        LimitShaderConsole(ShaderEditing && ShaderSurface.IsVisible);

    private double? priorShaderConsoleLimit;

    private void LimitShaderConsole(bool visible)
    {
        // Keep the user's actual splitter position. Temporarily reserve enough
        // room to compare an image even on a small display at high text scale.
        var console = Shell.RowDefinitions[4];
        if (!visible)
        {
            if (priorShaderConsoleLimit is double limit) console.MaxHeight = limit;
            priorShaderConsoleLimit = null;
            return;
        }
        if (ShaderSurface.ActualHeight <= 0) return;
        priorShaderConsoleLimit ??= console.MaxHeight;
        var available = ShaderSurface.ActualHeight + console.ActualHeight;
        var limitForPreview = Math.Min(priorShaderConsoleLimit.Value, Math.Max(82, Math.Floor(available - 282)));
        // At fractional DPI the two rounded grid rows can give back different
        // totals on consecutive passes. Don't resize the console in response
        // to its own rounding. Real splitter/window changes still accumulate.
        if (Math.Abs(console.MaxHeight - limitForPreview) > 3)
            console.MaxHeight = limitForPreview;
    }

    private void SwitchShaderView(object sender, RoutedEventArgs e)
    {
        if (!ShaderEditing) return;
        if (sender == ShaderSplitButton && ShaderSurface.ActualWidth < 700) return;
        // Keep the same open documents, diagnostics, history and live session. Showing
        // a view never recompiles, saves, applies a profile or replaces a source.
        if (sender == ShaderPreviewButton && restoreWorkspaceLayout != null) ToggleEditorFocus();
        shaderView = sender == ShaderPreviewButton ? ShaderView.Preview :
                     sender == ShaderSplitButton ? ShaderView.Split : ShaderView.Code;
        if (shaderView == ShaderView.Code && sourcePath == GuestShaders.Pipeline &&
            project?.Entries.ContainsKey(GuestShaders.Fragment) == true)
            OpenText(GuestShaders.Fragment);
        LayoutShaderView(true);
        if (shaderView == ShaderView.Code) CodeEditor.Focus();
        else if (shaderView == ShaderView.Preview)
        {
            if (studioProfileButton is { IsVisible: true } profile) profile.Focus();
            else if (PipelinePanel.IsVisible) PipelinePanel.Focus();
            else ShaderPreviewButton.Focus();
        }
    }

    private void LayoutShaderView(bool visible)
    {
        LimitShaderConsole(visible && ShaderSurface.IsVisible);
        bool split = visible && shaderView == ShaderView.Split && ShaderSurface.ActualWidth >= 700;
        bool preview = visible && (split || shaderView == ShaderView.Preview || (stageLaunch && shaderView == ShaderView.Split));
        bool code = !preview || split;
        if (shaderSplit && !split && ShaderSourceColumn.ActualWidth + ShaderPreviewColumn.ActualWidth > 0)
            shaderRatio = Math.Clamp(ShaderSourceColumn.ActualWidth /
                (ShaderSourceColumn.ActualWidth + ShaderPreviewColumn.ActualWidth), .28, .72);
        ShaderSourceColumn.MinWidth = split ? 290 : 0;
        ShaderPreviewColumn.MinWidth = split ? 350 : 0;
        if (!split || !shaderSplit)
        {
            ShaderSourceColumn.Width = new GridLength(split ? shaderRatio : code ? 1 : 0, GridUnitType.Star);
            ShaderPreviewColumn.Width = new GridLength(split ? 1 - shaderRatio : preview ? 1 : 0, GridUnitType.Star);
            ShaderDividerColumn.Width = new GridLength(split ? 5 : 0);
        }
        shaderSplit = split;
        ShaderSplitter.Visibility = split ? Visibility.Visible : Visibility.Collapsed;
        ShaderStage.Visibility = preview ? Visibility.Visible : Visibility.Collapsed;
        if (visible) CodeEditor.Visibility = code ? Visibility.Visible : Visibility.Collapsed;
        ShaderSplitButton.Visibility = visible && ShaderSurface.ActualWidth >= 700 ?
            Visibility.Visible : Visibility.Collapsed;
        SetToolbarActive(ShaderCodeButton, code && !split);
        SetToolbarActive(ShaderPreviewButton, preview && !split);
        SetToolbarActive(ShaderSplitButton, split);
    }

    private void RevealShaderCode()
    {
        if (CodeEditor.Visibility != Visibility.Visible)
        {
            shaderView = ShaderView.Split;
            LayoutShaderView(true);
        }
    }

    private bool TryShaderViewShortcut(Key key, ModifierKeys modifiers)
    {
        if (!ShaderEditing || modifiers != ModifierKeys.Alt) return false;
        var target = key switch
        {
            Key.D1 => ShaderPreviewButton, Key.D2 => ShaderCodeButton,
            Key.D3 when ShaderSplitButton.IsVisible => ShaderSplitButton, _ => null
        };
        if (target is not { IsVisible: true, IsEnabled: true }) return false;
        SwitchShaderView(target, new RoutedEventArgs());
        return true;
    }

    private bool HandleShaderShortcut(KeyEventArgs e)
    {
        if (!ShaderEditing || e.IsRepeat) return false;
        if (TryShaderViewShortcut(e.Key == Key.System ? e.SystemKey : e.Key, Keyboard.Modifiers))
            return e.Handled = true;
        if ((e.Key == Key.F5 || (e.Key == Key.S || e.Key == Key.Enter) && Keyboard.Modifiers.HasFlag(ModifierKeys.Control)) &&
            Keyboard.FocusedElement is TextBox active && shaderFields.Values.FirstOrDefault(x => x.Number == active) is { } field)
            field.Slider.Focus();
        if (Keyboard.Modifiers != ModifierKeys.Control) return false;
        if (e.Key == Key.Enter && !ShaderInspector.IsKeyboardFocusWithin) CheckShaderClick(this, e);
        else if (e.Key is Key.Z or Key.Y && Keyboard.FocusedElement is not TextBoxBase &&
                 (ShaderInspector.IsKeyboardFocusWithin || ShaderBar.IsKeyboardFocusWithin || ShaderStage.IsKeyboardFocusWithin))
            UndoShader(e.Key == Key.Z ? ShaderUndo : ShaderRedo, e);
        else return false;
        return e.Handled = true;
    }

    private void ShaderMetadata(object sender, RoutedEventArgs e) => Try(() =>
    {
        if (!ShaderEditing) return;
        EditProjectMetadata();
        RefreshShaderEditor();
    });

    private void ShaderGuideClick(object sender, RoutedEventArgs e) => Try(() => OpenHelpChapter("Shaders"));

    private static void OpenShaderLab() =>
        Process.Start(new ProcessStartInfo("https://mr-shakos.github.io/SafeHouse/slyforge/lab/") { UseShellExecute = true })?.Dispose();

    private void RefreshShaderEditor()
    {
        if (!ShaderEditing || project is not { } p) return;
        int n = p.Entries.TryGetValue(sourcePath!, out var bytes) ? bytes.Length : 0;
        ShaderSize.Text = $"{n:N0} / 16 384 B";
        ShaderSize.Foreground = ShaderBrush(n > 16384 ? "Failure" : "Muted");
        try
        {
            int section = GuestShaders.DraftSectionBytes(p);
            ShaderSize.ToolTip = T("Pakketsectie", "Package section") + $" · {section:N0} / 65 536 B";
            if (section > GuestShaders.MaxSectionBytes) ShaderSize.Foreground = ShaderBrush("Failure");
        }
        catch (System.IO.InvalidDataException issue)
        {
            ShaderSize.Foreground = ShaderBrush("Warning");
            ShaderSize.ToolTip = issue.Message;
        }
        string version = HasPipeline(p) ? "v2" : "v1";
        string title = p.Name.EndsWith(" " + version, StringComparison.Ordinal) ? p.Name : p.Name + " · " + version;
        ShaderProject.Text = $"{title} · {p.Version}";
        ShaderProject.ToolTip = ShaderProject.Text + "\n" + T("Pakketnaam", "Package name") + " · " + p.Name;
        ShaderAuthorLabel.Text = T("Auteur", "Author") + " · " + p.Author + "  ↗";
        ShaderExamplesButton.IsEnabled = GuestShaders.Stages.All(p.Entries.ContainsKey);
        UpdateShaderTest();
        UpdateShaderFeedback();
        RefreshShaderControls(p);
    }

    private void ShaderExamples(object sender, RoutedEventArgs e) => ShaderExampleChoices().IsOpen = true;

    private ContextMenu ShaderExampleChoices(Func<string?>? chooseFolder = null)
    {
        var menu = new ContextMenu { PlacementTarget = ShaderExamplesButton, Placement = PlacementMode.Bottom };
        AddShaderStarters(menu, chooseFolder);
        menu.Items.Add(new MenuItem { Header = T("Vervang drie GLSL-bestanden en intensiteit · Ctrl+Z herstelt",
            "Replace three GLSL files and intensity · Ctrl+Z restores"), IsEnabled = false });
        string active = project == null ? "" : ShaderCatalog.Identify(project.ReadText(GuestShaders.Fragment));
        foreach (var look in ShaderCatalog.Presets)
        {
            var item = new MenuItem { Header = T(look.Nl, look.En), ToolTip = T(look.DescriptionNl, look.DescriptionEn),
                IsChecked = active == look.Id };
            item.Click += (_, _) => Try(() => LoadShaderExample(look.Id));
            menu.Items.Add(item);
        }
        return menu;
    }

    private void ShaderHelp(object sender, RoutedEventArgs e)
    {
        var menu = new ContextMenu { PlacementTarget = ShaderHelpButton, Placement = PlacementMode.Bottom };
        void Row(string title, string path)
        {
            var item = new MenuItem { Header = title, IsEnabled = project?.Entries.ContainsKey(path) == true };
            item.Click += (_, _) => Try(() => { OpenText(path); if (ShaderEditing) RevealShaderCode(); });
            menu.Items.Add(item);
        }
        Row("post.frag   ·   vec3 sfShade(vec3 rgb, vec2 uv)", GuestShaders.Fragment);
        Row("common.glsl   ·   " + T("Hulpfuncties", "Shared functions"), GuestShaders.Common);
        Row("screen.vert   ·   vec2 sfVertex(vec2 uv)", GuestShaders.Vertex);
        if (HasPipeline(project)) Row("pipeline.json   ·   " + T("Renderstappen", "Render passes"), GuestShaders.Pipeline);
        Row("manifest.json   ·   sf_shader_strength", GuestWorkspace.Manifest);
        menu.Items.Add(new Separator());
        var list = new [] {
            "sfSample(uv)   ·   RGB", "sfDepth(uv)   ·   " + T("Diepte", "Scene depth"),
            "sfWorld(uv)   ·   XYZ", "pixel   ·   " + T("UV per pixel", "UV per pixel"),
            "sfSceneWeather()   ·   " + T("Neerslag en flits", "Precipitation and flash"),
            "time   ·   " + T("Seconden", "Seconds"), "sfLampCount()   ·   0–8",
            "sfLampPos(i)   ·   XYZ + " + T("straal", "radius"), "sfLampColor(i)   ·   RGB",
            "for (int i = 0; i < 4; ++i) { … }   ·   1–8"
        };
        foreach (var line in list)
            menu.Items.Add(new TextBlock { Text = line, Margin = new Thickness(12, 3, 10, 3) });
        menu.Items.Add(new TextBlock { Text = T("common.glsl en post.frag delen één lus.", "common.glsl and post.frag share one loop."), Margin = new Thickness(12, 3, 10, 3) });
        menu.Items.Add(new Separator());
        var handbook = new MenuItem { Header = T("Handleiding voor Shader Studio", "Shader Studio guide") };
        handbook.Click += ShaderGuideClick;
        menu.Items.Add(handbook);
        var lab = new MenuItem { Header = T("Open de online editor", "Open the online editor") };
        lab.Click += (_, _) => Try(OpenShaderLab);
        menu.Items.Add(lab);
        menu.IsOpen = true;
    }
}
