using Microsoft.Win32;
using System.IO;
using System.Text.Json.Nodes;
using System.Windows;
using Game = SlySdk.Native.SafeHouseInstallations.Installation;
using World = SlySdk.Native.SafeHouseInstallations.World;

namespace SlySdk.Native;

public partial class MainWindow
{
    private bool CanCopyGuestLevel => project != null && !IsGuestProject && activeInstallation is { } game &&
        (SafeHouseNativeWorldProject.Count(project, game) > 0 ||
            nativeWorldSession is { Ready: true, RuntimeDirty: true } pending && pending.Game.Region == game.Region);

    private bool HasUnsupportedGuestChanges => HasPortablePlaytestChanges || worldEdits.Count > 0 || HasSpliceEdits;
    private string UnsupportedGuestChanges => T(
        "Dit C++-project kan objecten uit de 3D-editor verpakken. Bewaar Lua, Splice, verplaatsingen uit de objectlijst en klassieke vervangingen in een apart project.",
        "C++ projects can package 3D editor object changes. Keep Lua, Splice, moves queued in the object list and classic replacements in a separate project.");
    private string GuestLevelTestHint => ShortcutTip(
        "Gebruik F5 om de mod in het bewerkte level te testen. De Testwereld heeft een lege vloer.",
        "Use F5 to test the mod in the edited level. Test World has a blank floor.");

    // A project may target both editions. A saved Objects.bin belongs to exactly one.
    private static bool GuestLevelObjectPath(string name) =>
        name.StartsWith("editor/native-worlds/", StringComparison.Ordinal) &&
        name.Contains("/files/Worlds/", StringComparison.Ordinal) && name.EndsWith("/Objects.bin", StringComparison.Ordinal);

    private static IReadOnlyList<string> GuestEditions(ProjectArchive archive)
    {
        if (!SafeHouseNativeWorldProject.HasSaved(archive)) return archive.Regions;
        if (GuestLevelParts.MissingLevels(archive).Length != 0) return [];
        return archive.Regions.Where(region => archive.Entries.Keys.Any(path => GuestLevelObjectPath(path) &&
            path.StartsWith($"editor/native-worlds/{region}/", StringComparison.Ordinal))).ToArray();
    }

    private static bool GuestEditionMatches(ProjectArchive archive, Game game) => GuestEditions(archive).Contains(game.Region);

    private Game? ProjectInstallation(ProjectArchive archive, Game? selected)
    {
        bool guest = GuestWorkspace.IsGuest(archive);
        // A saved level and its original files must stay together, even if a different runtime is available.
        if (!guest && archive.Regions.Count > 1 && (SafeHouseNativeWorldProject.HasSaved(archive) ||
            SafeHouseNativeWorldProject.HasAtmosphere(archive) || worldEdits.Count > 0 || HasSpliceEdits)) return selected;
        return SafeHouseInstallations.ForPlaytest(guest ? GuestEditions(archive) : archive.Regions,
            selected, installedGames, guest || HasDesignedLevel);
    }

    private static string CreateGuestStarter(string file, string author)
    {
        var starter = GuestWorkspace.CreateStarter(Path.GetFileNameWithoutExtension(file), author: author);
        return GuestWorkspace.CreateRecovered(starter, file);
    }

    private async Task NewGuestLevelCopy()
    {
        if (!CanCopyGuestLevel || activeInstallation is not { } game || project is not { } original ||
            savingNativeWorld || playtestRunning) return;
        try
        {
            if (nativeWorldSession is { Ready: true, Dirty: true } && !await SaveNativeWorldEdits()) return;
            if (project != original || activeInstallation != game || !CanCopyGuestLevel) return;
            var picker = new SaveFileDialog
            {
                Title = T("Nieuwe C++-mod in een eigen submap", "New C++ mod in its own subfolder"),
                Filter = "SlyForge C++|*.slyn", DefaultExt = ".slyn", FileName = SafeName(original.Name) + " C++.slyn",
                OverwritePrompt = false // The chosen name becomes a new directory. No existing file is replaced.
            };
            if (picker.ShowDialog(this) != true) return;
            var name = Path.GetFileNameWithoutExtension(picker.FileName);
            var folder = Path.Combine(Path.GetDirectoryName(picker.FileName)!, name);
            var file = Path.Combine(folder, name + ".slyn");
            if (Directory.Exists(folder) || File.Exists(folder))
                throw new IOException(T("De projectmap bestaat al. Kies een nieuwe naam.",
                    "The project folder already exists. Choose a new name."));
            var scope = T($"Kopieer alleen de 3D-levelwijzigingen en groepen voor {GameLabel(game)} naar een nieuw C++-project. Andere bestanden en scripts blijven in het huidige project.",
                $"Copy only 3D level edits and groups for {GameLabel(game)} to a new C++ project. Other files and scripts stay in the current project.");
            if (MessageBox.Show(this, $"{scope}\n\n{file}", "SlyForge", MessageBoxButton.OKCancel,
                    MessageBoxImage.Question) != MessageBoxResult.OK || !ConfirmClose()) return;
            Open(CreateGuestLevelCopy(original, game, file));
            LogBuild(GuestLevelTestHint);
        }
        catch (Exception issue) { LogBuild(issue.Message, OutputLevel.Error); }
    }

    private static string CreateGuestLevelCopy(ProjectArchive source, Game game, string file)
    {
        if (GuestWorkspace.IsGuest(source) || SafeHouseNativeWorldProject.Read(source, game).Length == 0)
            throw new InvalidDataException("Save a 3D editor object edit in a level project for this edition first.");
        var copy = GuestWorkspace.CreateStarter(Path.GetFileNameWithoutExtension(file), author: source.Author);
        copy.Manifest["regions"] = new JsonArray(game.Region);
        var entries = source.Entries.Where(entry =>
            entry.Key.StartsWith($"editor/native-worlds/{game.Region}/", StringComparison.Ordinal) ||
            entry.Key.StartsWith($"editor/native-prefabs/{game.Region}/", StringComparison.Ordinal));
        copy.ReplaceEntries("editor/", entries.ToDictionary(pair => pair.Key, pair => pair.Value, StringComparer.Ordinal));

        // Check the export contract before creating any files. Keep the original and its project identity intact.
        var metadata = JsonNode.Parse(copy.ReadText(GuestWorkspace.Manifest))!.AsObject();
        GuestLevelParts.Collect(copy, metadata);
        GuestLevelParts.Parse(metadata, [game.Region]);
        return GuestWorkspace.CreateRecovered(copy, file);
    }

    private Task RequireGuestLevelRuntime(Game game, bool dual = false) => dual
        ? SafeHousePlaytest.RequireCapability(game, "--guest-dual-level-support", "slyforge-guest-dual-level/1",
            T("Deze mod bevat aparte levelgegevens voor PAL en USA. Werk SafeHouse bij voor je de mod test.",
                "This mod contains distinct PAL and USA level data. Update SafeHouse before testing it."), CancellationToken.None)
        : SafeHousePlaytest.RequireCapability(game, "--guest-level-support", "slyforge-guest-level/1",
            T("Werk de runtime bij om C++ en levelwijzigingen samen te testen.",
                "Update the runtime to test C++ and level edits together."), CancellationToken.None);

    private static World GuestLevelWorld(Game game, IEnumerable<GuestLevelParts.Part> patches, World? preferred,
        IEnumerable<int>? atmosphereRecords = null)
    {
        var levels = patches.Select(part => part.Record).Concat(atmosphereRecords ?? []).Distinct().Order().ToArray();
        if (preferred is not null && levels.Contains(preferred.Record)) return preferred;
        return game.Worlds.FirstOrDefault(w => levels.Contains(w.Record) && w.Code is not ("dvd_menu" or "sampler_menu"))
            ?? throw new InvalidDataException("The selected game installation is missing the edited level.");
    }
}
