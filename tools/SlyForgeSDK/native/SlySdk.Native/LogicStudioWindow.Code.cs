using System.IO;
using System.Windows;
using System.Windows.Automation;
using System.Windows.Input;
using ICSharpCode.AvalonEdit.Highlighting;

namespace SlySdk.Native;

public partial class MainWindow
{
    internal IHighlightingDefinition LogicCppHighlighting => cppHighlighting;
}

internal partial class LogicStudioWindow
{
    private void CodeToolLoaded(object sender, RoutedEventArgs e)
    {
        CodeTool.ToolTip = T("Open de C++-code bij de geselecteerde knoop · F7",
            "Open C++ at the selected node · F7");
        AutomationProperties.SetName(CodeTool,T("C++-code openen","Open C++ code"));
        PreviewKeyDown -= CodeKey;
        PreviewKeyDown += CodeKey;
    }

    private void CodeKey(object sender, KeyEventArgs e)
    {
        if (e.Handled || e.Key != Key.F7 || Keyboard.Modifiers != ModifierKeys.None) return;
        e.Handled = true;
        if (!e.IsRepeat && CodeTool.IsEnabled) CodeToolClick(sender,e);
    }

    private void CodeToolClick(object sender, RoutedEventArgs e)
    {
        var focused = sockets.FirstOrDefault(x => x.Value.Target.IsKeyboardFocused).Key;
        OpenNodeCode(focused != null ? Document.Nodes.Find(n => n.Id == focused.Node) : ActiveNode);
    }

    private void OpenNodeCode(LogicNode? target)
    {
        if (busy || refreshing || drag != null || !NumbersReady()) return;
        if (target != null && !Document.Nodes.Contains(target)) return;
        if (port != null) ArmPort(null);
        try
        {
            // The archive may contain a separately edited translation unit. Keep
            // that snapshot independent from the current graph and its draft.
            var protectedFile = CurrentFile is { CanReplace:false };
            string? existing = CurrentFile is { CanReplace:false } file && file.Archive.Entries.ContainsKey(GuestWorkspace.CppMain)
                ? file.Archive.ReadText(GuestWorkspace.CppMain) : null;
            var baseline = Revision(Document);
            string? generated;
            try { generated = LogicCodeBridge.Generate(Document,nl); }
            catch (InvalidDataException) when (existing != null) { generated = null; }
            var span = target == null || generated == null ? (0,0) : LogicCodeBridge.Span(Document,target.Id,generated);
            string caption = target == null ? Document.Name : $"#{Document.Nodes.IndexOf(target)+1}  {KindName(target.Kind)}";
            bool Accept(LogicDocument converted)
            {
                if (busy || drag != null || Revision(Document) != baseline) return false;
                if (Revision(converted) == baseline) return true;
                Edit(() => Document = converted);
                if (!ReferenceEquals(Document,converted)) return false;
                SetNotice(protectedFile
                    ? T("Waarden toegepast. Bewaar het schema als kopie. De oorspronkelijke bron blijft intact.",
                        "Values applied. Save the graph as a copy. The original source is preserved.")
                    : T("Waarden toegepast. Ctrl+Z herstelt het schema. Ctrl+S bewaart het project.",
                        "Values applied. Ctrl+Z restores the graph. Ctrl+S saves the project."));
                return true;
            }
            var editor = new LogicCodeWindow(this,nl,Document,caption,target != null,span,generated,existing,protectedFile,Accept);
            MainWindow.WithAssistant(editor);
        }
        catch (InvalidDataException issue)
        {
            SetNotice(T("Kies Controleren en los eerst de fout op. ", "Choose Validate and resolve this issue first. ") + issue.Message,true);
        }
        catch (Exception issue) { SetNotice(issue.Message,true); }
    }
}
