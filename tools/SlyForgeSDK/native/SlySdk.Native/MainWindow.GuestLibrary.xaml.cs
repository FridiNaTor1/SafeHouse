using System.IO;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Media;
using Microsoft.Win32;

namespace SlySdk.Native;

#if !SLY_REVIEW
public partial class MainWindow
{
    // Keep an explicit choice for this session. Automatic discovery never
    // changes dependency, export or playtest preferences.
    private string? guestModsFolder;

    private async void BuildToLibrary()
    {
        if (await BuildActiveGuest() is { } result) OpenGuestLibrary(result);
    }

    private async void OpenGuestLibrary(GuestBuild.Result? build = null)
    {
        var sources = new ModLibrarySources(activeInstallation, installedGames, settings.GameManifest,
            settings.GameExecutable, Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData),
            SafeHouseInstallations.PairedRoot);
        var dialog = new GuestLibraryWindow(this, T, activeInstallation?.Region, guestModsFolder,
            canLaunch: !playtestRunning && guestCancellation is null, build: build, sources: sources);
        var launch = dialog.ShowDialog() == true;
        guestModsFolder = dialog.ManualFolder;
        if (launch && dialog.Folder is { } folder) await StartLibraryPlaytest(folder, dialog.TargetRegion, selectedVehicle: dialog.SelectedVehicle,
            solo: dialog.SoloRequested);
    }
}

#endif
public partial class GuestLibraryWindow : Window
{
    private sealed record Row(GuestLibrary.Info? Info, string Summary, Brush Tone, GuestLibrary.ClassicMod? Classic = null)
    {
        public string Name => Info?.Name ?? Classic!.Name;
    }

    private readonly Func<string, string, string> T;
    private GuestLibrary.Info[] entries = [];
    private GuestLibrary.Info? preview;
    private GuestBuild.Result? pendingBuild;
    private string? packagePath;
    private readonly bool canLaunch;
    private bool busy;
    internal GuestLibrary.Info? SoloRequested { get; private set; }

    private void LaunchSolo(object sender, RoutedEventArgs e)
    {
        if (fromLauncher || !canLaunch || busy || Folder == null || preview != null ||
            Selected is not { } selection || !GuestLibrary.SupportsSolo(selection,TargetRegion)) return;
        SoloRequested = selection;
        DialogResult = true;
    }
    internal string? Folder { get; private set; }
    internal string TargetRegion => Region.SelectedIndex == 1 ? "USA" : "Europe";
    private GuestLibrary.Info? Selected => (Installed.SelectedItem as Row)?.Info;
    internal GuestLibrary.Info? SelectedVehicle => Selected is { LocalVehicleWorld: not null } current &&
        current.ActiveRegions.Contains(TargetRegion) ? current : null;
    private Brush ColorFor(string key) => (Brush)FindResource(key);

    private readonly bool fromLauncher;
    internal int ReviewResult { get; private set; } = 2;

    internal GuestLibraryWindow(Window? owner, Func<string, string, string> translate, string? region,
        string? folder = null, bool canLaunch = true, GuestBuild.Result? build = null, ModLibrarySources? sources = null)
    {
        T = translate;
        this.canLaunch = canLaunch;
        fromLauncher = owner == null;
        this.sources = fromLauncher ? null : sources;
        ManualFolder = folder;
        pendingBuild = build;
        InitializeComponent();
        if (owner != null)
        {
            Owner = owner;
            if (!owner.ShowActivated) ShowActivated = false;
            Width = Math.Min(Width, owner.ActualWidth);
            Height = Math.Min(Height, owner.ActualHeight);
        }
        else
        {
            WindowStartupLocation = WindowStartupLocation.CenterScreen;
            ShowInTaskbar = true;
            Choose.Visibility = Launch.Visibility = Add.Visibility = Visibility.Collapsed;
            Region.IsEnabled = false;
            Width = Math.Min(Width, SystemParameters.WorkArea.Width);
            Height = Math.Min(Height, SystemParameters.WorkArea.Height);
        }
        Title = Heading.Text = T("Modbibliotheek", "Mod library");
        if (fromLauncher) Title = Heading.Text = "SlyForge  ·  " + T("Sly 3-mods", "Sly 3 mods");
        Add.Content = T("Pakket bekijken…", "Review package…");
        Blockers.TextWrapping = Explanation.TextWrapping = Feedback.TextWrapping = TextWrapping.Wrap;
        Choose.Content = T("Kies Mods-map…", "Choose Mods folder…");
        Refresh.Content = T("Vernieuwen", "Refresh");
        FingerprintHeading.Text = T("Pakketinhoud (SHA-256)", "Package contents (SHA-256)");
        Back.Content = T("Annuleren", "Cancel");
        Disable.Content = T("Uitschakelen", "Disable");
        Rollback.Content = T("Vorige versie terugzetten", "Restore previous version");
        Rollback.ToolTip = T("De vorige versie wordt teruggezet en uitgeschakeld. Controleer de rechten opnieuw.",
            "The previous version will be disabled after restore. Review its permissions again.");
        Done.Content = T("Sluiten", "Close");
        Launch.Content = T("Test actieve mods", "Test enabled mods");
        Solo.Content = T("Test alleen deze mod", "Test this mod only");
        Solo.ToolTip = T("Open alleen de geselecteerde mod in een tijdelijke Testwereld. Je profiel blijft behouden.",
            "Run just this mod in a temporary Test World. Keep the current profile intact.");
        Region.SelectedIndex = region == "USA" ? 1 : 0;
        Region.SetValue(System.Windows.Automation.AutomationProperties.NameProperty, T("Spelregio", "Game region"));
        ShowEntries([]);
        Closing += (_, args) => args.Cancel = busy;
        if (this.sources != null) Loaded += async (_, _) => await DetectFolder();
        else if (folder != null) Loaded += async (_, _) => await LoadFolder(folder);
        else if (build != null) Message(T("Kies een Mods-map om je nieuwe pakket te controleren.",
            "Choose a Mods folder to review your new package."));
    }

    internal async Task LoadFromLauncher(string folder, string? file, string? id)
    {
        await LoadFolder(folder);
        if (Folder == null) return;
        if (file != null)
        {
            await Review(file);
            if (preview == null) ReviewResult = 1;
            return;
        }
        if (id == null) return;
        Installed.SelectedIndex = Array.FindIndex(entries, item => item.Id == id);
        if (Installed.SelectedIndex < 0)
        {
            ReviewResult = 1;
            Message(T("De gekozen mod is niet meer geïnstalleerd.", "The selected mod is no longer installed."), "Failure");
        }
        else Installed.ScrollIntoView(Installed.SelectedItem);
    }

    private void Message(string message, string tone = "Muted")
    {
        Feedback.Text = message;
        Feedback.Foreground = ColorFor(tone);
    }

    private async Task Execute(Func<Task> action)
    {
        if (busy) return;
        busy = true;
        Surface.IsEnabled = false;
        Message(T("Pakketten controleren…", "Checking packages…"));
        try { await action(); }
        catch (Exception problem)
        {
            // A writer may have changed the library. Re-read before granting or launching.
            ReviewResult = 1;
            Folder = null;
            ShowEntries([]);
            Message(problem.Message, "Failure");
        }
        finally { busy = false; Surface.IsEnabled = true; }
    }

    private async void RefreshFolder(object sender, RoutedEventArgs e)
    {
        if (sources != null) await DetectFolder();
        else if (Folder != null) await LoadFolder(Folder);
    }

    internal Task LoadFolder(string path) => Execute(() => ReadLibrary(path, chosen: true));

    private async Task ReadLibrary(string path, bool chosen)
    {
        var list = await Task.Run(() => ReadInventory(path));
        var selected = string.Equals(Folder, path, StringComparison.OrdinalIgnoreCase) ? Selected?.Id : null;
        Folder = path;
        if (chosen) ManualFolder = path;
        ShowEntries(list.Guests, selected, list.Classic);
        Message(list.Classic.Length > 0
            ? T("Beheer klassieke mods in SafeHouse. Hier kun je C++-mods testen.",
                "Manage classic mods in SafeHouse. You can test C++ mods here.")
            : T("Controleer per regio welke mods actief zijn.", "Check which mods are active in each region."));
        if (pendingBuild is { } build)
        {
            pendingBuild = null;
            preview = await Task.Run(() => GuestLibrary.AssessForInstall(GuestLibrary.InspectBuild(build), path));
            packagePath = build.Package;
            RenderDetails();
            Message(packagePath);
        }
    }

    private async void ChoosePackage(object sender, RoutedEventArgs e)
    {
        var picker = new OpenFileDialog { Filter = "SlyForge |*.sly3mod", Title = (string)Add.Content };
        if (picker.ShowDialog(this) == true) await Review(picker.FileName);
    }

    internal Task Review(string file) => Execute(async () =>
    {
        if (Folder is not { } root) return;
        try
        {
            preview = await Task.Run(() => GuestLibrary.AssessForInstall(GuestLibrary.Inspect(file), root));
            packagePath = file;
            RenderDetails();
            Message(file);
        }
        catch (Exception error)
        {
            CancelPreview();
            Message(error.Message, "Failure");
        }
    });

    private void CancelPreview(object? sender = null, RoutedEventArgs? e = null)
    {
        preview = null;
        packagePath = null;
        RenderDetails();
        Message("");
    }

    private void ShowEntries(GuestLibrary.Info[] list, string? id = null, GuestLibrary.ClassicMod[]? classic = null)
    {
        entries = list;
        preview = null;
        packagePath = null;
        ShowLocation();
        var rows = list.Select(info => new Row(info, $"{Kind(info)}  \u00b7  {StatusText(info)}",
            ColorFor(StatusTone(info)))).Concat((classic ?? []).Select(info =>
                new Row(null, ClassicStatus(info), ColorFor("Muted"), info))).ToArray();
        ListHeading.Text = Folder == null ? T("Pakketten", "Packages") :
            T($"Geïnstalleerd ({rows.Length})", $"Installed ({rows.Length})");
        NoEntries.Visibility = rows.Length == 0 ? Visibility.Visible : Visibility.Collapsed;
        NoEntries.Text = Folder == null ? T("Geen map geopend.", "No folder open.") :
            T("Geen mods om te tonen.", "No mods to display.");
        Installed.ItemsSource = rows;
        Installed.SelectedIndex = Math.Max(0, Array.FindIndex(list, info => info.Id == id));
        RenderDetails();
    }

    private string Kind(GuestLibrary.Info info) => info.Kind switch
    {
        _ when info.LocalVehicleWorld != null => info.ObjectMode switch
        {
            "ground" => T("Rijtest","Drive test"), "air" => T("Vliegtest","Flight test"),
            _ => T("Watertest","Water test")
        },
        "jetpack" when info.Abi=="behavior.2" => T("Vaardigheid", "Ability"),
        "coupe" when info.Abi=="behavior.2" => T("Voertuig", "Vehicle"),
        "jetpack" => "Jetpack",
        "coupe" => "Coupe",
        _ when info.LevelParts.Length != 0 || info.Permissions.Contains("level.write") => "C++ · Level",
        _ when info.Permissions.Contains("mission.write") => T("Missie", "Mission"),
        _ when info.Permissions.Contains("cinematic.write") => T("Filmsequentie", "Cinematic"),
        _ when info.Permissions.Contains("dialogue.write") => T("Dialoog", "Dialogue"),
        _ when info.Permissions.Contains("mesh.write") => T("3D-scène", "3D scene"),
        _ when info.Permissions.Contains("ai.write") || info.Permissions.Contains("gameplay.write") ||
               info.Permissions.Contains("interaction.write") => "Gameplay",
        _ when info.UiInput => T("Interactief menu", "Interactive menu"),
        _ when info.UiDraw => T("Eigen interface", "Custom UI"),
        _ when info.Permissions.Contains("effects.write") || info.Permissions.Contains("render.write")
            => T("Beeldeffecten", "Visual effects"),
        _ when info.Permissions.Contains("audio.write") => T("Geluid", "Audio"),
        _ when info.Permissions.Contains("entity.write") || info.Permissions.Contains("player.write") ||
               info.Permissions.Contains("physics.write") => T("Beweging", "Movement"),
        _ => "HUD"
    };

    private static string RegionName(string region) => region == "Europe" ? "PAL" : region;

    private static string StatusTone(GuestLibrary.Info info) => info.Diagnostics.Length != 0
        ? "Warning" : info.Enabled ? "Good" : "Muted";

    private string StatusText(GuestLibrary.Info info)
    {
        if (!info.Enabled) return T("Uitgeschakeld", "Disabled");
        if (info.ActiveRegions.Length == 0) return T("Toegestaan, geblokkeerd", "Approved, blocked");
        return T("Actief", "Enabled") + " " + string.Join(" / ", info.ActiveRegions.Select(RegionName));
    }

    private string DescribeRequirement(GuestLibrary.Dependency dep)
    {
        var rule = dep.Version;
        var version = rule.Length == 0 ? T("elke versie", "any version")
            : rule.StartsWith(">=", StringComparison.Ordinal) ? T("minstens ", "at least ") + rule[2..]
            : T("precies ", "exactly ") + rule.TrimStart('=');
        return $"{dep.Id} ({version})";
    }

    private string DescribeIssue(GuestLibrary.Issue issue)
    {
        var id = issue.Id;
        var detail = issue.Detail;
        var reason = issue.Code switch
        {
            "missing" => T($"Installeer {id}.", $"Install {id}."),
            "provider" => T($"{id} biedt geen C++-service aan.", $"{id} does not provide a C++ service."),
            "approval" => T($"Geef {id} apart toestemming.", $"Approve {id} separately."),
            "region" => T($"{id} ondersteunt deze regio niet.", $"{id} does not support this region."),
            "version" => T($"Vereist {DescribeRequirement(new(id, detail))}.", $"Requires {DescribeRequirement(new(id, detail))}."),
            "cycle" => T($"Cirkel in vereiste mods ({detail}).", $"Dependency cycle ({detail})."),
            "dependencies" => T("Te veel onderliggende afhankelijkheden.", "Too many transitive dependencies."),
            "conflict" when detail == "loose mod files" => T(
                "Een los bestand wijzigt dezelfde spelgegevens. Kies een aparte Mods-map.",
                "A loose file changes the same game data. Choose a separate Mods folder."),
            "conflict" => T($"{id} en {detail} kunnen niet samen actief zijn. Controleer het modtype en de levelbestanden.",
                $"{id} and {detail} cannot run together. Check the mod type and level files."),
            _ => $"{id} ({issue.Code})"
        };
        return $"{RegionName(issue.Region)} \u00b7 {reason}";
    }

    private string Permission(string key) => key switch
    {
        "runtime.basic" => T("Modcode uitvoeren", "Run mod code"),
        GuestLevelParts.Permission => T("Objecten in de aangegeven levels vervangen", "Replace objects in the listed levels"),
        GuestLibrary.UiDrawPermission => T("Een eigen interface op het scherm tekenen", "Draw a custom on-screen interface"),
        GuestLibrary.UiInputPermission => T("Menuacties lezen en de besturing overnemen zolang het menu open is",
            "Read menu actions and capture controls while the menu is open"),
        GuestLibrary.MenuPermission => T("Het voertuigmenu samenstellen", "Customize the vehicle menu"),
        GuestLibrary.PanelPermission => T("Een eigen HUD-paneel tekenen", "Draw a custom HUD panel"),
        "hud.write" => T("Tekst op het scherm tonen", "Display text on screen"),
        "services.provide" => T("Een C++-service voor andere mods aanbieden", "Provide a C++ service to other mods"),
        _ when key.StartsWith("services.call.", StringComparison.Ordinal) =>
            T("C++-service aanroepen", "Call a C++ service"),
        "world.read" => T("Wereldgegevens lezen", "Read world data"),
        "equipment.write" => T("Eigen gadget in de oorspronkelijke inventaris beheren", "Manage this gadget in the original inventory"),
        "physics.read" => T("Botsingen in de wereld opvragen", "Query world collisions"),
        "navigation.read" => T("Looproutes door de wereld berekenen", "Find routes in the world"),
        "input.read" => T("Toegewezen spelknoppen en sticks lezen", "Read mapped game actions and sticks"),
        "localization.read" => T("De taal van het spel opvragen", "Read the active game language"),
        "events.subscribe" => T("Spelgebeurtenissen voor deze mod ontvangen", "Receive events for this mod"),
        "save.read" => T("Eigen modvoortgang lezen", "Read this mod’s progress"),
        "save.write" => T("Eigen modvoortgang bewaren of wissen", "Save or clear this mod’s progress"),
        "vehicle.read" => T("Eigen voertuig uitlezen", "Read this mod’s vehicle"),
        "vehicle.write" => T("Eigen voertuig plaatsen en besturen", "Place and control this mod’s vehicle"),
        "assets.read" => T("Eigen modellen, beelden en audio bekijken", "Inspect this mod’s models, images and audio"),
        "entity.write" => T("Je personage verplaatsen en modobjecten beheren", "Move your character and manage mod objects"),
        "player.write" => T("Je personage naar een andere plek teleporteren", "Teleport your character to a new location"),
        "physics.write" => T("Je personage een duw geven en botsingsvlakken beheren", "Apply impulses to your character and manage collision surfaces"),
        "render.read" => T("Ondersteunde beeldfuncties bekijken", "Read supported graphics features"),
        "render.write" => T("Verlichting, water en omgeving aanpassen", "Adjust lights, water and the environment"),
        "level.write" => T("Speelbare gebieden, overgangen en controlepunten beheren", "Manage playable areas, transitions and checkpoints"),
        "mesh.write" => T("Modellen aan objecten koppelen en onderdelen bewegen", "Attach models to objects and move their parts"),
        "terrain.write" => T("Terreinhoogtes en oppervlakken aanpassen", "Change terrain heights and surfaces"),
        "animation.read" => T("Animaties en gewrichtsposities uitlezen", "Read animation clips and joint poses"),
        "animation.write" => T("Skeletten koppelen en animaties afspelen", "Bind rigs and play animations"),
        "render.material.read" => T("Materiaaleigenschappen uitlezen", "Read material settings"),
        "render.material.write" => T("Materialen en texturen van de mod aanpassen", "Change mod materials and textures"),
        "effects.write" => T("Visuele effecten in de wereld plaatsen", "Place visual effects in the world"),
        "interaction.write" => T("Interacties en knoppen bij objecten tonen", "Show interaction prompts on objects"),
        "gameplay.write" => T("Eigen modobjecten beschadigen", "Damage this mod’s objects"),
        "ai.write" => T("Routes van modobjecten bepalen", "Direct mod objects along paths"),
        "mission.write" => T("Missies en taken van de mod beheren", "Manage mod missions and tasks"),
        "audio.write" => T("Geluid afspelen en volume regelen", "Play sounds and control volume"),
        "dialogue.write" => T("Dialogen en keuzes tonen", "Show dialogue and choices"),
        "cinematic.write" => T("Tijdlijnen en scènes afspelen", "Play timelines and cutscenes"),
        "assets.write" => T("Eigen modellen, beelden en audio laden en vrijgeven", "Load and release this mod’s models, images and audio"),
        "player.read" => T("De actieve speler opvragen", "Identify the active player"),
        "entity.read" => T("Posities van entiteiten lezen", "Read entity positions"),
        GuestLibrary.GadgetReadPermission => T("Bezit, toewijzingen en acties van originele gadgets lezen",
            "Read original gadget ownership, assignments and slot actions"),
        GuestLibrary.CameraReadPermission => T("De spelcamera uitlezen", "Read the game camera"),
        GuestLibrary.CameraWritePermission => T("De spelcamera besturen", "Control the game camera"),
        "behavior.ability" => T("Activatie, beweging en effecten regelen", "Control activation, movement and effects"),
        "behavior.vehicle" => T("Instappen, rijden, botsingen en water regelen", "Control entry, driving, collisions and water"),
        "behavior.jetpack" => T("Brandstof, hitte en stuwkracht regelen", "Control fuel, heat and thrust"),
        "behavior.coupe" => T("Rijgedrag en schade regelen", "Control driving and damage"),
        _ => T("Onbekend recht", "Unknown permission")
    };

    private void SelectInstalled(object sender, SelectionChangedEventArgs e)
    {
        if (!busy) Message("");
        RenderDetails();
    }

    private void RenderDetails()
    {
        var reviewing = preview != null;
        var info = preview ?? Selected;
        Installed.IsEnabled = !reviewing;
        Installed.Opacity = reviewing ? 0.65 : 1;
        Add.IsEnabled = Folder != null && !reviewing;
        Refresh.IsEnabled = (Folder != null || sources != null) && !reviewing;
        Choose.IsEnabled = !reviewing;
        if (sources != null) Region.IsEnabled = !reviewing;
        UpdateLaunch();
        Solo.Visibility = !fromLauncher && !reviewing && info != null && GuestLibrary.SupportsSolo(info,TargetRegion)
            ? Visibility.Visible : Visibility.Collapsed;
        Solo.IsEnabled = canLaunch && Solo.Visibility == Visibility.Visible;
        PlayHint.Text = info?.Id switch
        {
            "npc-arena" => T("Testwereld · Pip en Cinder vechten vanzelf. L1 roept Pip terug of stuurt hem weer naar Cinder.",
                "Test World · Pip and Cinder fight automatically. Press L1 to recall Pip or send Pip back."),
            "pip-vs-cinder" when info?.Assets.Contains("files/assets/mod/sly-arena-v1.glb") == true =>
                T("Houd L3 vast en tik op L1 (pc: Tab + 1). Houd Omhoog vast om te wisselen tussen spelen en kijken.",
                  "Hold L3 and tap L1 (PC: Tab + 1). Hold Up to switch between playing and watching."),
            "pip-vs-cinder" => T("Testwereld · Houd L3 vast en tik op L1 om te beginnen. Ontwijk met R1 en sla met Kruis. Op pc begin je standaard met Tab + 1.",
                "Test World · Hold L3 and tap L1 to start. Dodge with R1 and strike with Cross. Default PC shortcut is Tab + 1."),
            _ => ""
        };
        PlayHint.Visibility = PlayHint.Text.Length == 0 ? Visibility.Collapsed : Visibility.Visible;
        Card.Visibility = info is null ? Visibility.Collapsed : Visibility.Visible;
        Intro.Visibility = info is null ? Visibility.Visible : Visibility.Collapsed;
        IntroTitle.Text = Folder is null
            ? T("Kies eerst een map", "Choose a folder first")
            : T("Je bibliotheek is leeg", "Your library is empty");
        IntroText.Text = Folder is null
            ? T("Kies de Mods-map van je Sly 3-profiel of een aparte map om te testen.",
                "Choose the Mods folder of your Sly 3 profile or a separate folder for testing.")
            : T("Kies Pakket bekijken om een C++-mod (.sly3mod) te controleren. Na installatie kies je zelf of je de mod activeert.",
                "Choose Review package to inspect a C++ mod (.sly3mod). After installation you decide whether to enable it.");
        if (info == null) { ShowLibraryIntro(); return; }
        State.Text = reviewing ? T("Pakketcontrole", "Package review") : StatusText(info);
        Compatibility.Text = GuestCompatibility.Summary(info, T("nl","en") == "nl");
        Compatibility.ToolTip = GuestCompatibility.HostAdvice(T("nl","en") == "nl");
        State.Foreground = ColorFor(reviewing ? "AccentHover" : StatusTone(info));
        Requirements.Visibility = info.Dependencies.Length == 0 ? Visibility.Collapsed : Visibility.Visible;
        Requirements.Text = info.Dependencies.Length == 0 ? "" : T("Vereiste mods", "Required mods")
            + "  \u00b7  " + string.Join(", ", info.Dependencies.Select(DescribeRequirement));
        Blockers.Visibility = info.Diagnostics.Length == 0 ? Visibility.Collapsed : Visibility.Visible;
        Blockers.Text = string.Join("\n", info.Diagnostics.Select(DescribeIssue));
        ModName.Text = info.Name;
        Metadata.Text = $"{Kind(info)}  ·  v{info.Version}  ·  {string.Join(" / ", info.Regions.Select(r => r == "Europe" ? "PAL" : r))}  ·  ABI {info.Abi}";
        Identity.Text = info.Id + "  \u00b7  " + T("Opgegeven maker", "Declared author") + "  " + info.Author;
        RightsHeading.Text = T($"Gevraagde rechten ({info.Permissions.Length})", $"Requested permissions ({info.Permissions.Length})");
        Rights.Text = string.Join("\n", info.Permissions.Select(key => $"{Permission(key)}  ({key})"));
        if (info.LevelParts.Length != 0)
            Rights.Text += "\n" + string.Join(", ", info.LevelParts.Select(p =>
                (p.Region == null ? "" : (p.Region == "Europe" ? "PAL" : p.Region) + " · ") +
                $"{p.Record} · {p.Index.Split('/')[1]}").Distinct());
        if (info.Atmospheres.Length != 0)
            Rights.Text += "\n" + GuestAtmosphere.Summary(info.Atmospheres, T);
        Fingerprint.Text = info.Digest;
        var current = entries.FirstOrDefault(entry => entry.Id == info.Id);
        var duplicate = current?.Digest == info.Digest;
        var matches = !fromLauncher || info.Regions.Contains(TargetRegion);
        var canGrant = matches && info.Diagnostics.Length < info.Regions.Length && !info.Diagnostics.Any(issue => issue.Code == "conflict")
            && (!fromLauncher || info.Diagnostics.All(issue => issue.Region != TargetRegion));
        if (!matches)
        {
            Blockers.Visibility = Visibility.Visible;
            Blockers.Text = T("Dit pakket is niet beschikbaar voor de gekozen spelregio.",
                "This package is unavailable for the selected game region.");
        }
        Install.Visibility = Back.Visibility = reviewing ? Visibility.Visible : Visibility.Collapsed;
        Install.Content = current == null ? T("Installeren", "Install") : T("Versie vervangen", "Replace version");
        if (info.ReplacesLegacy is { } sample)
        {
            Install.Content = T("Back-up maken en vervangen", "Back up and replace");
            Blockers.Visibility = Visibility.Visible;
            Blockers.Text = T($"Je originele Alpha-voorbeeld ({sample.Folder}) wordt verplaatst naar de back-upmap. De nieuwe mod blijft uitgeschakeld.",
                $"Your original Alpha sample ({sample.Folder}) will move to the backup folder. The new mod will stay disabled.")
                + (Blockers.Text.Length == 0 ? "" : "\n" + Blockers.Text);
        }
        if (duplicate && info.HasCover) Install.Content = T("Hoes bijwerken", "Update cover");
        Install.IsEnabled = matches && (!duplicate || info.HasCover);
        Disable.Visibility = !reviewing && info.Enabled ? Visibility.Visible : Visibility.Collapsed;
        Grant.Visibility = !reviewing && !info.Enabled ? Visibility.Visible : Visibility.Collapsed;
        Grant.IsEnabled = canGrant;
        Grant.Content = T("Toestaan en activeren", "Grant and enable") + (canGrant && info.Diagnostics.Length != 0
            ? " (" + string.Join(" / ", info.Regions.Except(info.Diagnostics.Select(issue => issue.Region)).Select(RegionName)) + ")"
            : "");
        Grant.ToolTip = canGrant ? null : Blockers.Text;
        ToolTipService.SetShowOnDisabled(Grant, true);
        Rollback.Visibility = !reviewing && info.CanRollback ? Visibility.Visible : Visibility.Collapsed;
        Explanation.Text = reviewing ? duplicate ? T("Dit pakket is al geïnstalleerd.", "This package is already installed.")
            : current == null ? T("Na installatie blijft de mod uitgeschakeld.", "This mod will be disabled after installation.")
            : T($"Vervangt v{current.Version} en schakelt de mod uit. Controleer de rechten opnieuw.",
                $"Replaces v{current.Version} and disables the mod. Review the permissions again.")
            : info.Enabled ? T("Uitschakelen trekt de toestemming voor de volgende test in.", "Disabling revokes permission for the next test.")
            : !canGrant ? T("Los de meldingen hierboven op voordat je toestemming geeft.",
                "Resolve the issues above before granting access.")
            : T("Geef alleen toestemming als je de maker vertrouwt. Dit geldt uitsluitend voor dit pakket.",
                "Grant access only if you trust the author. Permission applies to this exact package.");
        if (info.ReplacesLegacy is { } prior)
            Explanation.Text = T("Back-up in de Mods-map", "Backup in the Mods folder") + "\n" + prior.Backup;
        if (info.LocalVehicleWorld is { } source)
            Explanation.Text += "\n" + T($"Dit model gebruikt {source} uit je eigen installatie. Selecteer de mod om hem apart te testen.",
                $"This model uses {source} from your installation. Select the enabled mod to test it on its own.");
        Details.ScrollToTop();
    }

    private async void ChangePackage(object sender, RoutedEventArgs e) => await Apply((Button)sender);

    internal Task Apply(Button command)
    {
        if (Folder is not { } root || (preview ?? Selected) is not { } info
            || !command.IsEnabled || command.Visibility != Visibility.Visible) return Task.CompletedTask;
        var file = packagePath;
        var install = command == Install;
        var grant = command == Grant;
        var disable = command == Disable;
        var rollback = command == Rollback;
        if (!install && !grant && !disable && !rollback) return Task.CompletedTask;
        return Execute(async () =>
        {
            var list = await Task.Run(() =>
            {
                if (install) GuestLibrary.Install(root, file!, info.Digest, info.ReplacesLegacy?.ReviewCode);
                else if (grant) GuestLibrary.Enable(root, info.Id, info.Digest);
                else if (disable) GuestLibrary.Disable(root, info.Id);
                else GuestLibrary.Rollback(root, info.Id, info.Digest);
                return ReadInventory(root);
            });
            ShowEntries(list.Guests, info.Id, list.Classic);
            ReviewResult = 0;
            Message(install && Selected?.Enabled == true ? T("De mod is al actief. De hoes is bijgewerkt.", "The mod is already enabled. Cover updated.")
                : install && info.ReplacesLegacy is { } sample ? T("Geïnstalleerd en uitgeschakeld. Back-up in ", "Installed and disabled. Backup in ") + sample.Backup
                : install ? T("Mod geïnstalleerd. Controleer de rechten om te activeren.", "Installed. Review permissions before enabling.")
                : grant ? T("Mod geactiveerd.", "Mod enabled.")
                : disable ? T("Mod uitgeschakeld.", "Mod disabled.")
                : T("Vorige versie teruggezet en uitgeschakeld.", "Previous version restored and disabled."), "Good");
        });
    }

    private async void ChooseRegion(object sender, SelectionChangedEventArgs e)
    {
        UpdateLaunch();
        if (IsLoaded && !busy && sources != null && ManualFolder == null && preview == null) await DetectFolder();
    }

    private void UpdateLaunch()
    {
        var active = entries.Count(entry => entry.ActiveRegions.Contains(TargetRegion));
        EnabledCount.Text = active == 0 && entries.Any(entry => entry.ActiveRegions.Length != 0)
            ? T("Kies een regio met actieve mods.", "Choose a region with enabled mods.")
            : T($"{active} actief voor deze regio", $"{active} enabled for this region");
        if (!canLaunch && !fromLauncher) EnabledCount.Text = T("Wacht tot de build of test is afgerond.", "Wait for the build or playtest to finish.");
        var level = entries.Where(entry => entry.ActiveRegions.Contains(TargetRegion))
            .SelectMany(entry => entry.LevelPartsFor(TargetRegion)).OrderBy(p => p.Record).FirstOrDefault();
        var code = level?.Index.Split('/')[1];
        // Keep level underscores literal, even with access keys enabled in the button template.
        Launch.Content = code == null ? T("Test actieve mods", "Test enabled mods") :
            new TextBlock { Text = code.Length <= 14 ? "Test " + code : "Test level " + level!.Record };
        Launch.ToolTip = code == null ? T("Open de Testwereld.", "Open Test World.") :
            T("Test de actieve mods in een apart profiel · ", "Test enabled mods in an isolated profile · ") + code;
        Launch.IsEnabled = canLaunch && active != 0 && preview == null;
        if (preview == null && entries.Any(m=>m.LocalVehicleWorld!=null && m.ActiveRegions.Contains(TargetRegion)))
        {
            var current=SelectedVehicle;
            Launch.Content = current == null ? T("Kies voertuig","Select vehicle") : Kind(current);
            Launch.IsEnabled = canLaunch && current!=null;
            Launch.ToolTip = current==null ? T("Kies een actief gekoppeld voertuig.", "Select an enabled linked vehicle.")
                : T("Alleen dit voertuig testen in de Testwereld.", "Test just this vehicle in Test World.");
            if (canLaunch) EnabledCount.Text = current==null ? T("Kies een actief voertuig uit de lijst.", "Select an enabled vehicle in the list.")
                : T("Alleen geselecteerd voertuig", "Selected vehicle only");
        }
        if (Folder == null) EnabledCount.Text = "";
        else if (preview == null && Installed.SelectedItem is Row { Classic: not null })
        {
            Launch.IsEnabled = false;
            EnabledCount.Text = T("Beheer in SafeHouse", "Managed in SafeHouse");
        }
    }

    private void LaunchActive(object sender, RoutedEventArgs e)
    {
        if (Launch.IsEnabled && Folder != null) DialogResult = true;
    }
}
