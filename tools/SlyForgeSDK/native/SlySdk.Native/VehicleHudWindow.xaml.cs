using System.ComponentModel;
using System.Globalization;
using System.Windows;
using System.Windows.Automation;
using System.Windows.Controls;
using System.Windows.Controls.Primitives;
using System.Windows.Input;
using System.Windows.Media;

namespace SlySdk.Native;

public partial class VehicleHudWindow : Window
{
    private readonly VehicleHud design;
    private readonly Func<string, string, string> T;
    private readonly Stack<Dictionary<string, string>> undo = new(), redo = new();
    private readonly Dictionary<string, Button> swatches = [];
    internal readonly Dictionary<string, TextBox> Inputs = [];
    private bool syncing;
    private string? editing;
    private Dictionary<string, string>? dragging;
    private Point anchor;
    private Rect bounds;
    private string LanguageKey => Locale.SelectedIndex == 0 ? "nl" : "en";
    private bool PanelSelected => Sections.SelectedIndex == 0;
    internal string? CodePhase { get; private set; }

    internal VehicleHudWindow(VehicleHud hud, Func<string, string, string> translate, bool dutch)
    {
        design = hud;
        T = translate;
        InitializeComponent();
        Title = Heading.Text = T("Voertuig-HUD en garage", "Vehicle HUD and garage");
        PanelTab.Content = T("Snelheid en HP", "Speed and HP");
        GarageTab.Content = T("Garage en menu", "Garage and menu");
        Save.Content = T("Project opslaan", "Save project");
        Cancel.Content = T("Sluiten", "Close");
        Code.Content = T("Naar C++", "Open C++");
        Undo.ToolTip = T("Ongedaan maken", "Undo") + "   Ctrl+Z";
        Redo.ToolTip = T("Opnieuw", "Redo") + "   Ctrl+Y";
        AutomationProperties.SetName(Undo, (string)Undo.ToolTip);
        AutomationProperties.SetName(Redo, (string)Redo.ToolTip);
        AutomationProperties.SetName(Locale, T("Menutaal", "Menu language"));
        AutomationProperties.SetName(Speed, T("Voorbeeldsnelheid", "Preview speed"));
        AutomationProperties.SetName(Health, T("Voorbeeld-HP", "Preview HP"));
        Health.Maximum = hud.MaxHealth;
        Health.Value = Math.Round(hud.MaxHealth * .78);
        Speed.Maximum = Math.Max(200, hud.PreviewSpeed);
        Speed.Value = hud.PreviewSpeed;
        CustomCode.Text = T("Geen herkenbare voorbeeldcode voor dit onderdeel. Kies ‘Naar C++’ om de eigen code in src/main.cpp te bewerken.",
            "No recognised sample code for this section. Choose Open C++ to edit the custom code in src/main.cpp.");
        Speed.ValueChanged += (_, _) => Refresh();
        Health.ValueChanged += (_, _) => Refresh();
        Locale.ItemsSource = new[] { "Nederlands", "English" };
        Locale.SelectedIndex = dutch ? 0 : 1;
        Sections.SelectedIndex = hud.HasPanel || !(hud.HasMenu || hud.HasGarage) ? 0 : 1;
    }

    private Brush Ink(string key) => (Brush)FindResource(key);
    private Brush Paint(string key) => Rgba(design.Values[key]);
    private static Brush Rgba(string value)
    {
        var rgba = Convert.ToUInt32(value, 16);
        return new SolidColorBrush(Color.FromArgb((byte)rgba, (byte)(rgba >> 24), (byte)(rgba >> 16), (byte)(rgba >> 8)));
    }

    private void SectionChanged(object sender, SelectionChangedEventArgs e)
    {
        if (Sections.SelectedIndex < 0) return;
        editing = null;
        Inspector.ScrollToTop();
        Inputs.Clear();
        swatches.Clear();
        Fields.Children.Clear();
        bool menu = !PanelSelected && (design.HasMenu || design.HasGarage);
        bool panel = PanelSelected && design.HasPanel;
        HudPreview.Visibility = panel ? Visibility.Visible : Visibility.Collapsed;
        MenuPreview.Visibility = menu ? Visibility.Visible : Visibility.Collapsed;
        Locale.Visibility = menu && design.HasMenu ? Visibility.Visible : Visibility.Collapsed;
        CustomCode.Visibility = panel || menu ? Visibility.Collapsed : Visibility.Visible;
        Hint.Text = !panel && !menu ? "src/main.cpp" : PanelSelected
            ? T("Sleep de HUD in het kader van 640 × 448. De schuifregelaars testen de weergave.",
                "Drag the HUD on the 640 × 448 canvas. Use the sliders to test the display.")
            : T("Voorbeeld van de teksten per situatie. De game bepaalt de menu-indeling.",
                "Preview of the labels for each situation. The game controls menu layout.");
        if (panel)
        {
            Group(T("Achtergrond", "Background"));
            GeometryFields("panel");
            Row(("panelColor", T("Kleur", "Colour")));
            Group(T("Snelheidsmeter", "Speedometer"));
            GeometryFields("speed");
            Row(("speedSuffix", T("Na de snelheid", "Speed suffix")), ("speedColor", T("Tekst", "Text")));
            Group(T("HP-tekst", "HP readout"));
            GeometryFields("hp");
            Row(("separator", T("Scheiding", "Separator")), ("hpSuffix", T("Na de HP", "HP suffix")));
            Row(("hpColor", T("Tekst", "Text")));
            Group(T("HP-balk", "HP bar"));
            GeometryFields("bar");
            Row(("healthy", T("Normaal", "Normal")), ("damaged", T("Schade", "Damage")));
            Row(("threshold", T("Schadekleur bij of onder (%)", "Damage colour at or below (%)")));
            Group(T("Achtergrond van de HP-balk", "HP bar background"));
            GeometryFields("track");
            Row(("trackColor", T("Kleur", "Colour")));
        }
        else if (menu)
        {
            Group(T("Garagekaart", "Garage card"));
            if (design.HasGarage)
            {
                Row(("category", T("Categorie", "Category")), ("name", T("Voertuignaam", "Vehicle name")));
                if (design.Values.ContainsKey("paint"))
                    Row(("accent", "Accent"), ("paint", T("Lak", "Paint")));
                else Row(("accent", "Accent"));
            }
            else Note(T("Eigen garagecode. Bewerk die via ‘Naar C++’.", "Custom garage code. Edit it via Open C++."));
            Group(T("Menuteksten", "Menu labels"));
            if (design.HasMenu)
            {
                string p = LanguageKey;
                Row((p + "Title", T("Titel", "Title")));
                Row((p + "Place", T("Plaatsen", "Place")), (p + "Move", T("Verplaatsen", "Move")));
                Row((p + "Remove", T("Terug naar garage", "Return to garage")));
                Row((p + "Enter", T("Instappen", "Get in")), (p + "Exit", T("Uitstappen", "Get out")));
                Row((p + "Notice", T("Onvoldoende ruimte", "No room")));
                Note(T("Laat een menutekst leeg voor de standaardtekst van de game.",
                    "Leave a menu label empty for the game's default text."));
            }
            else Note(T("Eigen menucode. Bewerk die via ‘Naar C++’.", "Custom menu code. Edit it via Open C++."));
        }
        else Note(PanelSelected ? "Presentation · panel.h" : "GarageProfile · garage.h\nMenuLayout · menu.h");
        Refresh();

        void Group(string label) => Fields.Children.Add(new TextBlock { Text = label, FontWeight = FontWeights.SemiBold,
            Foreground = Ink("AccentHover"), Margin = new Thickness(0, Fields.Children.Count == 0 ? 0 : 13, 0, 3) });
        void Note(string label) => Fields.Children.Add(new TextBlock { Text = label, Style = (Style)FindResource("Hint"),
            Margin = new Thickness(0, 5, 0, 0) });
        void GeometryFields(string id)
        {
            if (id is "speed" or "hp")
                Row((id + "X", "X"), (id + "Y", "Y"), (id + "Size", T("Tekengrootte", "Font size")));
            else Row((id + "X", "X"), (id + "Y", "Y"), (id + "W", T("Breedte", "Width")), (id + "H", T("Hoogte", "Height")));
        }
    }

    private void LocaleChanged(object sender, SelectionChangedEventArgs e)
    {
        if (Sections.SelectedIndex == 1) SectionChanged(sender, e);
    }

    private void Row(params (string Key, string Label)[] fields)
    {
        var row = new UniformGrid { Rows = 1 };
        Fields.Children.Add(row);
        foreach (var (key, label) in fields)
        {
            var cell = new DockPanel { Margin = new Thickness(0, 2, 5, 2) };
            row.Children.Add(cell);
            bool color = key.EndsWith("Color") || key is "healthy" or "damaged" or "accent" or "paint";
            var caption = new TextBlock { Text = color ? label + " · RRGGBBAA" : label,
                Foreground = Ink("Muted"), FontSize = 12, Margin = new Thickness(0, 0, 0, 3), TextWrapping = TextWrapping.Wrap };
            DockPanel.SetDock(caption, Dock.Top);
            cell.Children.Add(caption);
            var input = new TextBox { Text = design.Values[key], IsUndoEnabled = false, MinHeight = 28, VerticalContentAlignment = VerticalAlignment.Center };
            Inputs.Add(key, input);
            AutomationProperties.SetAutomationId(input, "VehicleHud_" + key);
            AutomationProperties.SetLabeledBy(input, caption);
            if (color)
            {
                var swatch = new Button { Width = 26, Height = 26, Padding = new Thickness(0), Margin = new Thickness(0, 0, 5, 0),
                    ToolTip = T("Kies een kleur", "Choose a colour") };
                AutomationProperties.SetName(swatch, label + " · " + swatch.ToolTip);
                swatch.Click += (_, _) => ShowPalette(swatch, input);
                swatches.Add(key, swatch);
                cell.Children.Add(swatch);
            }
            cell.Children.Add(input);
            input.LostKeyboardFocus += (_, _) => editing = null;
            input.TextChanged += (_, _) =>
            {
                if (syncing || design.Values[key] == input.Text) return;
                if (editing != key) undo.Push(new(design.Values));
                editing = key;
                redo.Clear();
                design.Values[key] = input.Text;
                Refresh();
            };
        }
    }

    private void ShowPalette(Button swatch, TextBox input)
    {
        var colors = new UniformGrid { Columns = 4 };
        var palette = new Popup
        {
            PlacementTarget = swatch, Placement = PlacementMode.Bottom, StaysOpen = false,
            Child = new Border { Background = Ink("Raised"), Padding = new Thickness(5), Child = colors }
        };
        foreach (var rgb in new[] { "eee6ff", "a78bfa", "59dbc8", "5fa8fe", "7ac899", "f3bd59", "eb765e", "f57c82",
                                    "353a57", "121320", "000000", "ffffff" })
        {
            var choice = new Button { Width = 29, Height = 27, Padding = new Thickness(0), Margin = new Thickness(2),
                ToolTip = "#" + rgb, Background = Rgba(rgb + "ff") };
            AutomationProperties.SetName(choice, "#" + rgb);
            choice.Click += (_, _) =>
            {
                string alpha = input.Text.Length == 8 && input.Text.All(char.IsAsciiHexDigit) && !input.Text.EndsWith("00")
                    ? input.Text[6..] : "ff";
                editing = null;
                input.Text = rgb + alpha;
                palette.IsOpen = false;
            };
            colors.Children.Add(choice);
        }
        palette.IsOpen = true;
    }

    private void Refresh()
    {
        Undo.IsEnabled = undo.Count > 0;
        Redo.IsEnabled = redo.Count > 0;
        var problem = design.Validate(T);
        Save.IsEnabled = problem == null && design.Changed;
        Status.Foreground = Ink(problem == null ? "Muted" : "Warning");
        foreach (var (key, input) in Inputs)
            input.BorderBrush = Ink(problem?.Key == key ? "Warning" : "Line");
        if (problem is { } issue)
        {
            string label = Inputs.TryGetValue(issue.Key, out var problemInput) && AutomationProperties.GetLabeledBy(problemInput) is TextBlock field
                ? field.Text : issue.Key;
            Status.Text = label + " · " + issue.Error;
            return;
        }
        Status.Text = T("Opslaan werkt src/main.cpp en het huidige project bij. De voorbeeldwaarden worden niet opgeslagen.",
            "Saving updates src/main.cpp and this project. Preview values are temporary.");
        foreach (var (key, swatch) in swatches) swatch.Background = Paint(key);
        if (PanelSelected && design.HasPanel) DrawPanel();
        if (!PanelSelected) DrawMenu();
    }

    private void DrawPanel()
    {
        Stage.Children.Clear();
        bounds = Rect.Empty;
        int speed = (int)Speed.Value, hp = (int)Health.Value;
        int percent = (int)(100f * hp / design.MaxHealth + .5f);
        SpeedValue.Text = $"{speed} km/h";
        HealthValue.Text = $"{hp} HP";
        foreach (var id in VehicleHud.Elements)
        {
            int x = design.Number(id + "X"), y = design.Number(id + "Y");
            var (width, height) = design.Bounds(id);
            FrameworkElement item;
            if (id is "speed" or "hp")
            {
                var text = new TextBlock
                {
                    Text = (id == "speed" ? speed.ToString() : hp + design.Values["separator"] + design.MaxHealth) + design.Values[id + "Suffix"],
                    FontSize = design.Number(id + "Size"), Foreground = Paint(id + "Color"), FontWeight = FontWeights.SemiBold
                };
                text.Measure(new Size(double.PositiveInfinity, double.PositiveInfinity));
                width = (int)Math.Ceiling(text.DesiredSize.Width);
                item = text;
            }
            else
            {
                string color = id == "bar" ? (percent > design.Number("threshold") ? "healthy" : "damaged") : id + "Color";
                item = new Border { Width = id == "bar" ? width * percent / 100d : width, Height = height, Background = Paint(color) };
            }
            bounds.Union(new Rect(x, y, width, height));
            Canvas.SetLeft(item, x);
            Canvas.SetTop(item, y);
            item.Cursor = Cursors.SizeAll;
            Stage.Children.Add(item);
        }
        bounds.Inflate(4, 4);
        Detail.Viewbox = bounds;
    }

    private void DrawMenu()
    {
        MenuItems.Children.Clear();
        Brush accent = design.HasGarage ? Paint("accent") : Ink("AccentHover");
        if (design.HasGarage)
        {
            Item(T("Categorie", "Category"), "category");
            Item(T("Voertuig", "Vehicle"), "name", true);
        }
        if (!design.HasMenu) return;
        string p = LanguageKey;
        Item(T("Menutitel", "Menu title"), p + "Title", true);
        Item(T("In de garage", "In garage"), p + "Place");
        Item(T("Geparkeerd", "Parked"), p + "Move");
        Item(T("Opbergen", "Return"), p + "Remove");
        Item(T("Bij de deur", "At the door"), p + "Enter");
        Item(T("Tijdens het rijden", "While driving"), p + "Exit");
        Item(T("Melding", "Notice"), p + "Notice");

        void Item(string description, string key, bool large = false)
        {
            var tile = new StackPanel();
            tile.Children.Add(new TextBlock { Text = description, Foreground = Ink("Muted"), FontSize = 12 });
            tile.Children.Add(new TextBlock { Text = design.Values[key] is { Length: > 0 } value ? value : T("Standaard", "Default"),
                TextWrapping = TextWrapping.Wrap, FontSize = large ? 20 : 15, FontWeight = FontWeights.SemiBold });
            var card = new Border { Background = Ink("Raised"), BorderBrush = accent, BorderThickness = new Thickness(3, 0, 0, 0),
                CornerRadius = new CornerRadius(3), Padding = new Thickness(12, 5, 8, 6), Margin = new Thickness(0, 0, 0, 5),
                Child = tile, Cursor = Cursors.Hand };
            card.MouseLeftButtonDown += (_, _) => { Inputs[key].Focus(); Inputs[key].SelectAll(); };
            MenuItems.Children.Add(card);
        }
    }

    private void SyncFields()
    {
        syncing = true;
        try
        {
            foreach (var (key, input) in Inputs)
                if (input.Text != design.Values[key]) input.Text = design.Values[key];
        }
        finally { syncing = false; }
        Refresh();
    }

    private void PointerDown(object sender, MouseButtonEventArgs e)
    {
        var point = e.GetPosition(Stage);
        if (!bounds.Contains(point) || design.Validate(T) != null || !Stage.CaptureMouse()) return;
        Stage.Focus();
        anchor = point;
        dragging = new(design.Values);
        e.Handled = true;
    }

    private void PointerMove(object sender, MouseEventArgs e)
    {
        if (dragging == null) return;
        var delta = e.GetPosition(Stage) - anchor;
        MovePanel(dragging, (int)Math.Round(delta.X), (int)Math.Round(delta.Y));
    }

    internal void Nudge(int dx, int dy)
    {
        if (!PanelSelected || !design.HasPanel || design.Validate(T) != null || dragging != null) return;
        var origin = new Dictionary<string, string>(design.Values);
        MovePanel(origin, dx, dy);
        CompleteMove(origin);
    }

    private void MovePanel(Dictionary<string, string> origin, int dx, int dy)
    {
        int Original(string key) => int.Parse(origin[key], CultureInfo.InvariantCulture);
        foreach (var id in VehicleHud.Elements)
        {
            var (w, h) = design.Bounds(id);
            dx = Math.Clamp(dx, 12 - Original(id + "X"), 628 - w - Original(id + "X"));
            dy = Math.Clamp(dy, 12 - Original(id + "Y"), 436 - h - Original(id + "Y"));
        }
        foreach (var id in VehicleHud.Elements)
        {
            design.Values[id + "X"] = (Original(id + "X") + dx).ToString(CultureInfo.InvariantCulture);
            design.Values[id + "Y"] = (Original(id + "Y") + dy).ToString(CultureInfo.InvariantCulture);
        }
        SyncFields();
    }

    private void PointerUp(object sender, MouseButtonEventArgs e) => Stage.ReleaseMouseCapture();
    private void LostCapture(object sender, MouseEventArgs e)
    {
        if (dragging is { } origin) CompleteMove(origin);
        dragging = null;
    }

    private void CompleteMove(Dictionary<string, string> origin)
    {
        if (origin.All(p => p.Value == design.Values[p.Key])) return;
        editing = null;
        undo.Push(origin);
        redo.Clear();
        Refresh();
    }

    private void Restore(Stack<Dictionary<string, string>> from, Stack<Dictionary<string, string>> to)
    {
        if (dragging != null || !from.TryPop(out var previous)) return;
        editing = null;
        to.Push(new(design.Values));
        foreach (var (key, value) in previous) design.Values[key] = value;
        SyncFields();
    }

    private void UndoClick(object sender, RoutedEventArgs e) => Restore(undo, redo);
    private void RedoClick(object sender, RoutedEventArgs e) => Restore(redo, undo);
    private void CancelClick(object sender, RoutedEventArgs e) => Close();
    private void SaveClick(object sender, RoutedEventArgs e) => DialogResult = true;

    private void CodeClick(object sender, RoutedEventArgs e)
    {
        CodePhase = PanelSelected ? "Presentation" : design.HasGarage && !design.HasMenu ? "MenuLayout" : "GarageProfile";
        Close();
    }

    private void WindowClosing(object? sender, CancelEventArgs e)
    {
        if (DialogResult == true || !design.Changed) return;
        if (MessageBox.Show(this, T("Wijzigingen aan de HUD en garage verwerpen?", "Discard HUD and garage edits?"),
            Title, MessageBoxButton.YesNo, MessageBoxImage.Question, MessageBoxResult.No) != MessageBoxResult.Yes)
        {
            e.Cancel = true;
            CodePhase = null;
        }
    }

    private void KeyPressed(object sender, KeyEventArgs e)
    {
        if (e.Key == Key.Escape) { Close(); e.Handled = true; return; }
        if (Stage.IsKeyboardFocused && Keyboard.Modifiers == ModifierKeys.None && e.Key is Key.Left or Key.Right or Key.Up or Key.Down)
        {
            Nudge(e.Key == Key.Left ? -1 : e.Key == Key.Right ? 1 : 0, e.Key == Key.Up ? -1 : e.Key == Key.Down ? 1 : 0);
            e.Handled = true;
            return;
        }
        if (Keyboard.Modifiers != ModifierKeys.Control || dragging != null) return;
        if (e.Key == Key.Z) Restore(undo, redo);
        else if (e.Key == Key.Y) Restore(redo, undo);
        else if (e.Key == Key.S && Save.IsEnabled) DialogResult = true;
        else return;
        e.Handled = true;
    }
}
