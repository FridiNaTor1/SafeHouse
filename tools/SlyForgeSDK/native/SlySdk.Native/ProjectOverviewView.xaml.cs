using System.Globalization;
using System.IO;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Media;

namespace SlySdk.Native;

public sealed record ProjectOverviewInfo(
    string Name, string? ProjectPath, string Author, string Version, string Description, string Target, string Region,
    int SceneObjects, int Models, int Textures, int Scripts, int WorldEdits,
    bool? ValidationPassed, string? PackagePath, bool PlayableChanges, ImageSource? Cover = null, string? Category = null);

public sealed partial class ProjectOverviewView : UserControl
{
    public event Action<string>? ActionRequested;

    public ProjectOverviewView()
    {
        InitializeComponent();
        ModuleCards.Tag = 2;
        ShowProject(null, false);
    }

    public void ShowProject(ProjectOverviewInfo? project, bool english)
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

        ModuleHeading.Text = T("Tooling", "Toolkit modules");
        BuildHeading.Text = T("Buildoverzicht", "Build summary");
        InspectorHeading.Text = T("Projectgegevens", "Project information");
        StatisticsHeading.Text = T("Projectstatistieken", "Project statistics");
        ValidateAction.Content = T("Valideer project", "Validate project");
        PlaytestAction.Content = "Playtest (F5)";
        ExportAction.Content = project?.PlayableChanges == true
            ? T("Exporteer SafeHouse-mod…", "Export SafeHouse mod…")
            : T("Deel projectpakket…", "Share project package…");
        MetadataAction.Content = T("Bewerk metadata…", "Edit metadata…");

        ModuleCards.ItemsSource = new[]
        {
            Card("scene", T("Projectscène", "Project scene"), T("Plaats en bewerk objecten", "Place and transform objects"), "OverviewLayers"),
            Card("worlds", T("Spelwerelden", "Game worlds"), T("Bekijk en verplaats spelobjecten", "Inspect and move game objects"), "OverviewWorld"),
            Card("assets", T("GLB-modellen", "GLB models"), T("Bekijk meshes en rigs", "Inspect meshes and rigs"), "MeshIcon"),
            Card("textures", T("Texturen", "Textures"), T("Bekijk en bewerk PNG’s", "Preview and edit PNGs"), "TextureIcon"),
            Card("scripts", T("Scripts en missiegegevens", "Scripts and mission data"), T("Bewerk Lua en JSON", "Edit Lua and JSON"), "OverviewCode"),
            Card("docs", T("SDK-handboek", "SDK handbook"), T("Handleidingen en voorbeelden", "Guides and examples"), "OverviewBook")
        };
        var (validation, color) = project?.ValidationPassed switch
        {
            true => (T("Laatste controle geslaagd", "Last validation passed"), "Good"),
            false => (T("Laatste controle mislukt", "Last validation failed"), "Failure"),
            _ => (T("Nog geen validatie", "No validation yet"), "Muted")
        };
        ValidationState.Text = validation;
        ValidationDot.Background = (Brush)FindResource(color);
        PackageFile.Text = Empty(Path.GetFileName(project?.PackagePath), T("Nog geen pakket gebouwd", "No package built yet"));
        PackageFile.ToolTip = project?.PackagePath;
        ProjectFacts.ItemsSource = new Fact[]
        {
            new(T("Naam", "Name"), Empty(project?.Name)),
            new(T("Auteur", "Author"), Empty(project?.Author)),
            new(T("Versie", "Version"), Empty(project?.Version)),
            new(T("Modtype", "Mod type"), Empty(project?.Category)),
            new(T("Doel", "Target"), Empty(project?.Target)),
            new(T("Regio", "Region"), Empty(project?.Region))
        };
        StatisticsFacts.ItemsSource = new Fact[]
        {
            new(T("Scèneobjecten", "Scene objects"), Number(project?.SceneObjects)),
            new(T("Modelbestanden", "Model files"), Number(project?.Models)),
            new(T("Textuurbestanden", "Texture files"), Number(project?.Textures)),
            new(T("Scriptbestanden", "Script files"), Number(project?.Scripts)),
            new(T("Wereldwijzigingen", "World edits"), Number(project?.WorldEdits))
        };
        ValidateAction.IsEnabled = PlaytestAction.IsEnabled = ExportAction.IsEnabled = MetadataAction.IsEnabled = project is not null;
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

    private sealed record Module(string Action, string Title, string Subtitle, Geometry Icon);
    private sealed record Fact(string Label, string Value);
}
