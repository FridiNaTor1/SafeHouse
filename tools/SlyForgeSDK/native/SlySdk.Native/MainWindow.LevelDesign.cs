using System.IO;
using System.Text.Json.Nodes;
using System.Windows;
using Microsoft.Win32;

namespace SlySdk.Native;

public partial class MainWindow
{
    private bool HasDesignedLevel => !IsGuestProject && project?.Category == "world" &&
        project.Entries.ContainsKey(LevelDesign.Entry);

    private void UpdateLevelDesignCommands()
    {
        bool available = guestCancellation == null && !playtestRunning && !savingNativeWorld;
        NewDesignMenu.Header = NewDesignButton.Content = T("Wereld genereren…","Generate world…");
        NewDesignMenu.ToolTip = NewDesignButton.ToolTip = T("Maak eilanden, grachten of een binnenplaats. Je kunt ook met een lege kaart of water beginnen.",
            "Generate islands, canals or a courtyard. You can also start with an empty map or water.");
        EditDesignMenu.Header = EditDesignButton.Content = T("Levelontwerp openen…","Open Level Design…");
        NewDesignMenu.IsEnabled = NewDesignButton.IsEnabled = available;
        EditDesignButton.Visibility = EditDesignMenu.Visibility = HasDesignedLevel ? Visibility.Visible : Visibility.Collapsed;
        EditDesignButton.IsEnabled = EditDesignMenu.IsEnabled = available;
    }

    private LevelDesignPicker LevelTemplatePicker() => new(this,settings.Language != "en");

    private void NewDesignedLevel()
    {
        if (guestCancellation != null || savingNativeWorld || playtestRunning) return;
        var dialog = LevelTemplatePicker();
        SafeHouseInstallations.World? chosen = null;
        AddOriginalChoice(dialog, dialog.OriginalMap, world => chosen = world);
        if (dialog.ShowDialog() != true)
        {
            if (chosen != null) OpenOverhead(chosen, newProject:true);
            return;
        }
        var suggestedName = dialog.Tag switch
        {
            true => T("Mijn eiland","My island"),
            false => T("Mijn level","My level"),
            _ => dialog.TemplateName
        };
        var picker = new SaveFileDialog { Filter = "SlyForge Studio|*.slyn", DefaultExt = ".slyn",
            Title = T("Nieuw level opslaan als eigen project","Save new level as a separate project"),
            AddExtension = true, OverwritePrompt = false, FileName = suggestedName };
        while (picker.ShowDialog(this) == true)
        {
            if (Path.Exists(picker.FileName))
            {
                MessageBox.Show(this,T("Dit bestand bestaat al. Kies een nieuwe naam.","This file exists. Choose a new name."),
                    picker.Title,MessageBoxButton.OK,MessageBoxImage.Information);
                continue;
            }
            bool opened = dialog.Tag is bool water ? CreateDesignedLevel(picker.FileName,water) :
                CreateFromTemplate(picker.FileName,dialog.ChosenDesign,dialog.TemplateName);
            if (opened) EditDesignedLevel();
            return;
        }
    }

    private bool CreateDesignedLevel(string file, bool water) =>
        CreateFromTemplate(file,new LevelDesign { Base = water ? "water" : "empty" },
            water ? T("Waterlevel","Water level") : T("Lege kaart","Empty map"));

    private bool CreateFromTemplate(string file, LevelDesign template, string description)
    {
        file = Path.GetFullPath(file);
        ProjectDisk.CheckDestination(file);
        if (Path.Exists(file)) throw new IOException(T("Kies een nieuw .slyn-bestand.","Choose a new .slyn file."));
        var bytes = template.Encode();
        LevelDesign.Read(bytes,settings.Language != "en",playable:template.Spawn != null);
        var archive = ProjectArchive.Create(Path.GetFileNameWithoutExtension(file),Environment.UserName,description);
        archive.Manifest["category"] = "world";
        archive.Manifest["regions"] = new JsonArray("Europe","USA");
        archive.Entries[LevelDesign.Entry] = bytes;
        ProjectSession.Read(archive).Write(archive,"worlds",null);
        if (!ConfirmClose()) return false;
        ProjectDisk.CheckDestination(file);
        archive.SaveChecked(file,null);
        Open(file);
        return HasDesignedLevel && SameProject(projectPath,file);
    }

    private void EditDesignedLevel()
    {
        if (!HasDesignedLevel || playtestRunning || savingNativeWorld || guestCancellation != null) return;
        if (projectPath == null) { Save(false); if (projectPath == null) return; }
        if (nativeWorldSession is { Dirty:true }) throw new InvalidOperationException(
            T("Bewaar eerst de wijzigingen in de 3D-editor.","Save your 3D editor changes first."));
        var archive = project!;
        var session = projectSession;
        var path = projectPath;
        var editor = new LevelDesignWindow(this,archive.Name,settings.Language != "en",archive.Entries[LevelDesign.Entry],
            LevelAtmosphere.Read(archive),(bytes,environment) =>
        {
            if (project != archive || session != projectSession || path != projectPath || nativeWorldSession is { Dirty:true })
                throw new IOException(T("Project gewijzigd. Bewaar het level als JSON-kopie.","Project changed. Export the level as a JSON copy."));
            var prior = archive.Entries[LevelDesign.Entry];
            var priorEnvironment = LevelAtmosphere.Read(archive);
            LevelAtmosphere.Store(archive,environment);
            archive.Entries[LevelDesign.Entry] = bytes;
            try { WriteProject(path,false); }
            catch
            {
                archive.Entries[LevelDesign.Entry] = prior;
                LevelAtmosphere.Store(archive,priorEnvironment);
                throw;
            }
        });
        SafeHouseInstallations.World? chosen = null;
        editor.PreviewGame = SafeHouseInstallations.ForPlaytest(["Europe","USA"],activeInstallation,installedGames,true);
        AddOriginalChoice(editor, editor.OriginalMap, world => chosen = world);
        editor.PlayInside = async host =>
        {
            if (activeInstallation == null) throw new InvalidOperationException(ChooseGameFilesTip);
            if (project != archive || session != projectSession || path != projectPath)
                throw new InvalidOperationException(T("Het geopende project is gewijzigd.", "The open project changed."));
            launchDesignedLevel = true;
            try
            {
                var action = DescribePlaytestAction();
                if (!action.Enabled) throw new InvalidOperationException(action.ToolTip);
                await PlaytestAsync(inEditor: host);
            }
            finally { launchDesignedLevel = false; UpdatePlaytestControls(); }
        };
        editor.ShowDialog();
        if (chosen != null) OpenOverhead(chosen, newProject:true);
        else if (editor.TestRequested)
        {
            launchDesignedLevel=true;
            try { Run("playtest"); }
            finally { launchDesignedLevel=false; }
        }
    }
}
