using System.IO;
using System.Text.Json;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Threading;
using ModLibraryGame = SlySdk.Native.SafeHouseInstallations.Installation;

namespace SlySdk.Native;

public partial class MainWindow
{
    // This test must never consult the machine's installed profile or launcher.
    private async Task SmokeModLibraryLocations(string output)
    {
        string root = Directory.CreateDirectory(Path.Combine(Path.GetFullPath(output),
            "library-" + Guid.NewGuid().ToString("N"))).FullName;
        var passed = new List<string>();
        void Require(bool ok, string step)
        {
            if (!ok) throw new InvalidDataException("Mod library: " + step);
            passed.Add(step);
        }
        static string Folder(params string[] parts) => Directory.CreateDirectory(Path.Combine(parts)).FullName;
        static ModLibraryGame GameAt(string dir, string region, string? settings = null) =>
            new(Path.Combine(dir, "extraction_manifest.json"), dir, region, null, [], settings);
        static void Configure(string profile, object config) =>
            File.WriteAllBytes(Path.Combine(Folder(profile, "config"), "launcher.json"), JsonSerializer.SerializeToUtf8Bytes(config));
        static void Sample(string folder, string id, bool disabled = false, string game = "sly3")
        {
            var dir = Folder(folder, "Packages", id + (disabled ? ".disabled" : ""));
            File.WriteAllBytes(Path.Combine(dir, "mod.json"), JsonSerializer.SerializeToUtf8Bytes(new
            {
                format = "safehouse-mod", format_version = 1, game, id, name = "Test · " + id, version = "1.0"
            }));
        }
        string[] State() => Directory.EnumerateFileSystemEntries(root, "*", SearchOption.AllDirectories)
            .Select(f => Directory.Exists(f) ? f : f + " " + Convert.ToHexString(File.ReadAllBytes(f)))
            .Order(StringComparer.Ordinal).ToArray();

        string local = Folder(root, "Local");
        string profile = Folder(local, "SafeHouse");
        string settings = Path.Combine(Folder(profile, "user", "sly3"), "Settings.ini");
        File.WriteAllText(settings, "[Test]");
        var pal = GameAt(Folder(profile, "installations", "sly3-pal"), "Europe", settings);
        string installed = Path.Combine(profile, "user", "sly3", "Mods");
        var sources = new ModLibrarySources(pal, [pal], null, null, local);
        Require(sources.Find("Europe", null).Missing == installed && !Directory.Exists(installed), "missing stays missing");
        Folder(installed);
        Require(sources.Find("Europe", null).Folder == installed, "installed empty folder");
        Sample(installed, "test-one");
        Sample(installed, "test-two", true);
        Sample(installed, "test-three");
        Sample(installed, "test-four");
        Sample(installed, "wrong-game", game: "sly2");
        File.WriteAllText(Path.Combine(Folder(installed, ".slyforge", "grants"), "untouched.json"), "{}");

        string portable = Folder(root, "Portable");
        File.WriteAllText(Path.Combine(portable, "portable.txt"), "");
        foreach (var exe in new[] { "SafeHouse.exe", "Sly3-Release.exe" })
            File.WriteAllText(Path.Combine(Folder(portable, "bin"), exe), "");
        var studio = Folder(portable, "bin", "SlyForge");
        Require(SafeHouseInstallations.PairedStudioRoot(studio) == null, "portable launcher alone never moves Studio settings");
        File.WriteAllText(Path.Combine(studio, "portable.studio"), "");
        Require(SafeHouseInstallations.PairedStudioRoot(studio + Path.DirectorySeparatorChar) == portable,
            "portable Studio owns an explicit profile");
        var usa = GameAt(Folder(portable, "data", "installations", "sly3-usa"), "USA", settings);
        var other = Path.Combine(portable, "data", "user", "sly3", "Mods");
        var both = sources with { Games = [pal, usa] };
        Require(both.Find("USA", null).Missing == other && !Directory.Exists(other), "no silent profile switch");
        Folder(other);
        Require(both.Find("USA", null) is { Folder: { } path, Choices.Length: 2 } && path == other, "portable wins over shared settings");
        Require(both.Find("Europe", null).Folder == installed, "selected PAL");
        var paired = sources with { PairedRoot = portable };
        Require(paired.Find("Europe", null) is { Folder: { } folder, Choices.Length: 1 } && folder == other,
            "paired library ignores Settings.ini and the shared installation");
        Require(paired.Find("Europe", installed).Folder == installed, "manual library still works in portable Studio");
        var ambiguous = both with { Selected = null, Games = [], LinkedRuntime = Path.Combine(portable, "bin", "Sly3-Release.exe") };
        // With two unassociated profiles and no game, do not infer ownership by mod count.
        ambiguous = ambiguous with { LinkedRuntime = null, LinkedManifest = usa.ManifestPath };
        Require(ambiguous.Find("Europe", null) is { Folder: null, Choices.Length: 2 }, "ambiguous profiles");
        var manual = Folder(root, "Manual");
        Require(both.Find("USA", manual).Folder == manual, "explicit folder");
        Require(both.Find("Europe", Path.Combine(root, "missing")).Folder == null, "lost manual folder");
        Require(both.Find("Europe", Path.Combine(installed, "Packages")).Folder == null, "packages is not a library root");
        Require(both.Find("Europe", Path.Combine(root, "Manual", "..", "Manual")).Folder == null, "alias rejected");

        var customLocal = Folder(root, "Separate");
        var customProfile = Folder(customLocal, "SafeHouse");
        var custom = Folder(root, "Shared saves");
        var externalMods = Folder(custom, "sly3", "Mods");
        var externalGame = GameAt(Folder(root, "Other games", "sly3-pal"), "Europe");
        var customSources = new ModLibrarySources(externalGame, [externalGame], null, null, customLocal);
        Folder(customLocal, "ProjectCane", "user", "sly3", "Mods");
        Configure(customProfile, new { user_dir = custom, install_paths = new { sly3 = new[] { externalGame.DataDirectory } } });
        Require(customSources.Find("Europe", null).Folder == externalMods, "custom save root with remembered installation");
        Configure(customProfile, new { user_dir = custom, install_dir = Path.GetDirectoryName(externalGame.DataDirectory) });
        Require(customSources.Find("Europe", null).Folder == externalMods, "custom install and user directories");
        Configure(customProfile, new { user_dir = Path.Combine(root, "Offline"), install_dir = Path.GetDirectoryName(externalGame.DataDirectory) });
        string fallback = Folder(customProfile, "user", "sly3", "Mods");
        Require(customSources.Find("Europe", null).Folder == fallback, "offline drive follows launcher fallback");

        var baseline = State();
        var inventory = GuestLibrary.StudioInventory(installed);
        Require(inventory is { Guests.Length: 0, Classic.Length: 4 } && inventory.Classic.Count(m => m.Disabled) == 1,
            "four classic mods, no grants or foreign packages");
        foreach (bool nl in new[] { true, false })
        {
            var dialog = new GuestLibraryWindow(this, (dutch, english) => nl ? dutch : english, "Europe", sources: nl ? both : ambiguous)
                { Width = 680, Height = 460, FontSize = 15, ShowActivated = false };
            async Task Ready()
            {
                await Dispatcher.Yield(DispatcherPriority.ApplicationIdle);
                var until = DateTime.UtcNow.AddSeconds(12);
                while (!dialog.Surface.IsEnabled && DateTime.UtcNow < until) await Task.Delay(20);
                dialog.UpdateLayout();
                if (!dialog.Surface.IsEnabled) throw new TimeoutException("Profile discovery");
            }
            try
            {
                dialog.Show();
                await Ready();
                if (nl)
                {
                    Require(dialog.Folder == installed && dialog.ManualFolder == null && dialog.Installed.Items.Count == 4 &&
                        dialog.FolderPath.Text.Contains(installed) && !dialog.Grant.IsVisible && !dialog.Launch.IsEnabled,
                        "automatic installed inventory");
                    await CaptureLibraryWindow(dialog, output, "library-detected-compact-nl");
                    dialog.Region.SelectedIndex = 1;
                    await Ready();
                    Require(dialog.Folder == other && dialog.Installed.Items.Count == 0 && dialog.ManualFolder == null,
                        "region uses empty portable folder");
                    await CaptureLibraryWindow(dialog, output, "library-empty-compact-nl");
                }
                else
                {
                    Require(dialog.Folder == null && !dialog.Add.IsEnabled && !dialog.Launch.IsEnabled &&
                        dialog.IntroText.Text.Contains(installed) && dialog.IntroText.Text.Contains(other), "ambiguous choices visible");
                    await CaptureLibraryWindow(dialog, output, "library-ambiguous-compact-en");
                }
                await dialog.LoadFolder(manual);
                dialog.Region.SelectedIndex = nl ? 0 : 1;
                dialog.Refresh.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
                await Ready();
                Require(dialog.Folder == manual && dialog.ManualFolder == manual, "manual survives region and refresh");
            }
            finally { dialog.Close(); }
        }
        Require(State().SequenceEqual(baseline), "profiles, approvals and settings unchanged");
        File.WriteAllLines(Path.Combine(output, "mod-library-locations-pass.txt"), passed);
    }
}
