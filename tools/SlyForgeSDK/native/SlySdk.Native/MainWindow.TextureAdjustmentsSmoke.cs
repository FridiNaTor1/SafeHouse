using System.IO;
using System.Windows;
using System.Windows.Automation.Peers;
using System.Windows.Automation.Provider;
using System.Windows.Controls;
using System.Windows.Controls.Primitives;
using System.Windows.Media;
using System.Windows.Media.Imaging;
using System.Windows.Threading;

namespace SlySdk.Native;

public partial class MainWindow
{
    private async Task SmokeTextureAdjustments(string output)
    {
        static void Check(bool success, string reason)
        {
            if (!success) throw new InvalidDataException(reason);
        }

        static void Click(Button b)
        {
            Check(b.IsEnabled, "Disabled " + b.Name);
            b.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
        }

        static byte[] First(BitmapSource image)
        {
            byte[] pixel = new byte[4];
            new FormatConvertedBitmap(image, PixelFormats.Bgra32, null, 0)
                .CopyPixels(new Int32Rect(0,0,1,1), pixel, 4, 0);
            return pixel;
        }

        const string original = "assets/textures/swatches.png";
        const string copy = "assets/textures/variant.png";
        var report = new List<string>();
        Width = 1080;
        Height = 720;
        foreach (var language in new[] { "nl", "en" })
        {
            Run("language-" + language);
            StartProject("Texture adjustment", "SlyForge", false, includeSourceExamples: false);
            var file = Path.Combine(output, $"adjusted-{language}.slyn");
            int width = language == "nl" ? 160 : 960, height = width * 3 / 4;
            var pixels = new byte[width * height * 4];
            for (int y = 0; y < height; y++)
            for (int x = 0; x < width; x++)
            {
                var i = (y * width + x) * 4;
                pixels[i] = (byte)(30 + y * 220 / height);
                pixels[i+1] = (byte)(70 + x * 170 / width);
                pixels[i+2] = (byte)(90 + (x * 6 / width + y * 6 / height) % 2 * 120);
                pixels[i+3] = (byte)(x > width * 3 / 4 ? 0 : 180);
            }
            var encoder = new PngBitmapEncoder();
            encoder.Frames.Add(BitmapFrame.Create(BitmapSource.Create(width,height,96,96,PixelFormats.Bgra32,null,pixels,width*4)));
            using var buffer = new MemoryStream();
            encoder.Save(buffer);
            var image = buffer.ToArray();
            project!.Entries[original] = image;
            textureMappings["160x120_0000000000000000.png"] = original;
            WriteProject(file, false);
            Show("textures");
            AssetSource.SelectedIndex = 0;
            await Dispatcher.Yield(DispatcherPriority.ApplicationIdle);
            Check(TextureAdjustButton.IsVisible && textureAsset?.Value == original, "No project texture adjustment action.");
            Check(AdjustmentSource(new BrowserItem("Game", original, Source:"SafeHouse")) == null &&
                AdjustmentSource(new BrowserItem("Game", original, Usage:new TextureUse("model",texture!,[]))) == null &&
                AdjustmentSource(new BrowserItem("Mod", original, Usage:new TextureUse("model",texture!,[],image))) == image,
                "Incorrect ownership classification.");
            await Capture(Path.Combine(output, $"textures-{language}.png"));

            void Exercise(bool commit)
            {
                Exception? error = null;
                bool opened = false;
                var timer = new DispatcherTimer { Interval = TimeSpan.FromSeconds(15) };
                timer.Tick += (_, _) =>
                {
                    timer.Stop();
                    var failed = OwnedWindows.OfType<TextureAdjustmentWindow>().SingleOrDefault();
                    error = new InvalidDataException("Adjustment did not close. " + failed?.Hint.Text);
                    failed?.Close();
                };
                _ = Dispatcher.InvokeAsync(() =>
                {
                    var editor = OwnedWindows.OfType<TextureAdjustmentWindow>().SingleOrDefault();
                    if (editor == null) return;
                    opened = true;
                    try
                    {
                        if (language == "nl")
                        {
                            editor.Width = editor.MinWidth;
                            editor.Height = editor.MinHeight;
                            editor.FontSize = 15;
                        }
                        editor.UpdateLayout();
                        Check(!editor.SaveCopy.IsEnabled && editor.Picture.ActualHeight > 45 && editor.NewName.ActualWidth > 65
                            && editor.SaveCopy.ActualWidth >= editor.SaveCopy.DesiredSize.Width - 2
                            && editor.Rows.ActualWidth <= editor.SettingsPane.ViewportWidth + 1 && editor.SettingsPane.ScrollableHeight < 1,
                            "Adjustment controls clipped or invalid initial state.");
                        var red = editor.Controls[0];
                        red.RaiseEvent(new DragStartedEventArgs(0,0) { RoutedEvent = Thumb.DragStartedEvent });
                        red.Value = 12;
                        red.Value = 30;
                        red.RaiseEvent(new DragCompletedEventArgs(0,0,false) { RoutedEvent = Thumb.DragCompletedEvent });
                        Click(editor.Undo);
                        Check(red.Value == 0 && !editor.Undo.IsEnabled, "Slider drag was not one undo step.");
                        Click(editor.Redo);
                        if (!commit)
                        {
                            ((IInvokeProvider)new ButtonAutomationPeer(editor.Cancel).GetPattern(PatternInterface.Invoke)).Invoke();
                            return;
                        }
                        editor.Controls[1].Value = 6;
                        editor.Controls[2].Value = -15;
                        editor.Controls[3].Value = 50;
                        editor.Controls[4].Value = 14;
                        editor.Controls[5].Value = 140;
                        Click(editor.Undo);
                        Click(editor.Undo);
                        Check(editor.Controls[5].Value == 100 && editor.Controls[4].Value == 0, "Incorrect levels undo.");
                        Click(editor.Reset);
                        Check(!editor.SaveCopy.IsEnabled, "Reset kept changes.");
                        Click(editor.Undo);
                        if (language == "nl")
                        {
                            Check(First((BitmapSource)editor.Picture.Source).SequenceEqual(new byte[] {15,76,120,90}), "Incorrect preview.");
                            editor.Original.IsChecked = true;
                            Check(First((BitmapSource)editor.Picture.Source).SequenceEqual(new byte[] {30,70,90,180}), "Incorrect comparison.");
                            editor.Original.IsChecked = false;
                            editor.Channel.SelectedIndex = 4;
                            Check(First((BitmapSource)editor.Picture.Source).SequenceEqual(new byte[] {90,90,90,255}), "Incorrect alpha preview.");
                            editor.Channel.SelectedIndex = 0;
                        }
                        foreach (var invalid in new[] { "../bad", "SWATCHES", "con", "bad:name", "" })
                        {
                            editor.NewName.Text = invalid;
                            Check(!editor.SaveCopy.IsEnabled, "Unsafe name accepted.");
                        }
                        editor.NewName.Text = "variant";
                        CaptureValueForm(editor, output, $"adjustments-{language}.png");
                        editor.Channel.SelectedIndex = 1;
                        Click(editor.SaveCopy);
                    }
                    catch (Exception issue) { error = issue; editor.Close(); }
                }, DispatcherPriority.ApplicationIdle);
                timer.Start();
                try { Click(TextureAdjustButton); }
                finally { timer.Stop(); }
                if (error != null) throw error;
                Check(opened, "No adjustments editor opened. " + Status.Text);
            }

            var before = project.Entries.Count;
            Exercise(false);
            Check(!modified && !project.Entries.ContainsKey(copy) && project.Entries.Count == before, "Cancel changed the project.");
            Exercise(true);
            Check(modified && textureAsset?.Value == copy && project.Entries.Count == before + 1 &&
                textureMappings.Single().Value == original && project.Entries[original].SequenceEqual(image),
                "Copy changed source, mapping or selection. " + Status.Text);
            WriteProject(file,false);
            var saved = ProjectArchive.Load(file);
            var result = PngPixels(saved.Entries[copy]);
            Check(saved.Entries[original].SequenceEqual(image) && result.PixelWidth == width && result.PixelHeight == height &&
                First(result).SequenceEqual(new byte[] {15,76,120,90}), "PNG round trip changed dimensions or BGRA values.");
            var actual = new byte[pixels.Length];
            new FormatConvertedBitmap(result, PixelFormats.Bgra32, null, 0).CopyPixels(actual, width * 4, 0);
            for (int i = 0; i < pixels.Length; i += 4)
                Check(actual[i] == pixels[i] - 15 && actual[i+1] == pixels[i+1] + 6 && actual[i+2] == pixels[i+2] + 30
                    && actual[i+3] == pixels[i+3] / 2, "A channel or pixel moved during PNG encoding.");
            report.Add($"{language} · {width} × {height} · source, cancel, ownership, history, alpha, copy, reopen PASS");
        }
        File.WriteAllLines(Path.Combine(output, "adjustments-ok.txt"), report);
    }
}
