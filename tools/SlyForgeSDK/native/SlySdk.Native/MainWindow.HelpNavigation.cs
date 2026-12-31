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
    private readonly WrapPanel handbookNavigation = new();
    private readonly StackPanel handbookMatches = new();
    private Button? handbookPrevious, handbookNext;
    private bool syncingHandbook;
    private HandbookSection[] sectionChoices = [];
    private int handbookScrollRequest;

    private IEnumerable<HandbookSection> MatchingSections(HelpChapter chapter, string query)
    {
        var terms = query.Split((char[]?)null, StringSplitOptions.RemoveEmptyEntries);
        var sections = HandbookSections(chapter);
        var title = HelpTitle(chapter) + " " + chapter.Id;
        if (terms.All(word => title.Contains(word, StringComparison.OrdinalIgnoreCase)))
            return sections.Take(1);
        return sections.Where(section => terms.All(word => section.Text.Contains(word, StringComparison.OrdinalIgnoreCase)
            || title.Contains(word, StringComparison.OrdinalIgnoreCase)));
    }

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
        ScriptActions.SizeChanged += (_, e) =>
        {
            // Wrap even when both the Explorer and chapter column are open.
            handbookNavigation.MaxWidth = Math.Max(1, e.NewSize.Width);
            handbookSections.Width = Math.Clamp(e.NewSize.Width - 136, Math.Min(e.NewSize.Width, 144), 340);
        };
        AutomationProperties.SetAutomationId(handbookSections, "HandbookSections");
        handbookSections.SizeChanged += (_, e) =>
        {
            foreach (var item in handbookSections.Items.OfType<ComboBoxItem>())
                if (item.Content is TextBlock caption) caption.MaxWidth = Math.Max(1, e.NewSize.Width - 38);
        };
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
            else rows.AddRange(MatchingSections(chapter, query));
        }
        if (searching)
            rows = rows.OrderByDescending(row => row.Title.Contains(query, StringComparison.OrdinalIgnoreCase))
                .ThenByDescending(row => row.Text.Contains(query, StringComparison.OrdinalIgnoreCase)).ToList();
        sectionChoices = rows.ToArray();
        syncingHandbook = true;
        try
        {
            handbookSections.Items.Clear();
            var severalChapters = searching && rows.Any(section => section.Chapter != rows[0].Chapter);
            foreach (var section in rows)
            {
                var label = severalChapters ? $"{section.Title}  ·  {HelpTitle(chapters.Single(c => c.Id == section.Chapter))}" : section.Title;
                var caption = new TextBlock { Text = label, TextWrapping = TextWrapping.Wrap, MaxWidth = Math.Max(1, handbookSections.Width - 38) };
                var item = new ComboBoxItem { Content = caption, ToolTip = label };
                AutomationProperties.SetName(item, label);
                handbookSections.Items.Add(item);
            }
            var index = target is not null ? rows.IndexOf(target) :
                searching ? -1 : rows.FindIndex(item => item.Chapter == helpChapter);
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
            ShowHandbookMatches(searching && index < 0 ? query : "", rows);
            if (index >= 0) ScrollToHandbookSection(rows[index]);
            else { ++handbookScrollRequest; HandbookView.ScrollToTop(); }
        }
        finally { syncingHandbook = false; }
    }

    private void NavigateHandbook(HandbookSection section)
    {
        if (section.Chapter != helpChapter) OpenHelpChapter(section.Chapter);
        UpdateHandbookSections(section);
    }

    private void ScrollToHandbookSection(HandbookSection section)
    {
        var request = ++handbookScrollRequest;
        if (section.Index == 0) { HandbookView.ScrollToTop(); return; }
        if (section.Index >= handbookAnchors.Count) return;
        var heading = handbookAnchors[section.Index];
        HandbookView.Dispatcher.InvokeAsync(() =>
        {
            if (request != handbookScrollRequest || current != "docs" || !heading.IsDescendantOf(HandbookContent)
                || !HandbookContent.IsVisible) return;
            HandbookView.UpdateLayout();
            var point = heading.TranslatePoint(new Point(), HandbookContent);
            HandbookView.ScrollToVerticalOffset(point.Y + HandbookContent.Margin.Top - 6);
        }, System.Windows.Threading.DispatcherPriority.Loaded);
    }

    private void AddHandbookShortcuts()
    {
        var panel = new WrapPanel { Margin = new Thickness(0, 2, 0, 8) };
        if (helpChapter == "SDK")
        {
            AddHandbookPaths();
            return;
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
        else if (helpChapter == "Worlds") Add(T("Level bewerken", "Edit level"), "WorldIcon", "pick-level");
        else if (helpChapter == "Logic") Add(T("Visuele logica", "Logic Studio"), "ObjectsIcon", "logic-studio");
        else if (helpChapter == "Campaign") Add(T("Campagnestudio", "Campaign Studio"), "WorldIcon", "campaign-studio");
        else if (helpChapter == "Models")
        {
            Add(T("Modelbouwer", "Model Builder"), "MeshIcon", "builder");
            Add(T("Animatiestudio", "Animation Studio"), "CharacterIcon", "rig-workshop");
            Add(T("Personages", "Characters"), "CharacterIcon", "characters");
        }
        else if (helpChapter == "Shaders")
        {
            Add("Shader Studio", "LightIcon", "shader-studio");
            Add("Shader Studio · " + T("Online openen", "Open online"), "WorldIcon", "shader-lab");
            if (IsGuestProject && project!.Entries.ContainsKey(GuestShaders.Fragment))
                Add(GuestShaders.Fragment, "CodeIcon", "shader-project");
            Add(T("Texturen", "Textures"), "TextureIcon", "textures");
        }
        else if (helpChapter is "Scripts" or "API" or "Wasm" or "Garage")
        {
            if (helpChapter == "Wasm")
            {
                Add(T("Nieuwe C++-mod", "New C++ mod"), "NewIcon", "blank-sdk");
                Add(T("Modvoorbeelden", "Mod examples"), "FolderIcon", "mod-examples");
                Add(T("HUD en camera", "HUD and camera"), "ViewportIcon", "component-builder");
            }
            if (helpChapter is "Garage" or "Wasm") Add(T("Spelvoorbeelden", "Game samples"), "FolderIcon", "game-samples");
            if (helpChapter == "Garage") Add(T("Voertuig maken", "Create vehicle"), "NewIcon", "mobility-studio");
            Add("Scripts", "CodeIcon", "scripts");
            Add(T("Modbibliotheek", "Mod library"), "FolderIcon", "guestLibrary");
        }
        else if (helpChapter is "Gadgets" or "ValueForms")
            Add(T("Voorbeelden", "Examples"), "FolderIcon", "mod-examples");
        if (panel.Children.Count != 0) HandbookContent.Children.Add(panel);
        if (helpChapter is "Runtime" or "API" or "Scripts" or "Wasm" or "Garage") AddApiShortcuts();
        if (helpChapter is "GameSamples" or "Garage" or "Gadgets") AddSampleShortcuts();

        void Add(string label, string icon, string action)
        {
            panel.Children.Add(HandbookButton(label, icon, action, () => Run(action)));
        }
    }
}
