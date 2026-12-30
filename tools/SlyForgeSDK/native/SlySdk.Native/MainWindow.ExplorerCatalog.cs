using System.IO;
using System.Windows;
using System.Windows.Media;
using static SlySdk.Native.PaletteArea;

namespace SlySdk.Native;

public partial class MainWindow
{
    private void OpenExplorerPalette(PaletteArea area = All)
    {
        int session = projectSession;
        var picker = CreateExplorerPalette(area);
        if (picker.ShowDialog() != true || picker.Choice is not { } choice) return;
        // A recovery or another editor can change the project in a nested dispatcher.
        if (session != projectSession)
        {
            Log(T("Het project is gewijzigd. Zoek opnieuw.", "The project changed. Search again."), true);
            return;
        }
        Try(() =>
        {
            choice.Execute();
            if (choice.Area == Code && picker.Line is int line && current == "scripts")
                EditorJump(Math.Clamp(line, 1, CodeEditor.Document.LineCount));
        });
    }

    private ExplorerPalette CreateExplorerPalette(PaletteArea start = All)
    {
        List<PaletteItem> items = [];
        Geometry Icon(string key) => key.EndsWith("Icon", StringComparison.Ordinal)
            ? (Geometry)FindResource(key) : Geometry.Parse(key);
        string Info(PaletteArea area, string note) => ExplorerPalette.AreaName(area, T) + "   /   " + note;
        void Link(PaletteArea area, string icon, string label, string hint, Action open, string aliases = "")
            => items.Add(new(area, label, Info(area, hint), Icon(icon), aliases, open));
        void Tool(string action, string icon, string nl, string en, string hint, string aliases = "")
            => Link(Tools, icon, T(nl, en), ShortcutText(hint), () => Run(action), $"{action} {nl} {en} {aliases}");

        // Put the current project's most direct editing actions first.
        if (HasDesignedLevel && EditDesignMenu.IsEnabled)
            Tool("level-design-edit", "WorldIcon", "Wereld verder bewerken", "Continue editing world",
                T("Startpunt, objecten en bewakers", "Spawn, objects and guards"), "level patrouille patrol npc route kisten crates");
        if (HasWorldMap && guestCancellation == null)
            Link(Tools, "WorldIcon", WorldMapAction, "World Map", OpenWorldMap);
        if (HasPatrols && guestCancellation == null)
            Link(Tools, "WorldIcon", PatrolAction, "NPC", OpenPatrols, "patrol route patrouille");
        if (current == "worlds" && LiveWorldVisible && nativeWorldSession is { Ready:true })
            Link(Tools, "SearchIcon", T("Zoek levelobject", "Find level object"), ShortcutText("Ctrl+F"), OpenWorldOutliner);
        if (CanUseIdeActions)
            Tool("ide-actions", "CodeIcon", "C/C++ · Snelle acties", "C/C++ · Quick actions", "Ctrl+.");
        if (NewDesignMenu.IsEnabled)
            Tool("level-design-new", "WorldIcon", "Nieuwe wereld", "New world",
                T("Genereer eilanden, grachten of een binnenplaats", "Generate islands, canals or a courtyard"),
                "wereld genereren generate world level startgetal seed terrain terrein water");
        Tool("builder", "MeshIcon", "Modelbouwer", "Model Builder", "3D   ·   GLB   ·   UV", "mesh modeling texture textuur");
        Tool("shader-studio", "LightIcon", "Shader Studio", "Shader Studio",
            T("GLSL bewerken en het resultaat vergelijken", "Edit GLSL and compare the preview"),
            "shaders post.frag common.glsl screen.vert pipeline belichting lighting");
        Tool("new-shader", "LightIcon", "Nieuw shaderproject", "New shader project", "GLSL   ·   .slyn");
        Tool("blank-project", "NewIcon", "Leeg project", "Blank project", ".slyn", "empty workspace vanaf nul");
        Tool("blank-sdk", "CodeIcon", "Nieuwe C++-mod", "New C++ mod", "C++   ·   WebAssembly", "empty custom starter sdk c++");
        Tool("logic-studio", "ObjectsIcon", "Visuele logica", "Logic Studio",
            T("Plaats objecten en verbind gebeurtenissen en acties.", "Place objects and connect events and actions."),
            "mod zonder code no-code mod no code visueel visual actions conditions graph nodes knopen events triggers");
        Tool("campaign-studio", "WorldIcon", "Campagne", "Campaign",
            T("Gebieden, missies en doelen", "Areas, missions and objectives"), "portalen portals checkpoint");
        Tool("mobility-studio", "MeshIcon", "Voertuigen", "Vehicles",
            T("Land, water en lucht", "Land, sea and air"), "auto car boot boat plane vliegtuig helicopter");
        Link(Starters, "BuildIcon", "Jetpack   ·   Blender / VFX",
            T("Bewerk het model en de effecten", "Edit the model and effects"),
            () => EditJetpackStudio(), "particles engine vuur vlam fire smoke rook");
        Link(Starters, "MeshIcon", T("Jetpack modelleren", "Model a jetpack"), "Astra   ·   GLB   ·   UV",
            () => OpenModelBuilder(ModelBuilderDocument.Jetpack()), "modeling nozzle 3D");
        Tool("pick-level", "ViewportIcon", "Level bewerken", "Edit level", "3D   ·   PAL / USA");
        Tool("new", "NewIcon", "Nieuw project", "New project", "Ctrl+N   ·   .slyn",
            "nieuwe mod new mod C++ WASM Lua JSON GLSL");
        Tool("open", "FolderIcon", "Open project", "Open project", "Ctrl+O   ·   .slyn, .sly3mod, .zip");
        foreach (var item in DevelopmentMenus())
            if (item.IsEnabled && item.Visibility == Visibility.Visible && item.Tag is string command)
            {
                string terms = command switch
                {
                    "rig-workshop" => "keyframe sleutel tijdlijn timeline pose clip zweven hover draaipunt pivot skelet skeleton animation animatie",
                    "level-workshop" => "npc collision botsingen ai",
                    "component-builder" => "starter onderdelen project builder components",
                    _ => ""
                };
                Link(Tools, MenuGlyph(item), ((string)item.Header).TrimEnd('…'), (string)item.ToolTip,
                    () => Run(command), command + " " + terms);
            }
        Tool("game-samples", "ExplorerLayerIcon", "Spelvoorbeelden", "Game samples",
            T("Voertuigen, vliegtuigen en gadgets", "Vehicles, aircraft and gadgets"));
        Tool("mod-examples", "BookIcon", "Modvoorbeelden", "Mod examples",
            T("Volg een voorbeeldproject", "Follow a sample project"));
        Tool("scene", "ViewportIcon", "Projectscène", "Project scene", "3D");
        Tool("assets", "MeshIcon", "Modellen", "Models", "Assets   ·   GLB");
        Tool("characters", "CharacterIcon", "Personages en animaties", "Characters and animations", "Assets   ·   Rig");
        Tool("textures", "TextureIcon", "Texturen", "Textures", "Assets   ·   PNG");
        Tool("scripts", "CodeIcon", "Code-editor", "Code editor", "Ctrl+5   ·   C++, Lua, JSON");
        Link(Tools, "OverviewIcon", HudDesignerAction, HasVehicleHud ? "C++   ·   hud.panel + ui.menu" : "C++   ·   ui.draw + ui.input",
            () => Run("hud-designer"), "HUD UI");
        Link(Tools, "BookIcon", "Game API", T("Functies en voorbeelden", "Functions and examples"),
            () => CreateGameApiBrowser().ShowDialog());
        if (CanCopyGuestLevel)
            Tool("guest-level-copy", "WorldIcon", "Nieuwe C++-mod uit levelwijzigingen", "New C++ mod from level edits", "3D   ·   WASM");
        if (project != null)
        {
            Tool("overview", "OverviewIcon", "Projectoverzicht", "Project overview", project.Name);
            if (SaveCopyMenu.IsEnabled)
                Tool("save-copy", "SaveIcon", "Projectkopie opslaan", "Save project copy", ".slyn");
            if (guestCancellation == null)
            {
                if (IsGuestProject)
                {
                    Tool("guestDependencies", "ExplorerShieldIcon", "Rechten en mods", "Permissions and mods", "manifest.json");
                    Link(Tools, "ExplorerClassIcon", T("Nieuwe C++-klasse", "New C++ class"), ".cpp + .hpp", NewExplorerClass);
                }
                else
                {
                    Link(Tools, "CodeIcon", T("Nieuwe Lua-bron", "New Lua source"), ".lua", () => NewSource(".lua"));
                    Link(Tools, "DocumentIcon", T("Nieuw JSON-bestand", "New JSON file"), ".json", () => NewSource(".json"));
                    Link(Tools, "MeshIcon", T("Model importeren", "Import model"), "GLB", ImportModel);
                    Link(Tools, "TextureIcon", T("Textuur importeren", "Import texture"), "PNG", () => { Show("textures"); ImportTexture(); });
                }
                Link(Tools, "CodeIcon", T("Nieuwe C++-bron", "New C++ source"), ".cpp", () => NewSource(".cpp"));
                Link(Tools, "BookIcon", T("Nieuwe C++-header", "New C++ header"), ".hpp", () => NewSource(".hpp"));
                if (CanGenerateModelBindings)
                    Tool("model-bindings", "MeshIcon", ModelBindingsCaption, ModelBindingsCaption, "GLB   ·   C++");
            }
        }
        Tool("recent", "FolderIcon", "Recente projecten", "Recent projects", "Start");
        Tool("recover", "FolderIcon", "Project herstellen", "Recover unsaved projects", "SlyForge");
        Tool("recover-model", "MeshIcon", "Model herstellen", "Recover model", "Model Builder");
        Tool("guestLibrary", "ObjectsIcon", "Modbibliotheek", "Mod library", ".sly3mod", "mijn mods eigen mods my mods");
        Tool("docs", "BookIcon", "Handleiding", "Handbook", "Ctrl+F1");
        Tool("layouts", "OverviewIcon", "Vensterindelingen", "Workspace layouts", T("Beeld", "View"));
        Tool("shortcuts", "CodeIcon", "Sneltoetsen", "Keyboard shortcuts", "SlyForge");
        Tool("game-settings", "FolderIcon", "Spelinstallaties", "Game installations", "SafeHouse   ·   PAL / USA");

        if (ComponentProjectMenu.IsEnabled)
            foreach (var preset in ComponentBuilderWindow.Presets(T))
                Link(Starters, "ObjectsIcon", preset.Title, preset.Detail, () => OpenComponentBuilder(preset.Parts), "C++ HUD");
        foreach (var sample in ObjectSamples.All)
            Link(Starters, sample.Ability ? "BuildIcon" : sample.Kind == "ship" ? "WaterIcon" : "MeshIcon", sample.Title,
                T(sample.SummaryNl, sample.Summary), () => OpenGameSamples("object." + sample.Kind),
                $"GLB C++ {sample.Kind.Replace('-', ' ')} {sample.Part} {sample.PartNl} {sample.Summary} {sample.SummaryNl}");
        foreach (var (sample, description, _, _) in BundledStarters(activeInstallation?.Region))
            Link(Starters, "BuildIcon", sample.Title + " · " + sample.Edition, description,
                () => OpenGameSamples(sample.Key), "C++ " + sample.Kind + " " + sample.Id);

        var files = ProjectScriptPaths();
        foreach (var path in files.OrderByDescending(explorerPinned.Contains))
            Link(Code, "CodeIcon", Path.GetFileName(path), path, () => OpenText(path));
        foreach (var path in ExplorerMedia().Distinct(StringComparer.Ordinal).OrderByDescending(explorerPinned.Contains))
            Link(PaletteArea.Assets, path.EndsWith(".glb", StringComparison.OrdinalIgnoreCase) ? "MeshIcon" : "TextureIcon",
                Path.GetFileName(path), path, () => PreviewExplorerAsset(path));
        if (activeInstallation is { } game)
            foreach (var world in game.Worlds.Where(LevelCatalog.Playable))
            {
                var info = LevelCatalog.Describe(world, game.Region, settings.Language != "en");
                Link(Worlds, "WorldIcon", info.Title, $"{info.Identity}   ·   {info.Details}",
                    () => { if (activeInstallation == game) EditCatalogWorld(world); }, info.Keywords);
            }

        // Parse the user's sources only on an explicit symbol search, using unsaved editor buffers.
        IReadOnlyList<PaletteItem> Symbols() => files.SelectMany(path => ReadProjectOutline(path).Select(symbol =>
            new PaletteItem(Code, symbol.Name, Info(Code, $"{path}:{symbol.Line}"), Icon("CodeIcon"), symbol.Field ?? "",
                () => { OpenText(path); if (sourcePath == path) EditorJump(symbol.Line); }))).ToArray();
        return new ExplorerPalette(this, T, items, start, Symbols);
    }
}
