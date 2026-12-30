using System.IO;
using System.Windows;
using System.Windows.Automation;
using System.Windows.Controls;
using System.Windows.Input;
using System.Windows.Media;
using System.Windows.Media.Media3D;
using System.Windows.Media.Imaging;

namespace SlySdk.Native;

internal partial class ModGalleryHeader : UserControl
{
    internal ModGalleryHeader(Func<string, string, string> t)
    {
        InitializeComponent();
        Heading.Text = t("Maak je eigen mod", "Build your own mod");
        Explanation.Text = t("Kies hieronder een project met broncode of begin zonder voorbeeld.",
            "Choose a project with source below, or start without a sample.");
        BlankTitle.Text = t("Leeg C++-project", "Blank C++ project");
        Blank.ToolTip = t("Start met de SDK en lege callbacks, zonder voorbeeldcode of modellen.",
            "Start with the SDK and empty callbacks, without sample logic or models.");
        Shader.ToolTip = t("Open Shader Studio voor GLSL.", "Open Shader Studio for GLSL.");
        AutomationProperties.SetName(Blank, BlankTitle.Text);
        AutomationProperties.SetName(Shader, "Shader Studio");
        SizeChanged += (_, e) =>
        {
            bool compact = e.NewSize.Width < 790;
            Intro.Visibility = compact ? Visibility.Collapsed : Visibility.Visible;
            Grid.SetColumn(Launchers, compact ? 0 : 1);
            Launchers.Width = compact ? double.NaN : Math.Min(e.NewSize.Width * .52, FontSize * 28);
        };
    }
}

// The game catalog shares the chooser. Only the Project -> Mod Examples route
// opts into this header, the source categories and the extra inspector fields.
public partial class BeginnerExamplesWindow
{
    internal string? GalleryAction { get; private set; }

    internal ModGalleryHeader AddGalleryHeader()
    {
        var root = (Grid)Content;
        var banner = new ModGalleryHeader(t);
        foreach (UIElement child in root.Children) Grid.SetRow(child, Grid.GetRow(child) + 1);
        root.RowDefinitions.Insert(0, new RowDefinition { Height = GridLength.Auto });
        root.Children.Add(banner);
        Examples.ItemTemplate = (DataTemplate)banner.Resources["ModProjectRow"];
        Examples.HorizontalContentAlignment = HorizontalAlignment.Stretch;
        ScrollViewer.SetHorizontalScrollBarVisibility(Examples, ScrollBarVisibility.Disabled);
        ScrollViewer.SetHorizontalScrollBarVisibility(Categories, ScrollBarVisibility.Disabled);
        Footer.Text = t("Je kiest de doelmap zelf. Bestaande bestanden blijven behouden.",
            "You choose the destination. Existing files are preserved.");
        AutomationProperties.SetAutomationId(Examples, "ModExamplesResults");
        AutomationProperties.SetAutomationId(Create, "ModExamplesCreate");
        AutomationProperties.SetAutomationId(Search, "ModExamplesSearch");
        banner.Blank.Click += (_, _) => Launch("blank-sdk");
        banner.Shader.Click += (_, _) => Launch("shader-studio");
        return banner;

        void Launch(string command)
        {
            GalleryAction = command;
            DialogResult = true;
        }
    }
}

public partial class MainWindow
{
    private static ObjectSamples.Spec? ExampleObject(string key) =>
        ObjectSamples.All.FirstOrDefault(spec => key == "sdk." + spec.Kind);

    private static bool IndependentExample(string key) =>
        key is "newGuest" or "newUiWorkshopGuest" or "newCameraGuest" || ExampleObject(key) != null;

    private IEnumerable<ExampleCard> IndependentObjectCards(string category, string source)
    {
        foreach (var spec in ObjectSamples.All)
        {
            var title = spec.Kind switch
            {
                "ability" => T("Draagbare ventilator", "Wearable fan"),
                "rc-car" => T("RC-auto met achtervleugel", "RC car with rear wing"),
                "dump-truck" => T("Kiepwagen", "Tipper truck"),
                "biplane" => T("Dubbeldekker", "Biplane"),
                "rc-helicopter" => T("Helikopter", "Helicopter"),
                "ship" => T("Boot met roer", "Boat with rudder"),
                _ => spec.Title
            };
            var test = spec.Kind switch
            {
                "ability" => T("Testwereld · houd de aan L1 gekoppelde actie ingedrukt. Controleer het stijgen en de draaiende ventilator.",
                    "Test World · hold the action mapped to L1. Check lift and fan rotation."),
                "ship" => T("Kies de waterproef. Stuur links of rechts, vaar vooruit met Kruis en achteruit met Vierkant.",
                    "Use the water test. Steer left or right, move forward with Cross and reverse with Square."),
                "biplane" or "rc-helicopter" => T("Kies de luchtproef. Gebruik Kruis en Vierkant voor de snelheid, R2 en L2 voor de hoogte.",
                    "Use the flight test. Adjust speed with Cross and Square, altitude with R2 and L2."),
                _ => T("Open in de testwereld de garage. Plaats het voertuig, stap in en controleer de besturing.",
                    "Open the garage in Test World. Spawn the vehicle, get in and check the controls.")
            };
            var first = T($"Bewerk de {spec.PartNl} in Modelbouwer. Volg de invoer in src/main.cpp en de beweging in src/object_control.cpp.",
                $"Edit the {spec.Part} in Model Builder. Follow input in src/main.cpp and movement in src/object_control.cpp.");
            if (spec.Free) first += T(" De route staat in src/pilot.cpp.", " The route is in src/pilot.cpp.");
            yield return new ExampleCard("sdk." + spec.Kind, title, category,
                (Geometry)FindResource(spec.Ability ? "BuildIcon" : spec.Kind == "ship" ? "WaterIcon" : "MeshIcon"),
                "C++ · GLB", source, $"C++ · WASM   /   {spec.Title}   /   PAL + USA",
                T(spec.SummaryNl, spec.Summary), first, test,
                T("De SDK maakt de C++-bron, het model en de instellingen in een nieuwe map. Geen invoerpakket nodig.",
                    "The SDK creates the C++ source, model and settings in a new folder. No input package needed."),
                T("Eigen project maken…", "Create my project…"), true, null);
        }
    }

    private void ConfigureModGallery(BeginnerExamplesWindow dialog)
    {
        dialog.AddGalleryHeader();
        var body = (StackPanel)dialog.DetailScroll.Content;
        var source = new TextBlock { TextWrapping = TextWrapping.Wrap, FontWeight = FontWeights.SemiBold,
            Foreground = (Brush)FindResource("Good"), Margin = new Thickness(0, 0, 0, 5) };
        AutomationProperties.SetAutomationId(source, "ModExampleType");
        body.Children.Insert(0, source);
        var preview = new Border
        {
            Background = (Brush)FindResource("Input"), CornerRadius = new CornerRadius(5),
            Padding = new Thickness(10, 8, 10, 8), Margin = new Thickness(0, 0, 0, 10)
        };
        AutomationProperties.SetAutomationId(preview, "ModExamplePreview");
        body.Children.Insert(body.Children.IndexOf(dialog.PreviewArea), preview);
        var export = new TextBlock { TextWrapping = TextWrapping.Wrap, Margin = new Thickness(0, 10, 0, 3),
            Foreground = (Brush)FindResource("AccentHover") };
        body.Children.Add(export);
        AutomationProperties.SetAutomationId(export, "ModExampleExport");
        var viewport = dialog.PreviewModel;
        double previous = 0;
        viewport.MouseLeftButtonDown += (_, e) =>
        {
            previous = e.GetPosition(viewport).X;
            viewport.CaptureMouse();
        };
        viewport.MouseLeftButtonUp += (_, _) => viewport.ReleaseMouseCapture();
        viewport.MouseMove += (_, e) =>
        {
            if (!viewport.IsMouseCaptured || viewport.Tag is not AxisAngleRotation3D turn) return;
            var x = e.GetPosition(viewport).X;
            turn.Angle += (x - previous) * .8;
            previous = x;
        };
        dialog.PreviewArea.ToolTip = T("Sleep om het model te draaien", "Drag to rotate the model");
        dialog.PreviewArea.SizeChanged += (_, _) => FitPreview();
        dialog.Examples.SelectionChanged += (_, _) => ShowPreview();
        ShowPreview();

        void FitPreview()
        {
            if (viewport.Camera is OrthographicCamera camera && dialog.PreviewArea.Tag is double diagonal)
                camera.Width = diagonal * 1.1 * Math.Max(1, dialog.PreviewArea.ActualWidth / Math.Max(1, dialog.PreviewArea.ActualHeight));
        }

        void ShowPreview()
        {
            dialog.PreviewArea.Visibility = Visibility.Collapsed;
            dialog.SampleNotice.Visibility = Visibility.Collapsed;
            viewport.Children.Clear();
            viewport.Tag = null;
            preview.Visibility = Visibility.Collapsed;
            preview.Child = null;
            if (dialog.Examples.SelectedItem is not ExampleCard card) return;
            bool independent = IndependentExample(card.Key);
            source.Text = card.Source;
            source.Foreground = (Brush)FindResource(!card.Available ? "Warning" : independent ? "Good" : "AccentHover");
            dialog.Result.Text = independent ? T("Controle in het spel", "What to test") : T("Resultaat", "Result");
            export.Visibility = independent ? Visibility.Visible : Visibility.Collapsed;
            export.Text = ShortcutTip(
                "Bewaar de hele projectmap. Bouw met Ctrl+Shift+B. Het speelbare .sly3mod-pakket staat in dist. Kies PAL of USA, controleer de rechten en test met F5.",
                "Keep the whole project folder. Build with Ctrl+Shift+B. The playable .sly3mod package is in dist. Choose PAL or USA, review permissions and test with F5.");
            if (independent)
            {
                dialog.SampleNotice.Text = T("Eigen naam en mod-ID · speldata alleen nodig voor de speeltest.",
                    "Your own name and mod ID · game data needed only for playtesting.");
                dialog.SampleNotice.Visibility = Visibility.Visible;
            }
            try
            {
                if (ExampleObject(card.Key) is { } spec)
                    RenderModel(SampleObjectModels.Create(spec.Kind, spec.Title).BuildGlb());
                else if (card.Key is "custom" or "model-project" or "replace-model")
                    RenderModel(BeginnerHarborDoor().BuildGlb());
                else if (card.Key is "textures" or "material-preview")
                {
                    using var bytes = new MemoryStream(CreateBeginnerTilePng());
                    var tile = new BitmapImage();
                    tile.BeginInit(); tile.StreamSource = bytes; tile.CacheOption = BitmapCacheOption.OnLoad; tile.EndInit();
                    preview.Child = new Image { Source = tile, Height = 108, Stretch = Stretch.Uniform };
                }
                else if (independent)
                {
                    var path = card.Key == "newGuest" ? "src/message.cpp" : GuestWorkspace.CppMain;
                    var text = GuestWorkspace.CreateStarter("Preview", author: "SlyForge",
                        speedCamera: card.Key == "newCameraGuest", uiWorkshop: card.Key == "newUiWorkshopGuest").ReadText(path);
                    var lines = text.ReplaceLineEndings("\n").Split('\n').Where(s => s.Length > 0 && !s.StartsWith("//", StringComparison.Ordinal));
                    Code(path, string.Join("\n", lines.Take(card.Key == "newUiWorkshopGuest" ? 8 : 6)));
                }
                else if (card.Key == "lua") Code(SafeHouseLuaMods.ProjectSource, SafeHouseLuaMods.StarterSource);
                else if (card.Key == "hud")
                    Code(SafeHouseLuaMods.ProjectSource, SafeHouseHudMessage.CreateSource("v_canal", "The canal watch is on duty. Stay above the water."));
                if (preview.Child != null) preview.Visibility = Visibility.Visible;
            }
            catch (Exception issue) when (issue is IOException or ArgumentException or InvalidDataException or InvalidOperationException)
            {
                dialog.SampleNotice.Text = T("Voorbeeld niet beschikbaar. ", "Preview unavailable. ") + issue.Message;
                dialog.SampleNotice.Visibility = Visibility.Visible;
            }
        }

        void Code(string path, string bodyText)
        {
            var content = new StackPanel();
            content.Children.Add(new TextBlock { Text = path, TextWrapping = TextWrapping.Wrap,
                Foreground = (Brush)FindResource("AccentHover"), FontWeight = FontWeights.SemiBold });
            content.Children.Add(new TextBlock { Text = bodyText, TextWrapping = TextWrapping.Wrap,
                FontFamily = CodeEditor.FontFamily, Margin = new Thickness(0, 5, 0, 0) });
            preview.Child = content;
        }

        void RenderModel(byte[] glb)
        {
            var model = new Model3DGroup();
            foreach (var part in GltfModels.Read(glb))
            {
                var material = new DiffuseMaterial(CreateSurfaceBrush(part));
                model.Children.Add(new GeometryModel3D(part.Geometry, material) { BackMaterial = material });
            }
            var b = model.Bounds;
            if (b.IsEmpty) throw new InvalidDataException(T("Geen zichtbare delen.", "No visible parts."));
            var center = new Point3D(b.X + b.SizeX * .5, b.Y + b.SizeY * .5, b.Z + b.SizeZ * .5);
            double distance = Math.Max(.05, new Vector3D(b.SizeX, b.SizeY, b.SizeZ).Length);
            var turn = new AxisAngleRotation3D(new Vector3D(0, 1, 0), 15);
            model.Transform = new RotateTransform3D(turn, center);
            var scene = new Model3DGroup();
            scene.Children.Add(model);
            scene.Children.Add(new AmbientLight(Color.FromRgb(164, 174, 193)));
            scene.Children.Add(new DirectionalLight(Colors.Wheat, new Vector3D(-3, -6, -3)));
            var eye = new Vector3D(-1, .52, 1);
            eye.Normalize();
            viewport.Camera = new OrthographicCamera(center + eye * (distance * 2), -eye, new Vector3D(0, 1, 0), distance)
                { NearPlaneDistance = .001, FarPlaneDistance = distance * 5 };
            viewport.Tag = turn;
            viewport.Children.Add(new ModelVisual3D { Content = scene });
            dialog.PreviewArea.Tag = distance;
            dialog.PreviewArea.Visibility = Visibility.Visible;
            FitPreview();
        }
    }
}
