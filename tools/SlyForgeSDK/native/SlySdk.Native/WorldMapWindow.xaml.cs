using System.Globalization;
using System.Windows;
using System.Windows.Automation;
using System.Windows.Controls;
using System.Windows.Input;

namespace SlySdk.Native;

public partial class WorldMapWindow : Window
{
    private readonly MapIsland[] initial;
    private readonly bool dutch;
    private bool filling = true;
    private int index;
    internal MapIsland[] Islands { get; }
    private string T(string nl, string en) => dutch ? nl : en;

    internal WorldMapWindow(MapIsland[] islands, bool nl)
    {
        initial = islands;
        Islands = [.. islands];
        dutch = nl;
        InitializeComponent();
        Width = Math.Min(Width, SystemParameters.WorkArea.Width);
        Height = Math.Min(Height, SystemParameters.WorkArea.Height);
        Title = T("Wereldkaart", "World map") + " · SlyForge Studio";
        Heading.Text = T("Wereldkaart", "World map");
        FileInfo.Text = WorldMap.SourcePath + "   ·   " + islands.Length + (islands.Length == 1
            ? T(" eiland", " island") : T(" eilanden", " islands"));
        ZoomOut.ToolTip = T("Uitzoomen", "Zoom out");
        ZoomIn.ToolTip = T("Inzoomen", "Zoom in");
        Fit.Content = T("Alles tonen", "Fit all");
        IslandLegend.Text = T("Eiland", "Island");
        PortLegend.Text = T("Haven", "Port");
        RangeLegend.Text = T("Activeringsgebied", "Activation area");
        HelpText.Text = T("Sleep de naam of de paarse ring voor eiland en haven samen. De gele ruit verplaatst alleen de haven. Sleep de zee om te schuiven.",
            "Drag the name or purple ring to move the island and port together. Drag the yellow diamond for the port alone. Drag the sea to pan.");
        ChooseLabel.Text = T("Eiland kiezen", "Select island");
        NameLabel.Text = T("Naam op de kaart", "Map label");
        OffsetLabel.Text = T("Verschuiving van het level", "Level offset");
        OffsetHelp.Text = T("Vanaf de oorspronkelijke positie. Z bepaalt de hoogte.", "Measured from the original position. Z sets the height.");
        PortLabel.Text = T("Haven", "Port");
        PortHelp.Text = T("Absolute positie op de wereldkaart.", "Absolute position on the world map.");
        RangeLabel.Text = T("Activeringsafstand (m)", "Activation distance (m)");
        RangeHelp.Text = T("Het level wordt actief binnen deze straal rond de haven. Kies 100 tot 5000 m.",
            "The level activates within this radius of the port. Choose 100 to 5000 m.");
        FocusIsland.Content = T("In beeld", "Focus");
        ResetIsland.Content = T("Eiland herstellen", "Reset island");
        ResetIsland.ToolTip = T("Herstel de gegevens van dit eiland zoals bij het openen.", "Restore this island to its state when the map opened.");
        Save.Content = T("Opslaan", "Save");
        Cancel.Content = T("Annuleren", "Cancel");
        AutomationProperties.SetName(Selector, ChooseLabel.Text);
        AutomationProperties.SetName(ZoomIn, (string)ZoomIn.ToolTip);
        AutomationProperties.SetName(ZoomOut, (string)ZoomOut.ToolTip);
        AutomationProperties.SetName(Chart, Heading.Text);
        AutomationProperties.SetName(IslandName, NameLabel.Text);
        AutomationProperties.SetName(Distance, RangeLabel.Text);
        foreach (var (field, axis) in new[] { (OffsetX, "X"), (OffsetY, "Y"), (OffsetZ, "Z"), (HarborX, "X"), (HarborY, "Y") })
            AutomationProperties.SetName(field, (field == HarborX || field == HarborY ? PortLabel.Text : OffsetLabel.Text) + " " + axis + " (m)");
        foreach (var island in islands) Selector.Items.Add(island.Code);
        Chart.Data = Islands;
        Chart.AxisCulture = CultureInfo.GetCultureInfo(T("nl-BE", "en-GB"));
        Chart.Picked = n => SelectIsland(n);
        Chart.Moved = value => { Islands[index] = value; SelectIsland(index); };
        SelectIsland(0);
        Loaded += (_, _) => Chart.Fit(null);
    }

    private void SelectIsland(int n)
    {
        filling = true;
        index = Chart.Selected = Selector.SelectedIndex = n;
        var item = Islands[index];
        IslandName.Text = item.Name;
        OffsetX.Text = Format(item.X);
        OffsetY.Text = Format(item.Y);
        OffsetZ.Text = Format(item.Z);
        HarborX.Text = Format(item.PortX);
        HarborY.Text = Format(item.PortY);
        Distance.Text = Format(item.Range);
        filling = false;
        RefreshFields();
    }

    private static string Format(int n) => n.ToString(CultureInfo.InvariantCulture);

    private void InspectorResized(object sender, SizeChangedEventArgs e)
    {
        bool compact = e.NewSize.Height < 458;
        bool hints = e.NewSize.Height >= 550;
        Fields.Margin = new Thickness(compact ? 9 : 14);
        OffsetHelp.Visibility = PortHelp.Visibility = RangeHelp.Visibility = hints ? Visibility.Visible : Visibility.Collapsed;
        OffsetLabel.ToolTip = OffsetHelp.Text;
        PortLabel.ToolTip = PortHelp.Text;
        Distance.ToolTip = RangeHelp.Text;
        ChooseLabel.Text = compact ? T("Wereldcode", "World code") : T("Eiland kiezen", "Select island");
        NameLabel.Text = compact ? T("Naam", "Name") : T("Naam op de kaart", "Map label");
        NameLabel.Style = (Style)FindResource(compact ? "Section" : "Label");
        Grid.SetColumnSpan(Picker, compact ? 1 : 2);
        Grid.SetColumnSpan(PortCoords, compact ? 2 : 3);
        void Place(StackPanel panel, int col)
        {
            Grid.SetColumnSpan(panel, compact ? 1 : col + 1);
            Grid.SetColumn(panel, compact ? col : 0);
            Grid.SetRow(panel, compact ? 0 : 1);
            panel.Margin = compact ? new Thickness(8, 0, 0, 0) : new Thickness(0);
        }
        Place(Naming, 1);
        Place(RangeField, 2);
        RangeLabel.Text = compact ? T("Straal (m)", "Radius (m)") : T("Activeringsafstand (m)", "Activation distance (m)");
        FirstDivider.Margin = SecondDivider.Margin = new Thickness(0, compact ? 6 : 12, 0, compact ? 6 : 12);
        Actions.Margin = new Thickness(0, compact ? 8 : 13, 0, 0);
    }

    private void SelectionChanged(object sender, SelectionChangedEventArgs args)
    {
        if (filling || Selector.SelectedIndex < 0) return;
        SelectIsland(Selector.SelectedIndex);
        Chart.EnsureVisible(index);
    }

    private void FieldChanged(object sender, TextChangedEventArgs e)
    {
        if (!filling) RefreshFields();
    }

    private void RefreshFields()
    {
        string? error = null;
        void Flag(TextBox field, bool ok, string detail)
        {
            if (ok) field.ClearValue(BorderBrushProperty);
            else { error ??= detail; field.BorderBrush = (System.Windows.Media.Brush)FindResource("Failure"); }
        }
        int Read(TextBox field, int min, int max)
        {
            bool valid = int.TryParse(field.Text, NumberStyles.Integer, CultureInfo.InvariantCulture, out int value) &&
                value >= min && value <= max;
            string name = AutomationProperties.GetName(field);
            Flag(field, valid, T($"Vul bij {name} een geheel getal van {min} tot {max} in.",
                $"Enter a whole number from {min} to {max} for {name}."));
            return value;
        }
        Flag(IslandName, WorldMap.ValidName(IslandName.Text),
            T("Gebruik een naam van 1 tot 28 afdrukbare ASCII-tekens.", "Enter a name of 1 to 28 printable ASCII characters."));
        const int limit = WorldMap.Limit, z = WorldMap.MaxHeight;
        var draft = new MapIsland(Islands[index].Code, IslandName.Text,
            Read(OffsetX, -limit, limit), Read(OffsetY, -limit, limit), Read(OffsetZ, -z, z),
            Read(HarborX, -limit, limit), Read(HarborY, -limit, limit), Read(Distance, WorldMap.MinRange, WorldMap.MaxRange));
        bool valid = error == null;
        if (valid) Islands[index] = draft;
        Selector.ToolTip = Islands[index].Code;
        IslandName.ToolTip = Islands[index].Name;
        Selector.IsEnabled = Save.IsEnabled = Chart.Editable = valid;
        ResetIsland.IsEnabled = !valid || initial[index] != Islands[index];
        int changes = Islands.Where((item, k) => initial[k] != item).Count();
        Patrols.IsEnabled = valid && changes == 0;
        Status.Text = error ?? (changes switch
        {
            0 => T("Alle afstanden in hele meters.", "All distances in whole metres."),
            1 => T("1 eiland gewijzigd", "1 island changed"),
            _ => T($"{changes} eilanden gewijzigd", $"{changes} islands changed")
        });
        Status.Foreground = (System.Windows.Media.Brush)FindResource(valid ? "Muted" : "Failure");
        Chart.InvalidateVisual();
    }

    private void ZoomClick(object sender, RoutedEventArgs e) => Chart.Zoom(sender == ZoomIn ? 1.4 : 1 / 1.4);
    private void FitClick(object sender, RoutedEventArgs e) => Chart.Fit(null);
    private void FocusClick(object sender, RoutedEventArgs e) => Chart.Fit(index);
    private void ResetClick(object sender, RoutedEventArgs e)
    {
        Islands[index] = initial[index];
        SelectIsland(index);
        Chart.EnsureVisible(index);
    }
    private void KeyPressed(object sender, KeyEventArgs e)
    {
        if (e.Key == Key.Escape && Chart.CancelDrag()) e.Handled = true;
        if (e.Key == Key.S && Keyboard.Modifiers == ModifierKeys.Control)
        {
            if (Save.IsEnabled && !Chart.IsMouseCaptured) DialogResult = true;
            e.Handled = true;
        }
    }
    private void SaveClick(object sender, RoutedEventArgs e)
    {
        if (Save.IsEnabled && !Chart.IsMouseCaptured) DialogResult = true;
    }
}
