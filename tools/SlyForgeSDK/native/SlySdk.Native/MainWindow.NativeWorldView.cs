using System.Diagnostics;
using System.ComponentModel;
using System.IO;
using System.Text;
using System.Windows;
using System.Windows.Automation;
using System.Windows.Controls;
using System.Windows.Threading;

namespace SlySdk.Native;

public partial class MainWindow
{
    private NativeWorldSession? nativeWorldSession;
    private Task nativeWorldTask = Task.CompletedTask;
    private bool savingNativeWorld;
    private bool closingNativeWorld;

    private sealed class NativeWorldSession(SafeHouseInstallations.Installation game, SafeHouseInstallations.World world,
        DirectoryInfo scratch)
    {
        internal SafeHouseInstallations.Installation Game { get; } = game;
        internal SafeHouseInstallations.World World { get; } = world;
        internal DirectoryInfo Scratch { get; } = scratch;
        internal string LinkDirectory { get; } = scratch.CreateSubdirectory("EditorLink").FullName;
        internal string ProjectDirectory => Path.Combine(Scratch.FullName, "world-editor");
        internal CancellationTokenSource Stop { get; } = new();
        internal Stopwatch Opening { get; } = Stopwatch.StartNew();
        internal LiveSceneState Scene { get; } = new();
        internal SourceInventory Inventory { get; } = new();
        internal bool Ready { get; set; }
        internal bool OpenFromAbove { get; set; }
        internal bool Above { get; set; }
        internal bool CanvasOnly { get; set; }
        internal ulong LastPlayRequest { get; set; }
        internal (int Epoch, int Id, long Revision)? ActorStamp;
        internal WorldLoadingStep LoadingStep { get; set; }
        internal bool CaptureFailed { get; set; }
        internal DateTime AtmosphereStamp { get; set; }
        internal bool Dirty => CaptureFailed || File.Exists(Link("dirty.txt"));
        internal bool RuntimeDirty => Dirty && ReadNativeIndicator(Link("dirty.txt")) != "authoring";
        internal string? RecoveryRevision { get; set; }
        internal bool DiscardOnClose { get; set; }
        internal string Link(string name) => Path.Combine(LinkDirectory, name);
        internal bool HasSavedParts => Directory.Exists(Path.Combine(ProjectDirectory, "files"))
            && Directory.EnumerateFiles(Path.Combine(ProjectDirectory, "files"), "*", SearchOption.AllDirectories).Any();
        internal bool HasPrefabFiles => Directory.Exists(Path.Combine(ProjectDirectory, "prefabs"))
            && Directory.EnumerateFiles(Path.Combine(ProjectDirectory, "prefabs"), "*.prefab.json").Any();
        internal Task? Execution { get; set; }
        internal Task Commands { get; set; } = Task.CompletedTask;
        internal string? Tool { get; set; }
        internal string? Panel { get; set; }
    }

    private enum WorldLoadingStep { Preparing, Waiting, Restoring, Rendering }

    private void UpdateWorldLoading()
    {
        var session = nativeWorldSession;
        bool loading = session is { Ready: false };
        // A WPF overlay cannot cover a visible native child HWND. Hide the parent itself
        // until the editor reports a first buffer swap for this exact session.
        WorldEditorSurface.Visibility = session is { Ready: true } && EditorGame?.IsPlaying != true
            ? Visibility.Visible : Visibility.Hidden;
        WorldLoadingPanel.Visibility = loading ? Visibility.Visible : Visibility.Collapsed;
        if (!loading || session is null) return;
        WorldLoadingLevel.Text = T($"Level openen · {session.World.Code}", $"Opening level · {session.World.Code}");
        WorldLoadingGame.Text = GameLabel(session.Game);
        WorldLiveStatus.Text = session.LoadingStep switch
        {
            WorldLoadingStep.Waiting => T("Vorig level sluiten…", "Closing previous level…"),
            WorldLoadingStep.Restoring => T("Opgeslagen levelwijzigingen herstellen…", "Restoring saved level edits…"),
            WorldLoadingStep.Rendering => T("Level laden en eerste 3D-beeld opbouwen…", "Loading the level and rendering the first frame…"),
            _ => T("3D-editor voorbereiden…", "Preparing the 3D editor…")
        };
        CancelWorldLoading.Content = T("Annuleren", "Cancel");
    }

    private void CancelNativeWorldLoad(object sender, RoutedEventArgs args)
    {
        if (nativeWorldSession is not { Ready: false } session || session.World != activeWorld) return;
        ResetWorldSelection();
        WorldPreviewHint.Text = T("Laden geannuleerd. Kies een level in de Projectverkenner.", "Loading cancelled. Choose a level in Project Explorer.");
        BrowseWorlds();
    }

    private bool LiveWorldVisible => WorldLivePane.Visibility == Visibility.Visible;

    private void UpdateNativeWorldControls()
    {
        WorldLiveTab.Content = T("3D-editor", "3D editor");
        WorldLiveTab.ToolTip = T("Bewerk het echte level in de ingebouwde wereldeditor.",
            "Edit the actual level in the built-in world editor.");
        WorldLiveTab.IsEnabled = activeWorld is { Code: not ("dvd_menu" or "sampler_menu") }
            && activeInstallation is not null && SafeHouseWorldEditorModule.IsInstalled;
        WorldEditorTools.IsEnabled = nativeWorldSession is { Ready: true };
        UpdateEnvironmentAction();
        UpdateWorldLoading();
        WorldOutlinerLabel.Text = T("Objecten", "Inventory");
        WorldOutlinerButton.ToolTip = T("Zoek, plaats en bewerk levelobjecten · Ctrl+F", "Find, place and edit level objects · Ctrl+F");
        UpdateWorldSelectionStrip();
        UpdateLevelConsoleButton();
        WorldBrowseCaption.Text = T("Levels", "Levels");
        WorldBrowseButton.ToolTip = T("Kies een ander level uit de gekoppelde speldata.", "Choose another level from the connected game data.");
        WorldCreateCaption.Text = T("Plaats object", "Place object");
        WorldLightingCaption.Text = T("Licht", "Lights");
        WorldMissionsCaption.Text = T("Missies", "Missions");
        WorldMapTab.Visibility = WorldMapTab.IsEnabled ? Visibility.Visible : Visibility.Collapsed;
        foreach (var button in WorldEditorTools.Children.OfType<Button>())
        {
            var label = (string)button.Tag switch
            {
                "select" => T("Selecteer · Q", "Select · Q"),
                "move" => T("Verplaats · W", "Move · W"),
                "rotate" => T("Draai · E", "Rotate · E"),
                "scale" => T("Schaal · R", "Scale · R"),
                "frame" => T("Kader selectie · F", "Frame selection · F"),
                "duplicate" => T("Dupliceer selectie · Ctrl+D", "Duplicate selection · Ctrl+D"),
                "copy" => T("Kopieer geselecteerde wereldobjecten · Ctrl+C", "Copy selected world objects · Ctrl+C"),
                "paste" => T("Plak gekopieerde wereldobjecten · Ctrl+V", "Paste copied world objects · Ctrl+V"),
                "delete" => T("Verwijder de selectie", "Delete selection"),
                "isolate" => T("Toon alleen de selectie", "Isolate selection"),
                "hide" => T("Verberg de selectie", "Hide selection"),
                "show-all" => T("Maak alle objecten weer zichtbaar", "Show all objects"),
                "filters" => T("Zichtbaarheid per objecttype", "Visibility by object type"),
                "world-create" => T("Kies en plaats een object uit dit level.", "Choose and place an object from this level."),
                "world-lighting" => T("Bewerk kleur, sterkte en bereik van lampen in dit level.", "Edit the colour, strength and range of lights in this level."),
                "world-water" => T("Bewerk de stroming van een waterobject in dit level.", "Edit the flow of a water object in this level."),
                "world-missions" => T("Open missies, doelen en markeringen van dit level.", "Open missions, objectives, and markers in this level."),
                "world-scripts" => T("Bewerk de originele Splice-scripts van dit level.", "Edit the original Splice scripts in this level."),
                "world-tools" => T("Toon of verberg de wereldtools.", "Show or hide the world tools."),
                _ => T("Bediening van de wereldeditor · F1", "World editor controls · F1")
            };
            button.ToolTip = label;
            AutomationProperties.SetName(button, label);
            SetToolbarActive(button, (string)button.Tag == nativeWorldSession?.Tool || (string)button.Tag == nativeWorldSession?.Panel);
        }
    }

    private void ShowWorldOutliner(object sender, RoutedEventArgs args) => OpenWorldOutliner();

    private void UpdateWorldSelectionStrip()
    {
        var sceneState = nativeWorldSession?.Scene;
        bool ready = sceneState?.Snapshot is not null;
        WorldOutlinerButton.Visibility = ready ? Visibility.Visible : Visibility.Collapsed;
        WorldSelectionStrip.Visibility = ready && !CompactLevel ? Visibility.Visible : Visibility.Collapsed;
        LiveSceneObject? row = null;
        int count = 0;
        if (sceneState?.Selection is { Primary: > 0 } selected && selected.Epoch == sceneState.Snapshot?.Epoch)
        {
            sceneState.Objects.TryGetValue(selected.Primary, out row);
            count = selected.Ids.Length;
        }
        foreach (var button in WorldEditorTools.Children.OfType<Button>())
        {
            button.IsEnabled = button.Tag switch
            {
                "hide" or "isolate" or "delete" => row != null,
                "show-all" or "filters" => ready,
                _ => true
            };
        }
        WorldSelectionModel.Visibility = row?.Mesh == true ? Visibility.Visible : Visibility.Collapsed;
        WorldSelectionModel.IsEnabled = row?.MeshEditable == true && count == 1;
        WorldSelectionModelLabel.Text = T("Open in Assets", "Open in Assets");
        WorldSelectionModel.ToolTip = count > 1 ? T("Kies één model.", "Select a single model.")
            : row?.MeshEditable == true ? T("Open een GLB-kopie in Assets. Kies Gebruik geometrie in level om wijzigingen terug te plaatsen.", "Open a GLB copy in Assets. Choose Apply geometry to level to send changes back.")
            : T("Vereist opgeslagen statische geometrie met één native shader.", "Requires stored static geometry with one native shader.");
        var title = row is null
            ? T("Klik om te selecteren  ·  Rechtermuisknop + WASD om te bewegen  ·  Q W E R om te bewerken",
                "Click to select  ·  Right mouse + WASD to navigate  ·  Q W E R to edit")
            : $"{row.Label}  ·  {row.Cls}  ·  OID {row.Oid}  ·  #{row.Id}";
        if (count > 1) title = T($"{count} geselecteerd", $"{count} selected") + "  ·  " + title;
        WorldSelectionLabel.Text = title;
        WorldSelectionLabel.ToolTip = title;
    }

    private void ShowNativeWorldTab()
    {
        if (!WorldLiveTab.IsEnabled || activeInstallation is not { } game || activeWorld is not { } world) return;
        if (nativeWorldSession is { } existing && existing.World == world && existing.Game == game)
        {
            SetNativeWorldLayout();
            if (existing.Ready && existing.Above) RunNativeWorldTool(existing, "perspective");
            else if (!existing.Ready) existing.OpenFromAbove = false;
            return;
        }
        StartNativeWorld(game, world);
    }

    private void SetNativeWorldLayout()
    {
        if (beforeLevelConsole == null && restoreWorkspaceLayout != null) ToggleEditorFocus();
        showingWorldMap = true;
        WorldMapPane.Visibility = WorldContents.Visibility = Visibility.Collapsed;
        WorldLivePane.Visibility = Visibility.Visible;
        UpdateLiveWorldColumns();
        InspectorDock.Visibility = InspectorSplit.Visibility = Visibility.Collapsed;
        if (nativeWorldSession is { } session) ReflectProjection(session);
        WorldMapTab.Style = WorldObjectsTab.Style = (Style)FindResource(typeof(Button));
        UpdateNativeWorldControls();
        SyncNativeWorldFocus();
        SelectWorkspaceInTree(current);
    }

    private void StartNativeWorld(SafeHouseInstallations.Installation game, SafeHouseInstallations.World world, string? automatedCheck = null)
    {
        if (nativeWorldSession is not null) return;
        // A missing counterpart is editable before it can be packaged or played.
        if (IsGuestProject && !GuestRegionalWorkflow.CanEdit(project!, game))
        {
            LogBuild(T("Kies op Start de game-editie van je C++-mod en levelwijzigingen.",
                "On Start, choose the edition matching the C++ mod and its level edits."), OutputLevel.Warning);
            return;
        }
        var session = new NativeWorldSession(game, world, Directory.CreateTempSubdirectory("sly-sdk-playtest-"));
        session.LoadingStep = nativeWorldTask.IsCompleted ? WorldLoadingStep.Preparing : WorldLoadingStep.Waiting;
        nativeWorldSession = session;
        RenderSceneBranch(session);
        SetNativeWorldLayout();
        nativeWorldTask = RunNativeWorld(session, nativeWorldTask, automatedCheck);
    }

    private async Task RunNativeWorld(NativeWorldSession session, Task previous, string? automatedCheck)
    {
        var token = session.Stop.Token;
        try
        {
            await previous;
            token.ThrowIfCancellationRequested();
            if (session != nativeWorldSession) return;
            session.LoadingStep = WorldLoadingStep.Preparing;
            UpdateWorldLoading();
            await Dispatcher.Yield(DispatcherPriority.Loaded);
            token.ThrowIfCancellationRequested();
            var parent = WorldEditorSurface.Handle;
            if (parent == 0)
            {
                await Dispatcher.Yield(DispatcherPriority.Loaded);
                token.ThrowIfCancellationRequested();
                parent = WorldEditorSurface.Handle;
            }
            if (parent == 0) throw new InvalidOperationException(T("Het 3D-editorpaneel kon niet openen.", "The 3D editor pane could not open."));
            if (project is { } archive && (SafeHouseNativeWorldProject.HasAuthoringData(archive, session.Game, session.World)
                || SafeHouseNativeWorldProject.HasAtmosphere(archive, session.Game)))
            {
                session.LoadingStep = WorldLoadingStep.Restoring;
                UpdateWorldLoading();
                await Task.Run(() => SafeHouseNativeWorldProject.Restore(archive, session.Game, session.World, session.ProjectDirectory), token);
            }
            token.ThrowIfCancellationRequested();
            if (session != nativeWorldSession) return;
            WorldEditorSurface.PrepareHiddenViewport();
            session.LoadingStep = WorldLoadingStep.Rendering;
            UpdateWorldLoading();
            WriteNativeWorldLanguage(session);
            var profile = session.Scratch.CreateSubdirectory("Profile");
            var execution = SafeHouseWorldEditorModule.Run(session.World.Record, session.Game.DataDirectory,
                profile.FullName, session.ProjectDirectory, parent, session.LinkDirectory, automatedCheck, token);
            session.Execution = execution;
            try
            {
                await WaitForNativeWorld(session, () => File.Exists(session.Link("ready.txt")), TimeSpan.FromSeconds(110));
                token.ThrowIfCancellationRequested();
                if (session != nativeWorldSession || WorldEditorSurface.Handle != parent) return;
                session.Ready = true;
                if (session.OpenFromAbove) RunNativeWorldTool(session, "top");
                session.Opening.Stop();
                Log(T($"3D-editor gereed · {session.World.Code} · {session.Opening.ElapsedMilliseconds} ms",
                    $"3D editor ready · {session.World.Code} · {session.Opening.ElapsedMilliseconds} ms"));
                UpdateNativeWorldControls();
                if (CompactLevel) SyncNativeWorldFocus();
                await TrackNativeWorldTool(session, execution, token);
            }
            finally
            {
                if (!execution.IsCompleted)
                {
                    File.WriteAllText(session.Link("close.txt"), "");
                    try { await execution; }
                    catch (Exception) when (token.IsCancellationRequested) { }
                }
            }
        }
        catch (OperationCanceledException) when (token.IsCancellationRequested) { }
        catch (Exception issue)
        {
            if (session == nativeWorldSession && !token.IsCancellationRequested)
            {
                Log(issue.Message, true);
                if (LiveWorldVisible && activeWorld == session.World)
                {
                    ShowWorldTab(map: true);
                    WorldPreviewHint.Text = issue.Message;
                }
            }
        }
        finally
        {
            if (session == nativeWorldSession)
            {
                if (!token.IsCancellationRequested && session.Ready && !session.Dirty && !session.DiscardOnClose && applyingEnvironment!=session)
                    Try(() => CaptureNativeWorld(session));
                worldOutliner?.Close();
                nativeWorldSession = null;
                if (beforeLevelConsole != null) ShowWorldTab(map: true);
                UpdateNativeWorldControls();
                UpdatePlaytestControls();
            }
            await session.Inventory.StopAsync();
            if (!session.DiscardOnClose && session.Dirty)
                LogBuild(T($"Level niet volledig opgeslagen. Herstelbestanden bewaard in {session.ProjectDirectory}",
                    $"Level not fully saved. Recovery files kept in {session.ProjectDirectory}"), OutputLevel.Error);
            else await Task.Run(() => SafeHousePlaytest.RemoveSession(session.Scratch));
            session.Stop.Dispose();
        }
    }

    private async void CompleteNativeWorldAction(string action)
    {
        if (await SaveNativeWorldEdits()) Run(action);
    }

    private async Task<bool> SaveNativeWorldEdits()
    {
        if (savingNativeWorld || applyingEnvironment!=null || nativeWorldSession is not { Ready: true } session) return false;
        savingNativeWorld = true;
        UpdateNativeWorldControls();
        try
        {
            var saved = session.Link("saved.txt");
            var error = session.Link("save-error.txt");
            File.Delete(saved);
            File.Delete(error);
            File.WriteAllText(session.Link("save-pending.txt"), "");
            File.Move(session.Link("save-pending.txt"), session.Link("save.txt"), overwrite: true);
            await WaitForNativeWorld(session, () => File.Exists(saved) || File.Exists(error), TimeSpan.FromSeconds(35));
            if (File.Exists(error)) throw new InvalidOperationException(File.ReadAllText(error).Trim());
            CaptureNativeWorld(session);
            if (!session.Dirty) session.RecoveryRevision = null;
            return true;
        }
        catch (OperationCanceledException) { }
        catch (Exception issue) { LogBuild(issue.Message, OutputLevel.Error); }
        finally { savingNativeWorld = false; UpdateNativeWorldControls(); UpdateWorldEditControls(); }
        return false;
    }

    private void CaptureNativeWorld(NativeWorldSession session)
    {
        // The native save completes before archive verification. Keep the sandbox
        // for retry if a file is unreadable or cannot be represented in the project.
        session.CaptureFailed = true;
        var changed = false;
        if (session.HasSavedParts || session.HasPrefabFiles ||
            File.Exists(SafeHouseNativeWorldProject.AtmospherePath(session.ProjectDirectory, session.World)) ||
            SafeHouseNativeWorldProject.HasAuthoringData(project, session.Game, session.World))
        {
            EnsureAssetProject();
            changed = SafeHouseNativeWorldProject.Capture(project!, session.Game, session.World, session.ProjectDirectory);
        }
        session.CaptureFailed = false;
        if (!changed) return;
        modified = true;
        UpdatePlaytestControls();
        RefreshProjectOverview();
        Log(T($"Wereldwijzigingen opgeslagen in project · {session.World.Code}", $"World changes stored in project · {session.World.Code}"));
    }

    // The editor stages a profile after each completed gesture. Save, export
    // and playtest bypass polling and read the actual bytes even at the same timestamp.
    private void SyncNativeAtmosphere(bool poll = false)
    {
        if (nativeWorldSession is not { Ready: true } session || applyingEnvironment==session) return;
        var path = SafeHouseNativeWorldProject.AtmospherePath(session.ProjectDirectory, session.World);
        var stamp = DateTime.MinValue;
        if (poll)
        {
            if (!File.Exists(path)) return;
            stamp = File.GetLastWriteTimeUtc(path);
            if (session.AtmosphereStamp == stamp) return;
        }
        var bytes = SafeHouseNativeWorldProject.ReadEditorAtmosphere(session.Game, session.World, session.ProjectDirectory);
        if (bytes == null) return;
        EnsureAssetProject();
        var changed = SafeHouseNativeWorldProject.CaptureAtmosphere(project!, session.Game, session.World, bytes);
        if (poll) session.AtmosphereStamp = stamp;
        if (!changed) return;
        modified = true;
        UpdateWorldEditControls();
        Log(T($"Omgeving bijgewerkt · {session.World.Code}", $"Environment updated · {session.World.Code}"));
    }

    private bool CanCloseNativeWorld()
    {
        if (savingNativeWorld || applyingEnvironment!=null) return false;
        if (nativeWorldSession is not { } session) return true;
        bool discardEdits = session.Dirty;
        if (discardEdits && MessageBox.Show(this,
                T("Wil je de niet-opgeslagen wijzigingen in de 3D-editor verlaten?", "Leave the unsaved world edits in the 3D editor?"),
                "SlyForge", MessageBoxButton.YesNo, MessageBoxImage.Question, MessageBoxResult.No) != MessageBoxResult.Yes) return false;
        // Saving a group writes to the editor sandbox before the project is saved.
        // On discard the entire sandbox must stay out of the open archive.
        try { if (session.Ready && !discardEdits) CaptureNativeWorld(session); }
        catch (Exception issue) { LogBuild(issue.Message, OutputLevel.Error); return false; }
        // A later project dialog can still cancel closing. Invalidate the draft only
        // once this exact viewport actually detaches.
        session.DiscardOnClose = discardEdits;
        return true;
    }

    private void StopNativeWorld()
    {
        if (nativeWorldSession is not { } session) return;
        worldOutliner?.Close();
        nativeWorldSession = null;
        if (beforeLevelConsole != null) ShowWorldTab(map: true);
        UpdateWorldLoading();
        UpdateWorldSelectionStrip();
        session.Stop.Cancel();
        UpdatePlaytestControls();
        if (session.DiscardOnClose && project != null && !savingNativeWorld) ScheduleWorldRecovery();
    }

    private async void CloseAfterWorldEditor(object? sender, CancelEventArgs args)
    {
        if (rayCheck != null)
        {
            args.Cancel = true;
            if (rayClosing) return;
            rayClosing = true;
            rayCheck.Cancel();
            await rayTask;
            rayClosing = false;
            await Dispatcher.InvokeAsync(Close, DispatcherPriority.Background);
            return;
        }
        if (EditorGame.IsPlaying) { args.Cancel = true; EditorGame.RequestStop(); return; }
        if (closingNativeWorld) { args.Cancel = !nativeWorldTask.IsCompleted; return; }
        if (!ConfirmNativeSourceDiscard() || !ConfirmClose()) { args.Cancel = true; return; }
        if (nativeWorldTask.IsCompleted) return;
        args.Cancel = closingNativeWorld = true;
        await nativeWorldTask;
        await Dispatcher.InvokeAsync(Close, DispatcherPriority.Background);
    }

    private void RestoreWorldInspector()
    {
        if (beforeLevelConsole != null && restoreWorkspaceLayout != null) ToggleEditorFocus();
        LeaveLevelCanvas();
        Grid.SetColumn(PreviewDock, 4);
        Grid.SetColumnSpan(PreviewDock, 1);
        if (restoreWorkspaceLayout is null && current is not ("overview" or "home"))
            InspectorDock.Visibility = InspectorSplit.Visibility = BrowserDock.Visibility = BrowserSplit.Visibility = Visibility.Visible;
    }

    private void UpdateLiveWorldColumns()
    {
        EnterLevelCanvas();
        UpdateLevelHeader();
        Grid.SetColumn(PreviewDock, CompactLevel ? 0 : 2);
        Grid.SetColumnSpan(PreviewDock, CompactLevel ? 7 : 5);
        BrowserDock.Visibility = BrowserSplit.Visibility = Visibility.Collapsed;
    }

    private void BrowseWorlds()
    {
        Show("worlds");
        if (restoreWorkspaceLayout is not null) ToggleEditorFocus();
        if (CompactLevel) ToggleLevelPanels(LevelPanelsMenu, new RoutedEventArgs());
        if (gameLevelsTree is not { } levels) return;
        levels.IsExpanded = true;
        levels.BringIntoView();
        levels.Focus();
    }

    private void WriteNativeWorldLanguage(NativeWorldSession session)
    {
        var pending = Path.Combine(session.Scratch.FullName, "language-pending.txt");
        File.WriteAllText(pending, settings.Language == "nl" ? "nl" : "en", Encoding.ASCII);
        File.Move(pending, session.Link("language.txt"), overwrite: true);
    }

    private void NativeWorldCommand(object sender, RoutedEventArgs e)
    {
        if (sender is Button { Tag: string action } && nativeWorldSession is { Ready: true } session)
        {
            if (action is "filters" or "show-all" or "hide" or "isolate" or "delete" or "edit-model")
            {
                if (action is "filters" or "show-all") QueueSceneCommand(session, 0, action);
                else if (session.Scene.Selection is { Primary: > 0 } selection && selection.Epoch == session.Scene.Snapshot?.Epoch)
                    QueueSceneCommand(session, selection.Primary, action);
                return;
            }
            if (action == "world-missions")
            {
                OpenNativeMissionsWorkspace();
                return;
            }
            if (action == "world-scripts")
            {
                OpenLevelScripts();
                return;
            }
            RunNativeWorldTool(session, action);
        }
    }

    private void RunNativeWorldTool(NativeWorldSession session, string action)
    {
        session.Commands = SendNativeWorldCommand(session, session.Commands, action);
    }

    private void SyncNativeWorldFocus()
    {
        if (nativeWorldSession is not { Ready: true } session) return;
        if (session.CanvasOnly == CompactLevel) return;
        session.CanvasOnly = CompactLevel;
        var action = CompactLevel ? "canvas-only" : "canvas-with-panels";
        session.Commands = SendNativeWorldCommand(session, session.Commands, action);
    }

    private bool TryNativeHistory(string action)
    {
        if (current != "worlds" || !LiveWorldVisible || nativeWorldSession is not { Ready: true } session) return false;
        session.Commands = SendNativeWorldCommand(session, session.Commands, action);
        return true;
    }

    private async Task SendNativeWorldCommand(NativeWorldSession session, Task previous, string action)
    {
        try
        {
            await previous;
            session.Stop.Token.ThrowIfCancellationRequested();
            var path = session.Link("action.txt");
            await WaitForNativeWorld(session, () => !File.Exists(path), TimeSpan.FromSeconds(15));
            var pending = Path.Combine(session.Scratch.FullName, "action-pending.txt");
            File.WriteAllText(pending, action, Encoding.ASCII);
            File.Move(pending, path);
        }
        catch (OperationCanceledException) { }
        catch (Exception issue) { Log(issue.Message, true); }
    }

    private async Task TrackNativeWorldTool(NativeWorldSession session, Task execution, CancellationToken token)
    {
        var toolPath = session.Link("tool.txt");
        var panelPath = session.Link("panel.txt");
        var focusRequest = session.Link("focus-request.txt");
        var saveRequest = session.Link("project-save-request.txt");
        bool levelChanged = false;
        while (!execution.IsCompleted)
        {
            token.ThrowIfCancellationRequested();
            var previousScene = session.Scene.Snapshot;
            var previousSelection = session.Scene.Selection;
            await PollLiveSceneHierarchy(session, token);
            if (session != nativeWorldSession) return;
            if (previousScene != session.Scene.Snapshot || previousSelection != session.Scene.Selection)
                UpdateWorldSelectionStrip();
            RefreshWorldOutliner(session);
            if (!savingNativeWorld) Try(() => SyncNativeAtmosphere(poll: true));
            ObserveWorldRevision(session);
            bool pending = session.RuntimeDirty;
            if (pending != levelChanged)
            {
                levelChanged = pending;
                UpdateWorldEditControls();
            }
            if (!environmentDialogOpen) PollEditorPlay(session);
            Try(() => PollSourceInventory(session));
            if (session != nativeWorldSession) return;
            if (!environmentDialogOpen && ReadNativeIndicator(saveRequest) == "save")
            {
                File.Delete(saveRequest);
                Run("save");
            }
            if (current == "worlds" && LiveWorldVisible)
            {
                Try(() => PollActorEditor(session));
                if (session != nativeWorldSession) return;
                PollNativeWorldObjectModelEdit(session);
                if (ReadNativeIndicator(focusRequest) == "toggle")
                {
                    File.Delete(focusRequest);
                    ToggleEditorFocus();
                }
                var mode = ReadNativeIndicator(toolPath) ?? session.Tool;
                var panel = ReadNativeIndicator(panelPath) ?? session.Panel;
                var projection = ReadNativeIndicator(session.Link("projection.txt"));
                if (projection is "top" or "perspective" && session.Above != (projection == "top"))
                {
                    session.Above = projection == "top";
                    ReflectProjection(session);
                }
                if (mode != session.Tool || panel != session.Panel)
                {
                    session.Tool = mode;
                    session.Panel = panel;
                    foreach (var button in WorldEditorTools.Children.OfType<Button>())
                        SetToolbarActive(button, (string)button.Tag == mode || (string)button.Tag == panel);
                }
            }
            await Task.WhenAny(execution, Task.Delay(100, token));
        }
        await execution;
    }

    private static string? ReadNativeIndicator(string path)
    {
        try { return File.Exists(path) ? File.ReadAllText(path).Trim() : null; }
        catch (IOException) { return null; }
    }

    private void OpenCharacterInWorld(SafeHouseCharacterIndex.Actor actor)
    {
        if (activeInstallation is not { } game || !SafeHouseWorldEditorModule.IsInstalled
            || game.Worlds.FirstOrDefault(world => world.Record == actor.WorldRecord && world.Code == actor.World) is not { } target) return;
        Show("worlds");
        if (activeWorld != target) OpenWorldSelection(target);
        else ShowNativeWorldTab();
        if (nativeWorldSession is { } session && session.Game == game && session.World == target)
            session.Commands = FocusNativeCharacter(session, session.Commands, actor.Oid);
    }

    private async Task FocusNativeCharacter(NativeWorldSession session, Task previous, int oid)
    {
        try
        {
            await WaitForNativeWorld(session, () => session.Ready, TimeSpan.FromSeconds(110));
            await SendNativeWorldCommand(session, previous, FormattableString.Invariant($"focus:{oid}"));
        }
        catch (OperationCanceledException) { }
        catch (Exception issue) { Log(issue.Message, true); }
    }

    private static async Task WaitForNativeWorld(NativeWorldSession session, Func<bool> test, TimeSpan timeout)
    {
        var timer = Stopwatch.StartNew();
        while (!test())
        {
            session.Stop.Token.ThrowIfCancellationRequested();
            if (session.Execution is { IsCompleted: true } execution)
            {
                await execution;
                throw new InvalidOperationException("The world editor closed before it replied.");
            }
            if (timer.Elapsed >= timeout) throw new TimeoutException("The world editor did not reply in time.");
            await Task.Delay(35, session.Stop.Token);
        }
    }
}
