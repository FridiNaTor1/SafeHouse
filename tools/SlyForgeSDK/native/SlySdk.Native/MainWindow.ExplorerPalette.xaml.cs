using System.Windows;
using System.Windows.Automation;
using System.Windows.Controls;
using System.Windows.Input;
using System.Windows.Media;

namespace SlySdk.Native;

internal enum PaletteArea { All, Tools, Starters, Code, Assets, Worlds }

internal sealed record PaletteItem(PaletteArea Area, string Title, string Subtitle, Geometry Icon,
    string Keywords, Action Execute)
{
    public string Description => Title + " · " + Subtitle;
    internal string SearchText { get; } = $"{Title} {Subtitle} {Keywords}";
}

public partial class ExplorerPalette : Window
{
    private readonly Func<string, string, string> t;
    private readonly IReadOnlyList<PaletteItem> items;
    private readonly Lazy<IReadOnlyList<PaletteItem>> symbols;
    private readonly Dictionary<PaletteArea, RadioButton> tabs = [];
    private PaletteArea area;
    internal int? Line { get; private set; }
    internal PaletteItem? Choice => Results.SelectedItem as PaletteItem;

    internal ExplorerPalette(Window owner, Func<string, string, string> translate,
        IReadOnlyList<PaletteItem> source, PaletteArea start, Func<IReadOnlyList<PaletteItem>> readSymbols)
    {
        t = translate;
        items = source;
        symbols = new(readSymbols);
        InitializeComponent();
        Owner = owner;
        Icon = owner.Icon;
        FontFamily = owner.FontFamily;
        FontSize = Math.Clamp(owner.FontSize, 13, 16);
        Width = Math.Min(760, SystemParameters.WorkArea.Width - 24);
        Height = Math.Min(620, SystemParameters.WorkArea.Height - 24);
        MinWidth = Math.Min(375, Width);
        MinHeight = Math.Min(380, Height);
        Title = t("Gereedschap en projecten", "Tools and projects");
        OpenButton.Content = t("Openen", "Open");
        CloseButton.Content = t("Sluiten", "Close");
        ResetFilters.Content = t("Toon alles", "Show all");
        Clear.ToolTip = t("Zoekopdracht wissen", "Clear search");
        Query.ToolTip = t("Zoek een bestand, typ @ voor symbolen of spring naar een regel met main.cpp:12.",
                          "Find files, type @ for symbols or jump to a line with main.cpp:12.");
        AutomationProperties.SetName(Query, Title);
        AutomationProperties.SetName(Clear, (string)Clear.ToolTip);
        AutomationProperties.SetName(Results, t("Resultaten", "Results"));
        foreach (var group in Enum.GetValues<PaletteArea>())
        {
            if (group != PaletteArea.All && !items.Any(item => item.Area == group)) continue;
            var tab = new RadioButton { Content = AreaName(group, t), Style = (Style)FindResource("PaletteScope") };
            tab.Checked += (_, _) => { area = group; Filter(); };
            Scopes.Children.Add(tab);
            tabs.Add(group, tab);
        }
        tabs[tabs.ContainsKey(start) ? start : PaletteArea.All].IsChecked = true;
        Loaded += (_, _) => Query.Focus();
        Query.SizeChanged += (_, _) => UpdateHint();
    }

    internal static string AreaName(PaletteArea area, Func<string, string, string> t) => area switch
    {
        PaletteArea.Tools => t("Gereedschap", "Tools"),
        PaletteArea.Starters => t("Startprojecten", "Starters"),
        PaletteArea.Code => "Code",
        PaletteArea.Assets => "Assets",
        PaletteArea.Worlds => t("Werelden", "Worlds"),
        _ => t("Alles", "All")
    };

    private void UpdateHint() => Hint.Text = Query.ActualWidth < FontSize * 28
        ? t("Zoeken…", "Search…") : area == PaletteArea.Code
            ? t("Bestand, @symbool of main.cpp:12", "File, @symbol or main.cpp:12")
            : t("Zoek een editor, voorbeeld of bestand…", "Find an editor, sample or file…");

    private void SearchChanged(object sender, TextChangedEventArgs e) => Filter();

    private void Filter()
    {
        UpdateHint();
        bool clear = Query.Text.Length > 0;
        Hint.Visibility = clear ? Visibility.Collapsed : Visibility.Visible;
        Clear.Visibility = clear ? Visibility.Visible : Visibility.Collapsed;
        var query = Query.Text.Trim().Replace('\\', '/');
        Line = null;
        int split = query.LastIndexOf(':');
        bool outline = query.StartsWith('@') && area is PaletteArea.All or PaletteArea.Code;
        if (outline) query = query[1..].TrimStart();
        else if (split > 0 && int.TryParse(query.AsSpan(split + 1), out var number) && number > 0)
        {
            Line = number;
            query = query[..split].TrimEnd();
        }

        string[] words = query.Split((char[]?)null, StringSplitOptions.RemoveEmptyEntries);
        const StringComparison ignoreCase = StringComparison.OrdinalIgnoreCase;
        var matches = (outline ? symbols.Value : items).Where(item => (area == PaletteArea.All || item.Area == area)
            && (Line == null || item.Area == PaletteArea.Code)
            && words.All(word => item.SearchText.Contains(word, ignoreCase)));
        // Stable ordering preserves the suggested workflows when the query is empty.
        if (words.Length > 0)
            matches = matches.OrderByDescending(item => item.Title.Equals(query, ignoreCase) ? 3 :
                item.Title.StartsWith(query, ignoreCase) ? 2 : words.All(w => item.Title.Contains(w, ignoreCase)) ? 1 : 0);
        Results.ItemsSource = matches.ToArray();
        Results.SelectedIndex = Results.HasItems ? 0 : -1;
        if (Results.HasItems) Results.ScrollIntoView(Results.SelectedItem);
        OpenButton.IsEnabled = Results.HasItems;
        Empty.Visibility = Results.HasItems ? Visibility.Collapsed : Visibility.Visible;
        EmptyText.Text = t("Geen resultaten. Probeer een ander woord.", "No results. Try a different word.");
        StatusLine.Text = $"{Results.Items.Count}     ↑ ↓   Enter   Esc";
    }

    private void SelectionChanged(object sender, SelectionChangedEventArgs e) => OpenButton.IsEnabled = Choice != null;

    private void ClearQuery(object sender, RoutedEventArgs e)
    {
        Query.Clear();
        Query.Focus();
    }

    private void Reset(object sender, RoutedEventArgs e)
    {
        tabs[PaletteArea.All].IsChecked = true;
        ClearQuery(sender, e);
    }

    private void Navigate(object sender, KeyEventArgs e)
    {
        if (e.Key == Key.F && Keyboard.Modifiers == ModifierKeys.Control)
        {
            Query.Focus();
            Query.SelectAll();
            e.Handled = true;
        }
        else if (e.Key == Key.Enter && (Query.IsKeyboardFocusWithin || Results.IsKeyboardFocusWithin))
        {
            Accept(sender, e);
            e.Handled = true;
        }
        else if (Query.IsKeyboardFocusWithin && Results.HasItems && e.Key is Key.Up or Key.Down)
        {
            Results.SelectedIndex = Math.Clamp(Results.SelectedIndex + (e.Key == Key.Down ? 1 : -1), 0, Results.Items.Count - 1);
            Results.ScrollIntoView(Results.SelectedItem);
            e.Handled = true;
        }
    }

    private void Accept(object sender, RoutedEventArgs e)
    {
        if (Choice != null) DialogResult = true;
    }

    private void ChooseRow(object sender, MouseButtonEventArgs e)
    {
        if (e.ChangedButton == MouseButton.Left && e.OriginalSource is DependencyObject origin &&
            ItemsControl.ContainerFromElement(Results, origin) is ListBoxItem { IsSelected: true }) Accept(sender, e);
    }
}
