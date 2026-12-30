using System.Windows.Controls;
using System.Windows.Input;

namespace SlySdk.Native;

public partial class MainWindow
{
    private TreeViewItem? activeLevelScripts;
    private (string Manifest, int Record, SafeHouseWorldBridge.World Index)? originalLevelScripts;
    private TreeViewItem? loadingLevelScripts;

    private void AddLevelScriptsBranch(TreeViewItem level)
    {
        activeLevelScripts = ExplorerNode(T("Scripts", "Scripts"), "CodeIcon", "level-scripts",
            T("Toon alle originele Splice-bronnen in dit level.", "List all original Splice sources in this level."));
        level.Items.Add(activeLevelScripts);
        if (activeInstallation is { } game && activeWorld is { } world
            && originalLevelScripts is { } cached && cached.Manifest == game.ManifestPath && cached.Record == world.Record)
            FillLevelScriptsBranch(activeLevelScripts, game, world, cached.Index);
    }

    private async void OpenLevelScripts()
    {
        if (activeInstallation is not { } game || activeWorld is not { } world || activeLevelScripts is not { } branch) return;
        if (current != "scripts") Show("scripts");
        branch = activeLevelScripts ?? branch;
        if (loadingLevelScripts == branch) return;
        branch.IsExpanded = true;
        if (originalLevelScripts is { } cached && cached.Manifest == game.ManifestPath && cached.Record == world.Record)
        {
            if (branch.Items.Count == 0) FillLevelScriptsBranch(branch, game, world, cached.Index);
            return;
        }

        loadingLevelScripts = branch;
        branch.Items.Clear();
        branch.Items.Add(new TreeViewItem { Header = T("Scripts laden…", "Loading scripts…"), IsEnabled = false });
        try
        {
            var index = await Task.Run(() => SafeHouseWorldBridge.ReadWorld(game.DataDirectory, world.Record));
            if (activeInstallation != game || activeWorld != world || activeLevelScripts is not { } visible) return;
            originalLevelScripts = (game.ManifestPath, world.Record, index);
            FillLevelScriptsBranch(visible, game, world, index);
            visible.IsExpanded = true;
        }
        catch (Exception issue)
        {
            if (activeLevelScripts == branch) branch.Items.Clear();
            LogBuild(issue.Message, OutputLevel.Error);
        }
        finally { if (loadingLevelScripts == branch) loadingLevelScripts = null; }
    }

    private void FillLevelScriptsBranch(TreeViewItem branch, SafeHouseInstallations.Installation game,
        SafeHouseInstallations.World world, SafeHouseWorldBridge.World index)
    {
        var groups = index.Groups.Where(group => group.ScriptsPart.Length > 0)
            .OrderBy(group => group.DisplayName, StringComparer.CurrentCultureIgnoreCase).ToArray();
        branch.Items.Clear();
        foreach (var group in groups)
        {
            var row = ExplorerNode(group.DisplayName, "CodeIcon",
                tooltip: T($"Dubbelklik om {group.ScriptsPart} te openen.", $"Double-click to open {group.ScriptsPart}."));
            row.MouseDoubleClick += (_, e) => { e.Handled = true; OpenGroup(); };
            row.KeyDown += (_, e) =>
            {
                if (e.Key != Key.Enter) return;
                e.Handled = true;
                OpenGroup();
            };
            branch.Items.Add(row);

            void OpenGroup()
            {
                if (activeInstallation == game && activeWorld == world)
                    Try(() => OpenOriginalSplice(game, world, index, group));
            }
        }
        if (groups.Length == 0)
            branch.Items.Add(new TreeViewItem { Header = T("Geen originele scripts", "No original scripts"), IsEnabled = false });
    }
}
