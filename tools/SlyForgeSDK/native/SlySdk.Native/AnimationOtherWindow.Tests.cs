using System.Globalization;
using System.IO;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Media;
using System.Windows.Media.Imaging;
using System.Windows.Threading;
using Game = SlySdk.Native.SafeHouseInstallations.Installation;

namespace SlySdk.Native;

public partial class AnimationOtherWindow
{
    // STA only. Drive the real event handlers with a fresh catalogue and no
    // installation writes, native preview sessions, modal pickers or saves.
    internal static async Task SmokeUi(Game game, string directory, bool english)
    {
        if (Application.Current?.Dispatcher.CheckAccess() != true)
            throw new InvalidOperationException("Run the motion UI check on the Studio dispatcher.");
        var window = new AnimationOtherWindow(game, english)
        {
            ShowInTaskbar = false, ShowActivated = false, WindowStartupLocation = WindowStartupLocation.Manual,
            Left = -16000, Top = -16000
        };
        var folder = Path.Combine(directory, "motion-ui-" + (english ? "en-" : "nl-") + Guid.NewGuid().ToString("N"));
        AnimationOther.VerifyDestination(game, Path.Combine(folder, "probe.slyn"), false);
        Directory.CreateDirectory(folder);
        var evidence = new List<string>();
        void Check(bool success, string label)
        {
            if (!success) throw new InvalidDataException($"Motion UI: {label}. {window.Status.Text} {window.ValueHint.Text}");
            evidence.Add("PASS " + label);
        }
        static void Click(Button b)
        {
            if (!b.IsEnabled || !b.IsVisible) throw new InvalidDataException($"Unavailable control {b.Name}: {b.Content}");
            b.RaiseEvent(new RoutedEventArgs(Button.ClickEvent, b));
        }
        static IEnumerable<DependencyObject> Descendants(DependencyObject root)
        {
            for (int i = 0; i < VisualTreeHelper.GetChildrenCount(root); i++)
            {
                var child = VisualTreeHelper.GetChild(root, i);
                yield return child;
                foreach (var descendant in Descendants(child)) yield return descendant;
            }
        }
        async Task Shot(string name, int width, int height)
        {
            window.Width = width;
            window.Height = height;
            window.UpdateLayout();
            await Dispatcher.Yield(DispatcherPriority.ApplicationIdle);
            window.UpdateLayout();
            var root = (FrameworkElement)window.Content;
            foreach (var c in Descendants(root).OfType<Control>()
                .Where(c => c.IsVisible && c is Button or CheckBox or ComboBox or TextBox))
            {
                var bounds = c.TransformToAncestor(root).TransformBounds(new Rect(c.RenderSize));
                if (bounds.Left < -2 || bounds.Right > root.ActualWidth + 2 || bounds.Width < 10)
                    throw new InvalidDataException($"Control {c.Name} outside {root.ActualWidth} DIP: {bounds}.");
                if (c is Button { Content: string label } b)
                {
                    var metrics = new FormattedText(label, CultureInfo.CurrentUICulture, FlowDirection.LeftToRight,
                        new Typeface(b.FontFamily, b.FontStyle, b.FontWeight, b.FontStretch), b.FontSize, b.Foreground,
                        VisualTreeHelper.GetDpi(b).PixelsPerDip);
                    if (metrics.Width > b.ActualWidth - b.Padding.Left - b.Padding.Right + 2)
                        throw new InvalidDataException($"Button label is cropped: {label}.");
                }
            }
            var pic = new RenderTargetBitmap((int)Math.Ceiling(root.ActualWidth),
                (int)Math.Ceiling(root.ActualHeight), 96, 96, PixelFormats.Pbgra32);
            pic.Render(root);
            var encoder = new PngBitmapEncoder();
            encoder.Frames.Add(BitmapFrame.Create(pic));
            using var png = File.Create(Path.Combine(folder, name + ".png"));
            encoder.Save(png);
            evidence.Add($"PASS {name} visible control widths at {width}x{height}");
        }
        try
        {
            window.Show();
            for (int wait = 0; window.index == null && wait < 1800; wait++) await Task.Delay(100);
            var data = window.index ?? throw new InvalidDataException("Motion catalogue did not open.");
            Check(data.Issues.Count == 0 && data.WorldsRead == game.Worlds.Count, "catalogue loaded all levels");
            Check(window.Records.Items.Count == data.Entries.Count && window.SourceEntry?.Cid == 130,
                "all sources and initial level animation");
            var first = data.Entries.First(e => e.Cid == 130 && e.Lanes.Any(l => l.Values.Count > 4
                && l.Values[0].Encoding == AnimationOther.Storage.Float));
            window.World.SelectedIndex = 1 + game.Worlds.ToList().FindIndex(w => w == first.Part.World);
            window.Type.SelectedIndex = 1;
            window.Search.Text = "#" + first.Oid;
            window.Records.SelectedItem = first;
            window.Track.SelectedItem = first.Lanes.First(l => l.Values.Count > 4
                && l.Values[0].Encoding == AnimationOther.Storage.Float);
            Check(window.SourceEntry == first && window.Timed, "level, type, search and track selection");
            Click(window.Next);
            var field = window.Current!;
            var original = field.Original;
            window.ValueBox.Text = "NaN";
            Click(window.Apply);
            Check(field.Value == original && window.pending && !window.SaveCopy.IsEnabled && !window.Library.IsEnabled,
                "invalid number blocked without committing or losing input");
            Click(window.CancelInput);
            window.ValueBox.Text = original == 12.5f ? "13,5" : "12,5";
            Click(window.Apply);
            Check(field.Changed && window.Export.IsEnabled && window.SaveCopy.IsEnabled, "decimal comma and commit");
            await Shot("track", 1110, 754);
            Click(window.Undo);
            Check(field.Value == original && !window.Export.IsEnabled, "undo restores original");
            Click(window.Redo);
            Check(field.Changed && window.changedCount == 1, "redo restores only one source");
            Click(window.ResetEntry);
            Check(!field.Changed && !window.Export.IsEnabled, "restore entire source");
            Click(window.Clear);
            window.Type.SelectedIndex = 2;
            Check(window.SourceEntry?.Cid == 132 && window.EditPane.Visibility == Visibility.Collapsed
                && window.Related.Children.Count > 0, "state logic protected, linked animations available");
            var parent = window.SourceEntry!;
            Click((Button)window.Related.Children[0]);
            Check(window.SourceEntry?.Parent == parent.Oid && window.SourceEntry.Part == parent.Part,
                "state opens a real child in its own part");
            await Shot("child", 760, 570);
            window.Type.SelectedIndex = 3;
            Check(window.SourceEntry?.Cid == 9 && !window.Timed, "path has no invented clock");
            window.Type.SelectedIndex = 4;
            Check(window.SourceEntry?.Cid == 138 && window.Current?.Encoding == AnimationOther.Storage.Seconds, "fade phases");
            window.ValueBox.Text = "-1";
            Click(window.Apply);
            Check(window.pending && !window.Export.IsEnabled, "negative duration refused");
            Click(window.CancelInput);
            await Shot("fade", 960, 660);
            window.Type.SelectedIndex = 5;
            Check(window.SourceEntry?.Cid == 5 && window.Navigation.Visibility == Visibility.Collapsed, "static camera has no playback");
            window.Search.Text = "#-999999999";
            Check(window.Records.Items.Count == 0 && window.EditPane.Visibility == Visibility.Collapsed, "empty results clear editor");
            Click(window.Clear);
            Check(window.Records.Items.Count == data.Entries.Count && !window.Export.IsEnabled, "filters recover all records");
            File.WriteAllLines(Path.Combine(folder, "checks.txt"), evidence);
            Console.WriteLine($"motion-other-ui ok {game.Region} {(english ? "EN" : "NL")} {evidence.Count} checks {folder}");
        }
        finally
        {
            window.Closing -= window.OnClosing;
            window.Close();
        }
    }
}
