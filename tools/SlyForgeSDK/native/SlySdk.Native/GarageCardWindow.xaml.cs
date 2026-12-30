using System.Globalization;
using System.IO;
using System.Text;
using System.Windows;
using System.Windows.Media;

namespace SlySdk.Native;

public partial class GarageCardWindow : Window
{
    private sealed record Choice(string Shape, string Label, DrawingImage Artwork);
    private readonly Func<string,string,string> T;
    private string? previousDefault;
    internal GuestGarage Selection => new(((Choice)Icons.SelectedItem).Shape, Category.Text);

    internal GarageCardWindow(Window owner, Func<string,string,string> translate, string name)
    {
        T = translate;
        InitializeComponent();
        Owner = owner;
        Title = T("Voertuiggarage", "Vehicle garage");
        Heading.Text = T("Garagekaart", "Garage card") + " · " + GuestGarage.Label(name, "Vehicle");
        Scope.Text = T("Kies je menu-icoon. Het model en het rijgedrag van de Coupe blijven gelijk.",
            "Choose a menu icon. The Coupe keeps its model and four-wheel handling.");
        CategoryLabel.Text = T("Categorie in de garage", "Garage category");
        Cancel.Content = T("Annuleren", "Cancel");
        Create.Content = T("Project maken", "Create project");
        var artwork = ReadArtwork();
        Icons.ItemsSource = GuestGarage.Icons.Select(icon => new Choice(icon, icon switch
        {
            "Car" => T("Auto", "Car"), "Ship" => T("Schip", "Ship"), "Bike" => T("Motor", "Bike"),
            "Plane" => T("Vliegtuig", "Plane"), "Helicopter" => T("Helikopter", "Helicopter"),
            "Rocket" => T("Raket", "Rocket"), _ => icon
        }, artwork[icon])).ToArray();
        Icons.SelectionChanged += (_, _) =>
        {
            if (Icons.SelectedItem is Choice choice)
            {
                string next = GuestGarage.DefaultCategory(choice.Shape);
                if (previousDefault == null || Category.Text == previousDefault) Category.Text = next;
                previousDefault = next;
            }
            Validate();
        };
        Category.TextChanged += (_, _) => Validate();
        Icons.SelectedIndex = 0;
        Loaded += (_, _) => Icons.Focus();
    }

    private void Validate()
    {
        var valid = GuestGarage.ValidCategory(Category.Text);
        Count.Text = $"{Encoding.UTF8.GetByteCount(Category.Text)} / 31 bytes";
        Hint.Foreground = (Brush)FindResource(valid ? "Muted" : "Warning");
        Hint.Text = valid
            ? T("Gelijke categorieën groeperen voertuigen. Pas kleuren aan in src/main.cpp.",
                "Matching categories group vehicles across mods. Edit colours in src/main.cpp.")
            : T("Vul 1–31 UTF-8-bytes in. Vermijd &, stuurtekens en spaties aan de randen.",
                "Enter 1–31 UTF-8 bytes. Avoid &, control characters and surrounding spaces.");
        Create.IsEnabled = valid && Icons.SelectedItem != null;
    }

    private void CreateClick(object sender, RoutedEventArgs args) => DialogResult = true;

    // The same ordered triangle fans as the C++ helper, embedded at build time.
    // The editor never evaluates or reads a project-provided C++ header.
    private static Dictionary<string, DrawingImage> ReadArtwork()
    {
        using var stream = typeof(GarageCardWindow).Assembly.GetManifestResourceStream("SlyForge.GarageArt")
            ?? throw new InvalidDataException("Missing garage artwork.");
        using var reader = new StreamReader(stream);
        var icons = new Dictionary<string, DrawingImage>();
        string? shape = null;
        var drawing = new DrawingGroup();
        const string start = "SLY_GARAGE_SHAPE(", layer = "SLY_GARAGE_LAYER(";
        while (reader.ReadLine() is { } line)
        {
            if (line.StartsWith(start, StringComparison.Ordinal))
            {
                shape = line[start.Length..^1];
                drawing = new DrawingGroup();
                drawing.Children.Add(new GeometryDrawing(Brushes.Transparent, null,
                    new RectangleGeometry(new Rect(-36,-34,72,68))));
            }
            else if (line.StartsWith(layer, StringComparison.Ordinal))
            {
                string[] fields = line[layer.Length..^1].Split(',', StringSplitOptions.TrimEntries);
                uint rgba = fields[0] switch
                {
                    "paint" => 0x228fa5ff, "accent" => 0xf3bd59ff, _ => Convert.ToUInt32(fields[0], 16)
                };
                var brush = new SolidColorBrush(Color.FromArgb((byte)rgba, (byte)(rgba >> 24),
                    (byte)(rgba >> 16), (byte)(rgba >> 8)));
                var points = fields.Skip(1).Select(value => int.Parse(value, CultureInfo.InvariantCulture)).ToArray();
                var geometry = new StreamGeometry { FillRule = FillRule.Nonzero };
                using (var ctx = geometry.Open())
                {
                    for (int i = 4; i < points.Length; i += 2)
                    {
                        ctx.BeginFigure(new Point(points[0],points[1]), true, true);
                        ctx.LineTo(new Point(points[i-2],points[i-1]), false, false);
                        ctx.LineTo(new Point(points[i],points[i+1]), false, false);
                    }
                }
                drawing.Children.Add(new GeometryDrawing(brush, null, geometry));
            }
            else if (line == "SLY_GARAGE_END" && shape != null)
            {
                var image = new DrawingImage(drawing);
                image.Freeze();
                icons.Add(shape, image);
                shape = null;
            }
        }
        return icons;
    }
}
