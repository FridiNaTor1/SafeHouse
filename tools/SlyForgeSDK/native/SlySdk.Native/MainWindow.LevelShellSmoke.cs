using System.IO;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Input;
using System.Windows.Media;
using System.Windows.Media.Imaging;
using System.Windows.Threading;

namespace SlySdk.Native;

public partial class MainWindow
{
    private async Task SmokeLevelShell(string output)
    {
        if (output.Contains(';') || Directory.EnumerateFileSystemEntries(output).Any())
            throw new InvalidOperationException("Use an empty evidence directory without a semicolon.");
        Run("language-nl");
        var game = installedGames.Single(g => g.Region == "Europe");
        var world = game.Worlds.Single(w => w.Code == "v_ext");
        UseInstallation(game);
        StartProject("Venetië", "SlyForge", demo: false, includeSourceExamples: false);
        Run("worlds");
        Width = 1688;
        Height = 980;
        await Dispatcher.Yield(DispatcherPriority.ApplicationIdle);
        var originalConsole = Shell.RowDefinitions[4].Height;
        var originalExplorer = Workspace.ColumnDefinitions[0].Width;
        var street = Path.Combine(output, "street.png");
        var detail = Path.Combine(output, "selection.png");
        OpenWorldSelection(world, $"selectnear:-3100,3800,800;wait:35;shot:{street};frame;wait:28;shot:{detail}");
        var session = nativeWorldSession ?? throw new InvalidOperationException("Level session missing.");
        await WaitForNativeWorld(session, () => session.Ready && File.Exists(detail)
            && ReadNativeIndicator(session.Link("canvas.txt")) == "full", TimeSpan.FromSeconds(125));
        await Dispatcher.Yield(DispatcherPriority.ApplicationIdle);
        var child = RequireSdkEditorWindow(session, dataOnly: false);
        VerifyHeader();
        CaptureHost(street, "level-editor-nl.png");
        CaptureHost(detail, "level-selection-nl.png");

        Run("language-en");
        Width = 1110;
        Height = 660;
        await Dispatcher.Yield(DispatcherPriority.ApplicationIdle);
        VerifyHeader();
        PressF11();
        Require(!StudioMenu.IsVisible && !LevelHeader.IsVisible && LevelExitFocus.IsVisible && WorldEditorSurface.IsVisible
            && restoreWorkspaceLayout != null, "F11 did not expand the active level.");
        LevelExitFocus.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
        VerifyHeader();
        // The native child signals F11 through its per-session request file.
        // Exercise the receiving side separately from WPF's shortcut path.
        var focusRequest = session.Link("focus-request.txt");
        File.WriteAllText(focusRequest, "toggle");
        await WaitForNativeWorld(session, () => !File.Exists(focusRequest) && restoreWorkspaceLayout != null, TimeSpan.FromSeconds(15));
        Require(LevelExitFocus.IsVisible && !LevelHeader.IsVisible, "Native F11 request was ignored.");
        PressF11();
        VerifyHeader();

        LevelHeaderPanels.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
        await WaitForNativeWorld(session, () => ReadNativeIndicator(session.Link("canvas.txt")) == "docked", TimeSpan.FromSeconds(15));
        UpdateLayout();
        Require(MainToolbar.IsVisible && ProjectExplorerDock.IsVisible && WorldViewTabs.IsVisible
            && WorldOutput.IsVisible && LevelHeaderCompact.IsVisible && !LevelHeader.IsVisible,
            "The Studio panels were not restored.");
        WorldOutput.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
        UpdateLayout();
        Require(OutputWorkspace.IsVisible, "Console toggle unavailable.");
        PressF11();
        PressF11();
        Require(ProjectExplorerDock.IsVisible && OutputWorkspace.IsVisible, "F11 lost a Studio panel.");
        LevelHeaderCompact.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
        await WaitForNativeWorld(session, () => ReadNativeIndicator(session.Link("canvas.txt")) == "full", TimeSpan.FromSeconds(15));
        VerifyHeader();
        Run("world-objects");
        await worldIndexTask;
        UpdateLayout();
        Require(MainToolbar.IsVisible && !LevelHeader.IsVisible && ProjectExplorerDock.IsVisible && OutputWorkspace.IsVisible
            && Shell.RowDefinitions[4].Height == originalConsole && Workspace.ColumnDefinitions[0].Width == originalExplorer,
            "Leaving the level did not restore the Studio layout.");
        Run("world-live");
        VerifyHeader();
        Require(nativeWorldSession == session && RequireSdkEditorWindow(session, dataOnly: false) == child && !session.Dirty,
            "Switching panels restarted or modified the level.");
        LevelHeaderBack.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
        UpdateLayout();
        Require(current == "overview" && MainToolbar.IsVisible && !LevelHeader.IsVisible
            && beforeLevelConsole == null && restoreWorkspaceLayout == null, "The Studio return action lost the workspace.");
        File.AppendAllText(Path.Combine(output, "level-shell.txt"),
            "PASS · native PAL v_ext · NL and EN · compact and expanded · F11 keyboard, request, button · console and splitter restore · one unchanged native viewport");

        static void Require(bool ok, string issue)
        {
            if (!ok) throw new InvalidOperationException(issue);
        }

        void PressF11()
        {
            var key = new KeyEventArgs(Keyboard.PrimaryDevice, PresentationSource.FromVisual(this)!, Environment.TickCount, Key.F11)
                { RoutedEvent = Keyboard.PreviewKeyDownEvent };
            RaiseEvent(key);
            UpdateLayout();
            Require(key.Handled, "F11 did not reach Studio.");
        }

        void VerifyHeader()
        {
            UpdateLayout();
            var origin = WorldEditorSurface.TranslatePoint(new Point(), Shell);
            Require(LevelHeader.IsVisible && StudioMenu.IsVisible && !MainToolbar.IsVisible && !LevelExitFocus.IsVisible && !ProjectExplorerDock.IsVisible
                && !OutputWorkspace.IsVisible && !LegacyLevelHeading.IsVisible && !DocumentHeading.IsVisible
                && !WorldSelectionStrip.IsVisible && origin.Y is > 60 and <= 76 && origin.X <= 1
                && WorldEditorSurface.ActualWidth >= Shell.ActualWidth - 2, $"Duplicate level UI or misaligned viewport {origin}.");
            var left = LevelHeaderFiles.TranslatePoint(new Point(LevelHeaderFiles.ActualWidth,0), Shell);
            var right = LevelHeaderView.TranslatePoint(new Point(), Shell);
            Require(left.X <= right.X + 1 && LevelHeaderView.ActualWidth >= LevelHeaderView.DesiredSize.Width - 1
                && LevelHeaderFiles.ActualWidth >= LevelHeaderFiles.DesiredSize.Width - 1, "The level toolbar overlaps.");
            foreach (var control in LevelHeaderFiles.Children.OfType<Button>().Concat(LevelHeaderView.Children.OfType<Button>()))
                Require(control.IsVisible && control.ActualHeight >= 28 && control.ActualWidth >= 28
                    && control.TranslatePoint(new Point(control.ActualWidth,0), Shell).X <= Shell.ActualWidth,
                    $"Clipped level action {control.Name}.");
            Require(LevelHeaderPlay.IsEnabled == GameToolbarButton.IsEnabled && LevelHeaderPlayKey.Text == ShortcutKey("playtest"),
                "Level Playtest is out of sync.");
        }

        void CaptureHost(string nativePath, string name)
        {
            // RenderTargetBitmap omits child HWNDs. Insert the actual GL frame at
            // the measured child bounds, at native pixel size, in the WPF capture.
            var dpi = VisualTreeHelper.GetDpi(Shell);
            var origin = WorldEditorSurface.TranslatePoint(new Point(), Shell);
            using var source = File.OpenRead(nativePath);
            var pixels = BitmapFrame.Create(source, BitmapCreateOptions.PreservePixelFormat, BitmapCacheOption.OnLoad);
            Require(GetClientRect(child, out var bounds) && Math.Abs(pixels.PixelWidth - bounds.Right) <= 1
                && Math.Abs(pixels.PixelHeight - bounds.Bottom) <= 1,
                $"Native frame {pixels.PixelWidth}×{pixels.PixelHeight} differs from child {bounds.Right}×{bounds.Bottom}.");
            var result = new RenderTargetBitmap((int)Math.Round(Shell.ActualWidth * dpi.DpiScaleX),
                (int)Math.Round(Shell.ActualHeight * dpi.DpiScaleY), dpi.PixelsPerInchX, dpi.PixelsPerInchY, PixelFormats.Pbgra32);
            result.Render(Shell);
            var layer = new DrawingVisual();
            using (var draw = layer.RenderOpen())
                draw.DrawImage(pixels, new Rect(origin, new Size(pixels.PixelWidth / dpi.DpiScaleX, pixels.PixelHeight / dpi.DpiScaleY)));
            result.Render(layer);
            var png = new PngBitmapEncoder();
            png.Frames.Add(BitmapFrame.Create(result));
            using var file = File.Create(Path.Combine(output, name));
            png.Save(file);
            File.AppendAllText(Path.Combine(output, "level-shell.txt"),
                $"{name} · {result.PixelWidth}×{result.PixelHeight} · child {bounds.Right}×{bounds.Bottom} · origin {origin}{Environment.NewLine}");
        }
    }
}
