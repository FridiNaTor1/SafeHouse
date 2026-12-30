using System.Windows;
using System.Windows.Automation;
using System.Windows.Controls;
using System.Windows.Input;

namespace SlySdk.Native;

public partial class MainWindow
{
    private sealed record WorldChoice(SafeHouseInstallations.World World)
    {
        public string Number => World.Record.ToString("D2");
        public string Code => World.Code;
        public override string ToString() => $"{Number} · {Code}";
    }

    private void RefreshLevelChooser()
    {
        WorldViewTabs.Visibility = activeWorld == null ? Visibility.Collapsed : Visibility.Visible;
        WorldChooser.Visibility = activeWorld == null ? Visibility.Visible : Visibility.Collapsed;
        if (activeWorld != null) return;
        bool linked = activeInstallation != null;
        UpdateLevelDesignCommands();
        WorldChooseTitle.Text = HasDesignedLevel ? project!.Name : T("Levelontwerp", "Level Design");
        WorldChooseGame.Content = linked ? GameLabel(activeInstallation!) : T("Speldata…", "Game data…");
        WorldChooseGame.ToolTip = T("Spelversie of bronmap wijzigen", "Change edition or game folder");
        WorldChooseHint.Text = HasDesignedLevel
            ? T("Open je ontwerp om land en patrouilles te bewerken. Met F5 test je het opgeslagen level.",
                "Open your design to edit the terrain and patrols. F5 tests the saved map.")
            : !linked
            ? T("Genereer een wereld of teken zelf. Koppel speldata om levels te testen of bestaande werelden te openen.",
                "Generate a world or draw your own. Connect game data to test levels or open existing worlds.")
            : project == null
                ? T("Genereer een eigen wereld of open een bestaand level in de 3D-editor.",
                    "Generate your own world or open an existing level in the 3D editor.")
                : T($"Dubbelklik om een level in {project.Name} te bewerken.",
                    $"Double-click to edit a level in {project.Name}.");
        WorldChooseEdit.Content = T("Open 3D-editor", "Open 3D editor");
        WorldChooseTop.Content = T("Van boven openen", "Open top view");
        WorldChooseTop.ToolTip = T("Bekijk en bewerk de originele spelkaart van bovenaf.",
            "View and edit the original game level from above.");
        WorldSearchHint.Text = T("Zoek op code of nummer…", "Search by code or number…");
        AutomationProperties.SetName(LevelChooserFilter, WorldSearchHint.Text);
        AutomationProperties.SetName(LevelChoices, WorldChooseTitle.Text);
        LevelChooserFilter.IsEnabled = linked;
        PopulateLevelChoices();
    }

    private void FilterLevelChooser(object sender, TextChangedEventArgs e)
    {
        if (ready && activeWorld == null) PopulateLevelChoices();
    }

    private void PopulateLevelChoices()
    {
        string query = LevelChooserFilter.Text.Trim();
        WorldSearchHint.Visibility = LevelChooserFilter.Text.Length == 0 ? Visibility.Visible : Visibility.Collapsed;
        var last = LevelChoices.SelectedItem as WorldChoice;
        var choices = GetWorlds().Where(w => w.Code is not ("dvd_menu" or "sampler_menu"))
            .Select(w => new WorldChoice(w)).Where(w => w.ToString().Contains(query, StringComparison.OrdinalIgnoreCase)).ToArray();
        LevelChoices.ItemsSource = choices;
        LevelChoices.SelectedItem = choices.FirstOrDefault(c => c == last) ?? choices.FirstOrDefault();
        if (LevelChoices.SelectedItem is WorldChoice row) LevelChoices.ScrollIntoView(row);
        RefreshSelectedWorldInfo();
        WorldChooseCount.Text = choices.Length switch
        {
            0 => activeInstallation == null ? "" : T("Geen levels gevonden", "No matching levels"),
            1 => "1 level",
            _ => $"{choices.Length} levels"
        };
    }

    private void UpdateLevelChoice(object sender, SelectionChangedEventArgs e)
    {
        if (ready) RefreshSelectedWorldInfo();
    }

    private void RefreshSelectedWorldInfo()
    {
        if (current != "worlds" || activeWorld != null) return;
        var choice = LevelChoices.SelectedItem as WorldChoice;
        WorldChooseEdit.IsEnabled = choice != null;
        WorldChooseTop.IsEnabled = choice != null && SafeHouseWorldEditorModule.IsInstalled;
        InspectorName.Text = choice?.Code ?? WorldChooseTitle.Text;
        if (choice == null || activeInstallation == null)
        {
            InspectorDetails.Text = "";
            return;
        }
        var hint = IsGuestProject
            ? T("Wijzigingen aan objecten gaan mee in het modpakket.", "Object edits are included in your mod package.")
            : T("Wijzigingen blijven in het project. De originele spelbestanden blijven intact.",
                "Edits stay in the project. Original game files are preserved.");
        InspectorDetails.Text = $"{GameLabel(activeInstallation)} \u00b7 {T("Wereld", "World")} {choice.Number}\n\n{hint}\n\n" +
            T("Enter  Open level\nCtrl+F  Zoek level", "Enter  Open level\nCtrl+F  Find level");
    }

    private void EnterLevelChooser(object sender, KeyEventArgs e)
    {
        if (e.Key == Key.Down && sender == LevelChooserFilter && LevelChoices.SelectedItem != null)
        {
            e.Handled = true;
            if (LevelChoices.ItemContainerGenerator.ContainerFromItem(LevelChoices.SelectedItem) is ListBoxItem row)
                row.Focus();
        }
        else if (e.Key == Key.Enter && !e.IsRepeat && WorldChooseEdit.IsEnabled)
        {
            e.Handled = true;
            OpenChosenLevel(sender, e);
        }
    }

    private void DoubleClickLevelChoice(object sender, MouseButtonEventArgs e)
    {
        if (e.ChangedButton != MouseButton.Left || e.OriginalSource is not DependencyObject source ||
            ItemsControl.ContainerFromElement(LevelChoices, source) is not ListBoxItem { DataContext: WorldChoice choice }) return;
        e.Handled = true;
        Try(() => EditCatalogWorld(choice.World));
    }

    private void OpenChosenLevel(object sender, RoutedEventArgs args)
    {
        if (LevelChoices.SelectedItem is WorldChoice choice) Try(() => EditCatalogWorld(choice.World));
    }

    private void EditCatalogWorld(SafeHouseInstallations.World world)
    {
        if (!GetWorlds().Contains(world)) return;
        if (project == null || HasDesignedLevel)
        {
            if (!ConfirmClose()) return;
            CreateModProject(world.Code, Environment.UserName, ModKinds().Single(k => k.Id == "world"));
        }
        Show("worlds");
        if (activeWorld == world) ShowNativeWorldTab(); else OpenWorldSelection(world, preferEditor:true);
        SyncWorldBrowserSelection();
    }
}
