using System.IO;
using Microsoft.Win32;

namespace SlySdk.Native;

public partial class MainWindow
{
    // Mixed projects retain their existing specialized exporters. A level
    // package has no executable, arbitrary files, textures or campaign edits.
    private bool ExportsDesignedLevel => HasDesignedLevel && !IsJetpackProject && !HasLuaMod
        && !HasGadgetEdits && !HasCustomGadgetEdits && !HasPlayerModelEdit && !HasVehicleAppearance
        && textureMappings.Count == 0 && worldEdits.Count == 0 && !HasSpliceEdits
        && !SafeHouseNativeWorldProject.HasSaved(project) && (PlayDesignedLevel || !SafeHouseNativeWorldProject.HasAtmosphere(project))
        && nativeWorldSession is not { Ready:true, RuntimeDirty:true };

    private string LevelExportHint => T(
        "Exporteer het level, NPC-routes en je omgeving voor PAL en USA. Open het pakket in Studio en kies Speel level.",
        "Export the level, NPC routes and your environment for PAL and USA. Open the package in Studio and choose Play level.");

    private ProjectBuildOverview DescribeLevelPackage(ProjectArchive archive)
    {
        string? issue = null;
        try { archive.BuildLevelPackage(settings.Language != "en"); }
        catch (InvalidDataException ex) { issue = ex.Message; }
        return new(".sly3mod · " + T("Speelbaar level","Playable level") + " · PAL / USA",
            "mod.json · LevelDesign.json" + (archive.Entries.ContainsKey(LevelAtmosphere.Entry) ? " · atmosphere.json" : ""),
            LevelExportHint, issue, true);
    }

    private void ExportDesignedLevel()
    {
        if (!ExportsDesignedLevel || project is not { } archive) return;
        var source = CaptureProject();
        var package = source.BuildLevelPackage(settings.Language != "en");
        var dialog = new SaveFileDialog
        {
            Filter = "SafeHouse level|*.sly3mod", Title = T("Level exporteren","Export level") + " · PAL / USA",
            DefaultExt = ".sly3mod", AddExtension = true, OverwritePrompt = true,
            FileName = SafeName(archive.Name) + ".sly3mod"
        };
        if (dialog.ShowDialog(this) != true) return;
        if (!ReferenceEquals(project,archive) || !SameWorkingCopy(source,CaptureProject()) || !ExportsDesignedLevel)
            throw new IOException(T("Project gewijzigd. Exporteer het level opnieuw.","Project changed. Export the level again."));
        package.Save(dialog.FileName);
        RecordPackageExport(dialog.FileName,archive);
        LogBuild(T("Level geëxporteerd voor PAL en USA · ","Level exported for PAL and USA · ") + dialog.FileName);
        LogBuild(ShortcutTip("Open de .sly3mod in Studio en kies Speel level (F5).",
            "Open the .sly3mod in Studio and choose Play level (F5)."));
    }

    private async Task<bool> UseNativeLevelPackage(SafeHouseInstallations.Installation game, bool hasAtmosphere)
    {
        if (hasAtmosphere)
        {
            await SafeHousePlaytest.RequireCapability(game,"--mod-level-atmosphere-support",
                "slyforge-level-atmosphere/1",T("Werk de Studio-runtime bij om dit level met water en licht te spelen.",
                    "Update the Studio runtime to play this level with water and lighting."),CancellationToken.None);
        }
        string message = T("Deze Studio-runtime ondersteunt nog geen zelfgemaakte levels.",
            "This Studio runtime does not support custom levels yet.");
        try
        {
            await SafeHousePlaytest.RequireCapability(game,"--mod-level-package-support",
                "slyforge-level-package/1",message,CancellationToken.None);
            return true;
        }
        catch (InvalidOperationException) when (!hasAtmosphere)
        {
            // Previous Studio builds support the same validated v1 map file.
            // Never hand an unrecognized option or a downloaded ZIP to them.
            await SafeHousePlaytest.RequireCapability(game,"--mod-level-design-support",
                "slyforge-level-design/1",message,CancellationToken.None);
            return false;
        }
    }
}
