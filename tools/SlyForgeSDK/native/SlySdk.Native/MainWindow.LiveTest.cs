using System.IO;
using System.Windows;
using System.Windows.Automation;

namespace SlySdk.Native;

public partial class MainWindow
{
    private sealed record LiveTest(int Pid, GuestWorkspace Workspace, string Region, string Library,
        GuestLibrary.Info Initial, CancellationToken UntilExit, string? Proof, bool ReloadAssets = false)
    {
        internal Task<GuestReload.Result?>? Pending;
        internal bool Busy, Unconfirmed;
        internal GuestReload.Result? LastApplied;
        internal IReadOnlyDictionary<string,byte[]>? ActiveAssets;
        internal LiveDevelopmentBuild.Target BuildTarget => new(Library, Initial, Region, ReloadAssets, ActiveAssets);
        internal string ConfirmedDigest => LastApplied?.Digest ?? Initial.Digest;
    }

    private LiveTest? liveTest;

    private static bool SupportsLiveReload(DevInspection state) =>
        state is { Protocol:4, Write:true } && state.Methods.Contains("package.reload");

    private void UpdateLiveTestAction(string? reason)
    {
        GuestReloadButton.Visibility = DevReloadMenu.Visibility = IsGuestProject ? Visibility.Visible : Visibility.Collapsed;
        if (!IsGuestProject) return;
        var test = liveTest;
        var action = test == null ? T("Live test starten", "Start live test")
            : test.ReloadAssets ? T("Bouw en herlaad pakket", "Build and reload package")
            : T("Bouw en herlaad code", "Build and reload code");
        if (test != null)
            reason = guestWorkspace != test.Workspace || activeInstallation?.Region != test.Region
                ? T("Het project of de regio is gewijzigd. Sluit de Testwereld en start opnieuw.",
                    "Project or region changed. Close the Test World and restart.")
                : test.Unconfirmed ? RestartLiveTest
                : test.Busy ? T("Pakket wordt gecontroleerd en herladen…", "Checking and reloading package…")
                : lastInspection is not { InWorld:true, World.Paused:false } state || state.Pid != test.Pid
                ? T("Hervat de Testwereld en vernieuw de teststatus via Debug.",
                    "Resume the Test World and refresh its status from Debug.")
                : null;
        else if (activeInstallation != null && !project!.Regions.Contains(activeInstallation.Region))
            reason = T("Kies op Start de game-editie van deze mod.", "Select the matching game edition on Start.");
        if (LevelBoundTest) reason ??= BoundPlaytestHint;
        if (inspectorBusy) reason = T("Teststatus ophalen…", "Reading test status…");
        if (guestCancellation != null) reason = T("Bouwen…", "Building…");
        GuestReloadCaption.Text = test == null ? "Live test" :
            test.Busy ? T("Bezig…", "Working…") : T("Herladen", "Reload");
        DevReloadMenu.Header = action;
        GuestReloadButton.IsEnabled = DevReloadMenu.IsEnabled = reason == null;
        GuestReloadButton.ToolTip = DevReloadMenu.ToolTip = reason ?? (test == null
            ? T("Start een aparte Testwereld met inspectie. Herlaad code en met een geschikte runtime ook privéassets.",
                "Start a separate Test World with inspection. Reload code and, on supported runtimes, private assets.")
            : T($"Bewaar, bouw en controleer {test.Initial.Id} voor PID {test.Pid}. Je bevestigt elke wijziging.",
                $"Save, build and review {test.Initial.Id} in PID {test.Pid}. Confirm each change before applying it."));
        AutomationProperties.SetName(GuestReloadButton, action);
    }

    private string RestartLiveTest => T("Herladen niet bevestigd. Sluit de Testwereld en start een nieuwe live test.",
        "Reload unconfirmed. Close the Test World and start a new live test.");

    private void RunLiveTest(object sender, RoutedEventArgs args)
    {
        if (!IsGuestProject || !GuestReloadButton.IsEnabled || guestCancellation != null || inspectorBusy) return;
        if (liveTest is { Busy:false, Unconfirmed:false } test)
            test.Pending = ReloadCode(test);
        else if (!playtestRunning)
            _ = PlaytestAsync(testWorld:true, inspect:true, liveReload:true);
    }

    private async Task<GuestLibrary.Info> InspectLiveBuild(GuestBuild.Result build, string region)
    {
        var info = await Task.Run(() => GuestLibrary.InspectBuild(build));
        if (info.HasServices || info.Dependencies.Length != 0)
            throw new InvalidDataException(ShortcutTip("Gebruik F5 voor mods met afhankelijkheden of services.",
                "Use F5 for mods with dependencies or services."));
        GuestReload.ValidateCandidate(info, region);
        return info;
    }

    private bool ApproveLiveBuild(GuestLibrary.Info info, string region, int? pid, string? proof, string? review = null,
        bool assets = false)
    {
        var dialog = new LiveTestApproval { Owner = this, Title = "SlyForge · Live test" };
        dialog.Heading.Text = pid == null ? T("Live test starten?", "Start a live test?")
            : assets ? T("Code en assets herladen?", "Reload code and assets?")
            : T("Code herladen in de Testwereld?", "Reload code in the Test World?");
        dialog.Description.Text = pid == null && assets
            ? T("Sta lokale inspectie en het herladen van code en de vermelde privéassets toe in deze Testwereld. Je bevestigt elk nieuw pakket.",
                "Allow local inspection and reloads of code and the listed private assets in this Test World. You review every new package.")
            : pid == null ? T("Sta alleen voor deze Testwereld lokale inspectie en het herladen van C/C++-code toe. Je bevestigt elke nieuwe build.",
                "Allow local inspection and C/C++ code reloads in this Test World only. Each new build needs your approval.")
            : assets ? T("Vervang code en de vermelde assets in dezelfde wereld. De mod start opnieuw en kan interne toestand verliezen.",
                "Replace code and the listed assets in this world. The mod restarts and may lose internal state.")
            : T("Vervang de actieve code door deze build. De mod start opnieuw in dezelfde wereld en kan interne toestand verliezen.",
                "Replace the running code with this build. The mod restarts in the same world and may lose internal state.");
        dialog.Identity.Text = $"{info.Id}  ·  {info.Version}  ·  {(region == "Europe" ? "PAL" : region)}  ·  ABI {info.Abi}" +
            (pid == null ? "" : $"  ·  PID {pid}");
        dialog.Grants.Text = T("Rechten voor deze test", "Permissions for this test") + "\n" + string.Join("  ·  ", info.Permissions);
        dialog.DigestLabel.Text = T("Pakketinhoud · SHA-256", "Package contents · SHA-256");
        dialog.Digest.Text = info.Digest;
        dialog.Note.Text = review ?? (assets
            ? T("Privéassets voor deze test", "Private assets for this test") + "\n" + string.Join("\n", info.Assets)
            : T("Je modbibliotheek blijft ongewijzigd. Start een nieuwe test als je het manifest of de assets wijzigt.",
                "Your mod library stays unchanged. Start a new test after changing the manifest or assets."));
        dialog.Cancel.Content = T("Annuleren", "Cancel");
        dialog.Approve.Content = pid == null ? T("Test starten", "Start test")
            : assets ? T("Pakket herladen", "Reload package") : T("Code herladen", "Reload code");
        if (proof != null && IsSmokeTest()) ReviewSmokeBuild(dialog, info, proof);
        if (dialog.ShowDialog() == true) return true;
        LogBuild(T("Geannuleerd. Geen code verstuurd.", "Cancelled. No code sent."));
        return false;
    }

    private async Task<GuestReload.Result?> ReloadCode(LiveTest test, LiveDevelopmentBuild? prepared = null,
        bool codeOnly = false)
    {
        var returnTab = OutputPane.EventTab.IsChecked == true ? OutputPane.EventTab :
            OutputPane.ProfileTab.IsChecked == true ? OutputPane.ProfileTab : null;
        LiveDevelopmentBuild? manual = null;
        test.Busy = true;
        UpdateTestWorldControls();
        OutputPane.SetWorldState(true, true);
        try
        {
            await OutputPane.MonitorRead;
            if (guestWorkspace != test.Workspace || activeInstallation?.Region != test.Region || liveTest != test) return null;
            var build = prepared == null ? await BuildActiveGuest() : prepared.Full;
            if (build == null)
            {
                LogBuild(T("Geen geldige build. Geen code verstuurd.", "No valid build. No code sent."), OutputLevel.Warning);
                return null;
            }
            var revision = guestRevision;
            if (prepared == null && test.ReloadAssets)
            {
                var target = test.BuildTarget;
                prepared = manual = await Task.Run(() => LiveDevelopmentBuild.ReviewPublished(test.Workspace, build, target),
                    test.UntilExit);
            }
            bool assets = test.ReloadAssets && !codeOnly && prepared?.Replacement != null;
            if (prepared != null && !assets)
                build = prepared.Code ?? throw new InvalidDataException(T(
                    "Het manifest of het HUD-gebruik is gewijzigd. Start een nieuwe test.",
                    "The manifest or HUD usage changed. Start a new test."));
            var info = await InspectLiveBuild(build, test.Region);
            if (info.Id != test.Initial.Id || info.Abi != test.Initial.Abi ||
                !info.Permissions.SequenceEqual(test.Initial.Permissions))
                throw new InvalidDataException(T("Gewijzigde mod-ID, ABI of rechten. Start een nieuwe live test.",
                    "Mod ID, ABI or permissions changed. Start a new live test."));
            CheckCurrentBuild();
            string? review = prepared == null ? null : T(
                "Je controleert de bewaarde bestanden op schijf. Je editor en modbibliotheek blijven ongewijzigd.",
                "Reviewing saved files on disk. Your editor and mod library stay unchanged.");
            if (prepared is { Deferred.Length: > 0 })
                review += "\n" + (assets ? T("Gewijzigde privéassets", "Changed private assets")
                    : T("Alleen code. Deze assets blijven in het spel ongewijzigd.",
                        "Code only. These assets stay unchanged in the game.")) +
                    "\n" + string.Join("\n", prepared.Deferred);
            if (!ApproveLiveBuild(info, test.Region, test.Pid, test.Proof, review, assets)) return null;
            CheckCurrentBuild();
            LogBuild(T("Wachten op bevestiging van de Testwereld…", "Waiting for Test World confirmation…"));
            var reply = await GuestReload.ReloadAsync(test.Pid, test.Library, build.Package, info.Digest, test.Region, test.UntilExit);
            if (liveTest != test || test.UntilExit.IsCancellationRequested) return null;
            if (reply.Applied)
            {
                test.LastApplied = reply;
                if (assets) test.ActiveAssets = prepared!.Replacement;
            }
            var message = reply.Applied && assets ? T("Code en assets herladen", "Code and assets reloaded") :
                reply.Applied ? T("Code herladen", "Code reloaded") :
                reply.Status == "restartRequired" ? T("Niet herladen. Start een nieuwe test", "Not reloaded. Start a new test")
                : T("Testwereld heeft de build geweigerd", "Test World rejected this build");
            LogBuild($"{message} · {info.Id} · PID {test.Pid} · frame {reply.Frame} · " +
                T("Pakketinhoud", "Package contents") + $" SHA-256 {reply.Digest}",
                reply.Applied ? OutputLevel.Info : OutputLevel.Warning);
            if (returnTab != null && OutputPane.BuildTab.IsChecked == true) returnTab.IsChecked = true;
            return reply;

            void CheckCurrentBuild()
            {
                test.UntilExit.ThrowIfCancellationRequested();
                if (liveTest != test || guestWorkspace != test.Workspace || activeInstallation?.Region != test.Region ||
                    modified || revision != guestRevision || guestCancellation != null)
                    throw new InvalidOperationException(T("Project of test gewijzigd. Bouw opnieuw.",
                        "Project or test changed. Build again."));
                if (prepared != null && ((assets ? prepared.Info : prepared.CodeInfo)?.Digest != info.Digest ||
                    !ReferenceEquals(test.ActiveAssets, prepared.Baseline) ||
                    !SameProject(prepared.Source.FileName, test.Workspace.FileName) || nativeWorldSession is { Dirty: true }))
                    throw new InvalidOperationException(T("Controleer de nieuwe build.", "Review the new build."));
                (prepared?.Source ?? test.Workspace).CheckDisk();
            }
        }
        catch (GuestReload.UnconfirmedException)
        {
            test.Unconfirmed = true;
            LogBuild(RestartLiveTest, OutputLevel.Warning);
        }
        catch (OperationCanceledException) when (test.UntilExit.IsCancellationRequested) { }
        catch (Exception issue)
        {
            LogBuild(T("Code niet herladen. ", "Code was not reloaded. ") + issue.Message, OutputLevel.Error);
        }
        finally
        {
            manual?.Dispose();
            test.Busy = false;
            if (liveTest == test) OutputPane.SetWorldState(true, false);
            UpdateTestWorldControls();
        }
        return null;
    }
}
