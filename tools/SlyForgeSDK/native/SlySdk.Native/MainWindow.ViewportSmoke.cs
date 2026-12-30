using System.IO;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Input;
using System.Windows.Media;
using System.Windows.Media.Imaging;
using System.Windows.Media.Media3D;
using System.Windows.Threading;
using HelixToolkit.Wpf;

namespace SlySdk.Native;

public partial class MainWindow
{
    private async Task SmokeViewport(string output)
    {
        static void Check(bool ok, string issue)
        {
            if (!ok) throw new InvalidOperationException(issue);
        }

        string evidence = Path.Combine(output, "viewport.txt");
        void Record(FormattableString entry) => File.AppendAllText(evidence, FormattableString.Invariant(entry) + Environment.NewLine);
        var view = Viewport.Viewport;
        var dpi = VisualTreeHelper.GetDpi(view);
        Record($"Offline WPF · window DPI {dpi.PixelsPerInchX} · rendering tier {RenderCapability.Tier >> 16}");

        StartProject("Viewport", "SlyForge", demo:false, includeSourceExamples:false);
        const string asset = "assets/models/block.glb";
        var block = ModelBuilderDocument.Primitive(ModelBuilderShape.Box, "Block", 0);
        project!.Entries[asset] = new ModelBuilderDocument("Block", [block]).BuildGlb();
        var left = new SceneItem(Guid.NewGuid().ToString("N"), "West", asset, new(-1.1, 0, 0, 0, 1));
        var right = new SceneItem(Guid.NewGuid().ToString("N"), "East", asset, new(1.1, 0, -.2, 25, .85));
        scene.AddRange([left, right]);
        Show("scene");
        await Dispatcher.Yield(DispatcherPriority.ApplicationIdle);
        var camera = new OrthographicCamera(new(0, 3.5, 6), new(0, -3, -6), new(0, 1, 0), 5.2);
        Viewport.Camera = camera;
        UpdateLayout();
        var pose = ViewportGizmo.PlacementFromMatrix(renderGroups[right].Transform.Value);
        Check(Math.Abs(pose.YawDegrees - right.Place.Rotation) < 1e-6 && Math.Abs(pose.Scale - right.Place.Scale) < 1e-6 &&
            (pose.X, pose.Y, pose.Z) == (right.Place.X, right.Place.Y, right.Place.Z), "Offline placement roundtrip failed.");
        Record($"Offline Y yaw {pose.YawDegrees:F2} · scale {pose.Scale:F2} · translation {pose.X:F2},{pose.Y:F2},{pose.Z:F2}");

        void PickPair(Viewport3D surface, RenderTargetBitmap? image = null)
        {
            bool attached = image == null;
            var scale = VisualTreeHelper.GetDpi(surface);
            foreach (var target in new SceneItem?[] { right, null, left })
            {
                var place = target?.Place;
                var point = surface.Point3DtoPoint2D(new Point3D(place?.X ?? 0, .5, place?.Z ?? 0));
                var pixels = attached ? surface.PointToScreen(point) : new Point(point.X * scale.DpiScaleX, point.Y * scale.DpiScaleY);
                pixels = new Point(Math.Round(pixels.X), Math.Round(pixels.Y));
                var hit = attached ? surface.PointFromScreen(pixels) : new Point(pixels.X / scale.DpiScaleX, pixels.Y / scale.DpiScaleY);
                Check(new Rect(surface.RenderSize).Contains(hit), $"Pick outside viewport at {hit}");
                if (image != null)
                {
                    var rgba = new byte[4];
                    image.CopyPixels(new Int32Rect((int)pixels.X, (int)pixels.Y, 1, 1), rgba, 4, 0);
                    Check((rgba[3] != 0) == (target != null), "Rendered pixels disagree with sample geometry.");
                }
                SelectSceneAt(hit, surface);
                Check(ReferenceEquals(selected, target), $"Expected {target?.Name ?? "blank"}, found {selected?.Name ?? "blank"}.");
                Record($"{(attached ? "screen" : "offscreen")} {scale.PixelsPerInchX} dpi · {surface.ActualWidth:F1}x{surface.ActualHeight:F1} DIP · px {pixels.X},{pixels.Y} · {target?.Name ?? "blank"} {target?.Id}");
            }
        }

        PickPair(view);
        await Capture(Path.Combine(output, "viewport.png"));
        var initial = view.RenderSize;
        Width = Width > MinWidth + 100 ? Width - 100 : Width + 100;
        await Dispatcher.Yield(DispatcherPriority.ApplicationIdle);
        Check(initial != view.RenderSize, "The scene viewport did not resize.");
        PickPair(view);

        // Independent WPF roots exercise DPI layout and pixel rounding without changing the monitor.
        Viewport3D? previousSurface = null;
        foreach (var factor in new[] { 1.0, 1.5 })
        {
            var surface = new Viewport3D { Camera = camera.Clone(), UseLayoutRounding = true };
            VisualTreeHelper.SetRootDpi(surface, new DpiScale(factor, factor));
            surface.Children.Add(new ModelVisual3D { Content = new AmbientLight(Colors.White) });
            surface.Children.Add(new ModelVisual3D { Content = SceneVisual.Content });
            var size = new Size(640, 320);
            surface.Measure(size);
            surface.Arrange(new Rect(size));
            surface.UpdateLayout();
            Check(VisualTreeHelper.GetDpi(surface).DpiScaleX == factor, "Offscreen root DPI was ignored.");
            var bitmap = new RenderTargetBitmap((int)(size.Width * factor), (int)(size.Height * factor),
                96 * factor, 96 * factor, PixelFormats.Pbgra32);
            bitmap.Render(surface);
            var png = new PngBitmapEncoder();
            png.Frames.Add(BitmapFrame.Create(bitmap));
            using var stream = File.Create(Path.Combine(output, $"blocks-{96 * factor}.png"));
            png.Save(stream);
            PickPair(surface, bitmap);
            previousSurface = surface;
        }

        // Synthetic capture events and projected drag samples, through the actual Helix handle binding.
        // No desktop pointer movement, global input injection or physical capture.
        async Task Drag(bool cancel)
        {
            await Dispatcher.Yield(DispatcherPriority.ApplicationIdle);
            var before = left.Place;
            var model = renderGroups[left];
            var origin = new Point3D(before.X + .65, .5, 0);
            var start = view.Point3DtoPoint2D(origin);
            var first = VisualTreeHelper.HitTest(view, start)?.VisualHit;
            if (first is not TranslateManipulator handle || handle.Direction.X != 1)
                throw new InvalidOperationException($"Expected X handle at {start}, hit {first?.GetType().Name}.");
            void CaptureEvent(RoutedEvent kind) =>
                handle.RaiseEvent(new MouseEventArgs(Mouse.PrimaryDevice, Environment.TickCount) { RoutedEvent = kind });
            var transform = model.Transform.Value;
            CaptureEvent(Mouse.GotMouseCaptureEvent);
            Check(gizmo.IsManipulating, "Handle failed to start a drag.");
            foreach (var distance in new[] { .12, .3 })
            {
                var point = view.Point3DtoPoint2D(origin + new Vector3D(distance, 0, 0));
                var world = view.UnProject(point, origin, camera.LookDirection) ?? throw new InvalidOperationException("Drag plane missed.");
                var translated = transform;
                translated.Translate(handle.Direction * Vector3D.DotProduct(world - origin, handle.Direction));
                handle.TargetTransform = new MatrixTransform3D(translated);
                await Dispatcher.Yield(DispatcherPriority.ApplicationIdle);
                Check(Math.Abs(model.Transform.Value.OffsetX - (before.X + distance)) < 1e-6 && left.Place == before && undo.Count == 0,
                    "Handle lost the target binding or committed before release.");
            }
            CaptureEvent(Mouse.LostMouseCaptureEvent);
            if (cancel) gizmo.Detach();
            await Dispatcher.Yield(DispatcherPriority.ApplicationIdle);
            Check(!gizmo.IsManipulating, "Drag did not finish.");
            if (cancel)
            {
                Check(model.Transform.Value == transform && left.Place == before && undo.Count == 0, "Detached drag leaked a change.");
                Record($"PASS · detach before deferred commit restored {left.Id}");
                PickPair(view);
            }
            else Record($"X handle hit {start.X:F1},{start.Y:F1} DIP · two synthetic drag samples · {before.X:F2} -> {left.Place.X:F2}");
        }

        var original = left.Place;
        var untouched = right.Place;
        await Drag(cancel:true);
        await Drag(cancel:false);
        var moved = left.Place;
        Check(Math.Abs(moved.X - original.X - .3) < 1e-6 && moved with { X = original.X } == original &&
            right.Place == untouched && undo.Count == 1, "Expected one isolated X translation.");
        ChangeHistory(false);
        Check(left.Place == original && undo.Count == 0 && redo.Count == 1, "Undo failed.");
        ChangeHistory(true);
        Check(left.Place == moved && redo.Count == 0 && undo.Count == 1, "Redo failed.");
        string file = Path.Combine(output, "Viewport.slyn");
        WriteProject(file, false);
        var ids = (West:left.Id, East:right.Id);
        Open(file);
        Show("scene");
        await Dispatcher.Yield(DispatcherPriority.ApplicationIdle);
        Viewport.Camera = camera;
        UpdateLayout();
        left = scene.Single(item => item.Id == ids.West);
        right = scene.Single(item => item.Id == ids.East);
        Check(left.Place == moved && right.Place == untouched && left.Asset == right.Asset && undo.Count == 0, "Reopen failed.");
        PickPair(view);
        var stale = previousSurface!;
        var oldPoint = stale.Point3DtoPoint2D(new Point3D(original.X, .5, original.Z));
        Check(VisualTreeHelper.HitTest(stale, oldPoint)?.VisualHit != null, "Old viewport lost its geometry.");
        SelectSceneAt(oldPoint, stale);
        Check(selected == null, "An old visual resolved into the reopened project.");
        Record($"PASS · stale visual rejected");
        PickPair(view);
        await Capture(Path.Combine(output, "reopened.png"));
        Record($"PASS · single undo/redo · save/reopen · distinct instances {left.Id} and {right.Id}");

        // Alpha projects could ship a scene GLB without a placement document.
        // Deleting that last placement must not cause another implicit import.
        var blockBytes = project!.Entries[asset];
        StartProject("Legacy", "SlyForge", demo:false, includeSourceExamples:false);
        const string legacy = "assets/scene.glb";
        project!.Entries[legacy] = blockBytes;
        var legacyPath = Path.Combine(output, "Legacy.slyn");
        project.Save(legacyPath);
        Open(legacyPath);
        Check(scene.Count == 1 && scene[0].Asset == legacy, "Lost the implicit Alpha scene.");
        var imported = scene.Single();
        DeleteSceneObject(imported);
        Check(scene.Count == 0 && selected == null && project!.Entries.ContainsKey(legacy), "Deleting a placement removed its source.");
        ChangeHistory(false);
        Check(scene.Single() == imported && selected == imported, "Undo lost placement identity.");
        ChangeHistory(true);
        var emptyPath = Path.Combine(output, "Empty.slyn");
        WriteProject(emptyPath, false);
        Open(emptyPath);
        Check(scene.Count == 0 && selected == null && project!.Entries.ContainsKey(legacy), "Reopening an empty scene restored a deleted object.");
        Record($"PASS · Alpha fallback, delete, undo, redo and reopen with zero placements");

        var active = project;
        var valid = System.Text.Json.JsonSerializer.Serialize(imported);
        var rejected = new[]
        {
            "null", "[null]", $"[{valid},{valid}]",
            "[" + valid.Replace(legacy, "assets/missing.glb") + "]",
            "[" + valid.Replace("\"Scale\":1", "\"Scale\":0") + "]",
            "[" + valid.Replace("\"X\":0", "\"X\":1e999") + "]"
        };
        foreach (var bad in rejected)
        {
            var invalid = active!.Snapshot();
            invalid.SetText(ScenePath, bad);
            try
            {
                ActivateProject(invalid, null, ProjectSession.Read(invalid), null, null, false, null);
                throw new InvalidOperationException($"Unexpectedly accepted {bad}");
            }
            catch (InvalidDataException ex) when (ex.Message.Contains(ScenePath, StringComparison.Ordinal)) { }
            Check(ReferenceEquals(active, project) && projectPath == emptyPath && scene.Count == 0, "Invalid project replaced the active scene.");
        }
        Record($"PASS \u00b7 {rejected.Length} invalid scenes rejected before activation");
    }
}
