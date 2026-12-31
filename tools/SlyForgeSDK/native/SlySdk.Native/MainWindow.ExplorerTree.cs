using System.IO;
using System.Windows;
using System.Windows.Controls;

namespace SlySdk.Native;

public partial class MainWindow
{
    private TreeViewItem? explorerShaders;
    private readonly Dictionary<SafeHouseInstallations.World, LevelDescription> explorerLevels = [];

    // Keep commands out of the media inventory. File nodes always carry a path
    // understood by the editor or asset browser, including unsaved projects.
    private void BuildExplorerTree()
    {
        explorerShaders = null;
        shaderExplorerItems = [];
        var root = ExplorerNode(project?.Name ?? T("Geen project geopend", "No project open"),
            project == null ? "FolderIcon" : "ExplorerLayerIcon", project == null ? null : "overview",
            projectPath ?? (project == null ? T("Maak of open een project.", "Create or open a project.")
                : T("Nog niet opgeslagen", "Not yet saved")));
        ExplorerGroupHeader(root, project == null ? "" : string.Join(" / ",
            project.Regions.Select(r => r == "Europe" ? "PAL" : r)));
        root.IsExpanded = true;
        root.Padding = new Thickness(5, 6, 3, 6);
        var owner = IsJetpackProject ? AddJetpackTree(root) : root;

        TreeViewItem Group(string key, string label, string icon, string color, ExplorerScope scope, bool expanded)
        {
            var group = ExplorerNode(label, icon, color: color);
            TrackFolder(group, key, expanded);
            ExplorerGroupHeader(group);
            group.Margin = new Thickness(0, 3, 0, 0);
            scopeGroups[group] = scope;
            owner.Items.Add(group);
            return group;
        }

        if (project == null)
        {
            root.Items.Add(Link(T("Nieuw project…", "New project…"), "NewIcon", "new", ShortcutKey("new")));
            root.Items.Add(Link(T("Project openen…", "Open project…"), "FolderIcon", "open", ShortcutKey("open")));
            if (settings.Recent.Count > 0)
                root.Items.Add(Link(T("Recente projecten", "Recent projects"), "DocumentIcon", "recent", settings.Recent.Count.ToString()));
        }
        else if (!IsGuestProject)
            root.Items.Insert(0, Link(T("Projectoverzicht", "Project overview"), "OverviewIcon", "overview", ShortcutKey("overview")));

        var paths = ShaderExplorerOnly ? project!.Entries.Keys.Where(GuestShaders.Source).ToArray()
            : ProjectScriptPaths().Distinct(StringComparer.Ordinal).ToArray();
        var shaderFiles = paths.Where(GuestShaders.Source).ToArray();
        if (shaderFiles.Length > 0)
        {
            explorerShaders = Group("shaders", "Shaders", "LightIcon", "Warning", ExplorerScope.Code, true);
            ExplorerGroupHeader(explorerShaders, HasPipeline(project) ? "GLSL · v2" : "GLSL · v1");
            foreach (var (path, role) in new[]
            {
                (GuestShaders.Fragment, T("Beeld", "Fragment")),
                (GuestShaders.Common, T("Functies", "Functions")),
                (GuestShaders.Vertex, "Vertex"),
                (GuestShaders.Pipeline, T("Renderstappen", "Render passes"))
            })
            {
                if (!shaderFiles.Contains(path)) continue;
                var row = ExplorerNode(Path.GetFileName(path), path == GuestShaders.Pipeline ? "ExplorerLayerIcon" : "CodeIcon",
                    ScriptFileAction + path, $"{path}\n{role}", "ExplorerCodeBrush");
                DecorateExplorerFile(row, ShaderExplorerOnly ? "" : role);
                explorerShaders.Items.Add(row);
            }
        }

        if (ShaderExplorerOnly)
        {
            // Drop old references as well as the visible nodes. World notifications
            // must not populate the previous project's detached hierarchy.
            worldTreeFolder = gameLevelsTree = activeLevelBranch = activeLevelScripts = liveSceneBranch = null;
            explorerLevels.Clear();
            root.Tag = null;
            BuildShaderExplorer(project!, Group);
            ProjectTree.Items.Add(root);
            RefreshExplorerScope();
            return;
        }

        var files = paths.Except(shaderFiles).ToArray();
        var code = Group("code", IsGuestProject ? T("Broncode", "Source code") : "Scripts",
            "CodeIcon", "ExplorerCodeBrush", ExplorerScope.Code, project != null && shaderFiles.Length == 0);
        code.ContextMenu = ExplorerSourceMenu();
        if (IsGuestProject)
        {
            var config = Group("config", T("Instellingen", "Configuration"), "ExplorerConfigIcon",
                "Warning", ExplorerScope.Code, shaderFiles.Length == 0);
            AddGuestExplorerFiles(code, config, files);
            ExplorerGroupHeader(config, files.Count(path => !GuestWorkspace.Source(path)).ToString());
        }
        else if (files.Length != 0)
        {
            AddExplorerFiles(code, files, true);
            ExplorerGroupHeader(code, files.Length.ToString());
        }
        else code.Items.Add(Link(T("Scripteditor", "Script editor"), "CodeIcon", "scripts", ShortcutKey("scripts")));
        if (shaderFiles.Length == 0)
            code.Items.Add(Link("Shader Studio", "LightIcon", "shader-studio", "GLSL", "Warning"));

        explorerAssets = Group("media", T("Projectmedia", "Project media"), "ExplorerLayerIcon",
            "ExplorerAssetBrush", ExplorerScope.Assets, true);
        worldTreeFolder = Group("worlds", T("Scène en levels", "Scene and levels"), "WorldIcon",
            "Good", ExplorerScope.Worlds, !IsGuestProject || current == "worlds");
        PopulateExplorerWorlds();
        SyncExplorerAssets();

        var library = Group("library", T("Modellen en texturen", "Models and textures"), "MeshIcon",
            "ExplorerAssetBrush", ExplorerScope.Assets, project == null);
        library.Items.Add(Link(T("Modellen", "Models"), "MeshIcon", "assets", ShortcutKey("assets")));
        library.Items.Add(Link(T("Personages", "Characters"), "CharacterIcon", "characters", T("Animatie", "Animation")));
        var textures = Link(T("Texturen", "Textures"), "TextureIcon", "textures", "PNG");
        textures.Items.Add(ExplorerNode(T("Op het model", "On model"), "MeshIcon", "texture-model"));
        textures.Items.Add(ExplorerNode(T("Eigen texturen", "Mod textures"), "FolderIcon", "texture-mod"));
        textures.Items.Add(ExplorerNode(T("Spelbibliotheek", "Game library"), "TextureIcon", "texture-game"));
        library.Items.Add(textures);
        if (IsGuestProject)
            AddExplorerSdk(Group("sdk", T("SDK-headers", "SDK Headers"), "ExplorerHeaderIcon", "Muted", ExplorerScope.Sdk, false));
        var references = ModRuntimeSources().Select(RuntimeSourceKey).Distinct(StringComparer.Ordinal).ToArray();
        if (references.Length > 0)
        {
            var native = Group("runtime", "SafeHouse", "CodeIcon", "Muted", ExplorerScope.Code, false);
            AddExplorerFiles(native, references, true);
        }
        var docs = Group("docs", T("Documentatie", "Documentation"), "BookIcon", "AccentHover", ExplorerScope.Sdk, false);
        if (IsGuestProject)
            docs.Items.Add(ExplorerNode(T("C++-functies en rechten", "C++ functions and permissions"),
                "ExplorerShieldIcon", "explorer-runtime", "Runtime.md"));
        docs.Items.Add(Link(T("Aan de slag", "Getting started"), "DocumentIcon", "docs", ShortcutKey("getting-started"), tip: "SDK.md"));
        docs.Items.Add(ExplorerNode(T("C/C++-mods (WASM)", "C/C++ mods (WASM)"), "CodeIcon", "help-wasm", "WebAssembly · Wasm.md"));
        docs.Items.Add(Link(T("API-referentie", "API reference"), "DocumentIcon", "help-api", ShortcutKey("help-api"), tip: "API.md"));
        docs.Items.Add(ExplorerNode("Game API…", "SearchIcon", "explorer-api",
            T("Zoek beschikbare functies en voorbeelden.", "Find available functions and examples.")));
        ProjectTree.Items.Add(root);
        RefreshExplorerScope();

        TreeViewItem Link(string label, string icon, string action, string detail, string color = "AccentHover", string? tip = null)
        {
            var row = ExplorerNode(label, icon, action, tip ?? $"{label} · {detail}", color);
            row.Header = ((ExplorerEntry)row.Header) with { Detail = detail };
            return row;
        }
    }

    private void PopulateExplorerWorlds()
    {
        if (worldTreeFolder == null) return;
        explorerScene = ExplorerNode(project == null ? T("Scène-editor", "Scene editor") :
            IsJetpackProject ? T("Losse projectscène", "Separate project scene") : T("Projectscène", "Project scene"),
            "ViewportIcon", "scene", T("Open de scène met je eigen projectmodellen.", "Open the scene with your project models."));
        worldTreeFolder.Items.Add(explorerScene);
        TrackFolder(explorerScene, "scene", scene.Count <= 12);
        if (HasDesignedLevel)
            worldTreeFolder.Items.Add(ExplorerNode(T("Levelontwerp", "Level Design"), "WorldIcon", "level-design-edit"));
        var expand = gameLevelsTree?.IsExpanded == true || current == "worlds";
        gameLevelsTree = ExplorerNode(activeInstallation is { } game ? GameLabel(game) : ChooseGameFilesLabel,
            "WorldIcon", activeInstallation == null ? "game-browse" : "browse-worlds",
            activeInstallation == null ? ChooseGameFilesTip : T("Blader door de gekoppelde levels.", "Browse the linked levels."));
        gameLevelsTree.IsExpanded = expand;
        explorerLevels.Clear();
        foreach (var world in GetWorlds().OrderByDescending(LevelCatalog.Playable).ThenBy(world => world.Record))
        {
            var info = LevelCatalog.Describe(world, activeInstallation!.Region, settings.Language != "en");
            explorerLevels[world] = info;
            var (icon, color) = info.Kind switch
            {
                LevelRole.Water => ("WaterIcon", "ExplorerCodeBrush"),
                LevelRole.Interior => ("MeshIcon", "ExplorerAssetBrush"),
                LevelRole.Menu => ("OverviewIcon", "Muted"),
                LevelRole.Hub => ("WorldIcon", "Good"),
                _ => ("WorldIcon", "AccentHover")
            };
            var level = ExplorerNode(info.Title, icon, tooltip: info.AccessibleName, color: color);
            level.Tag = world;
            System.Windows.Automation.AutomationProperties.SetName(level, info.AccessibleName);
            level.Header = ((ExplorerEntry)level.Header) with { Detail = info.Number };
            gameLevelsTree.Items.Add(level);
        }
        if (gameLevelsTree.HasItems)
            gameLevelsTree.Header = ((ExplorerEntry)gameLevelsTree.Header) with { Detail = $"{GetWorlds().Count(LevelCatalog.Playable)} levels" };
        worldTreeFolder.Items.Add(gameLevelsTree);
        activeLevelBranch = null;
        UpdateActiveWorldTree();
    }
}
