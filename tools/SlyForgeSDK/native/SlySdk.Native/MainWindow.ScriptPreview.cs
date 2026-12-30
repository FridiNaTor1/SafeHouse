using System.Globalization;
using System.IO;
using System.Text.Json.Nodes;
using System.Windows;
using System.Windows.Automation;
using System.Windows.Controls;
using System.Windows.Media;
using System.Windows.Threading;

namespace SlySdk.Native;

public partial class MainWindow
{
    private bool scriptOutputVisible;
    private GridLength consoleOutputHeight;
    private GridLength scriptOutputHeight = new(207);
    private bool changingPreviewWorlds;
    private SafeHouseInstallations.Installation? previewInstallation;
    private CancellationTokenSource? scriptPreviewRequest;
    private Task scriptPreviewTask = Task.CompletedTask;
    private SafeHouseLivePreview.Frame? receivedPreviewFrame;
    private SafeHouseLivePreview.Frame? displayedPreviewFrame;
    private bool previewImagePaused;
    private bool previewUsesMod;
    private string? scriptPreviewError;

    private SafeHouseInstallations.World? ScriptPreviewWorld => ScriptPreviewWorlds.SelectedItem as SafeHouseInstallations.World;
    private SafeHouseInstallations.World? CurrentPlaytestWorld =>
        current == "scripts" && !InGadgetJsonWorkspace ? ScriptPreviewWorld ?? activeWorld : activeWorld;

    private void SetScriptOutputLayout(bool visible)
    {
        if (visible == scriptOutputVisible) return;
        var row = Shell.RowDefinitions[4];
        if (visible)
        {
            consoleOutputHeight = row.Height;
            row.Height = scriptOutputHeight;
        }
        else
        {
            scriptOutputHeight = row.Height;
            row.Height = consoleOutputHeight;
            CancelScriptPreview();
        }
        scriptOutputVisible = visible;
        ScriptPreviewSplitColumn.Width = ScriptPreviewColumn.Width = new GridLength(0);
        SetScriptGraphLayout(visible && !InGadgetJsonWorkspace);
        ScriptPreviewPane.Visibility = ScriptPreviewSplitter.Visibility = Visibility.Collapsed;
        ScriptGraphPane.Visibility = visible && !InGadgetJsonWorkspace ? Visibility.Visible : Visibility.Collapsed;
        if (visible) RefreshScriptPreviewWorlds();
    }

    private void RefreshScriptPreviewWorlds()
    {
        var installation = activeInstallation;
        var oldWorld = ScriptPreviewWorld;
        var worlds = GetWorlds().Where(world => world.Code is not ("dvd_menu" or "sampler_menu")).ToArray();
        var desired = activeWorld is { } currentWorld && worlds.Contains(currentWorld)
            ? currentWorld : worlds.FirstOrDefault(world => world == oldWorld);
        var selected = desired ?? worlds.FirstOrDefault(world => world.Code == "v_ext") ?? worlds.FirstOrDefault();
        changingPreviewWorlds = true;
        try
        {
            ScriptPreviewWorlds.ItemsSource = worlds;
            ScriptPreviewWorlds.SelectedItem = selected;
        }
        finally { changingPreviewWorlds = false; }

        if (previewInstallation != installation || selected != oldWorld) ClearScriptPreview();
        previewInstallation = installation;
        UpdateScriptPreviewControls();
        UpdatePlaytestControls();
    }

    private void ScriptPreviewWorldChanged(object sender, SelectionChangedEventArgs e)
    {
        if (!ready || changingPreviewWorlds) return;
        ClearScriptPreview();
        UpdateScriptPreviewControls();
        UpdatePlaytestControls();
    }

    private void ScriptPreviewPlayClicked(object sender, RoutedEventArgs e)
    {
        if (scriptPreviewRequest is null) StartScriptPreview();
        else if (!scriptPreviewRequest.IsCancellationRequested && receivedPreviewFrame is { } frame)
        {
            previewImagePaused = !previewImagePaused;
            if (!previewImagePaused) DisplayScriptPreviewFrame(frame);
            UpdateScriptPreviewControls();
        }
    }

    private void ScriptPreviewStopClicked(object sender, RoutedEventArgs e) => CancelScriptPreview();

    private async void ScriptPreviewRestartClicked(object sender, RoutedEventArgs e)
    {
        var breakpoint = luaDebugging ? LuaBreakpointLine ?? 0 : (int?)null;
        CancelScriptPreview();
        await scriptPreviewTask;
        StartScriptPreview(breakpoint);
    }

    private void CancelScriptPreview()
    {
        scriptPreviewRequest?.Cancel();
        previewImagePaused = false;
        UpdateScriptPreviewControls();
    }

    private void ClearScriptPreview()
    {
        CancelScriptPreview();
        receivedPreviewFrame = displayedPreviewFrame = null;
        ScriptPreviewImage.Source = null;
        scriptPreviewError = null;
        previewUsesMod = false;
    }

    private void StartScriptPreview(int? breakpoint = null)
    {
        if (current != "scripts" || scriptPreviewRequest is not null || ScriptPreviewWorld is not { } world
            || activeInstallation is not { } installation || !File.Exists(installation.RuntimePath)) return;
        ClearScriptPreview();
        var request = new CancellationTokenSource();
        scriptPreviewRequest = request;
        luaDebugging = breakpoint is not null;
        UpdateScriptPreviewControls();
        scriptPreviewTask = RunScriptPreview(installation, world, request, breakpoint);
    }

    private async Task RunScriptPreview(
        SafeHouseInstallations.Installation game, SafeHouseInstallations.World world, CancellationTokenSource request, int? breakpoint)
    {
        using (request)
        {
            var token = request.Token;
            DirectoryInfo? session = null;
            try
            {
                var compatibleProject = project is { } archive && archive.Regions.Contains(game.Region, StringComparer.OrdinalIgnoreCase)
                    ? archive : null;
                var luaProject = HasLuaMod ? compatibleProject : null;
                if (HasLuaMod && luaProject is null)
                    throw new InvalidOperationException(T("Kies op Start de regio van de Lua-mod.", "Choose the Lua mod's region on Welcome."));
                var drafts = compatibleProject is null ? [] : worldEdits.Where(edit => edit.Region == game.Region && edit.Record == world.Record).ToArray();
                var scripts = compatibleProject is null ? [] : SafeHouseSpliceScripts.Changed(compatibleProject)
                    .Where(edit => edit.Origin.Region == game.Region && edit.Origin.Record == world.Record).ToArray();
                var snapshots = compatibleProject is null ? [] : SafeHouseNativeWorldProject.Read(compatibleProject, game, world);
                var replacements = compatibleProject is null ? new Dictionary<string, byte[]>() : GetTextureReplacements(compatibleProject);
                previewUsesMod = luaProject is not null || drafts.Length > 0 || scripts.Length > 0 || snapshots.Length > 0 || replacements.Count > 0;
                var manifest = previewUsesMod ? (JsonObject)compatibleProject!.Manifest.DeepClone() : null;

                session = Directory.CreateTempSubdirectory("sly-sdk-playtest-");
                string? package = null;
                SafeHouseLuaLibraries.SourceMap? luaSourceMap = null;
                if (luaProject is not null)
                {
                    await SafeHouseLuaMods.RequireRuntime(game, LuaRuntimeRequired, token);
                    if (breakpoint is not null)
                        await SafeHouseLuaMods.RequireDebugger(game,
                            T("De gekoppelde SafeHouse-runtime ondersteunt deze Lua-debugger nog niet.",
                                "The linked SafeHouse runtime does not support this Lua debugger yet."), token);
                    package = Path.Combine(session.FullName, "lua-preview.sly3mod");
                    luaSourceMap = await SafeHouseLuaMods.Build(luaProject, game, drafts, replacements, package, token, scripts, snapshots);
                    if (breakpoint is not null && luaSourceMap.HasLibraries)
                        throw new InvalidOperationException(LuaLibraryDebugUnavailable);
                }
                else if (drafts.Length > 0 || scripts.Length > 0 || snapshots.Length > 0)
                {
                    package = Path.Combine(session.FullName, "preview.sly3mod");
                    await SafeHouseWorldMods.Build(game, drafts, manifest!, replacements, package, token,
                        scripts: scripts, assetEntries: compatibleProject!.Entries, nativeWorlds: snapshots);
                }
                var start = await Task.Run(() => SafeHousePlaytest.Prepare(game, world, session, manifest, replacements, package), token);
                if (luaProject is not null && breakpoint is { } lineNumber)
                    luaDebugger = SafeHouseLuaDebug.Attach(start, session, luaProject.Manifest["id"]!.GetValue<string>(), lineNumber);
                Log(T($"Live preview gestart · {GameLabel(game)} · {world.Code}", $"Live preview started · {GameLabel(game)} · {world.Code}"));
                await SafeHouseLivePreview.Run(start, world, session, frame => Dispatcher.InvokeAsync(() =>
                {
                    if (request != scriptPreviewRequest || token.IsCancellationRequested || current != "scripts") return;
                    var first = receivedPreviewFrame is null;
                    receivedPreviewFrame = frame;
                    if (!previewImagePaused) DisplayScriptPreviewFrame(frame);
                    if (first) UpdateScriptPreviewControls();
                }, DispatcherPriority.Background, token).Task, token, line =>
                {
                    if (breakpoint is not null) QueueLuaDebuggerUpdate(request, line);
                    QueueLuaRuntimeOutput(luaProject, line, luaSourceMap);
                });
            }
            catch (OperationCanceledException) when (token.IsCancellationRequested) { }
            catch (Exception issue)
            {
                if (!token.IsCancellationRequested)
                {
                    scriptPreviewError = issue.Message;
                    Log(issue.Message, true);
                }
            }
            finally
            {
                if (session is not null) await Task.Run(() => SafeHousePlaytest.RemoveSession(session));
                if (request == scriptPreviewRequest)
                {
                    scriptPreviewRequest = null;
                    previewImagePaused = false;
                    luaDebugger = null;
                    luaPause = null;
                    luaDebugging = luaDebugResuming = false;
                    UpdateScriptPreviewControls();
                }
            }
        }
    }

    private void DisplayScriptPreviewFrame(SafeHouseLivePreview.Frame frame)
    {
        displayedPreviewFrame = frame;
        ScriptPreviewImage.Source = frame.Image;
        ScriptPreviewHint.Visibility = Visibility.Collapsed;
        ScriptPreviewStatus.Text = ScriptPreviewCaption();
    }

    private string ScriptPreviewCaption()
    {
        if (scriptPreviewError is { } failure) return T("Previewprobleem · ", "Preview error · ") + failure;
        if (scriptPreviewRequest?.IsCancellationRequested == true) return T("Preview stoppen…", "Stopping preview…");
        if (luaPause is not null) return T("Gepauzeerd door Lua-debugger", "Paused by Lua debugger");
        if (displayedPreviewFrame is { } frame)
        {
            var state = previewImagePaused ? T("Beeld gepauzeerd", "Image paused")
                : scriptPreviewRequest is null ? T("Preview gestopt", "Preview stopped") : "Live";
            var culture = CultureInfo.GetCultureInfo(T("nl-BE", "en-US"));
            var time = frame.GameTime is double seconds ? seconds.ToString("0.00", culture) + " s" : $"Frame {frame.Number}";
            var mod = previewUsesMod ? T(" · Projectmod", " · Project mod") : "";
            return $"{state} · {time}{mod}";
        }
        return scriptPreviewRequest is null
            ? activeInstallation is { } game && File.Exists(game.RuntimePath) ? GameLabel(game) : T("SafeHouse-runtime vereist", "SafeHouse runtime required")
            : T("SafeHouse laadt het level…", "SafeHouse is loading the level…");
    }

    private void UpdateScriptPreviewControls()
    {
        var world = ScriptPreviewWorld;
        var available = world is not null && activeInstallation is { } game && File.Exists(game.RuntimePath);
        var running = scriptPreviewRequest is not null;
        var stopping = scriptPreviewRequest?.IsCancellationRequested == true;
        ScriptPreviewTitle.Text = world is null ? "Live preview" : $"Live preview · {world.Code}";
        ScriptPreviewPlay.IsEnabled = available && !stopping && (!running || receivedPreviewFrame is not null);
        ScriptPreviewStop.IsEnabled = running && !stopping;
        ScriptPreviewRestart.IsEnabled = available && !stopping;
        var pause = running && receivedPreviewFrame is not null && !previewImagePaused;
        ScriptPreviewPlayGlyph.Data = (Geometry)FindResource(pause ? "PauseIcon" : "PlayIcon");
        Describe(ScriptPreviewPlay, pause ? T("Pauzeer beeld", "Pause image")
            : previewImagePaused ? T("Hervat beeld", "Resume image") : T("Start live preview", "Start live preview"));
        Describe(ScriptPreviewStop, T("Stop preview", "Stop preview"));
        Describe(ScriptPreviewRestart, T("Herstart level", "Restart level"));
        Describe(ScriptPreviewWorlds, T("Kies het level voor preview en Playtest", "Choose the level for preview and Playtest"));
        ScriptPreviewHint.Visibility = ScriptPreviewImage.Source is null ? Visibility.Visible : Visibility.Collapsed;
        ScriptPreviewHint.Text = luaPause is not null ? T("SafeHouse wacht op de Lua-debugger.", "SafeHouse is waiting on the Lua debugger.")
            : scriptPreviewError is not null ? T("Preview kon niet laden.", "Preview could not load.")
            : running ? T("Level wordt geladen…", "Loading level…")
            : available ? T("Start om het level live te bekijken.", "Start to view the level live.")
            : T("Koppel SafeHouse op het startscherm.", "Connect SafeHouse on Welcome.");
        ScriptPreviewStatus.Text = ScriptPreviewCaption();
        UpdateLuaDebuggerControls();

        static void Describe(FrameworkElement element, string label)
        {
            element.ToolTip = label;
            AutomationProperties.SetName(element, label);
        }
    }

    private void UpdateScriptGraphSource()
    {
        if (current != "scripts") return;
        var isLua = sourcePath is { } file && IsLuaSource(file);
        ScriptGraphPane.SetDocument(isLua ? sourcePath : null, isLua ? CodeEditor.Text : null);
        ScriptGraphPane.SelectLine(CodeEditor.TextArea.Caret.Line);
    }

    private void SetScriptGraphLayout(bool visible)
    {
        ScriptGraphSplitColumn.Width = new GridLength(visible ? 4 : 0);
        ScriptGraphColumn.Width = new GridLength(visible ? .93 : 0, visible ? GridUnitType.Star : GridUnitType.Pixel);
        ScriptGraphSplitter.Visibility = visible ? Visibility.Visible : Visibility.Collapsed;
    }
}
