using System.Windows;
using System.Windows.Controls;
using System.Windows.Media;
using ICSharpCode.AvalonEdit.Document;

namespace SlySdk.Native;

public partial class SpliceCppWindow : Window
{
    private sealed record Part(string Label, int Start, int Length);
    private readonly TextDocument document;
    private readonly string source;
    private readonly bool dutch;
    private int revision;
    private string T(string nl, string en) => dutch ? nl : en;
    internal SpliceCpp.Result? Result { get; private set; }

    internal SpliceCppWindow(string path, TextDocument document, SpliceSourceIndex index,
        int start, int length, bool guest, bool dutch, int? mission = null, int? task = null)
    {
        this.dutch = dutch;
        this.document = document;
        source = document.Text;
        InitializeComponent();
        Width = Math.Min(Width, SystemParameters.WorkArea.Width);
        Height = Math.Min(Height, SystemParameters.WorkArea.Height);
        Title = T("Splice naar C++", "Splice to C++") + " · SlyForge Studio";
        Heading.Text = T("Splice hergebruiken in C++", "Reuse Splice in C++");
        SourceFile.Text = path;
        PartLabel.Text = T("Onderdeel", "Source");
        Cancel.Content = T("Sluiten", "Close");
        AddCode.Content = T("Toevoegen en bewerken", "Add and edit");
        var folder = guest ? "include/" : "native/";
        HowTo.Text = T($"Je krijgt een bewerkbaar .hpp-bestand in {folder}. Het Splice-script blijft intact.",
            $"An editable .hpp file goes in {folder}. The Splice script stays intact.");
        var choices = new List<Part>();
        if (mission != null)
        {
            // Owning an object does not identify a script. Only label literal calls to find-object.
            foreach (var hit in index.ObjectLookups.Where(hit => hit.Oid == task || hit.Oid == mission)
                .OrderByDescending(hit => hit.Oid == task))
            {
                var label = hit.Oid == task ? T("Taak", "Task") : T("Missie", "Mission");
                choices.Add(new($"{label} {hit.Oid}  ·  {Lines(hit.Offset,0)}", hit.Offset, 0));
            }
            if (choices.Count == 0) choices.Add(new(T("Kies een definitie…", "Choose a definition…"), -1, 0));
        }
        else if (length > 0) choices.Add(new(T("Selectie", "Selection") + " · " + Lines(start,length), start, length));
        else choices.Add(new(T("Bij de cursor", "At cursor") + " · " + Lines(start,0), start, 0));
        foreach (var entry in index.Entries)
            if (entry.Symbol is { } id)
                choices.Add(new($"sym{id}  ·  Module {entry.Module}  ·  {Lines(entry.Offset,0)}", entry.Offset, 0));
        Parts.ItemsSource = choices;
        // A newly opened script normally starts with comments and debug metadata.
        var match = length == 0 ? choices.FindIndex(1, part => part.Start == start) : -1;
        Parts.SelectedIndex = mission != null ? 0 : match >= 0 ? match : start == 0 && length == 0 && choices.Count > 1 ? 1 : 0;
        Closed += (_,_) => revision++;
    }

    private string Lines(int start, int length)
    {
        int first = document.GetLineByOffset(start).LineNumber;
        int last = document.GetLineByOffset(start + Math.Max(0, length-1)).LineNumber;
        return first == last ? T($"Regel {first}", $"Line {first}") : T($"Regels {first}–{last}", $"Lines {first}–{last}");
    }

    private async void PartChanged(object sender, SelectionChangedEventArgs args)
    {
        if (Parts.SelectedItem is not Part part) return;
        int request = ++revision;
        Result = null;
        CopyCode.Content = T("Kopieer C++", "Copy C++");
        CopyCode.IsEnabled = AddCode.IsEnabled = false;
        Original.Text = Generated.Text = Feedback.Text = "";
        OriginalLabel.Text = "Splice";
        GeneratedLabel.Text = "C++";
        Generated.Visibility = Visibility.Hidden;
        Feedback.Foreground = (Brush)FindResource("Warning");
        Placeholder.Visibility = Visibility.Visible;
        Placeholder.Text = T("Code omzetten…", "Converting…");
        HowTo.Visibility = Visibility.Collapsed;
        if (part.Start < 0)
        {
            Original.Text = source;
            Placeholder.Text = T("Geen rechtstreekse verwijzing gevonden. Kies een definitie of selecteer een gedeelte in de Splice-editor.",
                "No direct reference found. Choose a definition or select a block in the Splice editor.");
            return;
        }
        try
        {
            // Moving through the picker with the arrow keys should only convert the final choice.
            await Task.Delay(80);
            if (request != revision) return;
            var result = await Task.Run(() => SpliceCpp.Convert(source, part.Start, part.Length, dutch));
            if (request != revision) return;
            int start = result.Offset, length = result.Length;
            if (length <= 0 || start < 0 || start > source.Length - length)
            {
                var line = document.GetLineByOffset(part.Start);
                start = part.Length > 0 ? part.Start : line.Offset;
                length = part.Length > 0 ? part.Length : line.Length;
            }
            Original.Text = source.Substring(start, length);
            OriginalLabel.Text = "Splice  ·  " + Lines(start, length);
            Original.ScrollToHome();
            Feedback.Text = string.Join("\n", result.Diagnostics);
            if (string.IsNullOrWhiteSpace(result.Code))
            {
                Placeholder.Text = T("Kies een definitie of selecteer een volledige expressie in de Splice-editor.",
                    "Choose a definition or select a complete expression in the Splice editor.");
                return;
            }
            GeneratedLabel.Text = "C++  ·  " + result.Identifier;
            Generated.Text = result.Code;
            Generated.Visibility = Visibility.Visible;
            Generated.ScrollToHome();
            Placeholder.Visibility = Visibility.Collapsed;
            Feedback.Foreground = (Brush)FindResource("Text");
            HowTo.Visibility = Visibility.Visible;
            Result = result;
            CopyCode.IsEnabled = AddCode.IsEnabled = true;
        }
        catch (Exception issue)
        {
            if (request != revision) return;
            Placeholder.Text = T("Omzetten mislukt.", "Conversion failed.");
            Feedback.Text = issue.Message;
        }
    }

    private void CopyCpp(object sender, RoutedEventArgs args)
    {
        if (Result == null) return;
        try
        {
            Clipboard.SetText(Result.Code);
            CopyCode.Content = T("Gekopieerd", "Copied");
        }
        catch (System.Runtime.InteropServices.COMException)
        {
            Feedback.Text = T("Het klembord is in gebruik. Probeer opnieuw.", "The clipboard is busy. Try again.");
        }
    }

    private void AddCpp(object sender, RoutedEventArgs args)
    {
        if (Result != null) DialogResult = true;
    }

    private void FitPreviews(object sender, SizeChangedEventArgs args)
    {
        bool stacked = args.NewSize.Width < 700 && args.NewSize.Height >= 248;
        AfterWidth.Width = stacked ? new GridLength(0) : new GridLength(3, GridUnitType.Star);
        AfterHeight.Height = stacked ? new GridLength(1, GridUnitType.Star) : new GridLength(0);
        Grid.SetColumn(AfterPane, stacked ? 0 : 1);
        Grid.SetRow(AfterPane, stacked ? 1 : 0);
        BeforePane.Margin = stacked ? new Thickness(0,0,0,4) : new Thickness(0,0,6,0);
        AfterPane.Margin = stacked ? new Thickness(0,4,0,0) : new Thickness(6,0,0,0);
    }
}
