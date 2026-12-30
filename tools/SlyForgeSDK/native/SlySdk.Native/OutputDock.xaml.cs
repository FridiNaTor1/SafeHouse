using System.Collections.ObjectModel;
using System.ComponentModel;
using System.Runtime.InteropServices;
using System.Windows;
using System.Windows.Automation;
using System.Windows.Controls;
using System.Windows.Data;
using System.Windows.Input;

namespace SlySdk.Native;

public enum OutputLevel { Info, Warning, Error }
internal sealed record OutputLocation(string File, int Line, int ProjectSession, int Column = 0)
{
    internal string Display => Column > 0 ? $"{File}:{Line}:{Column}" : $"{File}:{Line}";
}

public partial class OutputDock : UserControl
{
    private const int Capacity = 120;
    private readonly ObservableCollection<OutputRow> rows = [];
    private readonly ICollectionView view;
    private int liveCount;
    private string filter = "all";
    private string query = "";
    private bool english;
    internal event Action<OutputLocation>? LocationRequested;
    internal Action<string> WriteClipboard { get; set; } = Clipboard.SetText;

    public OutputDock()
    {
        InitializeComponent();
        view = CollectionViewSource.GetDefaultView(rows);
        view.Filter = item => item is OutputRow row && Shows(row);
        Entries.ItemsSource = view;
        monitorPoll.Tick += (_, _) => RequestMonitor();
        SetLanguage(false);
    }

    internal void SetLanguage(bool useEnglish)
    {
        english = useEnglish;
        LocalizeWorld();
        LocalizeEvents();
        LocalizeProfile();
        GeneralTab.Content = english ? "Console Output" : "Console-uitvoer";
        BuildTab.Content = english ? "Build Log" : "Buildlog";
        ClearButton.Content = english ? "Clear" : "Wissen";
        CopyButton.Content = english ? "Copy" : "Kopieer";
        CopyButton.ToolTip = english ? "Copy the selection or all visible entries as text (Ctrl+C)"
            : "Kopieer de selectie of alle zichtbare meldingen als tekst (Ctrl+C)";
        CopySelectionItem.Header = english ? "Copy selection" : "Selectie kopiëren";
        CopyAllItem.Header = english ? "Copy all" : "Alles kopiëren";
        SelectAllItem.Header = english ? "Select all" : "Alles selecteren";
        QueryHint.Text = english ? "Search output…" : "Zoek in uitvoer…";
        AutomationProperties.SetName(Query, QueryHint.Text);
        UpdateCounts();
    }

    internal void Append(string message, OutputLevel level, bool build, OutputLocation? location = null)
    {
        var link = location is null ? message : $"{message}\n{location.File}:{location.Line} · {(english ? "Double-click to open" : "Dubbelklik om te openen")}";
        var entry = new OutputRow(DateTime.Now.ToString("HH:mm:ss"), message, level, build, location, link);
        if (rows.Count - liveCount >= Capacity) rows.RemoveAt(liveCount);
        rows.Add(entry);
        UpdateCounts();
        if (Shows(entry)) Entries.ScrollIntoView(entry);
    }

    // Keep live editor diagnostics separate from the bounded history of playtests
    // and builds. Removing a typo also removes its row and its contribution to the count.
    internal void SetLiveProblems(IReadOnlyList<(OutputLocation Where, string Message, OutputLevel Level)> issues)
    {
        if (liveCount == 0 && issues.Count == 0) return;
        // ListCollectionView reads CurrentPosition on each collection change.
        // DeferRefresh here would throw when a live error disappears.
        while (liveCount > issues.Count) rows.RemoveAt(--liveCount);
        for (int i = 0; i < issues.Count; i++)
        {
            var (where, message, level) = issues[i];
            var detail = $"{where.Display}  {message}";
            var row = new OutputRow("C++", detail, level, false, where, detail);
            if (i == liveCount) rows.Insert(liveCount++, row);
            else if (rows[i] != row) rows[i] = row;
        }
        UpdateCounts();
    }

    internal void Clear()
    {
        while (rows.Count > liveCount) rows.RemoveAt(rows.Count - 1);
        UpdateCounts();
    }

    internal void ShowBuildLog() => BuildTab.IsChecked = true;

    private bool Shows(OutputRow row) => (filter switch
    {
        "world" or "events" or "profile" => false,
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
        LogPanel.Visibility = value is "world" or "events" or "profile" ? Visibility.Collapsed : Visibility.Visible;
        WorldPanel.Visibility = value == "world" ? Visibility.Visible : Visibility.Collapsed;
        EventPanel.Visibility = value == "events" ? Visibility.Visible : Visibility.Collapsed;
        ProfilePanel.Visibility = value == "profile" ? Visibility.Visible : Visibility.Collapsed;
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
        int count = rows.Count(Shows);
        ResultCount.Text = english ? (count == 1 ? "1 entry" : $"{count} entries")
            : (count == 1 ? "1 melding" : $"{count} meldingen");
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

    private void SelectOutputForMenu(object sender, MouseButtonEventArgs e)
    {
        if (e.OriginalSource is not DependencyObject source ||
            ItemsControl.ContainerFromElement(Entries, source) is not ListBoxItem item) return;
        if (!item.IsSelected) Entries.SelectedItem = item.Content;
        item.Focus();
    }

    private void PrepareCopyMenu(object sender, RoutedEventArgs e)
    {
        CopySelectionItem.IsEnabled = Entries.SelectedItems.Count > 0;
        CopyAllItem.IsEnabled = SelectAllItem.IsEnabled = !view.IsEmpty;
    }

    private void SelectAllOutput(object sender, RoutedEventArgs e) => Entries.SelectAll();

    private void CanCopyOutput(object sender, CanExecuteRoutedEventArgs e)
    {
        e.CanExecute = Entries.HasItems;
        e.Handled = true;
    }

    private void CopyOutput(object sender, RoutedEventArgs e)
    {
        // Use the filtered display order even after Ctrl-clicking rows out of order.
        var selected = Entries.SelectedItems.Cast<OutputRow>().ToHashSet(ReferenceEqualityComparer.Instance);
        bool all = sender == CopyAllItem || (sender != CopySelectionItem && selected.Count == 0);
        var lines = view.Cast<OutputRow>().Where(row => all || selected.Contains(row))
            .Select(row => $"{row.Clock}  {row.Caption}  {row.Message}");
        CopyPlainText(string.Join(Environment.NewLine, lines));
        e.Handled = true;
    }

    internal void CopyPlainText(string text)
    {
        if (text.Length == 0) return;
        try
        {
            WriteClipboard(text.ReplaceLineEndings(Environment.NewLine));
            UpdateCounts();
        }
        catch (ExternalException)
        {
            ResultCount.Text = english ? "Clipboard busy. Try again." : "Klembord bezet. Probeer opnieuw.";
        }
    }

    private sealed record OutputRow(string Clock, string Message, OutputLevel Level, bool IsBuild, OutputLocation? Location, string Hint)
    {
        public string Caption => $"[{(Level == OutputLevel.Info && IsBuild ? "Build" : Level.ToString())}]";
        public bool Contains(string query) => Message.Contains(query, StringComparison.OrdinalIgnoreCase);
    }
}
