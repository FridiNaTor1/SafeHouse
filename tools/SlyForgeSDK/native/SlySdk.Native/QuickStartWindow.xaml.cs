using System.IO;
using System.Windows;
using System.Windows.Automation;
using System.Windows.Controls;
using System.Windows.Media;
using Microsoft.Win32;

namespace SlySdk.Native;

// Keep the default project directory beside a paired installation. Windows shell
// folders can still refer to the normal Documents folder in a portable process.
internal static class PortableProjects
{
    internal static string? Folder => SafeHouseInstallations.PairedRoot is string root
        ? Path.Combine(root, "Projects") : null;

    internal static void Configure(CommonItemDialog picker)
    {
        if (Folder is not { } folder) return;
        picker.AddToRecent = false;
        picker.InitialDirectory = picker.DefaultDirectory = Directory.Exists(folder)
            ? folder : SafeHouseInstallations.PairedRoot!;
    }
}

internal enum QuickGoal { Blank, World, Original, Model, Rig, Vehicle, Shader, Code, Hud, Campaign, Logic, Blender, Advanced }
internal enum QuickVariant { Islands, Canals, Courtyard, Empty, Water, Hello, Bare, Neutral, Look, Cinema, StudioV2, LunaV2,
    Laguna, LunaV1, Adaptive, Weather, Afterglow, BlueHour, AfterglowWorlds }

internal partial class QuickStartWindow : Window
{
    private readonly Func<string, string, string> T;
    private readonly IEnumerable<Recent> recent;
    private readonly Dictionary<QuickGoal, string> names = [];
    private readonly Dictionary<QuickGoal, Button> buttons = [];
    private QuickVariant terrain = QuickVariant.Islands, code = QuickVariant.Bare, shader = QuickVariant.Neutral;
    internal QuickVariant ShaderKind => shader;
    internal bool IsAtmosphere => Goal == QuickGoal.Shader && shader is QuickVariant.Afterglow or QuickVariant.BlueHour or QuickVariant.AfterglowWorlds;
    // The title is the exact bundled filename. Only the display label carries the version suffix.
    internal static readonly (QuickVariant Variant, string Title, bool V2)[] ShaderTemplates =
    [
        (QuickVariant.StudioV2, "Studio Look v2", true), (QuickVariant.LunaV2, "Luna Notte v2", true),
        (QuickVariant.Cinema, "Cinematic v2", true), (QuickVariant.Laguna, "Laguna", true),
        (QuickVariant.Weather, "Venice Weather", true), (QuickVariant.Look, "Studio Look", false),
        (QuickVariant.LunaV1, "Luna Notte", false), (QuickVariant.Adaptive, "Venice Adaptive", false)
    ];
    private string ShaderLabel(QuickVariant kind) => kind switch
    {
        QuickVariant.Neutral => T("Lege GLSL", "Blank GLSL"),
        QuickVariant.Cinema => T("Filmisch v2", "Cinematic v2"),
        QuickVariant.AfterglowWorlds => T("Afterglow · alle levels","Afterglow · all levels"),
        QuickVariant.Afterglow => "Afterglow · v_canal",
        QuickVariant.BlueHour => "Blue Hour · v_canal",
        _ => MainWindow.ShaderTemplateLabel(ShaderTemplates.Single(x => x.Variant == kind).Title)
    };
    private readonly HashSet<string> shaderSamples;
    private int seed = 42;
    private string? parent;
    private bool parentReady;
    internal QuickGoal Goal { get; private set; }
    internal string FileName { get; private set; } = "";
    internal bool Bare => code == QuickVariant.Bare;
    internal LevelDesign? Design { get; private set; }
    internal string TemplateName { get; private set; } = "";
    internal string Hint => Next.Text;

    internal QuickStartWindow(Window owner, Func<string, string, string> text, IEnumerable<Recent> recentProjects, IEnumerable<string>? availableShaders = null)
    {
        T = text;
        recent = recentProjects;
        shaderSamples = new HashSet<string>(availableShaders ?? [], StringComparer.Ordinal);
        InitializeComponent();
        Owner = owner;
        Icon = owner.Icon;
        ShowActivated = owner.ShowActivated;
        FontFamily = owner.FontFamily;
        FontSize = Math.Clamp(owner.FontSize, 13, 16);
        var area = MainWindow.ComponentWorkArea(owner);
        Width = Math.Min(1030, area.Width * .96);
        Height = Math.Min(720, area.Height * .94);
        MinWidth = Math.Min(410, Width);
        MinHeight = Math.Min(355, Height);
        Title = T("Nieuw project", "New project") + " · SlyForge Studio";
        Cancel.Content = T("Annuleren", "Cancel");
        Back.Content = T("Terug", "Back");
        Advanced.Content = T("Alle sjablonen…", "All templates…");
        Advanced.ToolTip = T("Alle sjablonen, talen en instellingen", "All templates, languages and settings");
        Create.Content = T("Project maken", "Create project");
        NameCaption.Text = T("Projectnaam", "Project name");
        AutomationProperties.SetName(ProjectName, NameCaption.Text);
        PathCaption.Text = T("Nieuwe projectmap", "New project folder");
        ChooseFolderLabel.Text = T("Wijzigen…", "Change…");
        AutomationProperties.SetName(ChooseFolder, ChooseFolderLabel.Text);
        EmptyLabel.Text = T("Of begin zonder land", "Or start without land");
        PreviewTitle.Text = T("Voorbeeld", "Preview");
        FirstStep.Text = T("Je eerste stap", "First step");
        Regenerate.Content = T("Andere indeling", "Shuffle layout");
        Regenerate.Click += (_, _) => { seed = (seed + 1) % 1000000; RefreshPreview(); };
        ProjectName.TextChanged += (_, _) => CheckName();
        ChooseFolder.Click += (_, _) => Browse();
        Advanced.Click += (_, _) => Finish(QuickGoal.Advanced);
        Back.Click += (_, _) => ShowGoals();
        Create.Click += (_, _) => { if (CheckName()) Finish(Goal); };
        Page.SizeChanged += (_, _) => Fit();
        Scroll.SizeChanged += (_, _) => Fit();
        AddGoal(QuickGoal.Blank, "NewIcon", T("Leeg project", "Blank project"),
            T("Start met je eigen scène, modellen en scripts.", "Start with your own scene, models and scripts."));
        AddGoal(QuickGoal.Logic, "ObjectsIcon", T("Mod zonder code", "No-code mod"),
            T("Plaats objecten en verbind acties.", "Place objects and connect actions."));
        AddGoal(QuickGoal.Original, "ViewportIcon", T("Level bewerken", "Edit a level"),
            T("Open je eigen speldata van boven of in 3D.", "Open a game level from above or in 3D."));
        AddGoal(QuickGoal.World, "WorldIcon", T("Nieuwe wereld", "New world"),
            T("Teken terrein of genereer een speelbare kaart.", "Draw terrain or generate a playable map."));
        AddGoal(QuickGoal.Model, "MeshIcon", T("3D-model", "3D model"),
            T("Begin leeg, importeer een GLB of open Blender.", "Start empty, import a GLB or open Blender."));
        AddGoal(QuickGoal.Rig, "CharacterIcon", T("Animatie", "Animation"),
            T("Kies een rig en bewerk beweging op de tijdlijn.", "Pick a rig and edit motion on the timeline."));
        AddGoal(QuickGoal.Vehicle, "Vehicle", T("Voertuigen", "Vehicles"),
            T("Ontwerp voor de weg, het water of de lucht.", "Build for the road, water or sky."));
        AddGoal(QuickGoal.Shader, "LightIcon", "Shader Studio",
            T("Schrijf GLSL en test licht, water en materialen.", "Write GLSL and test light, water and materials."));
        AddGoal(QuickGoal.Code, "CodeIcon", T("C++-mod", "C++ mod"),
            T("Schrijf eigen spelgedrag met de SDK.", "Write custom gameplay using the SDK."));
        AddGoal(QuickGoal.Hud, "OverviewIcon", T("Spelmenu en HUD", "Game menu and HUD"),
            T("Plaats tekst, knoppen en meters in je scherm.", "Place text, buttons and gauges on screen."));
        AddGoal(QuickGoal.Campaign, "WorldIcon", T("Campagne", "Campaign"),
            T("Verbind gebieden, missies en doelen.", "Connect areas, missions and objectives."));
        AddGoal(QuickGoal.Blender, "MeshIcon", "Blender",
            T("Bewerk een GLB of werk in Blender.", "Edit a GLB or work in Blender."));
        ShowGoals();
    }

    private void AddGoal(QuickGoal goal, string icon, string label, string description)
    {
        var glyph = icon switch
        {
            "Vehicle" => Geometry.Parse("M3 10 L6 5 H18 L21 10 V18 H3 Z M3 10 H21 M5 18 V21 H8 V18 M16 18 V21 H19 V18 M6 14 H8 M16 14 H18"),
            _ => (Geometry)FindResource(icon)
        };
        var layout = new DockPanel();
        var tile = new Border
        {
            Width = 35, Height = 35, CornerRadius = new(7), Margin = new(0,0,10,0),
            Background = (Brush)FindResource("Selected"),
            Child = new System.Windows.Shapes.Path
            {
                Data = glyph, Stretch = Stretch.Uniform, Width = 22, Height = 22,
                Stroke = (Brush)FindResource("AccentHover"), StrokeThickness = 1.8,
                StrokeLineJoin = PenLineJoin.Round, StrokeStartLineCap = PenLineCap.Round, StrokeEndLineCap = PenLineCap.Round
            }
        };
        var arrow = new System.Windows.Shapes.Path
        {
            Data = Geometry.Parse("M0 0 L5 5 L0 10"), Stroke = (Brush)FindResource("Muted"), StrokeThickness = 1.5,
            VerticalAlignment = VerticalAlignment.Center, Margin = new(10,0,1,0)
        };
        DockPanel.SetDock(arrow, Dock.Right);
        layout.Children.Add(tile);
        layout.Children.Add(arrow);
        var body = new StackPanel { VerticalAlignment = VerticalAlignment.Center };
        body.Children.Add(new TextBlock { Text = label, FontSize = 16, FontWeight = FontWeights.SemiBold, TextWrapping = TextWrapping.Wrap });
        body.Children.Add(new TextBlock { Text = description, Margin = new(0,5,0,0), TextWrapping = TextWrapping.Wrap,
            Foreground = (Brush)FindResource("Muted") });
        layout.Children.Add(body);
        var button = new Button
        {
            Content = layout, Margin = new(5), Padding = new(12,8,12,8), MinHeight = 78, Tag = goal,
            Background = (Brush)FindResource("Panel"), HorizontalContentAlignment = HorizontalAlignment.Stretch
        };
        AutomationProperties.SetName(button, label);
        AutomationProperties.SetHelpText(button, description);
        button.Click += (_, _) =>
        {
            if (goal is QuickGoal.Original or QuickGoal.Model or QuickGoal.Rig or QuickGoal.Vehicle
                or QuickGoal.Logic or QuickGoal.Campaign or QuickGoal.Blender) Finish(goal);
            else ShowSetup(goal);
        };
        buttons[goal] = button;
        Goals.Children.Add(button);
    }

    private void Finish(QuickGoal goal)
    {
        Goal = goal;
        DialogResult = true;
    }

    private void Fit()
    {
        bool compact = Scroll.ActualHeight < 568;
        bool narrow = Page.ActualWidth < 626;
        bool dense = compact || Page.ActualWidth < 815 && Scroll.ActualHeight < 720;
        bool tileRow = Page.ActualWidth >= (dense ? 667 : 878);
        Goals.Columns = tileRow ? 3 : Page.ActualWidth >= 456 ? 2 : 1;
        Brand.Visibility = compact ? Visibility.Collapsed : Visibility.Visible;
        Introduction.Visibility = compact && Details.Visibility == Visibility.Visible ? Visibility.Collapsed : Visibility.Visible;
        Introduction.Margin = compact ? new(0,4,0,10) : new(0,5,0,19);
        Page.Margin = compact ? new(16,10,16,8) : new(26,24,26,18);
        Headline.FontSize = compact ? 21 : 27;
        Headline.Margin = compact && Details.Visibility == Visibility.Visible ? new(0,0,0,7) : new(0);
        Preview.Height = compact ? 98 : 166;
        PreviewCard.Padding = compact ? new(9) : new(15);
        Options.Margin = compact ? new(0,7,0,0) : new(0,18,0,0);
        FolderCaption.Margin = compact ? new(0,2,0,2) : new(0,18,0,5);
        FolderPanel.Padding = compact ? new(7,4,7,4) : new(10,8,10,8);
        foreach (var button in buttons.Values)
        {
            var dock = (DockPanel)button.Content;
            var body = (StackPanel)dock.Children[2];
            body.Children[1].Visibility = dense ? Visibility.Collapsed : Visibility.Visible;
            button.ToolTip = dense ? AutomationProperties.GetHelpText(button) : null;
            button.Padding = dense ? new(8,4,8,4) : new(12,8,12,8);
            button.MinHeight = dense ? 44 : 78;
            button.Margin = dense ? new(4,3,4,3) : new(5);
            dock.Children[1].Visibility = dense ? Visibility.Collapsed : Visibility.Visible;
            var icon = (Border)dock.Children[0];
            icon.Width = icon.Height = dense ? 29 : 35;
        }
        RightColumn.Width = narrow ? new GridLength(0) : new GridLength(1, GridUnitType.Star);
        Grid.SetColumn(PreviewCard, narrow ? 0 : 1);
        Grid.SetRow(PreviewCard, narrow ? 2 : 0);
        PreviewCard.Margin = narrow ? new(0,18,0,0) : new(24,0,0,0);
    }

    private void ShowGoals()
    {
        bool back = Details.Visibility == Visibility.Visible;
        if (back) names[Goal] = ProjectName.Text;
        Feedback.Visibility = Visibility.Collapsed;
        Goals.Visibility = Advanced.Visibility = Visibility.Visible;
        Details.Visibility = Back.Visibility = Create.Visibility = Visibility.Collapsed;
        Overline.Text = T("SLYFORGE   /   NIEUW PROJECT", "SLYFORGE   /   NEW PROJECT");
        Headline.Text = T("Wat wil je maken?", "What would you like to make?");
        Introduction.Text = T("Kies een werkruimte. Voorbeeldprojecten staan apart bij Modvoorbeelden.",
            "Choose a workspace. Find ready-made projects under Mod examples.");
        Fit();
        Scroll.ScrollToTop();
        if (back) buttons[Goal].Focus();
    }

    internal void ShowSetup(QuickGoal goal)
    {
        Goal = goal;
        Goals.Visibility = Advanced.Visibility = Visibility.Collapsed;
        Details.Visibility = Back.Visibility = Create.Visibility = Visibility.Visible;
        Overline.Text = T("NIEUW PROJECT   /   INSTELLEN", "NEW PROJECT   /   SETUP");
        Headline.Text = AutomationProperties.GetName(buttons[goal]);
        Introduction.Text = T("Kies een naam. Je project krijgt een eigen map.", "Choose a name. Your project gets its own folder.");
        if (parent == null) SetParent(ProjectParent(recent));
        string suggested = goal switch
        {
            QuickGoal.World => T("Mijn wereld", "My world"),
            QuickGoal.Hud => T("Mijn spelmenu", "My menu"),
            QuickGoal.Shader => T("Mijn shader", "My shader"),
            _ => T("Mijn mod", "My mod")
        };
        if (!names.TryGetValue(goal, out var name))
        {
            name = suggested;
            for (int i = 2; i < 1000 && Path.Exists(Path.Combine(parent!, name)); ++i)
                name = $"{suggested} {i}";
        }
        ProjectName.Text = name;
        Variants.Children.Clear();
        Blanks.Children.Clear();
        Options.Visibility = goal is QuickGoal.World or QuickGoal.Code or QuickGoal.Shader ? Visibility.Visible : Visibility.Collapsed;
        EmptyOptions.Visibility = goal is QuickGoal.World or QuickGoal.Shader ? Visibility.Visible : Visibility.Collapsed;
        EmptyLabel.Text = goal == QuickGoal.Shader ? T("Water en licht · per level", "Water and lighting · by level")
            : T("Of begin zonder land", "Or start without land");
        if (goal == QuickGoal.World)
        {
            VariantTitle.Text = T("Wereld genereren", "Generate a world");
            Option(Variants, QuickVariant.Islands, T("Eilanden", "Islands"));
            Option(Variants, QuickVariant.Canals, T("Grachten", "Canals"));
            Option(Variants, QuickVariant.Courtyard, T("Binnenplaats", "Courtyard"));
            Option(Blanks, QuickVariant.Empty, T("Lege kaart", "Empty map"));
            Option(Blanks, QuickVariant.Water, T("Vlak water", "Flat water"));
        }
        else if (goal == QuickGoal.Code)
        {
            VariantTitle.Text = T("Begin met", "Start with");
            Option(Variants, QuickVariant.Bare, T("Lege C++-mod", "Blank C++ mod"));
            Option(Variants, QuickVariant.Hello, T("Eerste bericht", "First message"));
        }
        else if (goal == QuickGoal.Shader)
        {
            VariantTitle.Text = T("Begin met", "Start with");
            Option(Variants, QuickVariant.Neutral, ShaderLabel(QuickVariant.Neutral));
            foreach (var template in ShaderTemplates)
                if (shaderSamples.Contains(template.Title) || template.Variant == QuickVariant.Look)
                    Option(Variants, template.Variant, ShaderLabel(template.Variant));
            Option(Blanks, QuickVariant.AfterglowWorlds, ShaderLabel(QuickVariant.AfterglowWorlds));
            Option(Blanks, QuickVariant.Afterglow, ShaderLabel(QuickVariant.Afterglow));
            Option(Blanks, QuickVariant.BlueHour, ShaderLabel(QuickVariant.BlueHour));
        }
        Fit();
        CheckName();
        RefreshPreview();
        Scroll.ScrollToTop();
        ProjectName.Focus();
        ProjectName.SelectAll();
    }

    private void Option(Panel host, QuickVariant variant, string caption)
    {
        var option = new RadioButton
        {
            Content = caption, Tag = variant, GroupName = "Start",
            Style = (Style)FindResource("Variant"),
            IsChecked = (Goal == QuickGoal.World ? terrain : Goal == QuickGoal.Shader ? shader : code) == variant
        };
        AutomationProperties.SetName(option, caption);
        AutomationProperties.SetAutomationId(option, "QuickVariant_" + variant);
        option.Checked += (_, _) =>
        {
            if (Goal == QuickGoal.World) terrain = variant;
            else if (Goal == QuickGoal.Shader) shader = variant;
            else code = variant;
            RefreshPreview();
        };
        host.Children.Add(option);
    }

    private void Browse()
    {
        var picker = new OpenFolderDialog { Title = T("Waar komt de nieuwe projectmap?", "Where should the new project folder go?") };
        PortableProjects.Configure(picker);
        if (Directory.Exists(parent)) picker.InitialDirectory = parent;
        if (picker.ShowDialog(this) != true) return;
        SetParent(picker.FolderName);
        CheckName();
    }

    // Validate the ancestors on folder selection, not on every keystroke.
    // StartQuickProject checks the full path again before publishing.
    internal void SetParent(string directory)
    {
        parent = directory;
        try { parentReady = UsableParent(directory); }
        catch (Exception e) when (e is IOException or InvalidDataException or ArgumentException or UnauthorizedAccessException or NotSupportedException)
        {
            parentReady = false;
        }
    }

    internal static string ProjectParent(IEnumerable<Recent> recentProjects)
    {
        if (PortableProjects.Folder is string portable) return portable;
        // A .slyn in its own folder belongs beside the next project, never inside it.
        foreach (var item in recentProjects)
        {
            try
            {
                if (!item.Path.EndsWith(".slyn", StringComparison.OrdinalIgnoreCase) || !Path.IsPathFullyQualified(item.Path)
                    || item.Path.StartsWith(@"\\") || !File.Exists(item.Path)) continue;
                var dir = Directory.GetParent(item.Path);
                if (dir == null) continue;
                if (dir.Name.Equals(Path.GetFileNameWithoutExtension(item.Path), StringComparison.OrdinalIgnoreCase)
                    || File.Exists(Path.Combine(dir.FullName, GuestWorkspace.Marker))) dir = dir.Parent;
                if (dir?.Parent == null || !UsableParent(dir.FullName)) continue;
                return dir.FullName;
            }
            catch (Exception e) when (e is IOException or InvalidDataException or ArgumentException or UnauthorizedAccessException or NotSupportedException) { }
        }
        var docs = Environment.GetFolderPath(Environment.SpecialFolder.MyDocuments);
        if (string.IsNullOrEmpty(docs)) docs = Environment.GetFolderPath(Environment.SpecialFolder.UserProfile);
        return Path.Combine(docs, "SlyForge", "Projects");
    }

    internal static bool UsableParent(string parent)
    {
        if (!Path.IsPathFullyQualified(parent) || parent.StartsWith(@"\\")) return false;
        ProjectDisk.CheckDestination(Path.Combine(parent, "Project.slyn"));
        for (var dir = new DirectoryInfo(parent); dir != null; dir = dir.Parent)
            if (File.Exists(dir.FullName) || (dir.Exists && (dir.Attributes & FileAttributes.ReparsePoint) != 0) ||
                Directory.Exists(Path.Combine(dir.FullName,"World")) || Directory.Exists(Path.Combine(dir.FullName,"installations"))) return false;
        return true;
    }

    private bool CheckName()
    {
        if (parent == null) return false;
        FileName = "";
        var name = ProjectName.Text.Trim();
        Destination.Text = parent;
        string? error = null;
        if (!parentReady)
            error = T("Kies een lokale map buiten het spel en de editor.", "Choose a local folder outside the game and editor.");
        else if (name.Length is 0 or > 120)
            error = T("Gebruik een naam van 1 tot 120 tekens.", "Choose a name between 1 and 120 characters.");
        else
        {
            try
            {
                if (name.Contains('/') || name.IndexOfAny(Path.GetInvalidFileNameChars()) >= 0)
                    throw new InvalidDataException();
                ProjectArchive.ValidatePath(name);
                var folder = Path.Combine(parent, name);
                Destination.Text = folder;
                var file = Path.Combine(folder, name + ".slyn");
                if (Path.Exists(folder)) error = T("Deze map bestaat al. Kies een andere naam of locatie.",
                    "This folder already exists. Choose a different name or location.");
                else FileName = file;
            }
            catch (InvalidDataException)
            {
                error = T("Kies een geldige Windows-mapnaam.", "Choose a valid Windows folder name.");
            }
            catch (Exception e) when (e is IOException or ArgumentException or UnauthorizedAccessException or NotSupportedException)
            {
                error = T("Kies een lokale map buiten het spel en de editor.", "Choose a local folder outside the game and editor.");
            }
        }
        Feedback.Text = error ?? "";
        Feedback.Visibility = error == null ? Visibility.Collapsed : Visibility.Visible;
        Create.IsEnabled = error == null;
        return error == null;
    }
}
