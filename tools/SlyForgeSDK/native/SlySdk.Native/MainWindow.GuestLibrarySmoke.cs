using System.IO;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Media;
using System.Windows.Media.Imaging;
using System.Windows.Threading;

namespace SlySdk.Native;

public partial class MainWindow
{
    private async Task SmokeGuestLibraryUI(string output, string first, string update, bool play = false)
    {
        if (LibraryMenu.Tag as string != "guestLibrary" || LibraryTestMenu.Tag as string != "guestLibrary")
            throw new InvalidOperationException("Library commands missing.");
        var root = Path.GetFullPath(Path.Combine(output, Guid.NewGuid().ToString("N"), "Mods"));
        Directory.CreateDirectory(root);
        var original = GuestWorkspace.Hash(File.ReadAllBytes(first));
        var replacement = GuestWorkspace.Hash(File.ReadAllBytes(update));
        var originalDigest = (await Task.Run(() => GuestLibrary.Inspect(first))).Digest;
        var replacementDigest = (await Task.Run(() => GuestLibrary.Inspect(update))).Digest;
        if (originalDigest == replacementDigest) throw new InvalidDataException("Pass two distinct builds of the same mod.");
        var results = new List<string>();
        Run("language-nl");
        var library = new GuestLibraryWindow(this, T, "Europe");
        library.Show();
        try
        {
            Require(!library.Add.IsEnabled && !library.Launch.IsEnabled && library.Folder == null, "Implicit folder");
            await CaptureLibrary("choose-nl");
            await library.LoadFolder(root);
            Require(library.Add.IsEnabled && library.Installed.Items.Count == 0, "Empty folder");
            var invalid = Path.Combine(output, Guid.NewGuid().ToString("N") + ".sly3mod");
            File.WriteAllText(invalid, "Test invalid package");
            await library.Review(Path.GetFullPath(invalid));
            Require(library.Feedback.Text.Length > 0 && !library.Install.IsVisible && !library.Launch.IsEnabled
                && library.Installed.Items.Count == 0 && library.Add.IsEnabled, "Invalid package rejected");
            await library.Review(first);
            Require(library.Install.IsEnabled && library.Install.IsVisible && library.Rights.Text.Length > 0
                && library.Fingerprint.Text == originalDigest, "Inspect");
            await CaptureLibrary("review-nl");
            await Click(library.Install);
            Require(!library.Launch.IsEnabled && library.Grant.IsVisible && library.Installed.Items.Count == 1, "Install disabled");
            await Click(library.Grant);
            Require(library.Launch.IsEnabled && library.Disable.IsVisible, "Enable");
            await library.Review(first);
            Require(!library.Install.IsEnabled && !library.Launch.IsEnabled, "Duplicate");
            await Click(library.Back);
            await Click(library.Disable);
            Require(!library.Launch.IsEnabled && library.Grant.IsVisible, "Disable");
            await Click(library.Grant);
            await library.Review(update);
            await Click(library.Install);
            Require(!library.Launch.IsEnabled && library.Rollback.IsVisible && library.Grant.IsVisible
                && library.Fingerprint.Text == replacementDigest, "Replace disabled");
            await CaptureLibrary("updated-nl");
            library.Width = 680;
            library.Height = 460;
            library.FontSize = 15;
            await CaptureLibrary("updated-compact-nl");
            await Click(library.Rollback);
            Require(!library.Launch.IsEnabled && library.Grant.IsVisible
                && library.Fingerprint.Text == originalDigest, "Rollback disabled");
            await Click(library.Grant);
            await Click(library.Refresh);
            Require(library.Launch.IsEnabled, "Persisted grant");
        }
        finally { library.Close(); }

        Run("language-en");
        library = new GuestLibraryWindow(this, T, "USA") { Width = 680, Height = 460, FontSize = 15 };
        Exception? error = null;
        library.Loaded += async (_, _) =>
        {
            try
            {
                await library.LoadFolder(root);
                var installed = (await Task.Run(() => GuestLibrary.List(root))).Single();
                Require(library.Launch.IsEnabled == installed.Regions.Contains("USA"), "Region selection");
                library.Region.SelectedIndex = 0;
                Require(library.Launch.IsEnabled && library.TargetRegion == "Europe", "PAL selection");
                await CaptureLibrary("active-compact-en");
                library.Launch.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
            }
            catch (Exception problem) { error = problem; library.Close(); }
        };
        bool launch = library.ShowDialog() == true;
        if (error != null) throw error;
        Require(launch && library.Folder == root && library.TargetRegion == "Europe", "Playtest request");
        if (play)
        {
            var evidence = Path.GetFullPath(Path.Combine(output, "Play"));
            Directory.CreateDirectory(evidence);
            await StartLibraryPlaytest(library.Folder!, library.TargetRegion, evidence);
            var log = File.ReadAllText(Path.Combine(evidence, "game.log"));
            Require(!playtestRunning && File.Exists(Path.Combine(evidence, "flight.png")) &&
                log.Contains("ability guest initialized") && log.Contains("jetpack: start") &&
                log.Contains("jetpack: stop") && log.Contains("guest stopped, HUD 0 bytes") &&
                !log.Contains("quarantined") && System.Text.RegularExpressions.Regex.IsMatch(log,
                    @"ability: [1-9]\d* behavior frame responses"), "SDK to PAL Test World");
        }
        Require(original == GuestWorkspace.Hash(File.ReadAllBytes(first))
            && replacement == GuestWorkspace.Hash(File.ReadAllBytes(update)), "Input preserved");
        File.WriteAllText(Path.Combine(output, "guest-library-ui-pass.txt"), "PASS " + string.Join(" | ", results));

        void Require(bool ok, string step)
        {
            if (!ok) throw new InvalidOperationException($"{step}: {library.Feedback.Text}");
            results.Add(step);
        }

        async Task Click(Button button)
        {
            if (!button.IsEnabled || !button.IsVisible) throw new InvalidOperationException($"Unavailable: {button.Name} {library.Feedback.Text}");
            button.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
            while (!library.Surface.IsEnabled) await Task.Delay(20);
            library.UpdateLayout();
        }

        Task CaptureLibrary(string file) => CaptureLibraryWindow(library, output, file);
    }

    private static async Task CaptureLibraryWindow(GuestLibraryWindow library, string output, string file)
    {
        await Dispatcher.Yield(DispatcherPriority.ApplicationIdle);
        library.UpdateLayout();
        var view = library.Surface;
        foreach (var button in new[] { library.Add, library.Choose, library.Refresh, library.Install, library.Back,
            library.Grant, library.Disable, library.Rollback, library.Solo, library.Launch, library.Done }.Where(button => button.IsVisible))
        {
            var bounds = button.TransformToAncestor(view).TransformBounds(new Rect(button.RenderSize));
            var border = (Border)VisualTreeHelper.GetChild(button, 0);
            if (border.Child is not ContentPresenter caption || caption.DesiredSize.Width > caption.ActualWidth + 1
                || caption.DesiredSize.Height > caption.ActualHeight + 1 || VisualTreeHelper.GetClip(caption) != null)
                throw new InvalidOperationException($"Clipped caption: {button.Name}");
            var margin = button.Margin;
            if (bounds.Left < -1 || bounds.Top < -1 || bounds.Right > view.ActualWidth + 1
                || bounds.Bottom > view.ActualHeight + 1 || button.ActualWidth + 1 < button.DesiredSize.Width - margin.Left - margin.Right
                || button.ActualHeight + 1 < button.DesiredSize.Height - margin.Top - margin.Bottom)
                throw new InvalidOperationException($"Clipped action: {button.Name}");
        }
        var dpi = VisualTreeHelper.GetDpi(view);
        var bitmap = new RenderTargetBitmap((int)(view.ActualWidth * dpi.DpiScaleX), (int)(view.ActualHeight * dpi.DpiScaleY),
            dpi.PixelsPerInchX, dpi.PixelsPerInchY, PixelFormats.Pbgra32);
        bitmap.Render(view);
        var encoder = new PngBitmapEncoder();
        encoder.Frames.Add(BitmapFrame.Create(bitmap));
        using var stream = File.Create(Path.Combine(output, file + ".png"));
        encoder.Save(stream);
    }
}
