using System.Text.RegularExpressions;
using System.Windows;
using System.Windows.Automation;
using System.Windows.Controls;
using System.Windows.Input;
using System.Windows.Media;
using ApiLanguage = SlySdk.Native.GameApiCatalog.Language;

namespace SlySdk.Native;

public partial class MainWindow
{
    private void OpenGameApi(object sender, RoutedEventArgs e) => Try(() => CreateGameApiBrowser().ShowDialog());

    private string ApiContext(GameApiCatalog.Entry? entry) => entry?.Area switch
    {
        ApiLanguage.Lua when entry.RuntimeSample => T(
            "SafeHouse roept deze functie aan als het level klaar is. Geef tekst terug voor de HUD of nil voor stilte.",
            "SafeHouse calls this when the level is ready. Return text for the HUD or nil for no message."),
        ApiLanguage.Lua when entry.Name == "require" => T(
            "Maak de projectmodule eerst in scripts/lib. Het exporteren bundelt de module met Runtime.lua.",
            "Create the project module under scripts/lib first. Export bundles it with Runtime.lua."),
        ApiLanguage.Lua => T("Gebruik dit in Mod.on_world_ready(context).", "Use inside Mod.on_world_ready(context)."),
        ApiLanguage.Json => T(
            "Bewerk het projectbestand op het vermelde pad. Alleen de passende export gebruikt deze velden.",
            "Edit the project file at the path shown. These fields are specific to the corresponding export."),
        ApiLanguage.Cpp => T("Alleen in de enginebron. Bouw SafeHouse opnieuw na een wijziging.",
            "Engine source only. Rebuild SafeHouse after editing."),
        ApiLanguage.Dev => T("Ontwikkelverbinding met een geschikte testsessie. Houd deze opdracht buiten je modcode.",
            "Requires a compatible development session. Keep this command outside your mod code."),
        ApiLanguage.Cli => T("Voer de opdracht uit in een terminal met de SDK.", "Run this command in a terminal with the SDK."),
        ApiLanguage.Guest when entry.Callback => T(
            "Definieer de callback één keer buiten andere functies. De host bepaalt wanneer hij loopt.",
            "Define the callback once at file scope. The host decides when to call it."),
        ApiLanguage.Guest when entry.Name == "command.getResult" => T(
            "Bewaar het ticket van de eerdere opdracht. Controleer zowel de aanroep als de teruggelezen status.",
            "Keep the earlier request’s ticket. Check both the call and the returned status."),
        ApiLanguage.Guest when entry.Signature.Contains("Ticket&", StringComparison.Ordinal) => T(
            "Bewaar het ticket bij SLY_OK. Controleer het resultaat in een volgende update met command.getResult.",
            "Keep the ticket on SLY_OK. Check command.getResult on a later update to confirm the outcome."),
        ApiLanguage.Guest when (entry.Name is "sly_hud_set_message" or "hud::message") &&
            project?.Entries.ContainsKey("src/message.cpp") != true => T(
            "Gebruik de HUD-functie in je eigen C++-bestand. Voeg #include <sly/sdk.h> toe en vraag hud.write aan in manifest.json.",
            "Call the HUD function in your own C++ file. Add #include <sly/sdk.h> and request hud.write in manifest.json."),
        ApiLanguage.Guest when entry.Name is "sly_hud_set_message" or "hud::message" => T(
            "Het voorbeeldproject C++ · Hello world gebruikt <sly/sdk.h>. Vervang het bericht in src/message.cpp en test in het gekozen level.",
            "The C++ · Hello world starter uses <sly/sdk.h>. Replace the message in src/message.cpp and test in the selected level."),
        ApiLanguage.Guest when entry.Abi == "command.1" => T(
            "De host controleert de aangevraagde bewerking. Test met een goedgekeurde mod en controleer de retourcode.",
            "The host checks each operation. Test with an approved mod and check its return code."),
        ApiLanguage.Guest when entry.Abi.StartsWith("behavior.", StringComparison.Ordinal) => T(
            "Controleer eerst de rol en fase van het frame. Een update mag maar één antwoord indienen.",
            "Check the frame role and phase first. Submit only one reply per update."),
        ApiLanguage.Guest when entry.Alias != null => T("C++-naam", "C++ name") + "  ·  " + entry.Alias,
        _ => ""
    };

    private GameApiBrowser CreateGameApiBrowser(string? lookup = null)
    {
        var guest = IsGuestProject;
        var indexEntries = GameApiCatalog.Create(settings.Language == "en");
        var localEntries = ApiLibraries(project);
        var catalog = (project == null ? indexEntries.Concat(localEntries) : localEntries.Concat(indexEntries))
            .Where(entry => platformDeveloperMode || entry.Area != ApiLanguage.Cpp).ToArray();
        var modApi = guest ? GameApiCatalog.ForMod(project!, catalog, settings.Language == "en") : [];
        var dialog = new GameApiBrowser
        {
            Owner = this, ShowActivated = ShowActivated, Icon = Icon, FontFamily = FontFamily, FontSize = FontSize,
            Title = T("Game API en bibliotheken", "Game API and libraries") + (project == null ? "" : $" · {project.Name}")
        };

        var search = dialog.Search;
        var results = dialog.Results;
        var kinds = dialog.Languages;
        var groups = dialog.Groups;
        var insert = dialog.Insert;
        var open = dialog.OpenSource;
        var code = dialog.Example;
        var hits = new Dictionary<GameApiCatalog.Entry, ApiLocation[]>();
        var languages = Enum.GetValues<ApiLanguage>()
            .Where(language => (platformDeveloperMode || language != ApiLanguage.Cpp)
                && (language != ApiLanguage.Planned || catalog.Any(e => e.Area == language))).ToArray();
        var libraries = T("Bibliotheken", "Libraries");
        var all = T("Alle categorieën", "All categories");
        bool ThisMod() => guest && kinds.SelectedIndex == 0;
        ApiLanguage? Scope()
        {
            int index = kinds.SelectedIndex - (guest ? 2 : 1);
            return index < 0 ? null : languages[index];
        }

        Label(kinds, T("API-taal", "API language"));
        Label(groups, T("Categorie", "Category"));
        Label(results, T("Zoekresultaten", "Search results"));
        Label(dialog.Locations, T("Gebruik in project", "Project references"));
        Label(code, T("Voorbeeldcode", "Example code"));
        Label(search, T("Zoek op functie, parameter, bestand of recht · Ctrl+F", "Search functions, parameters, files or permissions · Ctrl+F"));
        Label(dialog.Reset, T("Zoekopdracht en filters wissen", "Reset search and filters"));
        dialog.Placeholder.Text = T("Zoek functies, parameters of rechten…", "Search functions, parameters or permissions…");
        dialog.CopyCaption.Text = T("Kopieer voorbeeld", "Copy example");
        dialog.Dismiss.Content = T("Sluiten", "Close");
        dialog.ExpandSearch.Content = T("Zoek in alle talen", "Search all languages");
        dialog.ManageCaption.Text = guest ? T("Rechten en mods…", "Permissions & mods…")
            : T("Lua importeren…", "Import Lua…");

        if (guest) kinds.Items.Add(T("Deze mod", "This mod"));
        kinds.Items.Add(T("Alle talen", "All languages"));
        foreach (var language in languages)
            kinds.Items.Add(language == ApiLanguage.Library ? libraries : GameApiCatalog.DisplayLanguage(language));
        kinds.SelectedIndex = 0;
        if (!guest && current == "scripts" && sourcePath is { } file)
        {
            if (SafeHouseLuaLibraries.IsSource(file)) kinds.SelectedItem = libraries;
            else if (IsLuaSource(file)) kinds.SelectedItem = "Lua";
            else if (file.EndsWith(".json", StringComparison.OrdinalIgnoreCase)) kinds.SelectedItem = "JSON";
            else if (platformDeveloperMode && IsCheckoutSource(file)) kinds.SelectedItem = "C++";
        }
        dialog.HeaderViewer.SyntaxHighlighting = cppHighlighting;
        dialog.Library.Click += (_, _) =>
        {
            search.Clear();
            if (Scope() == ApiLanguage.Library) kinds.SelectedIndex = 0;
            else kinds.SelectedItem = libraries;
            groups.SelectedIndex = 0;
            search.Focus();
        };
        dialog.Declaration.Click += (_, _) =>
        {
            if (results.SelectedItem is not GameApiCatalog.Entry { SdkHeader: { } file } entry) return;
            kinds.SelectedItem = libraries;
            groups.SelectedIndex = 0;
            search.Text = file;
            var header = results.Items.Cast<GameApiCatalog.Entry>().FirstOrDefault(row =>
                row.Source == "GuestSDK/include/sly/" + file);
            if (header != null)
            {
                results.SelectedItem = header;
                results.ScrollIntoView(header);
                var member = entry.Name.Split('.', ':').Last();
                var start = header.HeaderText?.IndexOf(member, StringComparison.Ordinal) ?? -1;
                if (start >= 0)
                {
                    dialog.HeaderViewer.Select(start, member.Length);
                    dialog.HeaderViewer.ScrollToLine(dialog.HeaderViewer.Document.GetLineByOffset(start).LineNumber);
                }
            }
        };
        dialog.Related.Click += (_, _) =>
        {
            if (results.SelectedItem is not GameApiCatalog.Entry entry) return;
            FindApi(entry.Name == "command.getResult" ? "level.enter" : "command.getResult");
        };
        dialog.Manage.Click += (_, _) =>
        {
            dialog.Close();
            if (guest) Run("guestDependencies");
            else Try(ImportLuaLibraries);
        };
        dialog.Copy.Click += (_, _) => Try(() => Clipboard.SetText(code.Text));
        insert.Click += (_, _) => InsertSelected();
        open.Click += (_, _) => OpenSelected();
        dialog.Reset.Click += (_, _) => { search.Clear(); kinds.SelectedIndex = 0; groups.SelectedIndex = 0; search.Focus(); };
        dialog.ExpandSearch.Click += (_, _) => { kinds.SelectedIndex = guest ? 1 : 0; groups.SelectedIndex = 0; search.Focus(); };
        dialog.Locations.SelectionChanged += (_, _) => open.IsEnabled = dialog.Locations.SelectedItem != null;
        results.SelectionChanged += (_, _) => ShowSelection();
        results.MouseDoubleClick += (_, e) =>
        {
            if (e.OriginalSource is DependencyObject node && ItemsControl.ContainerFromElement(results, node) is ListBoxItem
                && open.IsVisible && open.IsEnabled) OpenSelected();
        };
        search.TextChanged += (_, _) => Filter();
        groups.SelectionChanged += (_, _) => { if (groups.SelectedIndex >= 0) Filter(); };
        kinds.SelectionChanged += (_, _) => UpdateGroups();
        dialog.Loaded += (_, _) => { if (dialog.ShowActivated) search.Focus(); };
        dialog.PreviewKeyDown += (_, e) =>
        {
            if (e.Key == Key.F && Keyboard.Modifiers == ModifierKeys.Control)
            {
                search.Focus();
                search.SelectAll();
            }
            else if (e.Key is Key.Up or Key.Down && search.IsFocused && results.Items.Count > 0)
            {
                results.SelectedIndex = Math.Clamp(results.SelectedIndex + (e.Key == Key.Up ? -1 : 1), 0, results.Items.Count - 1);
                results.ScrollIntoView(results.SelectedItem);
            }
            else if (e.Key == Key.F12 && open.IsVisible && open.IsEnabled) OpenSelected();
            else if (e.Key == Key.Enter && Keyboard.Modifiers == ModifierKeys.Control && insert.IsVisible && insert.IsEnabled)
                InsertSelected();
            else return;
            e.Handled = true;
        };
        UpdateGroups();
        if (!string.IsNullOrWhiteSpace(lookup)) FindApi(lookup);
        return dialog;

        void FindApi(string term)
        {
            term = term.Trim();
            // Prefer a project's own typed example, then fall back to the full reference.
            bool exactInProject = guest && modApi.Any(e => string.Equals(e.Name, term, StringComparison.OrdinalIgnoreCase)
                || string.Equals(e.Alias, term, StringComparison.OrdinalIgnoreCase));
            kinds.SelectedIndex = guest && !exactInProject ? 1 : 0;
            groups.SelectedIndex = 0;
            search.Text = term;
            Filter();
        }

        static void Label(FrameworkElement element, string label)
        {
            AutomationProperties.SetName(element, label);
            element.ToolTip = label;
        }

        string Category(GameApiCatalog.Entry entry) => entry.Area switch
        {
            ApiLanguage.Library when entry.Source.StartsWith("GuestSDK/") => T("SDK-headers", "SDK headers"),
            ApiLanguage.Library => T("Projectbestanden", "Project files"),
            ApiLanguage.Guest when entry.Abi == "command.1" || entry.Source.EndsWith("/document.h", StringComparison.Ordinal)
                => entry.Name.Split('.', ':')[0] switch
                {
                    "level" or "terrain" => T("Levels en terrein", "Levels and terrain"),
                    "mesh" or "entity" => T("3D-objecten", "Scene objects"),
                    "render" or "light" or "water" or "vfx" => T("Belichting en omgeving", "Lighting and environment"),
                    "material" or "texture" or "assets" => T("Materialen en assets", "Materials and assets"),
                    "physics" or "navigation" or "player" or "world" => T("Fysica en navigatie", "Physics and navigation"),
                    "ai" or "damage" or "interaction" or "mission" => T("AI en missies", "AI and missions"),
                    "gadget" => "Gadgets",
                    "vehicle" => T("Voertuigen", "Vehicles"),
                    "animation" => T("Animatie", "Animation"),
                    "audio" or "timeline" or "dialogue" or "camera" => T("Geluid en scènes", "Sound and scenes"),
                    "input" or "language" or "ui" => T("Invoer en interface", "Input and UI"),
                    _ => T("Opdrachten en opslag", "Commands and storage")
                },
            ApiLanguage.Guest when entry.Name is "sly_mod_call" or "sly_mod_service" => T("Modservices", "Mod services"),
            ApiLanguage.Guest when entry.Permission is GuestLibrary.UiDrawPermission or GuestLibrary.UiInputPermission
                => T("HUD en menu’s", "HUD and menus"),
            ApiLanguage.Guest when entry.Name is "supportsObject" or "supportsDeck" => T("Testwereld · lucht en water", "Test World · air and water"),
            ApiLanguage.Guest when entry.Name == "supportsMotion" => T("Beweging en camera", "Motion and camera"),
            ApiLanguage.Guest when entry.Permission == GuestLibrary.PanelPermission => T("HUD-panelen", "HUD panels"),
            ApiLanguage.Guest when entry.Name.StartsWith("vehicle::", StringComparison.Ordinal) || entry.Name == "setApproach"
                => T("Voertuiggedrag", "Vehicle controls"),
            ApiLanguage.Guest when entry.Permission == GuestLibrary.MenuPermission => T("Voertuiggarage", "Vehicle garage"),
            ApiLanguage.Guest when entry.Callback => T("Levenscyclus", "Lifecycle"),
            ApiLanguage.Guest when entry.Name is "sly_mod_read_frame" or "sly_mod_submit_frame" or "behavior::readFrame" or "behavior::submitFrame" => T("Gedrag", "Behavior"),
            ApiLanguage.Guest when entry.Name is "sly_world_get_current" or "sly_player_get_entity" or "sly_entity_get_position"
                => T("Wereld en speler", "World and player"),
            ApiLanguage.Guest when entry.Name.StartsWith("sly_camera_", StringComparison.Ordinal) => "Camera",
            ApiLanguage.Guest when GameApiCatalog.IsPoseHelper(entry.Name) => T("Modelonderdelen", "Model parts"),
            ApiLanguage.Guest => "Runtime / HUD",
            ApiLanguage.Lua when entry.Source == SafeHouseLuaMods.ProjectSource => T("Lua · wereldhook", "Lua · world hook"),
            ApiLanguage.Lua => T("Lua · bibliotheken", "Lua · libraries"),
            ApiLanguage.Cli => T("Modpakketten", "Mod packages"),
            ApiLanguage.Dev when entry.Permission == "developer.debug" => "C++ debugger",
            ApiLanguage.Dev when entry.Permission == "developer.trusted" => "Shaders",
            ApiLanguage.Dev when entry.Permission is "developer.profile" or "dev.profile" => "Profiler",
            ApiLanguage.Dev => T("Inspectie", "Inspection"),
            ApiLanguage.Planned => entry.Name.Split('.')[0],
            ApiLanguage.Json => "JSON",
            _ => T("Enginebron", "Engine source")
        };

        IEnumerable<GameApiCatalog.Entry> ScopeEntries() => ThisMod() ? modApi :
            Scope() is { } language ? catalog.Where(entry => entry.Area == language)
                : catalog.Where(entry => entry.Area != ApiLanguage.Planned);

        void UpdateGroups()
        {
            dialog.LibraryCaption.Text = Scope() == ApiLanguage.Library ? "Game API" : libraries;
            Label(dialog.Library, dialog.LibraryCaption.Text);
            groups.ItemsSource = ScopeEntries().Select(Category).Distinct().Order().Prepend(all).ToArray();
            groups.SelectedIndex = 0;
            Filter();
        }

        void Filter()
        {
            dialog.Placeholder.Visibility = search.Text.Length == 0 ? Visibility.Visible : Visibility.Collapsed;
            var previous = results.SelectedItem as GameApiCatalog.Entry;
            var term = search.Text.Trim();
            var matches = ScopeEntries().Where(entry => (groups.SelectedIndex <= 0 || Category(entry) == groups.SelectedItem as string)
                && (entry.Matches(term) || Category(entry).Contains(term, StringComparison.OrdinalIgnoreCase)))
                .OrderBy(entry => term.Length == 0 ? 0
                    : entry.Name.Equals(term, StringComparison.OrdinalIgnoreCase) ? 0
                    : term.Equals(entry.Alias, StringComparison.OrdinalIgnoreCase) ? 1
                    : entry.Name.StartsWith(term, StringComparison.OrdinalIgnoreCase) ? 2 : 3).ToArray();
            dialog.Summary.Text = matches.Length == 1 ? T("1 resultaat", "1 result")
                : T($"{matches.Length} resultaten", $"{matches.Length} results");
            results.ItemsSource = matches;
            // Querying "object.h DeckResult" should open its declaration before re-exporting headers.
            var words = search.Text.Split((char[]?)null, StringSplitOptions.RemoveEmptyEntries);
            var exactHeader = matches.FirstOrDefault(x => x.Area == ApiLanguage.Library && x.HeaderText != null
                && words.Contains(x.Name, StringComparer.OrdinalIgnoreCase));
            results.SelectedItem = exactHeader ?? (term.Length == 0 && previous is not null && matches.Contains(previous)
                ? previous : matches.FirstOrDefault());
            if (results.SelectedItem != null) results.ScrollIntoView(results.SelectedItem);
            ShowSelection();
        }

        void ShowSelection()
        {
            var entry = results.SelectedItem as GameApiCatalog.Entry;
            bool invalidManifest = ThisMod() && modApi.Length == 0;
            bool library = entry?.Area == ApiLanguage.Library;
            bool sdkHeader = library && entry!.Source.StartsWith("GuestSDK/");
            dialog.HeaderSection.Visibility = entry?.HeaderText != null ? Visibility.Visible : Visibility.Collapsed;
            dialog.HeaderViewer.Text = entry?.HeaderText ?? "";
            if (entry?.HeaderText is { } header)
            {
                dialog.HeaderSection.Header = sdkHeader ? T("SDK-header bekijken", "View SDK header")
                    : T("Projectheader bekijken", "View project header");
                dialog.HeaderSection.IsExpanded = true;
                var term = search.Text.Trim();
                if (!header.Contains(term, StringComparison.OrdinalIgnoreCase))
                    term = term.Split((char[]?)null, StringSplitOptions.RemoveEmptyEntries)
                        .OrderByDescending(word => word.Length).FirstOrDefault(word => header.Contains(word, StringComparison.OrdinalIgnoreCase)) ?? "";
                int offset = term.Length > 0 ? header.IndexOf(term, StringComparison.OrdinalIgnoreCase) : -1;
                dialog.HeaderViewer.Select(Math.Max(0, offset), offset < 0 ? 0 : term.Length);
                dialog.HeaderViewer.ScrollToLine(dialog.HeaderViewer.Document.GetLineByOffset(Math.Max(0, offset)).LineNumber);
            }
            bool noLibrary = Scope() == ApiLanguage.Library && !catalog.Any(x => x.Area == ApiLanguage.Library);
            dialog.DetailView.ScrollToTop();
            dialog.Entry.Text = invalidManifest ? T("Controleer manifest.json", "Check manifest.json")
                : noLibrary ? T("Nog geen bibliotheken", "No project libraries yet")
                : entry?.Name ?? T("Geen resultaten", "No results");
            dialog.Origin.Text = entry?.Source ?? "";
            dialog.Signature.Text = library ? "" : entry?.Signature ?? "";
            dialog.Usage.Text = invalidManifest ? T("Controleer de ABI en de aangevraagde rechten.", "Check the ABI and requested permissions.")
                : noLibrary ? (guest ? T("Voeg een C++-header toe via Scripts → Nieuw.", "Add a C++ header from Scripts → New.")
                    : T("Importeer een Lua-module die een tabel teruggeeft.", "Import a Lua module that returns a table."))
                : entry?.Usage ?? T("Pas je zoekopdracht aan of wis de filters.", "Try another search or reset the filters.");
            dialog.Details.Text = entry?.Area == ApiLanguage.Lua ? ShortcutText(entry.Details) : entry?.Details ?? "";
            if (entry is { Permission.Length: > 0 } && dialog.Details.Text.StartsWith(entry.Permission + " · ", StringComparison.Ordinal))
                dialog.Details.Text = dialog.Details.Text[(entry.Permission.Length + 3)..];
            if (dialog.Usage.Text.Length > 320 && dialog.Usage.Text.IndexOf(". ", StringComparison.Ordinal) is > 0 and < 240)
            {
                int split = dialog.Usage.Text.IndexOf(". ", StringComparison.Ordinal) + 1;
                dialog.Details.Text = dialog.Usage.Text[(split + 1)..] + "\n\n" + dialog.Details.Text;
                dialog.Usage.Text = dialog.Usage.Text[..split];
            }
            dialog.NotesLabel.Text = string.IsNullOrWhiteSpace(dialog.Details.Text) ? ""
                : library ? T("Inhoud", "Contents") : T("Gebruik en grenzen", "Usage and limits");
            dialog.ExpandSearch.Visibility = entry == null && (ThisMod() || Scope() != null || groups.SelectedIndex > 0)
                ? Visibility.Visible : Visibility.Collapsed;
            bool requested = guest && entry?.Area == ApiLanguage.Guest && modApi.Any(e => e.Name == entry.Name ||
                (e.Alias == "sly::" + entry.Name && e.Permission == entry.Permission));
            dialog.Manage.Visibility = guest ? (invalidManifest || entry?.Area == ApiLanguage.Guest ? Visibility.Visible : Visibility.Collapsed)
                : (!sdkHeader && (library || noLibrary || entry?.Name == "require") ? Visibility.Visible : Visibility.Collapsed);
            dialog.Manage.IsEnabled = !guest || DependenciesMenu.IsEnabled;
            dialog.Availability.Text = entry?.Area switch
            {
                ApiLanguage.Guest when requested => T("Aangevraagd in manifest · goedkeuring vereist", "Declared in manifest · approval required"),
                ApiLanguage.Guest when guest => T("Niet in dit manifest of deze ABI", "Outside this manifest or ABI"),
                ApiLanguage.Guest => T("C++-mod · WASM-referentie", "C++ mod · WASM reference"),
                ApiLanguage.Planned => T("Gepland · nog niet beschikbaar", "Planned · unavailable"),
                ApiLanguage.Cli => T("Opdrachtregel · SlyForge.Cli.exe", "Command line · SlyForge.Cli.exe"),
                ApiLanguage.Dev => T("Ontwikkeltools", "Developer tools") + " · " + entry.Permission,
                ApiLanguage.Cpp => T("SafeHouse · enginebuild vereist", "SafeHouse · engine build required"),
                ApiLanguage.Library when sdkHeader => T("C++ · SDK-header · alleen-lezen", "C++ · SDK header · read only"),
                ApiLanguage.Library => guest ? "C++ · include/" : "Lua · scripts/lib/",
                ApiLanguage.Lua => entry.RuntimeSample ? T("Lua · wereldhook", "Lua · world hook") :
                    T("Lua · code voor je wereldhook", "Lua · code for your world hook"),
                ApiLanguage.Json => T("JSON · projectgegevens", "JSON · project data"),
                _ => ""
            };
            dialog.Availability.Foreground = (Brush)FindResource(entry?.Area == ApiLanguage.Planned ||
                guest && entry?.Area == ApiLanguage.Guest && !requested ? "Warning" : "AccentHover");
            dialog.Contract.Visibility = entry is null || library ? Visibility.Collapsed : Visibility.Visible;
            dialog.ContractLabel.Text = entry?.Area switch
            {
                ApiLanguage.Json => T("Structuur", "Structure"),
                ApiLanguage.Dev or ApiLanguage.Cli => T("Opdracht", "Command"),
                _ when entry?.Callback == true || entry?.RuntimeSample == true => T("Callback van het spel", "Game callback"),
                _ => T("Signatuur", "Signature")
            };
            if (entry?.Abi.Length > 0) dialog.ContractLabel.Text += $"  ·  ABI {entry.Abi}";
            dialog.Rights.Text = entry is { Permission.Length: > 0 }
                ? T("Vereist  ·  ", "Requires  ·  ") + entry.Permission : "";
            dialog.ContextHint.Text = ApiContext(entry);
            dialog.Declaration.Visibility = Visibility.Collapsed;
            if (entry?.SdkHeader is { } fileName && catalog.Any(e => e.Source == "GuestSDK/include/sly/" + fileName))
            {
                dialog.Declaration.Content = fileName;
                dialog.Declaration.Visibility = Visibility.Visible;
                dialog.Declaration.ToolTip = T("Open de meegeleverde SDK-header", "View the bundled SDK header");
            }
            dialog.Related.Visibility = entry?.Name == "command.getResult" || entry?.Signature.Contains("Ticket&", StringComparison.Ordinal) == true
                ? Visibility.Visible : Visibility.Collapsed;
            dialog.Related.Content = entry?.Name == "command.getResult" ? "level.enter" : "command.getResult";
            code.Text = entry?.Example.TrimEnd() ?? "";
            dialog.CodeLabel.Text = code.Text.Length == 0 ? "" : library ? T("Importeren", "Import")
                : entry?.RuntimeSample == true ? "scripts/Runtime.lua" : T("Voorbeeld", "Example");
            code.Visibility = dialog.Copy.Visibility = code.Text.Length > 0 ? Visibility.Visible : Visibility.Collapsed;
            code.SyntaxHighlighting = entry?.Area switch
            {
                ApiLanguage.Cpp or ApiLanguage.Guest => cppHighlighting,
                ApiLanguage.Library when guest || sdkHeader => cppHighlighting,
                ApiLanguage.Dev or ApiLanguage.Cli => null,
                ApiLanguage.Json => jsonHighlighting,
                _ => lua
            };
            dialog.Locations.ItemsSource = null;
            dialog.Locations.Visibility = Visibility.Collapsed;
            open.Visibility = insert.Visibility = Visibility.Collapsed;
            if (entry == null || sdkHeader) return;
            if (library)
            {
                var target = LibraryTarget(entry);
                open.Visibility = insert.Visibility = Visibility.Visible;
                open.IsEnabled = true;
                open.ToolTip = $"{entry.Source} · F12";
                dialog.OpenCaption.Text = T("Open bron", "Open source");
                dialog.InsertCaption.Text = guest ? T("Voeg include toe", "Add include") : T("Importeer module", "Require module");
                insert.IsEnabled = target != null;
                insert.ToolTip = target != null ? $"{target.Path} · Ctrl+Enter"
                    : guest ? T("Deze header is al opgenomen of het doel ontbreekt.", "Header already included or target missing.")
                    : T("Controleer Runtime.lua op een bestaande import, naamconflict of de grootte van de bundel.",
                        "Check Runtime.lua for an existing import, a name conflict or the bundle size.");
                dialog.CodeLabel.Text = target != null ? T($"Invoegen in {target.Path}", $"Insert in {target.Path}") : T("Importeren", "Import");
                return;
            }
            if (guest)
            {
                if (entry.Area != ApiLanguage.Guest) return;
                bool worldEvent = entry.Name == "sly_mod_event";
                bool canOffer = ThisMod() && (worldEvent || CanInsertGuestUpdate(entry));
                dialog.InsertCaption.Text = worldEvent ? T("Callback toevoegen", "Add callback") : T("In update invoegen", "Insert into update");
                insert.Visibility = canOffer ? Visibility.Visible : Visibility.Collapsed;
                insert.IsEnabled = canOffer && (worldEvent ? WorldEventTarget(entry) != null : EmptyGuestUpdate() != null);
                insert.ToolTip = worldEvent ? T("Eenmalig onderaan src/main.cpp · Ctrl+Enter", "Append once to src/main.cpp · Ctrl+Enter")
                    : T("Vereist een lege sly_mod_update in src/main.cpp · Ctrl+Enter", "Requires an empty sly_mod_update in src/main.cpp · Ctrl+Enter");
                if (!hits.TryGetValue(entry, out var references)) hits[entry] = references = FindModApiReferences(entry);
                open.Visibility = Visibility.Visible;
                dialog.OpenCaption.Text = entry.Callback ? T("Naar callback", "Go to callback") : T("Naar aanroep", "Go to call");
                dialog.Locations.ItemsSource = references;
                if (references.Length > 0)
                {
                    dialog.Locations.Visibility = Visibility.Visible;
                    dialog.Locations.SelectedIndex = 0;
                }
                open.IsEnabled = references.Length != 0;
                open.ToolTip = open.IsEnabled ? T("Open de gekozen regel · F12", "Open the selected line · F12")
                    : T("Geen gebruik gevonden in de projectbron.", "No use found in the project source.");
                if (requested && !ThisMod()) dialog.Details.Text = T("Kies Deze mod voor de voorbeelden uit je manifest.",
                    "Choose This mod for examples matched to your manifest.") + "\n" + dialog.Details.Text;
                return;
            }
            dialog.InsertCaption.Text = T("Voeg toe aan Runtime.lua", "Add to Runtime.lua");
            insert.Visibility = entry.RuntimeSample ? Visibility.Visible : Visibility.Collapsed;
            insert.IsEnabled = CanInsertGameApiRuntimeSample();
            insert.ToolTip = insert.IsEnabled
                ? T("Maak een wereldhook met deze voorbeeldcode · Ctrl+Enter", "Create a world hook from this example · Ctrl+Enter")
                : T("Open een project met een lege of standaard Runtime.lua.", "Open a project with an empty or default Runtime.lua.");
            dialog.OpenCaption.Text = T("Open C++-bron", "Open C++ source");
            open.Visibility = entry.Anchor is not null ? Visibility.Visible : Visibility.Collapsed;
            open.IsEnabled = entry.Anchor is not null && ResolveCheckoutSource(NativeCheckoutPrefix + entry.Source) is not null;
            open.ToolTip = open.IsEnabled
                ? T("Open de definitie in de gekoppelde SafeHouse-checkout · F12", "Open the definition in the connected SafeHouse checkout · F12")
                : T("Koppel een SafeHouse-bronmap via Platform Developer.", "Connect a SafeHouse source checkout under Platform Developer.");
        }

        void InsertSelected()
        {
            if (!insert.IsEnabled || results.SelectedItem is not GameApiCatalog.Entry entry) return;
            dialog.Close();
            if (entry.Area == ApiLanguage.Library) Try(() => InsertLibrary(entry));
            else if (guest && ThisMod()) Try(() => InsertModApiSample(entry));
            else if (!guest && entry.RuntimeSample && CanInsertGameApiRuntimeSample()) Try(() => InsertGameApiRuntimeSample(entry));
        }

        void OpenSelected()
        {
            if (results.SelectedItem is not GameApiCatalog.Entry entry) return;
            if (entry.Area == ApiLanguage.Library)
            {
                var offset = dialog.HeaderViewer.SelectionLength > 0 ? dialog.HeaderViewer.SelectionStart : -1;
                dialog.Close();
                Try(() =>
                {
                    OpenText(entry.Source);
                    if (offset >= 0 && sourcePath == entry.Source && CodeEditor.Text == entry.HeaderText)
                        JumpToGuestPosition(offset);
                });
                return;
            }
            if (guest)
            {
                if (dialog.Locations.SelectedItem is not ApiLocation target) return;
                dialog.Close();
                Try(() =>
                {
                    OpenText(target.File);
                    if (sourcePath == target.File) JumpToGuestPosition(target.Offset);
                });
                return;
            }
            if (entry.Anchor is not { } marker) return;
            var path = NativeCheckoutPrefix + entry.Source;
            if (ResolveCheckoutSource(path) is null) return;
            dialog.Close();
            Try(() =>
            {
                OpenText(path);
                var match = CodeEditor.Text.IndexOf(marker, StringComparison.Ordinal);
                if (match >= 0) EditorJump(CodeEditor.Document.GetLineByOffset(match).LineNumber);
            });
        }
    }

    private sealed record ApiLocation(string File, int Offset, int Line)
    {
        public override string ToString() => $"{File}  ·  {Line}";
    }

    // Keep source offsets stable. Ignore API names inside comments and quoted literals.
    private static readonly Regex GuestTrivia = new(
        """//[^\r\n]*|/\*[\s\S]*?(?:\*/|\z)|R"(?<end>[^()\s]{0,16})\([\s\S]*?\)\k<end>"|"(?:\\.|[^"\\\r\n])*"|'(?:\\.|[^'\\\r\n])*'""",
        RegexOptions.CultureInvariant, TimeSpan.FromMilliseconds(250));

    private static string ModApiCode(string text) => GuestTrivia.Replace(text, match => new string(' ', match.Length));

    private ApiLocation[] FindModApiReferences(GameApiCatalog.Entry entry)
    {
        if (!IsGuestProject || project == null) return [];
        var hits = new List<ApiLocation>();
        var clear = new List<ApiLocation>();
        string symbol = Regex.Escape(entry.Name);
        if (entry.Alias != null) symbol += "|" + Regex.Escape(entry.Alias);
        if (entry.Name == "sly_hud_set_message") symbol += "|sly::hud::clear";
        string? receiverType = entry.Name switch
        {
            _ when entry.Name.StartsWith("ui::Canvas::", StringComparison.Ordinal) => "ui::Canvas",
            _ when entry.Name.StartsWith("PartLayout::", StringComparison.Ordinal) => "PartLayout",
            _ when entry.Name.StartsWith("PoseResult::", StringComparison.Ordinal) => "PoseResult",
            _ => null
        };
        if (receiverType != null)
            symbol += @"|(?<receiver>\w+)\s*\.\s*" + Regex.Escape(entry.Name[(receiverType.Length + 2)..]);
        var pattern = new Regex(@"\b(?:" + symbol + @")\s*\(" + (entry.Callback ? @"[^;{}()]*\)\s*(?:noexcept\s*)?\{" : ""),
            RegexOptions.CultureInvariant | RegexOptions.NonBacktracking);
        foreach (var file in project.Entries.Keys.Where(GuestWorkspace.Source)
            .OrderBy(x => x == "src/main.cpp" ? 0 : x.StartsWith("src/") ? 1 : 2).ThenBy(x => x, StringComparer.Ordinal))
        {
            var text = project.ReadText(file);
            try
            {
                string code = ModApiCode(text);
                var receivers = receiverType != null
                    ? Regex.Matches(code, @"\b" + Regex.Escape(receiverType) + @"(?:\s*&\s*|\s+)(\w+)", RegexOptions.NonBacktracking)
                        .Select(m => m.Groups[1].Value).ToHashSet(StringComparer.Ordinal)
                    : null;
                foreach (Match match in pattern.Matches(code))
                {
                    if (receivers != null && match.Groups["receiver"].Success && !receivers.Contains(match.Groups["receiver"].Value))
                        continue;
                    if (entry.Provider != null && !text.AsSpan(match.Index + match.Length).TrimStart()
                        .StartsWith($"\"{entry.Provider}\"", StringComparison.Ordinal)) continue;
                    var list = match.Value.StartsWith("sly::hud::clear", StringComparison.Ordinal) ? clear : hits;
                    list.Add(new ApiLocation(file, match.Index, text.AsSpan(0, match.Index).Count('\n') + 1));
                    if (hits.Count + clear.Count >= 256) return [.. hits, .. clear];
                }
            }
            catch (RegexMatchTimeoutException) { continue; }
        }
        return [.. hits, .. clear];
    }

    private (string Source, int Offset)? EmptyGuestUpdate()
    {
        const string path = "src/main.cpp";
        if (!IsGuestProject || project == null || !project.Entries.ContainsKey(path)) return null;
        var text = project.ReadText(path);
        string code;
        try { code = ModApiCode(text); }
        catch (RegexMatchTimeoutException) { return null; }
        if (!Regex.IsMatch(code, @"(?m)^[ \t]*#[ \t]*include[ \t]*<sly/sdk\.h>")
            || Regex.IsMatch(code, @"(?m)^[ \t]*#[ \t]*(?!include\b)\w")) return null;
        var matches = Regex.Matches(code,
            @"(?m)^[ \t]*void\s+sly_mod_update\s*\(\s*float(?:\s+\w+)?\s*\)\s*\{(?<body>\s*)\}");
        if (matches.Count != 1 || Regex.Matches(code, @"\bsly_mod_update\s*\(").Count != 1) return null;
        // Only a standalone top-level definition in an ordinary translation unit.
        var preceding = code.AsSpan(0, matches[0].Index);
        if (preceding.Count('{') != preceding.Count('}')) return null;
        var body = matches[0].Groups["body"];
        // The source itself must be blank. Even a comment is a user's edit.
        if (!text.AsSpan(body.Index, body.Length).IsWhiteSpace()) return null;
        return (text, body.Index);
    }

    private (string Source, int Offset)? WorldEventTarget(GameApiCatalog.Entry entry)
    {
        const string path = "src/main.cpp";
        if (!IsGuestProject || project == null || !project.Entries.ContainsKey(path) || FindModApiReferences(entry).Length > 0)
            return null;
        var source = project.ReadText(path);
        string code;
        try { code = ModApiCode(source); }
        catch (RegexMatchTimeoutException) { return null; }
        if (!Regex.IsMatch(code, @"(?m)^[ \t]*#[ \t]*include[ \t]*<sly/sdk\.h>")
            || code.AsSpan().Count('{') != code.AsSpan().Count('}')
            || source.TrimEnd().EndsWith('\\')) return null;
        int depth = 0;
        foreach (Match directive in Regex.Matches(code, @"(?m)^[ \t]*#[ \t]*(\w+)"))
        {
            switch (directive.Groups[1].Value)
            {
                case "if": case "ifdef": case "ifndef": ++depth; break;
                case "endif": if (--depth < 0) return null; break;
                case "else": case "elif": if (depth == 0) return null; break;
            }
        }
        return depth == 0 ? (source, source.Length) : null;
    }

    private static bool CanInsertGuestUpdate(GameApiCatalog.Entry? entry) =>
        entry is { Abi: "0.1", Name: "sly_hud_set_message" or "sly_mod_call" or "sly_player_get_entity" or "sly_camera_get_state" or "sly_camera_set_fov" }
            or { Abi: "0.1", Name: "sly_entity_get_position", Example: GameApiCatalog.PositionExample }
            or { Abi: "0.1", Name: "ui::submit" or "ui::input" };

    private void InsertModApiSample(GameApiCatalog.Entry entry)
    {
        bool worldEvent = entry.Name == "sly_mod_event";
        if ((!worldEvent && !CanInsertGuestUpdate(entry))
            || (worldEvent ? WorldEventTarget(entry) : EmptyGuestUpdate()) is not { } target || project == null
            || !GameApiCatalog.ForMod(project, GameApiCatalog.Create(settings.Language == "en").ToArray(), settings.Language == "en").Contains(entry))
            return;
        const string path = "src/main.cpp";
        OpenText(path);
        if (sourcePath != path || CodeEditor.IsReadOnly || CodeEditor.Text != target.Source) return;
        string newline = target.Source.Contains("\r\n") ? "\r\n" : "\n";
        string indent = worldEvent ? "" : "    ";
        string snippet = newline + indent + entry.Example.ReplaceLineEndings(newline + indent) + newline;
        int offset = target.Offset;
        using (CodeEditor.Document.RunUpdate())
        {
            if ((entry.Permission is GuestLibrary.UiDrawPermission or GuestLibrary.UiInputPermission) &&
                !Regex.IsMatch(ModApiCode(target.Source), @"(?m)^[ \t]*#[ \t]*include[ \t]*<sly/ui\.h>"))
            {
                string include = "#include <sly/ui.h>" + newline;
                CodeEditor.Document.Insert(0, include);
                offset += include.Length;
            }
            CodeEditor.Document.Insert(offset, snippet);
        }
        JumpToGuestPosition(offset + newline.Length + indent.Length);
    }

    private void JumpToGuestPosition(int offset)
    {
        CodeEditor.CaretOffset = offset;
        CodeEditor.ScrollToLine(CodeEditor.TextArea.Caret.Line);
        if (ShowActivated) CodeEditor.Focus();
    }

    private bool CanInsertGameApiRuntimeSample() => project is { } archive
        && (!archive.Entries.ContainsKey(SafeHouseLuaMods.ProjectSource)
            || archive.ReadText(SafeHouseLuaMods.ProjectSource) is { } source
                && (string.IsNullOrWhiteSpace(source) || source == SafeHouseLuaMods.HelloWorldSource));

    private void InsertGameApiRuntimeSample(GameApiCatalog.Entry entry)
    {
        if (project is not { } archive || !CanInsertGameApiRuntimeSample()) return;
        const string destination = SafeHouseLuaMods.ProjectSource;
        SafeHouseLuaMods.ValidateSource(entry.Example, destination);
        if (!archive.Entries.ContainsKey(destination))
        {
            archive.SetText(destination, "");
            UpdateTree();
        }
        OpenText(destination);
        CodeEditor.Document.Replace(0, CodeEditor.Document.TextLength, entry.Example);
        UpdateExportControl();
        RefreshProjectOverview();
        EditorJump(1);
        Log(T("Wereldhook toegevoegd aan Runtime.lua. Kies v_canal voor de playtest.",
            "World hook added to Runtime.lua. Choose v_canal for the playtest."));
    }
}
