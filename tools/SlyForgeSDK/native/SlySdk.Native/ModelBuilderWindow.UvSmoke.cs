using System.IO;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Media;
using System.Windows.Media.Media3D;
using System.Windows.Media.Imaging;
using System.Windows.Threading;

namespace SlySdk.Native;

public partial class ModelBuilderWindow
{
    private static async Task SmokeModelUv(Window owner, string output, bool en,
        Action<Button> click, Action<FrameworkElement,string> capture)
    {
        static void Check(bool success, string reason)
        {
            if (!success) throw new InvalidDataException(reason);
        }

        string lang = en ? "en" : "nl";
        foreach (var shape in Enum.GetValues<ModelBuilderShape>())
        {
            var p = ModelBuilderDocument.Primitive(shape, shape.ToString(), 0) with
                { Scale = new(.35, 1.53, .68), Rotation = new(13, 0, 7) };
            var atlas = ModelBuilderDocument.UnwrapUv(p);
            var zones = new List<Rect>();
            foreach (var face in atlas.Topology!.GroupBy(t => t.Face))
            {
                Rect zone = Rect.Empty;
                foreach (var t in face)
                    for (int j = 0; j < 3; j++) zone.Union(new Point(t.Corner(j).Uv.U, t.Corner(j).Uv.V));
                Check(zone.X > 0 && zone.Y > 0 && zone.Right < 1 && zone.Bottom < 1 &&
                    zone.Width > 0 && zone.Height > 0 && !zones.Any(z => z.IntersectsWith(zone)), shape + " UV packing");
                zones.Add(zone);
            }
            Check(p.Topology is null && ModelBuilderDocument.Mesh(p).Geometry.Positions.SequenceEqual(
                ModelBuilderDocument.Mesh(atlas).Geometry.Positions), "UV changed geometry or source");
            Check(ModelBuilderDocument.EditMesh(atlas, 0, new(.3, .3, .4), ModelBuilderMeshTool.ExtrudeFace,
                .05, out var extruded, out _) == ModelBuilderMeshResult.Applied, "Extrude after UV " + shape);
            new ModelBuilderDocument("Extrude", [ModelBuilderDocument.UnwrapUv(extruded)]).Validate();
        }

        var editor = new ModelBuilderWindow(new(en ? "New model" : "Nieuw model", []), en, File.ReadAllBytes, false)
            { Owner = owner, ShowInTaskbar = false, ShowActivated = false };
        ModelBuilderDocument reopened;
        try
        {
            editor.Show();
            await Dispatcher.Yield(DispatcherPriority.ApplicationIdle);
            click(editor.CreateJetpack);
            Check(editor.parts.Length == jetpackPartCount && editor.PreservePartPivots.IsChecked == true,
                "Jetpack assembly did not retain its nodes.");
            click(editor.UndoEdit);
            Check(editor.parts.Length == 0 && editor.ModelName.Text == (en ? "New model" : "Nieuw model"), "Undo jetpack");
            click(editor.RedoEdit);
            click(editor.ViewThreeQuarter);
            editor.PartList.SelectedIndex = Array.FindIndex(editor.parts, p => p.Name == "Tank_L");
            int tank = editor.PartList.SelectedIndex;
            Check(tank >= 0, "Missing tank");
            Snapshot("jetpack");
            click(editor.UvMode);
            click(editor.UvUnwrap);
            var packed = editor.SelectedPart!;
            Check(packed.Topology != null && editor.UvAtlas.Source != null, "Missing atlas");
            editor.UvChecker.IsChecked = true;
            editor.UvCheckerClick(editor.UvChecker, new());
            editor.PickUvTriangle(24);
            editor.UpdateSurfacePreview();
            int faceId = editor.uvFace;
            Snapshot("atlas");
            click(editor.UvTurn);
            click(editor.UvShrink);
            click(editor.UvMirror);
            var turned = editor.SelectedPart!;
            Check(turned.Topology!.Where(t => t.Face != faceId).SequenceEqual(packed.Topology!.Where(t => t.Face != faceId)) &&
                !turned.Topology!.SequenceEqual(packed.Topology!), "UV action changed another face or did nothing");
            int steps = editor.undo.Count;
            editor.uvDrag = new(turned, turned, faceId, new(0, 0));
            editor.draggedUv = ModelBuilderDocument.TransformUv(turned, faceId, new(.1, -.17));
            editor.PreviewSurface(editor.draggedUv);
            Check(editor.CaptureRecoveryModel() is null, "Pending UV drag leaked into recovery");
            editor.EndUvDrag(false);
            Check(editor.SelectedPart == turned && editor.undo.Count == steps, "Cancelling UV drag mutated the model");
            editor.uvDrag = new(turned, turned, faceId, new(0, 0));
            editor.draggedUv = ModelBuilderDocument.TransformUv(turned, faceId, new(.1, -.17));
            editor.EndUvDrag(true);
            Check(editor.undo.Count == steps + 1, "UV drag undo count");
            click(editor.UndoEdit);
            Check(editor.SelectedPart == turned && editor.uvFace == faceId, "UV undo");
            click(editor.RedoEdit);
            editor.PickUvTriangle(24);
            editor.UpdateSurfacePreview();
            editor.UpdateLayout();
            Check(editor.UvColumn.ActualWidth >= 260 && editor.ViewportGrid.ActualWidth > 240 &&
                editor.UvAtlas.ActualHeight > 160, "UV split layout");
            click(editor.UvProject);
            Check(editor.SelectedPart?.Topology != null && editor.BuilderStatus.Foreground != editor.FindResource("Failure"),
                "Project from view failed");
            editor.Width = editor.MinWidth;
            editor.Height = 620;
            await Dispatcher.Yield(DispatcherPriority.ApplicationIdle);
            Check(editor.UvColumn.ActualWidth < 1 && editor.UvAtlas.ActualHeight > 100 && editor.UvClose.IsVisible, "Compact UV layout");
            Check(editor.ApplySurface.IsVisible && editor.ApplySurface.TranslatePoint(default, editor.InspectorDock).Y +
                editor.ApplySurface.ActualHeight <= editor.InspectorDock.ActualHeight && !editor.UvThumbnail.IsVisible,
                "Apply material clipped or UV thumbnail duplicated");
            Snapshot("compact");
            click(editor.UvClose);
            editor.Width = 1280;
            editor.Height = 800;
            Check(editor.MatchFinish.IsVisible, "Matching materials unavailable");
            editor.MatchFinish.IsChecked = true;
            click((Button)editor.ColorPalette.Children[5]);
            Check(editor.parts.Single(p => p.Name == "Tank_R").Hex == "#FEB749" &&
                editor.parts.Single(p => p.Name == "Tank_R").Topology == null, "Multi-part color overwrote UV");
            click(editor.UndoEdit);
            Check(editor.parts.Single(p => p.Name == "Tank_R").Hex == "#2959AC", "Multi-part color undo");
            click((Button)editor.ColorPalette.Children[5]);
            click(editor.CopyFinish);
            editor.PartList.SelectedIndex = Array.FindIndex(editor.parts, p => p.Name == "Tank_R");
            click(editor.PasteFinish);
            Check(editor.SelectedPart!.Hex == "#FEB749", "Paste material");
            editor.PartList.SelectedIndex = tank;
            editor.UvScaleU.Text = "1.25";
            editor.UvOffsetV.Text = "0.12";
            editor.UpdateSurfacePreview();
            var mesh = (Model3DGroup)editor.MeshVisual.Content;
            var preview = (MeshGeometry3D)((GeometryModel3D)mesh.Children[tank]).Geometry;
            Check(editor.SelectedPart!.UvScale.U == 1 && !preview.TextureCoordinates.SequenceEqual(
                ModelBuilderDocument.Mesh(editor.SelectedPart).Geometry.TextureCoordinates), "Live UV preview");
            click(editor.ApplySurface);

            var document = editor.CollectDocument();
            var draft = Path.Combine(output, $"astra-{lang}.json");
            File.WriteAllBytes(draft, document.Encode());
            reopened = ModelBuilderDocument.Read(File.ReadAllBytes(draft));
            Check(reopened.Encode().SequenceEqual(document.Encode()), "Reopen model source");
            var glb = reopened.BuildGlb();
            SafeHouseGadgetModels.ValidateGlb(glb);
            File.WriteAllBytes(Path.Combine(output, $"astra-{lang}.glb"), glb);
            var meshes = GltfModels.Read(glb);
            Check(meshes.Count == reopened.Parts.Length && meshes.Count(m => m.MaterialName is "Nozzle_L" or "Nozzle_R") == 2,
                "Nozzles or separate nodes lost");
            var expected = ModelBuilderDocument.Mesh(reopened.Parts[tank]).Geometry;
            var actual = meshes.Single(m => m.MaterialName == "Tank_L").Geometry;
            Check(actual.TextureCoordinates.Count == expected.TextureCoordinates.Count &&
                actual.TextureCoordinates.Zip(expected.TextureCoordinates).All(pair => (pair.First - pair.Second).Length < .00001),
                "GLB UV mismatch");
            void Snapshot(string name)
            {
                editor.UpdateLayout();
                capture((FrameworkElement)editor.Content, Path.Combine(output, $"astra-{lang}-{name}.png"));
            }
        }
        finally
        {
            editor.dirty = false;
            editor.Close();
        }

        // Exercise the same modal entry as the workbench, including its static attachment check.
        string fixture = Path.Combine(output, "blender-input.glb");
        string source = Path.Combine(output, "blender-source.json");
        var external = File.Exists(fixture) ? File.ReadAllBytes(fixture) : null;
        var initial = external == null ? reopened : StudioGeometry.Read(external, reopened.Name,
            File.Exists(source) ? File.ReadAllBytes(source) : null);
        var originalPosition = initial.Parts.Single(p => p.Name == "Nozzle_L").Translation.X;
        Exception? error = null;
        _ = owner.Dispatcher.InvokeAsync(() =>
        {
            var builder = owner.OwnedWindows.OfType<ModelBuilderWindow>().Single();
            try
            {
                Check(!builder.PlaceInScene.IsVisible && !builder.DoorMotionTab.IsVisible, "Unsupported workbench action");
                builder.PartList.SelectedIndex = Array.FindIndex(builder.parts, p => p.Name == "Nozzle_L");
                builder.PosX.Text = "-0.16";
                click(builder.ApplyPart);
                click(builder.MaterialTab);
                using var buffer = new MemoryStream();
                var texture = new PngBitmapEncoder();
                texture.Frames.Add(BitmapFrame.Create(BitmapSource.Create(2, 1, 96, 96, PixelFormats.Bgra32, null,
                    new byte[] { 40, 165, 250, 255, 255, 255, 255, 255 }, 8)));
                texture.Save(buffer);
                builder.ApplyPartTexture(buffer.ToArray());
                if (external != null)
                {
                    click(builder.UvMode);
                    builder.UpdateLayout();
                    capture((FrameworkElement)builder.Content, Path.Combine(output, $"blender-{lang}.png"));
                }
                click(builder.SaveModel);
                Check(builder.SavedGlb != null, "Apply jetpack failed");
            }
            catch (Exception issue)
            {
                error = issue;
                builder.dirty = false;
                builder.Close();
            }
        }, DispatcherPriority.ApplicationIdle);
        var returned = EditJetpack(owner, initial, en);
        if (error is not null) throw error;
        Check(returned?.Parts.Single(p => p.Name == "Nozzle_L") is { Translation.X: -.16, Png.Length: > 0 } &&
            initial.Parts.Single(p => p.Name == "Nozzle_L").Translation.X == originalPosition, "Modal result or source mutation");
        if (external != null)
        {
            var packed = StudioGeometry.Apply(external, initial, returned!);
            var motion = GltfModels.ReadAnimation(packed);
            Check(motion.Clips.Any(c => c.Name == "Boost" && c.Error == null) &&
                motion.Parts.Sum(p => p.Triangles) == GltfModels.Read(external).Sum(p => p.Triangles), "Lost Blender motion or geometry");
            File.WriteAllBytes(Path.Combine(output, $"blender-{lang}.glb"), packed);
        }
        File.WriteAllText(Path.Combine(output, $"astra-{lang}.txt"),
            "PASS · four primitive atlases + extrusion · jetpack · UV projection, rotate, mirror, scale, move, cancel · undo/redo · material · compact · GLB · editable reopen · modal");
    }
}
