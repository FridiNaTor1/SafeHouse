using System.Windows;
using System.Windows.Automation;
using System.Windows.Controls;
using System.Windows.Input;
using System.Windows.Media;
using Glyph = System.Windows.Shapes.Path;

namespace SlySdk.Native;

public partial class ShortcutDialog : Window
{
    internal ShortcutMap Draft { get; }
    private sealed record Entry(ShellShortcut Command, Grid Row, TextBlock Default, Button Bind, Button Reset);
    private readonly List<Entry> entries = [];
    private readonly Dictionary<string,TextBlock> sections = [];
    private readonly bool english;
    private Entry? listening;
    private string T(string nl, string en) => english ? en : nl;

    internal ShortcutDialog(Window owner, bool english, IReadOnlyDictionary<string,string>? overrides)
    {
        this.english = english;
        Draft = new ShortcutMap(overrides);
        InitializeComponent();
        Owner = owner;
        Icon = owner.Icon;
        FontSize = owner.FontSize;
        FontFamily = owner.FontFamily;
        ShowActivated = owner.ShowActivated;
        Width = Math.Min(Width, SystemParameters.WorkArea.Width);
        Height = Math.Min(Height, SystemParameters.WorkArea.Height);
        Title = T("Sneltoetsen", "Keyboard shortcuts");
        SearchHint.Text = T("Zoek op opdracht of sneltoets", "Search by command or shortcut");
        AutomationProperties.SetName(Filter, SearchHint.Text);
        ClearFilter.ToolTip = T("Zoekopdracht wissen", "Clear search");
        AutomationProperties.SetName(ClearFilter, (string)ClearFilter.ToolTip);
        NoResults.Text = T("Geen opdracht gevonden. Wis de zoekopdracht om alle toetsen te zien.",
            "No matching command. Clear the search to see all shortcuts.");
        ResetAll.Content = T("Alles herstellen", "Reset all");
        ApplyButton.Content = T("Toepassen", "Apply");
        CancelButton.Content = T("Annuleren", "Cancel");
        foreach (var command in ShortcutMap.Commands) Add(command);
        UpdateRows();
        if (Draft.InvalidPreferences)
            Message(T("Ongeldige of dubbele sneltoetsen zijn teruggezet. Kies Toepassen om die correcties op te slaan.",
                "Invalid or duplicate shortcuts were reset. Choose Apply to save these corrections."), true);
        else Instructions();
        Loaded += (_, _) => Filter.Focus();
        Deactivated += (_, _) => StopCapture();
    }

    private void Add(ShellShortcut command)
    {
        if (!sections.ContainsKey(command.Group))
        {
            var heading = new TextBlock
            {
                Text = command.Group switch
                {
                    "project" => "Project",
                    "workspace" => T("Werkruimte", "Workspace"),
                    _ => T("Documentatie", "Documentation")
                },
                FontWeight = FontWeights.SemiBold, Margin = new Thickness(9,8,7,5),
                Foreground = (Brush)FindResource("AccentHover")
            };
            sections.Add(command.Group, heading);
            Rows.Children.Add(heading);
        }
        var grid = new Grid { Margin = new Thickness(8,3,4,3) };
        grid.ColumnDefinitions.Add(new ColumnDefinition());
        grid.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(156) });
        grid.ColumnDefinitions.Add(new ColumnDefinition { Width = GridLength.Auto });
        var caption = new StackPanel { VerticalAlignment = VerticalAlignment.Center, Margin = new Thickness(0,0,9,0) };
        string name = command.Title(english);
        caption.Children.Add(new TextBlock { Text = name, TextWrapping = TextWrapping.Wrap });
        var standard = new TextBlock
        {
            Text = T("Standaard ", "Default ") + command.Default,
            TextWrapping = TextWrapping.Wrap, Foreground = (Brush)FindResource("Muted"),
            FontSize = Math.Max(11,FontSize-1)
        };
        caption.Children.Add(standard);
        var bind = new Button { Padding = new Thickness(4), VerticalAlignment = VerticalAlignment.Center };
        var reset = new Button
        {
            Style = (Style)FindResource("ToolbarIcon"), Margin = new Thickness(4,0,0,0),
            VerticalAlignment = VerticalAlignment.Center,
            Content = new Glyph
            {
                Width = 15, Height = 15, Stretch = Stretch.Uniform,
                Stroke = (Brush)FindResource("Text"), StrokeThickness = 1.5, Data = (Geometry)FindResource("UndoIcon")
            },
            ToolTip = T("Herstel ", "Restore ") + name + " · " + command.Default
        };
        AutomationProperties.SetAutomationId(bind, "Shortcut." + command.Id);
        AutomationProperties.SetAutomationId(reset, "ShortcutReset." + command.Id);
        AutomationProperties.SetName(reset, (string)reset.ToolTip);
        Grid.SetColumn(bind, 1);
        Grid.SetColumn(reset, 2);
        grid.Children.Add(caption);
        grid.Children.Add(bind);
        grid.Children.Add(reset);
        Rows.Children.Add(grid);
        var entry = new Entry(command, grid, standard, bind, reset);
        entries.Add(entry);
        bind.Click += (_, _) =>
        {
            if (listening == entry) { StopCapture(); return; }
            bind.Focus();
            listening = entry;
            UpdateRows();
            Message(T("Druk de nieuwe combinatie in. Esc annuleert deze wijziging.",
                "Press the new shortcut. Esc cancels this change."));
        };
        bind.LostKeyboardFocus += (_, _) => { if (entry == listening) StopCapture(); };
        reset.Click += (_, _) => { bind.Focus(); SetKey(entry, command.Default); };
    }

    private void UpdateRows()
    {
        foreach (var entry in entries)
        {
            var c = entry.Command;
            string key = Draft[c.Id];
            bool changed = key != c.Default;
            entry.Reset.IsEnabled = changed;
            entry.Default.Visibility = changed ? Visibility.Visible : Visibility.Collapsed;
            entry.Bind.Content = entry == listening ? T("Druk toetsen…", "Press keys…") : key;
            if (entry == listening) entry.Bind.Background = (Brush)FindResource("Selected");
            else entry.Bind.ClearValue(BackgroundProperty);
            entry.Bind.ToolTip = T("Sneltoets wijzigen", "Change shortcut") + " · " + entry.Default.Text;
            AutomationProperties.SetName(entry.Bind, c.Title(english) + " · " + entry.Bind.Content);
            AutomationProperties.SetHelpText(entry.Bind, (string)entry.Bind.ToolTip);
        }
        ApplyButton.IsEnabled = listening == null;
    }

    private void FilterChanged(object sender, TextChangedEventArgs e)
    {
        string query = Filter.Text.Trim();
        ClearFilter.Visibility = Filter.Text.Length == 0 ? Visibility.Collapsed : Visibility.Visible;
        SearchHint.Visibility = Filter.Text.Length == 0 ? Visibility.Visible : Visibility.Collapsed;
        foreach (var entry in entries)
        {
            var c = entry.Command;
            bool match = new[]{ c.Nl, c.En, Draft[c.Id], c.Default, sections[c.Group].Text }
                .Any(value => value.Contains(query, StringComparison.OrdinalIgnoreCase));
            entry.Row.Visibility = match ? Visibility.Visible : Visibility.Collapsed;
        }
        foreach (var (group, heading) in sections)
            heading.Visibility = entries.Any(r => r.Command.Group == group && r.Row.Visibility == Visibility.Visible)
                ? Visibility.Visible : Visibility.Collapsed;
        NoResults.Visibility = sections.Values.All(h => h.Visibility == Visibility.Collapsed) ? Visibility.Visible : Visibility.Collapsed;
        Viewport.ScrollToTop();
    }

    private void ClearSearch(object sender, RoutedEventArgs e) { Filter.Clear(); Filter.Focus(); }

    private void Message(string text, bool warning = false)
    {
        Feedback.Foreground = (Brush)FindResource(warning ? "Warning" : "Muted");
        Feedback.Text = text;
    }

    private void Instructions() => Message(T(
        "Kies een sneltoets en druk de nieuwe combinatie in. Bewerken, zoeken en debuggen houden hun eigen toetsen.",
        "Select a shortcut and press the new keys. Editing, search and debugging keep their own shortcuts."));

    private void StopCapture()
    {
        if (listening == null) return;
        listening = null;
        UpdateRows();
        Instructions();
    }

    private void ReadKey(object sender, KeyEventArgs e)
    {
        if (listening == null)
        {
            if (e.Key == Key.F && Keyboard.Modifiers == ModifierKeys.Control)
            {
                Filter.Focus();
                Filter.SelectAll();
                e.Handled = true;
            }
            else if (Filter.IsKeyboardFocused && e.Key is Key.Enter or Key.Down)
            {
                entries.FirstOrDefault(r => r.Row.Visibility == Visibility.Visible)?.Bind.Focus();
                e.Handled = true;
            }
            return;
        }
        if (e.Key is Key.Tab or Key.System) { StopCapture(); return; }
        e.Handled = true;
        if (e.IsRepeat || e.Key is Key.LeftCtrl or Key.RightCtrl or Key.LeftShift or Key.RightShift) return;
        if (e.Key == Key.Escape) { StopCapture(); return; }
        SetKey(listening, MainWindow.ShortcutChord(e.Key, Keyboard.Modifiers));
    }

    private void SetKey(Entry entry, string? key)
    {
        listening = null;
        var command = entry.Command;
        if (Draft.Assign(command.Id, key, out var other))
            Message(T("Gewijzigd", "Changed") + $" · {command.Title(english)}   {key}");
        else if (other != null)
            Message(T($"{key} hoort al bij ‘{other.Nl}’. Wijzig eerst die opdracht.",
                $"{key} is already assigned to ‘{other.En}’. Change that command first."), true);
        else
            Message(T("Toets gereserveerd. Kies F1, F2, F5, F7, F11 of Ctrl met een cijfer of vrije letter. Shift mag erbij.",
                "Key reserved. Try F1, F2, F5, F7, F11 or Ctrl with a digit or available letter. Ctrl+Shift also works."), true);
        UpdateRows();
    }

    private void RestoreAll(object sender, RoutedEventArgs e)
    {
        Draft.Reset();
        Filter.Clear();
        UpdateRows();
        Message(T("Alle standaardtoetsen zijn teruggezet. Kies Toepassen om op te slaan.",
            "All default shortcuts restored. Choose Apply to save."));
    }

    private void Accept(object sender, RoutedEventArgs e)
    {
        if (listening == null) DialogResult = true;
    }
}
