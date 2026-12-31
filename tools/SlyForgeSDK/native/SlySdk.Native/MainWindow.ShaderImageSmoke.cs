using System.IO;
using System.Globalization;
using System.Reflection;
using System.Text.Json;
using System.Text.Json.Nodes;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Media;
using System.Windows.Media.Imaging;
using System.Windows.Threading;

namespace SlySdk.Native;

public partial class MainWindow
{
    // Private sample copy only. No package install, approval, launch or live changes.
    private async Task SmokeShaderImages(string output, string[] options)
    {
        if (!IsSmokeTest()) throw new InvalidOperationException();
        static void Need(bool condition, string detail)
        {
            if (!condition) throw new InvalidDataException("Shader images · " + detail);
        }
        static void Click(Button button)
        {
            Need(button.IsEnabled, "disabled action " + button.Name);
            button.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
        }
        static IDataObject Drop(params string[] files) => new DataObject(DataFormats.FileDrop, files);
        static DragDropEffects Route(Button target, RoutedEvent action, params string[] paths)
        {
            // Same WPF constructor as the model import smoke. Dispatch inside
            // this private control tree only, without desktop input or clipboard.
            var args = (DragEventArgs?)Activator.CreateInstance(typeof(DragEventArgs),
                BindingFlags.Instance | BindingFlags.NonPublic, null,
                [Drop(paths), DragDropKeyStates.None, DragDropEffects.Copy, target, new Point(4, 4)],
                CultureInfo.InvariantCulture) ?? throw new InvalidOperationException("WPF drag event unavailable.");
            args.RoutedEvent = action;
            target.RaiseEvent(args);
            Need(args.Handled, "unhandled " + action.Name);
            return args.Effects;
        }
        static void CreatePicture(string path, bool jpg)
        {
            const int w = 96, h = 48;
            var bytes = new byte[4 * w * h];
            for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x)
            {
                int i = 4 * (y * w + x);
                bytes[i + (y < h / 2 ? 2 : 0)] = 255; // red top, blue bottom
                bytes[i + 3] = !jpg && x >= w / 2 ? (byte)0 : (byte)255;
            }
            var image = BitmapSource.Create(w, h, 96, 96, PixelFormats.Bgra32, null, bytes, 4 * w);
            BitmapEncoder encoder = jpg ? new JpegBitmapEncoder { QualityLevel = 95 } : new PngBitmapEncoder();
            encoder.Frames.Add(BitmapFrame.Create(image));
            using var stream = File.Open(path, FileMode.CreateNew);
            encoder.Save(stream);
        }
        static byte[] Panorama(bool rle)
        {
            // Same red northern and blue southern hemisphere in both scan orders.
            using var stream = new MemoryStream();
            stream.Write("#?RADIANCE\nFORMAT=32-bit_rle_rgbe\n\n"u8);
            stream.Write(rle ? "-Y 4 +X 8\n"u8 : "+Y 4 -X 8\n"u8);
            for (int y = 0; y < 4; y++)
            {
                byte r = (y < 2) == rle ? (byte)128 : (byte)0;
                byte b = (byte)(128 - r);
                if (rle)
                {
                    // Repeated red, blue and exponent channels plus eight literal green bytes.
                    stream.Write([2, 2, 0, 8, 136, r, 8, 0, 0, 0, 0, 0, 0, 0, 0, 136, b, 136, 129]);
                }
                else for (int x = 0; x < 8; x++) stream.Write([r, 0, b, 129]);
            }
            return stream.ToArray();
        }
        static void Preview(ShaderImageRow row, byte[] data, bool alpha)
        {
            var frame = row.Preview.Source as BitmapSource ?? throw new InvalidDataException("Missing image preview.");
            var width = GuestShaderImages.Width(row.Path);
            var height = GuestShaderImages.Height(row.Path);
            Need(frame.PixelWidth == width && frame.PixelHeight == height && data.Length == width * height * 3,
                "stored dimensions " + row.Path);
            var bytes = new byte[data.Length];
            frame.CopyPixels(bytes, width * 3, 0);
            Need(bytes.AsSpan().SequenceEqual(data), "preview uses the actual stored bytes");
            int top = (height / 4 * width + width / 4) * 3;
            int bottom = top + height / 2 * width * 3;
            int right = top + width / 2 * 3;
            Need(bytes[top] > 220 && bytes[top + 2] < 32 && bytes[bottom] < 32 && bytes[bottom + 2] > 220,
                "top-down RGB, no crop or channel swap");
            Need(alpha ? bytes[right] + bytes[right + 1] + bytes[right + 2] == 0 : bytes[right] > 220,
                "transparent pixels composited over black");
        }
        static SortedDictionary<string,string> Libraries(ProjectArchive p) =>
            GuestShaderPipeline.Libraries(GuestShaderPipeline.Parse(p.ReadText(GuestShaders.Pipeline)));
        ShaderAssetPanel Panel() => shaderAssets ?? throw new InvalidDataException("Missing shader asset panel");
        void Undo() => UndoShader(ShaderUndo, new RoutedEventArgs());
        void Redo() => UndoShader(ShaderRedo, new RoutedEventArgs());
        async Task Layout(FrameworkElement element)
        {
            UpdateLayout();
            element.BringIntoView();
            await System.Windows.Threading.Dispatcher.Yield(DispatcherPriority.ApplicationIdle);
            UpdateLayout();
            var point = element.TranslatePoint(new Point(), InspectorDock);
            Need(element.IsVisible && element.ActualWidth >= 22 && element.ActualHeight >= 16 &&
                point.X >= -1 && point.Y >= -1 && point.X + element.ActualWidth <= InspectorDock.ActualWidth + 1 &&
                point.Y + element.ActualHeight <= InspectorDock.ActualHeight + 1,
                $"clipped {element.GetType().Name} at {point} · {element.ActualWidth} × {element.ActualHeight}");
        }
        var labels = new List<object>();
        void Fits(TextBlock label)
        {
            // An unparented TextBlock defaults to Ideal metrics. The window uses
            // Display advances rounded at the monitor's DPI, even for short headers.
            var dpi = VisualTreeHelper.GetDpi(label);
            var content = new TextBlock
            {
                Text = label.Text, FontFamily = label.FontFamily, FontSize = label.FontSize,
                FontWeight = label.FontWeight, FontStyle = label.FontStyle, FontStretch = label.FontStretch,
                Language = label.Language, FlowDirection = label.FlowDirection, Padding = label.Padding,
                LineHeight = label.LineHeight, LineStackingStrategy = label.LineStackingStrategy,
                TextWrapping = label.TextWrapping, UseLayoutRounding = label.UseLayoutRounding
            };
            VisualTreeHelper.SetRootDpi(content, dpi);
            var mode = TextOptions.GetTextFormattingMode(label);
            TextOptions.SetTextFormattingMode(content, mode);
            double dx = 0.5 / dpi.DpiScaleX, dy = 0.5 / dpi.DpiScaleY;
            content.Measure(new Size(label.ActualWidth + (label.UseLayoutRounding ? dx : 0), double.PositiveInfinity));

            // Arrange can keep the requested size and clip it to a smaller slot.
            var bounds = new Rect(label.RenderSize);
            var clip = System.Windows.Controls.Primitives.LayoutInformation.GetLayoutClip(label);
            if (clip != null) bounds.Intersect(clip.Bounds);
            var needed = content.DesiredSize;
            Need(label.IsVisible && bounds.Width > 10 && bounds.Width + dx >= label.ActualWidth &&
                bounds.Height + dy >= needed.Height && bounds.Height + dy >= label.ActualHeight,
                $"label clipped · {label.Text} · {mode} · dpi {dpi.DpiScaleX} · needed {needed} · " +
                $"render {label.RenderSize} · visible {bounds}");
            labels.Add(new { label.Text, scale = dpi.DpiScaleX, mode = mode.ToString(),
                width = bounds.Width, height = bounds.Height, needed = needed.Height });
        }

        output = Path.GetFullPath(output);
        var folder = Directory.CreateDirectory(Path.Combine(output, "images-" + Guid.NewGuid().ToString("N")[..8])).FullName;
        string png = Path.Combine(folder, "top-bottom.png"), jpg = Path.Combine(folder, "water.jpg");
        string invalid = Path.Combine(folder, "invalid.png");
        string hdr = Path.Combine(folder, "panorama.HDR"), raw = Path.Combine(folder, "flat.hdr");
        File.WriteAllBytes(hdr, Panorama(true));
        File.WriteAllBytes(raw, Panorama(false));
        CreatePicture(png, false);
        CreatePicture(jpg, true);
        File.WriteAllText(invalid, "Not a picture");
        string sample = ShaderSample(StudioLookTitle) ?? throw new FileNotFoundException(StudioLookTitle);
        string digest = ProjectArchive.FileHash(sample);
        var starter = ReadShaderSample(sample);
        var file = GuestWorkspace.CreateRecovered(starter.Snapshot(), Path.Combine(folder, "project", "Images.slyn"));
        Open(file);
        var p = project ?? throw new InvalidDataException("No copy.");
        Need(CanEditShaderAssets && !GuestShaderImages.Present(p) && Libraries(p).Count == 0 &&
            sourcePath == GuestShaders.Fragment && SameProject(projectPath, file), "clean editable Studio Look v2 copy");
        const string sky = GuestShaderImages.Sky, water = GuestShaderImages.Water;
        var ui = Panel();
        ui.Pictures.IsExpanded = true;
        var top = ui.Rows[sky];
        var sea = ui.Rows[water];
        Click(ShaderPreviewButton);
        await Layout(top.Drop);
        Need(top.Drop.AllowDrop && sea.Drop.AllowDrop &&
            Route(top.Drop, DragDrop.PreviewDragOverEvent, png) == DragDropEffects.Copy &&
            Route(sea.Drop, DragDrop.PreviewDragOverEvent, jpg) == DragDropEffects.Copy &&
            Route(top.Drop, DragDrop.PreviewDragOverEvent, hdr) == DragDropEffects.Copy &&
            Route(sea.Drop, DragDrop.PreviewDragOverEvent, hdr) == DragDropEffects.None &&
            Route(top.Drop, DragDrop.PreviewDragOverEvent, png, jpg) == DragDropEffects.None &&
            Route(sea.Drop, DragDrop.PreviewDragOverEvent, file) == DragDropEffects.None, "routed file filtering");
        // A bad signature cannot open a confirmation dialog, even if image
        // decoding completes synchronously. Real imports below use the same
        // drop handler with a private, deterministic confirmation callback.
        Route(top.Drop, DragDrop.PreviewDropEvent, png, jpg);
        Need(!GuestShaderImages.Present(p) && top.Notice.IsVisible, "multiple drops refused");
        Route(sea.Drop, DragDrop.PreviewDropEvent, invalid);
        for (int wait = 0; sea.Reading != null && wait < 500; ++wait) await Task.Delay(20);
        Need(sea.Reading == null && !GuestShaderImages.Present(p) && sea.Notice.IsVisible &&
            sea.Notice.Text.Length > 0, "routed bad signature refused");
        await DropShaderPicture(top, Drop(png), _ => false);
        Need(!GuestShaderImages.Present(p), "cancelled import");
        var before = p.ReadText(GuestShaders.Pipeline);
        var baseCode = p.ReadText(GuestShaders.Fragment);
        Need(Route(sea.Drop, DragDrop.PreviewDropEvent, hdr) == DragDropEffects.None &&
            !GuestShaderImages.Present(p), "water rejects a sky panorama");
        string badHdr = Path.Combine(folder, "bad.hdr");
        var header = "#?RADIANCE\nFORMAT=32-bit_rle_rgbe\n\n-Y 4 +X 8\n"u8.ToArray();
        foreach (byte[] bytes in new byte[][] {
            [..header, 2, 2, 0, 8, 0], [..header, 2, 2, 0, 8, 137, 255],
            [..header, 2, 2, 0, 7, 136, 255], [..header, 1, 1, 1, 8],
            Panorama(true)[..^1], [..Panorama(true), 0],
            "#?RGBE\nFORMAT=32-bit_rle_xyze\n\n-Y 4 +X 8\n"u8.ToArray(),
            "#?RGBE\nFORMAT=32-bit_rle_rgbe\n\n-Y 4 +X 4\n"u8.ToArray(),
            "#?RGBE\nFORMAT=32-bit_rle_rgbe\n\n-Y 2147483647 +X 8\n"u8.ToArray()
        })
        {
            File.WriteAllBytes(badHdr, bytes);
            bool prompted = false;
            await DropShaderPicture(top, Drop(badHdr), _ => { prompted = true; return false; });
            Need(!prompted && !GuestShaderImages.Present(p) && top.Notice.Text.Length > 0, "malformed RGBE rejected");
        }
        await DropShaderPicture(top, Drop(hdr), _ => false);
        Need(!GuestShaderImages.Present(p), "cancelled HDR panorama");
        await DropShaderPicture(top, Drop(hdr), prompt => prompt.Contains("Reinhard") &&
            prompt.Contains("512 × 256") && prompt.Contains("HDR") && prompt.Contains("sRGB"));
        var panorama = p.Entries.GetValueOrDefault(sky) ?? throw new InvalidDataException(top.Notice.Text);
        Need(panorama.Length == 512 * 256 * 3 && panorama[0] is > 160 and < 245 && panorama[1] == 0 &&
            panorama[2] == 0 && panorama[^1] == panorama[0] && panorama[^3] == 0 &&
            p.ReadText(GuestShaders.Pipeline) == before && p.ReadText(GuestShaders.Fragment) == baseCode &&
            File.ReadAllBytes(hdr).AsSpan().SequenceEqual(Panorama(true)), "RGBE orientation, tone mapping and source preserved");
        Undo();
        Need(!GuestShaderImages.Present(p) && top.Preview.Source == null, "undo sky HDR");
        await DropShaderPicture(top, Drop(raw), _ => true);
        Need(p.Entries[sky].AsSpan().SequenceEqual(panorama), "flat and scanline RGBE match");
        Undo();
        await DropShaderPicture(top, Drop(png), prompt => prompt.Contains("512 × 256", StringComparison.Ordinal));
        var skyBytes = p.Entries.GetValueOrDefault(sky) ?? throw new InvalidDataException(top.Notice.Text);
        Preview(top, skyBytes, true);
        Need(modified && !ShaderCopy.IsEnabled && p.ReadText(GuestShaders.Pipeline) == before &&
            p.ReadText(GuestShaders.Fragment) == baseCode, "import does not change code or passes");
        Undo();
        Need(!GuestShaderImages.Present(p) && top.Preview.Source == null, "undo sky import");
        Redo();
        Preview(top, skyBytes, true);
        await DropShaderPicture(top, Drop(jpg), _ => true);
        Preview(top, p.Entries[sky], false);
        Undo();
        Preview(top, skyBytes, true);
        await DropShaderPicture(top, Drop(jpg), _ =>
        {
            CodeEditor.Document.Insert(CodeEditor.Document.TextLength, "\n// changed during review\n");
            return true;
        });
        Need(p.Entries[sky].AsSpan().SequenceEqual(skyBytes) && top.Notice.IsVisible, "stale replacement rejected");
        Undo();
        Click(top.Remove);
        Need(!GuestShaderImages.Present(p) && top.Preview.Source == null, "remove image");
        Undo();
        Preview(top, skyBytes, true);
        await DropShaderPicture(sea, Drop(jpg), prompt => prompt.Contains("256 × 256", StringComparison.Ordinal));
        var waterBytes = p.Entries.GetValueOrDefault(water) ?? throw new InvalidDataException(sea.Notice.Text);
        Preview(sea, waterBytes, false);

        Click(ShaderCodeButton);
        const string note = "\n// Keep my code · vec3 sfShade(vec3 ignored, vec2 ignoredUV) {\n";
        CodeEditor.Document.Insert(CodeEditor.Document.TextLength, note);
        var kept = baseCode + note;
        Need(p.ReadText(GuestShaders.Fragment) == kept, "hand edit");
        var first = StudioModules[0];
        UseStudioModule(first, _ => false);
        Need(Libraries(p).Count == 0 && p.ReadText(GuestShaders.Fragment) == kept, "declined shader link");
        var other = p.Snapshot();
        other.SetText(GuestShaders.Fragment, first.Source + kept);
        try { PrepareShaderModule(other, first, out _); throw new InvalidOperationException("Duplicate symbol accepted."); }
        catch (InvalidDataException) { }
        UseStudioModule(first, _ => true);
        Need(Libraries(p).ContainsKey(first.Key), "first module linked");
        Undo();
        Need(p.ReadText(GuestShaders.Pipeline) == before && p.ReadText(GuestShaders.Fragment) == kept,
            "single undo restores the two documents");
        Redo();
        foreach (var module in StudioModules.Skip(1)) UseStudioModule(module, _ => true);
        var modules = Libraries(p);
        var fragment = p.ReadText(GuestShaders.Fragment);
        Need(modules.Count == 6 && fragment.EndsWith(note, StringComparison.Ordinal) &&
            StudioModules.All(m => modules[m.Key] == m.Source &&
                fragment.Contains($"#include \"{m.Key}\"", StringComparison.Ordinal) &&
                fragment.Contains($"rgb = {m.Function}(rgb, uv);", StringComparison.Ordinal)),
            "all six editable modules and the original source");
        const string edit = "\n// edited sky · eigen werk\n";
        OpenShaderLibraries(first.Key, probe: editor =>
        {
            Need(editor.Source.Text == first.Source && editor.Source.IsEnabled, "sky in existing GLSL editor");
            editor.Source.Document.Insert(editor.Source.Document.TextLength, edit);
            editor.UpdateLayout();
            CaptureValueForm(editor, output, "images-library.png");
            Click(editor.Apply);
        });
        Need(Libraries(p)[first.Key] == first.Source + edit && p.ReadText(GuestShaders.Fragment) == fragment,
            "edit only the selected module");
        _ = GuestShaders.SectionBytes(p);
        bool host = options.Contains("--shader-host");
        if (host) Need(await CheckShaderSources(), "v2 host · " + shaderError);
        Save(false);
        var stored = ProjectArchive.Load(file);
        Need(!modified && stored.Entries[sky].AsSpan().SequenceEqual(skyBytes) &&
            stored.Entries[water].AsSpan().SequenceEqual(waterBytes) &&
            Libraries(stored)[first.Key] == first.Source + edit, "saved image and source bytes");
        Click(sea.Remove);
        Save(false);
        Need(!ProjectArchive.Load(file).Entries.ContainsKey(water) && p.ReadText(GuestShaders.Fragment) == fragment,
            "removal persists without changing GLSL");
        Undo();
        Save(false);
        Open(file);
        var reopened = project ?? throw new InvalidDataException("Reopening failed.");
        Need(GuestShaderImages.Present(reopened) && Libraries(reopened).Count == 6 &&
            reopened.ReadText(GuestShaders.Fragment) == fragment && Libraries(reopened)[first.Key] == first.Source + edit,
            "reopen both images, six modules and custom source");
        Preview(Panel().Rows[sky], skyBytes, true);
        Preview(Panel().Rows[water], waterBytes, false);
        GuestShaderImageSmoke.Verify(reopened.Snapshot(), Path.Combine(output, "image-format"));
        var sizes = new List<object>();
        foreach (var language in new[] { "nl", "en" })
        {
            Run("language-" + language);
            bool nl = language == "nl";
            Width = nl ? MinWidth : 1440;
            Height = nl ? MinHeight : 910;
            FontSize = nl ? 16 : 13;
            await System.Windows.Threading.Dispatcher.Yield(DispatcherPriority.ApplicationIdle);
            var currentPanel = Panel();
            currentPanel.Pictures.IsExpanded = true;
            currentPanel.Modules.IsExpanded = true;
            await Layout(currentPanel.PictureTitle);
            CaptureValueForm(this, output, $"images-{language}-header.png");
            Fits(currentPanel.PictureTitle);
            foreach (var row in currentPanel.Rows.Values)
            {
                await Layout(row.Drop);
                Fits(row.Title);
                Fits(row.Prompt);
                CaptureValueForm(this, output, $"images-{language}-{row.Module.Function}.png");
                await Layout(row.Link);
                Fits((TextBlock)row.Link.Content);
                await Layout(row.Remove);
                sizes.Add(new { language, row.Module.Key, row.Drop.ActualWidth, row.Drop.ActualHeight });
            }
            await Layout(currentPanel.ModuleTitle);
            Fits(currentPanel.ModuleTitle);
            foreach (var action in currentPanel.Buttons.Values)
            {
                await Layout(action);
                Fits((TextBlock)action.Content);
            }
            CaptureValueForm(this, output, $"images-{language}-modules.png");
        }
        // Prefer the actual Laguna sample. Development builds may ship only
        // the three starter looks, so also support the linked-module fixture.
        var laguna = Path.Combine(AppContext.BaseDirectory, "Samples", "shader-studio", "Laguna.slyn");
        var lagunaHash = File.Exists(laguna) ? ProjectArchive.FileHash(laguna) : null;
        var fixture = lagunaHash == null ? reopened.Snapshot() : ReadShaderSample(laguna).Snapshot();
        const string key = "lib/water.glsl";
        if (lagunaHash == null)
        {
            var data = GuestShaderPipeline.Parse(fixture.ReadText(GuestShaders.Pipeline));
            data["libraries"]![key] = LagunaWater;
            fixture.SetText(GuestShaders.Pipeline, data.ToJsonString());
        }
        var tintPath = GuestWorkspace.CreateRecovered(fixture, Path.Combine(folder, "tint", "Water.slyn"));
        Open(tintPath);
        WaterTintPanel Picker() => Panel().Rows[water].Tint ?? throw new InvalidDataException("Missing tint controls.");
        var picker = Picker();
        var baseline = project!.Entries[GuestShaders.Pipeline].ToArray();
        Need(picker.Inputs.Visibility == Visibility.Visible && !picker.Reset.IsEnabled, "original Laguna module");
        picker.Hex.Text = "#xyz";
        Need(!picker.Apply.IsEnabled && picker.Error.Visibility == Visibility.Visible, "invalid hex");
        picker.Hex.Text = "#2D80DF";
        picker.Channels[0].Value = 15;
        picker.Strength.Value = 69;
        Need(picker.Hex.Text == "#0F80DF" && project.Entries[GuestShaders.Pipeline].AsSpan().SequenceEqual(baseline),
            "RGB preview should not write");
        // The click handler routes validation errors to the UI log. Run its read-only
        // preparation first so a budget regression reports the exact module and line.
        var expectedTint = PrepareWaterTint(Panel().Rows[water], false);
        Need(project.Entries[GuestShaders.Pipeline].AsSpan().SequenceEqual(baseline), "tint preflight should not write");
        Click(picker.Apply);
        var coloured = project.Entries[GuestShaders.Pipeline].ToArray();
        Need(!coloured.AsSpan().SequenceEqual(baseline) && project.ReadText(GuestShaders.Pipeline) == expectedTint,
            "apply the validated tint");
        Need(Libraries(project)[key].Contains("wet * 69.0 / 100.0"), "masked colour at 69 percent");
        Need(project.Entries[water].AsSpan().SequenceEqual(fixture.Entries[water]), "preserve original water image");
        Undo();
        Need(project.Entries[GuestShaders.Pipeline].AsSpan().SequenceEqual(baseline), "one undo restores original bytes");
        Redo();
        Need(project.Entries[GuestShaders.Pipeline].AsSpan().SequenceEqual(coloured), "one redo restores tint");
        if (host) Need(await CheckShaderSources(), "tinted water host · " + shaderError);
        Save(false);
        Open(tintPath);
        Need(Picker().Hex.Text == "#0F80DF" && Picker().Strength.Value == 69, "tint after reopen");
        foreach (var language in new[] { "nl", "en" })
        {
            Run("language-" + language);
            Width = language == "nl" ? MinWidth : 1440;
            FontSize = language == "nl" ? 16 : 13;
            Panel().Pictures.IsExpanded = true;
            picker = Picker();
            picker.Section.IsExpanded = true;
            await Layout(picker.Title);
            Fits(picker.Title);
            await Layout(picker.Hint);
            Fits(picker.Hint);
            await Layout(picker.Hex);
            await Layout(picker.Apply);
            Fits((TextBlock)picker.Apply.Content);
            Fits((TextBlock)picker.Reset.Content);
            CaptureValueForm(this, output, $"water-tint-{language}.png");
        }
        Click(Picker().Reset);
        Need(project!.Entries[GuestShaders.Pipeline].AsSpan().SequenceEqual(baseline), "byte-exact Laguna reset");
        EditPipeline(pipe => pipe["libraries"]![key] = LagunaWater + "// personal edit\n");
        var custom = project.ReadText(GuestShaders.Pipeline);
        Need(Picker().Inputs.Visibility == Visibility.Collapsed && Picker().Hint.Text.Length > 0, "custom source preserved");
        try { ApplyWaterTint(Panel().Rows[water], true); throw new InvalidOperationException("Custom reset accepted."); }
        catch (InvalidDataException) { }
        Need(project.ReadText(GuestShaders.Pipeline) == custom, "custom source changed");
        Undo();
        Save(false);
        Need(lagunaHash == null || ProjectArchive.FileHash(laguna) == lagunaHash, "Laguna sample changed");
        Need(ProjectArchive.FileHash(sample) == digest && !playtestRunning && shaderLink == null, "sample and playtest untouched");
        File.WriteAllText(Path.Combine(output, "images-pass.json"), JsonSerializer.Serialize(new
        {
            file = Path.GetRelativePath(output, file), source = digest, sky = skyBytes.Length, water = waterBytes.Length,
            libraries = modules.Keys, routedDragOver = true, routedDropRejection = true,
            staleRejected = true, undo = true, reopened = true, radianceSky = true, waterTint = true, lagunaHash, host, sizes, labels, launched = false
        }));
    }
}
