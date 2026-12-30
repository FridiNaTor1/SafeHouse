using System.IO;
using System.Windows;
using System.Windows.Automation;
using System.Windows.Controls;
using System.Windows.Input;
using System.Windows.Media;
using System.Windows.Media.Imaging;
using System.Windows.Threading;

namespace SlySdk.Native;

public partial class ModelBuilderWindow
{
    internal static async Task SmokeModelInspector(Window owner, string output)
    {
        static void Check(bool success, string message)
        {
            if (!success) throw new InvalidDataException(message);
        }
        static void Click(Button button)
        {
            Check(button.IsVisible && button.IsEnabled, "Unavailable action " + button.Name);
            button.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
        }
        static void Capture(FrameworkElement view, string path)
        {
            var dpi = VisualTreeHelper.GetDpi(view);
            // WPF renders the content grid at its layout offset, including the outer window margin.
            var bitmap = new RenderTargetBitmap((int)Math.Ceiling((view.ActualWidth + view.Margin.Left + view.Margin.Right) * dpi.DpiScaleX),
                (int)Math.Ceiling((view.ActualHeight + view.Margin.Top + view.Margin.Bottom) * dpi.DpiScaleY), dpi.PixelsPerInchX, dpi.PixelsPerInchY, PixelFormats.Pbgra32);
            bitmap.Render(view);
            var encoder = new PngBitmapEncoder();
            encoder.Frames.Add(BitmapFrame.Create(bitmap));
            using var stream = File.Create(path);
            encoder.Save(stream);
        }

        Directory.CreateDirectory(output);
        foreach (bool en in new[] { true, false })
        {
            string language = en ? "en" : "nl";
            await SmokeModelUv(owner, output, en, Click, Capture);
            var editor = new ModelBuilderWindow(new ModelBuilderDocument("Studio", []), en, File.ReadAllBytes, false)
                { Owner = owner, ShowInTaskbar = false, ShowActivated = false };
            try
            {
                editor.Show();
                await Dispatcher.Yield(DispatcherPriority.ApplicationIdle);
                Click(editor.MaterialTab);
                Snapshot("empty");
                Check(editor.InspectorEmpty.IsVisible && !editor.ColorHex.IsVisible, "Empty surface controls still visible");
                Click(editor.SelectOrCreatePart);
                editor.UpdateLayout();
                Check(editor.MaterialFields.IsVisible && editor.UvMaterialPreview.Source != null &&
                    editor.SelectionName.Text == (en ? "Box" : "Blok"), "Creation did not preserve the material panel");
                Click(editor.PickColor);
                editor.ColorHex.Text = "#Bad";
                Check(editor.ColorError.IsVisible && !editor.ApplySurface.IsEnabled, "Incomplete color accepted");
                editor.ColorHex.Text = "#3388BB";
                editor.GreenChannel.Value = 204;
                editor.UvScaleU.Text = "0.75";
                editor.UvOffsetV.Text = "0.125";
                var previous = editor.UvMaterialPreview.Source;
                await Task.Delay(180);
                await Dispatcher.Yield(DispatcherPriority.ApplicationIdle);
                Check(!ReferenceEquals(previous, editor.UvMaterialPreview.Source) && editor.ColorHex.Text == "#33CCBB" &&
                    editor.ColorSwatch.Background is SolidColorBrush { Color.G: 204 }, "RGB, swatch or preview failed");
                Click(editor.ApplySurface);
                Check(editor.SelectedPart is { Hex: "#33CCBB", UvScale.U: .75, UvOffset.V: .125 }, "Surface commit failed");
                Click(editor.UndoEdit);
                Check(editor.SelectedPart?.Hex == "#AD90EB" && editor.UvOffsetV.Text == "0", "Surface undo failed");
                Click(editor.RedoEdit);
                Snapshot("material");
                Click(editor.ResetUv);
                Check(editor.UvScaleU.Text == "1" && editor.UvOffsetV.Text == "0" &&
                    editor.SelectedPart?.UvScale.U == .75, "Reset must remain pending until Apply");
                Click(editor.ApplySurface);
                Click(editor.PickColor);
                var tiles = new PngBitmapEncoder();
                tiles.Frames.Add(BitmapFrame.Create(BitmapSource.Create(2, 2, 96, 96, PixelFormats.Bgra32, null,
                    new byte[] { 255,255,255,255, 75,85,127,255, 75,85,127,255, 255,255,255,255 }, 8)));
                using var buffer = new MemoryStream();
                tiles.Save(buffer);
                editor.ApplyPartTexture(buffer.ToArray());
                Snapshot("texture");
                Check(editor.TextureSize.Text == "2 × 2 px" && editor.TextureLibrary.Items.Count == 1, "Texture dimensions or palette missing");
                Click(editor.RemoveTexture);
                Check(editor.SelectedPart?.Png == null && !editor.RemoveTexture.IsVisible, "Clear texture failed");
                Click(editor.TransformTab);
                Snapshot("transform");
                if (Keyboard.Modifiers == ModifierKeys.None)
                {
                    editor.TransformTab.RaiseEvent(new KeyEventArgs(Keyboard.PrimaryDevice, PresentationSource.FromVisual(editor), 0, Key.Right)
                        { RoutedEvent = Keyboard.PreviewKeyDownEvent });
                    Check(editor.VertexFields.IsVisible && editor.ActiveInspectorTab == editor.VertexTab, "Right arrow did not select Vertices");
                    Click(editor.TransformTab);
                }
                editor.PartList.SelectedIndex = -1;
                Check(editor.InspectorEmpty.IsVisible && !editor.TransformFields.IsVisible, "Selection state stale");
                Click(editor.SelectOrCreatePart);
                Check(editor.parts.Length == 1 && editor.SelectedPart is not null, "Re-select duplicated the part");
                Click(editor.DoorMotionTab);
                Click(editor.GoToMounts);
                Check(editor.AttachmentFields.IsVisible && !editor.AttachmentList.IsVisible, "Mount shortcut failed");
                Click(editor.AddAttachment);
                editor.AttachmentKind.SelectedIndex = 2;
                Click(editor.ApplyAttachment);
                Click(editor.DoorMotionTab);
                Click(editor.AddDoorMotion);
                Check(editor.DoorMotionInputs.IsVisible, "Hinge workflow failed");
                editor.Width = editor.MinWidth;
                editor.Height = 620;
                // Exercise a narrow dock and a 125% layout transform independently of the monitor DPI.
                var dock = editor.InspectorDock;
                ((Grid)dock.Parent).ColumnDefinitions[Grid.GetColumn(dock)].Width = new GridLength(272);
                dock.LayoutTransform = new ScaleTransform(1.25, 1.25);
                foreach (Button tab in editor.InspectorTabs.Children)
                {
                    tab.Focus();
                    Click(tab);
                    await Dispatcher.Yield(DispatcherPriority.ApplicationIdle);
                    Check(editor.InspectorMode.Text == (string)tab.Content && !string.IsNullOrEmpty(AutomationProperties.GetName(tab))
                        && AutomationProperties.GetAcceleratorKey(tab).StartsWith("Alt+"), "Missing tab name or shortcut");
                    Snapshot("narrow-" + tab.Tag);
                    CheckLayout(dock);
                }
                void CheckLayout(FrameworkElement element)
                {
                    if (!element.IsVisible) return;
                    if (element is Button or TextBox or TextBlock { Text.Length: > 0 } or ComboBox or CheckBox)
                    {
                        double left = element.TranslatePoint(default, dock).X;
                        Check(left >= -1 && left + element.ActualWidth <= dock.ActualWidth + 1 && element.ActualWidth > 0,
                            $"{language} · {editor.InspectorMode.Text} · {element.Name} outside dock at {left}+{element.ActualWidth}/{dock.ActualWidth}");
                    }
                    foreach (var child in LogicalTreeHelper.GetChildren(element).OfType<FrameworkElement>()) CheckLayout(child);
                }
                void Snapshot(string state)
                {
                    editor.UpdateLayout();
                    Capture((FrameworkElement)editor.Content, Path.Combine(output, $"inspector-{language}-{state}.png"));
                }
            }
            finally
            {
                editor.dirty = false;
                editor.Close();
            }
        }
        File.WriteAllText(Path.Combine(output, "inspector.txt"), "EN + NL · empty, selection, all six modes, RGB, UV, undo/redo, hinge, narrow 125% layout PASS");
    }
}
