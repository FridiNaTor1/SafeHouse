using System.IO;
using System.Windows;

namespace SlySdk.Native;

public partial class MainWindow
{
    private bool checkingSplice;
    private bool HasSpliceEdits => project is { } archive && SafeHouseSpliceScripts.Changed(archive).Length > 0;
    private bool IsSpliceDocument => !CodeEditor.IsReadOnly && sourcePath is { } path && SafeHouseSpliceScripts.IsSource(path);

    private void UpdateSpliceGroupControl()
    {
        WorldOpenSplice.Content = T("Open Splice-bron", "Open Splice source");
        WorldOpenSplice.IsEnabled = activeInstallation is not null && activeWorld is not null && openWorld is not null
            && WorldGroups.SelectedItem is SafeHouseWorldBridge.Group { ScriptsPart.Length: > 0 };
        WorldOpenSplice.ToolTip = WorldOpenSplice.IsEnabled
            ? T("Open een bewerkbare projectkopie van het originele script van deze groep.",
                "Open an editable project copy of this group's original script.")
            : T("Selecteer een wereldgroep met een eigen Splice-bron.", "Select a world group with its own Splice source.");
    }

    private void OpenWorldSplice(object sender, RoutedEventArgs e) => Try(OpenSelectedWorldSplice);

    private void OpenSelectedWorldSplice()
    {
        if (activeInstallation is not { } game || activeWorld is not { } world || openWorld is not { } index
            || WorldGroups.SelectedItem is not SafeHouseWorldBridge.Group { ScriptsPart.Length: > 0 } group) return;
        OpenOriginalSplice(game, world, index, group);
    }

    private void OpenOriginalSplice(SafeHouseInstallations.Installation game, SafeHouseInstallations.World world,
        SafeHouseWorldBridge.World index, SafeHouseWorldBridge.Group group)
    {
        EnsureAssetProject();
        CheckWorldEditRegion(game);
        var archive = project!;
        var count = archive.Entries.Count;
        var path = SafeHouseSpliceScripts.Import(archive, game, world, index, group, SafeName(group.DisplayName));
        if (archive.Entries.Count != count) modified = true;
        UpdateTree();
        OpenText(path);
        Log(T($"Splice-projectkopie geopend · {world.Code} · {group.DisplayName}", $"Splice project copy opened · {world.Code} · {group.DisplayName}"));
    }

    private void UpdateSpliceEditorControl()
    {
        RefreshSpliceContext();
        UpdateSpliceCppAction();
        SpliceCheckButton.Content = checkingSplice
            ? T("Splice controleren…", "Checking Splice…") : T("Controleer Splice", "Check Splice");
        SpliceCheckButton.ToolTip = T("Laat de gekoppelde SafeHouse-editor dit originele script controleren.",
            "Use the linked SafeHouse editor to validate this original script.");
        SpliceCheckButton.Visibility = IsSpliceDocument ? Visibility.Visible : Visibility.Collapsed;
        SpliceCheckButton.IsEnabled = IsSpliceDocument && !checkingSplice;
    }

    private async void CheckWorldSplice(object sender, RoutedEventArgs e) => await ValidateCurrentSplice();

    private async Task ValidateCurrentSplice()
    {
        if (checkingSplice || !IsSpliceDocument || project is not { } archive || sourcePath is not { } path) return;
        var session = projectSession;
        checkingSplice = true;
        UpdateSpliceEditorControl();
        try
        {
            var origin = SafeHouseSpliceScripts.Origins(archive).SingleOrDefault(item => item.SourcePath == path)
                ?? throw new InvalidDataException(T("Open deze bron vanuit de originele wereldgroep.",
                    "Open this source from its original world group."));
            if (activeInstallation is not { } game || game.Region != origin.Region)
                throw new InvalidOperationException(T("Selecteer op Start eerst de bijbehorende SafeHouse-editie.",
                    "Select this script's SafeHouse edition on Welcome first."));
            var draft = new SafeHouseSpliceScripts.Draft(origin, archive.ReadText(path));
            LogBuild(T($"Native Splice-controle · {path}", $"Native Splice check · {path}"));
            var (_, problems) = await Task.Run(() => SafeHouseSpliceScripts.Check(game, [draft]));
            if (session != projectSession) return;
            if (archive.ReadText(path) != draft.Source)
            {
                LogBuild(T("De Splice-bron is gewijzigd tijdens de controle. Controleer de nieuwe versie.",
                    "The Splice source changed during validation. Check the new version."), OutputLevel.Warning);
                return;
            }
            foreach (var problem in problems)
                OutputPane.Append(problem.Message, problem.Error ? OutputLevel.Error : OutputLevel.Warning, true,
                    problem.Line > 0 ? new OutputLocation(problem.SourcePath, problem.Line, session) : null);
            LogBuild(!problems.Any(problem => problem.Error)
                ? T("SafeHouse heeft de Splice-syntaxis gecontroleerd.", "SafeHouse validated the Splice syntax.")
                : T("Splice-controle mislukt. Bekijk de fouten in het buildlog.", "Splice validation failed. See the Build Log."),
                problems.Any(problem => problem.Error) ? OutputLevel.Error : OutputLevel.Info);
        }
        catch (Exception issue)
        {
            if (session == projectSession) LogBuild(issue.Message, OutputLevel.Error);
        }
        finally
        {
            checkingSplice = false;
            UpdateSpliceEditorControl();
        }
    }
}
