using System.Globalization;
using System.IO;
using System.IO.Compression;
using System.Text.Json;
using System.Windows;
using System.Windows.Automation;
using System.Windows.Controls;
using System.Windows.Controls.Primitives;
using System.Windows.Media;

namespace SlySdk.Native;

public partial class MainWindow
{
    private void ResizeWelcome(object sender, SizeChangedEventArgs e)
    {
        // Use the available content width, excluding the side navigation.
        double width = WelcomeScroll.ActualWidth;
        WelcomeHero.MinHeight = width >= 1170 && e.NewSize.Height >= 690 ? 174 : 136;
        WelcomeWordmark.FontSize = width >= 1170 ? 30 : 25;
        WelcomeActions.Columns = width >= 756 ? 3 : width >= 500 ? 2 : 1;
    }

    private void RefreshWelcomeLanguage()
    {
        HubHandbookCaption.Text = T("Handleiding", "Handbook");
        HubAssetsCaption.Text = T("Modellen en texturen", "Models and textures");
        WelcomeSubtitle.Text = T("Ontwerp een wereld voor Sly 3 met eilanden, grachten of een binnenplaats.",
            "Build a Sly 3 world with islands, canals or a courtyard.");
        Caption(WelcomeGenerate, WelcomeGenerateCaption, "Wereld genereren…", "Generate world…",
            "Maak een nieuw project met een bewerkbare wereld of start met een lege kaart.",
            "Create a new project with an editable world or start with an empty map.");
        Caption(WelcomeBlender, WelcomeBlenderCaption, "Blender", "Blender",
            "Bewerk een GLB of bouw een jetpack met animaties en effecten",
            "Edit a GLB or build a jetpack with animations and effects");
        AssetsBlender.ToolTip = WelcomeBlender.ToolTip;
        AutomationProperties.SetName(AssetsBlender, WelcomeBlenderCaption.Text);
        Caption(HubProjectsButton, HubProjectsCaption, "Projecten", "Projects", "Bekijk je recente projecten.", "Find your recent projects.");
        Caption(HubGameButton, HubGameCaption, "Gamegegevens", "Game data", "Bekijk de verbonden SafeHouse-installaties.", "Find the connected SafeHouse installations.");
        Caption(HubSettingsButton, HubSettingsCaption, "Instellingen", "Settings", "Open de instellingen voor taal, tekst en foto-editor.", "Open language, text, and image editor settings.");
        Caption(WelcomeComponentsButton, WelcomeComponentsCaption, "Onderdelen combineren", "Combine components", "Stel een nieuwe C++-mod samen uit onderdelen.", "Assemble a new C++ mod from components.");
        WelcomeComponentsHint.Text = T("Maak een mod met bouwstenen", "Build a mod from components");
        Caption(WelcomeRigButton, WelcomeRigCaption, "Animatiestudio", "Animation Studio", "Probeer een voorbeeldmodel. Open voor je eigen model een GLB vanuit Assets.", "Try the sample rig. Open a GLB from Assets for your own model.");
        WelcomeRigHint.Text = T("Oefen met een skelet en tijdlijn", "Try a sample rig and timeline");
        Caption(WelcomeOpenButton, OpenCaption, "Open project", "Open project", "Open een bestaand .slyn-project · Ctrl+O", "Open an existing .slyn project · Ctrl+O");
        Caption(WelcomeNewButton, NewCaption, "Nieuw project", "New project", "Maak een project voor een specifiek modtype · Ctrl+N", "Create a project for a specific mod type · Ctrl+N");
        Caption(WelcomeLevelButton, LevelCaption, "Level bewerken", "Edit level", "Kies een level uit je speldata.", "Choose a level from your game data.");
        Caption(WelcomeModelButton, WelcomeModelCaption, "Model bouwen", "Model Builder", "Ontwerp een nieuw model.", "Design a new model.");
        Caption(WelcomeQuickStart, WelcomeQuickStartCaption, "Aan de slag", "Getting started", "Open de introductie tot het SDK-handboek.", "Open the SDK handbook introduction.");
        Caption(WelcomeQuickScripts, WelcomeQuickScriptsCaption, "Scripts", "Scripts", "Open de gids voor Lua, JSON en Splice.", "Open the Lua, JSON, and Splice guide.");
        Caption(WelcomeQuickWorlds, WelcomeQuickWorldsCaption, "Werelden", "Worlds", "Open de gids voor originele werelden.", "Open the original world editing guide.");
        Caption(WelcomeQuickAssets, WelcomeQuickAssetsCaption, "Modellen", "Models", "Open de gids voor modellen, personages en voertuigen.", "Open the guide to models, characters, and vehicles.");
        WelcomeOpenHint.Text = T("Open een opgeslagen .slyn", "Open a saved .slyn project");
        TemplateCaption.Text = T("Kies een sjabloon voor je mod", "Choose a template for your mod");
        WelcomeModelHint.Text = T("Combineer vormen en materialen", "Combine shapes and materials");
        WelcomeLevelHint.Text = T("Kies een bestaand Sly 3-level", "Choose an existing Sly 3 level");
        WelcomeRecentOpen.Content = T("Open bestand…", "Open file…");
        WelcomeRecentEmpty.Text = T("Hier verschijnen je opgeslagen projecten.", "Your saved projects appear here.");
        WelcomeToolkitCaption.Text = T("Spel en installatie", "Game and installation");
        QuickCaption.Text = T("Handleidingen", "Guides");

        void Caption(Button button, TextBlock label, string nl, string en, string tipNl, string tipEn)
        {
            label.Text = T(nl, en);
            button.ToolTip = ShortcutTip(tipNl, tipEn);
            AutomationProperties.SetName(button, label.Text);
        }
    }

    private void FocusWelcomeRecents(object sender, RoutedEventArgs e)
    {
        SetHubPage("projects");
        if (RecentProjects.HasItems) RecentProjects.Focus();
        else WelcomeRecentOpen.Focus();
    }

    private void FocusWelcomeInstallation(object sender, RoutedEventArgs e)
    {
        SetHubPage("game");
        if (GameInstallRows.HasItems) GameInstallRows.Focus();
        else BrowseInstallationButton.Focus();
    }

    private void OpenWelcomeSettings(object sender, RoutedEventArgs e)
    {
        SettingsMenu.Focus();
        SettingsMenu.IsSubmenuOpen = true;
    }

    private void OpenWelcomeRecentMenu(object sender, RoutedEventArgs e)
    {
        if (sender is not Button { DataContext: Recent item } button
            || RecentProjects.ItemContainerGenerator.ContainerFromItem(item) is not ListBoxItem row)
            return;
        var menu = PrepareRecentProjectMenu(row, item);
        menu.PlacementTarget = button;
        menu.Placement = PlacementMode.Bottom;
        menu.IsOpen = true;
        e.Handled = true;
    }

    private async void LoadWelcomeRecent(object sender, RoutedEventArgs e)
    {
        if (sender is FrameworkElement row) await PopulateWelcomeRecentRow(row);
    }

    private async void WelcomeRecentChanged(object sender, DependencyPropertyChangedEventArgs e)
    {
        if (sender is FrameworkElement { IsLoaded: true } row) await PopulateWelcomeRecentRow(row);
    }

    private async Task PopulateWelcomeRecentRow(FrameworkElement row)
    {
        var menuLabel = T("Projectacties", "Project actions");
        row.Tag = new WelcomeRecentPresentation(null, "", menuLabel);
        if (row.DataContext is not Recent item) return;
        var details = await Task.Run(() => ReadWelcomeRecent(item.Path));
        if (!ReferenceEquals(row.DataContext, item)) return;
        if (details is null)
        {
            row.Tag = new WelcomeRecentPresentation(null, T("Projectbestand ontbreekt", "Project file is missing"), menuLabel);
            return;
        }
        var culture = CultureInfo.GetCultureInfo(T("nl-BE", "en-US"));
        var category = details.Category is { Length: > 0 } id
            ? ModKinds().FirstOrDefault(kind => kind.Id == id)?.Label ?? id
            : ".slyn";
        var changed = details.Modified.ToString("g", culture);
        var version = details.Version is { Length: > 0 } number ? $" · v{number}" : "";
        row.Tag = new WelcomeRecentPresentation(details.Cover,
            $"{category}{version} · {T("Gewijzigd", "Modified")} {changed}", menuLabel);
    }

    private static WelcomeRecentDetails? ReadWelcomeRecent(string path)
    {
        DateTime? modified = null;
        try
        {
            var file = new FileInfo(path);
            if (!file.Exists) return null;
            modified = file.LastWriteTime;
            if (file.Length > 512L * 1024 * 1024) return new WelcomeRecentDetails(modified.Value);
            using var stream = file.Open(FileMode.Open, FileAccess.Read, FileShare.ReadWrite | FileShare.Delete);
            using var zip = new ZipArchive(stream, ZipArchiveMode.Read);
            var manifest = zip.GetEntry("mod.json") ?? zip.Entries
                .FirstOrDefault(entry => entry.FullName.EndsWith("/mod.json", StringComparison.Ordinal));
            if (manifest is not { Length: > 0 and <= 512 * 1024 }) return new WelcomeRecentDetails(modified.Value);
            using var metadata = manifest.Open();
            using var document = JsonDocument.Parse(metadata);
            var package = document.RootElement;
            var version = ReadText(package, "version");
            var category = ReadText(package, "category");
            var coverPath = ReadText(package, "cover");
            var prefix = manifest.FullName[..^"mod.json".Length];
            ImageSource? preview = null;
            if (coverPath is { Length: > 0 } && zip.GetEntry(prefix + coverPath) is { Length: > 0 and <= 4 * 1024 * 1024 } cover)
            {
                var bytes = new byte[(int)cover.Length];
                using var contents = cover.Open();
                contents.ReadExactly(bytes);
                try { preview = SafeHouseModCover.Preview(bytes); }
                catch (InvalidDataException) { }
            }
            return new WelcomeRecentDetails(modified.Value, version, category, preview);
        }
        catch (Exception issue) when (issue is IOException or InvalidDataException or UnauthorizedAccessException or ArgumentException or JsonException)
        {
            return modified is { } time ? new WelcomeRecentDetails(time) : null;
        }

        static string? ReadText(JsonElement value, string property) =>
            value.ValueKind == JsonValueKind.Object && value.TryGetProperty(property, out var item)
                && item.ValueKind == JsonValueKind.String ? item.GetString() : null;
    }

    private sealed record WelcomeRecentDetails(DateTime Modified, string? Version = null, string? Category = null, ImageSource? Cover = null);
    private sealed record WelcomeRecentPresentation(ImageSource? Cover, string Context, string MenuLabel);
}
