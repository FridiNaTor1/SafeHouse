using System.IO;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Threading;

namespace SlySdk.Native;

public partial class MainWindow
{
    private bool IsJetpackProject => project?.Category == "gadgets";
    private bool InGadgetJsonWorkspace => current == "scripts"
        && (sourcePath is { } path ? SafeHouseGadgetDefinitions.IsSource(path) : IsJetpackProject);
    private TreeViewItem? jetpackOtherTools;
    private int jetpackOtherToolsSession = -1;

    private string? PreferredScriptSource()
    {
        var files = ProjectScriptPaths();
        return (IsJetpackProject ? files.FirstOrDefault(SafeHouseGadgetDefinitions.IsSource) : null) ?? files.FirstOrDefault();
    }

    private void ShowJetpackOverview()
    {
        Show("overview");
        if (jetpackOtherTools is { } tools) tools.IsExpanded = false;
    }

    private void OpenJetpackDefinition()
    {
        var source = ProjectScriptPaths().FirstOrDefault(SafeHouseGadgetDefinitions.IsSource);
        if (source is null) Run("custom-gadgets");
        else OpenText(source);
    }

    private TreeViewItem AddJetpackTree(TreeViewItem root)
    {
        var variants = ExplorerNode(T("Jetpack-varianten", "Jetpack variants"), "CodeIcon");
        variants.IsExpanded = true;
        root.Items.Add(variants);
        variants.Items.Add(ExplorerNode(T("HUD en instellingen…", "HUD and settings…"), "BuildIcon", "custom-gadgets"));
        foreach (var source in ProjectScriptPaths().Where(SafeHouseGadgetDefinitions.IsSource))
        {
            var id = Path.GetFileNameWithoutExtension(source);
            var item = ExplorerNode(Path.GetFileName(source), "DocumentIcon", ScriptFileAction + source, source);
            var menu = new ContextMenu();
            AddExplorerAction(menu, T("Open Jetpack-JSON", "Open Jetpack JSON"), "CodeIcon", () => OpenText(source));
            AddExplorerAction(menu, T("Waardenformulier…", "Values form…"), "BuildIcon", () => OpenModValueForm(source));
            AddExplorerAction(menu, T("Bewerk variant…", "Edit variant…"), "BuildIcon", () => EditJetpackSettings(id));
            item.ContextMenu = menu;
            variants.Items.Add(item);
        }
        if (platformDeveloperMode)
            variants.Items.Add(ExplorerNode(T("Vlieglogica · C++", "Flight behavior · C++"), "CodeIcon", "jetpack-engine",
                T("Bewerk gadget.cpp uit de SafeHouse-checkout en compileer de runtime.",
                    "Edit gadget.cpp from the SafeHouse checkout and build the runtime.")));
        root.Items.Add(ExplorerNode(T("Sly · model en clips", "Sly · model and clips"), "CharacterIcon", "jetpack-sly",
            T("Bekijk het model van deze editie. De botten en clips verschijnen als het model ze bevat.", "Open this edition’s model and inspect its skeleton and clips when available.")));
        root.Items.Add(ExplorerNode(T("Projectassets", "Project assets"), "MeshIcon", "assets"));
        root.Items.Add(ExplorerNode(T("Jetpack-handleiding", "Jetpack guide"), "BookIcon", "help-gadgets"));

        var other = ExplorerNode(T("Meer gereedschap", "More tools"), "FolderIcon", color: "Muted");
        other.IsExpanded = jetpackOtherToolsSession == projectSession && jetpackOtherTools?.IsExpanded == true;
        root.Items.Add(other);
        jetpackOtherTools = other;
        jetpackOtherToolsSession = projectSession;
        return other;
    }

    private void EditJetpackSettings(string? id = null)
    {
        OpenCustomGadgets(id);
        SelectWorkspaceInTree(current);
    }

    private void RefreshGadgetSourceDocuments()
    {
        if (project is not { } archive) return;
        var changed = scriptDocuments.Keys.Where(SafeHouseGadgetDefinitions.IsSource)
            .Where(path => !archive.Entries.ContainsKey(path) || archive.ReadText(path) != scriptDocuments[path].Source.Text).ToArray();
        foreach (var path in changed) InvalidateSourceDocument(path);
        if (current != "scripts") return;
        if (sourcePath is not null && changed.Contains(sourcePath))
            UseText(archive.Entries.ContainsKey(sourcePath) ? sourcePath : PreferredScriptSource());
        else if (sourcePath is null) UseText(PreferredScriptSource());
        FilterRows();
    }

    private async Task OpenJetpackSly()
    {
        if (activeInstallation is not { } game)
        {
            Show("home");
            Log(T("Koppel Sly 3 op het startscherm om Sly’s skelet en animaties te openen.",
                "Connect Sly 3 on Welcome to inspect Sly’s skeleton and animations."));
            return;
        }

        var session = projectSession;
        if (current != "assets") Show("assets");
        selecting = true;
        try
        {
            AssetSource.SelectedIndex = 2;
            BrowserQuery.Text = "Sly Cooper";
            gameTexturePage = 0;
        }
        finally { selecting = false; }
        UpdateLibraryLabels();
        RefreshBrowser();
        SelectWorkspaceInTree("assets");
        try
        {
            if (characterIndexes.TryGetValue(game.ManifestPath, out var index)) await index;
            await Dispatcher.Yield(DispatcherPriority.ApplicationIdle);
            if (session != projectSession || game != activeInstallation || !BrowsingOriginalCharacters || BrowserQuery.Text != "Sly Cooper")
                return;
            if (AssetTiles.Items.OfType<BrowserItem>().FirstOrDefault() is not { } sly)
            {
                Log(T("Geen lokaal Sly-model of bronrecord gevonden voor deze editie.",
                    "No local Sly model or source record was found for this edition."));
                return;
            }

            AssetTiles.SelectedItem = sly;
            if (sly.Actor is not null && characterPreviewCancellation != null)
            {
                // A first visit may replace the source row with its extracted static pose.
                await pendingCharacterPreview;
                if (session != projectSession || game != activeInstallation || !BrowsingOriginalCharacters ||
                    AssetTiles.SelectedItem is not BrowserItem currentModel ||
                    (currentModel.CatalogTarget ?? currentModel.Actor?.Identity) != sly.Actor.Identity) return;
            }
            if (rigPreview is null)
            {
                RigFlag.IsChecked = false;
                if (SceneVisual.Content?.Bounds.IsEmpty == false)
                    Log(T($"{GameLabel(game)} · Statische pose. Importeer een GLB met skelet en clips om te animeren.",
                        $"{GameLabel(game)} · Static pose. Import a skinned GLB with clips to edit animations."));
                return;
            }
            RigFlag.IsChecked = true;
            if (RigClipChoices.Items.Count > 1) RigClipChoices.SelectedIndex = 1;
            ShowRigLines(this, new RoutedEventArgs());
        }
        catch (Exception issue) { Log(issue.Message, true); }
    }

    private string GadgetRuntimeHelp()
    {
        if (!platformDeveloperMode) return "";
        using var stream = typeof(MainWindow).Assembly.GetManifestResourceStream("SlySdk.SafeHouseGadgetRuntime.cpp");
        if (stream is null) return T("De SafeHouse-broncode zit niet in deze build.", "The SafeHouse source is unavailable in this build.");
        using var reader = new StreamReader(stream);
        var source = reader.ReadToEnd();
        return T("# Jetpack-runtime", "# Jetpack runtime") + "\n\n"
            + T("Dit is de SafeHouse-koppeling in gadget.cpp. Wijzig bij een WASM-mod de vliegregels in src/main.cpp en bouw de mod. De klassieke Jetpack gebruikt JSON en de ingebouwde gedragsregels. Alleen wijzigingen aan de koppeling vereisen een nieuwe enginebuild.",
                "This is the SafeHouse adapter in gadget.cpp. For a WASM mod, edit the flight rules in src/main.cpp and build the mod. Classic Jetpack projects use JSON and built-in rules. Only changes to the adapter require an engine rebuild.")
            + "\n\n" + T("## Opstijgen en afbreken", "## Takeoff and release") + "\n" + Section(JetpackRuntimeSource.RequiredToken, "// orig: 0x0018D6F8")
            + "\n\n" + T("## Brandstof, hitte en herstel", "## Fuel, heat and recovery") + "\n"
            + Section("    for (auto& [id, state] : ab.gadgetStates)", "    if (ab.psmaShield && FPrint())")
            + "\n\n" + T("## Stuwkracht tijdens het vliegen", "## Thrust while flying") + "\n"
            + Section("void sly3::ApplyGadgetMotion(", "bool sly3::FGadgetCamera(");

        string Section(string from, string to)
        {
            var start = source.IndexOf(from, StringComparison.Ordinal);
            var end = start < 0 ? -1 : source.IndexOf(to, start, StringComparison.Ordinal);
            const string fence = "```";
            return end < 0 ? "" : $"{fence}cpp\n{source[start..end].TrimEnd()}\n{fence}";
        }
    }
}
