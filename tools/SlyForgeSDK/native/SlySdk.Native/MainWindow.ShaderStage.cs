using System.Diagnostics;
using System.Globalization;
using System.IO;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Threading;
using World = SlySdk.Native.SafeHouseInstallations.World;

namespace SlySdk.Native;

public partial class MainWindow
{
    private sealed record StageLocation(World World, string Title);
    private sealed record StageCamera(string Title, string? Position, bool Custom = false);
    private readonly Dictionary<int,StageCamera> savedStageShots = new();
    private readonly DispatcherTimer stageUpdates = new(DispatcherPriority.Background) { Interval = TimeSpan.FromMilliseconds(520) };
    private SafeHouseInstallations.Installation? stageSource;
    private string? stageLanguage, stageCamera;
    private bool stageBusy, stageImage, stageLaunch, stagePending;
    private int stageSession;
    private World? stageTarget;

    private void InitializeShaderStage()
    {
        ShaderGame.PreviewOnly = true;
        StageBrowse.Click += (_,_) => Try(() =>
        {
            if (stageLaunch || playtestRunning || !ShaderEditing) return;
            BrowseInstallation();
            RefreshShaderStage();
        });
        stageUpdates.Tick += UpdateLiveStage;
        StageAuto.Checked += (_,_) => QueueStageUpdate();
        StageAuto.Unchecked += (_,_) => CancelStageUpdate();
        Closed += (_,_) => { CancelStageUpdate(); if (ShaderGame.IsPlaying) ShaderGame.RequestStop(); };
    }

    private void ResetShaderStage()
    {
        CancelStageUpdate();
        if (ShaderGame.IsPlaying) ShaderGame.RequestStop();
        stageImage = false;
        stageSource = null;
        stageLanguage = null;
        savedStageShots.Clear();
        StageMessage.Text = "";
    }

    private void PopulateStage()
    {
        if (stageBusy || (stageLanguage == settings.Language && stageSource == activeInstallation)) return;
        stageBusy = true;
        try
        {
            var prior = (StageWorld.SelectedItem as StageLocation)?.World;
            stageLanguage = settings.Language;
            stageSource = activeInstallation;
            var locations = stageSource?.Worlds.Where(LevelCatalog.Playable)
                .Select(w => new StageLocation(w,$"{w.Record:D2}  ·  {LevelCatalog.Describe(w,stageSource.Region,settings.Language != "en").Title}   ·   {w.Code}"))
                .ToArray() ?? [];
            StageWorld.ItemsSource = locations;
            StageWorld.SelectedItem = locations.FirstOrDefault(x => x.World == (prior ?? activeWorld)) ??
                locations.FirstOrDefault(x => x.World.Code == "v_ext") ?? locations.FirstOrDefault();
            StageWorld.ToolTip = T("Level uit je eigen installatie", "Level from your game installation");
            StageShot.ToolTip = T("Kies een vaste camera of vul zelf de positie in.", "Choose a fixed camera or enter a position.");
            StagePosition.ToolTip = T("X, Y, Z in cm, draaihoek en helling in graden. Gebruik een punt voor decimalen.",
                "X, Y, Z in cm, yaw and pitch in degrees. Use a decimal point.");
            StageAuto.Content = T("Automatisch toepassen","Auto apply");
            StageAuto.ToolTip = T("Na een korte pauze worden gecontroleerde shaderwijzigingen naar dit testprofiel gestuurd.",
                "Send validated shader edits to the test profile after a short pause.");
            StageApply.Content = T("Toepassen","Apply");
            StageRevert.Content = T("Beginstand","Revert");
            StageRevert.ToolTip = T("Toon het pakket van de start van deze test. Je bewerkingen blijven bewaard.",
                "Show the package from the start of this test. Your edits are kept.");
            StageDay.Content = T("Dag","Day");
            StageDusk.Content = T("Avond","Dusk");
            StageNight.Content = T("Nacht","Night");
            StageSky.Content = T("Zon en lucht","Sun and sky");
            StageWater.Content = "Water";
            foreach (var b in new[] {StageDay,StageDusk,StageNight})
                b.ToolTip = T("Wijzigt de belichting in dit shaderproject. Ctrl+Z herstelt de vorige waarden.",
                    "Changes lighting in this shader project. Undo with Ctrl+Z.");
            PopulateStageShots();
        }
        finally { stageBusy = false; }
    }

    private void PopulateStageShots()
    {
        var world = (StageWorld.SelectedItem as StageLocation)?.World;
        var list = new List<StageCamera>();
        switch (world?.Code)
        {
            case "v_ext":
                list.Add(new(T("Brug en maan","Bridge and moon"),"3774,3220,917,105,-4"));
                list.Add(new(T("Fontein","Fountain"),"-7002,9278,724,-90,-45"));
                list.Add(new(T("Markt","Market"),"-8660,5610,264,65,2"));
                break;
            case "v_canal":
                list.Add(new(T("Kanaal en lantaarns","Canal and lanterns"),"600,-1800,163,-84,-5"));
                list.Add(new(T("Houten deur","Wooden door"),"300,-2180,248,-4,0"));
                list.Add(new(T("Daken","Rooftops"),"655,-1588,1371,-37.9,-18.68"));
                break;
            case "m_ext":
                list.Add(new(T("Waterval","Waterfall"),"-4700,-200,-3100,180,4"));
                list.Add(new(T("Overloop","Spillway"),"-560,-1280,-1600,-90,0"));
                break;
            case "h_sewer":
                list.Add(new(T("Afvoer","Drain"),"4310,1550,126,90,-10"));
                break;
        }
        list.Add(new(T("Spelcamera","Game camera"),null));
        list.Add(new(T("Eigen vaste camera…","Custom fixed camera…"),null,true));
        StageCamera? old = world == null ? null : savedStageShots.GetValueOrDefault(world.Record);
        StageShot.ItemsSource = list;
        StageShot.SelectedItem = old == null ? list[0] :
            list.FirstOrDefault(c => old.Custom ? c.Custom : c.Position == old.Position && !c.Custom) ?? list[0];
        StagePosition.Text = old?.Position ?? list[0].Position ?? "0,0,180,0,0";
        StagePosition.Visibility = (StageShot.SelectedItem as StageCamera)?.Custom == true ? Visibility.Visible : Visibility.Collapsed;
    }

    private static bool ValidStageCamera(string? text)
    {
        if (text == null) return true;
        var fields = text.Split(',');
        if (fields.Length != 5) return false;
        for (int i=0;i<5;i++)
            if (!float.TryParse(fields[i],NumberStyles.Float,CultureInfo.InvariantCulture,out float value) ||
                !float.IsFinite(value) || Math.Abs(value) > (i < 3 ? 1000000 : i == 3 ? 360 : 90)) return false;
        return true;
    }

    private string? StageCameraValue => StageShot.SelectedItem is not StageCamera c ? null :
        c.Custom ? string.Join(",",StagePosition.Text.Split(',').Select(s => s.Trim())) : c.Position;

    private void ChooseStageWorld(object sender, SelectionChangedEventArgs args)
    {
        if (stageBusy || StageShot == null) return;
        stageBusy = true;
        try { PopulateStageShots(); }
        finally { stageBusy = false; }
        StageMessage.Text = "";
        RefreshShaderStage();
    }

    private void ChooseStageShot(object sender, SelectionChangedEventArgs args)
    {
        if (stageBusy || StageShot.SelectedItem is not StageCamera shot) return;
        StagePosition.Visibility = shot.Custom ? Visibility.Visible : Visibility.Collapsed;
        if (shot.Position != null) StagePosition.Text = shot.Position;
        StagePositionChanged(sender,null);
    }

    private void StagePositionChanged(object sender, TextChangedEventArgs? args)
    {
        if (stageBusy || StageWorld.SelectedItem is not StageLocation level || StageShot.SelectedItem is not StageCamera shot) return;
        savedStageShots[level.World.Record] = shot with { Position = StageCameraValue };
        StageMessage.Text = "";
        RefreshShaderStage();
    }

    private void ToggleStageImage(object sender, RoutedEventArgs args)
    {
        if (stageLaunch || ShaderGame.IsPlaying || ShaderPreview.IsCapturing) return;
        stageImage = !stageImage;
        RefreshShaderStage();
    }

    private void RefreshShaderStage(bool? canLink = null)
    {
        if (!ShaderEditing || stageBusy || ShaderStage == null) return;
        PopulateStage();
        var location = StageWorld.SelectedItem as StageLocation;
        bool playing = ShaderGame.IsPlaying, live = stageLaunch || playing;
        bool v2 = HasPipeline(project), eligible = canLink ?? ShaderLiveSource.Allowed(project);
        bool valid = ValidStageCamera(StageCameraValue);
        bool idle = !playtestRunning && !live && !ShaderPreview.IsCapturing && rayCheck == null;
        StageWorld.IsEnabled = StageShot.IsEnabled = StagePosition.IsEnabled = idle && location != null;
        StageBrowse.Content = ChooseGameFilesLabel;
        StageBrowse.ToolTip = ChooseGameFilesTip;
        StageBrowse.IsEnabled = idle;
        StageBrowse.Visibility = !stageImage && location == null ? Visibility.Visible : Visibility.Collapsed;
        StageWorld.Visibility = stageImage || location == null ? Visibility.Collapsed : Visibility.Visible;
        StageCameras.Visibility = live ? Visibility.Collapsed : Visibility.Visible;
        StagePosition.Visibility = !stageImage && !live && (StageShot.SelectedItem as StageCamera)?.Custom == true ?
            Visibility.Visible : Visibility.Collapsed;
        StageShot.Visibility = stageImage || location == null ? Visibility.Collapsed : Visibility.Visible;
        StageStart.Visibility = stageImage || location == null && !live ? Visibility.Collapsed : Visibility.Visible;
        StageStart.Content = playing ? T("Stoppen","Stop") : stageLaunch ? T("Laden…","Loading…") : T("Spel starten","Start game");
        StageStart.IsEnabled = playing ? !ShaderGame.Stopping : idle && eligible && location != null && valid && !replayRequested;
        StageStart.ToolTip = playing ? T("Stop alleen dit voorbeeld","Stop just this preview") : T(
            "Start het spel in dit venster met een apart testprofiel. Controleer eerst de rechten.",
            "Run the game here with a separate test profile. Review permissions first.");
        StagePicture.Content = stageImage ? T("Terug naar spel","Back to game") : T("Foto…","Image…");
        StagePicture.ToolTip = T("Stilstaand beeld, eigen opname of getekend voorbeeld","Still image, your screenshot or illustration");
        StagePicture.IsEnabled = !live && !ShaderPreview.IsCapturing;
        StageIdle.Visibility = !stageImage && !playing ? Visibility.Visible : Visibility.Collapsed;
        ShaderPreview.Visibility = stageImage ? Visibility.Visible : Visibility.Collapsed;
        StageKicker.Text = location == null ? "SAFEHOUSE" : $"{location.World.Code}   /   {stageSource?.Region}";
        StageTitle.Text = stageLaunch ? T("Spel voorbereiden…","Preparing game…") : location?.Title ?? T("Kies je spelbestanden","Choose game data");
        StageIntro.Text = location == null ? ChooseGameFilesTip : !eligible ? ShaderStarterWarning :
            !valid ? T("Gebruik vijf getallen voor X, Y, Z, draaihoek en helling. Voorbeeld 600,-1800,163,-84,-5",
                "Enter X, Y, Z, yaw and pitch. Example 600,-1800,163,-84,-5") :
            replayRequested ? T("Schakel de F5-opname uit of gebruik F5 om de opname te maken.",
                "Turn off F5 capture or press F5 to save the capture.") :
            T("Start het spel om dit level hier te bekijken. Je aanpassingen verschijnen na controle in het testprofiel. Je normale spel blijft ongewijzigd.",
              "Start the game to see this level here. Your edits appear in the test profile after validation. Your regular game stays unchanged.");
        StageLiveControls.Visibility = playing ? Visibility.Visible : Visibility.Collapsed;
        StageApply.IsEnabled = ShaderSend.IsEnabled;
        StageRevert.IsEnabled = ShaderRestore.IsEnabled;
        ShowStageLens(v2 && !stageImage);
        StageSun.Visibility = v2 && !stageImage ? Visibility.Visible : Visibility.Collapsed;
        StageStatus.Text = playing ? (shaderError ?? (shaderRejected ? ShaderGameState.Text :
            stagePending ? T("Wijzigingen controleren…","Checking changes…") : ShaderLinkState.Text)) :
            stageImage ? T("Stilstaand voorbeeld. Gebruik Spel starten voor de echte effecten.","Still preview. Use Start game to see game effects.") :
            v2 ? T("Lichtinstellingen gelden voor dit project. Kies een level om ze te testen.", "Lighting applies to this project. Choose a level to test it.") :
            T("GLSL v1  ·  Kies een v2-project voor zon en water.", "GLSL v1  ·  Choose a v2 project for sun and water controls.");
        StageStatus.ToolTip = StageStatus.Text;
    }

    private const string LensOff = "// SlyForge: lens-weather 0";
    private const string WeatherEnabled = "// SlyForge: scene-weather 1";

    private void ShowStageLens(bool visible)
    {
        var source = visible && project?.Entries.ContainsKey(GuestShaders.Fragment)==true
            ? project.ReadText(GuestShaders.Fragment) : "";
        StageLens.Visibility = source.Contains(WeatherEnabled, StringComparison.Ordinal)
            ? Visibility.Visible : Visibility.Collapsed;
        StageLens.IsChecked = !source.Contains(LensOff, StringComparison.Ordinal);
        StageLens.Content = T("Weer op lens", "Lens weather");
        StageLens.ToolTip = T(
            "Open de Binocucom tijdens het spelen. Regen en sneeuw verschijnen op het glas zolang de sfeerbewerking actief is.",
            "Open the Binocucom in play. Rain and snow appear on the glass while the atmosphere pass is enabled.");
    }

    private void StageLensClick(object sender, RoutedEventArgs args)
    {
        if (project is not { } p || !p.Entries.ContainsKey(GuestShaders.Fragment)) return;
        var source = p.ReadText(GuestShaders.Fragment);
        if (!source.Contains(WeatherEnabled, StringComparison.Ordinal)) return;
        Try(() =>
        {
            // Keep the existing document and its line endings for shader undo / redo.
            var newline = source.Contains("\r\n", StringComparison.Ordinal) ? "\r\n" : "\n";
            var edit = source.Contains(LensOff, StringComparison.Ordinal)
                ? source.Replace(LensOff + "\r\n", "").Replace(LensOff + "\n", "").Replace(LensOff, "")
                : LensOff + newline + source;
            ChangeShader((GuestShaders.Fragment, edit));
        });
        ShowStageLens(true);
    }

    private void StageSunPreset(object sender, RoutedEventArgs args)
    {
        if (sender is not Button { Tag:string id } || !HasPipeline(project)) return;
        Try(() => EditPipeline(pipe =>
        {
            if (!PassIds(pipe).Contains("atmosphere")) {
                var passes=pipe["passes"]!.AsArray();
                var where=Array.FindIndex(PassIds(pipe),item => item is "bloom" or "grade" or "lens" or "resolve");
                passes.Insert(where < 0 ? passes.Count : where,"atmosphere");
            }
            var p=pipe["params"]!.AsObject();
            p["airLight"] = id=="night" ? 1.0 : 0.0;
            p["airElevation"] = id=="day" ? 42.0 : id=="night" ? 22.0 : 7.0;
            p["airAzimuth"] = StageCameraValue?.Split(',') is { Length:5 } fields &&
                double.TryParse(fields[3],NumberStyles.Float,CultureInfo.InvariantCulture,out var degrees) &&
                double.IsFinite(degrees) ? Math.IEEERemainder(degrees,360) : -82;
            p["airSky"] = id=="day" ? .75 : id=="night" ? .65 : .88;
            p["airDisc"] = id=="night" ? 1.65 : 1.15;
        }));
    }

    private void OpenStageParameters(object sender, RoutedEventArgs args)
    {
        if (sender is not Button { Tag:string key } || !pipelineGroups.TryGetValue(key,out var panel)) return;
        PipelinePanel.IsExpanded = true;
        panel.IsExpanded = true;
        Dispatcher.BeginInvoke(DispatcherPriority.Loaded, new Action(() => panel.BringIntoView(new Rect(0,0,12,32))));
    }

    private async void ToggleStage(object sender, RoutedEventArgs args) => await RunShaderStage();

    private async Task RunShaderStage(string? proof = null)
    {
        if (ShaderGame.IsPlaying) { ShaderGame.RequestStop(); RefreshShaderStage(); return; }
        if (!ShaderEditing || !StageStart.IsEnabled || stageLaunch || playtestRunning || stageImage ||
            StageWorld.SelectedItem is not StageLocation location || !ValidStageCamera(StageCameraValue) ||
            !ShaderLiveSource.Allowed(project)) return;
        stageTarget = location.World;
        stageCamera = StageCameraValue;
        stageSession = projectSession;
        stageLaunch = true;
        ShaderLive.IsChecked = true;
        StageMessage.Text = "";
        RefreshShaderStage();
        try { await PlaytestAsync(target: location.World, inEditor: ShaderGame, dependencyProof: proof); }
        catch (Exception issue) when (proof == null) { if (projectSession==stageSession) StageMessage.Text = issue.Message; }
        finally
        {
            CancelStageUpdate();
            stageLaunch = false;
            stageTarget = null;
            stageCamera = null;
            if (projectSession == stageSession) ShaderLive.IsChecked = false;
            RefreshShaderStage();
        }
    }

    private void ConfigureStage(ProcessStartInfo start, World? world)
    {
        if (!stageLaunch || projectSession!=stageSession || !ShaderEditing || world != stageTarget ||
            !ShaderStage.IsVisible || !ValidStageCamera(stageCamera))
            throw new InvalidOperationException(T("Open de spelweergave en start opnieuw.", "Open the game view and try again."));
        if (stageCamera != null)
        {
            start.ArgumentList.Add("--camera");
            start.ArgumentList.Add(stageCamera);
        }
        if (world?.Code=="v_ext" && !start.ArgumentList.Contains("--mod-free-roam"))
            start.ArgumentList.Add("--mod-free-roam");
    }

    private void CancelStageUpdate()
    {
        stageUpdates.Stop();
        stagePending = false;
    }

    private void QueueStageUpdate()
    {
        if (!stageLaunch || stageSession!=projectSession || !ShaderGame.IsPlaying || ShaderGame.Stopping ||
            StageAuto.IsChecked != true || !ShaderEditing) return;
        stagePending = true;
        stageUpdates.Stop();
        stageUpdates.Start();
    }

    private void UpdateLiveStage(object? sender, EventArgs args)
    {
        if (!stagePending || !stageLaunch || !ShaderGame.IsPlaying || ShaderGame.Stopping || stageSession!=projectSession ||
            StageAuto.IsChecked!=true || !ShaderEditing || shaderRejected) { CancelStageUpdate(); return; }
        if (shaderCheck!=null || shaderLink is not { Confirmed:true, IsClosed:false }) return;
        CancelStageUpdate();
        SendShaderClick(StageApply,new RoutedEventArgs());
    }
}
