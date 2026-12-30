using System.IO;
using System.Text;
using System.Text.RegularExpressions;
using System.Windows;
using System.Windows.Automation;
using System.Windows.Controls;
using System.Windows.Documents;
using System.Windows.Media;
using ICSharpCode.AvalonEdit;

namespace SlySdk.Native;

public partial class MainWindow
{
    private sealed record HelpChapter(string Id, string Dutch, string English);
    private HelpChapter[] HelpChapters => platformDeveloperMode
        ? AllHelpChapters : ModHelpChapters;
    private static readonly HelpChapter[] AllHelpChapters =
    [
        new("SDK", "Aan de slag", "Getting started"),
        new("Wasm", "C++-mods en WebAssembly", "C++ mods and WebAssembly"),
        new("Runtime", "C++-functies en rechten", "C++ functions and permissions"),
        new("GameSamples", "Spelvoorbeelden en besturing", "Game samples and controls"),
        new("Garage", "Voertuigen en garage", "Vehicles and garage"),
        new("API", "API-referentie en hooks", "API reference and hooks"),
        new("Worlds", "Werelden en gamecode", "Worlds and game code"),
        new("Models", "Personages, schepen en objecten", "Characters, ships and objects"),
        new("Gadgets", "Jetpack-HUD en vertalingen", "Jetpack HUD and translations"),
        new("Platform", "Enginebron en builds", "Engine source and builds"),
        new("GadgetRuntime", "Jetpack-runtime (C++)", "Jetpack runtime (C++)"),
        new("ValueForms", "Eigen waardenformulieren", "Custom value forms"),
        new("Scripts", "Missies, Lua en Splice", "Missions, Lua and Splice"),
        new("Shaders", "Materialen, UV en shaders", "Materials, UVs and shaders"),
        new("Logic", "Visuele logica zonder code", "Visual scripting without code"),
        new("Campaign", "Een eigen campagne bouwen", "Build an original campaign")
    ];
    private static readonly HelpChapter[] ModHelpChapters =
        AllHelpChapters.Where(chapter => chapter.Id is not ("GadgetRuntime" or "Platform")).ToArray();
    private string helpChapter = "SDK";

    private string HelpTitle(HelpChapter chapter) => T(chapter.Dutch, chapter.English);

    private string HelpSource(string id) =>
        id == "GadgetRuntime" ? GadgetRuntimeHelp() : File.ReadAllText(Path.Combine(Assets, "Help", $"{id}.{settings.Language}.md"));

    private void OpenHelpChapter(string id)
    {
        if (!HelpChapters.Any(chapter => chapter.Id == id)) return;
        Try(() =>
        {
            helpChapter = id;
            if (current != "docs") Show("docs");
            else
            {
                UseText(null);
                selecting = true;
                try { BrowserRows.SelectedItem = BrowserRows.Items.Cast<BrowserItem>().FirstOrDefault(item => item.Value == id); }
                finally { selecting = false; }
                SelectWorkspaceInTree("docs");
                if (!string.IsNullOrWhiteSpace(BrowserQuery.Text) &&
                    sectionChoices.FirstOrDefault(section => section.Chapter == id) is { } first)
                    UpdateHandbookSections(first);
            }
        });
    }

    private bool HelpMatches(BrowserItem item, string query) => query.Length == 0
        || HelpChapters.Any(chapter => chapter.Id == item.Value && MatchingSections(chapter, query).Any());

    private string? firstHandbookExample;
    private (string Chapter, string Language, bool JetpackProject, bool Guest, bool Shader, string? Region, bool Platform)? displayedHandbook;

    private TextBlock? handbookKeyGuide;

    private void UpdateHandbookKeyGuide()
    {
        if (handbookKeyGuide == null) return;
        // A chapter can also discuss local controls and contain literal code. Leave both intact.
        var changed = ShortcutMap.Commands.Where(c => ShortcutKey(c.Id) != c.Default)
            .Select(c => $"{c.Title(settings.Language == "en")}  {c.Default} → {ShortcutKey(c.Id)}").ToArray();
        handbookKeyGuide.Visibility = changed.Length == 0 ? Visibility.Collapsed : Visibility.Visible;
        handbookKeyGuide.Text = changed.Length == 0 ? "" : T(
            "De gids noemt de standaardtoetsen. In het hoofdvenster gebruik je je eigen toetsen.",
            "The guide shows default keys. Your shortcuts apply in the main window.") +
            "\n" + string.Join("   ·   ", changed);
    }

    private void RenderHandbook()
    {
        var key = (helpChapter, settings.Language, IsJetpackProject, IsGuestProject,
            IsGuestProject && project!.Entries.ContainsKey(GuestShaders.Fragment), activeInstallation?.Region, platformDeveloperMode);
        if (displayedHandbook == key)
        {
            UpdateHandbookSections();
            return;
        }
        handbookAnchors.Clear();
        var text = HelpSource(helpChapter);
        HandbookContent.Children.Clear();
        handbookMatches.Children.Clear();
        HandbookContent.Children.Add(handbookMatches);
        firstHandbookExample = null;
        if (helpChapter != "SDK") AddHandbookBreadcrumb();
        if (helpChapter == "GadgetRuntime" && IsJetpackProject)
        {
            var actions = new WrapPanel { Margin = new Thickness(0, 0, 0, 12) };
            foreach (var (caption, command) in new[]
            {
                (T("Bewerk enginecode", "Edit engine code"), "jetpack-engine"),
                (T("Jetpack-JSON", "Jetpack JSON"), "jetpack-json"),
                (T("Waardenformulier…", "Values form…"), "value-form"),
                (T("Exporteer Jetpack-mod…", "Export Jetpack mod…"), "export")
            })
            {
                var button = new Button { Content = caption, Margin = new Thickness(0, 0, 6, 4) };
                button.Click += (_, _) => Run(command);
                actions.Children.Add(button);
            }
            HandbookContent.Children.Add(actions);
        }
        var paragraph = new StringBuilder();
        var listItem = false;
        string[]? tableColumns = null;
        using var source = new StringReader(text);
        while (source.ReadLine() is { } line)
        {
            if (!line.StartsWith('|')) tableColumns = null;
            if (line.StartsWith("```", StringComparison.Ordinal))
            {
                FlushParagraph();
                var code = new StringBuilder();
                var language = line[3..].Trim();
                while (source.ReadLine() is { } codeLine && !codeLine.StartsWith("```", StringComparison.Ordinal))
                    code.AppendLine(codeLine);
                AddExample(language, code.ToString().TrimEnd('\r', '\n'));
            }
            else if (line.StartsWith('#') && line.IndexOf(' ') is > 0 and <= 6)
            {
                FlushParagraph();
                var number = line.IndexOf(' ');
                var heading = AddText(line[(number + 1)..], number == 1 ? 19 : 6);
                handbookAnchors.Add(heading);
                heading.FontSize = FontSize + (number == 1 ? 12 : number == 2 ? 6 : 3);
                heading.LineHeight = double.NaN;
                heading.Margin = new Thickness(0, number == 1 ? 0 : 16, 0, 8);
                if (number == 1)
                {
                    handbookKeyGuide = HandbookLabel("", "AccentHover");
                    handbookKeyGuide.Margin = new Thickness(0, 0, 0, 9);
                    UpdateHandbookKeyGuide();
                    HandbookContent.Children.Add(handbookKeyGuide);
                    AddHandbookShortcuts();
                }
                heading.FontWeight = FontWeights.SemiBold;
                AutomationProperties.SetHeadingLevel(heading, number == 1 ? AutomationHeadingLevel.Level1 : AutomationHeadingLevel.Level2);
            }
            else if (string.IsNullOrWhiteSpace(line)) FlushParagraph();
            else if (line.StartsWith('|'))
            {
                FlushParagraph();
                var cells = line.Trim().Trim('|').Split('|').Select(cell => cell.Trim()).ToArray();
                if (tableColumns == null) tableColumns = cells;
                else if (!cells.All(cell => cell.All(ch => ch is '-' or ':'))) AddHandbookRow(tableColumns, cells);
            }
            else if (line.StartsWith("- ", StringComparison.Ordinal) || Regex.IsMatch(line, @"^\d+\. "))
            {
                FlushParagraph();
                paragraph.Append(line.StartsWith("- ", StringComparison.Ordinal) ? "•  " + line[2..] : line);
                listItem = true;
            }
            else
            {
                if (paragraph.Length > 0) paragraph.Append(' ');
                paragraph.Append(line.Trim());
            }
        }
        FlushParagraph();
        HandbookView.ScrollToTop();
        displayedHandbook = key;
        UpdateHandbookSections();

        void FlushParagraph()
        {
            if (paragraph.Length == 0) return;
            AddText(paragraph.ToString(), listItem ? 6 : 11);
            listItem = false;
            paragraph.Clear();
        }
    }

    private void AddHandbookRow(string[] columns, string[] cells)
    {
        var row = new StackPanel();
        for (var index = 0; index < cells.Length; ++index)
        {
            if (index > 0 && index < columns.Length && cells.Length > 2)
                row.Children.Add(HandbookLabel(columns[index], "Muted", -1, true));
            var value = AddText(cells[index], 5, row);
            if (index == 0) { value.FontWeight = FontWeights.SemiBold; value.Foreground = (Brush)FindResource("AccentHover"); }
        }
        HandbookContent.Children.Add(new Border
        {
            Child = row, Background = (Brush)FindResource("Panel"), BorderBrush = (Brush)FindResource("Line"),
            BorderThickness = new Thickness(1), CornerRadius = new CornerRadius(5),
            Margin = new Thickness(0, 0, 0, 6), Padding = new Thickness(11, 8, 11, 3)
        });
    }

    private TextBlock AddText(string text, double spacing, Panel? host = null)
    {
        var block = new TextBlock { TextWrapping = TextWrapping.Wrap, FontSize = FontSize + 1,
            LineHeight = (FontSize + 1) * 1.52, Margin = new Thickness(0, 0, 0, spacing) };
        // Only approved API names and local, visible handbook chapters are interactive.
        foreach (var item in Regex.Split(text, @"(`[^`]+`|\*\*[^*]+\*\*|\[[^\]]+\]\([^\n)]+\))"))
        {
            if (item.StartsWith('`') && item.Length > 2)
            {
                var name = item[1..^1];
                var symbol = new Run(name) { FontFamily = CodeEditor.FontFamily, Foreground = (Brush)FindResource("AccentHover") };
                if (name is "sly_hud_set_message" or "sly::hud::message" or "sly_mod_update" or "sly_mod_init"
                    or "sly_mod_read_frame" or "sly_mod_submit_frame" or "level.enter" or "command.getResult"
                    or "on_world_ready" or "garage::car" or "context.world" or "context.record" or "context.region")
                {
                    var api = new Hyperlink(symbol) { ToolTip = "Game API · " + name };
                    api.Click += (_, _) => Try(() => CreateGameApiBrowser(name).ShowDialog());
                    block.Inlines.Add(api);
                }
                else block.Inlines.Add(symbol);
            }
            else if (item.StartsWith("**", StringComparison.Ordinal) && item.Length > 4)
                block.Inlines.Add(new Bold(new Run(item[2..^2])));
            else if (item.StartsWith('[') && Regex.Match(item, @"^\[([^\]]+)\]\(([^)]+)\)$") is { Success: true } link)
            {
                var label = link.Groups[1].Value;
                var chapter = HelpChapters.FirstOrDefault(c => link.Groups[2].Value == $"./{c.Id}.{settings.Language}.md");
                if (chapter == null) block.Inlines.Add(new Run(label));
                else
                {
                    var route = new Hyperlink(new Run(label)) { Foreground = (Brush)FindResource("AccentHover") };
                    route.Click += (_, _) =>
                    {
                        BrowserQuery.Clear();
                        OpenHelpChapter(chapter.Id);
                    };
                    block.Inlines.Add(route);
                }
            }
            else block.Inlines.Add(new Run(item));
        }
        (host ?? HandbookContent).Children.Add(block);
        return block;
    }

    private void AddExample(string language, string code)
    {
        if (string.IsNullOrWhiteSpace(code)) return;
        firstHandbookExample ??= code;
        var frame = new Border
        {
            Background = (Brush)FindResource("Panel"), BorderBrush = (Brush)FindResource("Line"),
            BorderThickness = new Thickness(1), CornerRadius = new CornerRadius(4), Margin = new Thickness(0, 2, 0, 13)
        };
        var panel = new DockPanel();
        var bar = new DockPanel { Margin = new Thickness(8, 4, 5, 2) };
        var copy = new Button { Content = T("Kopieer code", "Copy code"), Padding = new Thickness(6, 2, 6, 2) };
        copy.Click += (_, _) => Try(() => CopyHandbookExample(code));
        DockPanel.SetDock(copy, Dock.Right);
        bar.Children.Add(copy);
        bar.Children.Add(new TextBlock { Text = language, Foreground = (Brush)FindResource("Muted"), VerticalAlignment = VerticalAlignment.Center });
        DockPanel.SetDock(bar, Dock.Top);
        panel.Children.Add(bar);
        var highlighting = language.ToLowerInvariant() switch
        {
            "cpp" or "c++" or "c" => cppHighlighting,
            "json" => jsonHighlighting,
            "lua" => lua,
            "splice" => splice,
            _ => null
        };
        if (highlighting is not null)
        {
            panel.Children.Add(new TextEditor
            {
                IsReadOnly = true, Text = code, SyntaxHighlighting = highlighting, ShowLineNumbers = true,
                FontFamily = CodeEditor.FontFamily, FontSize = CodeEditor.FontSize, Foreground = CodeEditor.Foreground,
                Background = Brushes.Transparent, Margin = new Thickness(8, 5, 8, 8),
                WordWrap = true, HorizontalScrollBarVisibility = ScrollBarVisibility.Disabled,
                VerticalScrollBarVisibility = ScrollBarVisibility.Disabled
            });
        }
        else panel.Children.Add(new TextBlock
        {
            Text = code, TextWrapping = TextWrapping.Wrap, FontFamily = CodeEditor.FontFamily, Margin = new Thickness(8, 5, 8, 8)
        });
        frame.Child = panel;
        HandbookContent.Children.Add(frame);
    }

    private void CopyHandbookExample(string code)
    {
        Clipboard.SetText(code);
        Log(T("Code gekopieerd.", "Code copied."));
    }
}
