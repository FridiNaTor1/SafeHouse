using Microsoft.Win32;
using System.IO;
using System.Windows;
using System.Windows.Automation;
using System.Windows.Controls;
using Game = SlySdk.Native.SafeHouseInstallations.Installation;
using Vehicle = SlySdk.Native.SafeHouseVehicleLibrary.Vehicle;

namespace SlySdk.Native;

public partial class MainWindow
{
    internal void OpenLogicDonor(LogicStudioWindow editor)
    {
        if (editor.Owner != this || !editor.IsVisible) return;
        try
        {
            var game = activeInstallation ?? throw new InvalidOperationException(ChooseGameFilesTip);
            void CheckReady()
            {
                if (game != activeInstallation || guestCancellation != null || playtestRunning ||
                    savingNativeWorld || editingLocalVehicle)
                    throw new InvalidOperationException(T("Controleer de speleditie en wacht tot Studio klaar is.",
                        "Check the game edition and wait for Studio to finish."));
            }
            CheckReady();
            editor.ChooseLogicDonor(game, VehicleProjectFolder, (vehicle, name, path, editModel) =>
            {
                CheckReady();
                if (vehicle.Region != game.Region || !VehicleModelEdits.Supports(vehicle))
                    throw new InvalidDataException(T("Kies een beschikbaar spelmodel.", "Choose an available game model."));
                var spec = ObjectSamples.All.Single(s => s.Kind == vehicle.Kind);
                // Same regional reference, sparse model edits and independent SDK controller as Game Samples.
                var archive = MakeObjectSample(spec, name, vehicle);
                return () => Try(() =>
                {
                    CheckReady();
                    MobilityWindow.CheckDestination(path);
                    if (!ConfirmClose()) return;
                    CheckReady();
                    MobilityWindow.CheckDestination(path);
                    var file = GuestWorkspace.CreateRecovered(archive, path);
                    Log(T("Voertuigproject gemaakt", "Vehicle project created") + " · " + file);
                    Open(file);
                    if (!SameProject(projectPath, file) || !IsGuestProject || !VehicleModelEdits.Linked(project)) return;
                    OpenText(GuestWorkspace.CppMain);
                    Log(spec.Road
                        ? T("Bewerk de besturing in src/main.cpp en de rijwaarden in vehicles.json. Plaats je voertuig via de garage.",
                            "Edit controls in src/main.cpp and handling in vehicles.json. Spawn your vehicle from the garage.")
                        : T("Bewerk de besturing in src/main.cpp en de route in src/pilot.cpp. Test in de Testwereld.",
                            "Edit controls in src/main.cpp and the route in src/pilot.cpp. Use Test World to try it."));
                    if (editModel) OpenLocalVehicleModel();
                });
            });
        }
        catch (Exception issue) when (issue is not OutOfMemoryException)
        {
            MessageBox.Show(editor, issue.Message, T("Spelvoertuigen", "Game vehicles"),
                MessageBoxButton.OK, MessageBoxImage.Warning);
        }
    }
}

internal partial class LogicStudioWindow
{
    internal Action? OpenConfirmedDonor { get; private set; }

    internal void ChooseLogicDonor(Game game, string parent, Func<Vehicle, string, string, bool, Action> prepare)
    {
        if (busy || refreshing || drag != null || !NumbersReady()) return;
        var area = MainWindow.ComponentWorkArea(this);
        var editionLabel = game.Region == "Europe" ? "PAL" : game.Region;
        var dialog = new Window
        {
            Owner = this, ShowInTaskbar = false, WindowStartupLocation = WindowStartupLocation.CenterOwner,
            Width = Math.Min(630, area.Width * .95), Height = Math.Min(680, area.Height * .93),
            MinWidth = Math.Min(360, area.Width * .95), MinHeight = Math.Min(320, area.Height * .93),
            Background = Ink("WindowBackground"), Foreground = Ink("Text"), FontFamily = FontFamily, FontSize = FontSize,
            Title = T("Spelvoertuig aanpassen", "Redesign a game vehicle") + " · " + editionLabel
        };
        AutomationProperties.SetAutomationId(dialog, "logic-donor");
        var dock = new DockPanel { Margin = new Thickness(16) };
        dialog.Content = dock;
        var actions = new WrapPanel { HorizontalAlignment = HorizontalAlignment.Right, Margin = new Thickness(0, 9, 0, 0) };
        DockPanel.SetDock(actions, Dock.Bottom);
        dock.Children.Add(actions);
        var warning = new TextBlock { Foreground = Ink("Failure"), TextWrapping = TextWrapping.Wrap };
        AutomationProperties.SetLiveSetting(warning, AutomationLiveSetting.Polite);
        var feedback = new ScrollViewer { MaxHeight = 68, Content = warning,
            HorizontalScrollBarVisibility = ScrollBarVisibility.Disabled, VerticalScrollBarVisibility = ScrollBarVisibility.Auto };
        DockPanel.SetDock(feedback, Dock.Bottom);
        dock.Children.Add(feedback);
        var page = new StackPanel { Margin = new Thickness(0, 0, 8, 0) };
        dock.Children.Add(new ScrollViewer { Content = page, HorizontalScrollBarVisibility = ScrollBarVisibility.Disabled,
            VerticalScrollBarVisibility = ScrollBarVisibility.Auto });
        Label(page, T("Kies een voertuig uit je spel", "Choose a vehicle from your game"), true);
        Label(page, T("Logic Studio sluit en je opent een apart C++-project. Het originele model blijft lokaal. Je bewerkt een eigen variant met SDK-besturing. De spelcode en je schema worden niet overgenomen.",
            "Logic Studio will close and a separate C++ project will open. The original model stays local. Edit your own version with SDK controls. Game code and graph nodes are not copied."));
        var list = new ListBox { Height = 182, Margin = Gap, HorizontalContentAlignment = HorizontalAlignment.Stretch };
        ScrollViewer.SetHorizontalScrollBarVisibility(list, ScrollBarVisibility.Disabled);
        AutomationProperties.SetName(list, T("Bewerkbare voertuigen", "Editable vehicles"));
        AutomationProperties.SetAutomationId(list, "logic-donor-list");
        page.Children.Add(list);
        var info = Label(page, T("Spelmodellen zoeken…", "Looking for game models…"));
        var firstLabel = T("Begin in Modelbouwer en open daarna de C++-code", "Start in Model Builder, then show the C++ code");
        var modelFirst = new CheckBox { IsChecked = true, Margin = Gap, Foreground = Ink("Text"),
            Content = new TextBlock { TextWrapping = TextWrapping.Wrap, Text = firstLabel } };
        AutomationProperties.SetName(modelFirst, firstLabel);
        AutomationProperties.SetAutomationId(modelFirst, "logic-donor-model");
        page.Children.Add(modelFirst);
        var nameLabel = Label(page, T("Naam van het nieuwe project", "New project name"), true);
        var name = new TextBox { MaxLength = 48, MinHeight = 30, Margin = Gap };
        AutomationProperties.SetLabeledBy(name, nameLabel);
        AutomationProperties.SetAutomationId(name, "logic-donor-name");
        page.Children.Add(name);
        var folder = new Button { Content = T("Andere map…", "Change folder…"), HorizontalAlignment = HorizontalAlignment.Left, Margin = Gap };
        page.Children.Add(folder);
        var destination = Label(page, parent);
        var cancel = new Button { Content = T("Annuleren", "Cancel"), IsCancel = true, Margin = new Thickness(0, 2, 8, 2) };
        var create = new Button { Content = T("Project maken en openen", "Create and open project"), IsEnabled = false,
            Style = (Style)FindResource("Primary"), Margin = new Thickness(0, 2, 0, 2) };
        AutomationProperties.SetAutomationId(create, "logic-donor-create");
        actions.Children.Add(cancel);
        actions.Children.Add(create);

        Vehicle? Selected() => (list.SelectedItem as ListBoxItem)?.Tag as Vehicle;
        string? CheckPath()
        {
            create.IsEnabled = false;
            destination.Text = parent;
            warning.Text = "";
            if (Selected() == null) return null;
            try
            {
                var title = name.Text.Trim();
                if (title.Length is 0 or > 48 || title.IndexOfAny(Path.GetInvalidFileNameChars()) >= 0 ||
                    ProjectArchive.ValidatePath(title).Length != 1)
                    throw new InvalidDataException(T("Kies een geldige projectnaam.", "Choose a valid project name."));
                var path = Path.Combine(parent, title, title + ".slyn");
                destination.Text = path;
                if (!Path.IsPathFullyQualified(parent) || parent.StartsWith(@"\\", StringComparison.Ordinal))
                    throw new InvalidDataException(T("Kies een lokale projectmap.", "Choose a local project folder."));
                if (Path.Exists(Path.Combine(parent, title)))
                    throw new IOException(T("Deze map bestaat al. Kies een andere naam of map.",
                        "This folder already exists. Change the name or folder."));
                MobilityWindow.CheckDestination(path);
                checkWrite(path);
                create.IsEnabled = true;
                return path;
            }
            catch (Exception issue) when (issue is not OutOfMemoryException) { warning.Text = issue.Message; return null; }
        }

        string suggested = "";
        list.SelectionChanged += (_, _) =>
        {
            if (Selected() is { } v)
            {
                if (name.Text == suggested) name.Text = suggested = $"{v.Group}-{editionLabel}-{v.Oid}";
                info.Text = v.Kind is "rc-car" or "dump-truck"
                    ? T("Pas de rijwaarden aan in vehicles.json en de besturing in src/main.cpp. Plaats via de garage.",
                        "Edit handling in vehicles.json and controls in src/main.cpp. Spawn from the garage.")
                    : T("Bewerk de besturing in src/main.cpp en de route in src/pilot.cpp. Alleen in de Testwereld.",
                        "Edit controls in src/main.cpp and the route in src/pilot.cpp. Test World only.");
            }
            CheckPath();
        };
        name.TextChanged += (_, _) => CheckPath();
        folder.Click += (_, _) =>
        {
            try
            {
                var picker = new OpenFolderDialog { Title = T("Kies de bovenliggende map", "Select the parent folder") };
                PortableProjects.Configure(picker);
                picker.AddToRecent = false;
                if (Directory.Exists(parent)) picker.InitialDirectory = parent;
                if (picker.ShowDialog(dialog) != true) return;
                parent = picker.FolderName;
                CheckPath();
            }
            catch (Exception issue) when (issue is not OutOfMemoryException) { warning.Text = issue.Message; }
        };
        Action? launch = null;
        create.Click += (_, _) =>
        {
            if (Selected() is not { } v || CheckPath() is not { } path) return;
            try
            {
                launch = prepare(v, name.Text.Trim(), path, modelFirst.IsChecked == true);
                dialog.DialogResult = true;
            }
            catch (Exception issue) when (issue is not OutOfMemoryException) { warning.Text = issue.Message; warning.BringIntoView(); }
        };

        using var stop = new CancellationTokenSource();
        var token = stop.Token;
        dialog.Closed += (_, _) => stop.Cancel();
        dialog.Loaded += async (_, _) =>
        {
            try
            {
                var records = await Task.Run(() => SafeHouseVehicleLibrary.Read(game, token), token);
                if (token.IsCancellationRequested) return;
                foreach (var v in records.Where(VehicleModelEdits.Supports).OrderBy(v => v.Kind).ThenBy(v => v.Oid))
                {
                    var title = v.Group switch
                    {
                        "c_rccar" => T("Bentleys RC-auto", "Bentley's RC car"),
                        "rc_chopper" => T("RC-helikopter", "RC helicopter"),
                        "h_biplane_hero_multi" => T("Dubbeldekker van de speler", "Player biplane"),
                        "h_biplane_enemy" => T("Vijandelijke dubbeldekker", "Enemy biplane"),
                        "o_truck_player" => T("Kiepwagen", "Dump truck"),
                        "p_boat_hero" => T("Schip van de speler", "Player ship"),
                        "p_boat_galleon_medium" => T("Middelgroot galjoen", "Medium galleon"),
                        "p_boat_galleon_small_battle" => T("Klein galjoen", "Small galleon"),
                        _ => v.Kind
                    };
                    var text = $"{title} · {v.Group} · {v.World} · #{v.Oid}";
                    var row = new ListBoxItem { Tag = v, Content = new TextBlock { Text = text, TextWrapping = TextWrapping.Wrap } };
                    AutomationProperties.SetName(row, text);
                    list.Items.Add(row);
                }
                if (list.Items.Count == 0) info.Text = T("Geen bewerkbare voertuigen gevonden. Controleer de spelgegevens op Start.",
                    "No editable vehicles found. Check Game data on Start.");
                else list.SelectedIndex = 0;
            }
            catch (Exception issue) when (issue is not OutOfMemoryException)
            {
                if (!token.IsCancellationRequested) info.Text = issue.Message;
            }
        };
        if (dialog.ShowDialog() != true || launch == null) return;
        // Only Closed proves ConfirmLeave succeeded. The owner checks its own unsaved
        // project after ShowDialog returns and before creating anything on disk.
        void Confirm(object? sender, EventArgs e) => OpenConfirmedDonor = launch;
        Closed += Confirm;
        try { Close(); }
        finally { Closed -= Confirm; }
    }
}
