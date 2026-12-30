using System.Globalization;
using System.Windows;
using System.Windows.Automation;
using System.Windows.Controls;
using System.Windows.Controls.Primitives;
using System.Windows.Input;
using System.Windows.Media;

namespace SlySdk.Native;

public partial class MainWindow
{
    private enum ModKindGroup { Standard, Starter, Custom }

    private sealed record ModKind(string Id, string Label, string Description, string Workspace, ModKindGroup Group);
    private sealed record TemplateCategory(string Label, string[]? Ids);
    private sealed record ModCreationDialog(Window Dialog, TextBox Name, TextBox Author, TextBox Search, ListBox Categories,
        ListBox Templates, CheckBox HelloWorld, Button CreateButton, ProjectSetup Setup);
    private const string PiratesSeaWorld = "p_at_sea";
    private const int StockGalleonOid = 44989;
    private const int CaveLightOid = 33726;

    // These templates start from the linked edition's original data or rig.
    private static bool UsesOriginalEdition(string kind) => kind is "world" or "ship" or "lighting"
        or "water" or "replace-model" or "missions" or "stock-gadget" or "textures" or "player-model";

    private ModKind[] ModKinds() =>
    [
        new("custom", T("Leeg modproject", "Blank mod project"),
            T("Begin met een lege scène. Voeg eigen assets of bronbestanden toe wanneer je ze nodig hebt.",
                "Start with an empty scene. Add your assets or source files as you need them."), "overview", ModKindGroup.Custom),
        new("world", T("Wereldmod", "World mod"),
            T("Bewerk objecten, meshes en Splice in bestaande levels. Voor C++ bewaar je 3D-objecten en kies je Project → Nieuwe C++-mod uit levelwijzigingen.",
                "Edit objects, meshes and Splice in existing levels. For C++, save your 3D object edits and choose Project → New C++ mod from level edits."), "worlds", ModKindGroup.Standard),
        new("material-preview", T("Rendering · materialen en UV", "Rendering · materials and UVs"),
            T("Bewerk een betegelde havenpaal. Kies een materiaal, wijzig de kleur of klik met rechts op de UV-weergave. Bekijk het model met en zonder belichting.",
                "Edit a tiled harbor bollard. Pick a material, change its color or right-click the UV preview. Compare lit and unlit views."),
            "assets", ModKindGroup.Starter),
        new("textures", T("Texturepack", "Texture pack"),
            T("Kies textures uit de gekoppelde Sly 3-installatie en bouw je eigen vervangingen.",
                "Choose textures from the linked Sly 3 installation and build your replacements."), "textures", ModKindGroup.Standard),
        new("ship", T("Schip · originele besturing", "Ship · stock controls"),
            ShortcutTip("Bewerk een bestaand schip in de Piratenzee. F5 opent het originele zeelevel met de spelbesturing en kanonnen.",
                "Edit a stock ship in Pirates at Sea. F5 opens the original sea level with the game’s controls and cannons."),
            "worlds", ModKindGroup.Standard),
        new("lighting", T("Licht aanpassen", "Change lighting"),
            T("Open het Outback-grotlicht en pas kleur, intensiteit of bereik aan in de 3D-wereldeditor.",
                "Open the Outback cave light and edit its colour, intensity, or range in the 3D world editor."),
            "worlds", ModKindGroup.Standard),
        new("water", T("Waterstroming aanpassen", "Change water current"),
            T("Open het wateroppervlak in de Outback en stel de stromingsrichting en snelheid in met de Water-tool.",
                "Open the Outback water surface and set its current direction and speed with the Water tool."),
            "worlds", ModKindGroup.Standard),
        new("replace-model", T("Spelmodel vervangen", "Replace a game model"),
            T("Selecteer de bestaande deur in Venetië en koppel een statische GLB in de wereldinspector. De originele botsing en het originele materiaal blijven in gebruik.",
                "Select the original Venice door and assign a static GLB in the world inspector. The object keeps its original collision and material."),
            "worlds", ModKindGroup.Standard),
        new("hud", T("HUD-bericht", "HUD message"),
            T("Kies een level en typ je bericht. De SDK schrijft de Lua-code voor het bericht dat verschijnt wanneer het level laadt.",
                "Choose a level and type your message. The SDK writes the Lua code to display it when the level loads."),
            "scripts", ModKindGroup.Starter),
        new("lua", T("Lua-gamehook", "Lua game hook"),
            ShortcutTip("Bewerk Runtime.lua om te reageren op een spelgebeurtenis. Test je code met F5.",
                "Edit Runtime.lua to respond to a game event. Use F5 to test your code."),
            "scripts", ModKindGroup.Starter),
        new("characters", T("Personage en animatie", "Character and animation"),
            T("Bewerk een GLB-rig, materialen en animatiesleutels in de SDK. Test het originele Sly-personage apart met de spelbesturing wanneer die optie beschikbaar is.",
                "Edit a GLB rig, materials and animation keys in the SDK. When available, test the stock Sly character separately with the game’s controls."),
            "characters", ModKindGroup.Starter),
        new("missions", T("Missie en Splice", "Mission and Splice"),
            T("Open de originele wereldgroepen. Selecteer een Splice-script om bestaande spelcode aan te passen.",
                "Open the original world groups. Choose a Splice script to edit existing game logic."), "worlds", ModKindGroup.Starter),
        new("rc-vehicle", T("Eigen bestuurbaar voertuig", "Custom drivable vehicle"),
            T("Bewerk de Canal Coupe, koppelpunten en deurbeweging. Plaats de auto op ware grootte via het voertuigmenu in de Testwereld.",
                "Edit the Canal Coupe, its mounts and door motion. Use the vehicle menu in Test World to place the full-size car."),
            "scene", ModKindGroup.Custom),
        new("model-project", T("Eigen object · GLB", "Custom object · GLB"),
            T("Importeer je eigen GLB in de projectscène. Bewerk plaatsing, materiaal of UV’s en bewaar het model in je .slyn-project.",
                "Import your own GLB into the project scene. Edit placement, materials, or UVs and save the model to your .slyn project."),
            "assets", ModKindGroup.Custom),
        new("stock-gadget", T("Origineel gadget aanpassen", "Tune an original gadget"),
            T("Kies een origineel gadget. Pas krachtverbruik en winkelprijs aan en bewaar de waarden in een speelbare mod.",
                "Choose a stock gadget. Change its power use and shop price, then save an in-game mod."), "overview", ModKindGroup.Standard),
        new("gadgets", T("Eigen gadget · Jetpack", "Custom gadget · Jetpack"),
            T("Maak een jetpack en stel brandstof, hitte, stijgsnelheid en optionele geluiden in. Wijs in de game zelf een knop toe.",
                "Create a jetpack and tune fuel, heat, lift and optional sounds. Assign its button in the game."), "overview", ModKindGroup.Custom),
        new("player-model", T("Speelbaar model · Sly", "Playable model · Sly"),
            T("Importeer een eigen GLB met Sly’s botnamen. Test het model met Sly’s originele bewegingen en besturing.",
                "Import your own skinned GLB with Sly’s joint names. Test it using Sly’s original movement and controls."),
            "overview", ModKindGroup.Custom)
    ];

    private ComboBox ModKindPicker(string? current = null)
    {
        var choices = ModKinds().ToList();
        if (!string.IsNullOrWhiteSpace(current) && choices.All(kind => kind.Id != current))
            choices.Add(new ModKind(current, current, "", "overview", ModKindGroup.Custom));
        var picker = new ComboBox
        {
            ItemsSource = choices, DisplayMemberPath = nameof(ModKind.Label),
            SelectedItem = choices.FirstOrDefault(kind => kind.Id == current) ?? choices[0],
            Margin = new Thickness(0, 3, 0, 6)
        };
        AutomationProperties.SetName(picker, T("Modtype", "Mod type"));
        return picker;
    }

    private void NewProject(bool designHud = false)
    {
        if (designHud) AdvancedProject(designHud: true);
        else OpenQuickStart();
    }

    private void AdvancedProject(bool designHud = false)
    {
        var creation = BuildNewProjectDialog();
        if (designHud)
        {
            creation.Categories.SelectedIndex = 1;
            creation.Templates.SelectedItem = creation.Templates.Items.Cast<ModKind>().Single(kind => kind.Id == "hud-designer");
            creation.Name.Text = T("Mijn HUD", "My HUD");
        }
        if (creation.Dialog.ShowDialog() != true || creation.Templates.SelectedItem is not ModKind kind) return;
        if (kind.Id is "wasm" or "wasm-c" or "ui-workshop" or "hud-designer" or "glsl")
        {
            var location = new Microsoft.Win32.OpenFolderDialog { Title = T("Kies de bovenliggende projectmap", "Choose the parent folder") };
            if (location.ShowDialog(this) != true) return;
            var name = creation.Name.Text.Trim();
            var folder = SafeName(name);
            if (folder.Trim(' ','.').Length == 0 || System.IO.Path.GetFileName(folder) != folder)
                throw new InvalidOperationException(T("Ongeldige mapnaam", "Invalid folder name"));
            var file = System.IO.Path.Combine(location.FolderName, folder, folder + ".slyn");
            if (ConfirmClose() && LeavePlatformMode() && SelectGame())
            {
                var author = creation.Author.Text.Trim();
                Open(kind.Id switch
                {
                    "wasm-c" => GuestWorkspace.CreateC(file, author),
                    "glsl" => GuestWorkspace.CreateRecovered(GuestShaders.Starter(name, author), file),
                    "hud-designer" => CreateHudProject(file, author),
                    "ui-workshop" => GuestWorkspace.Create(file, author: author, uiWorkshop: true),
                    _ => CreateGuestStarter(file, author)
                });
                if (kind.Id == "hud-designer") OpenHudDesigner();
                if (kind.Id == "glsl" && project?.Entries.ContainsKey(GuestShaders.Fragment) == true)
                    OpenText(GuestShaders.Fragment);
            }
            return;
        }
        if (!ConfirmClose() || !SelectGame()) return;
        CreateModProject(creation.Name.Text.Trim(), creation.Author.Text.Trim(), kind, includeHelloWorld: creation.HelloWorld.IsChecked == true);
        Save(false);
        if (kind.Id == "stock-gadget") OpenStockGadgets();
        if (kind.Id == "player-model") OpenPlayerModel();

        bool SelectGame()
        {
            var game = creation.Setup.SelectedGame;
            if (game == null || game == activeInstallation) return true;
            UseInstallation(game);
            return activeInstallation == game;
        }
    }

    private ModCreationDialog BuildNewProjectDialog()
    {
        var panel = new DockPanel { Margin = new Thickness(18) };
        var width = Math.Min(924, Math.Max(350, SystemParameters.WorkArea.Width - 24));
        var height = Math.Min(578, Math.Max(315, SystemParameters.WorkArea.Height - 24));
        var dialog = new Window
        {
            Owner = this, Icon = Icon, Title = T("Nieuw modproject", "New mod project"), Width = width, Height = height,
            MinWidth = Math.Min(462, width), MinHeight = Math.Min(347, height),
            Content = panel, ResizeMode = ResizeMode.CanResizeWithGrip,
            WindowStartupLocation = WindowStartupLocation.CenterOwner, Background = (Brush)FindResource("Panel"),
            Foreground = Foreground, FontFamily = FontFamily, FontSize = FontSize
        };
        var footer = new StackPanel { Margin = new Thickness(0, 9, 0, 0) };
        DockPanel.SetDock(footer, Dock.Bottom);
        panel.Children.Add(footer);

        var layout = new Grid();
        panel.Children.Add(layout);
        layout.ColumnDefinitions.Add(new ColumnDefinition());
        layout.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(1, GridUnitType.Star) });
        layout.ColumnDefinitions.Add(new ColumnDefinition());
        layout.RowDefinitions.Add(new RowDefinition { Height = new GridLength(1, GridUnitType.Star) });
        layout.RowDefinitions.Add(new RowDefinition { Height = GridLength.Auto });

        ModKind[] kinds = [
            new("wasm", "C++ · WebAssembly", ShortcutTip(
                "Maak een speelbare Hello world-mod. Kies een bovenliggende map. De SDK maakt een projectmap met src/main.cpp, een header, een tweede bronbestand en manifest.json. Bouw met Ctrl+Shift+B of test met F5.",
                "Create a playable Hello world mod. Choose a parent folder. The SDK creates a project folder with src/main.cpp, a header, a second source file and manifest.json. Build with Ctrl+Shift+B or test with F5."),
                "scripts",ModKindGroup.Starter),
            new("wasm-c", "C · WebAssembly", ShortcutTip(
                "Bewerk src/main.c met de publieke C-API. Bouw met Ctrl+Shift+B of test met F5.",
                "Edit src/main.c with the public C API. Build with Ctrl+Shift+B or test with F5."),
                "scripts", ModKindGroup.Starter),
            new("hud-designer", T("HUD-ontwerper · C++", "HUD Designer · C++"), ShortcutTip(
                "Sleep tekst, meters en knoppen naar je menu. Klik met rechts op een knop om de gebeurtenis in C++ te bewerken. Test je mod met F5.",
                "Drag text, meters and buttons onto your menu. Right-click a button to edit its C++ event handler. Test the mod with F5."),
                "scripts", ModKindGroup.Starter),
            new("ui-workshop", T("Interactief menu · C++", "Interactive menu · C++"), ShortcutTip(
                "Maak je eigen Pulse Workshop met een bewegende meter, kleuren en menubesturing. Open src/main.cpp om het uiterlijk te wijzigen. Test met F5 en houd L3 ingedrukt terwijl je op L1 tikt.",
                "Build your own Pulse Workshop with an animated meter, colors and menu controls. Edit src/main.cpp to change the design. Press F5, then hold L3 and tap L1 during gameplay."),
                "scripts", ModKindGroup.Starter),
            new("glsl", "Shader Studio · GLSL", ShortcutTip(
                "Schrijf je eigen schermfilter in post.frag. Controleer de code, test met F5 en exporteer voor PAL en USA. In SafeHouse gebruikt dit project de plek van Shader Engine.",
                "Write a screen effect in post.frag. Check the code, test with F5 and export for PAL and USA. This project uses the Shader Engine slot in SafeHouse."),
                "scripts", ModKindGroup.Starter),
            .. ModKinds().OrderBy(k => k.Group)];
        var labelTemplate = (DataTemplate)FindResource("ModTemplateLabel");
        var categories = new ListBox
        {
            ItemTemplate = labelTemplate, Margin = new Thickness(3),
            ItemsSource = new[]
            {
                new TemplateCategory(T("Alle sjablonen", "All templates"), null),
                new TemplateCategory(T("Code en HUD","Code and HUD"), ["wasm","wasm-c","hud-designer","ui-workshop","glsl","lua","hud"]),
                new TemplateCategory(T("Levels en missies","Levels and missions"), ["world","missions","lighting","water","glsl","replace-model"]),
                new TemplateCategory(T("Modellen en UV","Models and UV"), ["model-project","material-preview","characters","player-model","textures","replace-model"]),
                new TemplateCategory(T("Voertuigen","Vehicles"), ["ship","rc-vehicle"]),
                new TemplateCategory(T("Gadgets","Gadgets"), ["stock-gadget","gadgets"]),
                new TemplateCategory(T("Leeg project","Blank project"), ["custom"])
            },
            SelectedIndex = 0
        };
        TextSearch.SetTextPath(categories, nameof(TemplateCategory.Label));
        var categoryTitle = T("Categorieën", "Categories");
        AutomationProperties.SetName(categories, categoryTitle);
        var categoryPane = Pane(categoryTitle, categories);
        categoryPane.Margin = new Thickness(0, 0, 7, 0);
        Grid.SetRowSpan(categoryPane, 2);
        layout.Children.Add(categoryPane);

        var options = new DockPanel();
        var searchCaption = T("Zoek sjablonen…", "Search templates…");
        var search = new TextBox { Padding = new Thickness(7, 4, 7, 4) };
        AutomationProperties.SetName(search, searchCaption);
        var searchBox = new Grid { Margin = new Thickness(5, 5, 5, 4) };
        searchBox.Children.Add(search);
        var placeholder = new TextBlock
        {
            Text = searchCaption, Foreground = (Brush)FindResource("Muted"), VerticalAlignment = VerticalAlignment.Center,
            Margin = new Thickness(8, 0, 5, 0), IsHitTestVisible = false
        };
        searchBox.Children.Add(placeholder);
        DockPanel.SetDock(searchBox, Dock.Top);
        options.Children.Add(searchBox);
        var templates = new ListBox { ItemTemplate = labelTemplate, Margin = new Thickness(3, 0, 3, 3) };
        TextSearch.SetTextPath(templates, nameof(ModKind.Label));
        var templateTitle = T("Sjablonen", "Templates");
        AutomationProperties.SetName(templates, templateTitle);
        var noMatches = new TextBlock
        {
            Text = T("Geen sjablonen gevonden.", "No matching templates."), Foreground = (Brush)FindResource("Muted"),
            Margin = new Thickness(9, 7, 9, 0), TextWrapping = TextWrapping.Wrap, IsHitTestVisible = false
        };
        var listSurface = new Grid();
        listSurface.Children.Add(templates);
        listSurface.Children.Add(noMatches);
        options.Children.Add(listSurface);
        var templatePane = Pane(templateTitle, options);
        Grid.SetColumn(templatePane, 1);
        layout.Children.Add(templatePane);

        var information = new StackPanel { Margin = new Thickness(10, 7, 10, 10) };
        var outputLabel = new TextBlock { Foreground = (Brush)FindResource("Muted"), TextWrapping = TextWrapping.Wrap };
        var selectionTitle = new TextBlock
        {
            FontSize = FontSize + 2, FontWeight = FontWeights.SemiBold, TextWrapping = TextWrapping.Wrap,
            Margin = new Thickness(0, 5, 0, 6)
        };
        var summary = new TextBlock
        {
            TextWrapping = TextWrapping.Wrap, Foreground = (Brush)FindResource("Muted"),
            LineHeight = FontSize * 1.4
        };
        information.Children.Add(outputLabel);
        information.Children.Add(selectionTitle);
        var setup = new ProjectSetup(this, dialog);
        information.Children.Add(setup);
        information.Children.Add(summary);
        var detailScroll = new ScrollViewer { Content = information, VerticalScrollBarVisibility = ScrollBarVisibility.Auto,
            HorizontalScrollBarVisibility = ScrollBarVisibility.Disabled };
        var detailTitle = T("Details", "Details");
        var details = Pane(detailTitle, detailScroll);
        AutomationProperties.SetName(details, detailTitle);
        var detailHeading = ((DockPanel)details.Child).Children[0];
        layout.Children.Add(details);

        var fields = new UniformGrid { Columns = 2, Margin = new Thickness(-3, 0, -3, 4) };
        footer.Children.Add(fields);
        var name = Field(T("Naam", "Name"), T("Mijn mod", "My mod"));
        var author = Field(T("Auteur", "Author"), Environment.UserName);
        var helloWorldLabel = T("Start met ‘Hello world’ in de game", "Start with ‘Hello world’ in the game");
        var helloWorld = new CheckBox
        {
            Content = new TextBlock { Text = helloWorldLabel, TextWrapping = TextWrapping.Wrap },
            IsChecked = true, Margin = new Thickness(0, 0, 8, 0), VerticalAlignment = VerticalAlignment.Center,
            ToolTip = T("Voeg een bewerkbare Runtime.lua toe die bij het laden van een level ‘Hello world’ toont.",
                "Add an editable Runtime.lua that displays ‘Hello world’ when a level loads.")
        };
        AutomationProperties.SetName(helloWorld, helloWorldLabel);
        var actions = new StackPanel { Orientation = Orientation.Horizontal, HorizontalAlignment = HorizontalAlignment.Right };
        var cancel = new Button { Content = T("Annuleer", "Cancel"), IsCancel = true, Margin = new Thickness(0, 0, 6, 0) };
        var create = new Button { Content = T("Project maken", "Create project"), IsDefault = true, Style = (Style)FindResource("Primary") };
        actions.Children.Add(cancel);
        actions.Children.Add(create);
        var footerActions = new DockPanel();
        DockPanel.SetDock(actions, Dock.Right);
        footerActions.Children.Add(actions);
        footerActions.Children.Add(helloWorld);
        footer.Children.Add(footerActions);
        categories.SelectionChanged += (_, _) => Filter();
        // Preserve an explicit choice per template. A new asset or blank scene
        // should not silently ship with a Lua script from another workflow.
        var starters = new Dictionary<string, bool>();
        templates.SelectionChanged += (_, change) =>
        {
            if (change.RemovedItems.OfType<ModKind>().FirstOrDefault() is { } old)
            {
                starters[old.Id] = helloWorld.IsChecked == true;
            }
            if (templates.SelectedItem is ModKind choice)
                helloWorld.IsChecked = starters.GetValueOrDefault(choice.Id, choice.Id is "lua" or "hud");
            Describe();
        };
        templates.MouseDoubleClick += (_, args) =>
        {
            if (create.IsEnabled && args.OriginalSource is DependencyObject clicked && ItemsControl.ContainerFromElement(templates, clicked) is ListBoxItem)
                dialog.DialogResult = true;
        };
        search.TextChanged += (_, _) => Filter();
        name.TextChanged += (_, _) => Describe();
        author.TextChanged += (_, _) => Describe();
        helloWorld.Checked += (_, _) => Describe();
        helloWorld.Unchecked += (_, _) => Describe();
        create.Click += (_, _) => dialog.DialogResult = true;
        dialog.Loaded += (_, _) => search.Focus();
        dialog.SizeChanged += (_, change) => ArrangePanes(change.NewSize.Width, change.NewSize.Height);
        dialog.PreviewKeyDown += (_, args) =>
        {
            if (args.Key == Key.F && Keyboard.Modifiers == ModifierKeys.Control)
            {
                search.Focus();
                search.SelectAll();
                args.Handled = true;
            }
            if (args.Key == Key.Down && search.IsKeyboardFocused && templates.SelectedItem is { } template)
            {
                templates.ScrollIntoView(template);
                if (templates.ItemContainerGenerator.ContainerFromItem(template) is ListBoxItem row) row.Focus();
                else templates.Focus();
                args.Handled = true;
            }
        };
        ArrangePanes(width, height);
        Filter();
        return new ModCreationDialog(dialog, name, author, search, categories, templates, helloWorld, create, setup);

        TextBox Field(string label, string value)
        {
            var field = new StackPanel { Margin = new Thickness(3, 0, 3, 0) };
            field.Children.Add(new TextBlock { Text = label });
            var input = new TextBox { Text = value, MaxLength = 80, Margin = new Thickness(0, 3, 0, 9) };
            AutomationProperties.SetName(input, label);
            field.Children.Add(input);
            fields.Children.Add(field);
            return input;
        }

        Border Pane(string title, UIElement child)
        {
            var content = new DockPanel();
            var heading = new Border
            {
                Style = (Style)FindResource("Heading"),
                Child = new TextBlock { Text = title, FontWeight = FontWeights.SemiBold }
            };
            DockPanel.SetDock(heading, Dock.Top);
            content.Children.Add(heading);
            content.Children.Add(child);
            return new Border { Child = content, Style = (Style)FindResource("Dock") };
        }

        void ArrangePanes(double layoutWidth, double layoutHeight)
        {
            var wide = layoutWidth >= 780;
            layout.ColumnDefinitions[0].Width = new GridLength(wide ? 184 : 156);
            layout.ColumnDefinitions[2].Width = new GridLength(wide ? 258 : 0);
            Grid.SetRow(details, wide ? 0 : 1);
            Grid.SetColumn(details, wide ? 2 : 1);
            details.Margin = wide ? new Thickness(7, 0, 0, 0) : new Thickness(0, 6, 0, 0);
            // The template list already shows the selected title above the narrow details panel.
            selectionTitle.Visibility = outputLabel.Visibility = detailHeading.Visibility =
                wide ? Visibility.Visible : Visibility.Collapsed;
            information.Margin = wide ? new Thickness(10, 7, 10, 10) : new Thickness(6, 0, 6, 4);
            details.MaxHeight = wide ? double.PositiveInfinity : Math.Clamp(layoutHeight * .245, 70, 114);
        }

        void Filter()
        {
            var ids = (categories.SelectedItem as TemplateCategory)?.Ids;
            var query = search.Text.Trim();
            var previous = templates.SelectedItem as ModKind;
            placeholder.Visibility = search.Text.Length == 0 ? Visibility.Visible : Visibility.Collapsed;
            var matches = kinds.Where(kind => (ids == null || ids.Contains(kind.Id))
                && (kind.Label.Contains(query, StringComparison.CurrentCultureIgnoreCase)
                    || kind.Description.Contains(query, StringComparison.CurrentCultureIgnoreCase)
                    || kind.Id.Contains(query, StringComparison.OrdinalIgnoreCase))).ToArray();
            templates.ItemsSource = matches;
            templates.SelectedItem = matches.Contains(previous) ? previous : matches.FirstOrDefault();
            noMatches.Visibility = matches.Length == 0 ? Visibility.Visible : Visibility.Collapsed;
            Describe();
        }

        void Describe()
        {
            var selected = templates.SelectedItem as ModKind;
            bool wasm = selected?.Id is "wasm" or "wasm-c" or "ui-workshop" or "hud-designer" or "glsl";
            setup.Describe(wasm, selected != null, selected != null && UsesOriginalEdition(selected.Id));
            helloWorld.Visibility = wasm || selected == null ? Visibility.Collapsed : Visibility.Visible;
            create.Content = wasm ? T("Kies map…","Choose folder…") : T("Project maken","Create project");
            outputLabel.Text = selected?.Id switch
            {
                null => "",
                "wasm-c" => "C · .sly3mod · PAL + USA",
                "glsl" => "GLSL · .sly3mod · PAL + USA",
                "wasm" => "C++ · .sly3mod · PAL + USA",
                "ui-workshop" or "hud-designer" => "C++ · ui.draw + ui.input · PAL + USA",
                var id when UsesOriginalEdition(id) =>
                    T("Originele speldata · per editie", "Original game data · per edition"),
                "lua" or "hud" => "Lua · .sly3mod · PAL + USA",
                "gadgets" or "rc-vehicle" => ".sly3mod · PAL + USA",
                _ when helloWorld.IsChecked == true => ShortcutTip("‘Hello world’ met F5 en .sly3mod", "‘Hello world’ through F5 and .sly3mod"),
                "characters" or "model-project" or "material-preview" => T("SDK-project met GLB-export", "SDK project with GLB export"),
                "custom" => T("Leeg SDK-project", "Blank SDK project"),
                _ => T("Spelwijziging via .sly3mod", "Game changes through .sly3mod")
            };
            selectionTitle.Text = selected?.Label ?? "";
            summary.Text = selected?.Description ?? T("Kies een sjabloon om te zien wat het project opent.",
                "Choose a template to see where the project opens.");
            if (selected is not null && UsesOriginalEdition(selected.Id))
                summary.Text += "\n\n" + T("Gebruik de editie van de originele bestanden. Object- en itemnummers kunnen per editie verschillen.",
                    "Use the edition of the original files. Object and item IDs can differ between editions.");
            else if (selected is not null && (wasm || selected.Id is "lua" or "hud" or "gadgets" or "rc-vehicle" || helloWorld.IsChecked == true))
                summary.Text += "\n\n" + ShortcutTip("Eén pakket voor PAL en USA. F5 test één editie. Originele levelwijzigingen beperken de export tot die editie.",
                    "One package for PAL and USA. F5 tests one edition. Original level edits limit the export to that edition.");
            detailScroll.ScrollToTop();
            create.IsEnabled = selected is not null && !string.IsNullOrWhiteSpace(name.Text) && !string.IsNullOrWhiteSpace(author.Text);
        }
    }

    private string GroupLabel(ModKindGroup group) => group switch
    {
        ModKindGroup.Standard => T("Standaardmods", "Standard mods"),
        ModKindGroup.Starter => "Starters",
        _ => "Custom"
    };

    private void CreateModProject(string name, string author, ModKind kind, bool includeHelloWorld = false)
    {
        StartProject(name, author, demo: false, includeSourceExamples: false);
        ResetWorldSelection();
        ScriptPreviewWorlds.SelectedItem = null;
        project!.Manifest["category"] = kind.Id;
        if (UsesOriginalEdition(kind.Id) && activeInstallation is { } source)
            project.Manifest["regions"] = new System.Text.Json.Nodes.JsonArray(source.Region);
        if (includeHelloWorld) project.SetText(SafeHouseLuaMods.ProjectSource, SafeHouseLuaMods.HelloWorldSource);
        if (kind.Id == "lua") OpenLuaModStarter();
        else if (kind.Id == "hud")
        {
            if (includeHelloWorld) OpenText(SafeHouseLuaMods.ProjectSource);
            else Show("scripts");
            Log(T("Kies Tools → HUD-bericht maken… om je level en bericht te kiezen.",
                "Choose Tools → Create HUD message… to select a level and enter your message."));
        }
        else if (kind.Id == "ship") OpenStockShipStarter();
        else if (kind.Id == "lighting")
            OpenWorldStarter("o_cave_a", CaveLightOid, 0x04, "world-lighting");
        else if (kind.Id == "water")
            OpenWorldStarter("o_ext", activeInstallation?.Region == "USA" ? 130127 : 130133, 0x65, "world-water");
        else if (kind.Id == "replace-model")
            OpenWorldStarter("v_ext", activeInstallation?.Region == "USA" ? 137899 : 137905, 0x2F, inspectObjects: true);
        else if (kind.Id == "rc-vehicle") OpenVehicleStarter();
        else if (kind.Id == "material-preview") OpenMaterialPreview();
        else if (kind.Id == "model-project")
        {
            Show("assets");
            AssetSource.SelectedIndex = 0;
            Log(T("Klik op ‘Importeer GLB’ om je eigen model aan de projectscène toe te voegen.",
                "Click ‘Import GLB’ to add your own model to the project scene."));
        }
        else if (kind.Id == "gadgets")
        {
            SafeHouseGadgetDefinitions.Save(project, new Dictionary<string, SafeHouseGadgetDefinitions.Definition>
                { ["jetpack"] = NewJetpack() });
            ModValueForm.SeedJetpack(project);
            UpdateTree();
            ShowJetpackOverview();
            UpdatePlaytestControls();
        }
        else Run(kind.Workspace);
        if (includeHelloWorld)
        {
            UpdateTree();
            UpdateExportControl();
            RefreshProjectOverview();
            UpdatePlaytestControls();
        }
    }

    private void OpenMaterialPreview()
    {
        static ModelBuilderPart Ring(string name, double y, double radius, double height, string tint) =>
            ModelBuilderDocument.Primitive(ModelBuilderShape.Cylinder, name, 0) with
            { Translation = new(0, y, 0), Scale = new(radius * 2, height, radius * 2), Hex = tint };
        var study = new ModelBuilderDocument(T("Havenpaal", "Harbor bollard"),
        [
            Ring("Foot", 0, .52, .12, "#1B3348"),
            Ring("Brass rim", .12, .47, .045, "#DEAC61"),
            Ring("Tiles", .165, .36, .88, "#FFFFFF") with { Png = CreateBeginnerTilePng(), UvScale = new(2, 1) },
            Ring("Collar", 1.045, .41, .06, "#DEAC61"),
            Ring("Cap", 1.105, .52, .14, "#1B3348"),
            Ring("Inlay", 1.245, .39, .03, "#DEAC61")
        ]);
        var asset = CommitBuilderModel(study, study.BuildGlb());
        Show("assets");
        AssetSource.SelectedIndex = 0;
        BrowserQuery.Clear();
        RefreshBrowser();
        AssetTiles.SelectedItem = AssetTiles.Items.Cast<BrowserItem>().Single(item => item.Value == asset);
        SetSurfaceTools(true);
        UpdateTree();
        RefreshProjectOverview();
        UpdateExportControl();
    }

    private void OpenStockShipStarter()
    {
        if (OpenWorldStarter(PiratesSeaWorld, StockGalleonOid, 0x58))
            Log(ShortcutTip("Piratenzee · middelgroot galjoen · F5 test de originele spelbesturing.",
                "Pirates at Sea · medium galleon · F5 tests the original game controls."));
    }

    private bool OpenWorldStarter(string code, int oid, int classId, string? tool = null, bool inspectObjects = false)
    {
        Show("worlds");
        if (activeInstallation is not { } game || game.Worlds.FirstOrDefault(world => world.Code == code) is not { } world)
        {
            Log(T($"Koppel een PAL- of USA-installatie met {code} op het startscherm.",
                $"Link a PAL or USA installation with {code} on the welcome screen."));
            return false;
        }
        if (inspectObjects) DisplayWorld(world);
        else if (activeWorld != world) OpenWorldSelection(world);
        else if (!IsSmokeTest()) ShowNativeWorldTab();
        if (!inspectObjects && nativeWorldSession is { } session && session.Game == game && session.World == world)
        {
            session.Commands = FocusNativeCharacter(session, session.Commands, oid);
            if (tool is not null) session.Commands = SendNativeWorldCommand(session, session.Commands, tool);
        }
        else
        {
            ShowWorldTab(map: false);
            var query = oid.ToString(CultureInfo.InvariantCulture);
            WorldObjectQuery.Text = query;
            _ = SelectStarterWorldObject(worldIndexTask, game, world, projectSession, oid, classId, query);
        }
        return true;
    }

    private async Task SelectStarterWorldObject(Task index, SafeHouseInstallations.Installation game,
        SafeHouseInstallations.World world, int session, int oid, int classId, string query)
    {
        await index;
        if (current != "worlds" || showingWorldMap || projectSession != session || activeInstallation != game
            || activeWorld != world || WorldObjectQuery.Text != query || WorldObjects.SelectedItem is not null) return;
        if (WorldObjects.Items.OfType<WorldObjectRow>().FirstOrDefault(row => row.Object.Oid == oid
            && row.Object.ClassId == classId) is not { } target) return;
        WorldObjects.SelectedItem = target;
        WorldObjects.ScrollIntoView(target);
    }
}
