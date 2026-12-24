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
    private bool worldCatalogOpen;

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
        internal bool Ready => File.Exists(Link("ready.txt"));
        internal bool Dirty => File.Exists(Link("dirty.txt"));
        internal string Link(string name) => Path.Combine(LinkDirectory, name);
        internal bool HasSavedParts => Directory.Exists(Path.Combine(ProjectDirectory, "files"))
            && Directory.EnumerateFiles(Path.Combine(ProjectDirectory, "files"), "*", SearchOption.AllDirectories).Any();
        internal Task? Execution { get; set; }
        internal Task Commands { get; set; } = Task.CompletedTask;
        internal string? Tool { get; set; }
    }

    private bool LiveWorldVisible => WorldLivePane.Visibility == Visibility.Visible;

    private void UpdateNativeWorldControls()
    {
        WorldLiveTab.Content = T("3D-editor", "3D editor");
        WorldLiveTab.ToolTip = T("Bewerk het echte level in de ingebouwde wereldeditor.",
            "Edit the actual level in the built-in world editor.");
        WorldLiveTab.IsEnabled = activeWorld is { Code: not ("dvd_menu" or "sampler_menu") }
            && activeInstallation is not null && SafeHouseWorldEditorModule.IsInstalled;
        WorldLiveSave.Content = savingNativeWorld ? T("Wijzigingen opslaan…", "Saving edits…") : T("Sla op in project", "Save to project");
        WorldLiveSave.ToolTip = T("Neem de echte wijzigingen op in dit .slyn-project.",
            "Store the actual world edits in this .slyn project.");
        WorldLiveSave.IsEnabled = !savingNativeWorld && nativeWorldSession is { Ready: true };
        WorldEditorTools.IsEnabled = nativeWorldSession is { Ready: true };
        WorldLiveStatus.Visibility = WorldEditorTools.IsEnabled ? Visibility.Collapsed : Visibility.Visible;
        WorldBrowseCaption.Text = T("Levels", "Levels");
        WorldBrowseButton.ToolTip = T("Kies een ander level uit de gekoppelde speldata.", "Choose another level from the connected game data.");
        WorldToolsCaption.Text = T("Wereldtools", "World tools");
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
                "paste" => T("Plak gekopieerde wereldobjecten · Ctrl+V", "Paste copied world objects · Ctrl+V"),
                "world-tools" => T("Open missies, scripts en wereldinstellingen.", "Open missions, scripts, and world settings."),
                _ => T("Bediening van de wereldeditor · F1", "World editor controls · F1")
            };
            button.ToolTip = label;
            AutomationProperties.SetName(button, label);
        }
    }

    private void ShowNativeWorldTab()
    {
        if (!WorldLiveTab.IsEnabled || activeInstallation is not { } game || activeWorld is not { } world) return;
        if (nativeWorldSession is { } existing && existing.World == world && existing.Game == game)
        {
            SetNativeWorldLayout();
            return;
        }
        StartNativeWorld(game, world);
    }

    private void SetNativeWorldLayout()
    {
        showingWorldMap = true;
        WorldMapPane.Visibility = WorldContents.Visibility = Visibility.Collapsed;
        WorldLivePane.Visibility = Visibility.Visible;
        UpdateLiveWorldColumns();
        InspectorDock.Visibility = InspectorSplit.Visibility = Visibility.Collapsed;
        WorldLiveTab.Style = (Style)FindResource("Primary");
        WorldMapTab.Style = WorldObjectsTab.Style = (Style)FindResource(typeof(Button));
        UpdateNativeWorldControls();
        SelectWorkspaceInTree(current);
    }

    private void StartNativeWorld(SafeHouseInstallations.Installation game, SafeHouseInstallations.World world, string? automatedCheck = null)
    {
        if (nativeWorldSession is not null) return;
        var session = new NativeWorldSession(game, world, Directory.CreateTempSubdirectory("sly-sdk-playtest-"));
        nativeWorldSession = session;
        worldCatalogOpen = false;
        SetNativeWorldLayout();
        WorldLiveStatus.Text = T($"Wereld openen · {world.Code}…", $"Opening world · {world.Code}…");
        nativeWorldTask = RunNativeWorld(session, nativeWorldTask, automatedCheck);
    }

    private async Task RunNativeWorld(NativeWorldSession session, Task previous, string? automatedCheck)
    {
        var token = session.Stop.Token;
        try
        {
            await previous;
            token.ThrowIfCancellationRequested();
            var parent = WorldEditorSurface.Handle;
            if (parent == 0)
            {
                await Dispatcher.Yield(DispatcherPriority.Loaded);
                parent = WorldEditorSurface.Handle;
            }
            if (parent == 0) throw new InvalidOperationException(T("Het 3D-editorpaneel kon niet openen.", "The 3D editor pane could not open."));
            if (project is { } archive && SafeHouseNativeWorldProject.Count(archive, session.Game, session.World) != 0)
                await Task.Run(() => SafeHouseNativeWorldProject.Restore(archive, session.Game, session.World, session.ProjectDirectory), token);
            token.ThrowIfCancellationRequested();
            WriteNativeWorldLanguage(session);
            var profile = session.Scratch.CreateSubdirectory("Profile");
            var execution = SafeHouseWorldEditorModule.Run(session.World.Record, session.Game.DataDirectory,
                profile.FullName, session.ProjectDirectory, parent, session.LinkDirectory, automatedCheck, token);
            session.Execution = execution;
            try
            {
                await WaitForNativeWorld(session, () => session.Ready, TimeSpan.FromSeconds(110));
                if (session != nativeWorldSession) return;
                session.Opening.Stop();
                Log(T($"3D-editor gereed · {session.World.Code} · {session.Opening.ElapsedMilliseconds} ms",
                    $"3D editor ready · {session.World.Code} · {session.Opening.ElapsedMilliseconds} ms"));
                WorldLiveStatus.Text = T($"{session.World.Code} · klik om te selecteren · rechtermuisknop + WASD · W/E/R voor de gizmo",
                    $"{session.World.Code} · click to select · right mouse + WASD · W/E/R for the gizmo");
                UpdateNativeWorldControls();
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
                if (!token.IsCancellationRequested)
                    Try(() => CaptureNativeWorld(session));
                nativeWorldSession = null;
                UpdateNativeWorldControls();
            }
            await Task.Run(() => SafeHousePlaytest.RemoveSession(session.Scratch));
            session.Stop.Dispose();
        }
    }

    private async void SaveActiveNativeWorld() => await SaveNativeWorldEdits();

    private async void CompleteNativeWorldAction(string action)
    {
        if (await SaveNativeWorldEdits()) Run(action);
    }

    private async Task<bool> SaveNativeWorldEdits()
    {
        if (savingNativeWorld || nativeWorldSession is not { Ready: true } session) return false;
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
            return true;
        }
        catch (OperationCanceledException) { }
        catch (Exception issue) { LogBuild(issue.Message, OutputLevel.Error); }
        finally { savingNativeWorld = false; UpdateNativeWorldControls(); }
        return false;
    }

    private void CaptureNativeWorld(NativeWorldSession session)
    {
        if (!session.HasSavedParts && SafeHouseNativeWorldProject.Count(project, session.Game, session.World) == 0) return;
        EnsureAssetProject();
        if (!SafeHouseNativeWorldProject.Capture(project!, session.Game, session.World, session.ProjectDirectory)) return;
        modified = true;
        UpdatePlaytestControls();
        RefreshProjectOverview();
        Log(T($"Wereldwijzigingen opgeslagen in project · {session.World.Code}", $"World changes stored in project · {session.World.Code}"));
    }

    private bool CanCloseNativeWorld()
    {
        if (savingNativeWorld) return false;
        if (nativeWorldSession is not { } session) return true;
        if (session.Dirty && MessageBox.Show(this,
                T("Wil je de niet-opgeslagen wijzigingen in de 3D-editor verlaten?", "Leave the unsaved world edits in the 3D editor?"),
                "SlyForge", MessageBoxButton.YesNo, MessageBoxImage.Question, MessageBoxResult.No) != MessageBoxResult.Yes) return false;
        try { CaptureNativeWorld(session); }
        catch (Exception issue) { LogBuild(issue.Message, OutputLevel.Error); return false; }
        return true;
    }

    private void StopNativeWorld()
    {
        if (nativeWorldSession is not { } session) return;
        nativeWorldSession = null;
        session.Stop.Cancel();
    }

    private async void CloseAfterWorldEditor(object? sender, CancelEventArgs args)
    {
        if (closingNativeWorld) { args.Cancel = !nativeWorldTask.IsCompleted; return; }
        if (!ConfirmClose()) { args.Cancel = true; return; }
        if (nativeWorldTask.IsCompleted) return;
        args.Cancel = closingNativeWorld = true;
        await nativeWorldTask;
        await Dispatcher.InvokeAsync(Close, DispatcherPriority.Background);
    }

    private void RestoreWorldInspector()
    {
        Grid.SetColumn(PreviewDock, 4);
        Grid.SetColumnSpan(PreviewDock, 1);
        if (restoreWorkspaceLayout is null && current is not ("overview" or "home"))
            InspectorDock.Visibility = InspectorSplit.Visibility = BrowserDock.Visibility = BrowserSplit.Visibility = Visibility.Visible;
    }

    private void UpdateLiveWorldColumns()
    {
        var showCatalog = worldCatalogOpen && restoreWorkspaceLayout is null;
        Grid.SetColumn(PreviewDock, showCatalog ? 4 : 2);
        Grid.SetColumnSpan(PreviewDock, showCatalog ? 3 : 5);
        BrowserDock.Visibility = BrowserSplit.Visibility = showCatalog ? Visibility.Visible : Visibility.Collapsed;
    }

    private void BrowseWorlds()
    {
        Show("worlds");
        if (restoreWorkspaceLayout is not null) ToggleEditorFocus();
        worldCatalogOpen = true;
        if (LiveWorldVisible) UpdateLiveWorldColumns();
        BrowserQuery.Focus();
        BrowserQuery.SelectAll();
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
        var indicator = session.Link("tool.txt");
        while (!execution.IsCompleted)
        {
            token.ThrowIfCancellationRequested();
            if (current == "worlds" && LiveWorldVisible && File.Exists(indicator))
            {
                var mode = File.ReadAllText(indicator).Trim();
                if (mode != session.Tool)
                {
                    session.Tool = mode;
                    foreach (var tool in WorldEditorTools.Children.OfType<Button>())
                        SetToolbarActive(tool, (string)tool.Tag == mode);
                }
            }
            await Task.WhenAny(execution, Task.Delay(100, token));
        }
        await execution;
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
