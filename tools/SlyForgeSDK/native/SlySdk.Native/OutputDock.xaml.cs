using System.Collections.ObjectModel;
using System.ComponentModel;
using System.Text;
using System.Windows;
using System.Windows.Automation;
using System.Windows.Controls;
using System.Windows.Data;
using System.Windows.Input;

namespace SlySdk.Native;

public enum OutputLevel { Info, Warning, Error }
internal sealed record OutputLocation(string File, int Line, int ProjectSession);

public partial class OutputDock : UserControl
{
    private const int Capacity = 120;
    private readonly ObservableCollection<OutputRow> rows = [];
    private readonly ICollectionView view;
    private string filter = "all";
    private string query = "";
    private bool english;
    internal event Action<OutputLocation>? LocationRequested;

    public OutputDock()
    {
        InitializeComponent();
        view = CollectionViewSource.GetDefaultView(rows);
        view.Filter = item => item is OutputRow row && Shows(row);
        Entries.ItemsSource = view;
        SetLanguage(false);
    }

    internal void SetLanguage(bool useEnglish)
    {
        english = useEnglish;
        GeneralTab.Content = english ? "Console Output" : "Console-uitvoer";
        BuildTab.Content = english ? "Build Log" : "Buildlog";
        ClearButton.Content = english ? "Clear" : "Wissen";
        CopyButton.Content = english ? "Copy" : "Kopieer";
        QueryHint.Text = english ? "Search output…" : "Zoek in uitvoer…";
        AutomationProperties.SetName(Query, QueryHint.Text);
        UpdateCounts();
    }

    internal void Append(string message, OutputLevel level, bool build, OutputLocation? location = null)
    {
        var link = location is null ? message : $"{message}\n{location.File}:{location.Line} · {(english ? "Double-click to open" : "Dubbelklik om te openen")}";
        var entry = new OutputRow(DateTime.Now.ToString("HH:mm:ss"), message, level, build, location, link);
        if (rows.Count == Capacity) rows.RemoveAt(0);
        rows.Add(entry);
        UpdateCounts();
        if (Shows(entry)) Entries.ScrollIntoView(entry);
    }

    internal void Clear()
    {
        rows.Clear();
        UpdateCounts();
    }

    private bool Shows(OutputRow row) => (filter switch
    {
        "build" => row.IsBuild,
        "warnings" => row.Level == OutputLevel.Warning,
        "errors" => row.Level == OutputLevel.Error,
        "find" => query.Length > 0,
        _ => true
    }) && row.Contains(query);

    private void ChangeFilter(object sender, RoutedEventArgs e)
    {
        if (view is null || sender is not RadioButton { Tag: string value }) return;
        filter = value;
        view.Refresh();
        UpdateCounts();
        if (filter == "find") Query.Focus();
    }

    private void ChangeQuery(object sender, TextChangedEventArgs e)
    {
        if (view is null) return;
        query = Query.Text.Trim();
        view.Refresh();
        UpdateCounts();
    }

    private void UpdateCounts()
    {
        WarningsTab.Content = $"{(english ? "Warnings" : "Waarschuwingen")} ({rows.Count(row => row.Level == OutputLevel.Warning)})";
        ErrorsTab.Content = $"{(english ? "Errors" : "Fouten")} ({rows.Count(row => row.Level == OutputLevel.Error)})";
        FindTab.Content = $"{(english ? "Find Results" : "Zoekresultaten")} ({(query.Length == 0 ? 0 : rows.Count(row => row.Contains(query)))})";
        ResultCount.Text = english ? $"{rows.Count(Shows)} entries" : $"{rows.Count(Shows)} meldingen";
    }

    private void ClearOutput(object sender, RoutedEventArgs e) => Clear();

    private void OpenOutputLocation(object sender, MouseButtonEventArgs e)
    {
        if (e.ChangedButton == MouseButton.Left && Entries.SelectedItem is OutputRow { Location: { } location })
        {
            LocationRequested?.Invoke(location);
            e.Handled = true;
        }
    }

    private void OpenOutputLocationWithKeyboard(object sender, KeyEventArgs e)
    {
        if (e.Key == Key.Enter && Entries.SelectedItem is OutputRow { Location: { } location })
        {
            LocationRequested?.Invoke(location);
            e.Handled = true;
        }
    }

    private void CopyOutput(object sender, RoutedEventArgs e)
    {
        var lines = Entries.SelectedItems.Count > 0 ? Entries.SelectedItems.Cast<OutputRow>() : view.Cast<OutputRow>();
        var text = new StringBuilder();
        foreach (var row in lines) text.AppendLine($"{row.Clock}  {row.Caption}  {row.Message}");
        if (text.Length != 0) Clipboard.SetText(text.ToString().TrimEnd());
    }

    private sealed record OutputRow(string Clock, string Message, OutputLevel Level, bool IsBuild, OutputLocation? Location, string Hint)
    {
        public string Caption => $"[{(Level == OutputLevel.Info && IsBuild ? "Build" : Level.ToString())}]";
        public bool Contains(string query) => Message.Contains(query, StringComparison.OrdinalIgnoreCase);
    }
}
