using System.IO;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Media;
using System.Windows.Media.Imaging;
using System.Windows.Threading;
using ICSharpCode.AvalonEdit;

namespace SlySdk.Native;

public partial class MainWindow
{
    private async Task SmokeSourceWindows(string output)
    {
        const string main = "src/main.cpp", other = "src/message.cpp";
        var archive = project!;
        OpenText(GuestWorkspace.Manifest);
        var chooser = Dispatcher.InvokeAsync(() =>
        {
            var dialog=OwnedWindows.OfType<Window>().Single(w=>w.IsVisible && w.Content is DockPanel);
            var prompt=(DockPanel)dialog.Content;
            var input=prompt.Children.OfType<TextBox>().Single();
            input.Text="message.cpp:2";
            dialog.DialogResult=true;
        }, DispatcherPriority.ApplicationIdle);
        ShowSourceChooser(false);
        await chooser;
        if (sourcePath != other || CodeEditor.TextArea.Caret.Line != 2)
            throw new InvalidOperationException("Go to file:line did not reach the other source file.");
        var before = archive.ReadText(main);
        OpenText(main);
        FloatCodeButton.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
        var window = sourceWindows[main];
        var dock = (DockPanel)window.Content;
        var copy = dock.Children.OfType<TextEditor>().Single();
        OpenSourceWindow(main);
        if (sourceWindows.Count != 1 || copy.Document != CodeEditor.Document || copy.SyntaxHighlighting == null)
            throw new InvalidOperationException("The secondary view must reuse the current source buffer.");
        OpenText(other);
        copy.AppendText("\n// shared draft 1\n// shared draft 2\n");
        if (!archive.ReadText(main).Contains("shared draft 2") || CodeEditor.Text.Contains("shared draft"))
            throw new InvalidOperationException("Detached edits were written to the wrong file.");
        var bar = dock.Children.OfType<SourceFindBar>().Single();
        bar.Open();
        bar.FindBox.Text="shared DRAFT";
        bar.Next.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
        if (copy.SelectedText!="shared draft") throw new InvalidOperationException("Case-insensitive find failed.");
        bar.ReplaceBox.Text="verified";
        bar.ReplaceAll.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
        if (!archive.ReadText(main).Contains("verified 2")) throw new InvalidOperationException("Secondary replace failed.");
        await Dispatcher.Yield(DispatcherPriority.ApplicationIdle);
        var dpi = VisualTreeHelper.GetDpi(dock);
        var bitmap = new RenderTargetBitmap((int)Math.Ceiling(dock.ActualWidth*dpi.DpiScaleX),
            (int)Math.Ceiling(dock.ActualHeight*dpi.DpiScaleY),dpi.PixelsPerInchX,dpi.PixelsPerInchY,PixelFormats.Pbgra32);
        bitmap.Render(dock);
        var encoder = new PngBitmapEncoder();
        encoder.Frames.Add(BitmapFrame.Create(bitmap));
        using(var file = File.Create(Path.Combine(output,"source-window.png"))) encoder.Save(file);
        OpenText(main);
        CodeEditor.Undo();
        if (!copy.Text.Contains("shared draft 1")) throw new InvalidOperationException("Undo is not shared.");
        CodeEditor.Undo();
        if (copy.Text!=before || archive.ReadText(main)!=before) throw new InvalidOperationException("Shared undo diverged.");
        OpenText(GuestWorkspace.Manifest);
        if (!SymbolRows.Items.Cast<CodeSymbol>().Any(s=>s.Field=="$.id"))
            throw new InvalidOperationException("Manifest fields missing.");
        if (ReadJsonOutline("{\"test\":[{\"name\":\"é\",\n\"value\":123}]}","test[0].value").Single() is not { Line:2 })
            throw new InvalidOperationException("JSON fields need correct byte offsets and paths.");
        OpenSourceWindow(GuestWorkspace.Manifest);
        await Capture(Path.Combine(output,"source-json.png"));
        WriteProject(projectPath!,false);
        Open(projectPath!);
        if (window.IsVisible || sourceWindows.Count>0 || project?.ReadText(main)!=before)
            throw new InvalidOperationException("Detached documents survived project switch.");
        File.WriteAllText(Path.Combine(output,"source-windows-pass.txt"),
            "PASS | C++ and JSON floating views | cross-file edits | find + replace | undo | nested fields | save and reopen");
    }
}
