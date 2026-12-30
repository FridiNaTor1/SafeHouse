using System.Globalization;
using System.Windows;
using System.Windows.Automation;
using System.Windows.Controls;
using System.Windows.Input;
using World = SlySdk.Native.SafeHouseInstallations.World;

namespace SlySdk.Native;

internal sealed partial class OriginalLevelPicker : Window
{
    private sealed record Choice(World World, string Name, string Group)
    {
        public string Number => World.Record.ToString("D2");
        public string Code => World.Code;
        public override string ToString() => $"{Name}  {Number}  {Code}  {Group}";
    }

    private readonly bool dutch;
    private readonly Choice[] choices;
    internal World? SelectedWorld => (Choices.SelectedItem as Choice)?.World;
    private string T(string nl, string en) => dutch ? nl : en;

    internal static bool Playable(World w) => w.Code is not ("dvd_menu" or "sampler_menu");

    internal OriginalLevelPicker(Window owner, bool nl, string edition, IEnumerable<World> worlds, World? active, bool separate)
    {
        dutch = nl;
        var areas = new Dictionary<string, string>(StringComparer.Ordinal)
        {
            ["v_ext"] = T("Venetië", "Venice"), ["o_ext"] = T("De Outback", "Outback"),
            ["h_ext"] = T("Nederland", "Holland"), ["c_ext"] = "China",
            ["p_ext"] = T("Piratenhaven", "Pirate Harbour"), ["m_ext"] = T("Kaine-eiland", "Kaine Island"),
            ["p_at_sea"] = T("Open zee", "Open sea"), ["i_trainer"] = T("Trainingsruimte", "Training room"),
            ["v_canal"] = T("Venetië · Kanaal", "Venice · Canal")
        };
        var order = areas.Keys.ToList();
        choices = worlds.Where(Playable).OrderBy(w => areas.ContainsKey(w.Code) ? order.IndexOf(w.Code) : 1000)
            .ThenBy(w => w.Record).Select(w => new Choice(w,
                areas.TryGetValue(w.Code, out var area) ? area : Expand(w.Code),
                w.Code.EndsWith("_ext",StringComparison.Ordinal) || w.Code == "p_at_sea"
                    ? T("Buitenwereld","Open area") : "")).ToArray();
        InitializeComponent();
        Owner = owner;
        FontSize = owner.FontSize;
        Width = Math.Max(MinWidth, Math.Min(Width,SystemParameters.WorkArea.Width-24));
        Height = Math.Max(MinHeight, Math.Min(Height,SystemParameters.WorkArea.Height-30));
        Title = Heading.Text = T("Origineel level van boven","Original level from above");
        Edition.Text = edition;
        Hint.Text = separate
            ? T("Kies een level uit je spel. Je bewerkt het in een apart project. Je eigen wereld blijft bewaard.",
                "Choose a level from your game. It opens in a separate project and leaves your own world intact.")
            : T("Kies een level om van bovenaf te bewerken. Je wijzigingen blijven in je mod.",
                "Choose a level to edit from above. Your changes stay in your mod.");
        Query.ToolTip = Placeholder.Text = T("Zoek op naam, code of levelnummer…","Search by name, code or level number…");
        AutomationProperties.SetName(Query,Placeholder.Text);
        AutomationProperties.SetName(Choices,Heading.Text);
        Back.Content = T("Terug","Back");
        Open.Content = T("Van boven openen","Open top view");
        Empty.Text = T("Geen levels gevonden.","No matching levels.");
        Populate(active);
        Loaded += (_,_) => Query.Focus();
    }

    private string Expand(string code)
    {
        var scope = code.Split('_',2);
        var region = scope[0] switch
        {
            "v" => T("Venetië","Venice"), "h" => T("Nederland","Holland"), "o" => "Outback",
            "p" => T("Piraten","Pirates"), "m" => T("Kaine-eiland","Kaine Island"), "c" => "China", _ => ""
        };
        string shortName = region.Length > 0 && scope.Length > 1 ? scope[1] : code;
        var title = CultureInfo.InvariantCulture.TextInfo.ToTitleCase(shortName.Replace('_',' '));
        return string.IsNullOrEmpty(region) ? title : region + " · " + title;
    }
    private void Populate(World? active)
    {
        string filter = Query.Text.Trim();
        Placeholder.Visibility = Query.Text.Length > 0 ? Visibility.Collapsed : Visibility.Visible;
        var terms = filter.Split(' ',StringSplitOptions.RemoveEmptyEntries);
        var hits = choices.Where(c => terms.All(t => c.ToString().Contains(t,StringComparison.OrdinalIgnoreCase))).ToArray();
        Choices.ItemsSource = hits;
        Choices.SelectedItem = hits.FirstOrDefault(c => c.World == active) ?? hits.FirstOrDefault();
        if (Choices.SelectedItem != null) Choices.ScrollIntoView(Choices.SelectedItem);
        Open.IsEnabled = SelectedWorld != null;
        Empty.Visibility = hits.Length > 0 ? Visibility.Collapsed : Visibility.Visible;
        Count.Text = hits.Length == 1 ? "1 level" : $"{hits.Length} levels";
    }
    private void Filter(object sender, TextChangedEventArgs e)
    {
        if (IsInitialized) Populate(SelectedWorld);
    }
    private void Selected(object sender, SelectionChangedEventArgs e)
    {
        if (IsInitialized) Open.IsEnabled = SelectedWorld != null;
    }
    private void FromQuery(object sender, KeyEventArgs e)
    {
        if (e.Key == Key.Down && SelectedWorld != null)
        {
            e.Handled = true;
            if (Choices.ItemContainerGenerator.ContainerFromItem(Choices.SelectedItem) is ListBoxItem row) row.Focus();
        }
    }
    private void SelectLevel(object sender, RoutedEventArgs e)
    {
        if (SelectedWorld != null) DialogResult = true;
    }
    private void DoubleClick(object sender, MouseButtonEventArgs e)
    {
        if (e.OriginalSource is DependencyObject d && ItemsControl.ContainerFromElement(Choices, d) is ListBoxItem)
        { e.Handled = true; SelectLevel(sender,e); }
    }
    private void Enter(object sender, KeyEventArgs e)
    {
        if (e.Key == Key.Enter && !e.IsRepeat) { e.Handled = true; SelectLevel(sender,e); }
    }
}
