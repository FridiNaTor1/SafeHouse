using System.IO;
using System.Text;
using System.Windows;
using System.Windows.Automation;
using System.Windows.Input;
using System.Windows.Media;
using ICSharpCode.AvalonEdit.Document;
using Microsoft.Win32;

namespace SlySdk.Native;

internal partial class LogicCodeWindow : Window
{
    private readonly bool nl, hasNode;
    private readonly LogicDocument graph;
    private readonly Func<LogicDocument,bool> accept;
    private readonly string? generated;
    private readonly TextDocument draft;
    private readonly TextDocument? archive;
    private readonly (int Start,int Length) span;
    private TextAnchor? start, end;
    private string? saved;
    private bool applied;
    private string T(string dutch, string english) => nl ? dutch : english;
    private bool Reading => Source.Document == archive;
    private bool Changed => generated != null && draft.Text != generated;
    private bool Anchored => !Reading && start is { IsDeleted:false } && end is { IsDeleted:false } && end.Offset > start.Offset;

    internal LogicCodeWindow(LogicStudioWindow owner, bool dutch, LogicDocument doc, string caption, bool selected,
        (int Start,int Length) selection, string? code, string? existing, bool protectedFile, Func<LogicDocument,bool> apply)
    {
        nl = dutch;
        hasNode = selected;
        graph = doc;
        accept = apply;
        generated = code;
        span = selection;
        draft = new TextDocument(code ?? "");
        if (existing != null && existing != code) archive = new TextDocument(existing);
        InitializeComponent();
        Owner = owner;
        ShowActivated = owner.ShowActivated;
        var area = MainWindow.ComponentWorkArea(owner);
        MinWidth = Math.Min(MinWidth,area.Width*.98);
        MinHeight = Math.Min(MinHeight,area.Height*.96);
        Width = Math.Min(Width,area.Width*.96);
        Height = Math.Min(Height,area.Height*.94);
        Title = doc.Name + "  ·  C++  ·  Logic Studio";
        Caption.Text = caption;
        Caption.ToolTip = caption;
        Wrap.Content = T("Regelterugloop","Word wrap");
        Search.Content = T("Zoeken","Find");
        Search.ToolTip = "Ctrl+F";
        SaveCopy.Content = T("Bewaar .cpp…","Save .cpp…");
        SaveCopy.ToolTip = T("Bewaar het hele bestand onder een nieuwe naam · Ctrl+S",
            "Save the entire file under a new name · Ctrl+S");
        Apply.Content = T("Naar knopen","Apply to nodes");
        Apply.ToolTip = T("Pas herkende waarden toe in het schema · Ctrl+Enter",
            "Apply supported values to the graph · Ctrl+Enter");
        Dismiss.Content = T("Sluiten","Close");
        Import.Content = T("Gebruik als concept","Use as draft");
        Import.ToolTip = T("Vervang het concept door de bewaarde bron. Ctrl+Z herstelt het vorige concept.",
            "Replace the draft with the saved source. Ctrl+Z restores the previous draft.");
        Jump.Content = T("Naar knoop","Go to node");
        Jump.ToolTip = "F7";
        Protection.Visibility = protectedFile ? Visibility.Visible : Visibility.Collapsed;
        ProtectionText.Text = generated == null
            ? T("Het schema is onvolledig. Je ziet alleen de bewaarde bron. Kies Controleren in Logic Studio.",
                "The graph is incomplete. Only the saved source is available. Choose Validate in Logic Studio.")
            : T("Dit project bevat eigen wijzigingen. Bewaar het schema als kopie om de oorspronkelijke .slyn intact te houden.",
                "This project contains custom changes. Save the graph as a copy to preserve the original .slyn.");
        Switch.Visibility = archive != null && generated != null ? Visibility.Visible : Visibility.Collapsed;
        if (owner.Owner is MainWindow shell) Source.SyntaxHighlighting = shell.LogicCppHighlighting;
        Source.Options.HighlightCurrentLine = true;
        Source.TextArea.TextView.CurrentLineBackground = (Brush)FindResource("Raised");
        Source.TextArea.TextView.CurrentLineBorder = null;
        Source.TextArea.SelectionBrush = (Brush)FindResource("Selected");
        Source.TextArea.Caret.PositionChanged += (_,_) => Position.Text =
            T("Regel ","Line ") + Source.TextArea.Caret.Line + T("  ·  Kolom ","  ·  Col ") + Source.TextArea.Caret.Column;
        Source.TextArea.SelectionChanged += (_,_) => CopyCaption();
        Find.Attach(Source,!nl);
        AutomationProperties.SetName(Source,T("C++-broncode","C++ source"));
        Source.Document = generated == null ? archive! : draft;
        Source.IsReadOnly = Reading;
        AnchorNode();
        draft.TextChanged += (_,_) =>
        {
            if (!Changed && !Anchored) AnchorNode();
            RefreshControls();
        };
        RefreshControls();
        Loaded += (_,_) => JumpToNode();
        Closed += (_,_) => completion?.Close();
        Closing += (_,e) =>
        {
            if (applied || draft.Text == generated || draft.Text == saved || generated == null) return;
            e.Cancel = MessageBox.Show(this,T("Concept sluiten en de niet-bewaarde C++-wijzigingen weggooien?",
                "Close the draft and discard unsaved C++ changes?"),Title,
                MessageBoxButton.YesNo, MessageBoxImage.Warning,MessageBoxResult.No) != MessageBoxResult.Yes;
        };
    }

    private void AnchorNode()
    {
        if (span.Length <= 0 || span.Start < 0 || span.Start + span.Length > draft.TextLength) return;
        start = draft.CreateAnchor(span.Start);
        start.MovementType = AnchorMovementType.BeforeInsertion;
        end = draft.CreateAnchor(span.Start+span.Length);
        end.MovementType = AnchorMovementType.AfterInsertion;
    }

    private void JumpToNode()
    {
        Source.Focus();
        if (!Anchored) return;
        int offset = start!.Offset;
        Source.Select(offset,end!.Offset-offset);
        Source.ScrollToLine(draft.GetLineByOffset(offset).LineNumber);
    }

    private void Report(string message, string ink = "Muted")
    {
        Status.Text = message;
        Status.Foreground = (Brush)FindResource(ink);
        Status.ToolTip = message;
        if (Status.Parent is System.Windows.Controls.ScrollViewer scroll) scroll.ScrollToTop();
    }

    private void CopyCaption() => Copy.Content = Source.SelectionLength > 0
        ? T("Kopieer selectie","Copy selection") : T("Kopieer alles","Copy all");

    private void RefreshControls()
    {
        Origin.Text = GuestWorkspace.CppMain + "  ·  " + (Reading
            ? T("Bewaarde bron","Saved source") : T("Code uit het schema","Code from graph"));
        Switch.Content = Reading ? T("Terug naar concept","Back to draft") : T("Bekijk bewaarde bron","View saved source");
        Import.Visibility = Reading && generated != null ? Visibility.Visible : Visibility.Collapsed;
        Jump.Visibility = hasNode && !Reading ? Visibility.Visible : Visibility.Collapsed;
        Jump.IsEnabled = Anchored;
        Apply.IsEnabled = !Reading && Changed;
        State.Text = Reading ? T("Alleen-lezen","Read-only") :
            Changed ? T("Concept gewijzigd","Draft changed") : T("Bewerkbaar","Editable");
        CopyCaption();
        if (Reading) Report(T("Dit is de bron uit het geopende project. Je kunt deze apart kopiëren of bewaren.",
            "This is the source from the opened project. You can copy it or save it separately."));
        else if (hasNode && !Anchored && !Changed) Report(T("Geen unieke coderegel voor deze knoop. Je ziet het volledige bestand.",
            "This node has no unique line of code. The complete file is shown."));
        else Report(T("Wijzig waarden, berichten of triggernamen overal op dezelfde manier. Bewaar vrije C++ apart. Ctrl+Spatie toont namen uit het schema.",
            "Change values, messages or trigger names consistently throughout the file. Save custom C++ separately. Ctrl+Space lists graph names."));
    }

    private void SwitchSource(object sender, RoutedEventArgs e)
    {
        if (archive == null || generated == null) return;
        completion?.Close();
        Source.Document = Reading ? draft : archive;
        Source.IsReadOnly = Reading;
        RefreshControls();
        JumpToNode();
    }

    private void ImportSaved(object sender, RoutedEventArgs e)
    {
        if (archive == null || generated == null || !Reading) return;
        if (Changed && draft.Text != saved && MessageBox.Show(this,
            T("Je concept heeft niet-bewaarde wijzigingen. Vervangen door de bewaarde bron?",
                "Your draft contains unsaved changes. Replace it with the saved source?"),
            Title,MessageBoxButton.YesNo,MessageBoxImage.Question,MessageBoxResult.No) != MessageBoxResult.Yes) return;
        SwitchSource(sender,e);
        draft.Replace(0,draft.TextLength,archive.Text);
        Report(T("Bron overgenomen. Ctrl+Z herstelt het vorige concept. Het oorspronkelijke project blijft intact.",
            "Source copied. Ctrl+Z restores the previous draft. The original project is preserved."));
    }

    private void ApplyClick(object sender, RoutedEventArgs e)
    {
        if (!Apply.IsEnabled || Reading) return;
        try
        {
            if (!LogicCodeBridge.TryConvert(graph,draft.Text,out var next,out var reason,nl))
            {
                Report(reason,"Warning");
                return;
            }
            if (!accept(next))
            {
                Report(T("Het schema is gewijzigd. Bewaar je concept apart en open de code opnieuw.",
                    "The graph changed. Save this draft separately and reopen the code."),"Warning");
                return;
            }
            applied = true;
            Close();
        }
        catch (Exception issue) { Report(issue.Message,"Warning"); }
    }

    private void JumpClick(object sender, RoutedEventArgs e) => JumpToNode();
    private void SearchClick(object sender, RoutedEventArgs e) => Find.Open();
    private void DismissClick(object sender, RoutedEventArgs e) => Close();

    internal string CopyText => Source.SelectionLength > 0 ? Source.SelectedText : Source.Text;
    private void CopyClick(object sender, RoutedEventArgs e)
    {
        try
        {
            Clipboard.SetText(CopyText);
            Report(T("Gekopieerd naar het klembord.","Copied to clipboard."),"Good");
        }
        catch (Exception issue) { Report(issue.Message,"Warning"); }
    }

    internal void SaveCopyTo(string path)
    {
        path = Path.GetFullPath(path);
        if (!Path.GetExtension(path).Equals(".cpp",StringComparison.OrdinalIgnoreCase))
            throw new InvalidDataException(T("Kies een nieuw .cpp-bestand.","Choose a new .cpp file."));
        ProjectArchive.ValidatePath(Path.GetFileName(path));
        for (var dir = Directory.GetParent(path); dir != null; dir = dir.Parent)
            if (File.Exists(Path.Combine(dir.FullName,GuestWorkspace.Marker)))
                throw new IOException(T("Kies een map buiten de C++-werkmap.","Choose a folder outside the C++ checkout."));
        if (File.Exists(path)) throw new IOException(T("Deze naam bestaat al. Kies een nieuwe naam.",
            "That file already exists. Choose a new name."));
        string text = Source.Text;
        byte[] bytes = new UTF8Encoding(false,true).GetBytes(text);
        // Never replace a project source, even if a file appears during the save.
        var temp = Path.Combine(Path.GetDirectoryName(path)!,Path.GetRandomFileName());
        var stream = new FileStream(temp,FileMode.CreateNew,FileAccess.Write,FileShare.None);
        try
        {
            using (stream)
            {
                stream.Write(bytes);
                stream.Flush(true);
            }
            File.Move(temp,path);
        }
        finally { if (File.Exists(temp)) File.Delete(temp); }
        if (!Reading) saved = text;
        Report(T("Kopie bewaard in ","Copy saved to ") + path,"Good");
    }

    private void SaveClick(object sender, RoutedEventArgs e)
    {
        var dialog = new SaveFileDialog { Filter = "C++|*.cpp", DefaultExt = ".cpp", AddExtension = true,
            FileName = "logic.cpp", OverwritePrompt = false, CreateTestFile = false };
        PortableProjects.Configure(dialog);
        if (dialog.ShowDialog(this) != true) return;
        try { SaveCopyTo(dialog.FileName); }
        catch (Exception issue) { Report(issue.Message,"Warning"); }
    }

    private void KeyPressed(object sender, KeyEventArgs e)
    {
        if (e.Handled || completion != null) return;
        if (Keyboard.Modifiers == ModifierKeys.Control)
        {
            if (e.Key == Key.F) Find.Open();
            else if (e.Key == Key.S) SaveClick(sender,e);
            else if (e.Key == Key.Enter) ApplyClick(sender,e);
            else if (e.Key == Key.Space && Source.IsKeyboardFocusWithin && !Reading) CompleteName();
            else return;
        }
        else if (Keyboard.Modifiers != ModifierKeys.None) return;
        else if (e.Key == Key.F7 && Anchored) JumpToNode();
        else if (e.Key == Key.Escape && !Find.IsVisible) Close();
        else return;
        e.Handled = true;
    }
}
