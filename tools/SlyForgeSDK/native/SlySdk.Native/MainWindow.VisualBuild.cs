using System.Diagnostics;
using System.IO;
using System.Windows;

namespace SlySdk.Native;

public partial class MainWindow
{
    // One staging and launch path for generated projects. Editor selections,
    // grants and saves never escape the per-run directory.
    private sealed record VisualBuild(string Title, string ExportLabel, bool IsLogic,
        Func<DirectoryInfo, bool, Action<string>, CancellationToken, Task<GuestBuild.Result>> Build, string? Snapshot = null);

    private async Task<string> RunVisualProject(Window view, SafeHouseInstallations.Installation? game,
        VisualBuild projectBuild, string? destination, Action<string> report, LogicTestSession? smoke = null)
    {
        if (playtestRunning || guestCancellation != null)
            throw new InvalidOperationException(T("Er is al een test of build actief.", "A playtest or build is already active."));
        bool logic = projectBuild.IsLogic;
        var outsideMods = ShaderExportCheck();
        void Destination(string file)
        {
            ProjectDisk.CheckDestination(file, export: true);
            outsideMods(file);
        }
        if (destination != null) Destination(destination);
        string? previous = destination != null && File.Exists(destination) ? ProjectArchive.FileHash(destination) : null;
        if (destination == null)
        {
            if (game == null || !File.Exists(game.RuntimePath)) throw new InvalidOperationException(ChooseGameFilesTip);
            string reason = T("Gebruik een Studio-runtime met WASM en Testwereld.", "Use a Studio runtime with WASM and Test World.");
            await SafeHousePlaytest.RequireCapability(game, "--mod-test-world-support", "slyforge-mod-test-world/1", reason, CancellationToken.None);
            await SafeHousePlaytest.RequireCapability(game, "--sly-runtime-test-version", "sly3-runtime-test:0.1", reason, CancellationToken.None);
            await SafeHousePlaytest.RequireCapability(game, "--sly-runtime-dependencies-version", "sly3-runtime-dependencies:1", reason, CancellationToken.None);
            await RequireEntityRuntime(game);
            await RequireUiRuntime(game);
        }
        var temp = Directory.CreateTempSubdirectory("slyforge-visual-");
        try
        {
            bool nl = settings.Language != "en";
            using var timeout = new CancellationTokenSource(TimeSpan.FromMinutes(3));
            var build = await Task.Run(() => projectBuild.Build(temp, nl,
                s => Dispatcher.InvokeAsync(() => LogBuild(s)), timeout.Token));
            if (destination != null)
            {
                // Capture an unexpected edit during compilation before replacing the output.
                Destination(destination);
                if (previous == null ? File.Exists(destination) : !File.Exists(destination) || ProjectArchive.FileHash(destination) != previous)
                    throw new IOException(T("Uitvoer gewijzigd. Kies een ander bestand.", "Output changed. Choose a different file."));
                CopyGuestPackage(build, destination, Destination);
                if (ProjectArchive.FileHash(destination) != build.Sha256)
                    throw new IOException(T("Exportcontrole mislukt.", "Export verification failed."));
                if (smoke != null && logic && IsSmokeTest()) smoke.ExportedSha256 = build.Sha256;
                string success = projectBuild.ExportLabel + $" · PAL / USA · {destination}";
                LogBuild(success + "\nSHA-256 " + build.Sha256);
                return success;
            }
            var info = GuestLibrary.InspectBuild(build);
            var prompt = logic
                ? T("Je start in de Testwereld. Alleen de tijdelijke testmap krijgt de mod en deze rechten.",
                    "You start in Test World. The mod and permissions stay in the temporary test folder.")
                : T("Deze test zet je in het gekozen hoofdstuk. Alleen de tijdelijke testmap krijgt de mod, rechten en voortgang.",
                "This test starts in the selected chapter. The mod, permissions and progress stay in the temporary test folder.");
            var allow = T("Rechten toestaan voor deze test?", "Allow these permissions for this test?");
            string question = $"{projectBuild.Title}\n{prompt}\n\n" + string.Join(" · ", info.Permissions) +
                $"\n\nSHA-256 {build.Sha256}\n\n{allow}";
            bool allowed = smoke != null && logic && IsSmokeTest()
                ? smoke.AcceptGeneratedSample(info.Id, info.Permissions, build, projectBuild.Snapshot)
                : MessageBox.Show(view, question, view.Title, MessageBoxButton.YesNo, MessageBoxImage.Question,
                    MessageBoxResult.No) == MessageBoxResult.Yes;
            if (!allowed)
                return T("Test geannuleerd.", "Test cancelled.");

            string library = Path.Combine(temp.FullName, "Guest");
            string empty = temp.CreateSubdirectory("EmptyMods").FullName;
            await Task.Run(() => GuestLibrary.StageTest(empty, build, game!.Region, library));
            var start = SafeHousePlaytest.Prepare(game!, null, temp, null, new Dictionary<string, byte[]>(), testWorld: true);
            start.ArgumentList.Add("--guest-library");
            start.ArgumentList.Add(library);
            start.ArgumentList.Add("--guest-required");
            start.ArgumentList.Add(info.Id);
            report(T("Sluit de testwereld om terug te keren naar de editor.", "Close Test World to return to the editor."));
            if (smoke != null && logic && IsSmokeTest()) smoke.Bound(start);
            else if (!IsSmokeTest()) SafeHousePlaytest.UseInteractiveInput(start);
            using var process = Process.Start(start) ?? throw new InvalidOperationException(MissingPlaytestRuntime);
            int active = 0, rejected = 0, objective = 0, finished = 0;
            void Observe(string line)
            {
                smoke?.Observe(line);
                if (line.StartsWith("sly-runtime: active " + info.Id + " ", StringComparison.Ordinal))
                    Interlocked.Exchange(ref active, 1);
                if (line == $"sly-mod [{info.Id}] info: " + (logic ? "Logic ready" : "Campaign objective active"))
                    Interlocked.Increment(ref objective);
                if (line == $"sly-mod [{info.Id}] info: Campaign complete")
                    Interlocked.Exchange(ref finished, 1);
                if (line == $"sly-mod [{info.Id}] warning: " + (logic ? "Logic command failed" : "Campaign checkpoint failed"))
                    Interlocked.Exchange(ref rejected, 1);
                if (line.Contains("quarantined", StringComparison.OrdinalIgnoreCase) || line.Contains("guest rejected", StringComparison.OrdinalIgnoreCase))
                    Interlocked.Exchange(ref rejected, 1);
            }
            var stdout = SafeHousePlaytest.ReadOutput(process.StandardOutput, Observe);
            var stderr = SafeHousePlaytest.ReadOutput(process.StandardError, Observe);
            await Task.WhenAll(process.WaitForExitAsync(), stdout, stderr);
            if (smoke != null && logic && IsSmokeTest()) smoke.Record(stdout.Result, stderr.Result);
            if (process.ExitCode != 0 || active == 0 || rejected != 0 || objective == 0)
            {
                LogBuild(string.Join("\n", stdout.Result.Concat(stderr.Result)), OutputLevel.Error);
                throw new InvalidOperationException(T("De runtime bevestigde geen geldige test. Bekijk de uitvoer.",
                    "The runtime did not confirm a valid test. Check the output."));
            }
            if (smoke != null && logic && IsSmokeTest()) smoke.RuntimeAccepted = true;
            if (logic) return T("De test is gestart en afgesloten. Je installatie is ongewijzigd.",
                "Test started and closed. Your installation is unchanged.");
            return finished != 0 ? T("Het einde is bereikt vanaf dit hoofdstuk.", "Reached the ending from this chapter.") :
                T("Doel geactiveerd. De test stopte vóór het einde.", "Objective active. Testing stopped before the ending.");
        }
        finally
        {
            try { temp.Delete(true); }
            catch (Exception ex) when (ex is IOException or UnauthorizedAccessException)
            { LogBuild(ex.Message, OutputLevel.Warning); }
        }
    }
}
