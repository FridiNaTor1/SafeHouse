using ICSharpCode.AvalonEdit.Document;
using ICSharpCode.AvalonEdit.Highlighting;
using System.IO;
using System.Windows;
using System.Windows.Automation;
using System.Windows.Controls;
using System.Windows.Input;

namespace SlySdk.Native;

public partial class ShaderLibraryEditor : Window
{
    private readonly ShaderLibraryDraft draft;
    private readonly bool dutch;
    private readonly Dictionary<string, TextDocument> documents = new(StringComparer.Ordinal);
    private bool ready, loading;
    private readonly bool needsCopy;
    internal Func<Window, (string Path, string Text)[], bool>? ApplyEdits { get; init; }
    internal bool Applied { get; private set; }
    internal bool SmokeProbe { get; init; }

    internal ShaderLibraryEditor(ProjectArchive source, IHighlightingDefinition syntax, bool nl,
        string? active = null, int line = 1, int column = 1)
    {
        draft = new ShaderLibraryDraft(source);
        fileSource = source.Snapshot();
        needsCopy = !draft.Enabled;
        dutch = nl;
        InitializeComponent();
        Title = T("Lokale GLSL-bibliotheken", "Local GLSL libraries") + " · Shader Studio";
        Explanation.Text = T(
            "De bibliotheken staan als tekst in pipeline.json. Gebruik een geschikte v2-host. Oudere hosts weigeren deze uitbreiding. Kies per bibliotheek een doel of kopieer de include. Common en fragment delen één fase.",
            "Libraries are text inside pipeline.json. Use a compatible v2 host. Earlier hosts reject this extension. Choose a destination or copy the include. Common and fragment share a stage.");
        Source.SyntaxHighlighting = syntax;
        Enable.Content = T("Inschakelen", "Enable");
        Example.Content = T("Voorbeeld", "Example");
        Example.ToolTip = T("Voeg glow(c) en de include in post.frag toe. Je bestaande functie blijft intact.",
            "Add glow(c) and an include in post.frag. Keep the existing function body.");
        Destination.ItemsSource = new[] { GuestShaders.Common, GuestShaders.Fragment, GuestShaders.Vertex };
        Destination.SelectedIndex = 0;
        AutomationProperties.SetName(Destination, T("Doel voor include", "Include destination"));
        Add.Content = T("Toevoegen", "Add");
        Remove.Content = T("Verwijderen", "Remove");
        OpenLoose.Content = T(".glsl openen…", "Open .glsl…");
        SaveLoose.Content = T("Opslaan als…", "Save as…");
        SaveLoose.ToolTip = T("Bewaar de geselecteerde module als los UTF-8-bestand.", "Save the selected module as a standalone UTF-8 file.");
        Copy.Content = T("Include kopiëren", "Copy include");
        Apply.Content = needsCopy ? T("Kopie maken…", "Create copy…") : T("Toepassen", "Apply");
        Cancel.Content = T("Annuleren", "Cancel");
        AutomationProperties.SetName(NameInput, T("Naam voor de nieuwe bibliotheek", "New library name"));
        AutomationProperties.SetName(Libraries, Title);
        AutomationProperties.SetName(Source, T("Bibliotheekbron", "Library source"));
        Closing += (_, args) =>
        {
            if (!Applied && draft.Changed && !SmokeProbe)
                args.Cancel = MessageBox.Show(this, T("Niet-toegepaste wijzigingen verwerpen?",
                    "Discard unapplied changes?"), Title, MessageBoxButton.YesNo, MessageBoxImage.Question,
                    MessageBoxResult.No) != MessageBoxResult.Yes;
        };
        ready = true;
        RefreshNames(active);
        Loaded += (_, _) =>
        {
            if (Libraries.SelectedItem is not string)
            {
                if (draft.Enabled) NameInput.Focus(); else Enable.Focus();
                return;
            }
            int target = Math.Clamp(line, 1, Source.Document.LineCount);
            var row = Source.Document.GetLineByNumber(target);
            Source.CaretOffset = row.Offset + Math.Clamp(column - 1, 0, row.Length);
            Source.ScrollToLine(target);
            Source.Focus();
        };
    }

    private string T(string nl, string en) => dutch ? nl : en;
    private string Proposed => "lib/" + NameInput.Text + ".glsl";

    private void RefreshNames(string? selected = null)
    {
        Enable.Visibility = draft.Enabled ? Visibility.Collapsed : Visibility.Visible;
        Libraries.IsEnabled = draft.Enabled && draft.Count > 0;
        Example.Visibility = draft.Enabled ? Visibility.Visible : Visibility.Collapsed;
        Add.Visibility = draft.Enabled ? Visibility.Visible : Visibility.Collapsed;
        NameInput.IsEnabled = draft.Enabled && draft.Count < 8;
        var names = draft.Names;
        loading = true;
        try
        {
            Libraries.ItemsSource = names;
            Libraries.SelectedItem = names.FirstOrDefault(name => name == selected) ?? names.FirstOrDefault();
        }
        finally { loading = false; }
        ShowFile();
    }

    private void ChooseFile(object sender, SelectionChangedEventArgs e)
    {
        if (ready && !loading) ShowFile();
    }

    private void ShowFile()
    {
        loading = true;
        try
        {
            var key = Libraries.SelectedItem as string;
            Source.IsEnabled = Copy.IsEnabled = Remove.IsEnabled = key != null;
            if (key == null) Source.Document = new TextDocument();
            else
            {
                if (!documents.TryGetValue(key, out var document))
                    documents.Add(key, document = new TextDocument(draft.Read(key)));
                Source.Document = document;
            }
            RefreshState();
        }
        finally { loading = false; }
    }

    private void NameKey(object sender, KeyEventArgs e)
    {
        if (e.Key != Key.Enter) return;
        e.Handled = true;
        AddFile(sender, e);
    }

    private void AddExample(object sender, RoutedEventArgs e)
    {
        const string key = ShaderLibraryDraft.Example;
        if (!draft.CanAdd(key)) return;
        draft.Add(key);
        draft.Replace(key, ShaderLibraryDraft.Glow);
        if (draft.CanInsert(key, GuestShaders.Fragment)) draft.Toggle(key, GuestShaders.Fragment);
        NameInput.Clear();
        RefreshNames(key);
        Source.Focus();
    }

    private void ChooseStage(object sender, SelectionChangedEventArgs e)
    {
        if (ready && !loading) RefreshState();
    }

    private void ToggleInclude(object sender, RoutedEventArgs e)
    {
        if (Libraries.SelectedItem is not string key || Destination.SelectedItem is not string stage ||
            draft.Target(key) == null && !draft.CanInsert(key, stage)) return;
        draft.Toggle(key, stage);
        RefreshState();
    }

    private void ValidateName(object sender, TextChangedEventArgs e)
    {
        if (ready) RefreshState();
    }

    private void SourceChanged(object? sender, EventArgs e)
    {
        if (!ready || loading || Libraries.SelectedItem is not string key) return;
        draft.Replace(key, Source.Text);
        RefreshState();
    }

    private void RefreshState()
    {
        Add.IsEnabled = draft.CanAdd(Proposed);
        Example.IsEnabled = draft.CanAdd(ShaderLibraryDraft.Example) && NameInput.Text.Length == 0;
        Apply.IsEnabled = draft.Changed && draft.Bytes <= GuestShaders.MaxFileBytes && NameInput.Text.Length == 0;
        bool selected = Libraries.SelectedItem is string;
        string key = Libraries.SelectedItem as string ?? "";
        Libraries.ToolTip = key;
        OpenLoose.IsEnabled = draft.Enabled && NameInput.Text.Length == 0;
        OpenLoose.ToolTip = OpenLoose.IsEnabled
            ? T("Importeer één .glsl-bestand op naam. Geen externe includes.", "Import one .glsl file by name. No external includes.")
            : T("Schakel bibliotheken in en laat het naamveld leeg.", "Enable libraries and clear the name field.");
        SaveLoose.IsEnabled = selected;
        var target = draft.Target(key);
        if (target != null && !Equals(Destination.SelectedItem, target)) Destination.SelectedItem = target;
        string stage = Destination.SelectedItem as string ?? "";
        Directive.Text = selected ? "#include \"" + key + "\"" : "";
        Destination.IsEnabled = selected && target == null;
        Insert.IsEnabled = selected && (target != null || draft.CanInsert(key, stage));
        Insert.Content = target == null ? T("Include toevoegen", "Add include") : T("Invoeging wissen", "Cancel insertion");
        Hint.Text = target != null ? T("Bij toepassen bovenaan ", "On apply, insert at the top of ") + target + "."
            : !draft.Enabled ? T("Maak een aparte v2-kopie met ondersteuning voor lokale functies.",
                                "Create a separate v2 copy with local helper support.")
            : !selected ? T("Geef de bibliotheek een naam of kies Voorbeeld.", "Name a library or choose Example.")
            : !Insert.IsEnabled ? T("Controleer of deze include al voorkomt in deze fase.", "Check for an existing include in this stage.")
            : T("Kies het bestand voor de include.", "Choose a file for the include.");
        if (key == ShaderLibraryDraft.Example && selected)
            Hint.Text += T(" Gebruik glow(rgb) in sfShade.", " Call glow(rgb) in sfShade.");
        Budget.Text = $"{draft.Count}/8 · {draft.Bytes:N0} / 16 384 B";
        Budget.Foreground = (System.Windows.Media.Brush)FindResource(draft.Bytes > GuestShaders.MaxFileBytes ? "Warning" : "Muted");
        Feedback.Text = NameInput.Text.Length != 0
            ? Add.IsEnabled ? T("Druk op Enter om toe te voegen.", "Press Enter to add this name.")
                : T("Begin met a–z. Gebruik daarna a–z, cijfers of _. Elke naam moet uniek zijn.", "Start with a–z and use a–z, digits or _. Choose a unique name.")
            : needsCopy ? T("De oorspronkelijke bestanden blijven behouden.", "The original files stay untouched.")
            : T("Ctrl+Z na toepassen herstelt de hele bewerking.", "After applying, Ctrl+Z restores the entire edit.");
        if (draft.Queued > 0) Feedback.Text += T($" Invoegingen · {draft.Queued}", $" Insertions · {draft.Queued}");
    }

    private void EnableFeature(object sender, RoutedEventArgs e)
    {
        draft.Enable();
        RefreshNames();
        NameInput.Focus();
    }

    private void AddFile(object sender, RoutedEventArgs e)
    {
        if (!draft.CanAdd(Proposed)) return;
        string key = Proposed;
        draft.Add(key);
        NameInput.Clear();
        RefreshNames(key);
        Source.Focus();
    }

    private void RemoveFile(object sender, RoutedEventArgs e)
    {
        if (Libraries.SelectedItem is not string key) return;
        if (MessageBox.Show(this, T($"Verwijder {key}? Controleer de verwijzingen na het toepassen.",
            $"Remove {key}? Check references after applying."), Title, MessageBoxButton.YesNo,
            MessageBoxImage.Question, MessageBoxResult.No) != MessageBoxResult.Yes) return;
        draft.Remove(key);
        fileSignatures.Remove(key);
        documents.Remove(key);
        RefreshNames();
    }

    private void CopyDirective(object sender, RoutedEventArgs e)
    {
        if (Libraries.SelectedItem is not string key) return;
        try
        {
            Clipboard.SetText("#include \"" + key + "\"");
            Feedback.Text = T("Include gekopieerd.", "Include copied.");
        }
        catch (System.Runtime.InteropServices.ExternalException issue) { Feedback.Text = issue.Message; }
    }

    private void AcceptDraft(object sender, RoutedEventArgs e)
    {
        try
        {
            if (ApplyEdits?.Invoke(this, draft.Changes()) != true) return;
            Applied = true;
            DialogResult = true;
        }
        catch (Exception issue) when (issue is InvalidDataException or ArgumentException or InvalidOperationException or IOException or UnauthorizedAccessException)
        {
            Feedback.Text = issue.Message;
        }
    }
}
