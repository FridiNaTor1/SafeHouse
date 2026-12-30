using System.Globalization;
using System.IO;
using System.Windows;
using System.Windows.Automation;
using System.Windows.Controls;
using System.Windows.Media;

namespace SlySdk.Native;

public partial class MainWindow
{
    private bool loadingStockGadgets;
    private bool HasGadgetEdits => SafeHouseGadgetTuning.HasEdits(project);
    private string GadgetRuntimeRequired => T("Deze functie vereist een Sly 3-runtime met ondersteuning voor gadgetinstellingen.",
        "This feature requires a Sly 3 runtime with gadget tuning support.");

    private async void OpenStockGadgets()
    {
        if (loadingStockGadgets) return;
        if (activeInstallation is not { } game)
        {
            LogBuild(T("Koppel Sly 3-speldata op Start om de originele gadgets te openen.",
                "Connect Sly 3 game data on Welcome to open the original gadgets."), OutputLevel.Warning);
            return;
        }
        if (project is null)
            StartProject(T("Gadgetmod", "Gadget mod"), Environment.UserName, demo: false, includeSourceExamples: false);
        if (project is not { } archive) return;
        if (!archive.Regions.Contains(game.Region, StringComparer.OrdinalIgnoreCase))
        {
            LogBuild(T("Kies op Start de PAL- of USA-editie waarvoor dit project is gemaakt.",
                "On Welcome, select the PAL or USA edition targeted by this project."), OutputLevel.Warning);
            return;
        }
        loadingStockGadgets = true;
        try
        {
            var catalog = await SafeHouseGadgetTuning.ReadAsync(game, GadgetRuntimeRequired, CancellationToken.None);
            if (project != archive || activeInstallation != game) return;
            ShowGadgetTuning(archive, game, catalog);
        }
        catch (Exception issue) { LogBuild(issue.Message, OutputLevel.Error); }
        finally { loadingStockGadgets = false; }
    }

    private void ShowGadgetTuning(ProjectArchive archive, SafeHouseInstallations.Installation game,
        SafeHouseGadgetTuning.Gadget[] gadgets)
    {
        var initial = gadgets.FirstOrDefault(item => SafeHouseGadgetTuning.ReadProjectValues(archive, item.Id)
            != new SafeHouseGadgetTuning.Values()) ?? gadgets.FirstOrDefault(item => item.Id == 35) ?? gadgets.FirstOrDefault();
        if (initial is null) { Log(GadgetRuntimeRequired, true); return; }

        var panel = new StackPanel { Margin = new Thickness(16) };
        var dialog = new Window
        {
            Title = T("Origineel gadget bewerken", "Edit original gadget"), Owner = this, Icon = Icon,
            WindowStartupLocation = WindowStartupLocation.CenterOwner, Width = 548, MinWidth = 390,
            MaxHeight = Math.Max(280, SystemParameters.WorkArea.Height - 44), SizeToContent = SizeToContent.Height,
            ResizeMode = ResizeMode.CanResize, Background = (Brush)FindResource("Panel"), Foreground = Foreground,
            Content = new ScrollViewer { Content = panel, VerticalScrollBarVisibility = ScrollBarVisibility.Auto,
                HorizontalScrollBarVisibility = ScrollBarVisibility.Disabled }, FontFamily = FontFamily, FontSize = FontSize
        };
        panel.Children.Add(new TextBlock { Text = GameLabel(game), Margin = new Thickness(0, 0, 0, 7) });
        var selector = new ComboBox
        {
            ItemsSource = gadgets.Select(item => new StockGadgetChoice(item, GadgetName(item))).ToArray(),
            DisplayMemberPath = nameof(StockGadgetChoice.Label), MaxDropDownHeight = 340
        };
        AutomationProperties.SetName(selector, T("Origineel gadget", "Original gadget"));
        panel.Children.Add(selector);
        var controls = new TextBlock { TextWrapping = TextWrapping.Wrap, FontWeight = FontWeights.SemiBold,
            Margin = new Thickness(0, 6, 0, 0) };
        panel.Children.Add(controls);
        var description = new TextBlock { TextWrapping = TextWrapping.Wrap, Foreground = (Brush)FindResource("Muted"),
            Margin = new Thickness(0, 6, 0, 0) };
        panel.Children.Add(description);
        var values = new Grid { Margin = new Thickness(0, 11, 0, 10) };
        for (var index = 0; index < 3; index++) values.ColumnDefinitions.Add(new ColumnDefinition());
        panel.Children.Add(values);
        var inputs = new[] {
            AddField(T("Kracht per start", "Power per start"), 0),
            AddField(T("Kracht per seconde", "Power per second"), 1),
            AddField(T("Prijs", "Price"), 2)
        };
        var status = new TextBlock { TextWrapping = TextWrapping.Wrap, MinHeight = 34, Foreground = (Brush)FindResource("Muted") };
        panel.Children.Add(status);
        var actions = new WrapPanel { Orientation = Orientation.Horizontal, HorizontalAlignment = HorizontalAlignment.Right };
        var useOriginal = new Button { Content = T("Herstel origineel", "Restore original"), Margin = new Thickness(0, 0, 6, 0) };
        var cancel = new Button { Content = T("Annuleer", "Cancel"), IsCancel = true, Margin = new Thickness(0, 0, 6, 0) };
        var apply = new Button { Content = T("Bewaar in project", "Save to project"), IsDefault = true, Style = (Style)FindResource("Primary") };
        actions.Children.Add(useOriginal);
        actions.Children.Add(cancel);
        actions.Children.Add(apply);
        panel.Children.Add(actions);
        var selected = initial;
        var candidate = new SafeHouseGadgetTuning.Values();
        var loading = false;
        selector.SelectionChanged += (_, _) =>
        {
            if (selector.SelectedItem is not StockGadgetChoice choice) return;
            selected = choice.Gadget;
            controls.Text = GadgetSamples.Control(selected.Use, settings.Language != "en");
            var english = selected.Description ?? "";
            description.Text = selected.Name == "ENGLISHpowerup_shield_name"
                ? T("Intern USA-record. Beschikbaarheid tijdens het spelen is onbevestigd.",
                    "Internal USA record. Availability during play is unconfirmed.")
                : T(string.IsNullOrWhiteSpace(selected.DescriptionNl) ? english : selected.DescriptionNl, english);
            // The original descriptions use an inline controller font from the game.
            if (description.Text.Contains("&2", StringComparison.Ordinal))
                description.Text = description.Text.Replace("&2T&.", "△").Replace("&2X&.", "×")
                    .Replace("&2S&.", "□").Replace("&2O&.", "○") + "\n" +
                    T("Gebruik de bijbehorende knoppen van je eigen indeling.",
                      "Use the matching inputs from your controller layout.");
            var saved = SafeHouseGadgetTuning.ReadProjectValues(archive, selected.Id);
            var baseline = new[] { selected.Original.PowerCost, selected.Original.PowerDrainPerSecond, selected.Original.Price };
            var authored = new[] { saved.PowerCost, saved.PowerDrainPerSecond, saved.Price };
            var fields = new[] { "powerCost", "powerDrainPerSecond", "price" };
            loading = true;
            for (var index = 0; index < inputs.Length; index++)
            {
                inputs[index].IsEnabled = selected.Editable.Contains(fields[index]);
                inputs[index].Text = authored[index]?.ToString(CultureInfo.InvariantCulture) ?? "";
                inputs[index].ToolTip = baseline[index] is { } original
                    ? T($"Originele waarde · {original}", $"Original value · {original}") : null;
            }
            loading = false;
            ValidateValues();
        };
        foreach (var input in inputs) input.TextChanged += (_, _) => { if (!loading) ValidateValues(); };
        useOriginal.Click += (_, _) =>
        {
            foreach (var input in inputs) input.Clear();
        };
        apply.Click += (_, _) => dialog.DialogResult = true;
        selector.SelectedItem = selector.Items.Cast<StockGadgetChoice>().Single(choice => choice.Gadget.Id == initial.Id);
        if (dialog.ShowDialog() != true || !SafeHouseGadgetTuning.Set(archive, selected, candidate)) return;
        // The stored item ID was read from this catalog. Never apply it to a different edition.
        if (SafeHouseGadgetTuning.HasEdits(archive) && archive.Regions.Count > 1)
            archive.Manifest["regions"] = new System.Text.Json.Nodes.JsonArray(game.Region);
        modified = true;
        UpdatePlaytestControls();
        RefreshProjectOverview();
        Log(T($"Gadgetinstellingen opgeslagen · {GadgetName(selected)}", $"Gadget settings saved · {GadgetName(selected)}"));

        TextBox AddField(string label, int column)
        {
            var field = new StackPanel { Margin = new Thickness(0, 0, column < 2 ? 7 : 0, 0) };
            field.Children.Add(new TextBlock { Text = label, TextWrapping = TextWrapping.Wrap, MinHeight = 2.8 * FontSize, Margin = new Thickness(0, 0, 0, 4) });
            var input = new TextBox { MaxLength = 4 };
            AutomationProperties.SetName(input, label);
            field.Children.Add(input);
            Grid.SetColumn(field, column);
            values.Children.Add(field);
            return input;
        }

        void ValidateValues()
        {
            var numbers = new int?[3];
            for (var index = 0; index < inputs.Length; index++)
            {
                var input = inputs[index];
                if (!input.IsEnabled || string.IsNullOrWhiteSpace(input.Text)) continue;
                if (!int.TryParse(input.Text, NumberStyles.None, CultureInfo.InvariantCulture, out var number)
                    || (index == 2 ? number is < 1 or > 9999 : number is < 0 or > 100))
                {
                    apply.IsEnabled = false;
                    status.Text = T("Gebruik 0–100 voor kracht en 1–9999 voor de prijs.",
                        "Use 0–100 for power and 1–9999 for the price.");
                    return;
                }
                numbers[index] = number;
            }
            candidate = new SafeHouseGadgetTuning.Values(numbers[0], numbers[1], numbers[2]);
            apply.IsEnabled = useOriginal.IsEnabled = selected.Editable.Length > 0;
            if (!apply.IsEnabled)
            {
                status.Text = T("De game beheert de waarden voor dit gadget.", "The game controls the values for this gadget.");
                return;
            }
            var original = selected.Original;
            status.Text = T($"Een leeg veld gebruikt de gamewaarde. Origineel: {original.PowerCost?.ToString() ?? "—"} kracht per start, {original.PowerDrainPerSecond?.ToString() ?? "—"} per seconde, prijs {original.Price?.ToString() ?? "—"}.",
                $"A blank field uses the game value. Original: {original.PowerCost?.ToString() ?? "—"} power per start, {original.PowerDrainPerSecond?.ToString() ?? "—"} per second, price {original.Price?.ToString() ?? "—"}.");
        }
    }

    private string GadgetName(SafeHouseGadgetTuning.Gadget item)
    {
        var localized = T(string.IsNullOrWhiteSpace(item.NameNl) ? item.Name ?? "" : item.NameNl, item.Name ?? "");
        var name = localized == "ENGLISHpowerup_shield_name" ? $"Shield (record {item.Id})"
            : string.IsNullOrWhiteSpace(localized) ? $"Gadget {item.Id}" : localized;
        var actor = item.Actor ?? (item.Character.ValueKind == System.Text.Json.JsonValueKind.Number && item.Character.TryGetInt32(out var id) ? id switch
        {
            24 => "Sly", 25 => "Bentley", 26 => "Murray", _ => ""
        } : "");
        return string.IsNullOrEmpty(actor) ? name : $"{name} · {actor}";
    }

    private sealed record StockGadgetChoice(SafeHouseGadgetTuning.Gadget Gadget, string Label);
}
