using System.IO;
using System.Windows;
using System.Windows.Automation;
using System.Windows.Controls;
using System.Windows.Input;
using Installation = SlySdk.Native.SafeHouseInstallations.Installation;
using World = SlySdk.Native.SafeHouseInstallations.World;

namespace SlySdk.Native;

internal sealed partial class StudioLevelPicker : Window
{
    private sealed record Episode(int Id, string Title, int Count, string Accent);
    private sealed record TypeFilter(LevelRole? Kind, string Title);
    private readonly Installation game;
    private readonly SafeHouseWorldPreviewCache previews;
    private readonly LevelDescription[] catalog;
    private bool syncing = true;
    private int previewRequest;
    private bool wide;
    private readonly bool dutch;

    internal World? Choice => (Levels.SelectedItem as LevelDescription)?.World;
    private string T(string nl, string en) => dutch ? nl : en;

    internal StudioLevelPicker(Window owner, Installation installation, World? active, SafeHouseWorldPreviewCache cache,
        bool nl, string edition, string? note)
    {
        game = installation;
        previews = cache;
        dutch = nl;
        catalog = game.Worlds.Where(LevelCatalog.Playable).OrderBy(world => world.Record)
            .Select(world => LevelCatalog.Describe(world, game.Region, dutch)).ToArray();
        InitializeComponent();
        Owner = owner;
        FontFamily = owner.FontFamily;
        FontSize = Math.Clamp(owner.FontSize + 1, 13, 16);
        Width = Math.Max(MinWidth, Math.Min(Width, Math.Min(owner.ActualWidth, SystemParameters.WorkArea.Width) - 24));
        Height = Math.Max(MinHeight, Math.Min(Height, Math.Min(owner.ActualHeight, SystemParameters.WorkArea.Height) - 24));
        Heading.Text = T("Level bewerken", "Edit level");
        Title = Heading.Text + "  ·  " + edition;
        Edition.Text = edition;
        Note.Text = note ?? "";
        Note.Visibility = string.IsNullOrWhiteSpace(note) ? Visibility.Collapsed : Visibility.Visible;
        EpisodeHeading.Text = T("Afleveringen", "Episodes");
        Keys.Text = T("↑ ↓  Kiezen     Enter  Openen     Esc  Terug", "↑ ↓  Select     Enter  Open     Esc  Back");
        Cancel.Content = T("Terug", "Back");
        OpenButton.Content = T("Openen", "Open");
        EmptyText.Text = T("Geen levels gevonden.", "No matching levels.");
        Reset.ToolTip = ShowAll.Content = T("Alle filters wissen", "Clear all filters");
        Search.ToolTip = T("Zoek op naam, aflevering, type, code, nummer of regio.", "Search by name, episode, type, code, number or region.") + "  ·  Ctrl+F";
        AutomationProperties.SetName(Search, (string)Search.ToolTip);
        AutomationProperties.SetName(Reset, (string)Reset.ToolTip);
        AutomationProperties.SetName(Episodes, EpisodeHeading.Text);
        AutomationProperties.SetName(EpisodeMenu, EpisodeHeading.Text);
        AutomationProperties.SetName(RoleMenu, T("Soort level", "Level type"));
        AutomationProperties.SetName(Levels, T("Levels in ", "Levels in ") + edition);
        var groups = catalog.GroupBy(level => level.EpisodeId).OrderBy(group => group.Key)
            .Select(group => new Episode(group.Key, group.First().Episode, group.Count(), group.First().Accent))
            .Prepend(new Episode(0, T("Alle levels", "All levels"), catalog.Length, "#B3C1FF")).ToArray();
        EpisodeMenu.ItemsSource = Episodes.ItemsSource = groups;
        RoleMenu.ItemsSource = catalog.DistinctBy(item => item.Kind).OrderBy(item => item.Kind)
            .Select(item => new TypeFilter(item.Kind, item.Role))
            .Prepend(new TypeFilter(null, T("Alle types", "All types"))).ToArray();
        EpisodeMenu.SelectedIndex = Episodes.SelectedIndex = RoleMenu.SelectedIndex = 0;
        syncing = false;
        Reflow(Width);
        Filter(active);
        Loaded += (_, _) => { Search.Focus(); RefreshMap(); };
        Closed += (_, _) => { ++previewRequest; MapImage.Source = null; };
    }

    private void ResizePicker(object sender, SizeChangedEventArgs args)
    {
        if (syncing || !IsInitialized) return;
        Reflow(args.NewSize.Width);
    }

    private void Reflow(double width)
    {
        wide = width >= Math.Max(630, 43 * FontSize);
        bool shortWindow = ActualHeight is > 0 and < 465;
        EpisodePanel.Visibility = wide ? Visibility.Visible : Visibility.Collapsed;
        EpisodePanel.Width = 13.2 * FontSize;
        EpisodeMenu.Visibility = wide ? Visibility.Collapsed : Visibility.Visible;
        Keys.Visibility = wide ? Visibility.Visible : Visibility.Collapsed;
        Grid.SetColumnSpan(SearchBox, wide ? 1 : 2);
        Grid.SetColumnSpan(RoleMenu, wide ? 1 : 2);
        Grid.SetRow(RoleMenu, wide ? 0 : 1);
        FilterWidth.Width = wide ? new GridLength(11 * FontSize) : new GridLength(1, GridUnitType.Star);
        RoleMenu.Margin = new Thickness(8, wide ? 0 : 6, 0, 0);
        Layout.Margin = shortWindow ? new Thickness(10, 7, 10, 7) : new Thickness(16, 14, 16, 14);
        Hint.Text = width < 515 ? T("Zoek level…", "Find level…")
            : T("Naam, aflevering, code of nummer…", "Name, episode, code or number…");
        ShowMapIfRoom();
    }

    private void SearchChanged(object sender, TextChangedEventArgs e)
    {
        if (!syncing) Filter(Choice);
    }

    private void EpisodeChanged(object sender, SelectionChangedEventArgs e)
    {
        if (syncing || sender is not System.Windows.Controls.Primitives.Selector { SelectedItem: Episode group }) return;
        syncing = true;
        Episodes.SelectedItem = EpisodeMenu.SelectedItem = group;
        syncing = false;
        Filter(Choice);
    }

    private void RoleChanged(object sender, SelectionChangedEventArgs e)
    {
        if (!syncing) Filter(Choice);
    }

    private void ClearFilters(object sender, RoutedEventArgs e)
    {
        syncing = true;
        Search.Clear();
        Episodes.SelectedIndex = EpisodeMenu.SelectedIndex = RoleMenu.SelectedIndex = 0;
        syncing = false;
        Filter(Choice);
        Search.Focus();
    }

    private void Filter(World? preferred)
    {
        var episode = (Episodes.SelectedItem as Episode)?.Id ?? 0;
        var role = (RoleMenu.SelectedItem as TypeFilter)?.Kind;
        var terms = LevelCatalog.Terms(Search.Text);
        var hits = catalog.Where(level => (episode == 0 || episode == level.EpisodeId) &&
            (role == null || role == level.Kind) && level.Matches(terms)).ToArray();
        Hint.Visibility = Search.Text.Length == 0 ? Visibility.Visible : Visibility.Collapsed;
        Reset.IsEnabled = Search.Text.Length > 0 || episode != 0 || role != null;
        Levels.ItemsSource = hits;
        Levels.SelectedItem = hits.FirstOrDefault(level => level.World == preferred) ?? hits.FirstOrDefault();
        if (Levels.HasItems) Levels.ScrollIntoView(Levels.SelectedItem);
        Count.Text = $"{hits.Length} / {catalog.Length}";
        Empty.Visibility = Levels.HasItems ? Visibility.Collapsed : Visibility.Visible;
        OpenButton.IsEnabled = Choice != null;
    }

    private void LevelSelected(object sender, SelectionChangedEventArgs args)
    {
        if (syncing) return;
        OpenButton.IsEnabled = Choice != null;
        RefreshMap();
    }

    // The preview cache is keyed by the local manifest, edition, runtime,
    // level number and code. Looking around here never launches the game.
    private async void RefreshMap()
    {
        int request = ++previewRequest;
        MapImage.Source = null;
        MapPanel.Visibility = Visibility.Collapsed;
        if (!IsLoaded || Choice is not { } world || world.Code.IndexOfAny(Path.GetInvalidFileNameChars()) >= 0 ||
            world.Code is "." or ".." || string.IsNullOrWhiteSpace(game.ManifestPath)) return;
        try
        {
            await Task.Delay(105);
            if (request != previewRequest || !IsVisible) return;
            var image = await Task.Run(() => previews.Read(previews.Key(game, world)));
            if (request != previewRequest || !IsVisible || image == null) return;
            MapImage.Source = image;
            MapLabel.Text = T($"Originele kaart · {world.Code}", $"Original map · {world.Code}");
            ShowMapIfRoom();
        }
        catch (Exception issue) when (issue is IOException or UnauthorizedAccessException or ArgumentException or
            NotSupportedException or FormatException or InvalidOperationException)
        {
            // A stale or inaccessible thumbnail must not block opening a level.
        }
    }

    private void ShowMapIfRoom() => MapPanel.Visibility = wide && Body.ActualHeight > 400 &&
        MapImage.Source != null ? Visibility.Visible : Visibility.Collapsed;

    private void FromKeyboard(object sender, KeyEventArgs e)
    {
        if (EpisodeMenu.IsDropDownOpen || RoleMenu.IsDropDownOpen) return;
        bool fromSearch = Search.IsKeyboardFocusWithin || e.OriginalSource == Search;
        if (e.Key == Key.F && Keyboard.Modifiers == ModifierKeys.Control)
        {
            Search.Focus();
            Search.SelectAll();
        }
        else if (e.Key == Key.Escape) Close();
        else if (e.Key == Key.Enter && !e.IsRepeat && (fromSearch || Levels.IsKeyboardFocusWithin))
            OpenSelected(sender, e);
        else if (fromSearch && Levels.HasItems && e.Key is Key.Up or Key.Down)
        {
            Levels.SelectedIndex = Math.Clamp(Levels.SelectedIndex + (e.Key == Key.Down ? 1 : -1), 0, Levels.Items.Count - 1);
            Levels.ScrollIntoView(Levels.SelectedItem);
        }
        else if (Episodes.IsKeyboardFocusWithin && e.Key is Key.Enter or Key.Right && Levels.HasItems)
        {
            Levels.ScrollIntoView(Levels.SelectedItem);
            if (Levels.ItemContainerGenerator.ContainerFromItem(Levels.SelectedItem) is ListBoxItem row) row.Focus();
        }
        else return;
        e.Handled = true;
    }

    private void OpenSelected(object sender, RoutedEventArgs e)
    {
        if (Choice != null) DialogResult = true;
    }

    private void DoubleClickLevel(object sender, MouseButtonEventArgs e)
    {
        if (e.ChangedButton != MouseButton.Left || e.OriginalSource is not DependencyObject source ||
            ItemsControl.ContainerFromElement(Levels, source) is not ListBoxItem { IsSelected: true }) return;
        e.Handled = true;
        OpenSelected(sender, e);
    }
}
