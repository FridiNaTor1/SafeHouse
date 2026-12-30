using System.Globalization;
using System.Windows;
using System.Windows.Automation;
using System.Windows.Controls;
using System.Windows.Media;
using System.Windows.Shapes;

namespace SlySdk.Native;

internal sealed partial class LevelDesignPicker : Window
{
    private readonly bool dutch;
    private LevelLayout layout;
    internal LevelDesign ChosenDesign { get; private set; } = new();
    internal string TemplateName { get; private set; } = "";
    private string T(string nl, string en) => dutch ? nl : en;

    internal LevelDesignPicker(Window owner, bool nl, bool replace = false)
    {
        dutch = nl;
        InitializeComponent();
        Owner = owner;
        FontSize = owner.FontSize;
        Width = Math.Max(MinWidth,Math.Min(Width,SystemParameters.WorkArea.Width-24));
        Height = Math.Max(MinHeight,Math.Min(Height,SystemParameters.WorkArea.Height-30));
        Title = TitleText.Text = T("Wereld genereren","Generate world");
        IntroText.Text = replace
            ? T("Je vervangt de kaart, kisten en bewakers. Met Ctrl+Z herstel je het vorige ontwerp.",
                "This replaces the map, crates and guards. Ctrl+Z restores the previous design.")
            : T("Maak een apart .slyn-project van 128 × 128 m. Kies een ontwerp of begin zonder land.",
                "Create a separate 128 × 128 m .slyn project. Choose a design or start without land.");
        Islands.Content = T("Eilanden","Islands");
        Canals.Content = T("Grachten","Canals");
        Courtyard.Content = T("Binnenplaats","Courtyard");
        Islands.Click += (_,_) => SelectLayout(LevelLayout.Islands);
        Canals.Click += (_,_) => SelectLayout(LevelLayout.Canals);
        Courtyard.Click += (_,_) => SelectLayout(LevelLayout.Courtyard);
        SeedLabel.Text = T("Startgetal","Seed");
        Shuffle.Content = T("Andere kaart","Shuffle");
        SpawnKey.Text = T("◆ Startpunt","◆ Spawn");
        GuardKey.Text = T("● Bewaker","● Guard");
        CrateKey.Text = T("⊠ Kist","⊠ Crate");
        Generate.Content = replace ? T("Kaart vervangen","Replace map") : T("Project maken…","Create project…");
        Cancel.Content = T("Annuleren","Cancel");
        NewEmpty.Content = T("Lege kaart","Empty map");
        NewWater.Content = T("Leeg waterlevel","Empty water level");
        NewEmpty.ToolTip = T("Teken zelf de grond. Buiten je terrein is er geen vloer.",
            "Draw your terrain. There is no floor beyond it.");
        NewWater.ToolTip = T("Teken eigen eilanden in het water.","Draw your own islands on water.");
        if (replace) NewEmpty.Visibility = NewWater.Visibility = Visibility.Collapsed;
        NewEmpty.Click += (_,_) => Blank(false);
        NewWater.Click += (_,_) => Blank(true);
        Generate.Click += (_,_) => { Tag = ChosenDesign; DialogResult = true; };
        AutomationProperties.SetName(Seed,SeedLabel.Text);
        AutomationProperties.SetName(Guards,T("Bewakers","Guards"));
        AutomationProperties.SetName(Crates,T("Kisten","Crates"));
        AutomationProperties.SetName(PreviewMap,T("Kaartvoorbeeld","Map preview"));
        Guards.Maximum = LevelDesignGenerator.MaxGuards;
        Crates.Maximum = LevelDesignGenerator.MaxCrates;
        Seed.TextChanged += (_,_) => RenderPreview();
        Shuffle.Click += (_,_) => Seed.Text = Random.Shared.Next(1,1_000_000).ToString(CultureInfo.InvariantCulture);
        Guards.ValueChanged += (_,_) => RenderPreview();
        Crates.ValueChanged += (_,_) => RenderPreview();
        SizeChanged += (_,_) => FitOptions();
        SelectLayout(LevelLayout.Islands);
    }

    private void FitOptions()
    {
        bool compact = ActualHeight is > 0 and < 602;
        LayoutName.Visibility = Description.Visibility = compact ? Visibility.Collapsed : Visibility.Visible;
        SeedHint.Visibility = compact && Generate.IsEnabled ? Visibility.Collapsed : Visibility.Visible;
        Seed.ToolTip = SeedHint.Text;
        Seed.Margin = new Thickness(0,0,0,compact && Generate.IsEnabled ? 10 : 0);
        Shuffle.Margin = new Thickness(7,0,0,Seed.Margin.Bottom);
    }

    private void Blank(bool water)
    {
        ChosenDesign = new LevelDesign { Base = water ? "water" : "empty" };
        TemplateName = water ? T("Waterlevel","Water level") : T("Lege kaart","Empty map");
        Tag = water;
        DialogResult = true;
    }

    private void SelectLayout(LevelLayout choice)
    {
        layout = choice;
        foreach (var (button,kind) in new[] { (Islands,LevelLayout.Islands), (Canals,LevelLayout.Canals),
                                              (Courtyard,LevelLayout.Courtyard) })
        {
            button.SetResourceReference(BackgroundProperty,kind == choice ? "Selected" : "Raised");
            button.SetResourceReference(BorderBrushProperty,kind == choice ? "AccentHover" : "Line");
            if (kind == choice) LayoutName.Text = button.Content.ToString();
        }
        Description.Text = choice switch
        {
            LevelLayout.Islands => T("Negen eilanden met smalle landbruggen. Je begint op het zuidelijke eiland.",
                "Nine islands joined by narrow land bridges. Start on the southern island."),
            LevelLayout.Canals => T("Een netwerk van kades en grachten. Bewakers patrouilleren langs het water.",
                "A network of quays and canals. Guards patrol near the water."),
            _ => T("Brede toegangen tot een centraal plein. Buiten de platformen is er geen vloer.",
                "Wide approaches to a central square. There is no floor beyond the platforms.")
        };
        RenderPreview();
    }

    private void RenderPreview()
    {
        int guards = (int)Guards.Value, crates = (int)Crates.Value;
        GuardsLabel.Text = T($"Bewakers met route  ·  {guards}",$"Guards with patrols  ·  {guards}");
        CratesLabel.Text = T($"Kisten  ·  {crates}",$"Crates  ·  {crates}");
        bool valid = int.TryParse(Seed.Text,NumberStyles.None,CultureInfo.InvariantCulture,out int seed);
        Generate.IsEnabled = valid;
        SeedHint.SetResourceReference(TextBlock.ForegroundProperty,valid ? "Muted" : "Warning");
        SeedHint.Text = valid ? T("Hetzelfde getal en dezelfde instellingen geven dezelfde kaart.",
            "The same seed and settings produce the same map.") : T("Vul 0 tot 999999 in.","Enter 0 to 999999.");
        FitOptions();
        if (!valid) return;
        ChosenDesign = LevelDesignGenerator.Create(layout,seed,guards,crates);
        TemplateName = $"{LayoutName.Text} · {seed}";
        var start = ChosenDesign.Spawn!.Value;
        int connected = LevelNpcPaths.Flood(ChosenDesign,start).Count(i => i>=0);
        int walkable = ChosenDesign.CountLand();
        Stats.Text = T($"Beloopbaar  {walkable*4:N0} m²  ·  Start ({start.X}, {start.Y})",
            $"Walkable  {walkable*4:N0} m²  ·  Spawn ({start.X}, {start.Y})");
        Generate.IsEnabled = connected == walkable && ChosenDesign.Npcs.All(n => LevelNpcPaths.CanWalk(ChosenDesign,n));
        Access.Text = Generate.IsEnabled ? T("Alle paden zijn bereikbaar.","All paths are connected.") :
            T("Kies een ander startgetal.","Choose a different seed.");

        PreviewMap.Background = LevelDesignWindow.TerrainBrush(ChosenDesign,false);
        PreviewMap.Children.Clear();
        static Point Center(LevelCell p) => new(12*p.X+6,12*p.Y+6);
        foreach (var npc in ChosenDesign.Npcs)
        {
            var c = Center(new(npc.X,npc.Y));
            var points = new PointCollection { c };
            foreach (var p in npc.Route) points.Add(Center(p));
            PreviewMap.Children.Add(new Polyline { Points = points, Stroke = Brushes.MidnightBlue, StrokeThickness=7 });
            PreviewMap.Children.Add(new Polyline { Points = points, Stroke = Brushes.White,
                StrokeThickness=3, StrokeDashArray=new DoubleCollection { 3,2 } });
            var dot = new Ellipse { Width=22, Height=22, Fill=Brushes.Salmon, Stroke=Brushes.MidnightBlue, StrokeThickness=3 };
            Canvas.SetLeft(dot,c.X-11);
            Canvas.SetTop(dot,c.Y-11);
            PreviewMap.Children.Add(dot);
        }
        var s = Center(start);
        PreviewMap.Children.Add(new Polygon { Points=new PointCollection {
            new(s.X,s.Y-16),new(s.X+16,s.Y),new(s.X,s.Y+16),new(s.X-16,s.Y) },
            Fill=Brushes.Gold, Stroke=Brushes.MidnightBlue, StrokeThickness=3 });
    }
}
