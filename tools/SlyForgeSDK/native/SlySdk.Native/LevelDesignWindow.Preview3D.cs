using System.Windows;
using System.Windows.Automation;
using System.Windows.Controls;
using System.Windows.Input;
using System.Windows.Media.Media3D;

namespace SlySdk.Native;

internal sealed partial class LevelDesignWindow
{
    private LevelDesignScene? scene3D;
    private byte[]? renderedDesign;
    private byte[]? renderedEnvironment;
    private System.Windows.Media.Brush? originalSky;
    private Point3D viewCentre;
    private double yaw, pitch, cameraRange;
    private bool fitted;
    private Point lastPointer;
    private MouseButton? dragButton;
    private bool InPreview => ViewArea.Visibility == Visibility.Visible;
    private const double Radians = Math.PI / 180;
    private double HalfAngle => Math.Tan(WorldCamera.FieldOfView * Radians * .5);

    private void InitPreview3D()
    {
        originalSky=OrbitPad.Background;
        Open3D.Content = T("3D-beeld","3D view");
        Open3D.ToolTip = T("Bekijk de kaart in 3D (F4)","Preview the map in 3D (F4)");
        ReturnMap.Content = T("← Kaart bewerken","← Edit map");
        ReturnMap.ToolTip = "Esc / F4";
        MarkTool(ReturnMap,true);
        FitScene.Content = T("Overzicht","Fit map");
        FitScene.ToolTip = T("Hele kaart tonen (Home)","Show the whole map (Home)");
        FocusSpawn.Content = T("Startpunt","Spawn");
        FocusSpawn.ToolTip = T("Inzoomen op het startpunt","Zoom to the spawn point");
        DisplayPins.Content = T("Markeringen","Markers");
        DisplayPaths.Content = T("Routes","Patrols");
        EmptyPreviewHint.Text = T("Teken land op de kaart om de eerste vloer te zien.",
            "Draw land on the map to see the first platform.");
        AutomationProperties.SetName(OrbitPad,T("3D-voorbeeld","3D preview"));
        static void SetHint(Button button,string title)
        {
            button.ToolTip = title;
            AutomationProperties.SetName(button,title);
        }
        SetHint(OrbitLeft,T("Links draaien (←)","Turn left (←)"));
        SetHint(OrbitRight,T("Rechts draaien (→)","Turn right (→)"));
        SetHint(Farther,T("Uitzoomen (−)","Zoom out (−)"));
        SetHint(Closer,T("Inzoomen (+)","Zoom in (+)"));
        Open3D.Click += (_,_) => Toggle3D();
        ReturnMap.Click += (_,_) => Toggle3D();
        FitScene.Click += (_,_) => ResetView3D();
        FocusSpawn.Click += (_,_) =>
        {
            if (design.Spawn is not { } spawn) return;
            viewCentre = LevelDesignScene.Centre(spawn);
            yaw = 0;
            pitch = 30;
            fitted = false;
            cameraRange = 24;
            UpdateCamera3D();
        };
        OrbitLeft.Click += (_,_) => Turn3D(-30,0);
        OrbitRight.Click += (_,_) => Turn3D(30,0);
        Closer.Click += (_,_) => Zoom3D(.8);
        Farther.Click += (_,_) => Zoom3D(1.25);
        DisplayPins.Click += (_,_) => ShowMarkers3D();
        DisplayPaths.Click += (_,_) => ShowMarkers3D();
        OrbitPad.SizeChanged += (_,_) => { if (InPreview && scene3D != null) UpdateCamera3D(); };
        OrbitPad.MouseDown += (_,e) =>
        {
            if (e.ChangedButton is not (MouseButton.Left or MouseButton.Right or MouseButton.Middle)) return;
            e.Handled = true;
            OrbitPad.Focus();
            if (!OrbitPad.CaptureMouse()) return;
            lastPointer = e.GetPosition(OrbitPad);
            dragButton = e.ChangedButton;
            OrbitPad.Cursor = dragButton == MouseButton.Left ? Cursors.SizeAll : Cursors.ScrollAll;
        };
        OrbitPad.MouseMove += (_,e) =>
        {
            if (dragButton == null || !OrbitPad.IsMouseCaptured) return;
            Point current = e.GetPosition(OrbitPad);
            Vector delta = current - lastPointer;
            lastPointer = current;
            if (dragButton == MouseButton.Left) Turn3D(-delta.X*.35,delta.Y*.3);
            else MoveCentre3D(delta);
        };
        OrbitPad.MouseUp += (_,e) => { if (dragButton == e.ChangedButton) OrbitPad.ReleaseMouseCapture(); };
        OrbitPad.LostMouseCapture += (_,_) => { dragButton=null; OrbitPad.Cursor=Cursors.Hand; };
        OrbitPad.MouseWheel += (_,e) => { Zoom3D(Math.Pow(.82,e.Delta/120.0)); e.Handled=true; };
    }

    private bool PreviewKey3D(KeyEventArgs e)
    {
        if (Keyboard.Modifiers != ModifierKeys.None) return false;
        if (e.Key == Key.F4 || (InPreview && e.Key == Key.Escape))
        {
            if (!e.IsRepeat) Toggle3D();
        }
        else if (!InPreview) return false;
        else switch (e.Key)
        {
            case Key.Left: Turn3D(-10,0); break;
            case Key.Right: Turn3D(10,0); break;
            case Key.Up: Turn3D(0,5); break;
            case Key.Down: Turn3D(0,-5); break;
            case Key.Home: ResetView3D(); break;
            case Key.Add: case Key.OemPlus: Zoom3D(.8); break;
            case Key.Subtract: case Key.OemMinus: Zoom3D(1.25); break;
            default: return false;
        }
        e.Handled=true;
        return true;
    }

    private void Toggle3D()
    {
        EndStroke();
        if (OrbitPad.IsMouseCaptured) OrbitPad.ReleaseMouseCapture();
        bool show = !InPreview;
        EditTools.Visibility = show ? Visibility.Collapsed : Visibility.Visible;
        EditArea.Visibility = show ? Visibility.Hidden : Visibility.Visible;
        ViewArea.Visibility = ViewTools.Visibility = show ? Visibility.Visible : Visibility.Collapsed;
        if (!show)
        {
            board.Focus();
            Status(NpcMode ? npcHint.Text : ToolHint.Text);
            return;
        }
        ViewArea.UpdateLayout();
        OrbitPad.Focus();
        Status(T("Sleep om te draaien. Rechts slepen verschuift de kaart. Zoom met het wiel. Esc gaat terug.",
            "Drag to rotate. Right-drag to pan. Scroll to zoom. Esc returns to the map."));
        RefreshPreview3D();
    }

    private void RefreshPreview3D()
    {
        byte[] current = design.Encode();
        bool newLayout=scene3D == null || !current.AsSpan().SequenceEqual(renderedDesign);
        if (newLayout || !LevelAtmosphere.Same(environment,renderedEnvironment))
        {
            scene3D = LevelDesignScene.Build(design,environment);
            renderedDesign = current;
            renderedEnvironment = environment;
            OrbitPad.Background=environment==null ? originalSky :
                AtmosphereSample.Sky(System.Text.Json.Nodes.JsonNode.Parse(environment)!.AsObject());
            TerrainVisual.Content = scene3D.Ground;
            SceneCaption.Text = T("3D-voorbeeld","3D preview") + "  ·  128 × 128 m";
            int crates = design.Land.Sum(r => r.Count(c => c == 'X'));
            CrateCaption.Text = T($"Kisten  {crates}",$"Crates  {crates}");
            EmptyPreview.Visibility = design.Spawn == null ? Visibility.Visible : Visibility.Collapsed;
            FocusSpawn.IsEnabled = design.Spawn != null;
            DisplayPins.IsEnabled = design.Spawn != null;
            DisplayPaths.IsEnabled = design.Npcs.Any(n => n.Route.Count != 0);
            if (newLayout) ResetView3D();
        }
        ShowMarkers3D();
        UpdateCamera3D();
    }

    private void ShowMarkers3D()
    {
        if (scene3D == null) return;
        bool pins = DisplayPins.IsChecked == true;
        PinVisual.Content = pins ? scene3D.Markers : null;
        RouteVisual.Content = DisplayPaths.IsChecked == true ? scene3D.Paths : null;
        SpawnCaption.Text = T("◆ Startpunt","◆ Spawn");
        SpawnCaption.Visibility = pins && design.Spawn != null ? Visibility.Visible : Visibility.Collapsed;
        Label(GuardCaption,"guard","■ Dobermann");
        Label(EndoCaption,"endo","▲ Endo");
        Label(EctoCaption,"ecto","● Ecto");
        void Label(TextBlock label,string kind,string name)
        {
            int count = design.Npcs.Count(n => n.Kind == kind);
            label.Text = $"{name}  {count}";
            label.Visibility = count > 0 && (pins || RouteVisual.Content != null) ? Visibility.Visible : Visibility.Collapsed;
        }
    }

    private void ResetView3D()
    {
        if (scene3D == null) return;
        var bounds = scene3D.PlayArea;
        viewCentre = new(bounds.X + bounds.SizeX/2,0,bounds.Z + bounds.SizeZ/2);
        yaw = -24;
        pitch = 54;
        fitted = true;
        UpdateCamera3D();
    }

    private void Zoom3D(double factor)
    {
        fitted = false;
        cameraRange = Math.Clamp(cameraRange*factor,4,1250);
        UpdateCamera3D();
    }

    private void Turn3D(double horizontal,double vertical)
    {
        yaw = (yaw+horizontal)%360;
        pitch = Math.Clamp(pitch+vertical,10,88);
        UpdateCamera3D();
    }

    private void MoveCentre3D(Vector delta)
    {
        fitted = false;
        double scale = 2*cameraRange*HalfAngle/Math.Max(WorldView.ActualWidth,1);
        double lateral = -delta.X*scale, depth = -delta.Y*scale/Math.Sin(pitch*Radians);
        double sin = Math.Sin(yaw*Radians), cos = Math.Cos(yaw*Radians);
        viewCentre.X = Math.Clamp(viewCentre.X+lateral*cos+depth*sin,-65,63);
        viewCentre.Z = Math.Clamp(viewCentre.Z-lateral*sin+depth*cos,-65,63);
        UpdateCamera3D();
    }

    private void UpdateCamera3D()
    {
        if (scene3D == null || WorldView.ActualHeight < 1 || WorldView.ActualWidth < 1) return;
        double sin = Math.Sin(yaw*Radians), cos = Math.Cos(yaw*Radians);
        double height = Math.Sin(pitch*Radians), radius = Math.Cos(pitch*Radians);
        Vector3D back = new(sin*radius,height,cos*radius);
        Vector3D right = new(cos,0,-sin);
        var up = Vector3D.CrossProduct(back,right);
        if (fitted)
        {
            // PerspectiveCamera.FieldOfView is horizontal. Project all eight
            // corners so portrait and wide views both include every island.
            var bounds = scene3D.PlayArea;
            double aspect = WorldView.ActualWidth/WorldView.ActualHeight;
            cameraRange = 14;
            for (int i=0; i<8; i++)
            {
                var corner = new Point3D(bounds.X + ((i&1)==0 ? 0 : bounds.SizeX),
                    bounds.Y + ((i&2)==0 ? 0 : bounds.SizeY),bounds.Z + ((i&4)==0 ? 0 : bounds.SizeZ));
                var offset = corner - viewCentre;
                double width = Math.Abs(Vector3D.DotProduct(offset,right));
                double altitude = Math.Abs(Vector3D.DotProduct(offset,up));
                double required = Math.Max(width,altitude*aspect)*1.09/HalfAngle + Vector3D.DotProduct(offset,back);
                cameraRange = Math.Max(cameraRange,required);
            }
        }
        WorldCamera.Position = viewCentre + back*cameraRange;
        WorldCamera.LookDirection = -back;
        WorldCamera.UpDirection = up;
        Closer.IsEnabled = cameraRange > 4;
        Farther.IsEnabled = cameraRange < 1250;
    }
}
