using System.Windows;
using System.Windows.Automation;
using System.Windows.Controls;
using System.Windows.Controls.Primitives;
using System.Windows.Input;
using System.Windows.Media;

namespace SlySdk.Native;

public partial class MainWindow
{
    private void UpdateToolbarLanguage()
    {
        Set(ToolbarNew, "Nieuw project", "New project", "Nieuw project · Ctrl+N", "New project · Ctrl+N");
        Set(ToolbarOpen, "Open project", "Open project", "Open een .slyn-project · Ctrl+O", "Open a .slyn project · Ctrl+O");
        Set(SaveProjectButton, "Project opslaan", "Save project", "Project opslaan · Ctrl+S", "Save project · Ctrl+S");
        Set(ToolbarUndo, "Ongedaan maken", "Undo", "Maak de laatste bewerking ongedaan.", "Undo the last edit.");
        Set(ToolbarRedo, "Opnieuw", "Redo", "Herhaal de ongedaan gemaakte bewerking.", "Redo the last undone edit.");

        Section(ToolbarHome, ToolbarHomeCaption, "Start", "Start",
            "Open recente projecten en kies een SafeHouse-installatie · Ctrl+1",
            "Open recent projects and choose a SafeHouse installation · Ctrl+1");
        Section(ProjectOverviewButton, ToolbarProjectCaption, "Project", "Project",
            "Bekijk projectgegevens, bewerk metadata en open de projectscène · Ctrl+2",
            "Review project details, edit metadata, and open the project scene · Ctrl+2");
        Section(ToolbarNewWorld, ToolbarNewWorldCaption, "Nieuwe wereld", "New world",
            "Genereer een bewerkbare wereld of begin met een lege kaart in een nieuw project.",
            "Generate an editable world or create an empty map in a new project.");
        Section(ToolbarWorlds, ToolbarWorldsCaption, "Levels", "Levels",
            "Bekijk de werelden van je gekoppelde installatie · Ctrl+3",
            "Browse worlds in the connected installation · Ctrl+3");
        Section(ToolbarAssets, ToolbarAssetsCaption, "Modellen en animatie", "Models and animation",
            "Bekijk en bewerk modellen, texturen en skeletten · Ctrl+4",
            "Browse and edit models, textures, and rigs · Ctrl+4");
        Section(ToolbarShader, ToolbarShaderCaption, "Shader Studio", "Shader Studio",
            "Bewerk een shader of begin een nieuw shaderproject.",
            "Edit a shader or start a new shader project.");
        Section(ToolbarScripts, ToolbarScriptsCaption, "Scripts", "Scripts",
            "Open de editor voor Lua, JSON, C++ en originele Splice-scripts · Ctrl+5",
            "Open the editor for Lua, JSON, C++, and original Splice scripts · Ctrl+5");

        Section(ModTestWorldButton, ModTestWorldLabel, "Testwereld", "Test world",
            "Start de mod op een vlakke vloer met Sly’s originele besturing.",
            "Run the mod on a flat floor with Sly’s original controls.");
        ModTestWorldMenu.Header = ModTestWorldLabel.Text;

        Section(ToolbarValidate, ToolbarValidateCaption, "Controleer", "Validate",
            "Controleer projectbestanden en scripts op fouten.",
            "Check project files and scripts for errors.");
        AutomationProperties.SetName(ToolbarValidate, T("Controleer project", "Validate project"));
        AutomationProperties.SetName(ExportActionButton, T("Exporteer project of mod", "Export project or mod"));
        UpdatePlaytestControls();
        Set(ToolbarGuide, "Aan de slag", "Getting started",
            "Aan de slag · Ctrl+F1\nAPI-naslag · F1", "Getting started · Ctrl+F1\nAPI reference · F1");
        GettingStartedMenu.Header = T("Aan de slag", "Getting started");

        Section(SceneMoveTool, SceneMoveCaption, "Verplaats", "Move",
            "Bewerk X, Y en Z van het geselecteerde scèneobject in de inspector · W",
            "Edit X, Y, and Z for the selected scene object in the Inspector · W");
        Section(SceneRotateTool, SceneRotateCaption, "Draai", "Rotate",
            "Bewerk de Y-rotatie van het geselecteerde scèneobject in de inspector · E",
            "Edit Y rotation for the selected scene object in the Inspector · E");
        Section(SceneScaleTool, SceneScaleCaption, "Schaal", "Scale",
            "Bewerk de uniforme schaal van het geselecteerde scèneobject in de inspector · R",
            "Edit uniform scale for the selected scene object in the Inspector · R");
        UpdateToolbarSelection();

        void Set(Button button, string nameNl, string nameEn, string tipNl, string tipEn)
        {
            button.ToolTip = ShortcutTip(tipNl, tipEn);
            AutomationProperties.SetName(button, T(nameNl, nameEn));
        }

        void Section(Button button, TextBlock caption, string nameNl, string nameEn, string tipNl, string tipEn)
        {
            caption.Text = T(nameNl, nameEn);
            Set(button, nameNl, nameEn, tipNl, tipEn);
        }
    }

    // On a small screen the expanded material controls can otherwise consume
    // the whole 3D view. Preserve the user's open/closed state and scroll only
    // the material controls, keeping the heading and model in view.
    private void ResizeSceneWorkspace(object sender, SizeChangedEventArgs e)
    {
        if (e.HeightChanged)
            SurfacePreview.MaxHeight = Math.Max(48, Math.Min(e.NewSize.Height * .42, e.NewSize.Height - 270));
    }

    private void UpdateToolbarSelection()
    {
        RefreshWorkBar();
        OfflineLabel.Text = T("Lokaal voorbeeld", "Local preview");
        OfflineLabel.ToolTip = T("Je bewerkt een lokale kopie van je project.", "You are editing a local project preview.");
        UpdateWorkspaceHighlight();
        SceneMoveTool.Visibility = SceneRotateTool.Visibility = SceneScaleTool.Visibility = SceneToolDivider.Visibility
            = current == "scene" ? Visibility.Visible : Visibility.Collapsed;
    }

    private void UpdateWorkspaceHighlight()
    {
        var page = current switch
        {
            "worlds" => "pick-level", "textures" => "assets",
            "scripts" when ShaderEditing => "shader-studio", _ => current
        };
        foreach (var button in ToolbarNavigation.Children.OfType<Button>())
            SetToolbarActive(button, (string)button.Tag == page);
        SetToolbarActive(ToolbarGuide, page == "docs");
    }

    private void SetToolbarActive(Button button, bool active)
    {
        AutomationProperties.SetItemStatus(button, active ? T("Actieve werkruimte", "Active workspace") : "");
        if (active)
        {
            button.Background = (Brush)FindResource("Selected");
            button.BorderBrush = (Brush)FindResource("AccentHover");
        }
        else
        {
            button.ClearValue(Control.BackgroundProperty);
            button.ClearValue(Control.BorderBrushProperty);
        }
    }

    private bool TryToolbarShortcut(KeyEventArgs e)
    {
        if (current != "scene" || Keyboard.Modifiers != ModifierKeys.None
            || Keyboard.FocusedElement is TextBoxBase or PasswordBox or ComboBox
            || e.OriginalSource is TextBoxBase or PasswordBox or ComboBox)
            return false;
        var transform = e.Key switch { Key.W => "position", Key.E => "rotation", Key.R => "scale", _ => null };
        if (transform is null) return false;
        e.Handled = true;
        if (!e.IsRepeat) FocusSceneTransform(transform);
        return true;
    }

    private void OpenGettingStarted(object sender, RoutedEventArgs e) => OpenHelpChapter("SDK");

    private void OpenSceneTransform(object sender, RoutedEventArgs e)
    {
        if (sender is Button { Tag: string action }) FocusSceneTransform(action);
    }

    private void FocusSceneTransform(string action)
    {
        if (selected is null)
        {
            Log(T("Selecteer eerst een object in de projectscène.", "Select an object in the project scene first."));
            return;
        }
        if (restoreWorkspaceLayout is not null) ToggleEditorFocus();
        Run(action);
    }
}
