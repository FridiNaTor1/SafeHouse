using System.Diagnostics;
using System.IO;

namespace SlySdk.Native;

public partial class MainWindow
{
    private Task RequireUiRuntime(SafeHouseInstallations.Installation game) =>
        SafeHousePlaytest.RequireCapability(game, "--guest-ui-support", "slyforge-guest-ui/1",
            T("Werk de runtime bij om eigen interfaces en interactieve menu's te gebruiken.",
                "Update the runtime to use custom interfaces and interactive menus."), CancellationToken.None);

    private Task RequireMenuRuntime(SafeHouseInstallations.Installation game) =>
        SafeHousePlaytest.RequireCapability(game, "--sly-runtime-menu-version", "sly3-runtime-menu:1",
            T("Deze test vereist een runtime met ondersteuning voor aangepaste voertuigmenu’s.",
                "This test needs a runtime that supports custom vehicle menus."), CancellationToken.None);

    private Task RequirePanelRuntime(SafeHouseInstallations.Installation game) =>
        SafeHousePlaytest.RequireCapability(game, "--sly-runtime-panel-version", "sly3-runtime-panel:1",
            T("Deze test vereist een runtime met ondersteuning voor eigen HUD-panelen.",
                "This test needs a runtime that supports custom HUD panels."), CancellationToken.None);

    private Task RequireGadgetRuntime(SafeHouseInstallations.Installation game) =>
        SafeHousePlaytest.RequireCapability(game, "--sly-runtime-gadgets-version", "sly3-runtime-gadgets:1",
            T("Werk de runtime bij om het bezit en gebruik van originele gadgets te lezen.",
                "Update the runtime to read original gadget ownership and slot actions."), CancellationToken.None);

    private Task RequireEntityRuntime(SafeHouseInstallations.Installation game) =>
        SafeHousePlaytest.RequireCapability(game, "--sly-runtime-entities-version", "sly3-runtime-entities:1",
            T("Deze test vereist ondersteuning voor speler- en entiteitsgegevens.",
                "This test needs a runtime that supports player and entity access."), CancellationToken.None);

    private Task RequireCameraRuntime(SafeHouseInstallations.Installation game) =>
        SafeHousePlaytest.RequireCapability(game, "--sly-runtime-camera-version", "sly3-runtime-camera:1",
            T("Deze test vereist ondersteuning voor cameratoegang door mods.",
                "This test needs a runtime that supports camera access for mods."), CancellationToken.None);

    private Task RequireServiceRuntime(SafeHouseInstallations.Installation game) =>
        SafeHousePlaytest.RequireCapability(game, "--sly-runtime-services-version", "sly3-runtime-services:1",
            T("Deze test vereist ondersteuning voor C++-aanroepen tussen mods.",
                "This test needs a runtime that supports C++ calls between mods."), CancellationToken.None);

    private async Task StartLibraryPlaytest(string modsPath, string region, string? smokeOutput = null,
        GuestLibrary.Info? selectedVehicle = null, GuestLibrary.Info? solo = null)
    {
        if (playtestRunning || guestCancellation is not null) return;
        DirectoryInfo? session = null;
        playtestRunning = true;
        UpdatePlaytestControls();
        OutputPane.ShowBuildLog();
        try
        {
            var match = installedGames.FirstOrDefault(g => g.Region == region)
                ?? throw new InvalidOperationException(T("Installeer eerst deze game-editie.", "Install this game edition first."));
            var game = SafeHouseInstallations.GuestRuntime(match);
            await SafeHousePlaytest.RequireCapability(game, "--sly-runtime-library-version", "sly3-runtime-library:1",
                T("Deze runtime ondersteunt de modbibliotheek niet.", "This runtime lacks mod library support."), CancellationToken.None);
            var enabled = await Task.Run(() => GuestLibrary.List(modsPath).Where(m=>m.ActiveRegions.Contains(region)).ToArray());
            if (solo != null)
            {
                enabled = enabled.Where(m => m.Id == solo.Id && m.Digest == solo.Digest && GuestLibrary.SupportsSolo(m,region)).ToArray();
                if (enabled.Length != 1 || selectedVehicle != null)
                    throw new InvalidDataException(T("Controleer de geselecteerde mod en de spelregio opnieuw.",
                        "Recheck the selected mod and game region."));
            }
            if (selectedVehicle != null)
            {
                enabled=enabled.Where(m=>m.Id==selectedVehicle.Id && m.Digest==selectedVehicle.Digest &&
                    m.LocalVehicleWorld!=null).ToArray();
                if (enabled.Length != 1) throw new InvalidDataException("The selected vehicle has changed. Reopen Mod Library.");
            }
            if (enabled.Any(mod=>mod.UiDraw)) await RequireUiRuntime(game);
            if (enabled.Any(mod=>mod.UsesMenu)) await RequireMenuRuntime(game);
            if (enabled.Any(mod=>mod.UsesPanel)) await RequirePanelRuntime(game);
            if (enabled.Any(mod=>mod.GadgetRead)) await RequireGadgetRuntime(game);
            if (enabled.Any(mod=>mod.ReadsEntities)) await RequireEntityRuntime(game);
            if (enabled.Any(mod=>mod.UsesCamera)) await RequireCameraRuntime(game);
            if (enabled.Any(mod=>mod.HasServices)) await RequireServiceRuntime(game);
            if (enabled.Any(mod=>mod.Dependencies.Length>0))
                await SafeHousePlaytest.RequireCapability(game, "--sly-runtime-dependencies-version", "sly3-runtime-dependencies:1",
                    T("Deze test vereist ondersteuning voor modafhankelijkheden.", "This test needs mod dependency support."), CancellationToken.None);
            session = Directory.CreateTempSubdirectory("sly-sdk-playtest-");
            ProcessStartInfo start;
            if (enabled.FirstOrDefault(m => m.LocalVehicleWorld != null) is { } vehicle)
            {
                if (enabled.Length != 1)
                    throw new InvalidOperationException(T("Activeer voor deze proef alleen het gekoppelde voertuig.",
                        "Enable just the linked vehicle for this test."));
                start = await PrepareLibraryVehicle(game, modsPath, vehicle, session);
                LogBuild($"WASM · {vehicle.Id} · {vehicle.LocalVehicleWorld} · {vehicle.ObjectMode}");
            }
            else if (enabled.Any(mod => mod.LevelPartsFor(region).Length != 0))
            {
                await RequireGuestLevelRuntime(game, enabled.Any(mod => mod.LevelParts.Any(p => p.Region != null)));
                var staging = Path.Combine(session.FullName, "Profile", "Mods");
                var approved = await Task.Run(() => GuestLibrary.StageEnabled(modsPath, region, staging));
                if (!enabled.Select(m => (m.Id, m.Digest)).Order().SequenceEqual(approved.Select(m => (m.Id, m.Digest)).Order()))
                    throw new InvalidDataException(T("De actieve mods zijn gewijzigd. Open de bibliotheek opnieuw.",
                        "Enabled mods changed. Reopen the library."));
                var target = GuestLevelWorld(game, approved.SelectMany(item => item.LevelPartsFor(region)), null);
                start = SafeHousePlaytest.Prepare(game, target, session, null, new Dictionary<string, byte[]>());
                UseApprovedGuestProfile(start, staging);
                LogBuild($"WASM · {GameLabel(game)} · {target.Code} · {GuestLevelParts.Permission}");
            }
            else
            {
                start = SafeHousePlaytest.Prepare(game, null, session, null, new Dictionary<string, byte[]>(), testWorld: true);
                // Keep the blank --mods directory and --no-mod-packages for Test World.
                start.ArgumentList.Add("--guest-library");
                if (solo == null) start.ArgumentList.Add(Path.GetFullPath(modsPath));
                else
                {
                    var staging = Path.Combine(session.FullName, "Solo", "Mods");
                    var chosen = await Task.Run(() => GuestLibrary.StageSolo(modsPath, solo, region, staging));
                    start.ArgumentList.Add(staging);
                    start.ArgumentList.Add("--guest-required");
                    start.ArgumentList.Add(chosen.Id);
                    LogBuild($"WASM · {chosen.Name} · " + T("Testwereld", "Test World"));
                }
            }
            ConfigureLibraryCapture(start, smokeOutput, renderer: solo != null && region == "USA" ? "vulkan" : "opengl");
            if (smokeOutput != null && solo != null && IsSmokeTest())
            {
                int frames = start.ArgumentList.IndexOf("--frames");
                int press = start.ArgumentList.IndexOf("--press");
                start.ArgumentList[frames+1] = "330";
                start.ArgumentList[press+1] = "L3@128+3,L1@128+3,RIGHT@180+15,R1@240+3,CROSS@269+3";
                start.Environment["SLY2N_SHOTAT"] = "95,157,241,266,280";
                File.WriteAllLines(Path.Combine(smokeOutput,"arguments.txt"),start.ArgumentList);
            }
            using var process = Process.Start(start) ?? throw new InvalidOperationException(T(
                "De SafeHouse-runtime kon niet starten.", "The SafeHouse runtime could not start."));
            LogBuild($"WASM · {GameLabel(game)} · {modsPath}");
            var (output, errors) = await ReadLibraryOutput(process, smokeOutput);
            foreach (var line in output.Concat(errors))
                OutputPane.Append(line, RuntimeOutputLevel(line), build: true);
            if (process.ExitCode == 0) LogBuild(T("Speeltest afgesloten.", "Playtest closed."));
            else LogBuild(T($"Speeltest gestopt met code {process.ExitCode}.", $"Playtest stopped with code {process.ExitCode}."), OutputLevel.Error);
        }
        catch (Exception issue) when (smokeOutput == null) { LogBuild(issue.Message, OutputLevel.Error); }
        finally
        {
            if (session is not null) await Task.Run(() => SafeHousePlaytest.RemoveSession(session));
            playtestRunning = false;
            UpdatePlaytestControls();
        }
    }
    private async Task<ProcessStartInfo> PrepareLibraryVehicle(SafeHouseInstallations.Installation game,
        string modsPath, GuestLibrary.Info vehicle, DirectoryInfo session)
    {
        if (vehicle.ObjectMode is not { } mode || !vehicle.ActiveRegions.Contains(game.Region))
            throw new InvalidDataException("Enable the linked vehicle for this edition first.");
        await RequireObjectRuntime(game,mode,true);
        string staging = Path.Combine(session.FullName, "Guest");
        await Task.Run(() => GuestLibrary.StageLinkedTest(modsPath,vehicle,game.Region,staging));
        var start = SafeHousePlaytest.Prepare(game,null,session,null,new Dictionary<string,byte[]>(),testWorld:true);
        if (!start.ArgumentList.Contains("--no-mod-packages")) throw new InvalidDataException("Expected a private test world.");
        var path = await StageLocalVehicle(game,vehicle,staging,session);
        foreach (var arg in new[] {"--guest-library", staging, "--guest-required", vehicle.Id,
                    "--guest-object", mode, "--guest-object-preview", path}) start.ArgumentList.Add(arg);
        return start;
    }

    private static void UseApprovedGuestProfile(ProcessStartInfo start, string staging)
    {
        var index = start.ArgumentList.IndexOf("--mods");
        if (index < 0 || start.ArgumentList[index + 1] != staging || start.ArgumentList.Contains("--mod-package") ||
            !start.ArgumentList.Remove("--no-mod-packages"))
            throw new InvalidOperationException("Expected an isolated gameplay profile.");
    }

    private static void ConfigureLibraryCapture(ProcessStartInfo start, string? smokeOutput, bool vehicle = false,
        string? renderer = "opengl", bool shaderLiveProof = false)
    {
        if (smokeOutput != null)
        {
            start.Environment["SDL_AUDIODRIVER"] = "dummy";
            start.Environment["SLY2N_GADGETPRINT"] = "1";
            if (Environment.GetCommandLineArgs().Contains("--smoke-actor-v1")) {
                start.Environment["SLY3_START"]="9024,-14960,100";
                start.Environment["SLY2N_GUARDLIST"]="*20";
                start.Environment["SLY2N_GUARDWATCH"]="56253";
            }
            // The vehicle prototype loads asynchronously after the menu selection.
            if (vehicle) start.Environment["SLY3_VEHICLE_SPAWN_TRACE"] = "1";
            var roam = start.ArgumentList.Contains("--mod-free-roam");
            if (roam)
            {
                start.Environment["SLY2N_HZPRINT"] = "30";
                start.Environment["SLY3_CMTICK"] = "30";
            }
            // Headless frames advance during the profiler captures, five build reviews and real recompiles.
            if (renderer != null)
            {
                start.Environment.Remove("SLY2N_RENDERER");
                start.ArgumentList.Add("--renderer");
                start.ArgumentList.Add(renderer);
            }
            foreach (var arg in new[] { "--headless", "--fixed-dt", "--size", "1280x720",
                "--frames", shaderLiveProof ? "600" : vehicle ? "1200" : start.ArgumentList.Contains("--dev-reload") ? "20000" :
                    start.ArgumentList.Contains("--dev-edit") ? "2400" : start.ArgumentList.Contains("--dev-inspect") ? "1500" : "110",
                "--press", vehicle ? "LX=255@60+40,L3@460+3,R3@460+3,CROSS@470+2" : roam ? "LX=255@60+40" : "L1@66+43", "--screenshot", Path.Combine(smokeOutput, "flight.png") })
                start.ArgumentList.Add(arg);
            if (SmokeGameView && start.ArgumentList.Contains("--dev-inspect"))
            {
                start.ArgumentList.Remove("--headless");
                start.Environment.Remove("SLY2N_HIDDENWINDOW");
            }
            File.WriteAllLines(Path.Combine(smokeOutput, "arguments.txt"), start.ArgumentList);
        }
    }

    private static async Task<(string[] Output,string[] Errors)> ReadLibraryOutput(Process process,string? smokeOutput,
        Action<string>? observe = null)
    {
        var trace = new System.Collections.Concurrent.ConcurrentQueue<string>();
        void Record(string line)
        {
            trace.Enqueue(line);
            observe?.Invoke(line);
        }
        var output = SafeHousePlaytest.ReadOutput(process.StandardOutput, smokeOutput == null ? null : Record);
        var errors = SafeHousePlaytest.ReadOutput(process.StandardError, smokeOutput == null ? null : Record);
        var completed = Task.WhenAll(process.WaitForExitAsync(), output, errors);
        if (smokeOutput == null) await completed;
        else
        {
            try { await completed.WaitAsync(TimeSpan.FromMinutes(3)); }
            catch (TimeoutException)
            {
                if (!process.HasExited) process.Kill(entireProcessTree: true);
                await completed;
                throw;
            }
            File.WriteAllLines(Path.Combine(smokeOutput, "game.log"), trace);
            if (process.ExitCode != 0) throw new InvalidOperationException($"Library test exited with {process.ExitCode}.");
        }
        return (await output, await errors);
    }
    private static string VerifyFreeRoam(string path)
    {
        var log = File.ReadAllText(Path.Combine(path, "game.log"));
        if (!log.Split('\n').Any(s => s.StartsWith("cmtick   policy ") && s.Contains("focus 24")) ||
            log.Contains("cpp 10 focus -1") || !log.Contains("mod free roam: v_ext ready") || !log.Contains("world 3 v_ext loaded") ||
            !log.Split('\n').Any(s => s.StartsWith("hz 90 ") && s.Contains("state 1 ") && s.Contains("floor 1 ") && !s.Contains("vel 0.00 0.00 ")) ||
            log.Contains("quarantined") || log.Contains("mod test world:") || !File.Exists(Path.Combine(path, "flight.png")))
            throw new InvalidOperationException("Venice free movement was not confirmed. See " + path);
        return log;
    }

    private string? smokeF5Output;
    private Task? smokeF5Run;

    private async Task SendPlaytestShortcut(string path)
    {
        if (!IsSmokeTest()) throw new InvalidOperationException();
        var key = new System.Windows.Input.KeyEventArgs(System.Windows.Input.Keyboard.PrimaryDevice,
            System.Windows.PresentationSource.FromVisual(this)!, Environment.TickCount, System.Windows.Input.Key.F5)
            { RoutedEvent = System.Windows.Input.Keyboard.PreviewKeyDownEvent };
        smokeF5Run = null;
        smokeF5Output = path;
        try { RaiseEvent(key); }
        finally { smokeF5Output = null; }
        if (!key.Handled || smokeF5Run == null) throw new InvalidOperationException("The WPF F5 shortcut did not start a mod test.");
        await smokeF5Run;
        smokeF5Run = null;
        if (activePlayWindow != null || liveView != null || OutputPane.WorldTab.IsVisible)
            throw new InvalidOperationException("F5 retained a view or exposed inspection.");
    }

    private async Task SmokeFreeRoam(string output, string manifest, string pack, string car)
    {
        var game = SafeHouseInstallations.Parse(manifest);
        installedGames = [game];
        UseInstallation(game);
        foreach (var (kind, source) in new[] { ("jetpack", pack), ("coupe", car) })
        {
            var path = Directory.CreateDirectory(Path.Combine(output, kind)).FullName;
            Open(GuestWorkspace.Create(Path.Combine(path, "project", kind + ".slyn"), kind, source));
            if (!PreferFreeRoam || DefaultModPlaytestWorld(game)?.Code != "v_ext" || !ModTestWorldButton.IsEnabled)
                throw new InvalidOperationException("The default guest test must open Venice.");
            Show("scripts");
            UpdateLayout();
            if (!TestDestination.IsVisible || !GameToolbarButton.IsEnabled)
                throw new InvalidOperationException("Missing F5 destination picker.");
            void SetDestination(int row)
            {
                TestDestination.RaiseEvent(new System.Windows.RoutedEventArgs(System.Windows.Controls.Button.ClickEvent));
                var menu = TestDestination.ContextMenu ?? throw new InvalidOperationException("Missing launch menu.");
                ((System.Windows.Controls.MenuItem)menu.Items[row]).RaiseEvent(
                    new System.Windows.RoutedEventArgs(System.Windows.Controls.MenuItem.ClickEvent));
                menu.IsOpen = false;
            }
            SetDestination(1);
            if (PreferFreeRoam) throw new InvalidOperationException("Cannot restore normal level start.");
            SetDestination(0);
            if (!PreferFreeRoam) throw new InvalidOperationException("Cannot select free roam.");
            await Capture(Path.Combine(path, "f5-studio.png"));
            await SendPlaytestShortcut(path);
            var log = VerifyFreeRoam(path);
            if (!log.Contains("sly-runtime: active " + project!.Manifest["id"] + " ") ||
                kind == "coupe" && !log.Contains(" parked oid="))
                throw new InvalidOperationException("Missing activation in Venice for " + kind);
        }
        File.WriteAllText(Path.Combine(output, "free-roam-pass.txt"), game.Region);
    }

    private async Task SmokeDependencyF5(string output,string manifest,string jetpack,string? original = null,
        bool inspect = false, bool cameraPreview = false)
    {
        var installation = SafeHouseInstallations.Parse(manifest);
        if (installation.Region!="Europe") throw new InvalidOperationException("Choose the PAL game manifest.");
        installedGames=[installation];
        UseInstallation(installation);
        var folder=Path.GetFullPath(Path.Combine(output, Guid.NewGuid().ToString("N")));
        guestModsFolder=Path.Combine(folder,"Mods");
        Directory.CreateDirectory(guestModsFolder);
        string? dashboard=null;
        if (original!=null) {
            var pair=GuestDashboard.Create(Path.Combine(folder,"Pair"),original);
            Open(pair.Provider);
            jetpack=(await BuildActiveGuest() ?? throw new InvalidOperationException("Failed to build Jetpack.")).Package;
            dashboard=pair.Consumer;
        }
        var provider=await Task.Run(() =>
        {
            var info=GuestLibrary.Inspect(jetpack);
            if (info.Kind!="jetpack") throw new InvalidDataException("Expected Jetpack sample.");
            GuestLibrary.Install(guestModsFolder,jetpack,info.Digest);
            return GuestLibrary.Enable(guestModsFolder,info.Id,info.Digest);
        });
        var file=dashboard ?? GuestWorkspace.Create(Path.Combine(folder,"Project","Consumer.slyn"));
        Open(file);
        OpenText(GuestWorkspace.Manifest);
        var doc=System.Text.Json.Nodes.JsonNode.Parse(CodeEditor.Text)!.AsObject();
        doc["dependencies"]=System.Text.Json.JsonSerializer.SerializeToNode(new[]{new{id=provider.Id,version=">="+provider.Version}});
        CodeEditor.Text=doc.ToJsonString();
        WriteProject(file,false);
        Open(file);
        if (dashboard != null)
        {
            Show("overview");
            if (!OverviewPane.BuildPayload.Text.Contains(provider.Id) || !OverviewPane.BuildPayload.Text.Contains("services.call.") ||
                OverviewPane.ModuleCards.Items.Count != 6 || OverviewPane.BuildActions.IsVisible || !GuestPackageButton.IsVisible)
                throw new InvalidOperationException("Missing C++ project overview.");
            await Capture(Path.Combine(folder,"dashboard-overview.png"));
            Run("guestManifest");
            if (sourcePath != GuestWorkspace.Manifest) throw new InvalidOperationException("Manifest navigation failed.");
            Show("overview");
            Run("guestMain");
            if (sourcePath != "src/main.cpp" || CodeEditor.IsReadOnly) throw new InvalidOperationException("C++ navigation failed.");
            await Capture(Path.Combine(folder,"dashboard-source.png"));
        }
        if (inspect && (!DevInspectMenu.IsEnabled || DevInspectMenu.Visibility != System.Windows.Visibility.Visible))
            throw new InvalidOperationException("Missing Test World inspector command.");
        if (cameraPreview && (!DevCameraMenu.IsEnabled || DevCameraMenu.Visibility != System.Windows.Visibility.Visible))
            throw new InvalidOperationException("Missing camera preview command.");
        await PlaytestAsync(testWorld:true, dependencyProof:folder, inspect:inspect, cameraPreview:cameraPreview);
        if (!inspect && (OutputPane.EventTab.IsVisible || OutputPane.EventHistory.Count != 0 ||
            OutputPane.ProfileTab.IsVisible || OutputPane.ProfileSample != null))
            throw new InvalidOperationException("Ordinary F5 exposed developer monitors.");
        if (inspect)
        {
            if (lastInspection is not { InWorld:true, Frame:>0, WorldSerial:>0, Read:true } snapshot ||
                snapshot.Write != cameraPreview || OutputPane.CameraPanel.IsVisible ||
                inspectorPid != null || !DevInspectMenu.IsEnabled || DevClient.Discover().Contains(snapshot.Pid))
                throw new InvalidOperationException("Expected correct inspection grant and clean disconnect.");
            if (snapshot.World is not { Record:4, Camera:not null, PlayerPosition:not null, PlayerMatrix:not null } captured ||
                !captured.Entities.Any(row => row.Controlled && row.Oid == 24) ||
                OutputPane.WorldRefresh.IsEnabled || !OutputPane.WorldPanel.IsVisible ||
                OutputPane.WorldObjects.Items.Count != captured.Entities.Length)
                throw new InvalidOperationException("Missing the controlled actor, camera or inspector pane.");
            OutputPane.WorldQuery.Text = "OID 24 ";
            if (OutputPane.WorldObjects.Items.Count == 0) throw new InvalidOperationException("Object query failed.");
            OutputPane.WorldQuery.Text = "none";
            if (OutputPane.WorldObjects.Items.Count != 0) throw new InvalidOperationException("Object filter failed.");
            OutputPane.WorldQuery.Clear();
            File.WriteAllText(Path.Combine(folder,"inspection.json"), System.Text.Json.JsonSerializer.Serialize(snapshot));
            await Capture(Path.Combine(folder,"inspection.png"));
            Run("language-en");
            Width=1080;
            Height=740;
            await Capture(Path.Combine(folder,"inspection-en.png"));
            OutputPane.ShowBuildLog();
            if (OutputPane.WorldPanel.IsVisible || !OutputPane.LogPanel.IsVisible)
                throw new InvalidOperationException("Build log hidden by the inspection tab.");
        }
        var log=File.ReadAllText(Path.Combine(folder,"game.log"));
        var actual=log.IndexOf("sly-runtime: active "+provider.Id+" ",StringComparison.Ordinal);
        var user=log.IndexOf("sly-runtime: active "+doc["id"]+" ",StringComparison.Ordinal);
        if (playtestRunning || actual<0 || user<=actual || !log.Contains("jetpack: start") || !log.Contains("jetpack: stop") ||
            !(dashboard==null ? log.Contains("HUD 19 bytes") : provider.ProvidesService && log.Contains("ability: 86 behavior frame responses")) || log.Contains("quarantined") || !File.Exists(Path.Combine(folder,"flight.png")))
            throw new InvalidOperationException("Expected both guest effects in F5 Test World.");
        if (!inspect)
        {
            var roam = Directory.CreateDirectory(Path.Combine(folder, "free-roam")).FullName;
            await PlaytestAsync(dependencyProof:roam);
            var events = VerifyFreeRoam(roam);
            var first = events.IndexOf("sly-runtime: active "+provider.Id+" ", StringComparison.Ordinal);
            if (first < 0 || events.IndexOf("sly-runtime: active "+doc["id"]+" ", StringComparison.Ordinal) <= first)
                throw new InvalidOperationException("Dependency order did not survive gameplay staging.");
        }
        var entries=await Task.Run(()=>GuestLibrary.List(guestModsFolder));
        if(entries.Length!=1 || entries[0].Digest!=provider.Digest || !entries[0].Enabled)
            throw new InvalidOperationException("Isolated F5 modified the installed library.");
        File.WriteAllText(Path.Combine(output,"dependency-f5-pass.txt"),folder);
    }
}
