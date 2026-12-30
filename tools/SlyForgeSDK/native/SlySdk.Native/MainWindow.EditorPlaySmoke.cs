using System.Diagnostics;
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
    private async Task SmokeEditorPlay(string output, string[] arguments)
    {
        if (Directory.EnumerateFileSystemEntries(output).Any() || output.Contains(';'))
            throw new InvalidOperationException("Use an empty evidence directory.");
        bool us = arguments.Contains("--usa");
        bool probe = arguments.Contains("--viewport-probe");
        var game = installedGames.Single(item => item.Region == (us ? "USA" : "Europe"));
        var world = game.Worlds.Single(item => item.Code == "v_ext");
        UseInstallation(game);
        Run(us ? "language-en" : "language-nl");
        StartProject("Editor preview", "Studio QA", demo: false, includeSourceExamples: false);
        Run("worlds");
        Width = 1360;
        Height = 820;
        await Dispatcher.Yield(DispatcherPriority.ApplicationIdle);
        string file = Path.Combine(output, "editor-play.txt");
        void Note(string line) => File.AppendAllText(file, line + Environment.NewLine);
        void Check(bool success, string label)
        {
            if (!success) throw new InvalidOperationException(label);
            Note("PASS  " + label);
        }
        void Capture(FrameworkElement element, string name, string? shot = null)
        {
            UpdateLayout();
            var dpi = VisualTreeHelper.GetDpi(element);
            var image = new RenderTargetBitmap((int)Math.Round(element.ActualWidth * dpi.DpiScaleX),
                (int)Math.Round(element.ActualHeight * dpi.DpiScaleY),dpi.PixelsPerInchX,dpi.PixelsPerInchY,PixelFormats.Pbgra32);
            image.Render(element);
            if (shot != null)
            {
                var origin = WorldEditorSurface.TranslatePoint(new Point(),element);
                using var input = File.OpenRead(shot);
                var pixels = BitmapFrame.Create(input,BitmapCreateOptions.PreservePixelFormat,BitmapCacheOption.OnLoad);
                var layer = new DrawingVisual();
                using (var ctx = layer.RenderOpen()) ctx.DrawImage(pixels,new Rect(origin,WorldEditorSurface.RenderSize));
                image.Render(layer);
            }
            var png = new PngBitmapEncoder();
            png.Frames.Add(BitmapFrame.Create(image));
            using var stream = File.Create(Path.Combine(output,name));
            png.Save(stream);
        }
        async Task Until(Func<bool> done, string label, int seconds = 55)
        {
            var clock = Stopwatch.StartNew();
            while (!done())
            {
                if (clock.Elapsed.TotalSeconds > seconds) throw new TimeoutException(label);
                await Task.Delay(50);
            }
            Check(true,label);
        }
        foreach (bool nl in new[]{ true,false })
        {
            var dialog = new OriginalLevelPicker(this,nl,GameLabel(game),game.Worlds,world,true) { Width=536, Height=561 };
            dialog.Show();
            try
            {
                await Dispatcher.Yield(DispatcherPriority.ApplicationIdle);
                Capture((FrameworkElement)dialog.Content,nl ? "original-nl.png":"original-en.png");
                dialog.Query.Text = "v_ext";
                Check(dialog.SelectedWorld == world && dialog.Open.IsEnabled, "Search by world code");
                dialog.Query.Text = "___missing___";
                Check(dialog.SelectedWorld == null && !dialog.Open.IsEnabled, "Disable empty search");
                dialog.Query.Text = nl ? "Venetië" : "Venice";
                Check(dialog.Choices.Items.Count > 0 && dialog.SelectedWorld != null, "Search translated name");
            }
            finally { dialog.Close(); }
        }
        string picture = Path.Combine(output,"top.png");
        OpenWorldSelection(world,$"selectnear:-3100,3800,800;wait:22;top;wait:14;shot:{picture};wait:6");
        var session = nativeWorldSession ?? throw new InvalidOperationException("No live editor.");
        await WaitForNativeWorld(session, () => session.Ready && session.Above && File.Exists(picture)
            && session.Scene.Selection?.Primary > 0,TimeSpan.FromSeconds(110));
        await Dispatcher.Yield(DispatcherPriority.ApplicationIdle);
        var original = RequireSdkEditorWindow(session,dataOnly:false);
        var selected = session.Scene.Selection!.Primary;
        Check(PlayableEditor == session && WorldEditorSurface.IsVisible, "Active scene is the play target");
        Capture(Shell,"studio-original.png",picture);
        Check(LevelHeaderPlay.IsEnabled,"Play button enabled");
        string marker = session.Link("play.request");
        File.WriteAllText(marker,"bad");
        await Until(() => !File.Exists(marker), "Reject malformed play request");
        Check(currentEditorPlay == null && !playtestRunning,"Invalid request did not launch");
        var counts = probe ? 3 : 1;
        for (int i=0; i<counts; ++i)
        {
            var previous = currentEditorPlay;
            if (i==0)
            {
                File.WriteAllText(marker,"1");
                await Until(() => !File.Exists(marker), "Native Play request consumed");
            }
            else if (i==1)
            {
                var key = new KeyEventArgs(Keyboard.PrimaryDevice,PresentationSource.FromVisual(this)!,Environment.TickCount,Key.F5)
                    { RoutedEvent = Keyboard.PreviewKeyDownEvent };
                RaiseEvent(key);
                Check(key.Handled,"F5 handled by Studio");
            }
            else LevelHeaderPlay.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
            await Until(() => currentEditorPlay != previous,"Play started");
            var playing = currentEditorPlay!;
            try
            {
                await Until(() => EditorGame.Attached || playing.IsCompleted,"Child setup finished");
                Check(EditorGame.IsPlaying && EditorGame.Attached && EditorGame.View != 0 && !WorldEditorSurface.IsVisible,
                    "Child visible inside Studio with original editor hidden");
                var view = EditorGame.View;
                bool Fits() => GetClientRect(view, out var rect) && rect.Right > 300 && rect.Bottom > 220 &&
                    GetClientRect(EditorGame.Surface.Handle,out var box) &&
                    Math.Abs(rect.Right-box.Right)<=1 && Math.Abs(rect.Bottom-box.Bottom)<=1;
                await Until(Fits,"Child matches available pixels");
                Width = i%2 == 0 ? 1110 : 1510;
                Height = i%2 == 0 ? 660 : 870;
                await Dispatcher.Yield(DispatcherPriority.ApplicationIdle);
                await Until(Fits,"Resize follows Studio");
                File.WriteAllText(marker,"2");
                await Until(() => !File.Exists(marker),"Drop duplicate while playing");
                Check(view == EditorGame.View && currentEditorPlay == playing,"Repeated Play kept one game");
                if (!probe) await Until(() => Directory.EnumerateFiles(output,"frame_*.png").Any(), "Game rendered requested frame", 90);
                await Task.Delay(320);
                Check(VisualTreeHelper.GetDescendantBounds(EditorGame.Stop).Width <= EditorGame.ActualWidth,
                    "Stop fits the narrow viewport");
                if (i == 1) EditorGame.RequestStop();
                else EditorGame.Stop.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
                await playing.WaitAsync(TimeSpan.FromSeconds(50));
            }
            finally { if (!playing.IsCompleted) EditorGame.RequestStop(); }
            await Dispatcher.Yield(DispatcherPriority.ApplicationIdle);
            Check(!playtestRunning && !EditorGame.IsPlaying && EditorGame.View==0 && WorldEditorSurface.IsVisible,
                "Returned to editor");
            Check(nativeWorldSession == session && RequireSdkEditorWindow(session,false)==original && session.Above &&
                session.Scene.Selection?.Primary == selected && !session.Dirty, "Same live viewport, selection and projection");
            File.WriteAllText(marker,"2");
            await Until(() => !File.Exists(marker),"Drop stale request");
            Check(currentEditorPlay==playing && !playtestRunning,"No unintended auto-restart");
        }
        Note(probe ? "GLFW transport only. No gameplay measured." : "Real game process, isolated profile.");
    }
}
