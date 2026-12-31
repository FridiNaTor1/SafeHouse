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
        WelcomeHero.MinHeight = width >= 1170 && e.NewSize.Height >= 690 ? 146 : 114;
        WelcomeWordmark.FontSize = width >= 1170 ? 30 : 25;
        WelcomeActions.Columns = width >= 756 ? 3 : width >= 500 ? 2 : 1;
    }

    private void RefreshWelcomeLanguage()
    {
        HubHandbookCaption.Text = T("Handleiding", "Handbook");
        HubAssetsCaption.Text = T("Modellen en texturen", "Models and textures");
        WelcomeSubtitle.Text = ShortcutTip("Maak je eigen mod voor PAL en USA. Test je project met F5.",
            "Build a mod for PAL and USA. Press F5 in your project to test it.");
        Caption(WelcomeGenerate, WelcomeGenerateCaption, "Nieuwe wereld", "New world",
            "Maak een nieuw project met een bewerkbare wereld of start met een lege kaart.",
            "Create a new project with an editable world or start with an empty map.");
        Caption(WelcomeLogic, WelcomeLogicCaption, "Mod zonder code", "No-code mod",
            "Plaats een object, voeg een actie toe en probeer je mod in de testwereld.",
            "Place an object, add an action and try your mod in Test World.");
        Caption(HubLogic, HubLogicCaption, "Visuele logica", "Logic Studio",
            "Verbind gebeurtenissen, voorwaarden en acties.", "Connect events, conditions and actions.");
        Caption(WelcomeBlender, WelcomeBlenderCaption, "Blender", "Blender",
            "Begin met een leeg werkvlak of bewerk een GLB met animaties en effecten",
            "Start with a blank canvas or edit a GLB with animations and effects");
        AssetsBlender.ToolTip = WelcomeBlender.ToolTip;
        AutomationProperties.SetName(AssetsBlender, WelcomeBlenderCaption.Text);
        Caption(HubProjectsButton, HubProjectsCaption, "Projecten", "Projects", "Bekijk je recente projecten.", "Find your recent projects.");
        Caption(HubGameButton, HubGameCaption, "Gamegegevens", "Game data", "Bekijk de verbonden SafeHouse-installaties.", "Find the connected SafeHouse installations.");
        Caption(HubSettingsButton, HubSettingsCaption, "Instellingen", "Settings", "Open de instellingen voor taal, tekst en foto-editor.", "Open language, text, and image editor settings.");
        WelcomeGenerateHint.Text = T("Leeg terrein of een eigen kaart", "Blank terrain or a custom map");
        Caption(WelcomeCampaignButton, WelcomeCampaignCaption, "Campagne", "Campaign",
            "Verbind gebieden, doelen en controlepunten.", "Connect areas, objectives and checkpoints.");
        WelcomeCampaignHint.Text = T("Gebieden, doelen en voortgang", "Areas, objectives and progress");
        Caption(WelcomeVehicleButton, WelcomeVehicleCaption, "Voertuigen", "Vehicles",
            "Kies een voertuig en ontwerp de besturing.", "Choose a vehicle and set up its controls.");
        WelcomeVehicleHint.Text = T("Land, water en lucht", "Land, sea and air");
        Caption(WelcomeShaderButton, WelcomeShaderCaption, "Shader Studio", "Shader Studio",
            "Open je shader of maak een nieuw shaderproject.", "Edit a shader or start a new shader project.");
        WelcomeShaderHint.Text = T("Licht, materialen en eigen GLSL", "Lighting, materials and GLSL");
        Caption(WelcomeCodeButton, WelcomeCodeCaption, "C++-mod", "C++ mod",
            "Begin met een leeg C++-bestand en de SDK.", "Start with a blank C++ entry point and the SDK.");
        WelcomeCodeHint.Text = T("Eigen code met de SDK", "Write your own code with the SDK");
        Caption(WelcomeComponentsButton, WelcomeComponentsCaption, "HUD en camera", "HUD and camera", "Kies HUD-elementen en cameragedrag voor een C++-project.", "Choose HUD elements and camera behaviour for a C++ project.");
        WelcomeComponentsHint.Text = T("Combineer meters en meldingen", "Combine gauges and messages");
        Caption(WelcomeRigButton, WelcomeRigCaption, "Animatiestudio", "Animation Studio", "Kies een personage, projectmodel of eigen GLB.", "Choose a character, project model or local GLB.");
        WelcomeRigHint.Text = T("Skeletten, clips en tijdlijn", "Skeletons, clips and timeline");
        Caption(WelcomeOpenButton, OpenCaption, "Open project", "Open project", "Open een bestaand .slyn-project · Ctrl+O", "Open an existing .slyn project · Ctrl+O");
        Caption(WelcomeNewButton, NewCaption, "Nieuw project", "New project", "Begin leeg of kies een werkruimte · Ctrl+N", "Start empty or choose a workspace · Ctrl+N");
        Caption(WelcomeLevelButton, LevelCaption, "Level bewerken", "Edit level", "Kies een level uit je speldata.", "Choose a level from your game data.");
        Caption(WelcomeModelButton, WelcomeModelCaption, "Model bouwen", "Model Builder", "Ontwerp een nieuw model.", "Design a new model.");
        Caption(WelcomeQuickStart, WelcomeQuickStartCaption, "Aan de slag", "Getting started", "Open de introductie tot het SDK-handboek.", "Open the SDK handbook introduction.");
        Caption(WelcomeQuickScripts, WelcomeQuickScriptsCaption, "Scripts", "Scripts", "Open de gids voor Lua, JSON en Splice.", "Open the Lua, JSON, and Splice guide.");
        Caption(WelcomeQuickWorlds, WelcomeQuickWorldsCaption, "Werelden", "Worlds", "Open de gids voor originele werelden.", "Open the original world editing guide.");
        Caption(WelcomeQuickAssets, WelcomeQuickAssetsCaption, "Modellen", "Models", "Open de gids voor modellen, personages en voertuigen.", "Open the guide to models, characters, and vehicles.");
        WelcomeModelHint.Text = T("Begin met een leeg werkvlak", "Start with a blank canvas");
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
