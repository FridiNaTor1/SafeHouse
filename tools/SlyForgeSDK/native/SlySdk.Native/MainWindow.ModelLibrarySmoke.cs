using System.IO;
using System.Windows;
using System.Windows.Media;
using System.Windows.Media.Imaging;
using System.Windows.Media.Media3D;
using System.Windows.Threading;

namespace SlySdk.Native;

public partial class MainWindow
{
    private async Task SmokeModelLibrary(string output)
    {
        Directory.CreateDirectory(output);
        UseInstallation(installedGames.First(game => game.Region == "Europe"));
        StartProject("Model library", "Studio", false, includeSourceExamples: false);
        var archive = project!;
        var bitmap = BitmapSource.Create(2, 2, 96, 96, PixelFormats.Bgra32, null,
            new byte[] { 221, 193, 44, 255, 24, 163, 246, 255, 24, 163, 246, 255, 221, 193, 44, 255 }, 8);
        var checkerEncoder = new PngBitmapEncoder();
        checkerEncoder.Frames.Add(BitmapFrame.Create(bitmap));
        using var buffer = new MemoryStream();
        checkerEncoder.Save(buffer);
        byte[] png = buffer.ToArray();
        var draft = new ModelBuilderDocument("Workshop",
            [ModelBuilderDocument.Primitive(ModelBuilderShape.Box, "Case", 0) with { Hex = "#FFFFFF", Png = png }]);
        const string authored = "assets/models/Workshop.glb";
        archive.Entries[authored] = draft.BuildGlb();
        archive.Entries[ModelBuilderSourcePath(authored)] = draft.Encode();
        archive.Entries["assets/models/Cylinder.glb"] = new ModelBuilderDocument("Cylinder",
            [ModelBuilderDocument.Primitive(ModelBuilderShape.Cylinder, "Round", 0) with { Png = png }]).BuildGlb();
        archive.Entries["assets/models/Invalid.glb"] = [0, 1, 2];
        var originals = archive.Entries.ToDictionary(row => row.Key, row => ArtifactHash(row.Value));
        var log = Path.Combine(output, "model-library.txt");
        void Check(bool success, string label)
        {
            File.AppendAllText(log, (success ? "PASS " : "FAIL ") + label + Environment.NewLine);
            if (!success) throw new InvalidOperationException("Model library · " + label);
        }

        static bool Textured(ModelBuilderWindow.LibraryPreview? item, int width, int height) =>
            item is { Textured: > 0 } && item.Textured == item.Triangles &&
            item.Model.Children.OfType<GeometryModel3D>().Any(m =>
                m.Material is DiffuseMaterial { Brush: ImageBrush { ImageSource: BitmapSource image } } &&
                image.PixelWidth == width && image.PixelHeight == height && image.IsFrozen);

        var obj = Path.Combine(output, "probe.obj");
        File.WriteAllBytes(Path.Combine(output, "grid.png"), png);
        File.WriteAllText(Path.Combine(output, "probe.mtl"),
            "newmtl Screen\nmap_Kd grid.png\nnewmtl Base\nKd 0 1 0\nmap_Kd absent.png\n");
        File.WriteAllText(obj, "mtllib probe.mtl\nv 0 0 0\nv 1 0 0\nv 1 1 0\nv 0 1 0\nvt 0 0\nvt 1 0\nvt 1 1\nvt 0 1\n" +
            "usemtl Screen\nf 1/1 2/2 3/3\nusemtl Base\nf 1/1 3/3 4/4\n");
        var surfaces = new ModelLibraryTextures().Read(obj, CancellationToken.None);
        Check(surfaces.Count == 2 && surfaces[0].BaseColor?.Pixels.PixelWidth == 2 &&
            surfaces[1].BaseColor == null && surfaces[1].Color.G == 255, "OBJ uses MTL texture and falls back to Kd per face");

        foreach (bool en in new[] { true, false })
        {
            string language = en ? "en" : "nl";
            Run("language-" + language);
            var builder = new ModelBuilderWindow(draft, en, ReadEditPng, false)
                { Owner = this, ReadLibrary = ReadModelBuilderLibrary, FontFamily = FontFamily, FontSize = FontSize };
            builder.Show();
            var dialog = new ModelBuilderWindow.ModelLibraryDialog(builder);
            if (!en) { dialog.Width = dialog.MinWidth; dialog.Height = dialog.MinHeight; }
            try
            {
                var before = builder.CaptureRecoveryModel()!.Encode();
                int edits = 0;
                builder.DraftChanged += () => edits++;
                dialog.Show();
                var list = dialog.Models;
                void Select(string name) => list.SelectedItem = list.Items.Cast<ModelBuilderWindow.LibraryItem>()
                    .First(item => item.Name == name && (name is not ("stock_swf" or "dirt_chunk" or "spotlight_shooter")
                        || item.Source.EndsWith("h_dogfight")));

                Select("Workshop");
                await dialog.Pending;
                Check(dialog.Selection?.Editable?.Name == draft.Name && dialog.AddParts.IsEnabled && Textured(dialog.Selection, 2, 2),
                    "Editable parts available without importing · " + language);
                Select("Cylinder");
                await dialog.Pending;
                Check(dialog.Selection is { Triangles: > 12, Editable: null } && !dialog.AddParts.IsEnabled && Textured(dialog.Selection, 2, 2),
                    "Project GLB displays without offering parts · " + language);
                Select("Invalid");
                await dialog.Pending;
                Check(dialog.Selection == null && !dialog.AddParts.IsEnabled, "Malformed GLB clears preview · " + language);
                Select("dirt_chunk");
                await dialog.Pending;
                Check(dialog.Selection is { Textured: 0 }, "Unresolved palette stays in base color · " + language);
                Select("spotlight_shooter");
                await dialog.Pending;
                Check(dialog.Selection is { Textured: > 0 } preview && preview.Textured < preview.Triangles,
                    "Only unambiguous PAL material groups receive textures · " + language);
                dialog.Search.Text = "stock_swf";
                Select("stock_swf");
                await dialog.Pending;
                await Dispatcher.Yield(DispatcherPriority.ApplicationIdle);
                dialog.UpdateLayout();
                CaptureView(dialog, "library-" + language);
                Check(dialog.Selection is { Triangles: 6, Editable: null } && !dialog.AddParts.IsEnabled && Textured(dialog.Selection, 256, 128) &&
                    dialog.View.ActualWidth >= 200 && dialog.View.ActualHeight >= 130 && dialog.View.Camera != null,
                    "stock_swf · h_dogfight · six triangles framed at " + language);
                dialog.Search.Clear();
                Select("Workshop");
                Select("Cylinder");
                dialog.Search.Text = "no-such-model-575";
                await Task.Delay(170);
                Check(list.Items.Count == 0 && dialog.Selection == null && !dialog.AddParts.IsEnabled,
                    "Rapid selection and empty search clear pending preview · " + language);
                dialog.Search.Clear();
                Select("Workshop");
                await dialog.Pending;
                await Dispatcher.Yield(DispatcherPriority.ApplicationIdle);
                CaptureView(dialog, "library-parts-" + language);
                Check(edits == 0 && before.AsSpan().SequenceEqual(builder.CaptureRecoveryModel()!.Encode()) &&
                    archive.Entries.Count == originals.Count && archive.Entries.All(row => originals[row.Key] == ArtifactHash(row.Value)),
                    "Selection leaves builder and project bytes unchanged · " + language);
            }
            finally { dialog.Close(); builder.Close(); }
        }

        void CaptureView(ModelBuilderWindow.ModelLibraryDialog dialog, string name)
        {
            var element = (FrameworkElement)dialog.Content;
            element.UpdateLayout();
            var dpi = VisualTreeHelper.GetDpi(element);
            var photo = new RenderTargetBitmap((int)Math.Ceiling(element.ActualWidth * dpi.DpiScaleX),
                (int)Math.Ceiling(element.ActualHeight * dpi.DpiScaleY), dpi.PixelsPerInchX, dpi.PixelsPerInchY, PixelFormats.Pbgra32);
            photo.Render(element);
            var encoder = new PngBitmapEncoder();
            encoder.Frames.Add(BitmapFrame.Create(photo));
            using var stream = File.Create(Path.Combine(output, name + ".png"));
            encoder.Save(stream);
            var view = dialog.View;
            var list = dialog.Models;
            var row = (FrameworkElement)list.ItemContainerGenerator.ContainerFromItem(list.SelectedItem);
            var selected = row.TransformToAncestor(list).TransformBounds(new Rect(row.RenderSize));
            Check(selected.Top >= -1 && selected.Bottom <= list.ActualHeight + 1,
                "Selected row is entirely visible · " + name);
            var origin = view.TranslatePoint(new Point(), element);
            int width = (int)(view.ActualWidth * dpi.DpiScaleX) - 4, height = (int)(view.ActualHeight * dpi.DpiScaleY) - 4;
            var pixels = new int[width * height];
            photo.CopyPixels(new Int32Rect((int)(origin.X * dpi.DpiScaleX) + 2, (int)(origin.Y * dpi.DpiScaleY) + 2,
                width, height), pixels, width * 4, 0);
            Check(pixels.Count(p => p != pixels[0]) > 200 && Enumerable.Range(0, pixels.Length)
                .Where(i => i < width || i >= pixels.Length - width || i % width == 0 || i % width == width - 1)
                .All(i => pixels[i] == pixels[0]), "Rendered geometry has clear margins · " + name);
        }
    }
}
