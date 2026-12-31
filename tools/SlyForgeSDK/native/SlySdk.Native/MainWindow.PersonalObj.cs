using System.IO;
using System.Windows;
using System.Windows.Automation;
using System.Windows.Controls;
using Microsoft.Win32;

namespace SlySdk.Native;

public partial class MainWindow
{
    private readonly ComboBoxItem personalObjChoice = new();
    private IReadOnlyList<LocalPalMeshes.Entry>? indexedPersonalObjects;
    private bool BrowsingPersonalObj => current == "assets" && ReferenceEquals(AssetSource.SelectedItem, personalObjChoice);

    private void UpdateObjSourcePicker()
    {
        if (!AssetSource.Items.Contains(personalObjChoice)) AssetSource.Items.Add(personalObjChoice);
        bool configured = !string.IsNullOrEmpty(settings.PersonalObjDirectory);
        personalObjChoice.Content = T("Eigen OBJ-map", "My OBJ folder");
        personalObjChoice.Visibility = current == "assets" && configured ? Visibility.Visible : Visibility.Collapsed;
        var button = PalMeshSourcePicker;
        DockPanel.SetDock(button, Dock.Bottom);
        button.Visibility = current == "assets" && !BrowsingOriginalCharacters ? Visibility.Visible : Visibility.Collapsed;
        button.Margin = new Thickness(0, 4, 0, 0);
        button.Padding = new Thickness(4, 3, 4, 3);
        var caption = T("OBJ-map kiezen…", "Choose OBJ folder…");
        button.Content = caption;
        AutomationProperties.SetName(button, caption);
        button.ToolTip = T("Toon OBJ-modellen uit een map en haar directe submappen. Alleen een model dat je toevoegt komt in je project.",
            "Browse OBJ models in a folder and its immediate subfolders. Only models you add go into your project.");
        var menu = new ContextMenu();
        AddMenuAction(menu, caption, ChoosePalMeshes);
        if (configured)
        {
            AddMenuAction(menu, T("Map opnieuw lezen", "Refresh folder"), () => UsePersonalObjFolder(settings.PersonalObjDirectory!));
            AddMenuAction(menu, T("Map loskoppelen", "Disconnect folder"), ForgetPersonalObjFolder);
        }
        if (activeInstallation is { Region: "Europe" })
            AddMenuAction(menu, T("PAL-exports per level koppelen…", "Connect PAL exports by level…"), ChoosePalGameExports);
        button.ContextMenu = menu;
    }

    private void ChoosePalMeshes()
    {
        var dialog = new OpenFolderDialog
        {
            Title = T("Kies een map met OBJ-modellen", "Choose a folder of OBJ models"),
            InitialDirectory = Directory.Exists(settings.PersonalObjDirectory) ? settings.PersonalObjDirectory!
                : Environment.GetFolderPath(Environment.SpecialFolder.MyDocuments)
        };
        if (dialog.ShowDialog(this) == true) UsePersonalObjFolder(dialog.FolderName);
    }

    private void UsePersonalObjFolder(string directory)
    {
        var files = LocalPalMeshes.Index(directory);
        if (files.Count == 0)
            throw new InvalidDataException(T("Geen OBJ-bestanden gevonden. Kies een map met .obj-bestanden in de map zelf of één niveau lager.",
                "No OBJ files found. Choose a folder with .obj files at the top level or one level below."));
        settings.PersonalObjDirectory = Path.GetFullPath(directory);
        indexedPersonalObjects = files;
        WriteSettings();
        UpdateObjSourcePicker();
        if (!BrowsingPersonalObj) AssetSource.SelectedItem = personalObjChoice;
        else
        {
            gameTexturePage = 0;
            selecting = true;
            try { BrowserQuery.Clear(); }
            finally { selecting = false; }
            RefreshBrowser();
        }
    }

    private void ForgetPersonalObjFolder()
    {
        if (BrowsingPersonalObj) AssetSource.SelectedIndex = project == null ? 1 : 0;
        settings.PersonalObjDirectory = null;
        indexedPersonalObjects = null;
        WriteSettings();
        UpdateObjSourcePicker();
    }

    private BrowserItem[] PersonalObjModels()
    {
        if (settings.PersonalObjDirectory is not { Length: > 0 } directory || !Path.IsPathFullyQualified(directory)) return [];
        try { indexedPersonalObjects ??= LocalPalMeshes.Index(directory); }
        catch (Exception issue) when (issue is IOException or UnauthorizedAccessException)
        {
            Log(T("Kan de gekozen OBJ-map niet lezen. Kies de map opnieuw.",
                "Cannot read the selected OBJ folder. Choose the folder again."), true);
            return [];
        }
        var label = T("Eigen OBJ", "My OBJ");
        return indexedPersonalObjects.Select(file => new BrowserItem(Path.GetFileNameWithoutExtension(file.Path), file.Path,
            Source: file.World.Length == 0 ? label : $"{label} · {file.World}")).ToArray();
    }
}
