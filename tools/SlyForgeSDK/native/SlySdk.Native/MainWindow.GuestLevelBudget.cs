namespace SlySdk.Native;

public partial class MainWindow
{
    internal object? AssistantLevelBudget()
    {
        if (AssistantScope != this || project == null || !GuestWorkspace.IsGuest(project)) return null;
        var used = GuestLevelBudget.Read(project);
        return used.Report(nativeWorldSession is { Ready: true, RuntimeDirty: true },
            AssistantMoveReviews(used).Select(x => new { world=x.Level.Code, from=EditionLabel(x.Source), to=EditionLabel(x.Target) }).ToArray());
    }

    private string LevelBudgetSummary(GuestLevelBudget used)
    {
        // A single extra byte already blocks export. Round up so an oversize part
        // never looks as if it fits exactly.
        static string Size(long bytes, int unit) => (Math.Ceiling(bytes * 100d / unit) / 100d).ToString("0.##");
        var summary = T("Opgeslagen levelbestanden", "Saved level files") +
            $" · {used.Count}/{GuestLevelParts.MaxCount} (PAL {used.Pal} · USA {used.Usa})" +
            $" · {Size(used.Bytes,1048576)}/{GuestLevelParts.MaxTotalMiB} MiB";
        return summary + "\n" + T("Grootste Objects.bin", "Largest Objects.bin") +
            $" · {Size(used.LargestObject,1048576)}/{GuestLevelParts.MaxBytes / 1048576} MiB" +
            (used.LargestTable == 0 ? "" : $" · Groups.bin {Size(used.LargestTable,1024)}/{GuestLevelParts.TableBytes / 1024} KiB");
    }

    private string LevelBudgetAdvice(GuestLevelBudget used)
    {
        if (used.Truncated) return T("Een levelbestand is onvolledig. Heropen het level in de kaarteditor en bewaar het opnieuw.",
            "A level file is incomplete. Reopen the level in the map editor and save it again.");
        if (used.OversizedObject || used.OversizedTable)
            return (used.OversizedObject ? "Objects.bin" : "Groups.bin") +
                T(" is te groot. Controleer de originele groep en verminder nieuwe plaatsingen in die groep.",
                  " is too large. Check the original group and reduce new placements in that group.");
        return T("Verdeel de levels over meerdere mods. Houd PAL en USA voor elk level samen.",
            "Split the levels across mods. Keep PAL and USA for each level together.");
    }
}
