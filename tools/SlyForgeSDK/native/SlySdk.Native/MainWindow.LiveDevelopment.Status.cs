using System.Windows;
using System.Windows.Media;

namespace SlySdk.Native;

public partial class MainWindow
{
    private sealed partial class LiveDevelopmentSession
    {
        private void Render()
        {
            var v = View;
            string? blocked = Incompatible();
            bool canWork = blocked == null && !reviewing && !compiling && host.guestCancellation == null &&
                test?.Busy != true && !host.inspectorBusy;
            bool available = canWork && Current;
            bool connected = test != null && !test.UntilExit.IsCancellationRequested &&
                host.lastInspection is { InWorld: true } state && state.Pid == test.Pid && SupportsLiveReload(state);
            bool sameCode = test != null && Last?.CodeInfo?.Digest == test.ConfirmedDigest;
            bool deferred = Last is { Deferred.Length: > 0 };
            bool privateAssets = test is { ReloadAssets:true } && Last?.Replacement != null;
            bool otherVersion = test != null && Last != null && Last.Info.Digest != test.ConfirmedDigest;

            Brush Color(string key) => (Brush)v.FindResource(key);
            v.FontSize = host.FontSize;
            v.Heading.Text = T("Live ontwikkelen", "Live development");
            v.Title = "SlyForge · " + v.Heading.Text;
            v.ProjectLabel.Text = (host.project?.Name ?? T("Geen project", "No project")) +
                (host.activeInstallation is { } game ? "   /   " + (game.Region == "Europe" ? "PAL" : game.Region) : "");
            v.ProjectLabel.ToolTip = host.projectPath;
            v.World.Text = test == null ? host.playtestRunning ? T("Test zonder liveverbinding", "No live connection")
                : T("Geen actieve Testwereld", "No active Test World")
                : T("Testwereld", "Test World") + $"   ·   PID {test.Pid}   ·   {test.Initial.Id}";
            v.Connection.Fill = Color(connected && !test!.Unconfirmed ? "Good" : test == null ? "Muted" : "Warning");
            v.Confirmed.ToolTip = test?.ConfirmedDigest;
            v.Confirmed.Text = test == null ? T("Een live test start in een apart spelprofiel.", "A live test starts in a separate game profile.")
                : test.Unconfirmed ? host.RestartLiveTest
                : !connected ? T("Wacht op inspectie via Debug.", "Waiting for inspection via Debug.")
                : T("Bevestigd", "Confirmed") + "   ·   " + test.ConfirmedDigest[..12] +
                    (test.LastApplied is { } applied ? $"   ·   frame {applied.Frame}" : "");
            v.Auto.Content = T("Bouwen na bewaren", "Build on save");
            v.Auto.IsEnabled = blocked == null && !reviewing;
            v.Watch.Text = !Auto || blocked != null ? T("Gepauzeerd", "Paused") : watcher == null
                ? T("Controle elke 5 s", "Check every 5 s") : T("Code en assets   ·   0,7 s", "Code and assets   ·   0.7 s");
            v.Rebuild.Content = Dirty ? T("Bewaar en bouw", "Save and build") : T("Opnieuw bouwen", "Rebuild");
            v.Rebuild.IsEnabled = canWork && host.nativeWorldSession is not { Dirty: true } && !(host.diskConflict && Dirty);
            v.Rebuild.ToolTip = blocked ?? T("Controleer een tijdelijke kopie. Je export blijft behouden.",
                "Check a temporary copy. Your exported package stays intact.");
            v.Apply.Content = test == null ? T("Start live test…", "Start live test…")
                : privateAssets ? T("Pakket herladen…", "Reload package…")
                : deferred ? T("Alleen code…", "Code only…") : T("Code herladen…", "Reload code…");
            v.Apply.IsEnabled = available && host.GuestReloadButton.IsEnabled &&
                (test == null ? !host.playtestRunning && !External : connected && (privateAssets ? otherVersion : !sameCode) &&
                    !test.Unconfirmed && Last?.CodeInfo != null);
            v.CodeOnly.Visibility = privateAssets && !sameCode ? Visibility.Visible : Visibility.Collapsed;
            v.CodeOnly.IsEnabled = privateAssets && !sameCode && v.Apply.IsEnabled;
            v.CodeOnly.Content = T("Alleen code…", "Code only…");
            v.CodeOnly.ToolTip = T("Behoud de laatst bevestigde assets in de Testwereld.",
                "Keep the most recently confirmed assets in the Test World.");
            v.Apply.ToolTip = blocked ?? (!host.GuestReloadButton.IsEnabled ? host.GuestReloadButton.ToolTip :
                T("Controleer de inhoud en rechten vóór toepassing.", "Review the contents and permissions before applying."));
            v.Restart.Content = T("Herstart test…", "Restart test…");
            v.Restart.Visibility = test == null ? Visibility.Collapsed : Visibility.Visible;
            v.Restart.IsEnabled = available && host.activePlayWindow is { Inspect:true, TestWorld:true } &&
                (!External || host.recoveryFolder != null);
            v.Restart.ToolTip = T("Sluit alleen deze Testwereld na bevestiging. Start dan met alle nieuwe bestanden.",
                "Close only this Test World after confirmation. Then start with all new files.");
            v.Resolve.Content = T("Externe wijzigingen bekijken…", "Review external changes…");
            v.Resolve.Visibility = host.diskConflict && (test == null || Dirty) ? Visibility.Visible : Visibility.Collapsed;
            v.Resolve.IsEnabled = canWork;
            v.Error.Text = error ?? "";
            v.Error.Visibility = error == null ? Visibility.Collapsed : Visibility.Visible;
            v.Validated.Text = Last == null ? "" : T("Laatste geldige build", "Last valid build") +
                "   ·   " + Last.Info.Digest[..12] + $"   ·   ABI {Last.Info.Abi}";
            v.Validated.ToolTip = Last?.Info.Digest;
            v.FilesLabel.Text = paths.Length == 0 || paths.Length == stamps.Count ? T("Gevolgde bestanden", "Watched files")
                : T("Bestanden in deze wijziging", "Files in this change");
            string[] shown = paths.Length == 0 ? stamps.Keys.Order().ToArray() : paths.Union(details.Keys).ToArray();
            v.Files.Text = shown.Length == 0 ? "src/   ·   include/   ·   manifest.json   ·   files/"
                : string.Join("\n", shown.Select(p => p +
                    (details.TryGetValue(p, out var metadata) ? "  ·  " + metadata : "") +
                    (Current && Last?.Deferred.Contains(p) == true ? privateAssets ? T("  ·  in afwachting", "  ·  pending")
                        : T("  ·  nieuwe test", "  ·  new test") : "")));
            v.Hint.Text = receipt ?? (External
                ? T("Deze build komt van schijf. Je open documenten zijn ongewijzigd.",
                    "This build uses files on disk. Your open documents are unchanged.")
                : test is { ReloadAssets:false }
                    ? T("Deze test ondersteunt alleen code. Nieuwe assets en wijzigingen aan het manifest vereisen een herstart.",
                        "This test supports code only. Asset and manifest changes require a restart.")
                    : T("Je bevestigt elk pakket. Alleen bestaande privéassets kunnen met een geschikte runtime live worden vervangen.",
                        "You approve each package. Supported runtimes can reload existing private assets."));
            void State(string title, string body, string color = "Text")
            {
                v.State.Text = title;
                v.State.Foreground = Color(color);
                v.Description.Text = body;
            }

            if (blocked != null) State(T("Live test niet beschikbaar", "Live test unavailable"), blocked, "Warning");
            else if (reviewing || test?.Busy == true)
                State(T("Testactie bezig", "Test action in progress"), T("Wacht op bevestiging.", "Waiting for confirmation."));
            else if (Dirty)
                State(T("Lokale wijzigingen", "Local changes"), host.diskConflict
                    ? T("Ook op schijf zijn er wijzigingen. Bewaar eerst een kopie.", "Files also changed on disk. Save a copy first.")
                    : T("Bewaar je werk om de volgende build te controleren.", "Save your edits to check the next build."), "Warning");
            else if (compiling || due != 0)
                State(T("Wijzigingen controleren…", "Checking changes…"), T("De controle gebeurt in een tijdelijke kopie.",
                    "Checks run in a temporary copy."), "AccentHover");
            else if (error != null)
                State(T("Controle mislukt", "Check failed"), T("Geen code verstuurd. Corrigeer de fout en bewaar opnieuw.",
                    "No code sent. Fix the issue and save again."), "Failure");
            else if (Last == null)
                State(T("Klaar voor controle", "Ready to check"), T("Bouw om de bewaarde bestanden te controleren.",
                    "Build to check saved files."));
            else if (test == null)
                State(T("Build geslaagd", "Build passed"), External
                    ? T("Open de nieuwe versie op schijf vóór je een test start.", "Reopen the updated files before starting a test.")
                    : !host.GuestReloadButton.IsEnabled ? host.GuestReloadButton.ToolTip?.ToString() ?? ""
                    : T("Start een live test om code te herladen zonder het spel te sluiten.",
                        "Start a live test to reload code without closing the game."), "Good");
            else if (Last.CodeInfo == null || test.Unconfirmed)
                State(T("Nieuwe test nodig", "New test required"), test.Unconfirmed ? host.RestartLiveTest :
                    T("Het manifest of het HUD-gebruik is gewijzigd. Controleer alle bestanden bij de herstart.",
                        "The manifest or HUD usage changed. Review all files when restarting."), "Warning");
            else if (privateAssets)
                State(T("Privéassets klaar voor controle", "Private assets ready for review"), sameCode
                    ? T("Laad de gewijzigde assets met dezelfde code in deze Testwereld.",
                        "Reload the changed assets with the same code in this Test World.")
                    : T("Herlaad het volledige pakket of kies alleen de code om de huidige assets te behouden.",
                        "Reload the full package or choose code only to keep the current assets."), "AccentHover");
            else if (deferred)
                State(T("Assets wachten op een herstart", "Assets pending restart"), sameCode
                    ? T("De code is actueel. Herstart om de nieuwe assets te laden.", "Code is current. Restart to load new assets.")
                    : T("Herlaad alleen de code met de huidige spelassets of herstart voor alle wijzigingen.",
                        "Reload just the code with the current game assets, or restart for all changes."), "Warning");
            else if (!otherVersion)
                State(T("Pakket is actueel", "Package is current"), T("De pakketinhoud komt overeen met de bevestigde versie.",
                    "The package matches the confirmed version."), "Good");
            else State(T("Code klaar voor controle", "Code ready for review"), T("Controleer de build om de code in dezelfde wereld te herladen.",
                "Review the build to reload code in the same world."), "AccentHover");
        }
    }
}
