using System.Text.RegularExpressions;
using System.Windows;
using System.Windows.Automation;
using System.Windows.Controls;
using System.Windows.Controls.Primitives;
using System.Windows.Media;

namespace SlySdk.Native;

public partial class MainWindow
{
    private TextBlock HandbookLabel(string text, string brush = "Text", double delta = 0, bool bold = false) => new()
    {
        Text = text, TextWrapping = TextWrapping.Wrap, Foreground = (Brush)FindResource(brush),
        FontSize = FontSize + delta, FontWeight = bold ? FontWeights.SemiBold : FontWeights.Normal
    };

    private Button HandbookButton(string text, string icon, string id, Action execute, string style = "")
    {
        var row = new DockPanel();
        row.Children.Add(new System.Windows.Shapes.Path
        {
            Style = (Style)FindResource("Glyph"), Data = (Geometry)FindResource(icon),
            Width = 14, Height = 14, Margin = new Thickness(0, 0, 7, 0)
        });
        row.Children.Add(HandbookLabel(text));
        var button = new Button
        {
            Content = row, Tag = id, Padding = new Thickness(9, 5, 9, 5),
            HorizontalContentAlignment = HorizontalAlignment.Stretch, Margin = new Thickness(0, 0, 6, 5)
        };
        if (style != "") button.Style = (Style)FindResource(style);
        AutomationProperties.SetAutomationId(button, "Handbook." + id);
        AutomationProperties.SetName(button, text);
        button.Click += (_, _) => Try(execute);
        return button;
    }

    private void HandbookChapter(string chapter)
    {
        BrowserQuery.Clear();
        OpenHelpChapter(chapter);
    }

    private void AddHandbookBreadcrumb()
    {
        var row = new WrapPanel { Margin = new Thickness(0, 0, 0, 5) };
        row.Children.Add(HandbookButton(T("Alle leerroutes", "Learning paths"), "BookIcon", "SDK",
            () => HandbookChapter("SDK"), "Quiet"));
        row.Children.Add(HandbookButton(T("Zoeken in handboek", "Search handbook"), "SearchIcon", "search",
            () => { BrowserQuery.Focus(); BrowserQuery.SelectAll(); }, "Quiet"));
        HandbookContent.Children.Add(row);
    }

    private void AddHandbookPaths()
    {
        var actions = new WrapPanel { Margin = new Thickness(0, 2, 0, 8) };
        actions.Children.Add(HandbookButton(T("Nieuw project", "New project"), "NewIcon", "new", () => Run("new"), "Primary"));
        actions.Children.Add(HandbookButton(T("Voorbeelden", "Examples"), "FolderIcon", "mod-examples", () => Run("mod-examples")));
        actions.Children.Add(HandbookButton(T("Zoek in handboek", "Search handbook"), "SearchIcon", "search",
            () => { BrowserQuery.Focus(); BrowserQuery.SelectAll(); }));
        actions.Children.Add(HandbookButton(T("Gamegegevens", "Game data"), "WorldIcon", "game-settings", () => Run("game-settings")));
        HandbookContent.Children.Add(actions);

        var paths = new UniformGrid { Columns = 1, Margin = new Thickness(-4, 0, -4, 12) };
        AutomationProperties.SetAutomationId(paths, "HandbookPaths");
        paths.SizeChanged += (_, e) =>
        {
            int columns = e.NewSize.Width >= Math.Max(530, 39 * FontSize) ? 2 : 1;
            if (columns != paths.Columns) paths.Columns = columns;
        };
        Path("Logic", "ObjectsIcon", "AccentHover", T("Zonder code", "No code"),
            T("Maak een interactief baken", "Build an interactive beacon"),
            T("Geef een object een bereik en een reactie. Test en exporteer vanuit hetzelfde scherm.",
              "Give an object a range and a response. Test and export in the same window."),
            T("Visuele logica", "Logic Studio"), "logic-studio");
        Path("SDK", "CodeIcon", "AccentHover", "C++  /  WebAssembly",
            T("Toon je snelheid", "Show your speed"),
            T("Kies de snelheidsmeter. Bouw je mod en vergelijk stilstaan met lopen in de speeltest.",
              "Select the speedometer. Build your mod, then compare standing still with running in a playtest."),
            T("HUD en camera", "HUD and camera"), "component-builder");
        Path("Shaders", "LightIcon", "Warning", "GLSL",
            T("Vergelijk twee lichtsterktes", "Compare two intensities"),
            T("Verander de sterkte van een effect op hetzelfde beeld. Controleer de GLSL vóór je het in het spel test.",
              "Adjust a look on the same image. Check the GLSL before testing the effect in the game."),
            "Shader Studio", "shader-studio");
        Path("Models", "MeshIcon", "Good", "3D  /  GLB",
            T("Maak een eigen model", "Make your first model"),
            T("Begin met een blok, pas de afmetingen aan en sla op. Koppel het model daarna aan een spelobject.",
              "Start with a box, adjust its dimensions and save. Then learn how to bind it to a game object."),
            T("Modelbouwer", "Model Builder"), "builder");
        Path("Worlds", "WorldIcon", "AccentHover", "PAL  /  USA",
            T("Verplaats een object", "Move a level object"),
            T("Open v_ext, selecteer een object en druk op F. Vergelijk je opgeslagen wijziging met het level in het spel.",
              "Open v_ext, select an object and press F. Compare the saved edit with the level in the game."),
            T("Level kiezen", "Choose a level"), "pick-level");
        HandbookContent.Children.Add(paths);
        HandbookContent.Children.Add(HandbookLabel(T("Werkende voorbeelden", "Working examples"), "Text", 4, true));
        AddSampleShortcuts();
        AddApiShortcuts();

        void Path(string chapter, string icon, string colour, string topic, string title, string purpose, string caption, string action)
        {
            var panel = new DockPanel();
            var links = new WrapPanel { Margin = new Thickness(0, 10, 0, 0) };
            links.Children.Add(HandbookButton(caption, icon, action, () => Run(action)));
            var guide = HandbookButton(T("Uitleg", "Guide"), "BookIcon", chapter, () =>
            {
                if (chapter != "SDK") { HandbookChapter(chapter); return; }
                BrowserQuery.Clear();
                var firstLesson = HandbookSections(HelpChapters.Single(c => c.Id == "SDK")).Skip(1).FirstOrDefault();
                if (firstLesson != null) NavigateHandbook(firstLesson);
            }, "Quiet");
            AutomationProperties.SetName(guide, T("Handleiding", "Guide") + " · " + title);
            links.Children.Add(guide);
            DockPanel.SetDock(links, Dock.Bottom);
            panel.Children.Add(links);
            var stack = new StackPanel();
            var heading = HandbookLabel(title, "Text", 4, true);
            heading.Margin = new Thickness(0, 7, 0, 5);
            var tint = (SolidColorBrush)FindResource(colour);
            var band = new DockPanel();
            band.Children.Add(new System.Windows.Shapes.Path
            {
                Style = (Style)FindResource("Glyph"), Data = (Geometry)FindResource(icon),
                Stroke = tint, Width = 17, Height = 17, Margin = new Thickness(0, 0, 7, 0)
            });
            band.Children.Add(HandbookLabel(topic, colour, -1, true));
            stack.Children.Add(band);
            stack.Children.Add(heading);
            stack.Children.Add(HandbookLabel(purpose, "Muted"));
            panel.Children.Add(stack);
            paths.Children.Add(new Border
            {
                Background = new LinearGradientBrush(Color.FromArgb(22, tint.Color.R, tint.Color.G, tint.Color.B),
                    ((SolidColorBrush)FindResource("Panel")).Color, new Point(0, 0), new Point(1, .7)),
                BorderBrush = (Brush)FindResource("Line"),
                BorderThickness = new Thickness(1), CornerRadius = new CornerRadius(7),
                Margin = new Thickness(4), Padding = new Thickness(13, 11, 10, 6), Child = panel
            });
        }
    }

    private void AddSampleShortcuts()
    {
        var links = new WrapPanel { Margin = new Thickness(0, 7, 0, 8) };
        foreach (var (sample, description, step, result) in BundledStarters(activeInstallation?.Region))
        {
            var button = HandbookButton(sample.Title, "CodeIcon", sample.Key, () => OpenGameSamples(sample.Key));
            button.ToolTip = $"{description}\n{step}\n{result}";
            links.Children.Add(button);
        }
        if (helpChapter is not ("GameSamples" or "Garage"))
            links.Children.Add(HandbookButton(T("Spelvoorbeelden", "Game samples"), "FolderIcon", "game-samples",
                () => Run("game-samples")));
        if (links.Children.Count > 0) HandbookContent.Children.Add(links);
    }

    private void AddApiShortcuts()
    {
        var links = new WrapPanel { Margin = new Thickness(0, 3, 0, 7) };
        var topics = helpChapter switch
        {
            "Garage" => new[] { "garage::car", "sly_mod_read_frame", "vehicle::knockOutGuard" },
            "Scripts" => new[] { "on_world_ready", "context.world", "require" },
            "Runtime" => new[] { "sly_hud_set_message", "level.enter", "command.getResult" },
            "Wasm" => new[] { "sly_mod_init", "sly_mod_update", "sly_mod_event" },
            _ => new[] { "on_world_ready", "sly_hud_set_message", "sly_mod_update" }
        };
        foreach (var topic in topics)
            links.Children.Add(HandbookButton(topic, "CodeIcon", "api." + topic,
                () => CreateGameApiBrowser(topic).ShowDialog()));
        if (helpChapter != "API")
            links.Children.Add(HandbookButton(T("API-naslag", "API guide"), "BookIcon", "API",
                () => HandbookChapter("API"), "Quiet"));
        HandbookContent.Children.Add(links);
    }

    private void ShowHandbookMatches(string query, List<HandbookSection> rows)
    {
        handbookMatches.Children.Clear();
        if (query.Length == 0) return;
        var count = rows.Count;
        var title = count == 0 ? T("Geen sectie gevonden", "No matching section")
            : T($"Handboek · {count} gevonden", $"Handbook · {count} found");
        handbookMatches.Children.Add(HandbookLabel(title, "AccentHover", 3, true));
        var hint = HandbookLabel(count == 0
            ? T("Probeer één trefwoord of zoek rechtstreeks in de API.", "Try one keyword or search the API directly.")
            : T("Enter gaat vooruit, Shift+Enter gaat terug. Druk in het zoekveld op Esc om te wissen.",
                "Enter moves forward, Shift+Enter moves back. Press Esc in search to clear."), "Muted");
        hint.Margin = new Thickness(0, 5, 0, 8);
        handbookMatches.Children.Add(hint);
        foreach (var section in rows.Take(5))
        {
            var chapter = HelpTitle(HelpChapters.Single(c => c.Id == section.Chapter));
            var label = section.Title == chapter ? chapter : $"{chapter}  /  {section.Title}";
            var text = Regex.Replace(section.Text, @"[\x60*#]", "").Trim();
            var word = query.Split((char[]?)null, StringSplitOptions.RemoveEmptyEntries)
                .OrderByDescending(x => x.Length).FirstOrDefault(w => text.Contains(w, StringComparison.OrdinalIgnoreCase));
            var start = word == null ? 0 : Math.Max(0, text.IndexOf(word, StringComparison.OrdinalIgnoreCase) - 36);
            var excerpt = (start > 0 ? "…" : "") + text.Substring(start, Math.Min(145, text.Length - start))
                + (start + 145 < text.Length ? "…" : "");
            var result = new Button { HorizontalContentAlignment = HorizontalAlignment.Stretch, Margin = new Thickness(0,0,0,5) };
            var content = new StackPanel();
            content.Children.Add(HandbookLabel(label, "Text", 0, true));
            content.Children.Add(HandbookLabel(excerpt, "Muted", -1));
            result.Content = content;
            AutomationProperties.SetName(result, label);
            result.Click += (_, _) => NavigateHandbook(section);
            handbookMatches.Children.Add(result);
        }
        var actions = new WrapPanel { Margin = new Thickness(0, 3, 0, 17) };
        actions.Children.Add(HandbookButton(T("Zoek in Game API", "Search Game API"), "CodeIcon", "search-api",
            () => CreateGameApiBrowser(query).ShowDialog()));
        actions.Children.Add(HandbookButton(T("Wissen", "Clear"), "RotateIcon", "clear-search", BrowserQuery.Clear));
        handbookMatches.Children.Add(actions);
    }
}
