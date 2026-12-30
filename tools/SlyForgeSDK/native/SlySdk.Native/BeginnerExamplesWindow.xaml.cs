using System.Windows;
using System.Windows.Automation;
using System.Windows.Controls;
using System.Windows.Input;
using System.Windows.Media;

namespace SlySdk.Native;

internal sealed record ExampleCard(string Key, string Title, string Category, Geometry Icon, string Tool,
    string Source, string Tools, string Description, string Step, string Result, string Requirement,
    string Action, bool Available, string? Level)
{
    public string Subtitle => string.IsNullOrEmpty(Level) ? Tool : $"{Tool} · {Level}";
    public string SearchText => $"{Title} {Key} {Category} {Tool} {Tools} {Source} {Level} {Description} {Step}";
    public override string ToString() => Title;
}

public partial class BeginnerExamplesWindow : Window
{
    private sealed record Category(string Title, Geometry Icon, int Count)
    {
        public override string ToString() => Title;
    }

    private readonly Func<string, string, string> t;
    private ExampleCard[] cards;
    private bool updating = true;

    internal BeginnerExamplesWindow(Window owner, Func<string, string, string> translate, ExampleCard[] items,
        Func<string, Geometry> categoryIcon)
    {
        t = translate;
        cards = items;
        InitializeComponent();
        Owner = owner;
        Icon = owner.Icon;
        FontFamily = owner.FontFamily;
        FontSize = owner.FontSize;
        MaxWidth = SystemParameters.WorkArea.Width;
        MaxHeight = SystemParameters.WorkArea.Height;
        Title = t("Modvoorbeelden", "Mod Examples");
        Hint.Text = t("Zoek op naam, level of gereedschap…  Ctrl+F", "Search names, levels and tools…  Ctrl+F");
        Search.ToolTip = Hint.Text;
        Clear.Content = t("Wis filters", "Clear filters");
        Empty.Text = t("Geen voorbeelden gevonden. Wis de filters of zoek op een andere term.",
            "No matching examples. Clear the filters or try a different search.");
        CategoryLabel.Text = t("Categorieën", "Categories");
        Requirements.Text = t("Benodigd", "Requirements");
        FirstStep.Text = t("Eerste stap", "First step");
        Result.Text = t("Resultaat", "Result");
        Cancel.Content = t("Sluiten", "Close");
        Footer.Text = t("Dubbelklik om te starten", "Double-click to start");
        AutomationProperties.SetName(Search, t("Zoek voorbeelden", "Search examples"));
        AutomationProperties.SetName(Examples, Title);
        AutomationProperties.SetName(Categories, CategoryLabel.Text);
        AutomationProperties.SetName(SmallCategory, CategoryLabel.Text);
        AutomationProperties.SetName(Tools, t("Gereedschap", "Tool"));
        AutomationProperties.SetName(Sources, t("Bronbestanden", "Source files"));
        SetCards(items, categoryIcon);
        Loaded += (_, _) => Search.Focus();
    }

    internal void SetCards(ExampleCard[] items, Func<string, Geometry> categoryIcon)
    {
        updating = true;
        cards = items;
        string? groupName = (Categories.SelectedItem as Category)?.Title;
        string? tool = Tools.SelectedItem as string, source = Sources.SelectedItem as string;
        Tools.ItemsSource = new[] { t("Alle tools", "All tools") }.Concat(cards.Select(c => c.Tool).Distinct().Order()).ToArray();
        Sources.ItemsSource = new[] { t("Alle bronnen", "All sources") }.Concat(cards.Select(c => c.Source).Distinct().Order()).ToArray();
        Tools.SelectedIndex = Sources.SelectedIndex = 0;
        var groups = cards.GroupBy(c => c.Category).Select(group => new Category(group.Key, categoryIcon(group.Key), group.Count()))
            .Prepend(new Category(t("Alle voorbeelden", "All examples"), (Geometry)FindResource("OverviewIcon"), cards.Length)).ToArray();
        SmallCategory.ItemsSource = Categories.ItemsSource = groups;
        Categories.SelectedIndex = Math.Max(0, Array.FindIndex(groups, item => item.Title == groupName));
        if (tool != null && Tools.Items.Contains(tool)) Tools.SelectedItem = tool;
        if (source != null && Sources.Items.Contains(source)) Sources.SelectedItem = source;
        updating = false;
        ApplyFilters();
    }

    private void WindowResized(object sender, SizeChangedEventArgs args)
    {
        var wide = args.NewSize.Width >= 860;
        CategoryPane.Width = FontSize > 14 ? 235 : 210;
        CategoryPane.Visibility = wide ? Visibility.Visible : Visibility.Collapsed;
        SmallCategory.Width = args.NewSize.Width * .32;
        SmallCategory.Visibility = wide ? Visibility.Collapsed : Visibility.Visible;
        Footer.Visibility = args.NewSize.Width < 770 ? Visibility.Collapsed : Visibility.Visible;
    }

    private void Reset(object sender, RoutedEventArgs args)
    {
        updating = true;
        Search.Clear();
        Categories.SelectedIndex = Tools.SelectedIndex = Sources.SelectedIndex = 0;
        updating = false;
        ApplyFilters();
        Search.Focus();
    }

    private void FiltersChanged(object sender, RoutedEventArgs args)
    {
        if (!updating) ApplyFilters();
    }

    private void ApplyFilters()
    {
        var previous = Examples.SelectedItem as ExampleCard;
        var tokens = Search.Text.Split((char[]?)null, StringSplitOptions.RemoveEmptyEntries);
        Hint.Visibility = Search.Text.Length == 0 ? Visibility.Visible : Visibility.Collapsed;
        Clear.IsEnabled = Search.Text.Length > 0 || Categories.SelectedIndex > 0 || Tools.SelectedIndex > 0 || Sources.SelectedIndex > 0;
        var matches = cards.Where(item =>
            (Categories.SelectedIndex <= 0 || item.Category == (Categories.SelectedItem as Category)?.Title)
            && (Tools.SelectedIndex <= 0 || item.Tool == Tools.SelectedItem as string)
            && (Sources.SelectedIndex <= 0 || item.Source == Sources.SelectedItem as string)
            && tokens.All(token => item.SearchText.Contains(token, StringComparison.CurrentCultureIgnoreCase))).ToArray();
        ResultsLabel.Text = t($"Voorbeelden ({matches.Length})", $"Examples ({matches.Length})");
        Examples.ItemsSource = matches;
        Empty.Visibility = matches.Length == 0 ? Visibility.Visible : Visibility.Collapsed;
        Examples.SelectedItem = matches.FirstOrDefault(c => c.Key == previous?.Key)
            ?? matches.FirstOrDefault(c => c.Available) ?? matches.FirstOrDefault();
        if (Examples.SelectedItem is { } selected) Examples.ScrollIntoView(selected);
        UpdateDetails();
    }

    private void ChooseExample(object sender, SelectionChangedEventArgs args) => UpdateDetails();

    private void UpdateDetails()
    {
        var choice = Examples.SelectedItem as ExampleCard;
        Inspector.Visibility = choice is null ? Visibility.Hidden : Visibility.Visible;
        Create.IsEnabled = choice?.Available == true;
        DetailScroll.IsEnabled = choice is not null;
        Create.Content = choice?.Action ?? t("Maak project", "Create project");
        RequirementText.Foreground = (Brush)FindResource(choice?.Available == false ? "Warning" : "Text");
        DetailScroll.ScrollToTop();
    }

    private void KeyPressed(object sender, KeyEventArgs args)
    {
        if (Keyboard.Modifiers == ModifierKeys.Control && args.Key == Key.F)
        {
            Search.Focus();
            Search.SelectAll();
            args.Handled = true;
        }
        else if (args.Key == Key.Down && Search.IsKeyboardFocused && Examples.SelectedItem is { } item)
        {
            (Examples.ItemContainerGenerator.ContainerFromItem(item) as ListBoxItem)?.Focus();
            args.Handled = true;
        }
    }

    private void ChooseRow(object sender, MouseButtonEventArgs args)
    {
        if (args.ChangedButton == MouseButton.Left && args.OriginalSource is DependencyObject origin
            && ItemsControl.ContainerFromElement(Examples, origin) is ListBoxItem { IsSelected: true })
            Accept(sender, args);
    }

    private void Accept(object sender, RoutedEventArgs args)
    {
        if (Create.IsEnabled && Examples.SelectedItem is ExampleCard { Available: true }) DialogResult = true;
    }
}
