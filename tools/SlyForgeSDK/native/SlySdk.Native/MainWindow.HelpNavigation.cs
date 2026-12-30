using System.Windows;
using System.Windows.Automation;
using System.Windows.Controls;
using System.Windows.Data;
using System.Windows.Input;
using System.Windows.Media;

namespace SlySdk.Native;

public partial class MainWindow
{
    private sealed record HandbookSection(string Chapter, int Index, string Title, string Text);
    private readonly Dictionary<(string Id, string Language), HandbookSection[]> handbookIndex = [];
    private readonly List<TextBlock> handbookAnchors = [];
    private readonly ComboBox handbookSections = new() { Width = 218, Margin = new Thickness(0, 0, 3, 0) };
    private readonly TextBlock handbookPrompt = new() { VerticalAlignment = VerticalAlignment.Center, Margin = new Thickness(8, 0, 25, 0), IsHitTestVisible = false };
    private readonly TextBlock handbookPosition = new() { VerticalAlignment = VerticalAlignment.Center, Margin = new Thickness(5, 0, 5, 0) };
    private readonly StackPanel handbookNavigation = new() { Orientation = Orientation.Horizontal };
    private Button? handbookPrevious, handbookNext;
    private bool syncingHandbook;
    private HandbookSection[] sectionChoices = [];

    private HandbookSection[] HandbookSections(HelpChapter chapter)
    {
        var key = (chapter.Id, settings.Language);
        if (handbookIndex.TryGetValue(key, out var cached)) return cached;
        var sections = new List<HandbookSection>();
        var title = HelpTitle(chapter);
        var body = new System.Text.StringBuilder();
        var fenced = false;
        using var source = new System.IO.StringReader(HelpSource(chapter.Id));
        while (source.ReadLine() is { } line)
        {
            if (line.StartsWith("```", StringComparison.Ordinal)) fenced = !fenced;
            if (!fenced && line.StartsWith('#') && line.IndexOf(' ') is > 0 and <= 6)
            {
                if (body.Length > 0) SaveSection();
                title = line[(line.IndexOf(' ') + 1)..];
            }
            body.AppendLine(line);
        }
        SaveSection();
        return handbookIndex[key] = sections.ToArray();

        void SaveSection()
        {
            // Search rendered lines and wrapped prose as one phrase.
            sections.Add(new HandbookSection(chapter.Id, sections.Count, title,
                System.Text.RegularExpressions.Regex.Replace(body.ToString(), @"\s+", " ")));
            body.Clear();
        }
    }

    private void InitializeHandbookNavigation()
    {
        if (handbookPrevious != null) return;
        handbookNavigation.SetBinding(VisibilityProperty, new Binding("Visibility") { Source = HandbookView });
        var selector = new Grid();
        selector.Children.Add(handbookSections);
        selector.Children.Add(handbookPrompt);
        handbookNavigation.Children.Add(selector);
        handbookPrevious = Arrow("M14 5 L7 12 L14 19", -1);
        handbookNavigation.Children.Add(handbookPosition);
        handbookNext = Arrow("M9 5 L16 12 L9 19", 1);
        ScriptActions.Children.Insert(0, handbookNavigation);
        handbookSections.SelectionChanged += (_, _) =>
        {
            var index = handbookSections.SelectedIndex;
            if (!syncingHandbook && index >= 0 && index < sectionChoices.Length)
                NavigateHandbook(sectionChoices[index]);
        };
        BrowserQuery.TextChanged += (_, _) =>
        {
            if (current == "docs" && !selecting) UpdateHandbookSections();
        };
        BrowserQuery.PreviewKeyDown += (_, e) =>
        {
            if (current != "docs") return;
            if (e.Key == Key.Enter)
            {
                StepHandbook(Keyboard.Modifiers.HasFlag(ModifierKeys.Shift) ? -1 : 1);
                e.Handled = true;
            }
            else if (e.Key == Key.Escape && BrowserQuery.Text.Length > 0)
            {
                BrowserQuery.Clear();
                e.Handled = true;
            }
        };

        Button Arrow(string path, int direction)
        {
            var button = new Button
            {
                Padding = new Thickness(6, 2, 6, 2),
                Content = new System.Windows.Shapes.Path
                {
                    Style = (Style)FindResource("Glyph"), Data = Geometry.Parse(path), Width = 9, Height = 12
                }
            };
            button.Click += (_, _) => StepHandbook(direction);
            handbookNavigation.Children.Add(button);
            return button;
        }
    }

    private void StepHandbook(int direction)
    {
        if (sectionChoices.Length == 0) return;
        var from = handbookSections.SelectedIndex;
        if (from < 0 && direction < 0) from = 0;
        NavigateHandbook(sectionChoices[(from + direction + sectionChoices.Length) % sectionChoices.Length]);
    }

    private void UpdateHandbookSections(HandbookSection? target = null)
    {
        InitializeHandbookNavigation();
        var query = BrowserQuery.Text.Trim();
        var searching = query.Length > 0;
        var chapters = HelpChapters;
        var rows = new List<HandbookSection>();
        foreach (var chapter in chapters)
        {
            if (!searching && chapter.Id != helpChapter) continue;
            var parts = HandbookSections(chapter);
            if (!searching) rows.AddRange(parts);
            else
            {
                var before = rows.Count;
                rows.AddRange(parts.Where(section => section.Text.Contains(query, StringComparison.OrdinalIgnoreCase)));
                if (rows.Count == before && MatchHelpTitle(chapter, query)) rows.Add(parts[0]);
            }
        }
        sectionChoices = rows.ToArray();
        syncingHandbook = true;
        try
        {
            handbookSections.Items.Clear();
            var severalChapters = searching && rows.Any(section => section.Chapter != rows[0].Chapter);
            foreach (var section in rows)
            {
                var label = severalChapters ? $"{section.Title}  ·  {HelpTitle(chapters.Single(c => c.Id == section.Chapter))}" : section.Title;
                var item = new ComboBoxItem { Content = label, ToolTip = label };
                AutomationProperties.SetName(item, label);
                handbookSections.Items.Add(item);
            }
            var index = target is null ? rows.FindIndex(item => item.Chapter == helpChapter) : rows.IndexOf(target);
            handbookPrompt.Text = rows.Count == 0 ? T("Geen resultaat", "No matches") : T("Kies een resultaat", "Choose a match");
            handbookPrompt.Visibility = index < 0 ? Visibility.Visible : Visibility.Collapsed;
            handbookSections.SelectedIndex = index;
            handbookSections.IsEnabled = rows.Count != 0;
            handbookPosition.Text = index < 0 ? rows.Count.ToString() : $"{index + 1} / {rows.Count}";
            var hint = searching ? T("Zoekresultaten per sectie", "Search results by section") : T("In dit hoofdstuk", "In this chapter");
            handbookSections.ToolTip = index >= 0 ? rows[index].Title : hint;
            AutomationProperties.SetName(handbookSections, hint);
            handbookPrevious!.IsEnabled = handbookNext!.IsEnabled = rows.Count > 1 || index < 0 && rows.Count > 0;
            handbookPrevious.ToolTip = T("Vorige sectie · Shift+Enter in zoekveld", "Previous section · Shift+Enter in search");
            handbookNext.ToolTip = T("Volgende sectie · Enter in zoekveld", "Next section · Enter in search");
            AutomationProperties.SetName(handbookPrevious, (string)handbookPrevious.ToolTip);
            AutomationProperties.SetName(handbookNext, (string)handbookNext.ToolTip);
            if (index >= 0) ScrollToHandbookSection(rows[index]);
        }
        finally { syncingHandbook = false; }
    }

    private bool MatchHelpTitle(HelpChapter chapter, string query) =>
        HelpTitle(chapter).Contains(query, StringComparison.OrdinalIgnoreCase)
        || chapter.Id.Contains(query, StringComparison.OrdinalIgnoreCase);

    private void NavigateHandbook(HandbookSection section)
    {
        if (section.Chapter != helpChapter) OpenHelpChapter(section.Chapter);
        UpdateHandbookSections(section);
    }

    private void ScrollToHandbookSection(HandbookSection section)
    {
        if (section.Index == 0) { HandbookView.ScrollToTop(); return; }
        if (section.Index >= handbookAnchors.Count) return;
        var heading = handbookAnchors[section.Index];
        HandbookView.Dispatcher.InvokeAsync(() =>
        {
            if (current != "docs" || !heading.IsDescendantOf(HandbookContent) || !HandbookContent.IsVisible) return;
            var point = heading.TranslatePoint(new Point(), HandbookContent);
            HandbookView.ScrollToVerticalOffset(point.Y + HandbookContent.Margin.Top - 6);
        }, System.Windows.Threading.DispatcherPriority.Loaded);
    }

    private void AddHandbookShortcuts()
    {
        var panel = new WrapPanel { Margin = new Thickness(0, 2, 0, 8) };
        if (helpChapter == "SDK")
        {
            Add(T("Nieuwe mod", "New mod"), "NewIcon", "new");
            Add(T("Level bewerken", "Edit level"), "WorldIcon", "pick-level");
            Add(T("Modelbouwer", "Model Builder"), "MeshIcon", "builder");
            Add(T("Voorbeelden", "Examples"), "FolderIcon", "mod-examples");
        }
        else if (helpChapter == "Runtime")
        {
            Add("Game API", "CodeIcon", "explorer-api");
            if (IsGuestProject) Add(T("Rechten en mods", "Permissions and mods"), "BuildIcon", "guestDependencies");
            Add(T("Spelvoorbeelden", "Game samples"), "FolderIcon", "game-samples");
        }
        else if (helpChapter == "GameSamples")
        {
            Add(T("Spelvoorbeelden", "Game samples"), "FolderIcon", "game-samples");
            Add(T("Modelbouwer", "Model Builder"), "MeshIcon", "builder");
        }
        else if (helpChapter is "Worlds" or "Campaign") Add(T("Level bewerken", "Edit level"), "WorldIcon", "pick-level");
        else if (helpChapter == "Models")
        {
            Add(T("Modelbouwer", "Model Builder"), "MeshIcon", "builder");
            Add(T("Personages", "Characters"), "CharacterIcon", "characters");
        }
        else if (helpChapter == "Shaders") Add(T("Texturen", "Textures"), "TextureIcon", "textures");
        else if (helpChapter is "Scripts" or "API" or "Wasm" or "Garage")
        {
            if (helpChapter == "Garage") Add(T("Voertuig maken", "Create vehicle"), "NewIcon", "newCoupeGuest");
            Add("Scripts", "CodeIcon", "scripts");
            Add(T("Modbibliotheek", "Mod library"), "FolderIcon", "guestLibrary");
        }
        if (panel.Children.Count != 0) HandbookContent.Children.Add(panel);

        void Add(string label, string icon, string action)
        {
            var content = new StackPanel { Orientation = Orientation.Horizontal };
            content.Children.Add(new System.Windows.Shapes.Path
            {
                Style = (Style)FindResource("Glyph"), Data = (Geometry)FindResource(icon),
                Width = 14, Height = 14, Margin = new Thickness(0, 0, 7, 0)
            });
            content.Children.Add(new TextBlock { Text = label });
            var link = new Button { Content = content, Tag = action, Margin = new Thickness(0, 0, 5, 5) };
            AutomationProperties.SetName(link, label);
            link.Click += Command;
            panel.Children.Add(link);
        }
    }
}
