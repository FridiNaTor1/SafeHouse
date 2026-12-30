using System.Globalization;
using System.IO;
using System.Windows;
using System.Windows.Automation;
using System.Windows.Controls;
using System.Windows.Controls.Primitives;
using System.Windows.Media;
using System.Windows.Media.Media3D;
using HelixToolkit.Wpf;

namespace SlySdk.Native;

public partial class MainWindow
{
    private byte[]? EditMeshNodes(string asset, byte[] model, MeshNode[] nodes)
    {
        var parts = GltfModels.Read(model);
        var visual = Render(parts, null, Matrix3D.Identity);
        var objects = parts.Select((p, i) => (p.NodeOrdinal, Shape: visual.Children[i])).ToLookup(x => x.NodeOrdinal, x => x.Shape);
        var poses = nodes.Select(n => n.Original).ToArray();
        var panel = NewFormPanel();
        var window = ValueFormWindow(this, T("Model bewerken", "Edit model") + " · " + Path.GetFileName(asset), panel, 870, 545);
        window.MinWidth = 640;
        window.MinHeight = 410;
        window.Name = "RigidMeshEditor";
        ValueFormFooter(panel, T("Toepassen", "Apply"), out var save, out var status);
        save.Name = "ApplyMesh";
        save.IsEnabled = false;
        panel.Children.Add(FormHeading(Path.GetFileName(asset), T(
            "Klik op een los onderdeel of kies het in de lijst. Pas de positie, lokale draaiing en schaal aan.",
            "Click a rigid part or select it from the list. Adjust its position, local rotation and scale.")));
        var form = new StackPanel { Margin = new Thickness(0, 0, 10, 0) };
        var side = new ScrollViewer { Width = 318, Content = form, VerticalScrollBarVisibility = ScrollBarVisibility.Auto };
        DockPanel.SetDock(side, Dock.Left);
        panel.Children.Add(side);
        var view = new HelixViewport3D
        {
            Background = (Brush)FindResource("Viewport"), ModelUpDirection = new Vector3D(0, 1, 0),
            Camera = new PerspectiveCamera(new Point3D(4,3.5,6), new Vector3D(-4,-3,-6), new Vector3D(0,1,0), 52)
        };
        view.Children.Add(new ModelVisual3D { Content = new AmbientLight(Color.FromRgb(155,155,175)) });
        view.Children.Add(new ModelVisual3D { Content = new DirectionalLight(Colors.White, new Vector3D(-3,-5,-4)) });
        view.Children.Add(new ModelVisual3D { Content = visual });
        var highlight = new BoundingBoxVisual3D { Fill = Brushes.Plum };
        view.Children.Add(highlight);
        panel.Children.Add(view);
        void Frame()
        {
            if (visual.Bounds is not { IsEmpty: false } b) return;
            var margin = .08 * Math.Max(.001, Math.Max(b.SizeX, Math.Max(b.SizeY, b.SizeZ)));
            view.ZoomExtents(new Rect3D(b.X - margin, b.Y - margin, b.Z - margin, b.SizeX + 2 * margin,
                b.SizeY + 2 * margin, b.SizeZ + 2 * margin), 0);
        }
        window.Loaded += (_, _) => Frame();

        var partLabel = T("Onderdeel", "Part");
        form.Children.Add(new TextBlock { Text = partLabel, FontWeight = FontWeights.SemiBold });
        var select = new ComboBox { Name = "MeshParts", ItemsSource = nodes.Select(n => n.Name).ToArray(), Margin = new Thickness(0,4,0,4) };
        AutomationProperties.SetName(select, partLabel);
        form.Children.Add(select);
        var position = Fields("Position", T("Positie (m)", "Position (m)"));
        var rotation = Fields("Rotation", T("Extra draaiing (°)", "Additional rotation (°)"));
        var scale = Fields("Scale", T("Schaal", "Scale"));
        var buttons = new WrapPanel { Margin = new Thickness(0,12,0,0) };
        var reset = new Button { Content = T("Herstel onderdeel", "Reset part"), Margin = new Thickness(0,0,5,4) };
        var frame = new Button { Content = T("Alles tonen", "Fit all") };
        buttons.Children.Add(reset);
        buttons.Children.Add(frame);
        form.Children.Add(buttons);
        frame.Click += (_, _) => Frame();
        view.MouseLeftButtonUp += (_, e) =>
        {
            if (!select.IsEnabled) return;
            VisualTreeHelper.HitTest(view.Viewport, null, hit =>
            {
                if (hit is not RayMeshGeometry3DHitTestResult ray) return HitTestResultBehavior.Continue;
                var part = visual.Children.IndexOf(ray.ModelHit);
                if (part < 0) return HitTestResultBehavior.Continue;
                var index = Array.FindIndex(nodes, node => node.Index == parts[part].NodeOrdinal);
                if (index >= 0) select.SelectedIndex = index;
                return HitTestResultBehavior.Stop;
            }, new PointHitTestParameters(e.GetPosition(view.Viewport)));
        };

        bool loading = false;
        foreach (var field in position.Concat(rotation).Concat(scale))
            field.TextChanged += (_, _) => { if (!loading) Update(); };
        select.SelectionChanged += (_, _) => Load();
        select.SelectedIndex = 0;
        reset.Click += (_, _) =>
        {
            var index = select.SelectedIndex;
            poses[index] = nodes[index].Original;
            Load();
            Update();
        };

        byte[]? result = null;
        save.Click += (_, _) =>
        {
            try
            {
                var bytes = WriteMeshNodes(model, nodes, poses);
                ValidateMeshEdit(asset, bytes);
                result = bytes;
                window.DialogResult = true;
            }
            catch (Exception issue) when (issue is InvalidDataException or IOException or ArgumentException)
            {
                status.Text = issue.Message;
            }
        };
        return window.ShowDialog() == true ? result : null;

        TextBox[] Fields(string id, string label)
        {
            form.Children.Add(new TextBlock { Text = label, Margin = new Thickness(0,8,0,4), FontWeight = FontWeights.SemiBold });
            var strip = new UniformGrid { Columns = 3 };
            form.Children.Add(strip);
            return "XYZ".Select(axis =>
            {
                var cell = new DockPanel { Margin = new Thickness(0,0,4,0) };
                var tag = new TextBlock { Text = axis.ToString(), VerticalAlignment = VerticalAlignment.Center, Margin = new Thickness(0,0,3,0) };
                var field = new TextBox { Name = id + axis };
                AutomationProperties.SetName(field, $"{label} {axis}");
                cell.Children.Add(tag);
                cell.Children.Add(field);
                strip.Children.Add(cell);
                return field;
            }).ToArray();
        }

        void Load()
        {
            loading = true;
            var pose = poses[select.SelectedIndex];
            select.ToolTip = nodes[select.SelectedIndex].Name;
            ShowPoint(position, pose.Position);
            ShowPoint(rotation, pose.Degrees);
            ShowPoint(scale, pose.Scale);
            loading = false;
            MarkPart();
        }

        void MarkPart()
        {
            var box = Rect3D.Empty;
            foreach (var shape in objects[nodes[select.SelectedIndex].Index]) box.Union(shape.Bounds);
            if (box.IsEmpty) return;
            highlight.Diameter = Math.Max(1e-6, Math.Max(box.SizeX, Math.Max(box.SizeY, box.SizeZ)) * .0035);
            highlight.BoundingBox = box;
        }

        void Update()
        {
            var i = select.SelectedIndex;
            var node = nodes[i];
            var pose = new MeshPose(ReadPoint(position), ReadPoint(rotation), ReadPoint(scale));
            if (!ValidMeshVector(pose.Position, false) || !ValidMeshVector(pose.Degrees, false) || !ValidMeshVector(pose.Scale, true))
            {
                save.IsEnabled = select.IsEnabled = false;
                status.Text = T("Positie en draaiing tussen −10000 en 10000, schaal tussen 0,001 en 1000.",
                    "Position and rotation must be between −10000 and 10000, scale between 0.001 and 1000.");
                return;
            }
            // The preview already contains the original node transform.
            var change = node.Matrix(node.Original);
            change.Invert();
            change.Append(node.Matrix(pose));
            foreach (var shape in objects[node.Index]) shape.Transform = new MatrixTransform3D(change);
            MarkPart();
            poses[i] = pose;
            select.IsEnabled = true;
            save.IsEnabled = nodes.Where((n, k) => poses[k] != n.Original).Any();
            status.Text = "";
        }

        static void ShowPoint(TextBox[] fields, ModelBuilderPoint point)
        {
            fields[0].Text = point.X.ToString(CultureInfo.CurrentCulture);
            fields[1].Text = point.Y.ToString(CultureInfo.CurrentCulture);
            fields[2].Text = point.Z.ToString(CultureInfo.CurrentCulture);
        }

        static ModelBuilderPoint ReadPoint(TextBox[] fields)
        {
            static double Value(TextBox field) =>
                double.TryParse(field.Text, NumberStyles.Float, CultureInfo.CurrentCulture, out var n) ||
                double.TryParse(field.Text, NumberStyles.Float, CultureInfo.InvariantCulture, out n) ? n : double.NaN;
            return new(Value(fields[0]), Value(fields[1]), Value(fields[2]));
        }
    }
}
