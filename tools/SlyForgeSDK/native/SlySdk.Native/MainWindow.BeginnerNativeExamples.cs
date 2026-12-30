using System.Diagnostics;
using System.IO;
using System.Text.Json.Nodes;

namespace SlySdk.Native;

public partial class MainWindow
{
    private async Task<ProjectArchive?> PrepareBeginnerWorld(BeginnerExample example, SafeHouseInstallations.Installation game,
        SafeHouseInstallations.World world)
    {
        var waterOid = game.Region == "USA" ? 130127 : 130133;
        var (commands, confirmation) = example.Kind switch
        {
            "lighting" => ($"select:{CaveLightOid};dup;move:120,0,20;opt:160=108,154,252;opt:161=45;opts", "option 160"),
            "water" => ($"waterpick:{waterOid};waterflow:75,0,0;waterflow", "local=(75.000,0.000,0.000)"),
            "ship" => ($"select:{StockGalleonOid};move:125,0,0;listset:1968:0=150;listset:1968:1=175;opts", "0500960000000500AF000000"),
            "missions" => ("newjob:2577", "editor: new job "),
            _ => ("", "")
        };
        if (commands.Length == 0) return null;
        Log(T($"Voorbeeld wordt opgebouwd uit {GameLabel(game)} · {world.Code}",
            $"Building the example from {GameLabel(game)} · {world.Code}"));
        var session = Directory.CreateTempSubdirectory("sly-sdk-playtest-");
        try
        {
            var profile = session.CreateSubdirectory("User").FullName;
            var mods = session.CreateSubdirectory("Mods").FullName;
            var start = SafeHouseWorldEditing.EditorStart(game.RuntimePath!, game.DataDirectory, world.Record, session.FullName,
                profile, mods, commands + ";save;quit");
            using var timeout = new CancellationTokenSource(TimeSpan.FromSeconds(95));
            using var process = Process.Start(start) ?? throw new InvalidOperationException("The SafeHouse editor did not start.");
            var output = process.StandardOutput.ReadToEndAsync();
            var errors = process.StandardError.ReadToEndAsync();
            try { await process.WaitForExitAsync(timeout.Token); }
            catch (OperationCanceledException)
            {
                if (!process.HasExited) process.Kill(entireProcessTree: true);
                await process.WaitForExitAsync();
                throw new TimeoutException(T("SafeHouse rondde het voorbeeld niet op tijd af.",
                    "SafeHouse did not finish building the example in time."));
            }
            var log = await output;
            var error = await errors;
            if (process.ExitCode != 0 || !log.Contains(confirmation, StringComparison.OrdinalIgnoreCase))
            {
                var detail = (error.Length > 0 ? error : log).Split('\n', StringSplitOptions.RemoveEmptyEntries)
                    .LastOrDefault(line => !string.IsNullOrWhiteSpace(line))?.Trim();
                throw new InvalidDataException(T($"SafeHouse kon dit voorbeeld niet maken voor {world.Code}. {detail}",
                    $"SafeHouse could not create this example for {world.Code}. {detail}"));
            }
            var staged = ProjectArchive.Create(example.Name, "SlyForge", example.Task);
            staged.Manifest["regions"] = new JsonArray(game.Region);
            if (!SafeHouseNativeWorldProject.Capture(staged, game, world, Path.Combine(session.FullName, "world-overlay")))
                throw new InvalidDataException(T("SafeHouse heeft geen wereldwijzigingen opgeslagen.", "SafeHouse saved no world changes."));
            return staged;
        }
        finally { SafeHousePlaytest.RemoveSession(session); }
    }
}
