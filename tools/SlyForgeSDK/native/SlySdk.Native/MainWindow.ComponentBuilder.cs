using Microsoft.Win32;
using System.IO;
using System.Runtime.InteropServices;
using System.Windows;
using System.Windows.Automation;
using System.Windows.Controls;
using System.Windows.Interop;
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
            () => session == projectSession && guestCancellation == null && ConfirmClose(), ShortcutText);
        dialog.SelectPreset(initial);
        if (dialog.ShowDialog() != true || dialog.CreatedFile is not { } path) return;
        Open(path);
        Log(ShortcutTip("Je project staat klaar. Druk op F5 om je mod te bouwen en te testen. Je kunt de code in src aanpassen.",
            "Project ready. Press F5 to build and test your mod. Edit the code in src whenever you like."));
    }

    // WorkArea alone reports the primary monitor, even when Studio is on a smaller display.
    internal static Size ComponentWorkArea(Window owner)
    {
        var handle = new WindowInteropHelper(owner).Handle;
        var monitor = new MonitorInfo { Size = Marshal.SizeOf<MonitorInfo>() };
        if (handle == 0 || !GetMonitorInfo(MonitorFromWindow(handle, 2), ref monitor))
            return SystemParameters.WorkArea.Size;
        var dpi = VisualTreeHelper.GetDpi(owner);
        return new Size((monitor.WorkRight - monitor.WorkLeft) / dpi.DpiScaleX,
                        (monitor.WorkBottom - monitor.WorkTop) / dpi.DpiScaleY);
    }
}

public partial class ComponentBuilderWindow : Window
{
    private readonly bool dutch;
    private readonly Func<bool> allowSwitch;
    private readonly (CheckBox Box, ComponentChoice Part)[] cards;
    private readonly Dictionary<ComponentChoice, Button> presets = [];
    private bool review, applyingPreset, nameEdited;
    private string? parentFolder;
    internal string? ParentFolder
    {
        get => parentFolder;
        set { parentFolder = value; Refresh(); }
    }
    internal string? CreatedFile { get; private set; }

    internal static (ComponentChoice Parts, string Title, string Detail)[] Presets(Func<string, string, string> t) =>
    [
        (ComponentChoice.Speed, t("Snelheid", "Speed only"),
            t("Toon je snelheid in km/h.", "Show your speed in km/h.")),
        (ComponentChoice.Message, t("Startbericht", "Greeting"),
            t("Toon je eigen tekst bij de start.", "Display your own message at startup.")),
        (ComponentChoice.Speed | ComponentChoice.Distance | ComponentChoice.Camera, t("Rennen + camera", "Run + camera"),
            t("Meet snelheid en afstand. De camera kijkt breder als je versnelt.",
                "Track speed and distance. Your view widens as you speed up.")),
        (ComponentChoice.Altitude | ComponentChoice.Speed, t("Snelheid + hoogte", "Speed + height"),
            t("Bekijk je snelheid en hoogte tijdens een sprong.", "See your speed and height as you jump.")),
        (ComponentProject.Meters, t("Drie meters", "All gauges"),
            t("Meet snelheid, afstand en hoogte.", "Track speed, distance and height.")),
        (ComponentProject.All, t("Alles", "Everything"),
            t("Combineer alle meters, de camera en een startbericht.", "Combine all gauges, the camera and a greeting."))
    ];

    internal void SelectPreset(ComponentChoice parts)
    {
        applyingPreset = true;
        try { foreach (var (box, part) in cards) box.IsChecked = (parts & part) != 0; }
        finally { applyingPreset = false; }
        Refresh();
    }

    internal ComponentBuilderWindow(Window owner, bool dutch, Func<bool> allowSwitch, Func<string, string>? shortcuts = null)
    {
        this.dutch = dutch;
        this.allowSwitch = allowSwitch;
        InitializeComponent();
        Owner = owner;
        var area = MainWindow.ComponentWorkArea(owner);
        Width = Math.Min(880, Math.Max(320, area.Width - 28));
        Height = Math.Min(712, Math.Max(300, area.Height - 28));
        MinWidth = Math.Min(360, Width);
        MinHeight = Math.Min(335, Height);
        FontSize = Math.Clamp(owner.FontSize, 13, 16);
        Title = T("HUD en camera", "HUD and camera");
        Cancel.Content = T("_Annuleren", "C_ancel");
        Back.Content = T("_Terug", "_Back");
        Browse.Content = T("Andere _map…", "Change _folder…");
        LensTitle.Text = T("Maximale verbreding", "Maximum extra view");
        MessageTitle.Text = T("Je startbericht", "Your greeting");
        NameTitle.Text = T("Projectnaam", "Project name");
        AuthorTitle.Text = T("Naam of alias", "Name or alias");
        AuthorHint.Text = T("Deze naam staat als auteur in je mod.", "This name appears as the author of your mod.");
        RightsTitle.Text = T("Toegang bij het testen", "Access when testing");
        TechnicalTitle.Text = T("Rechten en bestanden", "Permissions and files");
        PreviewTitle.Text = T("Schermvoorbeeld", "On-screen preview");
        Still.Content = T("Stilstaan", "Standing still");
        Running.Content = T("Rennen", "Running");
        WelcomeTitle.Text = T("Bij de start · 4 seconden", "At startup · 4 seconds");
        PresetTitle.Text = T("Voorbeelden", "Examples");
        OutcomeTitle.Text = T("Wat krijg je?", "What will I get?");
        OutcomeHint.Text = T("Een bewerkbaar C++-project voor PAL en USA. Je kiest hierna de naam en de map. Je spel blijft ongewijzigd.",
            "An editable C++ project for PAL and USA. Next, choose a name and a folder. Your game stays unchanged.");
        NextTitle.Text = T("Zo test je je mod", "How to test your mod");
        var steps = T("Het project opent in SlyForge. Druk op F5 om je mod te bouwen en te testen. Kies je gamebestanden als daarom wordt gevraagd.",
            "Your project opens in SlyForge. Press F5 to build and test your mod. Choose your game files if prompted.");
        NextSteps.Text = shortcuts?.Invoke(steps) ?? steps;
        foreach (var (parts, label, detail) in Presets(T))
        {
            var button = new Button { Content = label, ToolTip = detail, Margin = new Thickness(0, 0, 6, 6),
                MinHeight = 32, Padding = new Thickness(10, 4, 10, 4) };
            AutomationProperties.SetHelpText(button, detail);
            button.Click += (_, _) => SelectPreset(parts);
            presets.Add(parts, button);
            PresetList.Children.Add(button);
        }
        cards = [
            Card(Speed, ComponentChoice.Speed, T("Snelheidsmeter", "Speedometer"),
                T("Zie hoe snel je over de grond beweegt in km/h.", "Show your speed along the ground in km/h.")),
            Card(Distance, ComponentChoice.Distance, T("Afstandsteller", "Distance counter"),
                T("Tel de meters die je deze sessie aflegt.", "Count the metres you travel this session.")),
            Card(Altitude, ComponentChoice.Altitude, T("Hoogtemeter", "Height gauge"),
                T("Meet je hoogte vanaf het nulpunt van de wereld.", "Measure your height from the world’s zero point.")),
            Card(Camera, ComponentChoice.Camera, T("Breder beeld bij snelheid", "Wider view at speed"),
                T("Zie meer als je versnelt. Bij stilstand keert het normale beeld terug.",
                    "See more as you speed up. Stop to restore the normal view.")),
            Card(Greeting, ComponentChoice.Message, T("Eigen startbericht", "Custom greeting"),
                T("Toon vier seconden lang je eigen tekst.", "Show your message for four seconds at startup."))
        ];
        Lens.ItemsSource = new[] { "+5°", "+10°", "+15°", "+20°" };
        Lens.SelectedIndex = 2;
        Message.Text = T("Klaar voor de start!", "Ready to go!");
        Author.Text = Environment.UserName;
        foreach (var (box, _) in cards)
        {
            box.Checked += (_, _) => Refresh();
            box.Unchecked += (_, _) => Refresh();
        }
        Message.TextChanged += (_, _) => Refresh();
        ProjectName.TextChanged += (_, _) =>
        {
            if (!review) return;
            nameEdited = true;
            Refresh();
        };
        Author.TextChanged += (_, _) => Refresh();
        Lens.SelectionChanged += (_, _) => Refresh();
        Running.Checked += (_, _) => RefreshPreview(Selection);
        Still.Checked += (_, _) => RefreshPreview(Selection);
        Browse.Click += (_, _) => PickFolder();
        Back.Click += (_, _) => ChangePage(false);
        Next.Click += (_, _) =>
        {
            if (!Next.IsEnabled) return;
            if (!review) ChangePage(true);
            else if (ParentFolder == null) PickFolder();
            else if (TryCreate()) DialogResult = true;
        };
        Layout.SizeChanged += (_, _) =>
        {
            bool wide = Layout.ActualWidth >= 668;
            Layout.ColumnDefinitions[1].Width = new GridLength(wide ? 1 : 0, GridUnitType.Star);
            Grid.SetRow(Summary, wide ? 0 : 1);
            Grid.SetColumn(Summary, wide ? 1 : 0);
            Summary.Margin = wide ? new Thickness(17, 0, 0, 0) : new Thickness(0, 12, 0, 0);
        };
        Loaded += (_, _) => FocusSelection();
        ChangePage(false);

        static (CheckBox, ComponentChoice) Card(CheckBox box, ComponentChoice part, string label, string hint)
        {
            box.Content = label;
            box.Tag = hint;
            AutomationProperties.SetName(box, label);
            AutomationProperties.SetHelpText(box, hint);
            return (box, part);
        }
    }

    private string T(string nl, string en) => dutch ? nl : en;
    private static Visibility ShowIf(bool value) => value ? Visibility.Visible : Visibility.Collapsed;

    internal ComponentProject Selection => new(
        cards.Aggregate((ComponentChoice)0, (mask, item) => item.Box.IsChecked == true ? mask | item.Part : mask),
        Message.Text, (Lens.SelectedIndex + 1) * 5, dutch);

    private void PickFolder()
    {
        var picker = new OpenFolderDialog { Title = T("Waar mag SlyForge de projectmap maken?", "Where should SlyForge create your project folder?") };
        if (Directory.Exists(ParentFolder)) picker.InitialDirectory = ParentFolder;
        if (picker.ShowDialog(this) != true) return;
        ParentFolder = picker.FolderName;
        Location.BringIntoView();
        if (Next.IsEnabled) Next.Focus();
        else { ProjectName.Focus(); ProjectName.SelectAll(); }
    }

    private void FocusSelection()
    {
        var first = cards.FirstOrDefault(c => c.Box.IsChecked == true).Box ?? Speed;
        first.Focus();
        Body.ScrollToTop();
    }

    private void ChangePage(bool showReview)
    {
        review = showReview;
        Details.Visibility = Back.Visibility = Access.Visibility = ShowIf(review);
        Choices.Visibility = PresetPanel.Visibility = Outcome.Visibility = ShowIf(!review);
        PageIcon.Data = (Geometry)FindResource(review ? "FolderIcon" : "ViewportIcon");
        Step.Text = review ? T("Stap 2 van 2", "Step 2 of 2") : T("Stap 1 van 2", "Step 1 of 2");
        Heading.Text = review ? T("Geef je project een naam", "Name your project")
            : T("Wat wil je in het spel zien?", "What would you like to see in the game?");
        Intro.Text = review
            ? T("Kies een map en controleer het pad. SlyForge maakt daarin een nieuwe projectmap.",
                "Choose a folder and check the path. SlyForge will create a new project folder inside it.")
            : T("Kies een voorbeeld of vink zelf opties aan. SlyForge schrijft de code voor je mod.",
                "Pick an example or tick the options you want. SlyForge writes the code for your mod.");
        Refresh();
        if (!IsLoaded) return;
        if (review) { ProjectName.Focus(); ProjectName.SelectAll(); Body.ScrollToTop(); }
        else FocusSelection();
    }

    private void Refresh()
    {
        if (applyingPreset) return;
        var selection = Selection;
        var problem = selection.Problem();
        if (!review)
        {
            foreach (var (parts, button) in presets)
            {
                bool active = selection.Parts == parts;
                button.Background = (Brush)FindResource(active ? "Selected" : "Raised");
                button.BorderBrush = (Brush)FindResource(active ? "Accent" : "Line");
                button.FontWeight = active ? FontWeights.SemiBold : FontWeights.Normal;
                AutomationProperties.SetItemStatus(button, active ? T("Gekozen", "Selected") : "");
            }
            LensSettings.Visibility = ShowIf(selection.Has(ComponentChoice.Camera));
            MessageSettings.Visibility = ShowIf(selection.Has(ComponentChoice.Message));
            Counter.Text = $"{Message.Text.Length} / 48";
            if (!nameEdited)
                ProjectName.Text = selection.Parts switch
                {
                    ComponentChoice.Message => T("Mijn startbericht", "My greeting"),
                    ComponentChoice.Camera => T("Mijn camera", "My camera"),
                    ComponentChoice.Speed => T("Mijn snelheidsmeter", "My speedometer"),
                    _ => T("Mijn HUD en camera", "My HUD and camera")
                };
            Next.Content = T("_Naam en map kiezen", "_Choose name and folder");
        }
        else
        {
            string name = ProjectName.Text;
            var detailsProblem = selection.DetailsProblem(name, Author.Text);
            problem ??= detailsProblem;
            bool folderChosen = ParentFolder != null;
            Browse.Visibility = ShowIf(folderChosen);
            Next.Content = folderChosen ? T("_Project maken", "_Create project") : T("_Map kiezen…", "_Choose folder…");
            FileTitle.Text = folderChosen ? T("Nieuw projectbestand", "New project file") : T("Nieuwe map en bestand", "New folder and file");
            Location.Text = detailsProblem == null ? Path.Combine(ParentFolder ?? "", name, name + ".slyn") : "—";
            if (problem == null && ParentFolder is { } parent)
            {
                if (!Path.IsPathFullyQualified(parent) || !Directory.Exists(parent))
                    problem = T("Deze map is niet beschikbaar. Kies een andere map.", "This folder is unavailable. Choose a different folder.");
                else if (Path.Exists(Path.Combine(parent, name)))
                    problem = T("Die naam is hier al in gebruik. Kies een andere projectnaam of map.",
                        "This name is already in use here. Choose a different project name or folder.");
            }
        }
        Feedback.Text = problem ?? "";
        Feedback.Visibility = ShowIf(problem != null);
        Next.IsEnabled = problem == null;
        AutomationProperties.SetHelpText(Next, problem ?? "");
        RefreshPreview(selection);
        RefreshAccess(selection);
    }

    private sealed record Gauge(string Label, string Value);

    private void RefreshPreview(ComponentProject selection)
    {
        bool running = Running.IsChecked == true;
        bool message = selection.Has(ComponentChoice.Message);
        bool camera = selection.Has(ComponentChoice.Camera);
        var gauges = new List<Gauge>();
        if (selection.Has(ComponentChoice.Speed)) gauges.Add(new(selection.MeterLabel(ComponentChoice.Speed), running ? "20" : "0"));
        if (selection.Has(ComponentChoice.Distance)) gauges.Add(new(selection.MeterLabel(ComponentChoice.Distance), running ? "12" : "0"));
        if (selection.Has(ComponentChoice.Altitude)) gauges.Add(new(selection.MeterLabel(ComponentChoice.Altitude), "14"));
        Meters.ItemsSource = gauges;
        Meters.Visibility = ShowIf(gauges.Count > 0);
        WelcomePreview.Visibility = ShowIf(message);
        SampleMessage.Text = message && selection.Problem() == null ? selection.Message : "—";
        LensPreview.Visibility = ShowIf(camera);
        SampleLens.Text = !running ? T("Normale kijkhoek", "Normal field of view") :
            T($"Kijkhoek tot +{selection.Lens}°", $"Field of view up to +{selection.Lens}°");
        bool movement = selection.Has(ComponentChoice.Speed | ComponentChoice.Distance | ComponentChoice.Camera);
        Scenarios.Visibility = ShowIf(movement);
        PreviewHint.Text = movement
            ? T("Wissel tussen twee situaties met voorbeeldwaarden.", "Switch between two examples with sample values.")
            : selection.Has(ComponentChoice.Altitude)
                ? T("Voorbeeld op 14 meter hoogte.", "Example at a height of 14 metres.")
                : message ? T("Zo verschijnt je bericht bij de start.", "Your greeting appears when the mod starts.")
                : T("Vink een optie aan om het resultaat te zien.", "Tick an option to preview the result.");
        var description = gauges.Select(g => g.Label + " " + g.Value).ToList();
        if (camera) description.Add(SampleLens.Text);
        if (message) description.Add(SampleMessage.Text);
        AutomationProperties.SetName(Preview, string.Join(", ", description));
    }

    private void RefreshAccess(ComponentProject selection)
    {
        Rights.Text = string.Join("\n", selection.Permissions());
        if (!review || selection.Problem() != null) return;
        var notes = new List<string>
        {
            T("Je geeft pas toestemming bij het testen of inschakelen.",
              "You approve access when you test or enable the mod.")
        };
        if (selection.Tracks)
            notes.Add(T("De mod leest de positie van je personage.", "The mod reads your character’s position."));
        if (selection.Has(ComponentProject.Meters))
            notes.Add(T("Hij tekent de meters op je scherm.", "It draws the gauges on screen."));
        if (selection.Has(ComponentChoice.Camera))
            notes.Add(T("Hij leest en wijzigt de kijkhoek.", "It reads and adjusts your field of view."));
        if (selection.Has(ComponentChoice.Message))
            notes.Add(T("Eén mod tegelijk kan de berichtregel gebruiken.", "Only one mod at a time can use the message line."));
        else
            notes.Add(T("Toegang tot de berichtregel hoort standaard bij dit type mod.", "Message access is required for all mods of this type."));
        RightsNote.Text = string.Join(" ", notes);
        var files = selection.Sources();
        FilesTitle.Text = T($"Project met {files.Count} C++-bestanden", $"Project with {files.Count} C++ files");
        Files.Text = GuestWorkspace.Manifest + "\n" + string.Join("\n", files.Keys.OrderBy(k => k == GuestWorkspace.CppMain ? 0 : 1));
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
            Feedback.Text = T("Project niet gemaakt. Kies een schrijfbare map buiten het spel en de SDK.",
                "Could not create the project. Choose a writable folder outside the game and SDK.") + " " + issue.Message;
            Feedback.Visibility = Visibility.Visible;
            return false;
        }
    }
}
