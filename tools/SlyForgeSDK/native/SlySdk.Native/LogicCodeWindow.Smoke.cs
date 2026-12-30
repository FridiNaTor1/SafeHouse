using System.IO;
using System.Windows;
using System.Windows.Automation;
using System.Windows.Controls;
using System.Windows.Input;
using System.Windows.Threading;

namespace SlySdk.Native;

public partial class MainWindow
{
    internal static void CaptureLogicCode(LogicCodeWindow editor, string output, string name) =>
        CaptureValueForm(editor, output, name);
}

internal partial class LogicStudioWindow
{
    // Called after the private seven-node fixture. Exercise the same modal
    // entry points as a user. Don't touch the clipboard or open a file picker.
    private void CheckNodeCode(string output, string literal, Action<bool,string> require)
    {
        string tag = nl ? "nl" : "en";
        string before = Revision(Document);
        string generated = LogicCodeBridge.Generate(Document,nl);
        var span = LogicCodeBridge.Span(Document,literal,generated);
        var fragment = generated.Substring(span.Start,span.Length);
        int start = generated.IndexOf("125.0f",span.Start,span.Length,StringComparison.Ordinal);
        require(start >= 0 && fragment.Contains("limitNumber("),"number maps to emitted C++");
        string changed = generated.Remove(start,3).Insert(start,"135");
        static void Click(Button b)
        {
            if (!b.IsEnabled) throw new InvalidOperationException("Disabled button "+b.Name);
            b.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
        }
        void Visit(Action open, Action<LogicCodeWindow> check)
        {
            var job = Dispatcher.InvokeAsync(() =>
            {
                var dialog = OwnedWindows.OfType<LogicCodeWindow>().Single();
                try { check(dialog); }
                finally
                {
                    if (dialog.IsVisible)
                    {
                        if (dialog.Source.IsReadOnly) Click(dialog.Switch);
                        dialog.Source.Text = generated;
                        dialog.Close();
                    }
                }
            },DispatcherPriority.ApplicationIdle);
            open();
            if (job.Status == DispatcherOperationStatus.Pending)
            {
                job.Abort();
                throw new InvalidOperationException("C++ window did not open. "+Notice.Text);
            }
            job.Task.GetAwaiter().GetResult();
        }

        SelectCard(Document.Nodes.Single(n => n.Id == literal));
        var entry = CardMenu(ActiveNode!,cards[literal].Body).Items.OfType<MenuItem>()
            .Single(i => AutomationProperties.GetAutomationId(i) == "logic-code."+literal);
        int count = history.Count;
        Visit(() => entry.RaiseEvent(new RoutedEventArgs(MenuItem.ClickEvent)),editor =>
        {
            var src = editor.Source;
            require(!src.IsReadOnly && src.SelectedText == fragment && editor.CopyText == fragment &&
                src.SelectionStart == span.Start && src.SyntaxHighlighting != null,
                "node context menu selects its C++ and copies only the marked fragment");
            MainWindow.CaptureLogicCode(editor,output,tag+"-node-code.png");
            src.Document.Replace(start,3,"135");
            const string freeEdit = "\n// custom\n";
            src.Document.Insert(src.Document.TextLength,freeEdit);
            Click(editor.Apply);
            require(editor.IsVisible && src.Text == changed+freeEdit && Revision(Document) == before &&
                history.Count == count, "free C++ stays editable after refused conversion");
            var file = Path.Combine(output,tag+"-custom.cpp");
            editor.SaveCopyTo(file);
            bool protectedCopy = false;
            try { editor.SaveCopyTo(file); }
            catch (IOException) { protectedCopy = true; }
            require(protectedCopy && File.ReadAllText(file) == src.Text,
                "standalone C++ copy contains all edits and never overwrites an existing file");
            src.Document.Remove(changed.Length,freeEdit.Length);
            Click(editor.Apply);
            require(!editor.IsVisible && ActiveNode is { Value:135 } && history.Count == count+1,
                "supported code edit updates the selected node in one graph step");
        });

        var input = PresentationSource.FromVisual(this) ?? throw new InvalidOperationException("No visual source.");
        KeyEventArgs KeyPress(Key key) => new(Keyboard.PrimaryDevice,input,Environment.TickCount,key)
            { RoutedEvent = Keyboard.PreviewKeyDownEvent };
        HandleShortcut(KeyPress(Key.Z),ModifierKeys.Control,Board);
        require(Revision(Document) == before,"Ctrl+Z restores the graph before the C++ edit");
        Visit(() => RaiseEvent(KeyPress(Key.F7)),editor =>
            require(editor.Source.SelectedText == fragment,"F7 returns to the selected node source"));

        var archive = LogicSource.Project(Document,nl);
        archive.SetText(GuestWorkspace.CppMain,changed);
        var fileName = Path.Combine(output,tag+"-custom.slyn");
        var hash = archive.SaveChecked(fileName,null);
        var loaded = LogicProject.Read(fileName,nl);
        Reset(loaded.Document.Clone(),loaded);
        SelectNode(literal);
        Visit(() => Click(CodeTool),editor =>
        {
            require(!loaded.CanReplace && editor.Protection.IsVisible && editor.Switch.IsVisible,
                "toolbar identifies custom project source");
            Click(editor.Switch);
            require(editor.Source.IsReadOnly && editor.Source.Text == changed,
                "saved C++ is separate from the regenerated graph");
            Click(editor.Import);
            require(!editor.Source.IsReadOnly && editor.Source.Text == changed,"saved C++ can be used as a draft");
            Click(editor.Apply);
            require(!editor.IsVisible && ActiveNode is { Value:135 },"custom value imported without changing the original");
        });
        bool blocked = false;
        try { SaveTo(fileName); }
        catch (IOException) { blocked = true; }
        require(blocked && CurrentFile is { CanReplace:false } && ProjectArchive.FileHash(fileName) == hash,
            "custom .slyn and saved C++ remain byte-identical after import");

        var signal = NewDocument();
        signal.Nodes.AddRange([
            new() { Id="wet",Kind=LogicKind.WaterEnter }, new() { Id="send",Kind=LogicKind.SendSignal,Text="alarm" },
            new() { Id="receive",Kind=LogicKind.OnSignal,Text="alarm" },
            new() { Id="notify",Kind=LogicKind.Message,Text="Water" }]);
        signal.Wires.AddRange([new("wet","next","send","in"),new("receive","next","notify","in")]);
        var names = LogicCodeWindow.NamesIn(LogicCodeBridge.Generate(signal,nl));
        require(names.Contains("trigger_alarm") && names.Contains("SLY_ENTITY_WATER_ENTER") &&
            !names.Contains("SLY_ENTITY_BURN"), "completion names come from active trigger definitions and flags");
    }
}
