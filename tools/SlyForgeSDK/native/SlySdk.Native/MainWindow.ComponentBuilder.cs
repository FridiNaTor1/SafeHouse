using Microsoft.Win32;
using System.IO;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Automation;
using System.Windows.Media;

namespace SlySdk.Native;

public partial class MainWindow
{
    private void OpenComponentBuilder(ComponentChoice initial = ComponentChoice.Speed)
    {
        if (guestCancellation != null)
        {
            Log(T("Wacht tot de build klaar is.", "Wait for the build to finish."), true);
            return;
        }

        int session = projectSession;
        var dialog = new ComponentBuilderWindow(this, settings.Language != "en",
            () => session == projectSession && guestCancellation == null && ConfirmClose());
        dialog.SelectPreset(initial);
        if (dialog.ShowDialog() != true || dialog.CreatedFile is not { } path) return;
        Open(path);
        Log(ShortcutTip("Je C++-project staat klaar. Bewerk de onderdelen in src, bouw met Ctrl+Shift+B en test met F5.",
            "Your C++ project is ready. Edit components in src, build with Ctrl+Shift+B and test with F5."));
    }
}

public partial class ComponentBuilderWindow : Window
{
    private readonly bool dutch;
    private readonly Func<bool> allowSwitch;
    private readonly (CheckBox Box, ComponentChoice Part)[] cards;
    private readonly Dictionary<ComponentChoice, Button> presets = [];
    private bool review;
    internal string? ParentFolder { get; set; }
    internal string? CreatedFile { get; private set; }

    internal static (ComponentChoice Parts, string Title, string Detail)[] Presets(Func<string, string, string> t) =>
    [
        (ComponentChoice.Message, t("Welkom", "Welcome"),
            t("Een eigen bericht bij de start", "Display a custom greeting on start")),
        (ComponentChoice.Speed | ComponentChoice.Distance | ComponentChoice.Camera, t("Race", "Race"),
            t("Snelheid, afstand en dynamische camera", "Speed, distance and a dynamic camera")),
        (ComponentChoice.Altitude | ComponentChoice.Speed, t("Vlucht", "Flight"),
            t("Hoogte en horizontale snelheid", "Altitude and horizontal speed")),
        (ComponentProject.Meters, t("Dashboard", "Dashboard"),
            t("Snelheid, afstand en hoogte", "Speed, distance and altitude")),
        (ComponentProject.All, t("Alles", "Full kit"),
            t("Drie meters, de camera en een bericht", "Three gauges, camera and greeting"))
    ];

    internal void SelectPreset(ComponentChoice parts)
    {
        foreach (var (box, part) in cards) box.IsChecked = (parts & part) != 0;
    }

    internal ComponentBuilderWindow(Window owner, bool dutch, Func<bool> allowSwitch)
    {
        this.dutch = dutch;
        this.allowSwitch = allowSwitch;
        InitializeComponent();
        Owner = owner;
        Width = Math.Min(880, Math.Max(340, SystemParameters.WorkArea.Width - 24));
        Height = Math.Min(758, Math.Max(305, SystemParameters.WorkArea.Height - 24));
        MinWidth = Math.Min(395, Width);
        MinHeight = Math.Min(350, Height);
        FontSize = Math.Clamp(owner.FontSize, 13, 16);
        Title = T("Projectbouwer", "Project Builder");
        Cancel.Content = T("_Annuleren", "C_ancel");
        Back.Content = T("_Terug", "_Back");
        Browse.Content = T("_Map kiezen…", "_Browse…");
        LensTitle.Text = T("Extra kijkhoek bij volle snelheid", "Extra field of view at full speed");
        MessageTitle.Text = T("Tekst in het spel", "In-game message");
        NameTitle.Text = T("Projectnaam", "Project name");
        AuthorTitle.Text = T("Auteur", "Author");
        FileTitle.Text = T("Nieuw projectbestand", "New project file");
        RightsTitle.Text = T("Gevraagde rechten", "Requested permissions");
        PreviewTitle.Text = T("Voorbeeld met testwaarden", "Preview with sample values");
        PresetTitle.Text = T("Begin met een combinatie of kies zelf", "Choose a preset or mix your own");
        foreach (var (parts, label, detail) in Presets(T))
        {
            var button = new Button { Content = label, ToolTip = detail, Margin = new Thickness(0, 0, 6, 6),
                MinHeight = 30, Padding = new Thickness(10, 4, 10, 4) };
            AutomationProperties.SetHelpText(button, detail);
            button.Click += (_, _) => SelectPreset(parts);
            presets.Add(parts, button);
            PresetList.Children.Add(button);
        }
        cards = [
            Card(Speed, ComponentChoice.Speed, T("Snelheidsmeter", "Speedometer"),
                T("Toon je horizontale snelheid in km/h.", "Show horizontal speed in km/h.")),
            Card(Distance, ComponentChoice.Distance, T("Afstandsteller", "Distance counter"),
                T("Tel afgelegde meters op tijdens deze sessie.", "Count ground distance in meters this session.")),
            Card(Altitude, ComponentChoice.Altitude, T("Hoogtemeter", "Altimeter"),
                T("Toon je hoogte ten opzichte van het nulpunt van de wereld.", "Show height relative to the world origin.")),
            Card(Camera, ComponentChoice.Camera, T("Dynamische camera", "Speed camera"),
                T("Verbreed je kijkhoek als je versnelt. Die keert terug bij stilstand.",
                    "Widen the view as you speed up. Stop to restore the normal view.")),
            Card(Greeting, ComponentChoice.Message, T("Welkomstbericht", "Welcome message"),
                T("Toon vier seconden lang een eigen tekst bij de start.", "Display your text for four seconds at startup."))
        ];
        Lens.ItemsSource = new[] { "+5°", "+10°", "+15°", "+20°" };
        Lens.SelectedIndex = 2;
        Message.Text = T("Klaar voor de start!", "Ready to go!");
        ProjectName.Text = T("Mijn eerste mod", "My first mod");
        Author.Text = Environment.UserName;
        foreach (var (box, _) in cards)
        {
            box.Checked += (_, _) => Refresh();
            box.Unchecked += (_, _) => Refresh();
        }
        foreach (var field in new[] { Message, ProjectName, Author }) field.TextChanged += (_, _) => Refresh();
        Lens.SelectionChanged += (_, _) => Refresh();
        Browse.Click += (_, _) => PickFolder();
        Back.Click += (_, _) => ChangePage(false);
        Next.Click += (_, _) =>
        {
            if (!review) ChangePage(true);
            else if ((ParentFolder != null || PickFolder()) && TryCreate()) DialogResult = true;
        };
        Layout.SizeChanged += (_, _) =>
        {
            bool wide = Layout.ActualWidth >= 630;
            Layout.ColumnDefinitions[1].Width = new GridLength(wide ? 1 : 0, GridUnitType.Star);
            Grid.SetRow(Summary, wide ? 0 : 1);
            Grid.SetColumn(Summary, wide ? 1 : 0);
            Summary.Margin = wide ? new Thickness(17, 0, 0, 0) : new Thickness(0, 12, 0, 0);
        };
        Loaded += (_, _) => Speed.Focus();
        ChangePage(false);

        static (CheckBox, ComponentChoice) Card(CheckBox box, ComponentChoice part, string label, string hint)
        {
            box.Content = label;
            box.Tag = hint;
            System.Windows.Automation.AutomationProperties.SetHelpText(box, hint);
            return (box, part);
        }
    }

    private string T(string nl, string en) => dutch ? nl : en;

    internal ComponentProject Selection => new(
        cards.Aggregate((ComponentChoice)0, (mask, item) => item.Box.IsChecked == true ? mask | item.Part : mask),
        Message.Text, (Lens.SelectedIndex + 1) * 5, dutch);

    private bool PickFolder()
    {
        var picker = new OpenFolderDialog { Title = T("Kies de bovenliggende projectmap", "Choose the parent folder") };
        if (ParentFolder != null) picker.InitialDirectory = ParentFolder;
        if (picker.ShowDialog(this) != true) return false;
        ParentFolder = picker.FolderName;
        Refresh();
        return true;
    }

    private void ChangePage(bool showReview)
    {
        review = showReview;
        Details.Visibility = Back.Visibility = review ? Visibility.Visible : Visibility.Collapsed;
        Choices.Visibility = PresetPanel.Visibility = review ? Visibility.Collapsed : Visibility.Visible;
        Step.Text = (review ? "2 / 2" : "1 / 2") + "    ·    C++    ·    PAL + USA";
        Heading.Text = review ? T("Controleer je nieuwe project", "Review your new project")
            : T("Kies je onderdelen", "Choose your components");
        Intro.Text = review
            ? T("SlyForge maakt een nieuwe submap. Je kunt alle bronbestanden zelf aanpassen.",
                "SlyForge creates a new subfolder. You can edit every source file.")
            : T("Combineer onderdelen in één nieuwe mod. De benodigde C++-code wordt automatisch gekoppeld.",
                "Combine components in a new mod. SlyForge connects the C++ code for you.");
        Refresh();
        if (review) { ProjectName.Focus(); ProjectName.SelectAll(); }
        else Speed.Focus();
        Body.ScrollToTop();
    }

    private void Refresh()
    {
        var selection = Selection;
        foreach (var (parts, button) in presets)
        {
            bool active = selection.Parts == parts;
            button.Background = (Brush)FindResource(active ? "PresetNavy" : "Raised");
            button.Foreground = (Brush)FindResource(active ? "Warning" : "Text");
            button.BorderBrush = (Brush)FindResource(active ? "Warning" : "Line");
            AutomationProperties.SetItemStatus(button, active ? T("Actief", "Active") : "");
        }
        bool camera = selection.Has(ComponentChoice.Camera);
        bool message = selection.Has(ComponentChoice.Message);
        LensSettings.Visibility = camera ? Visibility.Visible : Visibility.Collapsed;
        MessageSettings.Visibility = message ? Visibility.Visible : Visibility.Collapsed;
        Counter.Text = $"{Message.Text.Length} / 48";
        Next.Content = !review ? T("_Volgende", "_Next") : ParentFolder == null
            ? T("_Maken in…", "_Create in…") : T("_Project maken", "_Create project");
        var problem = selection.Problem();
        if (review)
        {
            string name = ProjectName.Text;
            problem ??= selection.DetailsProblem(name, Author.Text);
            Location.Text = problem == null ? Path.Combine(ParentFolder ?? "…", name, name + ".slyn") : "—";
            if (problem == null && ParentFolder != null && Path.Exists(Path.Combine(ParentFolder, name)))
                problem = T("Die map bestaat al. Kies een andere naam of hoofdmap.",
                    "That folder already exists. Choose a different name or parent folder.");
            var files = selection.Sources();
            FilesTitle.Text = T($"{files.Count} C++-bestanden", $"{files.Count} C++ files");
            Files.Text = "manifest.json\nsrc/main.cpp\n" + string.Join("\n", files.Keys.Where(k => k.EndsWith(".hpp"))
                .Select(k => $"src/{Path.GetFileNameWithoutExtension(k)}.cpp   ·   {k}"));
        }
        Feedback.Text = problem ?? "";
        Feedback.Visibility = problem == null ? Visibility.Collapsed : Visibility.Visible;
        Next.IsEnabled = problem == null;

        var lines = new List<string>();
        if (selection.Has(ComponentChoice.Speed)) lines.Add(T("Snelheid", "Speed") + "    18 km/h");
        if (selection.Has(ComponentChoice.Distance)) lines.Add(T("Afstand", "Distance") + "    126 m");
        if (selection.Has(ComponentChoice.Altitude)) lines.Add(T("Hoogte", "Height") + "    14 m");
        if (camera) lines.Add(T("Kijkhoek", "Field of view") + $"    +{selection.Lens}° max.");
        if (message) lines.Add("“" + (Message.Text.Length <= 48 ? Message.Text : T("Tekst te lang", "Message too long")) + "”");
        Preview.Text = lines.Count == 0 ? T("Nog geen selectie", "Nothing selected") : string.Join("\n", lines);
        Shared.Text = selection.Tracks
            ? T("Alle onderdelen delen één meting van de spelerpositie per frame.",
                "All components share one player position sample per frame.") : "";
        if (message)
            Shared.Text += (selection.Tracks ? "\n" : "") + T("Slechts één mod tegelijk kan de gedeelde berichtregel gebruiken.",
                "Only one mod at a time can use the shared message line.");
        Shared.Visibility = Shared.Text.Length == 0 ? Visibility.Collapsed : Visibility.Visible;
        Rights.Text = lines.Count == 0 ? "—" : string.Join("\n", selection.Permissions().Chunk(2).Select(pair => string.Join("  ·  ", pair)));
        RightsNote.Text = T("De basisrechten zijn verplicht voor dit type mod. Je verleent pas toegang bij het testen of inschakelen.",
            "This mod type requires both base permissions. You grant access when testing or enabling the mod.");
        if (camera) RightsNote.Text += "\n" + T("De camera leest en wijzigt de kijkhoek.", "The camera reads and changes the field of view.");
    }

    internal bool TryCreate()
    {
        Refresh();
        if (!review || !Next.IsEnabled || ParentFolder == null || !allowSwitch()) return false;
        try
        {
            CreatedFile = Selection.Create(ParentFolder, ProjectName.Text, Author.Text.Trim());
            return true;
        }
        catch (Exception issue) when (issue is IOException or UnauthorizedAccessException or InvalidDataException or ArgumentException)
        {
            Feedback.Text = T("Project niet gemaakt. Kies een vrije lokale map buiten het spel en de SDK.",
                "Project not created. Choose an unused local folder outside the game and SDK.") + " " + issue.Message;
            Feedback.Visibility = Visibility.Visible;
            return false;
        }
    }
}
