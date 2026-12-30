using System.IO;
using System.Windows;
using System.Windows.Automation;
using System.Windows.Controls;
using System.Windows.Media;
using Microsoft.Win32;

namespace SlySdk.Native;

internal enum QuickGoal { World, Original, Jetpack, Code, Hud, Vehicle, Advanced }
internal enum QuickVariant { Islands, Canals, Courtyard, Empty, Water, Hello, Bare }

internal partial class QuickStartWindow : Window
{
    private readonly Func<string, string, string> T;
    private readonly IEnumerable<Recent> recent;
    private readonly Dictionary<QuickGoal, string> names = [];
    private readonly Dictionary<QuickGoal, Button> buttons = [];
    private QuickVariant terrain = QuickVariant.Islands, code = QuickVariant.Hello;
    private int seed = 42;
    private string? parent;
    private bool parentReady;
    internal QuickGoal Goal { get; private set; }
    internal string FileName { get; private set; } = "";
    internal bool Bare => code == QuickVariant.Bare;
    internal LevelDesign? Design { get; private set; }
    internal string TemplateName { get; private set; } = "";
    internal string Hint => Next.Text;

    internal QuickStartWindow(Window owner, Func<string, string, string> text, IEnumerable<Recent> recentProjects)
    {
        T = text;
        recent = recentProjects;
        InitializeComponent();
        Owner = owner;
        Icon = owner.Icon;
        ShowActivated = owner.ShowActivated;
        FontFamily = owner.FontFamily;
        FontSize = Math.Clamp(owner.FontSize, 13, 16);
        Width = Math.Min(890, Math.Max(340, SystemParameters.WorkArea.Width - 24));
        Height = Math.Min(590, Math.Max(325, SystemParameters.WorkArea.Height - 24));
        MinWidth = Math.Min(410, Width);
        MinHeight = Math.Min(355, Height);
        Title = T("Nieuw project", "New project") + " · SlyForge Studio";
        Cancel.Content = T("Annuleren", "Cancel");
        Back.Content = T("Terug", "Back");
        Advanced.Content = T("Geavanceerd…", "Advanced…");
        Advanced.ToolTip = T("Alle sjablonen, talen en instellingen", "All templates, languages and settings");
        Create.Content = T("Project maken", "Create project");
        NameCaption.Text = T("Projectnaam", "Project name");
        AutomationProperties.SetName(ProjectName, NameCaption.Text);
        PathCaption.Text = T("Nieuwe projectmap", "New project folder");
        ChooseFolder.Content = T("Wijzigen…", "Change…");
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
        AddGoal(QuickGoal.World, "WorldIcon", T("Nieuwe wereld", "New world"),
            T("Genereer een speelbare kaart of begin met leeg terrein of water.",
              "Generate a playable map or start with an empty map or water."));
        AddGoal(QuickGoal.Original, "ViewportIcon", T("Bestaand level van boven", "Existing level from above"),
            T("Kies een level uit je eigen Sly 3 en bewerk het van bovenaf.",
              "Choose a level from your copy of Sly 3 and edit it from above."));
        AddGoal(QuickGoal.Jetpack, "Jetpack", T("Nieuwe jetpack", "New jetpack"),
            T("Pas het model, de straalpijpen en de vlammen aan in de 3D-editor.",
              "Shape the model, nozzles and flames in the 3D editor."));
        AddGoal(QuickGoal.Code, "CodeIcon", T("Eigen C++-mod", "Custom C++ mod"),
            T("Verander een bericht in het spel of schrijf zelf de eerste regel.",
              "Change a message in the game or write your own code from scratch."));
        AddGoal(QuickGoal.Hud, "OverviewIcon", T("Spelmenu en HUD", "Game menu and HUD"),
            T("Sleep tekst, knoppen en een energiebalk op hun plaats.",
              "Drag labels, buttons and an energy bar into place."));
        AddGoal(QuickGoal.Vehicle, "Vehicle", T("Voertuig", "Vehicle"),
            T("Bewerk een rijdbare auto en probeer hem uit in de testwereld.",
              "Customize a drivable car and try it in Test World."));
        ShowGoals();
    }

    private void AddGoal(QuickGoal goal, string icon, string label, string description)
    {
        var glyph = icon switch
        {
            "Jetpack" => Geometry.Parse("M3 16 V7 A3 3 0 0 1 9 7 V16 Z M15 16 V7 A3 3 0 0 1 21 7 V16 Z M9 9 H15 M9 14 H15 M4 19 L6 22 8 19 M16 19 L18 22 20 19"),
            "Vehicle" => Geometry.Parse("M3 10 L6 5 H18 L21 10 V18 H3 Z M3 10 H21 M5 18 V21 H8 V18 M16 18 V21 H19 V18 M6 14 H8 M16 14 H18"),
            _ => (Geometry)FindResource(icon)
        };
        var layout = new DockPanel();
        var tile = new Border
        {
            Width = 44, Height = 44, CornerRadius = new(10), Margin = new(0,0,14,0),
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
            Content = layout, Margin = new(5), Padding = new(16,12,16,12), MinHeight = 105, Tag = goal,
            Background = (Brush)FindResource("Panel"), HorizontalContentAlignment = HorizontalAlignment.Stretch
        };
        AutomationProperties.SetName(button, label);
        AutomationProperties.SetHelpText(button, description);
        button.Click += (_, _) =>
        {
            if (goal is QuickGoal.Original or QuickGoal.Jetpack) Finish(goal);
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
        bool narrow = Page.ActualWidth < 650;
        Goals.Columns = narrow ? 1 : 2;
        RightColumn.Width = narrow ? new GridLength(0) : new GridLength(1, GridUnitType.Star);
        Grid.SetColumn(PreviewCard, narrow ? 0 : 1);
        Grid.SetRow(PreviewCard, narrow ? 1 : 0);
        PreviewCard.Margin = narrow ? new(0,18,0,0) : new(24,0,0,0);
    }

    private void ShowGoals()
    {
        bool back = Details.Visibility == Visibility.Visible;
        if (back) names[Goal] = ProjectName.Text;
        Goals.Visibility = Advanced.Visibility = Visibility.Visible;
        Details.Visibility = Back.Visibility = Create.Visibility = Visibility.Collapsed;
        Overline.Text = T("SLYFORGE   /   NIEUW PROJECT", "SLYFORGE   /   NEW PROJECT");
        Headline.Text = T("Wat wil je maken?", "What would you like to make?");
        Introduction.Text = T("Kies je doel. Je kunt later alle gereedschappen gebruiken.",
            "Choose a starting point. All tools will still be available.");
        Scroll.ScrollToTop();
        if (back) buttons[Goal].Focus();
    }

    private void ShowSetup(QuickGoal goal)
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
            QuickGoal.Vehicle => T("Mijn auto", "My car"),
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
        Options.Visibility = goal is QuickGoal.World or QuickGoal.Code ? Visibility.Visible : Visibility.Collapsed;
        EmptyOptions.Visibility = goal == QuickGoal.World ? Visibility.Visible : Visibility.Collapsed;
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
            Option(Variants, QuickVariant.Hello, T("Een bericht", "A message"));
            Option(Variants, QuickVariant.Bare, T("Helemaal leeg", "Empty project"));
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
            IsChecked = (Goal == QuickGoal.World ? terrain : code) == variant
        };
        option.Checked += (_, _) =>
        {
            if (Goal == QuickGoal.World) terrain = variant;
            else code = variant;
            RefreshPreview();
        };
        host.Children.Add(option);
    }

    private void Browse()
    {
        var picker = new OpenFolderDialog { Title = T("Waar komt de nieuwe projectmap?", "Where should the new project folder go?") };
        if (Directory.Exists(parent)) picker.InitialDirectory = parent;
        if (picker.ShowDialog(this) != true) return;
        SetParent(picker.FolderName);
        CheckName();
    }

    // Validate the ancestors on folder selection, not on every keystroke.
    // StartQuickProject checks the full path again before publishing.
    private void SetParent(string directory)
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

    private static bool UsableParent(string parent)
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
