using System.Text.Json;
using System.Windows;
using System.Windows.Automation;
using System.Windows.Controls;
using System.Windows.Input;
using System.Windows.Media;
using System.Windows.Media.Media3D;

namespace SlySdk.Native;

public partial class MainWindow
{
    // Use the scene editor's own placement matrix, UV mapping and GLB reader.
    // No MainWindow instance, file resolver, live scene or model cache is used.
    internal static (Model3DGroup Geometry, int Count, int Triangles)? AiPreviewScene(ProjectArchive snapshot, bool created)
    {
        if (!snapshot.Entries.TryGetValue(ScenePath, out var sceneBytes) || sceneBytes.Length > 1024 * 1024) return null;
        var objects = JsonSerializer.Deserialize<SceneItem[]>(snapshot.ReadText(ScenePath), SceneJson);
        if (objects is not { Length: > 0 }) return null;
        // model.create appends the new item. Show that model in isolation even
        // when the remainder of an imported scene is too large for this panel.
        if (created) objects = [objects[^1]];
        if (objects.Length > 32) return null;
        var geometry = new Model3DGroup();
        var assets = new Dictionary<string, IReadOnlyList<GltfModels.Part>>(StringComparer.Ordinal);
        int budget = 4 * 1024 * 1024, triangles = 0, primitives = 0;
        foreach (var item in objects)
        {
            if (item?.Place == null || string.IsNullOrEmpty(item.Asset) ||
                !item.Asset.EndsWith(".glb", StringComparison.OrdinalIgnoreCase)) return null;
            if (!assets.TryGetValue(item.Asset, out var parts))
            {
                if (!snapshot.Entries.TryGetValue(item.Asset, out var data) || data.Length > budget ||
                    !data.AsSpan().StartsWith("glTF"u8)) return null;
                budget -= data.Length;
                parts = GltfModels.Read(data);
                assets.Add(item.Asset, parts);
            }
            var instance = new Model3DGroup { Transform = new MatrixTransform3D(Matrix(item.Place)) };
            foreach (var part in parts)
            {
                triangles += part.Triangles;
                if (++primitives > ModelBuilderDocument.MaxPreviewParts || triangles > 120_000) return null;
                var material = new DiffuseMaterial(CreateSurfaceBrush(part));
                instance.Children.Add(new GeometryModel3D(part.Geometry, material) { BackMaterial = material });
            }
            geometry.Children.Add(instance);
        }
        var bounds = geometry.Bounds;
        if (bounds.IsEmpty || triangles == 0 || !double.IsFinite(bounds.X + bounds.Y + bounds.Z)
            || bounds.SizeX + bounds.SizeY + bounds.SizeZ is not (> 0 and < 1e10)) return null;
        geometry.Freeze();
        return (geometry, created ? primitives : objects.Length, triangles);
    }
}

internal sealed partial class StudioAiCanvas
{
    private Page? MeshPage(ProjectArchive snapshot, bool created)
    {
        if (MainWindow.AiPreviewScene(snapshot, created) is not { } scene) return null;
        string count = created
            ? scene.Count == 1 ? T("1 deel", "1 part") : T($"{scene.Count} delen", $"{scene.Count} parts")
            : scene.Count == 1 ? "1 object" : T($"{scene.Count} objecten", $"{scene.Count} objects");
        return new Page(created ? "GLB" : T("Scène", "Scene"),
            count + " · " + T($"{scene.Triangles} driehoeken", $"{scene.Triangles} triangles"),
            () => ModelView(scene.Geometry));
    }

    private FrameworkElement ModelView(Model3DGroup model)
    {
        var camera = new OrthographicCamera();
        var viewport = new Viewport3D { Camera = camera, IsHitTestVisible = false };
        viewport.Children.Add(new ModelVisual3D { Content = new Model3DGroup
        {
            Children =
            {
                new AmbientLight(Color.FromRgb(106,114,135)),
                new DirectionalLight(Color.FromRgb(229,219,201), new(-.55,-.85,-.9)),
                new DirectionalLight(Color.FromRgb(124,146,193), new(.7,-.1,.5)),
                model
            }
        } });
        string help = T("Draai met slepen of de pijltjestoetsen.", "Drag or use the arrow keys to rotate.");
        var host = new Border
        {
            Child = viewport, Focusable = true, Cursor = Cursors.Hand, ToolTip = help,
            Background = new RadialGradientBrush(Color.FromRgb(34,52,79), Color.FromRgb(13,22,39)),
            BorderThickness = new(1), CornerRadius = new(4)
        };
        AutomationProperties.SetName(host, T("3D-model", "3D model"));
        AutomationProperties.SetHelpText(host, help);
        host.IsKeyboardFocusedChanged += (_, _) => host.BorderBrush = host.IsKeyboardFocused ? Ink(0x8C9AFF) : null;

        var box = model.Bounds;
        var extent = new Vector3D(box.SizeX, box.SizeY, box.SizeZ);
        var centre = box.Location + extent*.5;
        double yaw = .60, pitch = .42;
        void Fit()
        {
            if (viewport.ActualWidth <= 0 || viewport.ActualHeight <= 0) return;
            pitch = Math.Clamp(pitch, -1.5, 1.5);
            var towards = new Vector3D(Math.Sin(yaw)*Math.Cos(pitch), Math.Sin(pitch), Math.Cos(yaw)*Math.Cos(pitch));
            var right = new Vector3D(Math.Cos(yaw), 0, -Math.Sin(yaw));
            var up = Vector3D.CrossProduct(towards, right);
            double Span(Vector3D axis) => Math.Abs(axis.X)*extent.X + Math.Abs(axis.Y)*extent.Y + Math.Abs(axis.Z)*extent.Z;
            camera.Position = centre + towards*(extent.Length*2);
            camera.LookDirection = -towards;
            camera.UpDirection = up;
            camera.NearPlaneDistance = extent.Length*.1;
            camera.FarPlaneDistance = extent.Length*4;
            camera.Width = Math.Max(Span(right), Span(up)*viewport.ActualWidth/viewport.ActualHeight)*1.13;
        }
        viewport.SizeChanged += (_, _) => Fit();
        Point last = default;
        host.MouseLeftButtonDown += (_, e) =>
        {
            last = e.GetPosition(host);
            host.Focus();
            e.Handled = host.CaptureMouse();
        };
        host.MouseMove += (_, e) =>
        {
            if (!host.IsMouseCaptured) return;
            var at = e.GetPosition(host);
            yaw -= (at.X-last.X)*.012;
            pitch += (at.Y-last.Y)*.012;
            last = at;
            Fit();
        };
        host.MouseLeftButtonUp += (_, _) => host.ReleaseMouseCapture();
        host.KeyDown += (_, e) =>
        {
            if (e.Key == System.Windows.Input.Key.Left) yaw -= .15;
            else if (e.Key == System.Windows.Input.Key.Right) yaw += .15;
            else if (e.Key == System.Windows.Input.Key.Down) pitch -= .15;
            else if (e.Key == System.Windows.Input.Key.Up) pitch += .15;
            else return;
            Fit();
            e.Handled = true;
        };
        return host;
    }
}
