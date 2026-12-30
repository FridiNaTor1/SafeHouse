using System.Globalization;
using System.IO;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Media;

namespace SlySdk.Native;

public sealed record ProjectOverviewInfo(
    string Name, string? ProjectPath, string Author, string Version, string Description, string Target, string Region,
    int SceneObjects, int Models, int Textures, int Scripts, int WorldEdits,
    bool? ValidationPassed, string? PackagePath, bool PlayableChanges, ImageSource? Cover = null, string? Category = null,
    string? CategoryId = null, int GadgetVariants = 0, string? BuildTarget = null, string? BuildPayload = null,
    string? BuildIssue = null, bool ValidationRunning = false, string? BuildSource = null,
    string? PlaytestIssue = null, string? PlaytestLabel = null, string? PlaytestTip = null, bool PlaytestEnabled = false,
    bool VehicleAddon = false, bool TestWorldEnabled = false, bool PlatformDeveloper = false, bool Guest = false,
    string? GuestMain = null);

public sealed partial class ProjectOverviewView : UserControl
{
    public event Action<string>? ActionRequested;

    public ProjectOverviewView()
    {
        InitializeComponent();
        ModuleCards.Tag = 2;
        ShowProject(null, false);
    }

    public void ShowProject(ProjectOverviewInfo? project, bool english, string playtestKey = "F5")
    {
        string T(string nl, string en) => english ? en : nl;
        var culture = CultureInfo.GetCultureInfo(T("nl-BE", "en-US"));
        string Number(int? value) => value?.ToString("N0", culture) ?? "—";
        string Empty(string? value, string fallback = "—") => string.IsNullOrWhiteSpace(value) ? fallback : value;
        Module Card(string action, string title, string description, string icon) =>
            new(action, title, description, (Geometry)FindResource(icon));

        OverviewTab.Text = T("Projectoverzicht", "Project Overview");
        ProjectTitle.Text = Empty(project?.Name, OverviewTab.Text);
        ProjectSubtitle.Text = Empty(project?.Target, "SlyForge SDK");
        ProjectFile.Text = Empty(Path.GetFileName(project?.ProjectPath), T("Project nog niet opgeslagen", "Unsaved project"));
        ProjectFile.ToolTip = project?.ProjectPath;
        ProjectEdition.Text = Empty(project?.Region, T("Regio niet ingesteld", "Region not set"));
        ProjectDescription.Text = Empty(project?.Description);
        ProjectDescription.Visibility = string.IsNullOrWhiteSpace(project?.Description) ? Visibility.Collapsed : Visibility.Visible;
        ProjectCover.Source = project?.Cover;
        ProjectCoverFrame.Visibility = project?.Cover is null ? Visibility.Collapsed : Visibility.Visible;
        System.Windows.Automation.AutomationProperties.SetName(ProjectCover, T("Omslagfoto", "Cover image"));

        var guest = project?.Guest == true;
        var guestLanguage = project?.GuestMain == GuestWorkspace.CMain ? "C" : "C++";
        var jetpack = project?.CategoryId == "gadgets";
        var vehicle = project?.VehicleAddon == true;
        var moduleIndex = OverviewMainContent.Children.IndexOf(ModulePanel);
        if (OverviewMainContent.Children.IndexOf(BuildPanel) > moduleIndex)
        {
            OverviewMainContent.Children.Remove(BuildPanel);
            OverviewMainContent.Children.Insert(moduleIndex, BuildPanel);
        }
        ModuleHeading.Text = guest ? T($"{guestLanguage}-project", $"{guestLanguage} project") : jetpack ? T("Jetpack-project", "Jetpack workspace")
            : vehicle ? T("Voertuigproject", "Vehicle workspace") : T("Tooling", "Toolkit modules");
        BuildHeading.Text = T("Buildoverzicht", "Build summary");
        InspectorHeading.Text = T("Projectgegevens", "Project information");
        StatisticsHeading.Text = T("Projectstatistieken", "Project statistics");
        BuildActions.Visibility = guest ? Visibility.Collapsed : Visibility.Visible;
        ValidateAction.Content = T("Valideer project", "Validate project");
        PlaytestAction.Content = project?.PlaytestLabel ?? T($"Test origineel ({playtestKey})", $"Test original ({playtestKey})");
        ExportAction.Content = jetpack || project?.PlayableChanges == true
            ? T("Exporteer SafeHouse-mod…", "Export SafeHouse mod…")
            : T("Deel projectpakket…", "Share project package…");
        MetadataAction.Content = T("Bewerk metadata…", "Edit metadata…");

        var modules = guest ? new List<Module>
        {
            Card("level-workshop", T("Levelobjecten", "Level objects"), T("Bewakers, interacties en botsingen", "Guards, interactions and collisions"), "WorldIcon"),
            Card("guestApi", "Game API", T("Functies en voorbeelden voor deze mod", "Functions and examples for this mod"), "OverviewBook"),
            Card("guestManifest", "manifest.json", T("Identiteit, versie en rechten", "ID, version and permissions"), "OverviewCode"),
            Card("assets", T("Modellen en animatie", "Models and animation"), T("Kies een GLB om te bewerken", "Choose a GLB to edit"), "MeshIcon"),
            Card("buildToLibrary", T("Mod installeren", "Install mod"), T("Bouw en controleer het pakket", "Build and review the package"), "MeshIcon") with { Enabled = project?.ValidationRunning != true },
            Card("guestLibrary", T("Modbibliotheek", "Mod library"), T("Beheer en test geïnstalleerde mods", "Manage and test installed mods"), "FolderIcon")
        } : jetpack ? new List<Module>
        {
            Card("custom-gadgets", T("Varianten en HUD", "Variants and HUD"),
                T("Stel vlucht, geluid en meters in", "Tune flight, sounds and meters"), "BuildIcon"),
            Card("jetpack-json", T("Jetpack-JSON", "Jetpack JSON"),
                T("Bewerk instellingen en vertalingen", "Edit settings and translations"), "OverviewCode"),
            Card("value-form", T("Waardenformulier", "Values form"),
                T("Bewerk waarden via het formulier van de mod", "Edit values using the mod’s form"), "BuildIcon"),
            Card("jetpack-sly", T("Sly · skelet en animaties", "Sly · skeleton and animations"),
                T("Bekijk het originele spelpersonage", "Inspect the original game character"), "CharacterIcon"),
            Card("assets", T("Projectassets", "Project assets"),
                T("Bekijk de bestanden van deze mod", "View the files for this mod"), "MeshIcon"),
            Card("help-gadgets", T("Jetpack-handleiding", "Jetpack guide"),
                T("Instellingen en export", "Settings and export"), "OverviewBook")
        } : vehicle ? new List<Module>
        {
            Card("vehicle-model", T("Model bewerken", "Edit model"),
                T("Carrosserie, koppelpunten en deurbeweging", "Body, mounts and door motion"), "MeshIcon"),
            Card("vehicle-settings", T("Voertuiginstellingen", "Vehicle settings"),
                T("Rijgedrag, volgcamera, koplampen en schade", "Handling, follow camera, headlights and damage"), "BuildIcon"),
            Card("playtest-test-world", T("Testwereld", "Test World"),
                T("Plaats en bestuur de wagen op een lege vloer", "Place and drive the vehicle on an empty floor"), "OverviewWorld")
                with { Enabled = project!.TestWorldEnabled },
            project.PlatformDeveloper
                ? Card("vehicle-engine", "SafeHouse C++",
                    T("Open de voertuiglogica van de runtime", "Open the runtime’s vehicle logic"), "OverviewCode")
                : Card("scene", T("Projectscène", "Project scene"),
                    T("Plaats en verplaats de wagen", "Place and move the car"), "OverviewLayers"),
            Card("assets", T("Projectassets", "Project assets"),
                T("Bekijk de bestanden van deze mod", "View the files for this mod"), "OverviewLayers"),
            Card("scripts", T("Projectbron", "Project source"),
                T("Bewerk Lua en JSON", "Edit Lua and JSON"), "OverviewCode")
        } : new List<Module>
        {
            Card("scene", T("Projectscène", "Project scene"), T("Plaats en bewerk objecten", "Place and transform objects"), "OverviewLayers"),
            Card("worlds", T("Spelwerelden", "Game worlds"), T("Bekijk en verplaats spelobjecten", "Inspect and move game objects"), "OverviewWorld"),
            Card("assets", T("GLB-modellen", "GLB models"), T("Bekijk meshes en rigs", "Inspect meshes and rigs"), "MeshIcon"),
            Card("textures", T("Texturen", "Textures"), T("Bekijk en bewerk PNG’s", "Preview and edit PNGs"), "TextureIcon"),
            Card("scripts", T("Scripts en missiegegevens", "Scripts and mission data"), T("Bewerk Lua en JSON", "Edit Lua and JSON"), "OverviewCode"),
            Card("docs", T("SDK-handboek", "SDK handbook"), T("Handleidingen en voorbeelden", "Guides and examples"), "OverviewBook")
        };
        var starter = project?.CategoryId switch
        {
            "player-model" => Card("player-model", T("Speelbaar model", "Playable model"),
                T("Koppel een GLB aan Sly’s besturing", "Link a GLB to Sly’s controls"), "MeshIcon"),
            "stock-gadget" => Card("stock-gadget", T("Origineel gadget bewerken", "Edit original gadget"),
                T("Pas krachtverbruik en winkelprijs aan", "Tune power use and shop price"), "OverviewCode"),
            _ => null
        };
        if (starter is not null) modules.Insert(0, starter);
        ModuleCards.ItemsSource = modules;
        BuildTarget.Text = project?.BuildTarget ?? "";
        BuildTarget.Visibility = BuildTarget.Text.Length == 0 ? Visibility.Collapsed : Visibility.Visible;
        BuildPayload.Text = project?.BuildPayload ?? "";
        BuildPayload.Visibility = BuildPayload.Text.Length == 0 ? Visibility.Collapsed : Visibility.Visible;
        BuildSource.Text = project?.BuildSource ?? "";
        BuildSource.Visibility = BuildSource.Text.Length == 0 ? Visibility.Collapsed : Visibility.Visible;
        BuildIssue.Text = project?.BuildIssue ?? project?.PlaytestIssue ?? "";
        BuildIssue.Visibility = BuildIssue.Text.Length == 0 ? Visibility.Collapsed : Visibility.Visible;
        var (validation, color) = project?.ValidationPassed switch
        {
            true => (T("Laatste controle geslaagd", "Last validation passed"), "Good"),
            false => (T("Laatste controle mislukt", "Last validation failed"), "Failure"),
            _ => (T("Nog geen validatie", "No validation yet"), "Muted")
        };
        if (guest) validation = project?.ValidationPassed switch
        {
            true => T("Mod gebouwd", "Mod built"),
            false => T("Bouwen mislukt · zie buildlog", "Build failed · see Build Log"),
            _ => T($"Bouwen maakt een pakket in dist. {playtestKey} bouwt en test.", $"Build creates a package in dist. {playtestKey} builds and tests.")
        };
        ValidationState.Text = guest && project?.ValidationRunning == true ? T("Bezig met bouwen…", "Building…") : jetpack && project?.ValidationRunning == true
            ? T("Pakket controleren…", "Checking package…") : validation;
        ValidationDot.Background = (Brush)FindResource(color);
        PackageFile.Text = Empty(Path.GetFileName(project?.PackagePath), T("Nog geen pakket gebouwd", "No package built yet"));
        PackageFile.ToolTip = project?.PackagePath;
        PackageLine.Visibility = guest && project?.PackagePath is null ? Visibility.Collapsed : Visibility.Visible;
        ProjectFacts.ItemsSource = new Fact[]
        {
            new(T("Naam", "Name"), Empty(project?.Name)),
            new(T("Auteur", "Author"), Empty(project?.Author)),
            new(T("Versie", "Version"), Empty(project?.Version)),
            new(T("Modtype", "Mod type"), guest ? $"{guestLanguage} · WASM" : Empty(project?.Category)),
            new(T("Doel", "Target"), Empty(project?.Target)),
            new(T("Regio", "Region"), Empty(project?.Region))
        };
        StatisticsFacts.ItemsSource = jetpack ? new Fact[]
        {
            new(T("Jetpack-varianten", "Jetpack variants"), Number(project?.GadgetVariants)),
            new(T("Modelbestanden", "Model files"), Number(project?.Models)),
            new(T("Textuurbestanden", "Texture files"), Number(project?.Textures)),
            new(T("Andere bronbestanden", "Other source files"), Number(project?.Scripts))
        } : new Fact[]
        {
            new(T("Scèneobjecten", "Scene objects"), Number(project?.SceneObjects)),
            new(T("Modelbestanden", "Model files"), Number(project?.Models)),
            new(T("Textuurbestanden", "Texture files"), Number(project?.Textures)),
            new(T("Scriptbestanden", "Script files"), Number(project?.Scripts)),
            new(T("Wereldwijzigingen", "World edits"), Number(project?.WorldEdits))
        };
        ValidateAction.IsEnabled = project is not null && !project.ValidationRunning;
        PlaytestAction.IsEnabled = project?.PlaytestEnabled == true;
        ExportAction.IsEnabled = project is not null && project.BuildIssue is null && !(guest && project.ValidationRunning);
        PlaytestAction.ToolTip = project?.PlaytestTip;
        ExportAction.ToolTip = project?.BuildIssue;
        ToolTipService.SetShowOnDisabled(PlaytestAction, true);
        ToolTipService.SetShowOnDisabled(ExportAction, true);
        MetadataAction.IsEnabled = project is not null;
    }

    private void OnOverviewSizeChanged(object sender, SizeChangedEventArgs e)
    {
        var width = e.NewSize.Width;
        var stacked = width < 565;
        OverviewInspectorColumn.Width = new GridLength(stacked ? 0 : width > 900 ? 224 : 195);
        OverviewInspector.SetValue(Grid.ColumnProperty, stacked ? 0 : 1);
        OverviewInspector.SetValue(Grid.RowProperty, stacked ? 1 : 0);
        var logoWidth = width >= 900 ? 174 : width >= 645 ? 146 : 116;
        HeroArtColumn.Width = new GridLength(logoWidth + 12);
        HeroMark.Width = logoWidth;
        HeroMark.Height = logoWidth * .51;
        ModuleCards.Tag = width >= 890 ? 3 : width >= 400 ? 2 : 1;
        ProjectFile.MaxWidth = Math.Clamp(width - 173, 120, 340);
    }

    private void SendAction(object sender, RoutedEventArgs e)
    {
        if (sender is Button { Tag: string action }) ActionRequested?.Invoke(action);
    }

    private sealed record Module(string Action, string Title, string Subtitle, Geometry Icon, bool Enabled = true);
    private sealed record Fact(string Label, string Value);
}
