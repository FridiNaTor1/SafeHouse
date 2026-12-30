using System.Windows;
using System.Windows.Automation;
using System.Windows.Controls;
using System.Windows.Input;
using System.Windows.Media;

namespace SlySdk.Native;

public partial class MainWindow
{
    private string hubPage = "start", lastWorkspace = "overview";
    private void UpdateWorkspaceLabels()
    {
        SetDevelopmentLabels();
        UpdateLevelDesignCommands();
        NewProjectMenu.Header = T("Nieuwe mod…", "New mod…");
        OpenProjectMenu.Header = T("Open project of pakket…", "Open project or package…");
        UpdateRecoveryLabels();
        RecentMenu.Header = T("Recente projecten", "Recent projects");
        ExportPlayableMenu.Header = T("Exporteer speelbare mod (.sly3mod)…", "Export playable mod (.sly3mod)…");
        ChooseLevelMenu.Header = ToolLevels.Header = T("Level bewerken…", "Edit level…");
        NewGuestLevelMenu.Header = T("Nieuwe C++-mod uit levelwijzigingen…", "New C++ mod from level edits…");
        NewGuestLevelMenu.ToolTip = T("Kopieer wijzigingen en groepen uit de 3D-editor naar een nieuw C++-project voor deze editie.",
            "Copy 3D editor changes and groups into a new C++ project for this edition.");
        GameSamplesMenu.Header = T("Spelvoorbeelden\u2026", "Game samples\u2026");
        ExampleProjectsMenu.Header = HelpExamples.Header = HubExamplesText.Text = T("Modvoorbeelden","Mod examples");
        HubLibraryText.Text = T("Modbibliotheek","Mod library");
        HubBuilderText.Text = ToolbarBuilderCaption.Text = T("Modelbouwer","Model Builder");
        ToolbarSceneCaption.Text = T("Scène","Scene");
        ToolbarWorldsCaption.Text = "Levels";
        ToolbarWorlds.ToolTip = ShortcutTip("Kies een bestaand level voor de 3D-editor · Ctrl+3", "Choose an existing level to edit in 3D · Ctrl+3");
        ToolbarBuilder.ToolTip = T("Nieuw model ontwerpen","Design a new model");
        ToolbarScene.ToolTip = T("Objecten in de projectscène plaatsen","Place objects in the project scene");
        FindToolsMenu.Header = T("Zoek gereedschap…","Find tools…");
        ToolbarCommandsCaption.Text = ShortcutTip("Zoek  Ctrl+K", "Find  Ctrl+K");
        ToolbarCommands.ToolTip = ShortcutTip("Zoek opdrachten en editors · Ctrl+K","Find commands and editors · Ctrl+K");
        foreach (var b in new[] { ToolbarCommands, ToolbarBuilder, ToolbarScene, ToolbarWorlds })
            AutomationProperties.SetName(b, (string)b.ToolTip);
        ToolModels.Header = T("Modellen en materialen","Models and materials");
        ToolGameplay.Header = T("Gameplay en HUD","Gameplay and HUD");
        ToolRigs.Header = T("Personages en animatie","Characters and animation");
        ToolTextures.Header = T("Texturen","Textures");
        LanguageSettings.Header = T("Taal","Language");
        ExternalSettings.Header = T("Externe editors en C++","External editors and C++");
        AppearanceSettings.Header = T("Tekstgrootte","Text size");
        CheckGuestToolsMenu.Header = T("C++-gereedschap controleren…", "Check C++ tools…");
        InspectWasmMenu.Header = T("Bouw en inspecteer WASM…", "Build and inspect WASM…");
        InspectWasmMenu.ToolTip = T("Bouw je mod en bekijk de gebruikte API’s, exports en geheugenlimieten.", "Build the mod and see its API calls, exports and memory limits.");
        InstallationSettings.Header = T("Spelinstallaties…","Game installations…");
        HelpLevels.Header = T("Levels bewerken","Editing levels");
        HelpAssets.Header = T("Modellen en personages","Models and characters");
        HelpScripts.Header = T("Scripts en missies","Scripts and missions");
        HelpGadgets.Header = T("Gadgets en HUD","Gadgets and HUD");
        ApiReferenceMenu.Header = T("API-naslag","API reference");
        RefreshWorkBar();
    }

    private void SetHubPage(string page)
    {
        hubPage = page;
        var start = page == "start";
        WelcomeTitle.Text = start ? T("Aan de slag", "Get started") : page == "projects" ? T("Projecten","Projects") : T("Gamegegevens","Game data");
        SetToolbarActive(HubHome, start);
        SetToolbarActive(HubProjectsButton, page == "projects");
        SetToolbarActive(HubGameButton, page == "game");
        WelcomeHero.Visibility = WelcomeActions.Visibility = start ? Visibility.Visible : Visibility.Collapsed;
        WelcomeRecentPanel.Visibility = page == "game" ? Visibility.Collapsed : Visibility.Visible;
        WelcomeStatus.Visibility = page == "projects" ? Visibility.Collapsed : Visibility.Visible;
        Grid.SetColumn(WelcomeStatus, start ? 2 : 0);
        Grid.SetColumnSpan(WelcomeStatus, start ? 1 : 3);
        Grid.SetColumnSpan(WelcomeRecentPanel, start ? 1 : 3);
        RecentProjects.MaxHeight = start ? 260 : double.PositiveInfinity;
        ResumePanel.Visibility = project is not null && page != "game" ? Visibility.Visible : Visibility.Collapsed;
        ResumeName.Text = T("Actief project", "Active project") + "   ·   " + project?.Name;
        ResumeDetail.Text = projectPath ?? T("Nog niet opgeslagen", "Not yet saved");
        ResumeDetail.ToolTip = ResumeDetail.Text;
        ResumeButton.Content = T("Verder werken", "Resume editing");
        WelcomeScroll.ScrollToTop();
        RefreshWorkBar();
    }

    private void ResizeWorkBar(object sender, SizeChangedEventArgs args)
    {
        if (args.WidthChanged)
            ToolbarBuilderCaption.Visibility = args.NewSize.Width >= 1610 ? Visibility.Visible : Visibility.Collapsed;
    }

    private void RefreshWorkBar()
    {
        if (!ready) return;
        RefreshDevelopmentActions();
        bool start = current == "home";
        bool working = !start && current != "docs";
        ToolbarEditing.Visibility = ToolbarBuild.Visibility = BuildToolsMenu.Visibility = Visible(working);
        ToolbarFiles.Visibility = Visible(!start);
        ProjectOverviewButton.Visibility = ToolbarScene.Visibility = Visible(!start || project != null);
        EditActionsMenu.Visibility = Visible(!start);
        SaveCopyMenu.IsEnabled = project != null && guestCancellation is null;
        WorkspaceSaveMenu.IsEnabled = project != null && !start && guestCancellation is null;
        ExportPlayableMenu.IsEnabled = ExportSdkProjectMenu.IsEnabled = working && project != null && guestCancellation == null;
        bool lua = !IsGuestProject && HasLuaMod;
        bool debug = lua || IsGuestProject || inspectorPid.HasValue || luaDebugging;
        DebugToolsMenu.Visibility = Visible(working && debug);
        foreach (var item in DebugToolsMenu.Items.OfType<UIElement>())
            if (item != DevInspectMenu && item != DevCameraMenu && item != DevReloadMenu) item.Visibility = Visible(lua && item != DevInspectSeparator);
        ToolGameplay.Visibility = PlatformMenu.Visibility = Visible(!IsGuestProject);
        DependenciesMenu.Visibility = InspectWasmMenu.Visibility = BuildGuestMenu.Visibility = BuildToLibraryMenu.Visibility =
            CancelGuestMenu.Visibility = GuestBuildSeparator.Visibility = Visible(IsGuestProject);
        var history = current is "scene" or "scripts" || current == "worlds" && LiveWorldVisible;
        ToolbarUndo.Visibility = ToolbarRedo.Visibility = HistoryDivider.Visibility = Visible(history);
        ToolbarBuilderCaption.Visibility = Visible(WorkBar.ActualWidth >= 1610);
        static Visibility Visible(bool show) => show ? Visibility.Visible : Visibility.Collapsed;
    }

    private void RefreshEditActions(object sender, RoutedEventArgs args)
    {
        if (args.OriginalSource != EditActionsMenu) return;
        EditActionsMenu.Items.Clear();
        void Add(string label, Action click, string keys = "", bool enabled = true)
        {
            var item = new MenuItem { Header = label, InputGestureText = ShortcutText(keys), IsEnabled = enabled };
            item.Click += (_, _) => Try(click);
            EditActionsMenu.Items.Add(item);
        }
        bool sceneMode = current == "scene";
        bool live = current == "worlds" && LiveWorldVisible && nativeWorldSession is { Ready:true };
        if (live || sceneMode || current == "scripts" && !CodeEditor.IsReadOnly && sourcePath != null)
        {
            Add(T("Ongedaan maken","Undo"), () => Run("undo"), "Ctrl+Z", live || (sceneMode ? undo.Count > 0 : CodeEditor.CanUndo));
            Add(T("Opnieuw","Redo"), () => Run("redo"), "Ctrl+Y", live || (sceneMode ? redo.Count > 0 : CodeEditor.CanRedo));
            EditActionsMenu.Items.Add(new Separator());
        }
        if (sceneMode)
        {
            Add(T("Object dupliceren","Duplicate object"), () => DuplicateSceneObject(selected!), enabled:selected != null);
            Add(T("Verwijder uit scène","Remove from scene"), () => DeleteSceneObject(selected!), "Del", selected != null);
            Add(T("Alles in beeld","Frame all"), () => Run("frame"));
        }
        if (current == "scripts" && sourcePath != null)
        {
            Add(T("Knippen","Cut"), CodeEditor.Cut, "Ctrl+X", !CodeEditor.IsReadOnly && CodeEditor.SelectionLength > 0);
            Add(T("Kopiëren","Copy"), CodeEditor.Copy, "Ctrl+C", CodeEditor.SelectionLength > 0);
            Add(T("Plakken","Paste"), CodeEditor.Paste, "Ctrl+V", !CodeEditor.IsReadOnly);
            Add(T("Alles selecteren","Select all"), CodeEditor.SelectAll, "Ctrl+A");
            if (CanUseIdeActions) Add(T("C/C++ · Snelle acties…","C/C++ · Quick actions…"), OpenIdeActions, "Ctrl+.");
        }
        if (current == "docs") Add(T("Voorbeeld kopiëren","Copy example"), CopyExample);
        if (live) Add(T("Zoek levelobject…","Find level object…"), OpenWorldOutliner, "Ctrl+F");
        else if (current is "docs" or "scripts" || InAssetLibrary)
            Add(T("Zoek in werkruimte","Find in workspace"), () => {
                if (restoreWorkspaceLayout != null) ToggleEditorFocus();
                if (current == "scripts" && CompactSourceSearch) SetGuestSearch(true);
                BrowserQuery.Focus(); BrowserQuery.SelectAll();
            }, "Ctrl+F");
        if (current == "overview" && project != null) Add(T("Projectgegevens…","Project details…"), EditProjectMetadata);
        Add((string)FindToolsMenu.Header, FindWorkspaceCommand, "Ctrl+K");
    }

    private sealed record WorkCommand(string Label, string Detail, Action Execute);

    private void FindWorkspaceCommand() => OpenExplorerPalette();

    private void PickLevel()
    {
        if (activeInstallation is not { } game) { Run("game-settings"); return; }
        var entries = game.Worlds.Where(w => w.Code is not ("dvd_menu" or "sampler_menu"))
            .Select(w => new WorkCommand(w.Code, $"{GameLabel(game)}   ·   {w.Record:D2}", () => EditCatalogWorld(w))).ToArray();
        PickCommand(T("Level bewerken","Edit level") + "   ·   " + GameLabel(game), entries, IsGuestProject ?
            ShortcutTip("Objectwijzigingen in de 3D-editor gaan mee met je C++-mod. F5 opent het bewerkte level.",
                "3D object edits ship with your C++ mod. F5 opens the edited level.") : null);
    }

    private void PickCommand(string title, IReadOnlyList<WorkCommand> items, string? note = null)
    {
        var dialog = new Window { Owner=this, Title=title, Icon=Icon, Width=Math.Min(620, ActualWidth-24),
            Height=Math.Min(492, ActualHeight-24), MinWidth=350, MinHeight=270,
            Background=(Brush)FindResource("Panel"), Foreground=Foreground, FontSize=FontSize,
            WindowStartupLocation=WindowStartupLocation.CenterOwner };
        var body = new DockPanel { Margin=new Thickness(14) };
        dialog.Content = body;
        void Top(FrameworkElement child) { DockPanel.SetDock(child,Dock.Top); body.Children.Add(child); }
        if (note != null) Top(new TextBlock { Text=note, TextWrapping=TextWrapping.Wrap, Margin=new Thickness(0,0,0,8) });
        var query = new TextBox { Padding=new Thickness(8,5,8,5) };
        AutomationProperties.SetName(query,title);
        var grid = new Grid();
        var hint = new TextBlock { Text=T("Typ om te zoeken…","Type to search…"), IsHitTestVisible=false,
            Foreground=(Brush)FindResource("Muted"), VerticalAlignment=VerticalAlignment.Center, Margin=new Thickness(10,0,0,0) };
        grid.Children.Add(query); grid.Children.Add(hint); Top(grid);
        var list = new ListBox { Margin = new Thickness(0,8,0,8) };
        var footer = new DockPanel();
        var go = new Button { IsDefault=true, Content=T("Openen","Open"), Style=(Style)FindResource("Primary") };
        var count = new TextBlock { VerticalAlignment=VerticalAlignment.Center, Foreground=(Brush)FindResource("Muted") };
        DockPanel.SetDock(go,Dock.Right); footer.Children.Add(go); footer.Children.Add(count);
        DockPanel.SetDock(footer,Dock.Bottom); body.Children.Add(footer); body.Children.Add(list);
        void Filter()
        {
            list.Items.Clear();
            hint.Visibility = query.Text.Length == 0 ? Visibility.Visible : Visibility.Collapsed;
            var terms = query.Text.Split(' ',StringSplitOptions.RemoveEmptyEntries);
            foreach (var item in items.Where(i => terms.All(t => (i.Label+" "+i.Detail).Contains(t,StringComparison.OrdinalIgnoreCase))))
            {
                var row = new DockPanel { Margin=new Thickness(6,5,6,5) };
                var info = new TextBlock { Text=item.Detail, Foreground=(Brush)FindResource("Muted"), Margin=new Thickness(12,0,0,0) };
                DockPanel.SetDock(info,Dock.Right); row.Children.Add(info);
                row.Children.Add(new TextBlock { Text=item.Label, FontWeight=FontWeights.SemiBold, TextWrapping=TextWrapping.Wrap });
                var entry = new ListBoxItem { Tag=item, Content=row, HorizontalContentAlignment=HorizontalAlignment.Stretch };
                AutomationProperties.SetName(entry,item.Label);
                list.Items.Add(entry);
            }
            list.SelectedIndex = list.HasItems ? 0 : -1;
            count.Text = list.HasItems ? $"{list.Items.Count}   ·   ↑ ↓   Enter   Esc" : T("Geen resultaten","No matches");
            go.IsEnabled = list.HasItems;
            if (list.HasItems) list.ScrollIntoView(list.SelectedItem);
        }
        query.TextChanged += (_,_) => Filter();
        dialog.PreviewKeyDown += (_,e) => {
            if (e.Key == Key.Escape) { e.Handled=true; dialog.Close(); }
            else if (list.HasItems && e.Key is Key.Up or Key.Down)
            {
                list.SelectedIndex=Math.Clamp(list.SelectedIndex + (e.Key==Key.Down ? 1 : -1),0,list.Items.Count-1);
                list.ScrollIntoView(list.SelectedItem); e.Handled=true;
            }
        };
        go.Click += (_,_) => dialog.DialogResult=true;
        list.MouseDoubleClick += (_,e) => { if (ItemsControl.ContainerFromElement(list,(DependencyObject)e.OriginalSource) is ListBoxItem) dialog.DialogResult=true; };
        dialog.Loaded += (_,_) => query.Focus();
        Filter();
        if (dialog.ShowDialog()==true && list.SelectedItem is ListBoxItem { Tag:WorkCommand choice }) choice.Execute();
    }
}
