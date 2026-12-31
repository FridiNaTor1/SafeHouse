using System.Diagnostics;
using System.IO;
using System.Text.Json.Nodes;
using System.Windows.Automation;
using System.Windows.Controls;
using System.Windows.Media;

namespace SlySdk.Native;

public partial class MainWindow
{
    private bool playtestRunning;
    private bool HasPortablePlaytestChanges =>
        IsJetpackProject || HasLuaMod || HasGadgetEdits || HasCustomGadgetEdits || HasPlayerModelEdit || HasVehicleAppearance || textureMappings.Count > 0;

    private sealed record PlaytestPresentation(string Label, string ToolTip, bool Enabled, bool Original = false);

    private string ChooseGameFilesLabel => T("Kies gamebestanden…", "Choose game files…");
    private string ChooseGameFilesTip => T("Open de map met uitgepakte Sly 3-gamebestanden voor PAL of USA.",
        "Open the folder containing extracted Sly 3 game files for PAL or USA.");

    private string MissingPlaytestRuntime => T("De SafeHouse-runtime Sly3-Release.exe ontbreekt. Kies op Start een installatie met runtime.",
        "The SafeHouse runtime Sly3-Release.exe is missing. Choose an installation with a runtime on Start.");

    private PlaytestPresentation DescribePlaytestAction()
    {
        if (liveTest != null) return new($"Live test · {liveTest.Pid}",
            T("Sluit de Testwereld om de live test te stoppen.", "Close the Test World to end the live test."), false);
        if (playtestRunning) return new(T("Test loopt", "Test running"),
            T("Sluit het gamevenster om een nieuwe test te starten.", "Close the game window to start a new test."), false);
        if (PlaytestGame is not { } game) return new(ChooseGameFilesLabel, ChooseGameFilesTip, true);
        if (IsGuestProject && !GuestPlayableAfterSave(game))
        {
            if (GuestLevelParts.MissingLevels(project!) is { Length: > 0 } missing)
                return new(T("Vul levels aan", "Complete levels"), GuestMissingLevelMessage(missing), false);
            var editions = GuestEditions(project!);
            if (editions.Count == 0)
                return new(T("Controleer editie", "Check edition"),
                    T("Het bewerkte level en dit project hebben geen gemeenschappelijke editie.",
                        "The edited level and this project have no matching edition."), false);
            var required = string.Join(" / ", editions.Select(r => r == "Europe" ? "PAL" : r));
            return new(T($"Kies {required}…", $"Choose {required}…"),
                T("Deze mod gebruikt gegevens uit één editie. Kies de bijbehorende installatie op Start.",
                    "This mod targets a specific edition. Choose the matching installation on Start."), true);
        }
        if ((PlayDesignedLevel || IsGuestProject) && !File.Exists(SafeHouseInstallations.GuestRuntime(game).RuntimePath))
            return new(ShortcutTip("Test mod (F5)", "Test mod (F5)"), MissingPlaytestRuntime, false);
        if (PlayDesignedLevel)
            return new(ShortcutTip("Speel level (F5)","Play level (F5)"), $"{GameLabel(game)} · " +
                T("Test je eigen kaart met NPC-routes in een apart profiel.","Play your custom map and NPC routes in an isolated profile."), true);
        if (ObjectSamples.Mode(project) is { } mode)
            return new(ShortcutTip(mode == "water" ? "Watertest (F5)" : mode == "ground" ? "Rijtest (F5)" : "Vliegtest (F5)",
                                    mode == "water" ? "Water test (F5)" : mode == "ground" ? "Drive test (F5)" : "Flight test (F5)"),
                T("Bouw dit C++-object en bestuur het in de aparte Testwereld.", "Build this C++ object and pilot it in an isolated Test World."),
                guestCancellation is null);
        if (SeaTrial.IsProject(project)) return new(ShortcutTip("Zeeproef (F5)", "Sea trial (F5)"),
            HasPatrols ? T("Test je wereldkaart en opgeslagen patrouilleroutes op zee met een apart testprofiel.",
                "Test your world map and saved patrol routes at sea with a separate profile.") :
            T("Bouw de WASM-mod en vaar in p_at_sea met je wereldkaart, zonder tegenstanders en met een apart testprofiel.",
              "Build the WASM mod and sail in p_at_sea with your world map, no opponents and a separate test profile."),
            guestCancellation is null);
        if (ArenaTestWorld) return new(ShortcutTip("Testwereld (F5)", "Test World (F5)"),
            $"{GameLabel(game)} · {ArenaHint}", guestCancellation is null);
        if (IsGuestProject) return new(ShortcutTip("Test mod (F5)", "Test mod (F5)"),
            $"{GameLabel(game)} · {ModDestination(game)}\n" + T("Bouw en test de WASM-mod met een apart profiel.", "Build and test the WASM mod in a separate profile."),
            guestCancellation is null);

        var archive = project;
        var pose = ActiveRigPose;
        var portable = archive is not null && (HasPortablePlaytestChanges || pose is not null);
        var pendingWorld = nativeWorldSession is { Ready: true, RuntimeDirty: true } dirty ? dirty.Game.Region : null;
        var atmosphere = SafeHouseNativeWorldProject.HasAtmosphere(archive, game, CurrentPlaytestWorld);
        var nativeWorld = SafeHouseNativeWorldProject.HasSaved(archive) || atmosphere;
        var splice = archive is null ? [] : SafeHouseSpliceScripts.Changed(archive);
        var mod = archive is not null && (portable || pendingWorld is not null || nativeWorld || worldEdits.Count > 0 || splice.Length > 0);
        var label = mod ? ShortcutTip("Test mod (F5)", "Test mod (F5)") : ShortcutTip("Test origineel (F5)", "Test original (F5)");
        if (atmosphere) label = ShortcutTip("Test level (F5)", "Test level (F5)");
        if (pose is not null) label = ShortcutTip("Test pose (F5)", "Test pose (F5)");
        var runtime = PlayableEditor != null ? SafeHouseInstallations.GuestRuntime(game) : PlaytestInstallation(game, false);
        if (!File.Exists(runtime.RuntimePath)) return new(label, MissingPlaytestRuntime, false);
        if (mod && (!archive!.Regions.Contains(game.Region, StringComparer.OrdinalIgnoreCase)
            || (!portable && !atmosphere && pendingWorld != game.Region && SafeHouseNativeWorldProject.Count(archive, game) == 0
                && !worldEdits.Any(edit => edit.Region == game.Region) && !splice.Any(edit => edit.Origin.Region == game.Region))))
            return new(label, T("Kies op Start de PAL- of USA-editie waarvoor deze mod spelwijzigingen bevat.",
                "On Start, choose the PAL or USA edition with the mod’s game changes."), false);

        var destination = mod ? ModDestination(game) : PlaytestTarget(CurrentPlaytestWorld);
        var detail = mod ? PlaytestChanges(game, splice.Count(edit => edit.Origin.Region == game.Region))
            : T("Start het originele spel in een apart testprofiel.", "Start the original game in a separate test profile.");
        if (pose is not null) detail = PoseTestHint(pose);
        return new(label, $"{GameLabel(game)} · {destination}\n{detail}", true, Original: !mod);
    }

    // If a runtime is missing, a portable project may still use the other installed edition.
    // Never switch out from under a level edit, running build or live test.
    private SafeHouseInstallations.Installation? PlaytestGame =>
        project == null || activeInstallation == null || nativeWorldSession != null || guestCancellation != null ||
        liveTest != null || playtestRunning || savingNativeWorld || worldEdits.Count != 0
            ? activeInstallation : ProjectInstallation(project, activeInstallation) ?? activeInstallation;

    private void RunPlaytestAction()
    {
        if (playtestRunning || preparingEditorPlay) return;
        if (rayCheck != null)
        {
            LogBuild(T("Wacht op de Vulkan-test of annuleer hem.", "Wait for the Vulkan test or cancel it."), OutputLevel.Warning);
            return;
        }
        if (ShaderPreview.IsCapturing)
        {
            LogBuild(T("Wacht op de beeldopname of annuleer ze in Shader Studio.",
                "Wait for the frame capture or cancel it in Shader Studio."), OutputLevel.Warning);
            return;
        }
        SyncNativeAtmosphere();
        if (activeInstallation is null) { BrowseInstallation(); return; }
        if (PlaytestGame is { } compatible && compatible != activeInstallation)
        {
            activeInstallation = compatible;
            indexedTextureDirectory = null;
            ResetWorldSelection();
            UpdateInstallationControls();
            UpdateTree();
            LogBuild(T($"Game voor deze test · {GameLabel(compatible)}", $"Game for this test · {GameLabel(compatible)}"));
        }
        if (IsGuestProject && !GuestPlayableAfterSave(activeInstallation))
        {
            if (GuestLevelParts.MissingLevels(project!) is { Length: > 0 } missing)
                LogBuild(GuestMissingLevelMessage(missing),OutputLevel.Warning);
            else Run("game-settings");
            return;
        }
        if (PlayableEditor is { } view && smokeF5Output == null)
        {
            currentEditorPlay = PlayCurrentLevel(view);
            return;
        }
        var action = DescribePlaytestAction();
        if (action is { Enabled: true, Original: true } && SafeHouseNativeWorldProject.HasAtmosphere(project))
            WarnDifferentAtmosphereLevel(CurrentPlaytestWorld);
        if (action.Enabled && smokeF5Output != null && IsSmokeTest())
            smokeF5Run = PlaytestAsync(originalWorld: action.Original, dependencyProof: smokeF5Output);
        else if (action.Enabled) StartPlaytest(originalWorld: action.Original);
        else LogBuild(action.ToolTip, OutputLevel.Warning);
    }

    private void UpdatePlaytestControls()
    {
        UpdateExportControl();
        UpdateLevelDesignCommands();
        UpdateEnvironmentAction();
        NewGuestLevelMenu.Visibility = CanCopyGuestLevel ? System.Windows.Visibility.Visible : System.Windows.Visibility.Collapsed;
        NewGuestLevelMenu.IsEnabled = !savingNativeWorld && !playtestRunning;
        var action = DescribePlaytestAction();
        FreeRoamMenu.Header = ShortcutTip("Vrij rondlopen in Venetië (F5)", "Free roam in Venice (F5)");
        RuntimeLuaMenu.IsEnabled = !IsGuestProject && !playtestRunning;
        RuntimeLuaMenu.ToolTip = IsGuestProject
            ? T("Kies Project → Leeg project voor Lua.", "Choose Project → Blank project for Lua.") : null;
        ToolTipService.SetShowOnDisabled(RuntimeLuaMenu, true);
        FreeRoamMenu.ToolTip = ArenaTestWorld ? ArenaHint : ObjectSamples.Mode(project) is { } vehicleMode
            ? VehicleTestLocation(vehicleMode)
            : LevelBoundTest
            ? T("Dit project test het bijbehorende level. Vrij rondlopen is beschikbaar voor losse mods.",
                "This project tests its own level. Free roam is available for standalone mods.")
            : FreeRoamHint;
        FreeRoamMenu.IsEnabled = !playtestRunning && project != null && !action.Original && !LevelBoundTest && !ArenaTestWorld;
        TestDestination.Visibility = FreeRoamMenu.IsEnabled && action.Enabled && activeInstallation is { } selectedGame
            && selectedGame.Worlds.Any(w => w.Code == "v_ext") && project!.Regions.Contains(selectedGame.Region)
            ? System.Windows.Visibility.Visible : System.Windows.Visibility.Collapsed;
        TestDestination.ToolTip = ShortcutTip("Startpunt voor F5 kiezen", "Choose where F5 starts") + " \u00b7 " +
            (PreferFreeRoam ? FreeRoamLabel : T("Normale levelstart", "Normal level start"));
        AutomationProperties.SetName(TestDestination, (string)TestDestination.ToolTip);
        ToolTipService.SetShowOnDisabled(FreeRoamMenu, true);
        DefaultPlaytestMenu.Header = GameToolbarLabel.Text = action.Label;
        GameToolbarGlyph.Data = (Geometry)FindResource(activeInstallation is null && !playtestRunning ? "FolderIcon" : "PlayIcon");
        GameToolbarButton.IsEnabled = DefaultPlaytestMenu.IsEnabled = action.Enabled;
        GameToolbarButton.ToolTip = DefaultPlaytestMenu.ToolTip = action.ToolTip;
        AutomationProperties.SetName(GameToolbarButton, action.Label);
        UpdateLiveGameButton();
        if (ShaderEditing) UpdateShaderTest();
        ToolTipService.SetShowOnDisabled(GameToolbarButton, true);
        ToolTipService.SetShowOnDisabled(DefaultPlaytestMenu, true);
        UpdateTestWorldControls();
        RefreshProjectOverview();
    }

    // Use the same test floor for classic and WASM projects. F5 outside
    // the sandbox still uses the selected game or explicit developer build.
    private SafeHouseInstallations.Installation PlaytestInstallation(SafeHouseInstallations.Installation game, bool testWorld,
        SafeHouseInstallations.World? target = null, bool originalWorld = false)
        => testWorld || IsGuestProject || (!originalWorld && SafeHouseNativeWorldProject.HasAtmosphere(project, game)
            && SafeHouseNativeWorldProject.HasAtmosphere(project, game, target ?? DefaultModPlaytestWorld(game)))
            ? SafeHouseInstallations.GuestRuntime(game) : game;

    private void WarnDifferentAtmosphereLevel(SafeHouseInstallations.World? world)
    {
        var target = PlaytestTarget(world);
        LogBuild(T($"Geen omgevingswijzigingen voor {target} in deze editie. Kies ‘Test dit level’ bij het bewerkte level.",
            $"No environment edits for {target} in this edition. Choose ‘Playtest this level’ on the edited level."), OutputLevel.Warning);
    }

    private string PoseTestHint(BrowserItem item) => T(
        $"{item.Label} · Test de vaste pose met Sly’s besturing. Schakel Skelet uit voor de gewone modtest. Koppel de pose voor export.",
        $"{item.Label} · Test the fixed pose with Sly’s controls. Turn off Skeleton for a regular mod test. Link the pose to export it.");

    private void UpdateTestWorldControls()
    {
        var reason = playtestRunning ? T("Sluit de actieve test om de Testwereld te starten.",
            "Close the active test to start the Test World.")
            : activeInstallation is null ? ChooseGameFilesTip
            : IsGuestProject && !GuestEditionMatches(project!, activeInstallation) ? T("Kies de juiste editie op Start.", "Choose the matching edition on Start.")
            : IsGuestProject && RequiresOriginalLevel ? GuestLevelTestHint
            : guestCancellation != null ? T("Wacht tot de build klaar is.", "Wait until the build finishes.")
            : !File.Exists(PlaytestInstallation(activeInstallation, testWorld: true).RuntimePath) ? MissingPlaytestRuntime
            : HasVehicleAppearance && !HasVehicleAddon ? ShortcutTip("Test dit RC-model met F5 in de originele RC-scène.",
                "Use F5 to test this RC model in the original RC scenario.")
            : null;
        UpdateInspectorAction(reason);
        UpdateLiveTestAction(reason);
        ModTestWorldButton.IsEnabled = ModTestWorldMenu.IsEnabled = reason is null;
        var pose = ActiveRigPose;
        ModTestWorldMenu.Header = ModTestWorldLabel.Text = PlayDesignedLevel && pose is null
            ? T("Speel level", "Play level") : pose is null ? T("Testwereld", "Test world") : T("Pose in testwereld", "Pose in Test World");
        AutomationProperties.SetName(ModTestWorldButton, ModTestWorldLabel.Text);
        ModTestWorldButton.ToolTip = ModTestWorldMenu.ToolTip = reason
            ?? (ArenaTestWorld && pose is null ? ArenaHint : null)
            ?? (PlayDesignedLevel && pose is null ? DescribePlaytestAction().ToolTip : null)
            ?? (ObjectSamples.Mode(project) is not null ? DescribePlaytestAction().ToolTip : null)
            ?? (pose is null ? T("Start een oefenwereld met een lege vloer.", "Start a practice world with an empty floor.") : PoseTestHint(pose));
        ToolTipService.SetShowOnDisabled(ModTestWorldButton, true);
        ToolTipService.SetShowOnDisabled(ModTestWorldMenu, true);
    }

    private string PlaytestChanges(SafeHouseInstallations.Installation game, int scripts)
    {
        var worlds = worldEdits.Count(edit => edit.Region == game.Region) + SafeHouseNativeWorldProject.Count(project, game);
        var features = new List<string>();
        if (SafeHouseNativeWorldProject.HasAtmosphere(project, game, CurrentPlaytestWorld))
            features.Add(T("Levelomgeving", "Level environment"));
        if (HasCustomGadgetEdits) features.Add(T("Eigen gadgets", "Custom gadgets"));
        if (HasPlayerModelEdit) features.Add(T("Eigen speelbaar model", "Custom playable model"));
        if (HasVehicleAppearance) features.Add(HasVehicleAddon ? T("Bestuurbaar voertuig", "Drivable vehicle")
            : T("Eigen RC-model", "Custom RC model"));
        if (HasGadgetEdits) features.Add(T("Gadgetinstellingen", "Gadget settings"));
        if (HasLuaMod) features.Add(T("Lua-wereldhook", "Lua world hook"));
        if (nativeWorldSession is { Ready: true, RuntimeDirty: true } dirty && dirty.Game.Region == game.Region)
            features.Add(T("Open levelwijzigingen", "Open level edits"));
        if (features.Count > 0)
        {
            features.Add(T($"{worlds} wereldwijzigingen · {scripts} Splice · {textureMappings.Count} textures",
                $"{worlds} world edits · {scripts} Splice · {textureMappings.Count} textures"));
            return string.Join(" · ", features);
        }
        return worlds > 0 || scripts > 0 || textureMappings.Count > 0
            ? T($"{worlds} wereldwijzigingen · {scripts} Splice · {textureMappings.Count} texturevervangingen",
                $"{worlds} world edits · {scripts} Splice · {textureMappings.Count} texture replacements")
            : T("Bouw en start het modproject.", "Build and launch the mod project.");
    }

    private void UpdateExportControl()
    {
        UpdateGuestToolbar();
        bool level = ExportsDesignedLevel;
        bool nativeMod = level || IsGuestProject || IsJetpackProject || HasLuaMod || HasGadgetEdits || HasCustomGadgetEdits || HasPlayerModelEdit || HasVehicleAppearance
            || worldEdits.Count > 0 || HasSpliceEdits || textureMappings.Count > 0
            || SafeHouseNativeWorldProject.HasSaved(project) || SafeHouseNativeWorldProject.HasAtmosphere(project)
            || nativeWorldSession is { Ready: true, RuntimeDirty: true };
        ExportPlayableMenu.Visibility = nativeMod ? System.Windows.Visibility.Visible : System.Windows.Visibility.Collapsed;
        RefreshWorkBar();
        ExportActionLabel.Text = level ? T("Exporteer level", "Export level") : nativeMod ? T("Exporteer mod", "Export mod")
            : T("Deel project", "Share project");
        ExportActionButton.IsEnabled = project is not null && guestCancellation is null && !buildingLuaMod && (!IsJetpackProject || !buildingWorldMod);
        ExportActionButton.ToolTip = level ? LevelExportHint : nativeMod
            ? T("Bouw de speelbare wijzigingen voor je actieve SafeHouse-installatie.", "Build playable changes for your active SafeHouse installation.")
            : T("Deel de bewerkbare SDK-bron, inclusief scène, modellen en scripts.", "Share editable SDK sources, including your scene, models and scripts.");
    }

    private string PlaytestTarget(SafeHouseInstallations.World? world) =>
        world?.Code ?? T("Start van de game", "Game boot");

    private string FreeRoamHint => T(
        "Start in Veneti\u00eb zonder de introductie. Zet uit voor de normale levelstart. Levelwijzigingen, Splice en RC-tests behouden hun eigen start.",
        "Start in Venice without the intro. Turn off for a normal level start. Level edits, Splice and RC tests keep their own start.");
    private bool RequiresOriginalLevel => SeaTrial.IsProject(project) || HasVehicleAppearance && !HasVehicleAddon || worldEdits.Count > 0 ||
        nativeWorldSession is { Ready: true, RuntimeDirty: true } || SafeHouseNativeWorldProject.HasSaved(project) || HasSpliceEdits;
    private string VehicleTestLocation(string mode) => mode switch
    {
        "water" => T("Testwereld · Watertest", "Test World · Water test"),
        "ground" => T("Testwereld · Rijtest", "Test World · Drive test"),
        _ => T("Testwereld · Vliegtest", "Test World · Flight test")
    };
    private string VehicleTestHint(string mode) => VehicleTestLocation(mode) + " · " +
        ShortcutTip("Start met F5.", "Press F5 to start.");
    private string BoundPlaytestHint => ObjectSamples.Mode(project) is { } mode
        ? VehicleTestHint(mode) : GuestLevelTestHint;
    private bool LevelBoundTest => PlayDesignedLevel || RequiresOriginalLevel || ObjectSamples.Mode(project) != null
        || activeInstallation is { } game && SafeHouseNativeWorldProject.HasAtmosphere(project, game, CurrentPlaytestWorld);
    // Both samples require the stock flat floor. Identify the editable copies
    // by their companion assets and headers, even after changing their mod ID.
    // Keep Live Test available and do not mutate the user's free-roam preference.
    private bool ArenaTestWorld => project is { } p && IsGuestProject &&
        p.Entries.ContainsKey("files/assets/mod/pip.glb") && p.Entries.ContainsKey("files/assets/mod/cinder.glb") &&
        ((p.Entries.ContainsKey("include/duel.h") && p.Entries.ContainsKey("include/hud.h") &&
          (p.Entries.ContainsKey("files/assets/mod/ring.glb") || p.Entries.ContainsKey("files/assets/mod/sly-arena-v1.glb"))) ||
         (p.Entries.ContainsKey("include/npc.h") && p.Entries.ContainsKey("include/boss.h"))) &&
        GuestBehavior.Kind(p) == null && !LevelBoundTest && !HasPipeline(p) &&
        !SafeHouseNativeWorldProject.HasAtmosphere(p);
    private string ArenaHint => project!.Entries.ContainsKey("include/duel.h")
        ? T("Houd L3 ingedrukt en tik op L1 om Pip te besturen. Standaard op pc is dat Tab + 1.",
            "Hold L3 and tap L1 to control Pip. Default keyboard shortcut is Tab + 1.")
        : T("Pip vecht automatisch. Tik op L1 om hem terug te roepen of opnieuw te sturen. Standaard op pc is dat 1.",
            "Pip fights automatically. Tap L1 to recall or send him. Default keyboard key is 1.");
    private bool PreferFreeRoam => FreeRoamMenu.IsChecked && !LevelBoundTest && !ArenaTestWorld;
    private string FreeRoamLabel => T("Veneti\u00eb \u00b7 vrij rondlopen", "Venice \u00b7 free roam");
    private void ToggleFreeRoam(object sender, System.Windows.RoutedEventArgs e) => UpdatePlaytestControls();

    private void OpenTestDestination(object sender, System.Windows.RoutedEventArgs args)
    {
        if (!FreeRoamMenu.IsEnabled || activeInstallation is not { } game) return;
        var menu = new ContextMenu
        {
            PlacementTarget = TestDestination,
            Placement = System.Windows.Controls.Primitives.PlacementMode.Bottom
        };
        var free = new MenuItem { Header = FreeRoamLabel, IsChecked = PreferFreeRoam, ToolTip = FreeRoamHint };
        var level = new MenuItem { Header = T("Normale levelstart", "Normal level start"), IsChecked = !PreferFreeRoam,
            ToolTip = T("Gebruik het gekozen level met de normale intro.", "Use the selected level with its usual intro.") };
        free.Click += (_, _) => SelectStart(true);
        level.Click += (_, _) => SelectStart(false);
        menu.Items.Add(free);
        menu.Items.Add(level);
        TestDestination.ContextMenu = menu;
        menu.Closed += (_, _) => { if (TestDestination.ContextMenu == menu) TestDestination.ContextMenu = null; };
        menu.IsOpen = true;

        void SelectStart(bool useFreeRoam)
        {
            FreeRoamMenu.IsChecked = useFreeRoam;
            UpdatePlaytestControls();
            Log(ShortcutKey("playtest") + " \u00b7 " + (PreferFreeRoam ? FreeRoamLabel : PlaytestTarget(DefaultModPlaytestWorld(game))));
        }
    }

    private string ModDestination(SafeHouseInstallations.Installation game) =>
        PreferFreeRoam ? FreeRoamLabel + " (v_ext)\n" + FreeRoamHint : PlaytestTarget(DefaultModPlaytestWorld(game));

    private SafeHouseInstallations.World? SuggestedGameplayWorld(SafeHouseInstallations.Installation game)
    {
        var code = IsGuestProject || HasPortablePlaytestChanges || ActiveRigPose != null ? "v_ext" : null;
        if (code is null) return null;
        return game.Worlds.FirstOrDefault(world => world.Code == code)
            ?? game.Worlds.FirstOrDefault(world => world.Record > 0 && world.Code is not ("dvd_menu" or "sampler_menu"));
    }

    private SafeHouseInstallations.World? DefaultModPlaytestWorld(SafeHouseInstallations.Installation game)
    {
        if (HasVehicleAppearance && !HasVehicleAddon
            && game.Worlds.FirstOrDefault(world => world.Code == SafeHouseVehicleAppearance.World) is { } rc)
            return rc;
        if (PreferFreeRoam) return game.Worlds.FirstOrDefault(w => w.Code == "v_ext");
        var selected = CurrentPlaytestWorld;
        if (LevelBoundTest && project is { } archive)
        {
            // A reopened project can have a saved level and no active editor.
            var changed = worldEdits.Where(d => d.Region == game.Region).Select(d => d.Record)
                .Concat(SafeHouseSpliceScripts.Changed(archive).Where(d => d.Origin.Region == game.Region).Select(d => d.Origin.Record))
                .ToHashSet();
            if (nativeWorldSession is { Ready: true, RuntimeDirty: true } dirty && dirty.Game.Region == game.Region)
                return dirty.World;
            bool IsEdited(SafeHouseInstallations.World w) => changed.Contains(w.Record)
                || SafeHouseNativeWorldProject.Count(archive, game, w) != 0
                || SafeHouseNativeWorldProject.HasAtmosphere(archive, game, w);
            if (selected == null || !IsEdited(selected))
                selected = game.Worlds.FirstOrDefault(IsEdited) ?? selected;
        }
        if ((IsGuestProject || HasLuaMod || HasVehicleAddon || HasPlayerModelEdit || ActiveRigPose != null) && selected?.Code is ("dvd_menu" or "sampler_menu")) selected = null;
        return selected ?? SuggestedGameplayWorld(game);
    }

    private async void StartPlaytest(SafeHouseInstallations.World? target = null, bool originalWorld = false,
        string? runtimeOverride = null, IReadOnlyList<string>? runtimeDependencyDirectories = null, bool testWorld = false)
        => await PlaytestAsync(target, originalWorld, runtimeOverride, runtimeDependencyDirectories, testWorld);

    private async Task PlaytestAsync(SafeHouseInstallations.World? target = null, bool originalWorld = false,
        string? runtimeOverride = null, IReadOnlyList<string>? runtimeDependencyDirectories = null, bool testWorld = false,
        string? dependencyProof = null, bool inspect = false, bool cameraPreview = false, bool liveReload = false,
        bool? seaTrialAi = null, int? seaActor = null, ActorTest? actorTest = null,
        NativeWorldSession? editorSession = null, EditorPlayHost? inEditor = null)
    {
        if (playtestRunning) return;
        if (rayCheck != null) return;
        // The level context menu and Test World bypass the F5 presentation.
        // Capture their latest gesture before deciding the target, runtime and project.
        if (!originalWorld && (target != null || testWorld || runtimeOverride != null))
        {
            try { SyncNativeAtmosphere(); }
            catch (Exception issue) when (dependencyProof == null) { LogBuild(issue.Message, OutputLevel.Error); return; }
        }
        var objectMode = originalWorld ? null : ObjectSamples.Mode(project);
        bool localModel = objectMode != null && VehicleModelEdits.Linked(project);
        var sea = SeaTrial.Select(project, originalWorld, testWorld, target, runtimeOverride, seaTrialAi, seaActor);
        bool levelTest = PlayDesignedLevel && !originalWorld && target == null && runtimeOverride == null
            && objectMode == null && sea == null && (!testWorld || ActiveRigPose == null);
        var arenaHint = !originalWorld && target == null && runtimeOverride == null && ArenaTestWorld ? ArenaHint : null;
        if (objectMode != null || sea != null || levelTest || arenaHint != null) testWorld = true;
        var game = activeInstallation;
        if (game is not null) game = inEditor != null ? SafeHouseInstallations.GuestRuntime(game)
            : PlaytestInstallation(game, testWorld, target, originalWorld);
        if (game is not null && runtimeOverride is not null)
            game = game with { RuntimePath = runtimeOverride, RuntimeDependencyDirectories = runtimeDependencyDirectories };
        if (game is null || !File.Exists(game.RuntimePath))
        {
            LogBuild(game is null ? ChooseGameFilesTip : MissingPlaytestRuntime, OutputLevel.Warning);
            return;
        }

        var guest = !originalWorld && IsGuestProject;
        if (guest && HasPipeline(project) && testWorld)
        {
            Status.Text = ShortcutTip("Gebruik F5 voor het v2-project.", "Use F5 for the v2 project.");
            LogBuild(Status.Text, OutputLevel.Warning);
            return;
        }
        if (liveReload && (!guest || !inspect || cameraPreview)) throw new InvalidOperationException("Invalid live test mode.");
        if (guest) {
            if (guestCancellation is not null || originalWorld || runtimeOverride is not null) return;
            if ((inspect || cameraPreview || liveReload) && !testWorld)
                throw new InvalidOperationException("Developer tools require Test World.");
        }
        // Capture the destination before any asynchronous build, save or permission dialog.
        var editorVenice = editorSession != null && target is { Code: "v_ext", Record: 3 } && !testWorld;
        var freeRoam = !testWorld && !originalWorld && target == null && runtimeOverride == null && PreferFreeRoam;
        var actorInVenice = actorTest != null && target is { Code: "v_ext", Record: 3 };
        var world = levelTest ? game.Worlds.FirstOrDefault(item => item == LevelAtmosphere.World)
            : testWorld ? game.Worlds.FirstOrDefault(item => item.Code == (sea != null ? SeaTrial.World : "v_canal"))
            : target ?? (originalWorld ? CurrentPlaytestWorld : DefaultModPlaytestWorld(game));
        var editSource = originalWorld ? null : project;
        int shaderSession = projectSession;
        bool shaderTest = guest && !testWorld && editSource != null && GuestShaders.Present(editSource);
        var captureDestination = shaderTest && HasPipeline(editSource) ? TakeReplay() : null;
        ReplayJob? captureJob = null;
        TaskCompletionSource<bool>? captureEnd = null;
        Task? captureWork = null;
        bool proveShaderLink = shaderTest && dependencyProof != null && (shaderLiveProof || inEditor == ShaderGame) && IsSmokeTest();
        bool linkShader = shaderTest && (dependencyProof == null || proveShaderLink) &&
            ShaderLive.IsChecked == true;
        var shaderStarter = linkShader ? editSource!.Snapshot() : null;
        var pose = originalWorld || runtimeOverride != null ? null : ActiveRigPose;
        DirectoryInfo? session = null;
        var previousOutputHeight = Shell.RowDefinitions[4].Height;
        OutputPane.ResetInspection();
        playtestRunning = true;
        UpdatePlaytestControls();
        try
        {
            if (linkShader && (runtimeOverride != null || liveReload || !ShaderLiveSource.Allowed(shaderStarter)))
                throw new InvalidOperationException(ShaderStarterWarning);
            using var shaderHost = shaderTest && HasPipeline(editSource)
                ? await ShaderRuntimePair.Open(game.RuntimePath, PipelinePlaytestWarning) : null;
            if (linkShader && shaderHost == null)
            {
                string kind = game.RuntimePath == SafeHouseInstallations.GuestRuntimePath ? "GuestRuntime" :
                    game.RuntimePath == SafeHouseInstallations.BundledRuntimePath ? "WorldEditor" :
                    throw new InvalidOperationException(ShaderStarterWarning);
                await Task.Run(() => SafeHousePlaytest.RequireBundledRuntime(game.RuntimePath, kind));
                if (shaderSession != projectSession || project != editSource) return;
            }
            if (shaderHost != null && (shaderSession != projectSession || project != editSource)) return;
            if (guest && HasUnsupportedGuestChanges) throw new InvalidOperationException(UnsupportedGuestChanges);
            var design = levelTest ? editSource!.BuildLevelPackage(settings.Language != "en") : null;
            bool nativeLevel = false;
            if (freeRoam && world is not { Code: "v_ext", Record: 3 })
                throw new InvalidOperationException(T("Veneti\u00eb (v_ext) ontbreekt. Kies een volledige PAL- of USA-installatie.",
                    "Venice (v_ext) is missing. Choose a complete PAL or USA installation."));
            if (testWorld)
            {
                if (sea != null && (world == null || (sea.Guest ? !guest : !originalWorld)))
                    throw new InvalidOperationException(T("De zeeproef vereist p_at_sea.", "The sailing trial requires p_at_sea."));
                if (sea?.Guest == true && editSource!.Entries.ContainsKey(WorldMap.SourcePath))
                    WorldMap.Parse(editSource.ReadText(WorldMap.SourcePath), settings.Language == "nl");
                if (objectMode != null && liveReload)
                    throw new InvalidOperationException(VehicleTestHint(objectMode));
                if (world is null && levelTest)
                    throw new InvalidOperationException(T("De spelgegevens voor v_ext ontbreken voor dit level.",
                        "This level needs the original v_ext game data."));
                if (world is null)
                    throw new InvalidOperationException(T("De Testwereld heeft de originele v_canal-speldata nodig.",
                        "The test world requires the original v_canal game data."));
                if (!originalWorld && (nativeWorldSession is { Ready: true, RuntimeDirty: true } || worldEdits.Count > 0
                    || SafeHouseNativeWorldProject.HasSaved(editSource) || HasSpliceEdits))
                    throw new InvalidOperationException(ShortcutTip("Gebruik Playtest (F5) om levelwijzigingen en Splice in de originele wereld te testen.",
                        "Use Playtest (F5) to test level changes and Splice in the original world."));
            }
            else if (!originalWorld && nativeWorldSession is { Ready: true, Dirty: true } && !await SaveNativeWorldEdits()) return;
            if (!originalWorld && !ReferenceEquals(project, editSource)) return;
            if (guest && editSource != null && GuestLevelParts.MissingLevels(editSource) is { Length: > 0 } missing)
                throw new InvalidOperationException(GuestMissingLevelMessage(missing));
            if (runtimeOverride is not null)
                LogBuild(T($"Playtest gebruikt runtime · {runtimeOverride}", $"Playtest runtime · {runtimeOverride}"));
            if (freeRoam || actorInVenice || editorVenice)
                await SafeHousePlaytest.RequireCapability(game, "--mod-free-roam-support", "slyforge-mod-free-roam/1",
                    T("Werk de runtime bij of schakel vrij rondlopen uit via Build.",
                        "Update the runtime or turn off Free roam under Build."), CancellationToken.None);
            var editProject = pose is null ? editSource : PosePreview(editSource!, pose);
            var jetpack = !originalWorld && IsJetpackProject ? GetJetpackBuildPlan(editProject!, game, world) : null;
            if (jetpack is not null) world = jetpack.World;
            var testLabel = levelTest ? editSource!.Name : sea != null ? SeaTrial.World : testWorld ? T("Testwereld", "Test world") : freeRoam ? FreeRoamLabel : PlaytestTarget(world);
            var replacements = new Dictionary<string, byte[]>(StringComparer.OrdinalIgnoreCase);
            JsonObject? manifest = null;
            var luaProject = HasLuaMod ? editProject : null;
            var gadgetEdits = SafeHouseGadgetTuning.HasEdits(editProject);
            var customGadgetEdits = SafeHouseGadgetDefinitions.HasEdits(editProject);
            var playerModelEdit = SafeHousePlayerModelMod.HasEdits(editProject);
            var vehicle = SafeHouseVehicleAppearance.HasBinding(editProject);
            var vehicleAddon = SafeHouseVehicleAppearance.HasAddon(editProject);
            if (vehicle && !vehicleAddon && testWorld)
                throw new InvalidOperationException(ShortcutTip("Gebruik F5 voor je RC-model in de originele RC-scène.",
                    "Use F5 to test your RC model in the original RC scenario."));
            if (vehicle && !vehicleAddon && world?.Code != SafeHouseVehicleAppearance.World)
                throw new InvalidOperationException(T("De originele RC-scène ontbreekt. Kies Sly 3 PAL of USA met die wereld op Start.",
                    "The original RC scenario is missing. Choose Sly 3 PAL or USA with that world on Start."));
            if (vehicleAddon && !testWorld && (world is null || world.Code is "dvd_menu" or "sampler_menu"))
                throw new InvalidOperationException(T("Kies een speelbaar level of open de Testwereld voor dit voertuig.",
                    "Choose a playable level or open Test World for this vehicle."));
            var drafts = jetpack?.Drafts ?? (originalWorld ? [] : worldEdits.Where(draft => draft.Region == game.Region).ToArray());
            var scripts = jetpack?.Scripts ?? (editProject is { } source ? SafeHouseSpliceScripts.Changed(source) : []);
            if (!guest && editProject is { } archive && (luaProject is not null || gadgetEdits || customGadgetEdits || playerModelEdit || vehicle || textureMappings.Count > 0
                || worldEdits.Count > 0 || scripts.Length > 0
                || SafeHouseNativeWorldProject.HasSaved(archive)))
            {
                if (!archive.Regions.Contains(game.Region, StringComparer.OrdinalIgnoreCase))
                    throw new InvalidOperationException(T(
                        $"Dit modproject is voor {string.Join(", ", archive.Regions)}. Kies die installatie op het startscherm.",
                        $"This mod project targets {string.Join(", ", archive.Regions)}. Select that installation on the welcome screen."));

                manifest = jetpack?.Package.Manifest ?? (JsonObject)archive.Manifest.DeepClone();
                replacements = jetpack?.Textures ?? GetTextureReplacements(archive);
            }
            var snapshots = jetpack?.Snapshots ?? (editProject is { } native ? SafeHouseNativeWorldProject.Read(native, game) : []);
            var worldChangeCount = drafts.Length + snapshots.Length;

            if (testWorld)
            {
                if (design != null) nativeLevel = await UseNativeLevelPackage(game,design.HasAtmosphere);
                if (sea != null)
                    await SafeHousePlaytest.RequireCapability(game, "--mod-sea-test-support", "slyforge-mod-sea-test/1",
                        T("Deze runtime mist de zeeproef.", "This runtime lacks the sailing trial."), CancellationToken.None);
                if (objectMode != null) await RequireObjectRuntime(game, objectMode, localModel);
                await SafeHousePlaytest.RequireCapability(game, "--mod-test-world-support", "slyforge-mod-test-world/1",
                    T("Gebruik een SafeHouse-runtime met ondersteuning voor de Testwereld.",
                        "Use a SafeHouse runtime with test world support."), CancellationToken.None);
                if (luaProject is not null)
                    LogBuild(ShortcutTip("Lua ontvangt mod_test_world als wereldnaam. Gebruik F5 voor code die een origineel level nodig heeft.",
                        "Lua receives mod_test_world as its world name. Use F5 for code that needs an original level."));
                if (replacements.Count > 0)
                    LogBuild(ShortcutTip("Gebruik F5 om texturevervangingen op de originele wereldgeometrie te bekijken.",
                        "Use F5 to inspect texture replacements on the original level geometry."));
            }
            if (jetpack is null && customGadgetEdits) await RequireCustomGadgetRuntime(game, editProject!);
            if (vehicle) await SafeHouseVehicleAppearance.RequireRuntime(game, editProject);
            session = Directory.CreateTempSubdirectory("sly-sdk-playtest-");
            if (jetpack is null && playerModelEdit)
                await SafeHousePlayerModelMod.CheckRuntimeModel(game, editProject!, session,
                    T("Gebruik een SafeHouse-runtime met ondersteuning voor speelbare modellen.",
                        "Use a SafeHouse runtime with playable model support."),
                    T("SafeHouse kan deze GLB niet als speelbaar Sly-model laden.",
                        "SafeHouse could not load this GLB as a playable Sly model."), CancellationToken.None);
            string? worldArchive = null;
            SafeHouseLuaLibraries.SourceMap? luaSourceMap = null;
            if (jetpack is not null)
            {
                worldArchive = Path.Combine(session.FullName, "jetpack-playtest.sly3mod");
                LogBuild(T($"Jetpack bouwen voor Playtest · {GameLabel(game)} · {testLabel} · {jetpack.Payload}",
                    $"Building Jetpack for Playtest · {GameLabel(game)} · {testLabel} · {jetpack.Payload}"));
                luaSourceMap = await BuildJetpackPackage(jetpack, worldArchive, session);
            }
            else if (luaProject is not null)
            {
                LogBuild(T("Lua-mod bouwen voor Playtest…", "Building Lua mod for Playtest…"));
                await SafeHouseLuaMods.RequireRuntime(game, LuaRuntimeRequired);
                worldArchive = Path.Combine(session.FullName, "lua-playtest.sly3mod");
                luaSourceMap = await SafeHouseLuaMods.Build(luaProject, game, drafts, replacements, worldArchive, scripts: scripts, nativeWorlds: snapshots);
            }
            else if (!guest && (worldChangeCount > 0 || scripts.Length > 0 || gadgetEdits || customGadgetEdits || playerModelEdit || vehicle))
            {
                if (gadgetEdits)
                    await SafeHousePlaytest.RequireCapability(game, SafeHouseGadgetTuning.VersionArgument,
                        SafeHouseGadgetTuning.Version, GadgetRuntimeRequired, CancellationToken.None);
                worldArchive = Path.Combine(session.FullName, "world-playtest.sly3mod");
                LogBuild(T("Mod bouwen voor Playtest…", "Building mod for Playtest…"));
                await SafeHouseWorldMods.Build(game, drafts, manifest!, replacements, worldArchive,
                    scripts: scripts, assetEntries: editProject!.Entries, nativeWorlds: snapshots);
            }
            string? staged = null, requiredProject = null;
            GuestLibrary.Info? initial = null, stagedVehicle = null;
            bool reloadAssets = false;
            long revision = 0;
            bool worldRead = false;
            var behavior = guest ? GuestBehavior.Kind(project!) : null;
            if (guest)
            {
                if (project is not { } activeGuest || !ReferenceEquals(activeGuest, editSource) || !GuestEditionMatches(activeGuest, game))
                    throw new InvalidOperationException(T("Kies dezelfde regio als het C++-project en de levelwijzigingen.",
                        "Select the region matching the C++ project and its level edits."));
                if (snapshots.Length > 0) await RequireGuestLevelRuntime(game);
                if (liveReload)
                    await SafeHousePlaytest.RequireCapability(game, "--sly-runtime-reload-version", "sly3-runtime-reload:1",
                        ShortcutTip("Deze runtime ondersteunt geen live test. Gebruik F5 of kies een nieuwere runtime.",
                            "This runtime lacks live test support. Use F5 or choose a newer runtime."), CancellationToken.None);
                if (GuestBehavior.Extended(activeGuest))
                    await SafeHousePlaytest.RequireCapability(game, "--sly-runtime-policy-version", "sly3-runtime-policy:2",
                        T("Deze mod vereist ondersteuning voor behavior.2.", "This mod requires behavior.2 support."), CancellationToken.None);
                else if (behavior is not null)
                    await SafeHousePlaytest.RequireCapability(game, "--sly-runtime-behavior-version", "sly3-runtime-behavior:1",
                        T("Deze test vereist een SafeHouse-build met WASM behavior.1.", "This test requires a SafeHouse build with WASM behavior.1."), CancellationToken.None);
                else await SafeHousePlaytest.RequireCapability(game, "--sly-runtime-test-version", "sly3-runtime-test:0.1",
                    T("Kies een SafeHouse-testbuild met WASM ABI 0.1.", "Choose a SafeHouse test build with WASM ABI 0.1."), CancellationToken.None);
                if (!ReferenceEquals(project, editSource)) return;
                var result = await BuildActiveGuest(shaderStarter);
                if (result is null) return;
                sea = sea?.ForBuild(result, settings.Language);
                if (result.HasLevelParts != (snapshots.Length > 0))
                    throw new InvalidOperationException(T("Het level is gewijzigd. Start de test opnieuw.", "Level changed. Restart the test."));
                revision = guestRevision;
                if (liveReload)
                {
                    initial = await InspectLiveBuild(result, game.Region);
                    requiredProject = initial.Id;
                    reloadAssets = result.UsesCommands && GuestReload.AllowsPrivateAssets(initial) &&
                        await SafeHousePlaytest.SupportsLiveAssets(game);
                }
                if (result.WorldRead)
                {
                    await SafeHousePlaytest.RequireCapability(game, "--sly-runtime-world-version", "sly3-runtime-world:1",
                        T("Deze test vereist ondersteuning voor world.read.", "This test requires world.read support."), CancellationToken.None);
                    if (!ReferenceEquals(project, editSource) || modified) return;
                }
                var permission = result.WorldRead ? "hud.write · world.read" : behavior is null ? "hud.write" : "behavior." + GuestBehavior.Role(behavior,GuestBehavior.Extended(project));
                var prompt = behavior switch
                {
                    "jetpack" when GuestBehavior.Extended(project) => T(
                        "Deze mod een vaardigheid laten registreren en laten kiezen welke testknop die gebruikt?",
                        "Allow this mod to register an ability and choose its Test World binding?"),
                    "coupe" when GuestBehavior.Extended(project) => T(
                        "Deze mod een voertuig laten registreren en de interacties en het rijgedrag laten bepalen?",
                        "Allow this mod to register a vehicle and control interactions and driving?"),
                    "jetpack" => T("Voor deze test de Jetpack op L1 zetten en de vlucht laten berekenen door de mod?",
                        "Equip the Jetpack on L1 and let this mod calculate flight for this test?"),
                    "coupe" => T("Voor deze test het voertuig laden en de rijberekeningen door de mod laten uitvoeren?",
                        "Load the vehicle and let this mod calculate driving behavior for this test?"),
                    null when result.WorldRead => T("Voor deze test ook toegang tot de huidige wereld-ID toestaan?",
                        "Also allow access to the current world handle for this test?"),
                    _ => T("Alleen voor deze test de runtimeversie lezen en een HUD-bericht tonen?",
                    "Allow reading the runtime version and showing a HUD message for this test only?")
                };
                if (result.GadgetRead)
                {
                    await RequireGadgetRuntime(game);
                    if (!ReferenceEquals(project, editSource) || modified) return;
                }
                if (result.UiDraw)
                {
                    await RequireUiRuntime(game);
                    if (!ReferenceEquals(project, editSource) || modified) return;
                }
                if (result.UsesPanel)
                {
                    await RequirePanelRuntime(game);
                    if (!ReferenceEquals(project, editSource) || modified) return;
                    permission += " \u00b7 " + GuestLibrary.PanelPermission;
                    prompt += "\n" + T("De mod tekent ook een eigen HUD-paneel.", "The mod also draws a custom HUD panel.");
                }
                if (result.UsesMenu)
                {
                    await RequireMenuRuntime(game);
                    if (!ReferenceEquals(project, editSource) || modified) return;
                    permission += " \u00b7 " + GuestLibrary.MenuPermission;
                }
                if (liveReload)
                {
                    if (result.ReadsEntities) await RequireEntityRuntime(game);
                    if (result.UsesCamera) await RequireCameraRuntime(game);
                }
                else if (!testWorld || result.RequiresLibrary || objectMode != null || sea?.Guest == true)
                {
                    if (!testWorld || sea?.Guest == true)
                        await SafeHousePlaytest.RequireCapability(game, "--sly-runtime-library-version", "sly3-runtime-library:1",
                            T("Werk de WASM-runtime bij.", "Update the WASM runtime."), CancellationToken.None);
                    await SafeHousePlaytest.RequireCapability(game, "--sly-runtime-dependencies-version", "sly3-runtime-dependencies:1",
                        T("Deze test vereist een runtime met ondersteuning voor modafhankelijkheden.",
                            "This test needs a runtime with mod dependency support."), CancellationToken.None);
                    if (result.ReadsEntities)
                        await RequireEntityRuntime(game);
                    if (result.UsesCamera)
                        await RequireCameraRuntime(game);
                    if (result.HasServices)
                        await RequireServiceRuntime(game);
                    if (result.HasDependencies && guestModsFolder is null)
                    {
                        if (dependencyProof != null) throw new InvalidOperationException("Missing test library.");
                        var picker = new Microsoft.Win32.OpenFolderDialog { Title = T(
                            "Kies de Mods-map met de goedgekeurde vereiste mods", "Choose the Mods folder with the approved required mods") };
                        if (picker.ShowDialog(this) != true) return;
                        guestModsFolder = picker.FolderName;
                    }
                    var info = await Task.Run(() => GuestLibrary.InspectBuild(result));
                    if (!ReferenceEquals(project, editSource) || modified) return;
                    requiredProject = info.Id;
                    if (info.LevelParts.Length != 0 && (testWorld || !info.Regions.Contains(game.Region)))
                        throw new InvalidOperationException(GuestLevelTestHint);
                    permission = string.Join("\n", info.Permissions.Skip(1));
                    if (!testWorld || sea?.Guest == true || info.ReadsEntities || info.GadgetRead || info.HasServices || info.UsesCamera || info.UiDraw)
                        prompt = T("Sta voor deze test de onderstaande rechten toe?", "Allow the permissions listed below for this test?");
                    if (info.LevelParts.Length != 0)
                        prompt += "\n" + T("Levelobjecten vervangen in ", "Replace level objects in ") +
                            string.Join(", ", snapshots.Select(s => s.World.Code));
                    if (result.HasDependencies)
                    {
                        var names = string.Join("\n", info.Dependencies.Select(d => $"{d.Id} {d.Version}".TrimEnd()));
                        prompt += "\n\n" + T("Ook vereist uit de modbibliotheek", "Also required from the mod library") +
                            $"\n{guestModsFolder}\n{names}";
                    }
                    if (inEditor == ShaderGame)
                        prompt += "\n\n" + T("Met Automatisch aan stuurt Studio geldige wijzigingen direct naar dit spelvenster. Zet Automatisch uit voor handmatig toepassen.",
                            "With Auto on, Studio sends validated edits directly to this game view. Turn Auto off to apply changes manually.");
                    if (linkShader && shaderHost != null)
                        prompt += "\n\n" + T(
                            "Live GLSL is aan voor deze test. Toepassen controleert de drie shaders en pipeline.json samen, inclusief bibliotheken, kleurentabel en puntlichten. Alleen het tijdelijke profiel krijgt deze bestanden. Pakket herstelt de goedgekeurde versie. Sluit de test om de koppeling te verwijderen.",
                            "Live GLSL is on for this test. Apply checks the three shaders and pipeline.json together, including libraries, the colour table and point lights. Files go only to this temporary profile. Package restores the approved version. Close the test to remove the link.");
                    else if (linkShader)
                        prompt += "\n\n" + T(
                            "Live GLSL is aan voor deze test. Toepassen stuurt na controle alleen de drie shaderbestanden naar het tijdelijke profiel. Sluit de test om de koppeling te verwijderen.",
                            "Live GLSL is on for this test. Apply sends only the three checked shader files to the temporary profile. Close the test to remove the link.");
                }
                if (objectMode != null)
                    prompt = T("Dit C++-object besturen in een aparte testwereld met de huidige knopindeling?",
                        "Pilot this C++ object in a private Test World with the current input mapping?");
                if (localModel)
                    prompt += "\n" + T("Het pakket koppelt je wijzigingen aan het model in je spelinstallatie.",
                        "This package applies your edits to the model from your game installation.");
                if (result.GadgetRead)
                    prompt += "\n" + T("De mod leest bezit, toewijzingen en acties van originele gadgets.",
                        "The mod reads original gadget ownership, assigned slots and accepted actions.");
                if (result.UiInput)
                    prompt += "\n" + T("De mod kan de besturing overnemen zolang het eigen menu open is. Gebruik Terug om het te sluiten.",
                        "The mod can capture controls while its menu is open. Use Back to close it.");
                if (result.UsesMenu)
                    prompt += "\n" + T("De mod stelt het voertuigmenu samen.", "The mod customizes the vehicle menu.");
                if (dependencyProof != null && (!IsSmokeTest() || requiredProject is null))
                    throw new InvalidOperationException("Expected dependency test mode.");
                if (!ReferenceEquals(project, editSource) || modified || guestRevision != revision) return;
                if (initial != null)
                {
                    if (!ApproveLiveBuild(initial, game.Region, null, dependencyProof, assets:reloadAssets)) return;
                }
                else if (dependencyProof == null && System.Windows.MessageBox.Show(this, $"{project.Name}\n{prompt}\n\nruntime.basic · {permission}\nSHA-256 {result.Sha256}",
                        "SlyForge \u00b7 " + testLabel, System.Windows.MessageBoxButton.YesNo, System.Windows.MessageBoxImage.Question,
                        System.Windows.MessageBoxResult.No) != System.Windows.MessageBoxResult.Yes) return;
                staged = testWorld ? Path.Combine(session.FullName, "Guest") : Path.Combine(session.FullName, "Profile", "Mods");
                if (requiredProject is not null)
                {
                    var library = result.HasDependencies ? guestModsFolder! :
                        session.CreateSubdirectory("EmptyMods").FullName;
                    var approved = await Task.Run(() => GuestLibrary.StageTest(library, result, game.Region, staged));
                    if (result.BuiltInfo?.Id == GuestShaders.Id && editSource != null && GuestShaders.Present(editSource))
                    {
                        // Only the single-use F5 profile receives a selection. The player's
                        // regular shader choice and approvals are deliberately untouched.
                        var preferences = Directory.CreateDirectory(Path.Combine(staged, ".slyforge"));
                        File.WriteAllText(Path.Combine(preferences.FullName, "shader-engine.json"),
                            System.Text.Json.JsonSerializer.Serialize(new { selected = GuestShaders.Effect, watch = false, paths = 0 }));
                    }
                    if (localModel)
                    {
                        stagedVehicle = approved.Single(m => m.Id == requiredProject);
                        if (stagedVehicle.LocalVehicleWorld == null || stagedVehicle.ObjectMode != objectMode)
                            throw new InvalidDataException("Missing linked model in the built mod.");
                    }
                    var patches = approved.SelectMany(item => item.LevelPartsFor(game.Region)).ToArray();
                    var profiles = approved.SelectMany(item => item.AtmospheresFor(game.Region)).ToArray();
                    if (profiles.Length > 0)
                        await SafeHousePlaytest.RequireCapability(game, "--guest-level-atmosphere-support", "slyforge-guest-level-atmosphere/1",
                            T("Werk SafeHouse bij voor water en licht in C++-mods.",
                              "Update SafeHouse for water and lighting in C++ mods."), CancellationToken.None);
                    if (patches.Length > 0 || profiles.Length > 0)
                    {
                        if (testWorld || target != null && !patches.Any(p => p.Record == target.Record)
                            && !profiles.Any(p => p.Record == target.Record))
                            throw new InvalidOperationException(GuestLevelTestHint);
                        var dual = patches.Any(p => p.Region != null);
                        if (patches.Length > 0 && (!result.HasLevelParts || dual)) await RequireGuestLevelRuntime(game, dual);
                        world = GuestLevelWorld(game, patches, freeRoam ? null : world, profiles.Select(p => p.Record));
                        freeRoam = false;
                        testLabel = PlaytestTarget(world);
                    }
                    if (!result.UiDraw && approved.Any(item => item.UiDraw))
                        await RequireUiRuntime(game);
                    if (!result.UsesMenu && approved.Any(item => item.UsesMenu))
                        await RequireMenuRuntime(game);
                    if (!result.UsesPanel && approved.Any(item => item.UsesPanel))
                        await RequirePanelRuntime(game);
                    if (!result.GadgetRead && approved.Any(item => item.GadgetRead))
                        await RequireGadgetRuntime(game);
                    if (!result.ReadsEntities && approved.Any(item => item.ReadsEntities))
                        await RequireEntityRuntime(game);
                    if (!result.UsesCamera && approved.Any(item => item.UsesCamera))
                        await RequireCameraRuntime(game);
                    LogBuild(T("Modrechten gecontroleerd voor ", "Verified mod permissions for ") + requiredProject);
                }
                else GuestBuild.Stage(result, staged);
                worldRead = result.WorldRead;
            }
            var start = await Task.Run(() => SafeHousePlaytest.Prepare(game, world, session, manifest, replacements, worldArchive,
                testWorld: testWorld, vehicleAppearance: vehicle && !vehicleAddon, vehicleAddon: vehicleAddon));
            if (design != null)
            {
                if (project != editSource || !start.ArgumentList.Contains("--no-mod-packages"))
                    throw new InvalidOperationException(T("Gebruik een afzonderlijk levelproject.","Use a separate level project."));
                string path = design.Stage(session,nativeLevel);
                if (nativeLevel)
                {
                    start.ArgumentList.Add("--mod-level-package");
                    start.ArgumentList.Add(path);
                }
                else start.Environment[LevelDesign.Variable] = path;
                LogBuild(GameLabel(game) + " · " + (nativeLevel
                    ? T("Levelpakket in Testwereld","Level package in Test World")
                    : T("Level in Testwereld · oudere runtime","Level in Test World · legacy runtime")));
            }
            // Sea trials and the test floor also load a real world record. Never
            // transplant an unrelated level's water coordinates into either one.
            if (design?.HasAtmosphere == true)
                LogBuild(T("Water en licht uit het levelpakket.","Water and lighting from the level package."));
            if (design == null && world != null && SafeHouseNativeWorldProject.LoadAtmosphere(editSource, game, world) is { } atmosphere)
            {
                await SafeHousePlaytest.StageAtmosphere(start, session, world, atmosphere,
                    T("Werk de Studio-runtime bij om de omgeving van dit level te testen.",
                        "Update the Studio runtime to test this level’s environment."));
                LogBuild(T($"Omgeving klaargezet voor {world.Code}", $"Environment staged for {world.Code}"));
            }
            else if (design == null && SafeHouseNativeWorldProject.HasAtmosphere(editSource)) WarnDifferentAtmosphereLevel(world);
            if (objectMode != null)
            {
                if (requiredProject == null || !start.ArgumentList.Contains("--no-mod-packages"))
                    throw new InvalidOperationException("Object preview requires an approved test profile.");
                start.ArgumentList.Add("--guest-object");
                start.ArgumentList.Add(objectMode);
                if (localModel)
                {
                    var path = await StageLocalVehicle(game, stagedVehicle!, staged!, session);
                    start.ArgumentList.Add("--guest-object-preview");
                    start.ArgumentList.Add(path);
                }
            }
            if (playerModelEdit && SafeHousePlayerModelMod.Read(editProject!) is { } player)
            {
                // Refuse to launch with stock visuals if the requested overlay is missing.
                start.ArgumentList.Add("--sly-player-variant");
                start.ArgumentList.Add(player.Id);
            }
            if (staged is not null) {
                if (!ReferenceEquals(project, editSource) || modified || guestRevision != revision) return;
                if (nativeWorldSession is { Dirty: true })
                    throw new InvalidOperationException(T("Het level is gewijzigd. Start de test opnieuw.", "Level changed. Restart the test."));
                guestWorkspace!.CheckDisk();
                if (!testWorld)
                {
                    // Gameplay discovers the approved closure in this temporary profile only.
                    if (requiredProject is null) throw new InvalidOperationException("Expected an approved guest project.");
                    UseApprovedGuestProfile(start, staged);
                }
                else if (requiredProject is not null)
                {
                    start.ArgumentList.Add("--guest-library");
                    start.ArgumentList.Add(staged);
                    start.ArgumentList.Add("--guest-required");
                    start.ArgumentList.Add(requiredProject);
                }
                else if (behavior is null)
                {
                    if (worldRead) start.Environment["SLY3_RUNTIME_TEST_WORLD_READ"] = "1";
                    start.Environment["SLY3_RUNTIME_TEST_MODULE"] = staged;
                }
                else
                {
                    start.Environment["SLY3_RUNTIME_TEST_BEHAVIOR"] = staged;
                    start.ArgumentList.Add("--mod-package");
                    start.ArgumentList.Add(Path.Combine(staged, "Overlay"));
                    if (behavior == "coupe") start.ArgumentList.Add(SafeHouseVehicleAppearance.SpawnArgument);
                }
            }
            if (inspect) {
                if (!guest || !testWorld || !start.ArgumentList.Contains("--no-mod-packages"))
                    throw new InvalidOperationException(T("Inspectie vereist een aparte testwereld.", "Inspection requires an isolated Test World."));
                start.ArgumentList.Add("--dev-inspect");
                if (cameraPreview) start.ArgumentList.Add("--dev-edit");
                if (liveReload) start.ArgumentList.Add("--dev-reload");
                if (reloadAssets) start.ArgumentList.Add("--dev-reload-assets");
            }
            if (freeRoam || actorInVenice || editorVenice) start.ArgumentList.Add("--mod-free-roam");
            sea?.Configure(start);
            ConfigureLibraryCapture(start, dependencyProof, freeRoam && behavior == "coupe",
                renderer: shaderTest && dependencyProof != null && IsSmokeTest() && ShaderBackend.SelectedIndex == 2 ? "vulkan" :
                    !testWorld && start.Environment.ContainsKey(SafeHousePlaytest.AtmosphereVariable) ? null : "opengl",
                shaderLiveProof: proveShaderLink);
            if (shaderTest)
            {
                if (inEditor == ShaderGame)
                {
                    ConfigureStage(start, world);
                    if (dependencyProof != null && IsSmokeTest())
                    {
                        start.ArgumentList.Remove("--headless");
                        start.Environment.Remove("SLY2N_HIDDENWINDOW");
                        File.WriteAllLines(Path.Combine(dependencyProof, "arguments.txt"), start.ArgumentList);
                    }
                }
                start.Environment["SLYFORGE_STUDIO_LIGHTS"] = "1";
                if (dependencyProof == null) ConfigureShaderTest(start);
                // A headless screenshot normally draws only the last frame.
                // Live reload and the view-86 capture need intervening draws.
                else if (IsSmokeTest() && (proveShaderLink || shaderHost != null))
                    start.Environment["SLY2N_RENDERALL"] = "1";
                if (captureDestination != null)
                {
                    if (shaderHost == null || staged == null || requiredProject != GuestShaders.Id ||
                        shaderSession != projectSession || !ReferenceEquals(editSource, project))
                        throw new InvalidOperationException(PipelinePlaytestWarning);
                    captureJob = PrepareReplay(start, session, captureDestination);
                    if (dependencyProof != null && IsSmokeTest())
                        File.WriteAllLines(Path.Combine(dependencyProof, "arguments.txt"), start.ArgumentList);
                }
                ConfigureRayTest(start, session, shaderHost != null && staged != null && requiredProject == GuestShaders.Id &&
                    shaderSession == projectSession && ReferenceEquals(editSource, project));
            }
            if (actorTest != null)
            {
                if (!ReferenceEquals(project, editSource) || actorTest.Session != nativeWorldSession ||
                    actorTest.Session.Dirty || world != actorTest.Session.World || game.Region != actorTest.Session.Game.Region ||
                    testWorld || freeRoam || sea != null || originalWorld || runtimeOverride != null)
                    throw new InvalidOperationException(T("Het level is gewijzigd. Start de test opnieuw.", "Level changed. Restart the test."));
                ConfigureActorTest(start, actorTest);
            }
            CheckEditorPlay(editorSession, game, world);
            var embedded = inEditor != null && await PrepareGameView(inEditor, editorSession, game, world,
                start, levelTest ? editSource!.Name : PlaytestTarget(world));
            if (embedded && (inEditor!.Stopping || !inEditor.IsPlaying)) return;
            var inputTrace = embedded ? smokeEditorInputTrace : null;
            if (inputTrace != null)
            {
                start.Environment["SLY2N_CURSORPRINT"] = "1";
                start.Environment["SLY2N_CAMPRINT"] = "1";
            }
            using var process = Process.Start(start) ?? throw new InvalidOperationException(T(
                "De SafeHouse-runtime kon niet starten.", "The SafeHouse runtime could not start."));
            if (embedded) inEditor!.Follow(process);
            if (arenaHint != null) LogBuild(arenaHint);
            if (gadgetEdits) LogBuild(T("Gadgetinstellingen opgenomen in Playtest.", "Gadget settings included in Playtest."));
            if (customGadgetEdits) LogBuild(T("Eigen gadgets opgenomen in Playtest.", "Custom gadgets included in Playtest."));
            if (playerModelEdit) LogBuild(T("Speelbaar model opgenomen in Playtest.", "Playable model included in Playtest."));
            if (vehicle) LogBuild(vehicleAddon ? T("Bestuurbaar voertuig opgenomen in Playtest.", "Drivable vehicle included in Playtest.")
                : T("Eigen RC-model opgenomen in Playtest.", "Custom RC model included in Playtest."));
            LogBuild(design != null ? $"Level · {GameLabel(game)} · {testLabel} · {design.NpcCount} NPC" :
                guest ? $"WASM · {GameLabel(game)} · {testLabel}" : luaProject is not null
                ? T($"Playtest gestart · {GameLabel(game)} · {testLabel} · Lua-mod",
                    $"Playtest started · {GameLabel(game)} · {testLabel} · Lua mod")
                : worldChangeCount > 0 || scripts.Length > 0 || gadgetEdits || customGadgetEdits || playerModelEdit || vehicle ? T(
                $"Playtest gestart · {GameLabel(game)} · {testLabel} · {worldChangeCount} wereldwijzigingen · {scripts.Length} Splice · {replacements.Count} textures",
                $"Playtest started · {GameLabel(game)} · {testLabel} · {worldChangeCount} world edits · {scripts.Length} Splice · {replacements.Count} textures")
                : start.Environment.ContainsKey(SafeHousePlaytest.AtmosphereVariable) && replacements.Count == 0
                ? T($"Playtest gestart · {GameLabel(game)} · {testLabel} · levelomgeving",
                    $"Playtest started · {GameLabel(game)} · {testLabel} · level environment")
                : replacements.Count == 0
                ? T($"Playtest gestart · {GameLabel(game)} · {testLabel} · originele gamebestanden",
                    $"Playtest started · {GameLabel(game)} · {testLabel} · original game files")
                : T($"Playtest gestart · {GameLabel(game)} · {testLabel} · {replacements.Count} texturevervangingen",
                    $"Playtest started · {GameLabel(game)} · {testLabel} · {replacements.Count} texture replacements"));
            using var untilExit = new CancellationTokenSource();
            try
            {
                activePlayWindow = new(process.Id, process.StartTime, inspect, testWorld, freeRoam || actorInVenice, world?.Code, untilExit.Token);
                UpdateLiveGameButton();
                if (shaderTest && shaderSession == projectSession)
                {
                    if (linkShader && staged != null && requiredProject == GuestShaders.Id)
                        ConnectShaderTest(session, staged, shaderStarter!, untilExit.Token);
                    BeginShaderTest();
                }
            }
            catch (Exception ex) when (ex is System.ComponentModel.Win32Exception or InvalidOperationException)
            {
                // Very short failed launches still need their stdout, exit code and cleanup.
                activePlayWindow = null;
            }
            if (initial != null)
            {
                liveTest = new(process.Id, guestWorkspace!, game.Region, staged!, initial, untilExit.Token, dependencyProof, reloadAssets);
                UpdatePlaytestControls();
            }
            var inspection = inspect ? WatchInspector(process.Id, untilExit.Token, dependencyProof, cameraPreview) : Task.CompletedTask;
            int activated = 0;
            int sawLook = 0;
            if (captureJob != null)
            {
                captureEnd = new(TaskCreationOptions.RunContinuationsAsynchronously);
                captureWork = CollectReplay(captureJob, shaderSession,
                    () => Volatile.Read(ref activated) == 1 && Volatile.Read(ref sawLook) == 1, captureEnd.Task);
            }
            if (dependencyProof != null)
            {
                await ReadLibraryOutput(process, dependencyProof, shaderTest ? Observe : null);
                captureEnd?.TrySetResult(true);
                if (captureWork != null) await captureWork;
                untilExit.Cancel();
                await inspection;
                return;
            }
            void Observe(string line)
            {
                if (inputTrace != null && (line.StartsWith("studio-input: ", StringComparison.Ordinal) ||
                    line.StartsWith("campr ", StringComparison.Ordinal) || line.StartsWith("cursor: ", StringComparison.Ordinal)))
                    inputTrace.Enqueue(line);
                if (shaderTest && line.StartsWith(ShaderRayReport.Live, StringComparison.Ordinal))
                {
                    Dispatcher.InvokeAsync(() =>
                    {
                        if (!untilExit.IsCancellationRequested) ObserveRayReport(shaderSession, line);
                    });
                    return;
                }
                if (shaderTest && line.StartsWith(ShaderLightSnapshot.Prefix, StringComparison.Ordinal))
                {
                    var snapshot = ShaderLightSnapshot.Read(line);
                    Dispatcher.InvokeAsync(() =>
                    {
                        if (shaderSession == projectSession && shaderStarted && !untilExit.IsCancellationRequested)
                            ShaderLights.Receive(snapshot);
                    });
                    return;
                }
                if (guest && !testWorld && line.StartsWith("sly-runtime: active " + requiredProject + " ", StringComparison.Ordinal))
                    Interlocked.Exchange(ref activated, 1);
                if (captureJob != null && line.StartsWith("shader-engine: applied studio-look (", StringComparison.Ordinal))
                    Interlocked.Exchange(ref sawLook, 1);
                if (shaderTest && (line.StartsWith("shader-engine: ", StringComparison.Ordinal) ||
                    line.StartsWith("studio-v2: active id=", StringComparison.Ordinal) ||
                    line.StartsWith("studio-v2: frame bypassed", StringComparison.Ordinal)))
                    Dispatcher.InvokeAsync(() =>
                    {
                        if (!untilExit.IsCancellationRequested) ObserveShaderTest(shaderSession, line);
                    });
                if (dependencyProof == null) QueueLuaRuntimeOutput(luaProject, line, luaSourceMap);
            }
            var output = SafeHousePlaytest.ReadOutput(process.StandardOutput, Observe);
            var error = SafeHousePlaytest.ReadOutput(process.StandardError, Observe);
            await Task.WhenAll(process.WaitForExitAsync(), output, error);
            captureEnd?.TrySetResult(true);
            if (captureWork != null) await captureWork;
            untilExit.Cancel();
            await inspection;
            var outputLines = (await output).Where(line => !line.StartsWith(ShaderLightSnapshot.Prefix, StringComparison.Ordinal)).ToArray();
            var errorLines = (await error).Where(line => !line.StartsWith(ShaderLightSnapshot.Prefix, StringComparison.Ordinal)).ToArray();
            foreach (var line in outputLines.Concat(errorLines).Where(line => !IsLuaRuntimeOutput(line)))
                OutputPane.Append(line, RuntimeOutputLevel(line), build: true);
            var exitCode = process.ExitCode;
            if (inEditor?.Stopping == true)
                LogBuild(inEditor == ShaderGame ? T("Terug in Shader Studio.", "Back in Shader Studio.") : T("Terug in de leveleditor.", "Back in the level editor."));
            else if (exitCode == 0 && guest && !testWorld && activated == 0)
                LogBuild(T("Geen activatie bevestigd voor ", "No activation confirmed for ") + requiredProject, OutputLevel.Error);
            else if (exitCode == 0)
                LogBuild(T("Playtest afgesloten.", "Playtest closed."));
            else
            {
                var details = errorLines.LastOrDefault() ?? outputLines.LastOrDefault();
                LogBuild(T($"Playtest gestopt met code {exitCode}.", $"Playtest stopped with code {exitCode}.")
                    + (details is null ? "" : $" · {details}"), OutputLevel.Error);
            }
        }
        catch (Exception issue) when (dependencyProof == null)
        {
            if (testWorld || freeRoam || guest) OutputPane.ShowBuildLog();
            LogBuild(issue.Message, OutputLevel.Error);
            if (inEditor != null && inEditor != EditorGame) throw;
        }
        finally
        {
            if (captureEnd?.TrySetResult(false) == true && captureWork != null)
            {
                try { await captureWork; }
                catch (Exception) when (IsSmokeTest()) { /* Preserve the original test failure and clean up. */ }
            }
            if (captureDestination != null && shaderSession == projectSession && replayRequested)
            {
                replayRequested = false;
                replayFailed = true;
            }
            RestoreGameView(inEditor);
            activePlayWindow = null;
            if (shaderTest && shaderSession == projectSession) EndShaderLink();
            liveView?.Close();
            inspectorPid = null;
            if (liveTest is { } finished)
            {
                liveTest = null;
                if (finished.Pending != null) await finished.Pending;
            }
            cameraOptIn = false;
            cameraReset?.Cancel();
            if (inspect) OutputPane.SetWorldState(false, false);
            if (cameraPreview && Shell.RowDefinitions[4].Height == CameraOutputHeight)
                Shell.RowDefinitions[4].Height = previousOutputHeight;
            if (session is not null)
                await Task.Run(() => SafeHousePlaytest.RemoveSession(session));
            playtestRunning = false;
            if (shaderTest && shaderSession == projectSession) UpdateShaderTest();
            UpdatePlaytestControls();
        }
    }

    private static OutputLevel RuntimeOutputLevel(string line)
    {
        if (line.StartsWith("warning:", StringComparison.OrdinalIgnoreCase) || line.StartsWith("[warning]", StringComparison.OrdinalIgnoreCase))
            return OutputLevel.Warning;
        return line.StartsWith("error:", StringComparison.OrdinalIgnoreCase) || line.StartsWith("[error]", StringComparison.OrdinalIgnoreCase)
            ? OutputLevel.Error : OutputLevel.Info;
    }
}
