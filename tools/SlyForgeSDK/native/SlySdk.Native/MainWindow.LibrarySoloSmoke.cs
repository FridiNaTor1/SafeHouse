using System.IO;
using System.Windows;
using System.Windows.Controls;

namespace SlySdk.Native;

public partial class MainWindow
{
    // Use a pre-approved disposable test library. This route never enables a mod.
    private async Task SmokeSoloLibrary(string output, string root, string id)
    {
        if (!IsSmokeTest() || !Environment.GetCommandLineArgs().Contains("--smoke-game-profile"))
            throw new InvalidOperationException("Use an isolated test profile.");
        bool usa = Environment.GetCommandLineArgs().Contains("--usa");
        string region = usa ? "USA" : "Europe";
        var before = GuestLibrary.List(root).Single(m => m.Id == id && m.ActiveRegions.Contains(region));
        if (!GuestLibrary.SupportsSolo(before,region)) throw new InvalidDataException("This sample requires a dedicated world.");
        Run(usa ? "language-en" : "language-nl");
        var library = new GuestLibraryWindow(this, T, region);
        Exception? error = null;
        library.Loaded += async (_,_) =>
        {
            try
            {
                await library.LoadFolder(root);
                for (int i = 0; i < library.Installed.Items.Count; i++)
                {
                    library.Installed.SelectedIndex = i;
                    if (library.Identity.Text.StartsWith(id + " ", StringComparison.Ordinal)) break;
                }
                if (!library.Identity.Text.StartsWith(id + " ", StringComparison.Ordinal) ||
                    !library.Solo.IsVisible || !library.Solo.IsEnabled || library.TargetRegion != region)
                    throw new InvalidOperationException($"Missing single-mod launch for {id}: {library.Feedback.Text}");
                await CaptureLibraryWindow(library, output, "selected");
                library.Width = 680;
                library.Height = 460;
                await CaptureLibraryWindow(library, output, "compact");
                library.Solo.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
                if (library.IsVisible) throw new InvalidOperationException("Solo button did not close the library.");
            }
            catch (Exception issue) { error = issue; library.Close(); }
        };
        bool launch = library.ShowDialog() == true;
        if (error != null) throw error;
        if (!launch || library.SoloRequested?.Digest != before.Digest || library.SelectedVehicle != null)
            throw new InvalidOperationException("Unexpected launch request.");
        var game = Path.GetFullPath(Path.Combine(output,"game"));
        Directory.CreateDirectory(game);
        await StartLibraryPlaytest(root, region, game, solo: library.SoloRequested);
        var args = File.ReadAllLines(Path.Combine(game,"arguments.txt"));
        var log = File.ReadAllText(Path.Combine(game,"game.log"));
        if (!args.Contains("--guest-required") || !args.Contains(id) || args.Contains(root) ||
            !args.Contains("--mod-test-world") || !args.Contains("--no-mod-packages") ||
            !log.Contains("sly-runtime: released " + id) || log.Contains("quarantined") || log.Contains("trap:") ||
            log.Contains("command failed") || !File.Exists(Path.Combine(game,"flight.png")) ||
            !GuestLibrary.List(root).Any(m => m.Id == id && m.Digest == before.Digest && m.ActiveRegions.Contains(region)))
            throw new InvalidDataException("Solo launch did not finish cleanly.");
        File.WriteAllText(Path.Combine(output, "solo-ok.txt"), id+" "+region+" "+before.Digest);
    }
}
