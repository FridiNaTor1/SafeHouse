using System.IO;
using System.Windows;
using System.Windows.Automation;
using System.Windows.Controls;
using System.Windows.Input;
using System.Windows.Media.Media3D;
using Microsoft.Win32;

namespace SlySdk.Native;

internal partial class LogicVehicleWindow : Window
{
    private readonly bool nl;
    private readonly Action<string> checkWrite;
    private readonly string author;
    private readonly (string Name, byte[] Glb)? selection;
    private (string Name, byte[] Glb)? imported;
    private string? importError, modelError;
    private string folder;
    private readonly List<Slider> controls = [];
    private readonly Dictionary<int, double[]> previousTuning = [];
    private int previousChassis;
    private readonly string roadHint, roadSteps;
    private ModelBuilderDocument? custom;
    private LogicVehicle.Assembly? design;
    private bool Truck => Chassis.SelectedIndex == 1;
    private bool Flight => Chassis.SelectedIndex == 2;
    private ModValueForm.Layout Tuning => Flight ? LogicVehicle.Flight : LogicVehicle.Tuning;
    private int turns;
    private double angle = -.83, dragAngle, dragX;
    private bool changing;
    private string T(string dutch, string english) => nl ? dutch : english;
    internal string? CreatedFile { get; private set; }

    internal LogicVehicleWindow(Window owner, bool dutch, string parent, string creator,
        (string Name, byte[] Glb)? selected, string playKey, Action<string> guard)
    {
        nl = dutch;
        checkWrite = guard;
        selection = selected;
        folder = parent;
        author = creator;
        InitializeComponent();
        Owner = owner;
        Icon = owner.Icon;
        FontFamily = owner.FontFamily;
        FontSize = Math.Clamp(owner.FontSize, 13, 16);
        ShowActivated = owner.ShowActivated;
        var area = MainWindow.ComponentWorkArea(owner);
        Width = Math.Min(996, area.Width * .96);
        Height = Math.Min(795, area.Height * .94);
        MinWidth = Math.Min(396, Width);
        MinHeight = Math.Min(340, Height);
        Page.SizeChanged += (_, _) =>
        {
            var stack = Page.ActualWidth < 745;
            Right.Width = new GridLength(stack ? 0 : 1, GridUnitType.Star);
            Grid.SetRow(ControlsPanel, stack ? 1 : 0);
            Grid.SetColumn(ControlsPanel, stack ? 0 : 1);
            ControlsPanel.Margin = stack ? new Thickness(0, 12, 0, 0) : new Thickness(12, 0, 0, 0);
        };

        TitleText.Text = T("Eigen voertuig maken", "Build your vehicle");
        Title = TitleText.Text + " · Logic Studio";
        SourceTitle.Text = T("Model", "Model");
        SourceModel.Items.Add(T("SDK-basis", "SDK starter"));
        if (selection is { } item) SourceModel.Items.Add(T("Selectie", "Selected") + " · " + item.Name);
        ImportModel.Content = T("GLB kiezen…", "Choose GLB…");
        RigTitle.Text = T("Onderstel", "Chassis");
        Chassis.Items.Add(T("Auto · achtervleugel", "Car · rear wing"));
        Chassis.Items.Add(T("Kipper · kantelbak", "Truck · tipping bed"));
        Chassis.Items.Add(T("Jetpack · draagbare turbine", "Jetpack · wearable turbine"));
        Chassis.SelectedIndex = 0;
        TuningTitle.Text = T("Rijgedrag", "Handling");
        DriveHint.Text = T("Kies 0 voor normaal uitstappen bij elke snelheid. Alleen harde botsingen geven autoschade. Boven 6 km/u duw je bewakers opzij.",
            "Choose 0 for normal exits at any speed. Only hard impacts damage your car. Above 6 km/h, you push guards aside.");
        Defaults.Content = T("Herstellen", "Reset");
        Defaults.Click += (_, _) => ResetControls();
        NameCaption.Text = T("Nieuw project", "New project");
        Browse.Content = T("Map kiezen…", "Choose folder…");
        NextStep.Text = T($"De kopie opent in Studio. Koppel PAL of USA, druk op {playKey} en beoordeel de rechten. Open de garage met L3 + R3 en stap in met Driehoek.",
            $"The copy opens in Studio. Connect PAL or USA, press {playKey} and review permissions. Open the garage with L3 + R3 and press Triangle to enter.");
        Cancel.Content = T("Annuleren", "Cancel");
        Create.Content = T("Kopie maken en openen", "Create and open copy");
        Turn.Content = T("Draai 90°", "Rotate 90°");
        Turn.ToolTip = T("Draai je model op het onderstel.", "Rotate your model on the chassis.");
        AutomationProperties.SetName(Fit, T("Plaatsing eigen model", "Custom model placement"));
        Turn.Click += (_, _) => { turns = (turns + 1) % 4; RefreshPreview(); };
        ImportModel.Click += (_, _) =>
        {
            var picker = new OpenFileDialog { Filter = "Binary glTF|*.glb", CheckFileExists = true };
            if (picker.ShowDialog(this) == true) LoadModel(picker.FileName);
        };
        Browse.Click += (_, _) =>
        {
            var picker = new OpenFolderDialog { Title = T("Kies een bovenliggende map", "Select a parent folder") };
            if (Directory.Exists(folder)) picker.InitialDirectory = folder;
            if (picker.ShowDialog(this) == true) SetFolder(picker.FolderName);
        };
        Create.Click += (_, _) => CreateCopy();
        ProjectName.TextChanged += (_, _) => CheckPath();
        roadHint = DriveHint.Text;
        roadSteps = NextStep.Text;
        UpdateChassis();
        Chassis.SelectionChanged += (_, _) =>
        {
            previousTuning[previousChassis] = controls.Select(slider => slider.Value).ToArray();
            previousChassis = Chassis.SelectedIndex;
            UpdateChassis();
        };
        Fit.SelectionChanged += (_, _) => { if (!changing) RefreshPreview(); };
        SourceModel.SelectionChanged += (_, _) => { if (!changing) ReadSource(); };
        InitCamera();
        ProjectName.Text = SuggestName();
        SourceModel.SelectedIndex = selection == null ? 0 : 1;
    }

    internal void Configure(LogicVehicleRequest request)
    {
        if (selection == null || SourceModel.SelectedIndex != 1 || custom == null)
            throw new InvalidDataException(T("Het gekozen model ontbreekt.", "The selected model is missing."));
        Chassis.SelectedIndex = request.Chassis switch { "jetpack" => 2, "truck" => 1, "car" => 0,
            _ => throw new InvalidDataException("Unknown chassis.") };
        Fit.SelectedIndex = Flight ? 0 : request.Body ? 1 : 0;
        turns = request.Turns;
        for (int i=0; i<Tuning.Fields.Length; i++)
            if (request.Values.TryGetValue(Tuning.Fields[i].Path, out var value)) controls[i].Value = (double)value;
        RefreshPreview();
        if (design == null || GuestWorkspace.Hash(design.Glb) != request.ModelHash)
            throw new InvalidDataException(modelError ?? T("Het model is veranderd.", "The model changed."));
    }

    private string SuggestName()
    {
        var stem = T("Mijn voertuig", "My vehicle");
        var name = stem;
        for (int i = 2; i < 1000 && Path.Exists(Path.Combine(folder, name)); i++) name = stem + " " + i;
        return name;
    }

    private void AddSlider(ModValueForm.Field field)
    {
        var line = new Grid { Margin = new Thickness(0, 5, 0, 5) };
        line.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(1.15, GridUnitType.Star) });
        line.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(1, GridUnitType.Star) });
        line.ColumnDefinitions.Add(new ColumnDefinition { Width = GridLength.Auto });
        var caption = new TextBlock { Text = T(field.LabelNl!, field.Label), TextWrapping = TextWrapping.Wrap,
            Margin = new Thickness(0, 0, 6, 0), VerticalAlignment = VerticalAlignment.Center };
        var slider = new Slider
        {
            Minimum = (double)field.Min!.Value, Maximum = (double)field.Max!.Value,
            IsSnapToTickEnabled = true, TickFrequency = (double)field.Step!.Value, SmallChange = (double)field.Step.Value,
            VerticalAlignment = VerticalAlignment.Center, IsMoveToPointEnabled = true
        };
        AutomationProperties.SetName(slider, caption.Text);
        AutomationProperties.SetAutomationId(slider, field.Path.Split('/')[^1]);
        var readout = new TextBlock { MinWidth = 45, TextAlignment = TextAlignment.Right, VerticalAlignment = VerticalAlignment.Center };
        slider.ValueChanged += (_, _) => readout.Text = slider.Value.ToString("0.#");
        readout.Text = slider.Value.ToString("0.#");
        Grid.SetColumn(slider, 1);
        Grid.SetColumn(readout, 2);
        line.Children.Add(caption);
        line.Children.Add(slider);
        line.Children.Add(readout);
        controls.Add(slider);
        TuningPanel.Children.Add(line);
    }

    private void ResetControls()
    {
        double[] defaults = Flight ? [80,30,26,1200,650] : Truck ? [27, 12, 20, 6, 18, 22] : [40, 18, 20, 12, 28, 22];
        for (int i = 0; i < controls.Count; ++i) controls[i].Value = defaults[i];
    }

    private void UpdateChassis()
    {
        var placement = Math.Max(0, Fit.SelectedIndex);
        changing = true;
        Fit.Items.Clear();
        if (Flight) Fit.Items.Add(T("Als behuizing", "Replace housing"));
        else
        {
            Fit.Items.Add(Truck ? T("Op het dak", "On the roof") : T("Op de motorkap", "On the bonnet"));
            Fit.Items.Add(Truck ? T("Als cabine", "Replace cab") : T("Als carrosserie", "Replace body"));
        }
        Fit.SelectedIndex = Flight ? 0 : placement;
        changing = false;
        controls.Clear();
        TuningPanel.Children.Clear();
        foreach (var field in Tuning.Fields) AddSlider(field);
        TuningTitle.Text = Flight ? T("Vlucht","Flight") : T("Rijgedrag","Handling");
        DriveHint.Text = Flight ? T("Stel de stijgkracht en brandstof in. De bevestiging en rotor blijven gekoppeld.",
            "Tune lift and fuel. The mount and rotor stay linked.") : roadHint;
        NextStep.Text = Flight ? T("Open de kopie in Studio en test de jetpack als gadget in PAL of USA. Controleer eerst de rechten.",
            "Open the copy in Studio and test the jetpack as a gadget in PAL or USA. Review its permissions first.") : roadSteps;
        if (previousTuning.TryGetValue(Chassis.SelectedIndex, out var saved))
            for (int i = 0; i < controls.Count; ++i) controls[i].Value = saved[i];
        else ResetControls();
        if (SourceModel.SelectedIndex >= 0) RefreshPreview();
    }

    internal void LoadModel(string file)
    {
        imported = null;
        importError = null;
        try
        {
            using var input = File.OpenRead(file);
            if (input.Length is < 32 or > LogicVehicle.Limit)
                throw new InvalidDataException(T("Gebruik een zelfstandig GLB-bestand tot 1 MiB.", "Use a self-contained GLB up to 1 MiB."));
            var bytes = new byte[(int)input.Length];
            input.ReadExactly(bytes);
            imported = (Path.GetFileName(file), bytes);
        }
        catch (Exception issue) when (issue is not OutOfMemoryException) { importError = issue.Message; }
        changing = true;
        int index = selection == null ? 1 : 2;
        if (SourceModel.Items.Count > index) SourceModel.Items.RemoveAt(index);
        SourceModel.Items.Add("GLB · " + Path.GetFileName(file));
        SourceModel.SelectedIndex = index;
        changing = false;
        ReadSource();
    }

    private void ReadSource()
    {
        turns = 0;
        var useSelection = SourceModel.SelectedIndex == 1 && selection != null;
        var model = SourceModel.SelectedIndex == 0 ? null : useSelection ? selection : imported;
        SourceModel.ToolTip = SourceModel.SelectedItem;
        custom = null;
        SourceInfo.Text = model == null ? T("Kies je eigen GLB of pas de SDK-basis straks aan in de modelbouwer.",
            "Choose a GLB or edit the SDK starter in Model Builder.") :
            T("Je kopie neemt de vorm, basiskleur en ingesloten basistextuur over. Je logica en bronbestand blijven apart.",
              "The copy uses the shape, base colour and embedded base texture. Your graph and source file stay separate.");
        if (SourceModel.SelectedIndex > 0 && model == null) { FailModel(importError!); return; }
        try
        {
            if (model is { } source) custom = LogicVehicle.ReadModel(source.Glb, nl);
        }
        catch (Exception error) when (error is not OutOfMemoryException)
        {
            FailModel(T("Kies een statisch GLB-model met de basiskleur op één UV-laag.",
                "Choose a static GLB with the base colour on a single UV set.") + " " + error.Message);
            return;
        }
        RefreshPreview();
    }

    private void RefreshPreview()
    {
        if (SourceModel.SelectedIndex > 0 && custom == null) return;
        bool body = Fit.SelectedIndex == 1;
        modelError = null;
        try
        {
            design = LogicVehicle.Assemble(Truck, custom, body, turns, nl, Flight);
            Vehicle.Content = MainWindow.MobilityPreview(design.Glb);
            PreviewHint.Text = T("Sleep om te draaien", "Drag to orbit") + "  ·  " + (design.Glb.Length + 1023) / 1024 + " KiB";
            Placement.Visibility = custom == null ? Visibility.Collapsed : Visibility.Visible;
            FitHint.Text = Flight ? T("Draagbaar op de rug. Controleer de vrije ruimte rond de turbine.",
                "Worn on the back. Check clearance around the turbine.") :
                custom == null ? T("De wielen, stoel en bewegende onderdelen zijn gekoppeld.",
                "The wheels, seat and moving parts are linked.") :
                body ? T("Gebruik een model zonder wielen. Controleer de ruimte rond de stoel in de modelbouwer.",
                    "Use a model without wheels. Check seat clearance in Model Builder.") :
                Truck ? T("Kies ‘Als cabine’ om de cabine te vervangen. De laadbak blijft kantelbaar.",
                    "Choose ‘Replace cab’ to swap the cab. The bed stays hinged.") :
                T("Kies ‘Als carrosserie’ om de auto rond je model te bouwen. Wielen en stuur blijven gekoppeld.",
                    "Choose ‘Replace body’ to build around your model. The wheels and steering stay connected.");
            Aim();
            CheckPath();
        }
        catch (Exception error) when (error is not OutOfMemoryException) { FailModel(error.Message); }
    }

    private void FailModel(string reason)
    {
        modelError = reason;
        design = null;
        Vehicle.Content = null;
        Placement.Visibility = custom == null ? Visibility.Collapsed : Visibility.Visible;
        PreviewHint.Text = T("Geen bruikbaar model", "No usable model");
        FitHint.Text = "";
        CheckPath();
    }

    private void InitCamera()
    {
        AutomationProperties.SetName(Stage, T("Voorbeeld draaien met links en rechts", "Orbit preview with the left and right arrows"));
        Preview.SizeChanged += (_, _) => Aim();
        Stage.MouseLeftButtonDown += (_, e) =>
        {
            Stage.Focus();
            dragX = e.GetPosition(Stage).X;
            dragAngle = angle;
            Stage.CaptureMouse();
        };
        Stage.MouseLeftButtonUp += (_, _) => Stage.ReleaseMouseCapture();
        Stage.MouseMove += (_, e) =>
        {
            if (!Stage.IsMouseCaptured) return;
            angle = dragAngle - .012 * (e.GetPosition(Stage).X - dragX);
            Aim();
        };
        Stage.KeyDown += (_, e) =>
        {
            if (e.Key is not (Key.Left or Key.Right)) return;
            angle += e.Key == Key.Left ? .2 : -.2;
            Aim();
            e.Handled = true;
        };
    }

    private void Aim()
    {
        if (Vehicle.Content == null || Preview.ActualWidth < 1 || Preview.ActualHeight < 1) return;
        var bounds = Vehicle.Content.Bounds;
        var size = (Vector3D)bounds.Size;
        var eye = new Vector3D(Math.Sin(angle), .43, Math.Cos(angle));
        eye.Normalize();
        var wide = Math.Sqrt(size.X * size.X + size.Z * size.Z);
        var high = size.Y + wide * eye.Y;
        var width = Math.Max(wide, high * Preview.ActualWidth / Preview.ActualHeight) * 1.22;
        Preview.Camera = new OrthographicCamera(bounds.Location + size * .5 + eye * 12,
            -eye, new Vector3D(0, 1, 0), width) { NearPlaneDistance = .01, FarPlaneDistance = 32 };
    }

    internal void SetFolder(string parent)
    {
        folder = parent;
        CheckPath();
    }

    private string? CheckPath()
    {
        Create.IsEnabled = false;
        var name = ProjectName.Text.Trim();
        Destination.Text = folder;
        try
        {
            if (name.Length is 0 or > 48 || name.IndexOfAny(Path.GetInvalidFileNameChars()) >= 0 ||
                ProjectArchive.ValidatePath(name).Length != 1)
                throw new InvalidDataException(T("Gebruik een geldige naam van 1 tot 48 tekens.", "Choose a valid name of 1 to 48 characters."));
            var path = Path.Combine(folder, name, name + ".slyn");
            Destination.Text = path;
            Destination.ToolTip = path;
            if (Path.Exists(Path.Combine(folder, name)))
                throw new IOException(T("Deze map bestaat al. Kies een andere naam of map.", "This folder already exists. Change the name or folder."));
            MobilityWindow.CheckDestination(path);
            checkWrite(path);
            Problem.Text = modelError ?? "";
            Create.IsEnabled = design != null;
            return Create.IsEnabled ? path : null;
        }
        catch (Exception issue) when (issue is not OutOfMemoryException) { Problem.Text = issue.Message; return null; }
    }

    internal ProjectArchive MakeProject()
    {
        var settings = Tuning.Fields.Select((field, i) => (field.Path, Value: Math.Round((decimal)controls[i].Value, 1)))
            .ToDictionary(item => item.Path, item => item.Value);
        return LogicVehicle.Project(design ?? throw new InvalidDataException(modelError), Truck,
            ProjectName.Text.Trim(), author, settings, Flight);
    }

    private void CreateCopy()
    {
        if (CheckPath() is not { } path || design == null) return;
        try
        {
            var project = MakeProject();
            MobilityWindow.CheckDestination(path);
            checkWrite(path);
            CreatedFile = GuestWorkspace.CreateRecovered(project, path);
            DialogResult = true;
        }
        catch (Exception issue) when (issue is not OutOfMemoryException) { Problem.Text = issue.Message; }
    }
}
