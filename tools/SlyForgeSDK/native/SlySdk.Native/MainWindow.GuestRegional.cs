using System.IO;
using System.Windows;
using System.Windows.Controls;
using Game = SlySdk.Native.SafeHouseInstallations.Installation;
using World = SlySdk.Native.SafeHouseInstallations.World;
using Regional = SlySdk.Native.GuestRegionalWorkflow;

namespace SlySdk.Native;

public partial class MainWindow
{
    private bool preparingGuestEdition;
    private bool GuestEditionBusy => guestCancellation != null || buildingWorldMod || savingNativeWorld ||
        playtestRunning || preparingEditorPlay || EditorGame.IsPlaying || actorEditorBusy || liveTest != null ||
        diskConflict || nativeWorldSession is { Ready:false };
    private static string EditionLabel(Game game) => game.Region == "Europe" ? "PAL" : game.Region;
    private string GuestMissingLevelMessage(string missing) => T(
        $"Bewaar de ontbrekende levels voor beide edities. Kies in de Projectverkenner met de rechtermuisknop een level. Nog nodig · {missing}",
        $"Save the missing levels for both editions. Right-click a level in Project Explorer. Still needed · {missing}");

    // F5 saves the current edit before checking the final set of levels.
    private bool GuestPlayableAfterSave(Game game) => GuestEditionMatches(project!,game) ||
        (nativeWorldSession is { Ready:true, RuntimeDirty:true } view && view.Game == game &&
         Regional.CanEdit(project!,game));

    private void AddGuestRegionalActions(ContextMenu menu, Game game, World world, bool editable, bool hasSource)
    {
        if (project is not { } archive || !Regional.CanEdit(archive,game)) return;
        var editions = installedGames.Where(g => g.Region == (game.Region == "Europe" ? "USA" : "Europe")).Take(2).ToArray();
        var target = editions.Length == 1 ? editions[0] : null;
        var other = target == null ? null : Regional.Counterpart(target,world);
        var label = game.Region == "Europe" ? "USA" : "PAL";
        bool paired = archive.Regions.Count == 2;
        if (!hasSource && !paired) return;
        bool occupied = target != null && other != null && Regional.Occupied(archive,target,other);
        var enabled = !preparingGuestEdition && !GuestEditionBusy && target != null && other != null;
        string why = target == null ? T($"Koppel één {label}-installatie op Start.", $"Connect one {label} installation on Start.")
            : other == null ? GuestRegionalReplay.Describe("world", settings.Language == "en")
            : T("Wacht tot de editor vrij is en los eventuele bestandsconflicten op.",
                "Wait for the editor and resolve any file conflicts.");
        void Start(bool transfer)
        {
            if (target != null && project == archive && activeInstallation == game)
                _ = EditGuestEdition(game,world,target,transfer);
        }
        AddExplorerAction(menu, occupied ? T($"Open {label}-bewerking", $"Open {label} edits") :
            T($"Bewerk {label} apart…", $"Edit {label} separately…"), "WorldIcon", () => Start(false),
            enabled && editable, editable ? why : T("De 3D-editor ontbreekt.", "The 3D editor is unavailable."));
        if (hasSource)
            AddExplorerAction(menu, T($"Zet verplaatsing over naar {label}…", $"Transfer move to {label}…"),
                "ViewportIcon", () => Start(true), enabled && !occupied,
                occupied ? GuestRegionalReplay.Describe("occupied",settings.Language == "en") : why);
    }

    private sealed record MoveReview(Game Source, World Level, Game Target);

    // Offer only the existing manual review, never a new destination or a file path.
    // Adding a region to a single-edition C++ project needs a separate manual decision.
    private IEnumerable<MoveReview> AssistantMoveReviews(GuestLevelBudget used)
    {
        if (AssistantScope != this || !AiCanStart || activeInstallation is not { } source ||
            guestWorkspace == null || project is not { } archive || !IsGuestProject ||
            !used.Fits || used.Count is 0 or >= GuestLevelParts.MaxCount ||
            archive.Regions.Count != 2 || !Regional.CanEdit(archive,source)) yield break;
        var matches = installedGames.Where(g => g.Region == (source.Region == "Europe" ? "USA" : "Europe")).Take(2).ToArray();
        if (matches.Length != 1 || !Regional.CanEdit(archive,matches[0])) yield break;
        var target = matches[0];
        foreach (var level in source.Worlds)
        {
            var bytes = GuestRegionalReplay.CandidateBytes(archive,source,level);
            if (bytes >= 2 && used.Bytes + bytes <= GuestLevelParts.MaxTotalBytes &&
                Regional.Counterpart(target,level) == level && !Regional.Occupied(archive,target,level))
                yield return new(source,level,target);
        }
    }

    private async Task EditGuestEdition(Game game, World world, Game target, bool transfer)
    {
        if (preparingGuestEdition || GuestEditionBusy || activeInstallation != game ||
            project is not { } archive || guestWorkspace is not { } workspace || !IsGuestProject ||
            Regional.Counterpart(target,world) is not { } destination) return;
        preparingGuestEdition = true;
        try
        {
            var id = projectSession;
            var view = nativeWorldSession;
            var selectedWorld = activeWorld;
            bool SameSelection() => !GuestEditionBusy && id == projectSession && project == archive &&
                guestWorkspace == workspace && activeInstallation == game && installedGames.Contains(target) &&
                nativeWorldSession == view && activeWorld == selectedWorld;
            var from = EditionLabel(game);
            var to = EditionLabel(target);
            bool extend = !Regional.CanEdit(archive,target);
            var prompt = transfer
                ? T($"Controleer de opgeslagen verplaatsing in {world.Code} ({from}) en voeg die toe aan {to} als de oorspronkelijke objecten in beide edities overeenkomen. Bestaande bewerkingen blijven behouden.",
                    $"Check the saved move in {world.Code} ({from}). Add it to {to} only if the original objects match in both editions. Existing edits are kept.")
                : T($"Open {world.Code} voor {to} in hetzelfde project. Elke editie houdt haar eigen levelbewerkingen.",
                    $"Open {world.Code} for {to} in the same project. Each edition keeps its own level edits.");
            if (extend)
                prompt += "\n\n" + T($"Dit project is nu alleen voor {from}. Bevestig dat je C++-code en andere bestanden ook geschikt zijn voor {to}. Je voegt daarmee {to} toe als projecteditie.",
                    $"This is a {from}-only project. Confirm that your C++ code and other files also support {to}. This adds {to} as a project edition.");
            prompt += "\n\n" + T("Studio bewaart eerst je werk. Met één opgeslagen levelversie blijft het pakket beperkt tot die editie.",
                "Studio saves your work first. With only one saved level version the package stays limited to that edition.");
            if (MessageBox.Show(this,prompt,"SlyForge",MessageBoxButton.OKCancel,MessageBoxImage.Question,
                MessageBoxResult.Cancel) != MessageBoxResult.OK || !SameSelection()) return;
            workspace.CheckDisk();
            SyncNativeAtmosphere();
            if (view is { Dirty:true } && !await SaveNativeWorldEdits()) return;
            if (!SameSelection() || view is { Dirty:true } || !CanCloseNativeWorld()) return;
            if (modified) WriteProject(workspace.FileName,false);
            if (!SameSelection() || view is { Dirty:true }) return;
            var before = CaptureProject();
            var revision = guestRevision;
            var result = await Task.Run(() =>
            {
                var plan = Regional.Prepare(before,game,world,target,transfer,extend,out var reason);
                return (plan,reason);
            });
            if (!SameSelection() || revision != guestRevision || view is { Dirty:true } ||
                !SameWorkingCopy(before,CaptureProject()))
                throw new InvalidOperationException(T("Het project of de selectie is gewijzigd. Probeer opnieuw.",
                    "The project or selection changed. Try again."));
            workspace.CheckDisk();
            if (result.plan is not { } plan)
            {
                var explanation = GuestRegionalReplay.Describe(result.reason, settings.Language == "en");
                LogBuild(explanation,OutputLevel.Warning);
                MessageBox.Show(this,explanation,"SlyForge",MessageBoxButton.OK,MessageBoxImage.Information);
                return;
            }
            if (!Regional.Apply(archive,plan))
                throw new InvalidOperationException(GuestRegionalReplay.Describe("occupied",settings.Language == "en"));
            if (plan.Extend || transfer)
            {
                modified = true;
                WriteProject(workspace.FileName,false);
                UpdatePlaytestControls();
                RefreshProjectOverview();
            }
            if (transfer)
            {
                UpdateTree();
                LogBuild(T($"Verplaatsing opgeslagen · {world.Code} · {from} → {to}. Open de {to}-bewerking om ze te controleren.",
                    $"Move saved · {world.Code} · {from} → {to}. Open the {to} edits to review them."));
                return;
            }
            // This changes only the current editing context, never the default
            // installation saved in the user's preferences.
            if (!SameSelection() || view is { Dirty:true }) return;
            ResetWorldSelection();
            activeInstallation = target;
            indexedTextureDirectory = null;
            UpdateInstallationControls();
            UpdateTree();
            Show("worlds");
            RefreshBrowser();
            OpenWorldSelection(destination,preferEditor:true);
        }
        catch (Exception issue) { LogBuild(issue.Message,OutputLevel.Error); }
        finally { preparingGuestEdition = false; }
    }
}
