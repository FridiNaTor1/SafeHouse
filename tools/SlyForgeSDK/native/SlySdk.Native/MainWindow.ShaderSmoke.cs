using System.IO;
using System.Text.Json.Nodes;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Threading;

namespace SlySdk.Native;

public partial class MainWindow
{
    private static void SmokeLightRecords()
    {
        SmokeShadowReports();
        var cells = new int[144];
        cells[0] = 2;
        cells[^1] = 1;
        string text = ShaderLightSnapshot.Prefix + System.Text.Json.JsonSerializer.Serialize(new
        {
            requested = 64, capacity = 32, collected = 7, eligible = 6, culled = 4,
            submitted = 2, overflow = 0, maxTile = 2, shadowed = 0, contact = 1,
            fallback = "budget", tiles = cells, invalid = 1, shaded = (int?)null,
            lights = new[] { new[] { 19, -20, 0, 3, 250 }, new[] { 31, 25, 30, -40, 350 } }
        });
        if (ShaderLightSnapshot.Read(text) is not { Capacity: 32, Requested: 64, Lamps.Length: 2 } sample ||
            sample.Shadowed != 0 || sample.Shadows != null || sample.Shaded != null || sample.Invalid != 1 || !sample.Tiles.SequenceEqual(cells) ||
            sample.Lamps[1].Radius != 350 || sample.Lamps[0].Id != "19" ||
            ShaderLightSnapshot.Read(text.Replace("350]", "0]")) != null ||
            ShaderLightSnapshot.Read(text.Replace("[31,", "[19,")) != null ||
            ShaderLightSnapshot.Read(text.Replace("[2,0,", "[2,")) != null ||
            ShaderLightSnapshot.Read(text[..^1]) != null || ShaderLightSnapshot.Read(text + new string(' ', 65536)) != null)
            throw new InvalidDataException("Invalid light report handling.");
    }

    // Read one bounded, private host report without playing a game or writing
    // the report into an archive. This is a replay, never a lighting render.
    private async Task SmokeShaderLights(string output, string log)
    {
        if (!IsSmokeTest()) throw new InvalidOperationException();
        output = Path.GetFullPath(output);
        var file = new FileInfo(log);
        if (!file.Exists || file.Length is < 1 or > 16 * 1024 * 1024)
            throw new InvalidDataException("A local host report up to 16 MiB is required.");
        var sample = File.ReadLines(file.FullName).Where(line => line.StartsWith(ShaderLightSnapshot.Prefix, StringComparison.Ordinal))
            .Select(ShaderLightSnapshot.Read).OfType<ShaderLightSnapshot>().MaxBy(report => report.Submitted);
        if (sample == null) throw new InvalidDataException("No valid studio-v2 light measurement.");
        var projectSource = GuestShaders.Starter("Luna Notte", "SlyForge");
        projectSource.SetText(GuestShaders.Pipeline, GuestShaderPipeline.Defaults);
        Width = 1510;
        Height = 1010;
        Open(GuestWorkspace.CreateRecovered(projectSource, Path.Combine(output, "light-project", "Luna.slyn")));
        LoadShaderExample("luna-notte");
        OpenPipelineSource(PipelineFile, new RoutedEventArgs());
        shaderView = ShaderView.Code;
        LayoutShaderView(true);
        PipelinePanel.IsExpanded = false;
        foreach (var language in new[] { "nl", "en" })
        {
            Run("language-" + language);
            ShaderLights.Begin(false);
            ShaderLights.Receive(sample, replay: true);
            ShaderLights.Section.IsExpanded = true;
            if (sample.Lamps.Length > 0) ShaderLights.Lamp.SelectedIndex = sample.Lamps.Length - 1;
            await Dispatcher.Yield(DispatcherPriority.ApplicationIdle);
            ShaderLights.BringIntoView();
            UpdateLayout();
            if (!ShaderLights.IsVisible || !ShaderLights.Measurements.IsVisible ||
                ShaderLights.Tiles.Children.Count != 144 || ShaderLights.Lamp.Items.Count != sample.Lamps.Length ||
                ShaderLights.LampDetails.Text.Length == 0)
                throw new InvalidDataException("Incomplete WPF light report.");
            CaptureValueForm(this, output, $"shader-lights-{language}.png");
        }
        File.WriteAllText(Path.Combine(output, "shader-lights-pass.txt"),
            $"Private host replay · requested {sample.Requested} · cap {sample.Capacity} · submitted {sample.Submitted} · " +
            $"max tile {sample.MaxTile} · {sample.Lamps.Length} lamp records · {sample.Tiles.Length} tiles");
    }

    // The browser fixture contains Unicode, manual GLSL, v2 lights and amount
    // 0.55. No build, WASM execution, F5 start or imported script is involved.
    private async Task SmokeShaderPipeline(string output, string[] options)
    {
        if (!IsSmokeTest()) throw new InvalidOperationException();
        output = Path.GetFullPath(output);
        string file = options.Single(x => x.EndsWith(".slyn", StringComparison.OrdinalIgnoreCase));
        string original = ProjectArchive.FileHash(file);
        var source = ProjectArchive.Load(file);
        if (!HasPipeline(source)) throw new InvalidDataException("A v2 project is required.");
        SmokeShaderLibraryDraft(source);
        SmokeShaderLibraryEditor(source, output);
        string log = Path.Combine(output, "pipeline-checks.txt");
        void Require(bool good, string description)
        {
            if (!good) throw new InvalidDataException(description + "\n" + PipelineWarning.Text + "\n" + ShaderFeedback.Text);
            File.AppendAllText(log, "PASS " + description + Environment.NewLine);
        }
        JsonObject Read() => GuestShaderPipeline.Parse(project!.ReadText(GuestShaders.Pipeline));
        async Task Shot(string title)
        {
            await Dispatcher.Yield(DispatcherPriority.ApplicationIdle);
            await ShaderPreview.Pending;
            UpdateLayout();
            CaptureValueForm(this, output, title + ".png");
        }

        string path = GuestWorkspace.CreateRecovered(source, Path.Combine(output, "browser-v2", "Studio.slyn"));
        Width = 1510;
        Height = 920;
        Open(path);
        Run("language-en");
        if (!stageImage) ToggleStageImage(StagePicture, new RoutedEventArgs());
        Require(ShaderEditing && HasPipeline(project) && PipelinePanel.Visibility == Visibility.Visible &&
            project!.Author == source.Author && project.ReadText(GuestWorkspace.Manifest) == source.ReadText(GuestWorkspace.Manifest) &&
            GuestShaders.Stages.Append(GuestShaders.Pipeline).All(key => source.Entries[key].SequenceEqual(project.Entries[key])),
            "Unedited v2 author, manifest, three GLSL files and pipeline retained");
        var amount = shaderFields[PipelineFieldPrefix + "amount"].Slider;
        Require(amount.Value == .55 && shaderFields["intensity"].Slider.Value == 65 &&
            shaderFields["radius"].Slider.Value == 4 && shaderFields["shadowTint"].Slider.Value == .37 &&
            PassIds(Read()).SequenceEqual(new[] { "look", "lights", "bloom" }), "Browser values and pass order");
        await Shot("pipeline-native");
        Require(!ShaderPreview.IsCurrent && ShaderLive.IsChecked != true && shaderLink == null &&
            ShaderLive.IsEnabled == ShaderLiveSource.Allowed(project),
            "No fabricated game lighting on a colour frame, live shader link opt-in only");
        PipelineMode.SelectedValue = "raster";
        Require(Read()["technique"]!.GetValue<string>() == "raster" && PipelineWarning.Text.Contains("raster"),
            "Raster explicitly marks dormant lights");
        PipelineMode.SelectedValue = "screen";
        ChangePipelinePass("lights", 1);
        Require(PassIds(Read()).SequenceEqual(new[] { "look", "bloom", "lights" }), "Reordered lights after bloom");
        ChangePipelinePass("lights", 0);
        PipelineView.SelectedValue = "blur";
        amount.Value = .7;
        Require(GuestShaderPipeline.Values(Read())["amount"] == .7 && Read()["debug"]!.GetValue<string>() == "blur" &&
            PassIds(Read()).SequenceEqual(new[] { "look", "bloom" }), "Saved debug, pass and parameter controls");
        UndoShader(ShaderUndo, new RoutedEventArgs());
        Require(amount.Value == .55, "Pipeline undo");
        UndoShader(ShaderRedo, new RoutedEventArgs());
        Require(amount.Value == .7, "Pipeline redo");
        var changed = project!.ReadText(GuestShaders.Pipeline);
        shaderFields[PipelineFieldPrefix + "amount"].Reset.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
        Require(!Read()["params"]!.AsObject().ContainsKey("amount") && amount.Value == .4, "Sparse default reset");
        UndoShader(ShaderUndo, new RoutedEventArgs());
        Require(project.ReadText(GuestShaders.Pipeline) == changed, "Undo preserves prior JSON");
        OpenPipelineSource(PipelineFile, new RoutedEventArgs());
        await Shot("pipeline-blur");
        Require(ShaderPreview.IsCurrent && ShaderPreview.BufferPicker.Items.Count == 11 &&
            (string?)ShaderPreview.BufferPicker.SelectedValue == "blur", "Half resolution preview and 11 choices");
        PipelineView.SelectedValue = "final";
        pipelineGroups["bloom"].IsExpanded = true;
        await Shot("pipeline-final");
        Require(ShaderPreview.IsCurrent && (string?)ShaderPreview.BufferPicker.SelectedValue == "final" &&
            shaderFields["radius"].Slider.Value == 4, "Supported local graph and independent GLSL controls");
        string valid = project.ReadText(GuestShaders.Pipeline);
        ChangeShader((GuestShaders.Pipeline, valid.Replace("\"bloom\"", "\"look\"", StringComparison.Ordinal)));
        Require(PipelineEditor.Visibility == Visibility.Collapsed && PipelineWarning.Text.Contains("pipeline.json"),
            "Malformed graph remains editable with an error");
        if (options.Contains("--shader-host"))
            Require(!await CheckShaderSources() && !shaderPassed && sourcePath == GuestShaders.Pipeline &&
                ShaderDiagnostics.Children.Count > 0, "Invalid graph diagnostic mapped to its source");
        UndoShader(ShaderUndo, new RoutedEventArgs());
        Require(project.ReadText(GuestShaders.Pipeline) == valid && PipelineEditor.Visibility == Visibility.Visible,
            "Repair restores controls without altering GLSL");
        if (options.Contains("--shader-host"))
            Require(await CheckShaderSources(), "v2 host check");
        Save(false);
        Open(path);
        Require(HasPipeline(project) && project!.ReadText(GuestShaders.Pipeline) == valid &&
            GuestShaders.Stages.All(key => source.Entries[key].SequenceEqual(project.Entries[key])),
            "Save and reopen v2 with untouched GLSL");
        await SmokeDynamicShaderPasses(output);
        SmokePointLights(output);
        string v1 = CreateShaderVersionCopy(project!, Path.Combine(output, "portable-v1", "Studio.slyn"));
        var portable = ProjectArchive.Load(v1);
        Require(!HasPipeline(portable) && GuestShaders.Stages.Append(GuestWorkspace.Manifest)
            .All(key => source.Entries[key].SequenceEqual(portable.Entries[key])), "v1 copy omits only pipeline, retains portable sources and manifest");
        string v2 = CreateShaderVersionCopy(portable, Path.Combine(output, "upgrade-v2", "Studio.slyn"));
        var upgrade = ProjectArchive.Load(v2);
        Require(upgrade.ReadText(GuestShaders.Pipeline) == GuestShaderPipeline.Defaults &&
            GuestShaders.Stages.All(key => source.Entries[key].SequenceEqual(upgrade.Entries[key])) &&
            ProjectArchive.FileHash(file) == original && ProjectArchive.Load(path).ReadText(GuestShaders.Pipeline) == valid,
            "v2 copy has schema defaults, source and both prior workspaces preserved");
        File.WriteAllText(Path.Combine(output, "pipeline-pass.txt"), Path.GetRelativePath(output, path));
    }

    private async Task SmokeShaderCapture(string output, string manifest)
    {
        if (!IsSmokeTest()) throw new InvalidOperationException();
        output = Path.GetFullPath(output);
        var game = SafeHouseInstallations.Parse(manifest) with { SettingsPath = null };
        installedGames = [game];
        UseInstallation(game);
        var sample = GuestShaders.Starter("Luna Notte", "SlyForge");
        Open(GuestWorkspace.CreateRecovered(sample, Path.Combine(output, "capture-project", "Luna.slyn")));
        LoadShaderExample("luna-notte");
        activeWorld = game.Worlds.First(world => world.Code == "v_ext");
        shaderView = ShaderView.Preview;
        LayoutShaderView(true);
        await Dispatcher.Yield(DispatcherPriority.ApplicationIdle);
        if (!stageImage) ToggleStageImage(StagePicture, new RoutedEventArgs());
        await ShaderPreview.VerifyCaptureAsync(game.Region);
        await ShaderPreview.Pending;
        CaptureValueForm(this, output, "game-frame.png");
        File.WriteAllText(Path.Combine(output, "shader-capture-pass.txt"),
            $"{game.Region} · OpenGL · {ShaderPreview.SourceLabel.Text} · {ShaderPreview.ResultLabel.Text}");
    }

    private static void SmokeShaderTransactions(ProjectArchive project)
    {
        const string text = "{\"label\":\"Å🌙\",\"nested\":{\"default\":0.7},\"settings\":{\"sf_shader_strength\":{\"label\":\"été\",\"default\":0.65}},\"extra\":true}";
        if (ShaderStrength.Read(text) is not { Value: .65 } field ||
            field.Set(text, .1) != text.Replace("0.65", "0.1") ||
            ShaderStrength.Read(text.Replace("0.65", "0.5,\"default\":0.7")) != null ||
            ShaderStrength.Read(text.Replace("0.65", "1.01")) != null)
            throw new InvalidDataException("Intensity edit changed unrelated JSON or accepted an ambiguous binding.");
        using var lifetime = new CancellationTokenSource();
        var session = Directory.CreateTempSubdirectory("sly-sdk-playtest-");
        try
        {
            string mods = session.CreateSubdirectory(Path.Combine("Profile", "Mods")).FullName;
            string config = Path.Combine(Directory.CreateDirectory(Path.Combine(mods, ".slyforge")).FullName, "shader-engine.json");
            string initial = "{\"selected\":\"studio-look\",\"watch\":false,\"paths\":0}";
            File.WriteAllText(config, initial);
            var link = new ShaderPlaySession(session, mods, project, lifetime.Token);
            link.Apply(project);
            var first = Path.Combine(mods, "ShaderPacks", link.Selected);
            if (link.Selected == GuestShaders.Effect || !File.ReadAllText(config).Contains(link.Selected) ||
                Directory.GetFiles(first).Length != 3 || GuestShaders.Read(project).Any(pair =>
                    File.ReadAllText(Path.Combine(first, pair.Key)) != pair.Value))
                throw new InvalidDataException("Incomplete GLSL staging.");
            var changed = project.Snapshot();
            changed.SetText(GuestShaders.Fragment, changed.ReadText(GuestShaders.Fragment) + "\n// second revision\n");
            link.Apply(changed);
            if (File.ReadAllText(Path.Combine(first, "post.frag")).Contains("// second revision") ||
                !File.ReadAllText(Path.Combine(mods, "ShaderPacks", link.Selected, "post.frag")).Contains("// second revision"))
                throw new InvalidDataException("A previous revision was overwritten.");
            link.Restore();
            if (File.ReadAllText(config) != initial) throw new InvalidDataException("F5 selection not restored.");
            string external = initial.Replace("studio-look", "");
            File.WriteAllText(config, external);
            bool conflict = false;
            try { link.Apply(project); } catch (InvalidOperationException) { conflict = true; }
            if (!conflict || File.ReadAllText(config) != external) throw new InvalidDataException("Game selection was overwritten.");
            lifetime.Cancel();
            try { link.Restore(); throw new InvalidDataException("Expired F5 link remained writable."); }
            catch (OperationCanceledException) { }
        }
        finally { SafeHousePlaytest.RemoveSession(session); }
        if (Directory.Exists(session.FullName)) throw new InvalidDataException("Temporary profile was left over.");
    }

    private bool shaderLiveProof;
    private int shaderLiveStep;

    // Drive the same UI actions a developer uses. Advance only when the
    // renderer acknowledges a swap, never on a timer or a file change.
    private void ContinueShaderLiveProof()
    {
        if (shaderLink is not { IsClosed: false } link || testedShaderLook != link.Selected) return;
        if (link.Pipeline) { AdvanceLivePipeline(); return; }
        if (shaderLiveStep == 0 && testedShaderLook == GuestShaders.Effect && ShaderSend.IsEnabled)
        {
            shaderLiveStep = 1;
            shaderFields["radius"].Slider.Value = 5;
            ShaderSend.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
        }
        else if (shaderLiveStep == 1 && testedShaderLook == "studio-live-1" && ShaderRestore.IsEnabled)
        {
            shaderLiveStep = 2;
            ShaderRestore.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
        }
        else if (shaderLiveStep == 2 && testedShaderLook == GuestShaders.Effect)
        {
            shaderLiveStep = 3;
            shaderFields["radius"].Slider.Value = 4;
        }
    }

    // Reuse the normal command, permission staging, bounded frame capture,
    // runtime timeout and profile cleanup. Never compile an imported project.
    private async Task SmokeShaderF5(string output, string manifest, string backend, bool live, bool pipeline, bool saveCapture, bool points, bool ray)
    {
        if (!IsSmokeTest() || backend is not ("opengl" or "vulkan"))
            throw new InvalidDataException("Expected opengl or vulkan.");

        if (saveCapture && !pipeline) throw new InvalidDataException("Captures require --pipeline-v2.");
        if (ray && (!pipeline || backend != "vulkan")) throw new InvalidDataException("Ray queries require Vulkan and --pipeline-v2.");
        if (points && !saveCapture) throw new InvalidDataException("Point tests require --pipeline-v2 --save-capture.");
        output = Path.GetFullPath(output);
        foreach (var name in new[] { "flight.png", "arguments.txt", "game.log", "shader-f5-pass.txt" })
            if (File.Exists(Path.Combine(output, name))) throw new IOException("Use a fresh output directory.");
        var game = SafeHouseInstallations.Parse(manifest) with { SettingsPath = null };
        var runtime = SafeHouseInstallations.GuestRuntime(game).RuntimePath;
        if (runtime == SafeHouseInstallations.GuestRuntimePath) SafeHousePlaytest.RequireBundledRuntime(runtime, "GuestRuntime");
        else if (runtime == SafeHouseInstallations.BundledRuntimePath) SafeHousePlaytest.RequireBundledRuntime(runtime, "WorldEditor");
        else throw new InvalidOperationException("The F5 smoke requires a bundled runtime.");
        installedGames = [game];
        UseInstallation(game);
        var sample = GuestShaders.Starter("Luna Notte", "SlyForge");
        if (pipeline) sample.SetText(GuestShaders.Pipeline, GuestShaderPipeline.Defaults);
        if (ray) SetRayFixture(sample);
        string path = GuestWorkspace.CreateRecovered(sample, Path.Combine(output, "project", "Luna.slyn"));
        Open(path);
        LoadShaderExample("luna-notte");
        SetShaderNumber("intensity", 65);
        SetShaderNumber("radius", 4);
        if (points) PreparePointSmoke(output);
        ShaderBackend.SelectedIndex = backend == "opengl" ? 1 : 2;
        if (ray) await SmokeRayActivation(output);
        FreeRoamMenu.IsChecked = true;
        if (project?.ReadText(GuestWorkspace.CppMain) != sample.ReadText(GuestWorkspace.CppMain) ||
            !ShaderEditing || !PreferFreeRoam || DefaultModPlaytestWorld(game)?.Code != "v_ext" ||
            !await CheckShaderSources())
            throw new InvalidOperationException("Expected the checked Luna test fixture. " + ShaderFeedback.Text);
        shaderLiveStep = 0;
        liveOriginal = liveEdited = null;
        if (live && (!ShaderLive.IsEnabled || ShaderLive.IsChecked == true || !ShaderLiveSource.Allowed(project)))
            throw new InvalidOperationException("The private Live GLSL test requires the opt-in starter.");
        shaderLiveProof = live;
        ShaderLive.IsChecked = live;
        string captureFile = Path.Combine(Path.GetFullPath(output), "view.sfcapture");
        if (saveCapture)
        {
            if (ShaderReplay.Visibility != Visibility.Visible || !ShaderReplaySave.IsEnabled || File.Exists(captureFile))
                throw new InvalidOperationException("The private capture action is unavailable.");
            ArmReplay(new(captureFile, guestWorkspace?.Root));
            ChooseReplayDestination(ShaderReplaySave, new RoutedEventArgs());
            if (replayDestination != null) throw new InvalidOperationException("Capture cancellation failed.");
            ArmReplay(new(captureFile, guestWorkspace?.Root));
        }
        try { await SendPlaytestShortcut(output); }
        finally { shaderLiveProof = false; }
        var arguments = File.ReadAllLines(Path.Combine(output, "arguments.txt"));
        string Argument(string key) => Array.IndexOf(arguments, key) is var i && i >= 0 ? arguments[i+1] :
            throw new InvalidDataException("Missing " + key);
        var profile = Argument("--user-dir");
        if (saveCapture)
        {
            if (Argument("--msaa") != "0" || Argument("--internal-res") != "0" || Argument("--upscale") != "0" ||
                replayDestination != null || replaySaved is not { World: 3, Width: 1280, Height: 720 } saved ||
                saved.Backend != backend || !File.Exists(captureFile))
                throw new InvalidOperationException("F5 did not export the requested fresh native-scale capture.");
            if (points) CheckPointCapture(captureFile, output);
            File.WriteAllText(Path.Combine(output, "replay-pass.txt"),
                $"{saved.Backend} · {saved.World} · {saved.Width} × {saved.Height} · {saved.Submitted} lights");
        }
        else if (replayDestination != null || replaySaved != null || File.Exists(captureFile))
            throw new InvalidOperationException("Unexpected replay output.");
        if (Argument("--mods") != Path.Combine(profile, "Mods") || Directory.Exists(profile) ||
            Argument("--renderer") != backend || !arguments.Contains("--mod-free-roam"))
            throw new InvalidDataException("Unexpected arguments or F5 did not clean up the session.");
        var trace = File.ReadAllLines(Path.Combine(output, "game.log"));
        if (ray) VerifyRayGame(output, trace);
        var expected = backend == "opengl" ? "OpenGL" : "Vulkan";
        if (!trace.Any(s => s.StartsWith("sly-runtime: active shader-engine ", StringComparison.Ordinal)) ||
            !trace.Any(s => s.StartsWith($"shader-engine: applied studio-look ({expected})", StringComparison.Ordinal)) ||
            !trace.Any(s => s.StartsWith("shader-engine: ", StringComparison.Ordinal) && s.Contains("intensity 0.65")) ||
            trace.Any(s => s.Contains("shader-engine: rejected") || s.Contains("quarantined")))
            throw new InvalidOperationException("No successful 65% Studio Look application. See game.log.");
        if (pipeline)
        {
            if (trace.Any(line => line.StartsWith("studio-v2: frame bypassed", StringComparison.Ordinal)) ||
                ShaderLive.IsChecked == true || shaderLink != null)
                throw new InvalidDataException("Unexpected v2 frame or link state.");
            var sampleFrame = trace.Where(line => line.StartsWith(ShaderLightSnapshot.Prefix, StringComparison.Ordinal))
                .Select(ShaderLightSnapshot.Read).OfType<ShaderLightSnapshot>().MaxBy(report => report.Submitted);
            if (sampleFrame == null) throw new InvalidDataException("No v2 host report.");
            ShaderLights.Receive(sampleFrame);
            ShaderLights.Section.IsExpanded = true;
            PipelinePanel.IsExpanded = false;
            ShaderLights.BringIntoView();
            await Dispatcher.Yield(DispatcherPriority.ApplicationIdle);
            CaptureValueForm(this, output, "shader-pipeline-host.png");
        }
        if (live && pipeline) VerifyLivePipeline(output, trace, expected);
        else if (live)
        {
            int first = Array.FindIndex(trace, line => line.StartsWith($"shader-engine: applied studio-look ({expected})", StringComparison.Ordinal));
            int revised = Array.FindIndex(trace, line => line.StartsWith($"shader-engine: applied studio-live-1 ({expected})", StringComparison.Ordinal));
            int restored = Array.FindLastIndex(trace, line => line.StartsWith($"shader-engine: applied studio-look ({expected})", StringComparison.Ordinal));
            if (shaderLiveStep != 3 || revised <= first || restored <= revised || shaderLink != null ||
                ShaderLive.IsChecked == true || shaderFields["radius"].Slider.Value != 4)
                throw new InvalidOperationException($"Live GLSL proof stopped at {shaderLiveStep}. " + ShaderLinkState.Text);
        }
        foreach (var line in trace.Where(s => s.StartsWith("shader-engine: ", StringComparison.Ordinal)))
            ObserveShaderTest(projectSession, line);
        shaderView = ShaderView.Preview;
        LayoutShaderView(true);
        await Dispatcher.Yield(DispatcherPriority.ApplicationIdle);
        // The F5 capture already contains the effect. Compare it with bypass
        // for the capture round trip, never present double grading as evidence.
        SetShaderNumber("intensity", 0);
        if (!ShaderPreview.LoadFrame(Path.Combine(output, "flight.png"), true))
            throw new InvalidOperationException("Unreadable F5 frame.");
        await ShaderPreview.Pending;
        if ((!pipeline && !ShaderPreview.IsCurrent) || ShaderPreview.Before.Source is not { Width: > 0 })
            throw new InvalidOperationException("No F5 frame in the comparison.");
        File.WriteAllText(Path.Combine(output, "shader-f5-pass.txt"),
            $"{game.Region} · {expected} · v_ext · isolated F5 · Luna Notte 65% · radius 4 · {ShaderPreview.SourceLabel.Text}" +
            (pipeline ? " · v2 host reported frame data" : "") +
            (live && pipeline ? " · renderer confirmed new LUT + point pipeline, radius 5 and restored package" :
                live ? " · renderer confirmed 4 → 5 → restored package" : ""));
    }

    // Round trip a copy. The optional external file supplies data only, never
    // a build command, imported executable, project compiler or playtest input.
    private async Task SmokeShaderStudio(string output, string[] options)
    {
        if (!IsSmokeTest()) throw new InvalidOperationException();
        output = Path.GetFullPath(output);
        int guard = Array.IndexOf(options, "--export-guard");
        if (guard >= 0)
        {
            await SmokeShaderExport(output, Path.GetFullPath(options[guard + 1]));
            return;
        }
        string? input = options.FirstOrDefault(x => x.EndsWith(".slyn", StringComparison.OrdinalIgnoreCase));
        string? digest = input == null ? null : ProjectArchive.FileHash(input);
        string log = Path.Combine(output, "shader-checks.txt");
        void Require(bool good, string description)
        {
            if (!good) throw new InvalidDataException("Shader Studio · " + description + "\n" + ShaderFeedback.Text);
            File.AppendAllText(log, "PASS " + description + Environment.NewLine);
        }
        async Task Shot(string name)
        {
            await Dispatcher.Yield(DispatcherPriority.ApplicationIdle);
            if (ShaderPreview.IsVisible) await ShaderPreview.Pending;
            UpdateLayout();
            CaptureValueForm(this, output, name + ".png");
        }

        string folder = "copy-" + Guid.NewGuid().ToString("N")[..8];
        var sample = input != null ? ProjectArchive.Load(input) : GuestShaders.Starter("Studio Look", "Zoë · 光");
        string path = GuestWorkspace.CreateRecovered(sample, Path.Combine(output, folder, "Roundtrip.slyn"));
        Open(path);
        Require(ShaderEditing && sourcePath == GuestShaders.Fragment && project != null && !CodeEditor.IsReadOnly,
            "Editable GLSL source opens from .slyn");
        var p = project!;
        Require(p.Author == sample.Author && GuestShaders.Stages.All(name => p.ReadText(name) == sample.ReadText(name)) &&
            p.ReadText(GuestWorkspace.Manifest) == sample.ReadText(GuestWorkspace.Manifest), "Imported author, settings and all sources");
        if (input == null || ShaderCatalog.Identify(p.ReadText(GuestShaders.Fragment)) != "luna-notte")
            LoadShaderExample("luna-notte");
        var comment = "\n// SlyForge · naïef · 夜\n";
        CodeEditor.Document.Insert(CodeEditor.Document.TextLength, comment);
        shaderFields["radius"].Slider.Value = 4;
        shaderFields["intensity"].Slider.Value = 50;
        shaderFields["intensity"].Slider.Value = 65;
        shaderFields["shadowTint"].Slider.Value = .37;
        var fragment = p.ReadText(GuestShaders.Fragment);
        string manifest = p.ReadText(GuestWorkspace.Manifest);
        Require(ShaderStrength.Read(manifest)?.Value == .65 && ShaderCatalog.Read(fragment)["radius"] == 4 &&
            ShaderCatalog.Read(fragment)["shadowTint"] == .37 && fragment.EndsWith(comment, StringComparison.Ordinal),
            "65%, radius 4, tint 0.37 and handwritten UTF-8 comment");
        LoadShaderExample("ink");
        Require(ShaderCatalog.Identify(p.ReadText(GuestShaders.Fragment)) == "ink", "Switch example");
        UndoShader(ShaderUndo, new RoutedEventArgs());
        Require(p.ReadText(GuestShaders.Fragment) == fragment && p.ReadText(GuestWorkspace.Manifest) == manifest, "Grouped undo");
        UndoShader(ShaderRedo, new RoutedEventArgs());
        Require(ShaderCatalog.Identify(p.ReadText(GuestShaders.Fragment)) == "ink", "Grouped redo");
        UndoShader(ShaderUndo, new RoutedEventArgs());
        ResetShaderValues(ShaderReset, new RoutedEventArgs());
        Require(p.ReadText(GuestShaders.Fragment).EndsWith(comment, StringComparison.Ordinal), "Reset preserves comments");
        UndoShader(ShaderUndo, new RoutedEventArgs());
        int binding = CodeEditor.Text.IndexOf("@sf radius", StringComparison.Ordinal);
        Require(binding > 0, "Radius binding found");
        CodeEditor.Document.Remove(binding, 1);
        Require(!shaderFields["radius"].Slider.IsEnabled && shaderFields["bloom"].Slider.IsEnabled, "Only missing control disabled");
        UndoShader(ShaderUndo, new RoutedEventArgs());
        Require(p.ReadText(GuestShaders.Fragment) == fragment && p.ReadText(GuestWorkspace.Manifest) == manifest,
            "Manual undo restores sources");
        Save(false);
        Open(path);
        Require(project!.Author == sample.Author && project.ReadText(GuestShaders.Fragment) == fragment &&
            project.ReadText(GuestWorkspace.Manifest) == manifest && !modified, "Saved and reopened " + Path.GetRelativePath(output, path));
        Require(new[] { ScenePath, TextureMapPath }.All(key => sample.Entries.ContainsKey(key) == project.Entries.ContainsKey(key)),
            "Preserve the presence or absence of desktop scene metadata");
        if (input != null) Require(ProjectArchive.FileHash(input) == digest, "Original file unchanged");
        SmokeShaderTransactions(project);
        Require(true, "UTF-8 manifest token and isolated GLSL staging, rollback, conflict, expiration and cleanup");
        SmokeLiveV2Files();
        Require(true, "Private v2 staging, starter and version guard, LUT, points, confirmation, restore and cleanup");
        SmokeLightRecords();
        Require(true, "Synthetic host report bounds, duplicate IDs, tile count and light radius");

        foreach (var language in new[] { "nl", "en" })
        {
            Run("language-" + language);
            Width = language == "nl" ? MinWidth : 1510;
            Height = language == "nl" ? MinHeight : 900;
            FontSize = language == "nl" ? 16 : 13;
            shaderView = ShaderView.Split;
            LayoutShaderView(true);
            await Shot("shader-" + language);
            Require(CodeEditor.IsVisible && CodeEditor.ActualHeight > 60 && ShaderInspector.IsVisible &&
                ShaderLookName.Text == "Luna Notte", $"Workspace {language} · {CodeEditor.ActualWidth} × {CodeEditor.ActualHeight}");
            foreach (var button in new[] { CheckShaderButton, ShaderExamplesButton, ShaderHelpButton, ShaderPreviewButton,
                                           ShaderPlayButton, ShaderSaveButton, ShaderExportButton })
            {
                var point = button.TranslatePoint(new Point(), ShaderBar);
                Require(button.IsVisible && point.X >= -1 && point.Y >= -1 && button.ActualWidth > 10 &&
                    point.X + button.ActualWidth <= ShaderBar.ActualWidth + 1 &&
                    point.Y + button.ActualHeight <= ShaderBar.ActualHeight + 1, language + " · " + button.Name);
            }
            if (!ShaderStage.IsVisible) SwitchShaderView(ShaderPreviewButton, new RoutedEventArgs());
            if (!stageImage) ToggleStageImage(StagePicture, new RoutedEventArgs());
            await Shot("comparison-" + language);
            Require(ShaderPreview.IsVisible && ShaderPreview.IsCurrent && ShaderPreview.CurrentLook == "luna-notte",
                language + " · matched colour preview · " + ShaderPreview.ResultLabel.Text);
            if (language == "en")
            {
                await ShaderPreview.VerifyReferenceAsync(output);
                Require(ShaderPreview.IsCurrent, "Reference frames, split, stale state, alpha and all parameters");
            }
        }

        RevealShaderCode();
        ReportShaderError("src/post.frag:2:3: Only one bounded for loop per stage.\nsrc/common.glsl:2:2: First loop in this stage.");
        Require(CodeEditor.TextArea.Caret.Line == 2 && CodeEditor.TextArea.Caret.Column == 3 &&
            ShaderDiagnostics.Children.Count == 2, "Two mapped diagnostics");
        ((Button)ShaderDiagnostics.Children[1]).RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
        Require(sourcePath == GuestShaders.Common && CodeEditor.TextArea.Caret.Line == 2, "Jump to first loop in common.glsl");
        OpenText(GuestShaders.Fragment);
        if (options.Contains("--shader-host"))
        {
            var pending = CheckShaderSources();
            CheckShaderClick(this, new RoutedEventArgs());
            Require(!await pending && shaderCheck == null && !shaderPassed, "Explicit cancellation");
            var stale = CheckShaderSources();
            CodeEditor.Document.Insert(CodeEditor.Document.TextLength, "\n// pending\n");
            Require(!await stale && shaderCheck == null && !shaderPassed, "Late result discarded on edit");
            UndoShader(ShaderUndo, new RoutedEventArgs());
            Require(await CheckShaderSources(), "Vulkan check · " + shaderError);
            await Shot("shader-passed");
            CodeEditor.Document.Insert(CodeEditor.Document.TextLength, "\nvec3 sfFailure() { return sfUnknownName; }\n");
            Require(!await CheckShaderSources() && !shaderPassed && shaderError != null, "Invalid GLSL rejected · " + shaderError);
            await Shot("shader-failed");
            UndoShader(ShaderUndo, new RoutedEventArgs());
            Require(!shaderPassed && project.ReadText(GuestShaders.Fragment) == fragment, "Undo compile failure");
        }
        File.WriteAllText(Path.Combine(output, "shader-roundtrip.txt"), Path.GetRelativePath(output, path));
    }
}
