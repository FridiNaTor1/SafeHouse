using System.IO;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Media;
using System.Windows.Media.Media3D;
using System.Windows.Shapes;

namespace SlySdk.Native;

internal partial class QuickStartWindow
{
    private void RefreshPreview()
    {
        Design = null;
        Regenerate.Visibility = Visibility.Collapsed;
        Requirements.Text = T("Je kunt offline ontwerpen. Voor F5 moet Sly 3 gekoppeld zijn.",
            "You can design offline. Connect Sly 3 to playtest with F5.");
        switch (Goal)
        {
            case QuickGoal.World:
                MapPreview();
                break;
            case QuickGoal.Code:
                Preview.Content = CodePreview();
                PreviewNote.Text = Bare ? "src/main.cpp" : "src/message.cpp";
                Next.Text = Bare
                    ? T("Schrijf je eerste regel in sly_mod_init. F5 test je code.", "Write your first line in sly_mod_init. Press F5 to test your code.")
                    : T("Wijzig de tekst tussen aanhalingstekens. Druk op F5 om je bericht in het spel te zien.",
                        "Edit the text in quotes. Press F5 to see your message in the game.");
                Requirements.Text = Bare
                    ? T("Alleen de drie basisfuncties. De standaardmod vermeldt HUD-toegang. Je geeft nu geen toestemming.",
                        "Only the three entry points. The default mod lists HUD access. No permissions are granted here.")
                    : T("Het voorbeeld gebruikt de HUD om tekst te tonen. Je geeft nu geen toestemming.",
                        "The example uses the HUD to display text. No permissions are granted here.");
                break;
            case QuickGoal.Hud:
                var layout = HudLayout.CreateDefault();
                Preview.Content = HudPreview(layout);
                PreviewNote.Text = layout.Name;
                Next.Text = T("Sleep een knop in de ontwerper. Bewaar je menu en test vanuit Studio met F5.",
                    "Drag a button in the designer. Save your menu and press F5 in Studio to test it.");
                Requirements.Text = T("Het voorbeeld tekent een menu en leest knoppen. Je geeft nu geen toestemming.",
                    "This example draws a menu and reads buttons. No permissions are granted here.");
                break;
            case QuickGoal.Vehicle:
                Preview.Content = VehiclePreview();
                PreviewNote.Text = "Canal Coupe";
                Next.Text = T("Selecteer de auto en kies ‘Model bewerken’. Met F5 open je de testwereld.",
                    "Select the car and choose Edit model. Press F5 to open Test World.");
                break;
        }
    }

    private void MapPreview()
    {
        TemplateName = terrain switch
        {
            QuickVariant.Empty => T("Lege kaart", "Empty map"),
            QuickVariant.Water => T("Vlak water", "Flat water"),
            QuickVariant.Canals => T("Grachten", "Canals"),
            QuickVariant.Courtyard => T("Binnenplaats", "Courtyard"),
            _ => T("Eilanden", "Islands")
        };
        Design = terrain switch
        {
            QuickVariant.Empty => new LevelDesign(),
            QuickVariant.Water => new LevelDesign { Base = "water" },
            _ => LevelDesignGenerator.Create(terrain switch {
                QuickVariant.Canals => LevelLayout.Canals, QuickVariant.Courtyard => LevelLayout.Courtyard,
                _ => LevelLayout.Islands }, seed, guards: 3, crates: 8)
        };
        const int unit = 12;
        var canvas = new Canvas
        {
            Width = LevelDesign.Size * unit, Height = LevelDesign.Size * unit,
            Background = LevelDesignWindow.TerrainBrush(Design, Design.Spawn == null)
        };
        if (Design.Spawn is { } start)
        {
            TemplateName += $" · {seed}";
            Regenerate.Visibility = Visibility.Visible;
            PreviewNote.Text = T("Start in goud", "Gold start marker");
            Next.Text = T("Teken extra land of druk meteen op F5. De bewakers volgen al een route.",
                "Draw more land or press F5 right away. Guards already have patrol routes.");
            static Point At(LevelCell p) => new(unit * p.X + 6, unit * p.Y + 6);
            foreach (var npc in Design.Npcs)
            {
                var center = At(new(npc.X,npc.Y));
                var route = new PointCollection { center };
                foreach (var p in npc.Route) route.Add(At(p));
                canvas.Children.Add(new Polyline { Points = route, Stroke = Brushes.White, StrokeThickness = 5, StrokeDashArray = [2,1] });
                var dot = new Ellipse { Width = 25, Height = 25, Fill = Brushes.Salmon, Stroke = Brushes.MidnightBlue, StrokeThickness = 4 };
                Canvas.SetLeft(dot, center.X - 12);
                Canvas.SetTop(dot, center.Y - 12);
                canvas.Children.Add(dot);
            }
            var p0 = At(start);
            canvas.Children.Add(new Polygon {
                Points = [new(p0.X, p0.Y - 26), new(p0.X + 26, p0.Y), new(p0.X, p0.Y + 26), new(p0.X - 26, p0.Y)],
                Fill = Brushes.Gold, Stroke = Brushes.MidnightBlue, StrokeThickness = 5 });
        }
        else
        {
            PreviewNote.Text = TemplateName + "   ·   64 × 64";
            Next.Text = T("Teken eerst land. Op de eerste tegel komt je startpunt. Druk daarna op F5.",
                "Draw land first. The first tile sets your starting point. Then press F5.");
        }
        Preview.Content = new Viewbox { Child = canvas };
    }

    private FrameworkElement CodePreview()
    {
        var lines = new StackPanel { VerticalAlignment = VerticalAlignment.Center, Margin = new(8) };
        if (Bare)
        {
            foreach (var line in MainWindow.BlankCpp.Split('\n')) Line(line, "AccentHover");
        }
        else
        {
            Line("int show_message() {", "AccentHover");
            Line("    return sly::hud::message(", "Text");
            Line("        \"Hello from SlyForge\"", "Good");
            Line("    );", "Text");
            Line("}", "AccentHover");
        }
        return new Viewbox { StretchDirection = StretchDirection.DownOnly, HorizontalAlignment = HorizontalAlignment.Left, Child = lines };
        void Line(string text, string brush) => lines.Children.Add(new TextBlock
        {
            Text = text, FontFamily = new FontFamily("Consolas"), FontSize = 14, Margin = new(0,2,0,2),
            Foreground = (Brush)FindResource(brush)
        });
    }

    private static FrameworkElement HudPreview(HudLayout layout)
    {
        int left = layout.Items.Min(i => i.X) - 8, top = layout.Items.Min(i => i.Y) - 8;
        var canvas = new Canvas { Width = layout.Items.Max(i => i.X+i.Width)-left+8, Height = layout.Items.Max(i => i.Y+i.Height)-top+8 };
        foreach (var item in layout.Items)
        {
            uint rgba = item.Color;
            var paint = new SolidColorBrush(Color.FromArgb((byte)rgba,(byte)(rgba>>24),(byte)(rgba>>16),(byte)(rgba>>8)));
            FrameworkElement shape = item.Kind switch
            {
                HudKind.Label => new TextBlock { Text = HudLayout.PreviewLabel(item.Text), Foreground = paint, FontSize = item.Height },
                HudKind.Button => new Border { Background = paint, CornerRadius = new(6), Width = item.Width, Height = item.Height,
                    Child = new TextBlock { Foreground = Brushes.MidnightBlue, FontWeight = FontWeights.Bold, Text = item.Action == HudAction.Back ? "○" : "×",
                        HorizontalAlignment = HorizontalAlignment.Center, VerticalAlignment = VerticalAlignment.Center }},
                _ => new Rectangle { Width = item.Kind == HudKind.Bar ? item.Width * item.Value / 100.0 : item.Width, Height = item.Height, Fill = paint }
            };
            Canvas.SetLeft(shape, item.X-left);
            Canvas.SetTop(shape, item.Y-top);
            canvas.Children.Add(shape);
        }
        return new Viewbox { Child = canvas };
    }

    // Render only the bundled, editable vehicle. No game, Blender process or world DLL is needed.
    private static FrameworkElement VehiclePreview()
    {
        using var sample = typeof(MainWindow).Assembly.GetManifestResourceStream("SlySdk.VehicleSample.CanalCoupe.json")
            ?? throw new InvalidDataException("Canal Coupe");
        using var data = new MemoryStream();
        sample.CopyTo(data);
        var model = ModelBuilderDocument.Read(data.ToArray());
        var scene = new Model3DGroup();
        foreach (var part in model.Parts)
        {
            var material = new DiffuseMaterial(new SolidColorBrush(ModelBuilderDocument.ReadColor(part.Hex)));
            scene.Children.Add(new GeometryModel3D(ModelBuilderDocument.Mesh(part).Geometry, material) { BackMaterial = material });
        }
        var bounds = scene.Bounds;
        var center = bounds.Location + (Vector3D)bounds.Size * .5;
        var distance = ((Vector3D)bounds.Size).Length;
        var eye = new Vector3D(1,.65,1.3) * distance;
        scene.Children.Add(new AmbientLight(Color.FromRgb(140,145,160)));
        scene.Children.Add(new DirectionalLight(Colors.White, new(-1,-2,-1)));
        var viewport = new Viewport3D { Camera = new OrthographicCamera(center + eye, -eye, new(0,1,0), distance * 1.25) };
        viewport.Children.Add(new ModelVisual3D { Content = scene });
        return new Viewbox { Child = new Grid { Width = 300, Height = 170, Children = { viewport } } };
    }
}
