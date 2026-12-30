using System.IO;
using System.Windows;
using System.Windows.Automation;
using System.Windows.Controls;
using System.Windows.Input;
using System.Windows.Media;
using System.Windows.Media.Media3D;
using Microsoft.Win32;

namespace SlySdk.Native;

internal partial class MobilityWindow : Window
{
    private readonly Func<string, string, string> T;
    private readonly string playtest;
    private readonly Dictionary<RadioButton, RadioButton[]> variants;
    private readonly Dictionary<RadioButton, RadioButton> last = [];
    private string parent;
    private bool usable;
    private string? suggested;
    private string? previewError;
    private RadioButton active = null!;
    internal string FileName { get; private set; } = "";
    internal ObjectSamples.Spec? Spec { get; private set; }
    internal byte[]? Imported { get; private set; }
    internal string? OpenSource => Spec == null || Geometry.IsChecked == true ? null :
        Actuator.IsChecked == true ? "src/object_control.cpp" :
        Route.IsChecked == true && Spec.Free ? "src/pilot.cpp" : GuestWorkspace.CppMain;

    internal MobilityWindow(Window owner, Func<string, string, string> text, string parentFolder,
        string playtestKey, string? projectName = null)
    {
        T = text;
        playtest = playtestKey;
        InitializeComponent();
        Owner = owner;
        Icon = owner.Icon;
        ShowActivated = owner.ShowActivated;
        FontFamily = owner.FontFamily;
        FontSize = Math.Clamp(owner.FontSize, 13, 16);
        Width = Math.Min(944, Math.Max(340, SystemParameters.WorkArea.Width - 24));
        Height = Math.Min(655, Math.Max(325, SystemParameters.WorkArea.Height - 24));
        MinWidth = Math.Min(395, Width);
        MinHeight = Math.Min(340, Height);
        Headline.Text = T("Voertuigen", "Vehicles");
        Title = Headline.Text + " · SlyForge Studio";
        NameCaption.Text = T("Projectnaam", "Project name");
        AutomationProperties.SetName(ProjectName, NameCaption.Text);
        FolderCaption.Text = T("Nieuwe projectmap", "New project folder");
        BrowseFolder.Content = T("Wijzigen…", "Change…");
        BrowseModel.Content = T("GLB kiezen…", "Choose GLB…");
        OpenCaption.Text = T("Eerst bewerken", "Edit first");
        Cancel.Content = T("Annuleren", "Cancel");
        Create.Content = T("Project maken", "Create project");
        variants = new()
        {
            [Road] = [Car, Truck], [Water] = [Ship],
            [Flight] = [Plane, Rotor], [ModelOnly] = [Blank, Import]
        };
        Label(Road, "Weg", "Road");
        Label(Water, "Water", "Water");
        Label(Flight, "Lucht", "Air");
        Label(ModelOnly, "Eigen model", "Model only");
        Label(Car, "Auto", "Car");
        Label(Truck, "Kipper", "Dump truck");
        Label(Ship, "Boot", "Boat");
        Label(Plane, "Vliegtuig", "Airplane");
        Label(Rotor, "Helikopter", "Helicopter");
        Label(Blank, "Leeg beginnen", "Start empty");
        Label(Import, "GLB importeren", "Import GLB");
        Label(Geometry, "3D-model", "3D model");
        Label(Controls, "Besturing", "Controls");
        Label(Actuator, "Beweging", "Moving part");
        Label(Route, "Route", "Route");
        Example.Content = T("Uitgewerkt voorbeeld gebruiken", "Use a finished example");
        Example.Checked += (_, _) => SelectVariant(last[active]);
        Example.Unchecked += (_, _) => SelectVariant(last[active]);
        foreach (var domain in variants.Keys)
            domain.Checked += (_, _) => SelectDomain(domain);
        foreach (RadioButton choice in Variants.Children)
            choice.Checked += (_, _) => SelectVariant(choice);
        foreach (var editor in new[] { Geometry, Controls, Actuator, Route })
            editor.Checked += (_, _) => RefreshEditor();
        Geometry.IsChecked = true;
        Page.SizeChanged += (_, _) => FitColumns();
        InitStage();
        parent = parentFolder;
        if (projectName != null) ProjectName.Text = projectName;
        SetParent(parent);
        ProjectName.TextChanged += (_, _) => Validate();
        BrowseFolder.Click += (_, _) =>
        {
            var chooser = new OpenFolderDialog { Title = T("Kies de bovenliggende map", "Choose a parent folder") };
            if (Directory.Exists(parent)) chooser.InitialDirectory = parent;
            if (chooser.ShowDialog(this) != true) return;
            SetParent(chooser.FolderName);
            SuggestName();
            Validate();
        };
        BrowseModel.Click += (_, _) =>
        {
            var chooser = new OpenFileDialog { Filter = "Binary glTF|*.glb", Title = (string)BrowseModel.Content };
            if (chooser.ShowDialog(this) == true) LoadModel(chooser.FileName);
        };
        Create.Click += (_, _) => { if (Validate()) DialogResult = true; };
        Road.IsChecked = true;

        void Label(RadioButton button, string nl, string en)
        {
            button.Content = T(nl, en);
            AutomationProperties.SetName(button, (string)button.Content);
        }
    }

    private void FitColumns()
    {
        var stacked = Page.ActualWidth < 680;
        Domains.Columns = Page.ActualWidth < 512 ? 2 : 4;
        Right.Width = stacked ? new GridLength(0) : new GridLength(1.1, GridUnitType.Star);
        Grid.SetColumn(Card, stacked ? 0 : 1);
        Grid.SetRow(Card, stacked ? 1 : 0);
        Card.Margin = stacked ? new Thickness(0, 15, 0, 0) : new Thickness(22, 0, 0, 0);
    }

    private void SelectDomain(RadioButton domain)
    {
        active = domain;
        var available = variants[domain];
        foreach (RadioButton choice in Variants.Children)
            choice.Visibility = available.Contains(choice) ? Visibility.Visible : Visibility.Collapsed;
        last.GetValueOrDefault(domain, available[0]).IsChecked = true;
    }

    private void SelectVariant(RadioButton choice)
    {
        last[active] = choice;
        Spec = choice.Tag is string kind ? ObjectSamples.All.Single(s => s.Kind == kind) : null;
        previewError = null;
        Opening.Visibility = Example.Visibility = Spec == null ? Visibility.Collapsed : Visibility.Visible;
        Route.Visibility = Spec?.Free == true ? Visibility.Visible : Visibility.Collapsed;
        if (Spec?.Free != true && Route.IsChecked == true) Controls.IsChecked = true;
        BrowseModel.Visibility = SourceFile.Visibility = choice == Import ? Visibility.Visible : Visibility.Collapsed;
        Variant.Text = Spec == null ? T("Modelbron", "Model source") : T("Startmodel", "Starting model");
        if (Spec is { } spec)
        {
            var example = Example.IsChecked == true;
            PreviewTitle.Text = example ? spec.Title : choice.Content + T(" · bouwbasis", " · base model");
            Description.Text = example ? T(spec.SummaryNl, spec.Summary) :
                spec.Road ? T("Ontwerp de carrosserie rond het chassis. Bewerk de besturing en de koppelpunten voor wielen en bestuurder.",
                    "Design the body around the chassis. Edit the controls and the wheel and driver mounts.") :
                T("Bewerk de vorm in 3D. Je kunt de besturing, bewegende onderdelen en automatische route in C++ aanpassen.",
                    "Edit the shape in 3D. Customize controls, moving parts and the automatic route in C++.");
            Scope.Text = spec.Road ? T("Testwereld · garage", "Test World · garage") :
                spec.Kind == "ship" ? T("Testwereld · vlak water", "Test World · flat water") :
                T("Testwereld · vliegproef", "Test World · flight test");
            Instructions.Text = PlayInstructions(spec);
            var doc = example ? SampleObjectModels.Create(spec.Kind, spec.Title) : MobilityRig.Design(spec.Kind, spec.Title);
            Display(doc.BuildGlb());
        }
        else
        {
            PreviewTitle.Text = choice == Blank ? T("Leeg model", "Empty model") : "Binary glTF";
            Description.Text = choice == Blank
                ? T("Ontwerp zelf de vorm in de modelbouwer. Je start zonder onderdelen.",
                    "Design the shape in Model Builder, starting with no parts.")
                : T("Kies een zelfstandige GLB. De scène krijgt een kopie. Je bronbestand blijft intact.",
                    "Choose a self-contained GLB. The scene uses a copy and keeps the original intact.");
            Scope.Text = T("Alleen een 3D-model", "3D model only");
            Instructions.Text = T("Dit project bevat geen besturing. Kies Weg, Water of Lucht voor een bestuurbaar C++-voorbeeld.",
                "This project has no controls. Select Road, Water or Air for a C++ example with controls.");
            Display(choice == Import ? Imported : null);
        }
        RefreshEditor();
        SuggestName();
        Validate();
    }

    private void RefreshEditor()
    {
        EditorPath.Text = OpenSource ?? T("Modelbouwer", "Model Builder");
        if (Spec != null)
            Actuator.Content = T(Spec.PartNl, Spec.Part);
        AutomationProperties.SetName(Actuator, (string)Actuator.Content);
    }

    private string PlayInstructions(ObjectSamples.Spec spec)
    {
        if (spec.Road)
            return T("Koppel Sly 3 (PAL of USA) en kies Testwereld. Open de garage met L3 + R3, plaats het voertuig en stap in. Kruis geeft gas. Vierkant remt en rijdt daarna achteruit.",
                "Connect Sly 3 (PAL or USA) and select Test World. Press L3 + R3 to open the garage, place the vehicle and get in. Cross accelerates. Square brakes, then reverses.");
        var start = T($"Koppel Sly 3 (PAL of USA) en open de testwereld met {playtest}. ",
                      $"Connect Sly 3 (PAL or USA) and open Test World with {playtest}. ");
        return start + T("Stuur met de linker stick. Kruis en Vierkant regelen de snelheid. ",
            "Steer with the left stick. Cross and Square control speed. ") + (spec.Kind == "ship" ? "" :
            T("R2 en L2 regelen de hoogte. ", "R2 and L2 change altitude. ")) +
            (spec.Kind == "rc-helicopter" ? T("Met L1 en R1 schuif je opzij. ", "L1 and R1 move sideways. ") : "") +
            T("Driehoek schakelt de route in of uit.", "Triangle toggles the route.");
    }

    internal void LoadModel(string file)
    {
        Imported = null;
        previewError = null;
        SourceFile.Text = Path.GetFileName(file);
        try
        {
            using var input = File.OpenRead(file);
            if (input.Length is <= 0 or > ProjectArchive.MaxEntrySize) throw new InvalidDataException();
            var data = new byte[(int)input.Length];
            input.ReadExactly(data);
            Display(data);
            Imported = data;
        }
        catch (Exception issue) when (issue is not OutOfMemoryException)
        {
            Display(null);
            previewError = T("Kies een leesbare, zelfstandige GLB met een zichtbaar model (max. 128 MiB).",
                "Choose a readable, self-contained GLB with a visible model (up to 128 MiB).");
        }
        Validate();
    }

    private void SetParent(string directory)
    {
        parent = directory;
        try { usable = QuickStartWindow.UsableParent(parent); }
        catch (Exception e) when (e is IOException or InvalidDataException or ArgumentException or UnauthorizedAccessException or NotSupportedException)
        {
            usable = false;
        }
    }

    private void SuggestName()
    {
        if (ProjectName.Text != (suggested ?? "")) return;
        var name = Spec == null ? T("Mijn model", "My model") : Example.IsChecked == true ? Spec.Title :
            Spec.Kind switch
            {
                "rc-car" => T("Mijn auto", "My car"),
                "dump-truck" => T("Mijn kipper", "My truck"),
                "ship" => T("Mijn boot", "My boat"),
                "biplane" => T("Mijn vliegtuig", "My plane"),
                _ => T("Mijn helikopter", "My helicopter")
            };
        suggested = name;
        if (usable)
            for (int i = 2; i < 1000 && Path.Exists(Path.Combine(parent, suggested)); ++i)
                suggested = $"{name} {i}";
        ProjectName.Text = suggested;
    }

    internal static void CheckDestination(string file)
    {
        ProjectDisk.CheckDestination(file);
        var directory = Directory.GetParent(file)!;
        if (directory.Parent == null || !QuickStartWindow.UsableParent(directory.Parent.FullName))
            throw new InvalidDataException("Choose a local project folder outside the game and editor.");
        if (Path.Exists(directory.FullName)) throw new IOException("Choose a new, unused folder.");
    }

    private bool Validate()
    {
        FileName = "";
        var name = ProjectName.Text.Trim();
        string? error = null;
        Destination.Text = parent;
        if (!usable)
            error = T("Kies een lokale map buiten het spel en de editor.", "Choose a local folder outside the game and editor.");
        else if (name.Length is 0 or > 48 || name.IndexOfAny(Path.GetInvalidFileNameChars()) >= 0)
            error = T("Gebruik een geldige projectnaam van 1 tot 48 tekens.", "Choose a valid project name of 1 to 48 characters.");
        else
        {
            try
            {
                ProjectArchive.ValidatePath(name);
                var folder = Path.Combine(parent, name);
                Destination.Text = folder;
                if (Path.Exists(folder))
                    error = T("Deze map bestaat al. Kies een andere naam of locatie.", "This folder already exists. Change the name or location.");
                else if (previewError != null) error = previewError;
                else if (Import.IsChecked == true && Imported == null)
                    error = T("Kies eerst een GLB.", "Select a GLB first.");
                else FileName = Path.Combine(folder, name + ".slyn");
            }
            catch (InvalidDataException)
            {
                error = T("Kies een geldige Windows-mapnaam.", "Choose a valid Windows folder name.");
            }
        }
        Feedback.Text = error ?? "";
        Feedback.Visibility = error == null ? Visibility.Collapsed : Visibility.Visible;
        return Create.IsEnabled = error == null;
    }
}
