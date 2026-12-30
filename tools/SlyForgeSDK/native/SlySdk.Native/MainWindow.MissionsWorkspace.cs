using System.Globalization;
using System.IO;
using System.Text.Json;
using System.Windows;
using System.Windows.Automation;
using System.Windows.Controls;
using System.Windows.Input;

namespace SlySdk.Native;

public partial class MainWindow
{
    private static readonly JsonSerializerOptions MissionJson = new(JsonSerializerDefaults.Web);
    private readonly SemaphoreSlim missionBridge = new(1, 1);
    private Window? missionWorkspace;
    private NativeWorldSession? missionWorkspaceSession;

    private sealed record MissionEntry(int Oid, string Name, int First, int Last, MissionTask[] Tasks);
    private sealed record MissionTask(int Oid, string Name, int Marker, int Player, bool CanEditLinks, int[] Before, int[] After);
    private sealed record MissionReply(int Version, string Id, int Record, MissionEntry[]? Missions, int Created, bool Framed, string? Error);
    private sealed record MissionRow<T>(string Label, T Entry);
    private sealed record MissionRequest(int Version, string Id, string Action, int Oid, int[]? Before, int[]? After,
        int[]? ExpectedBefore, int[]? ExpectedAfter);

    private async void OpenNativeMissionsWorkspace()
    {
        if (activeInstallation is null || activeWorld is null) return;
        if (current != "worlds") Show("worlds");
        ShowNativeWorldTab();
        if (nativeWorldSession is not { } session) return;

        if (missionWorkspace is { } existing && missionWorkspaceSession == session)
        {
            if (!existing.IsVisible) existing.Show();
            existing.Activate();
            return;
        }
        missionWorkspace?.Close();

        var content = new Grid { Margin = new Thickness(12) };
        content.RowDefinitions.Add(new RowDefinition { Height = GridLength.Auto });
        content.RowDefinitions.Add(new RowDefinition { Height = new GridLength(1, GridUnitType.Star) });
        content.RowDefinitions.Add(new RowDefinition { Height = GridLength.Auto });
        var header = new StackPanel { Orientation = Orientation.Horizontal, Margin = new Thickness(0, 0, 0, 8) };
        var world = new TextBlock { Text = $"{session.World.Code} · {GameLabel(session.Game)}",
            FontWeight = FontWeights.SemiBold, VerticalAlignment = VerticalAlignment.Center };
        header.Children.Add(world);
        var refresh = new Button { Content = T("Vernieuw", "Refresh"), Margin = new Thickness(10, 0, 0, 0) };
        header.Children.Add(refresh);
        content.Children.Add(header);

        var split = new Grid();
        split.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(0.9, GridUnitType.Star), MinWidth = 142 });
        split.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(1.0, GridUnitType.Star), MinWidth = 150 });
        split.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(1.32, GridUnitType.Star), MinWidth = 210 });
        Grid.SetRow(split, 1);
        content.Children.Add(split);
        var rowTemplate = (DataTemplate)FindResource("ModTemplateLabel");
        var missions = new ListBox { ItemTemplate = rowTemplate };
        var tasks = new ListBox { ItemTemplate = rowTemplate };
        AutomationProperties.SetName(missions, T("Missies", "Missions"));
        AutomationProperties.SetName(tasks, T("Taken", "Tasks"));
        var duplicate = new Button { Content = T("Kopieer missie", "Duplicate mission"), Margin = new Thickness(0, 6, 0, 0) };
        var missionColumn = new DockPanel { LastChildFill = true };
        DockPanel.SetDock(duplicate, Dock.Bottom);
        missionColumn.Children.Add(duplicate);
        missionColumn.Children.Add(missions);
        AddColumn(T("Missies", "Missions"), missionColumn, 0);
        AddColumn(T("Taken", "Tasks"), tasks, 1);

        var detail = new StackPanel();
        var summary = new TextBlock { TextWrapping = TextWrapping.Wrap, Margin = new Thickness(0, 0, 0, 8) };
        detail.Children.Add(summary);
        var before = AddField(T("Vereiste taken (OID)", "Prerequisite tasks (OID)"));
        var after = AddField(T("Volgende taken (OID)", "Next tasks (OID)"));
        var apply = new Button { Content = T("Pas koppelingen toe", "Apply links"), Margin = new Thickness(0, 8, 0, 5) };
        detail.Children.Add(apply);
        var focus = new Button { Content = T("Open in 3D-editor", "Open in 3D editor") };
        detail.Children.Add(focus);
        var convert = new Button { Content = T("Splice naar C++…", "Splice to C++…"), Margin = new Thickness(0,5,0,0),
            ToolTip = T("Kies een script uit dit level en hergebruik een onderdeel in je missie.",
                "Choose a script from this level and reuse part of it in your mission.") };
        AutomationProperties.SetAutomationId(convert, "MissionSpliceToCpp");
        detail.Children.Add(convert);
        AddColumn(T("Taakgegevens", "Task details"), new ScrollViewer
        {
            Content = detail, VerticalScrollBarVisibility = ScrollBarVisibility.Auto
        }, 2);

        var status = new TextBlock { TextWrapping = TextWrapping.Wrap, MinHeight = 19, Margin = new Thickness(0, 6, 0, 0) };
        Grid.SetRow(status, 2);
        content.Children.Add(status);

        var workspace = new Window
        {
            Title = T("Missie-editor", "Mission editor"), Owner = this, Icon = Icon, ShowInTaskbar = false,
            WindowStartupLocation = WindowStartupLocation.CenterOwner,
            Width = 830, Height = 510, MinWidth = 550, MinHeight = 290,
            Background = Background, Foreground = Foreground, FontFamily = FontFamily, FontSize = FontSize, Content = content
        };
        missionWorkspace = workspace;
        missionWorkspaceSession = session;
        workspace.PreviewKeyDown += (_, e) =>
        {
            if (ShortcutAction(e) != "save") return;
            e.Handled = true;
            if (!e.IsRepeat) Run("save");
        };
        var busy = false;
        workspace.Closed += (_, _) =>
        {
            if (missionWorkspace != workspace) return;
            missionWorkspace = null;
            missionWorkspaceSession = null;
        };
        missions.SelectionChanged += (_, _) => SelectMission();
        tasks.SelectionChanged += (_, _) => SelectTask();
        refresh.Click += async (_, _) => await LoadMissions();
        convert.Click += async (_, _) =>
        {
            if (missions.SelectedItem is not MissionRow<MissionEntry> row) return;
            var task = (tasks.SelectedItem as MissionRow<MissionTask>)?.Entry.Oid;
            await Perform(async () =>
            {
                var index = await Task.Run(() => SafeHouseWorldBridge.ReadWorld(session.Game.DataDirectory, session.World.Record));
                if (session != nativeWorldSession || missionWorkspace != workspace || !workspace.IsVisible) return;
                status.Text = "";
                var group = ChooseMissionSpliceGroup(workspace, index, row.Entry.Oid, task);
                if (group == null || session != nativeWorldSession || activeInstallation != session.Game) return;
                OpenOriginalSplice(session.Game, session.World, index, group);
                if (!IsSpliceDocument || current != "scripts") return;
                workspace.Hide();
                Activate();
                ConvertSplicePart(row.Entry.Oid, task);
            });
        };
        focus.Click += async (_, _) =>
        {
            if (tasks.SelectedItem is MissionRow<MissionTask> row)
                await Perform(async () =>
                {
                    var reply = await Request("focus", row.Entry.Oid);
                    if (!reply.Framed) Log(T("Taak geselecteerd in de inspector. De 3D-marker is hier niet beschikbaar.",
                        "Task selected in the inspector. Its 3D marker is unavailable here."));
                    workspace.Hide();
                    Activate();
                });
        };
        duplicate.Click += async (_, _) =>
        {
            if (missions.SelectedItem is MissionRow<MissionEntry> row)
                await Perform(async () =>
                {
                    var reply = await Request("duplicate", row.Entry.Oid);
                    await Populate(reply.Created);
                    status.Text = ShortcutTip($"Missie {reply.Created} toegevoegd. Gebruik Ctrl+S om het project op te slaan.",
                        $"Mission {reply.Created} added. Use Ctrl+S to save the project.");
                });
        };
        apply.Click += async (_, _) =>
        {
            if (tasks.SelectedItem is not MissionRow<MissionTask> row) return;
            if (!TryReadMissionIds(before.Text, out var prerequisites) || !TryReadMissionIds(after.Text, out var successors))
            {
                status.Text = T("Vul taak-OID’s in, gescheiden door komma’s.", "Enter task OIDs separated by commas.");
                return;
            }
            await Perform(async () =>
            {
                var job = (missions.SelectedItem as MissionRow<MissionEntry>)?.Entry.Oid;
                await Request("links", row.Entry.Oid, prerequisites, successors, row.Entry);
                await Populate(job, row.Entry.Oid);
                status.Text = ShortcutTip("Taakkoppelingen bijgewerkt. Gebruik Ctrl+S om het project op te slaan.",
                    "Task links updated. Use Ctrl+S to save the project.");
            });
        };
        SelectTask();
        workspace.Show();
        await LoadMissions();

        TextBox AddField(string label)
        {
            detail.Children.Add(new TextBlock { Text = label, TextWrapping = TextWrapping.Wrap });
            var box = new TextBox { Margin = new Thickness(0, 3, 0, 6), MaxLength = 4096 };
            AutomationProperties.SetName(box, label);
            detail.Children.Add(box);
            return box;
        }

        void AddColumn(string label, FrameworkElement element, int index)
        {
            var pane = new DockPanel { Margin = new Thickness(index == 0 ? 0 : 7, 0, 0, 0) };
            var title = new TextBlock { Text = label, FontWeight = FontWeights.SemiBold, Margin = new Thickness(0, 0, 0, 4) };
            DockPanel.SetDock(title, Dock.Top);
            pane.Children.Add(title);
            pane.Children.Add(element);
            Grid.SetColumn(pane, index);
            split.Children.Add(pane);
        }

        void SelectMission()
        {
            var job = (missions.SelectedItem as MissionRow<MissionEntry>)?.Entry;
            duplicate.IsEnabled = !busy && job is not null;
            tasks.ItemsSource = job?.Tasks.Select(task =>
                new MissionRow<MissionTask>(MissionRowName(task.Name, T("Taak", "Task"), task.Oid), task)).ToArray();
            if (job is not null)
                tasks.SelectedItem = tasks.Items.OfType<MissionRow<MissionTask>>().FirstOrDefault(row => row.Entry.Oid == job.First)
                    ?? tasks.Items.OfType<MissionRow<MissionTask>>().FirstOrDefault();
            SelectTask();
        }

        void SelectTask()
        {
            var task = (tasks.SelectedItem as MissionRow<MissionTask>)?.Entry;
            if (task is null) summary.Text = T("Kies een taak om de koppelingen te bekijken.", "Select a task to inspect its links.");
            else
            {
                var player = task.Player switch { 7 => "Sly", 8 => "Bentley", 9 => "Murray", _ => "" };
                var marker = task.Marker > 0 ? T($"Marker {task.Marker}", $"Marker {task.Marker}")
                    : T("Zonder marker", "No marker");
                summary.Text = string.Join(" · ", new[] { MissionRowName(task.Name, T("Taak", "Task"), task.Oid), player, marker }
                    .Where(part => part.Length > 0));
            }
            before.Text = task is null ? "" : string.Join(", ", task.Before);
            after.Text = task is null ? "" : string.Join(", ", task.After);
            UpdateActionState();
        }

        void UpdateActionState()
        {
            var task = (tasks.SelectedItem as MissionRow<MissionTask>)?.Entry;
            refresh.IsEnabled = missions.IsEnabled = tasks.IsEnabled = !busy;
            before.IsEnabled = after.IsEnabled = apply.IsEnabled = !busy && task?.CanEditLinks == true;
            focus.IsEnabled = !busy && task is not null;
            duplicate.IsEnabled = convert.IsEnabled = !busy && missions.SelectedItem is not null;
        }

        Task LoadMissions() => Perform(() => Populate(
            (missions.SelectedItem as MissionRow<MissionEntry>)?.Entry.Oid,
            (tasks.SelectedItem as MissionRow<MissionTask>)?.Entry.Oid));

        async Task Populate(int? selectedMission, int? selectedTask = null)
        {
            var reply = await Request("list");
            var list = reply.Missions ?? [];
            missions.ItemsSource = list.Select(mission =>
                new MissionRow<MissionEntry>(MissionRowName(mission.Name, T("Missie", "Mission"), mission.Oid), mission)).ToArray();
            missions.SelectedItem = missions.Items.OfType<MissionRow<MissionEntry>>().FirstOrDefault(row => row.Entry.Oid == selectedMission)
                ?? missions.Items.OfType<MissionRow<MissionEntry>>().FirstOrDefault();
            if (selectedTask is { } oid && tasks.Items.OfType<MissionRow<MissionTask>>().FirstOrDefault(row => row.Entry.Oid == oid) is { } found)
                tasks.SelectedItem = found;
            status.Text = list.Length == 0 ? T("Dit level heeft geen missies.", "This level has no missions.") : "";
        }

        async Task Perform(Func<Task> action)
        {
            if (busy) return;
            busy = true;
            UpdateActionState();
            status.Text = T("Even laden…", "Loading…");
            try { await action(); }
            catch (OperationCanceledException) { if (missionWorkspace == workspace) workspace.Close(); }
            catch (Exception issue) { status.Text = issue.Message; }
            finally
            {
                busy = false;
                UpdateActionState();
            }
        }

        Task<MissionReply> Request(string action, int oid = 0, int[]? prior = null, int[]? next = null, MissionTask? expected = null) =>
            RequestNativeMissions(session, action, oid, prior, next, expected);
    }

    private async Task<MissionReply> RequestNativeMissions(NativeWorldSession session, string action, int oid,
        int[]? before, int[]? after, MissionTask? expected)
    {
        var token = session.Stop.Token;
        await missionBridge.WaitAsync(token);
        try
        {
            if (session != nativeWorldSession) throw new OperationCanceledException(token);
            await WaitForNativeWorld(session, () => session.Ready, TimeSpan.FromSeconds(110));
            var id = Guid.NewGuid().ToString("N");
            var requestPath = session.Link("missions-request.json");
            var responsePath = session.Link("missions-response.json");
            var pendingPath = session.Link($"missions-{id}.tmp");
            var request = new MissionRequest(1, id, action, oid, before, after, expected?.Before, expected?.After);
            await WaitForNativeWorld(session, () => !File.Exists(requestPath), TimeSpan.FromSeconds(5));
            await File.WriteAllBytesAsync(pendingPath, JsonSerializer.SerializeToUtf8Bytes(request, MissionJson), token);
            File.Move(pendingPath, requestPath);
            MissionReply? reply = null;
            await WaitForNativeWorld(session, () =>
            {
                if (!File.Exists(responsePath)) return false;
                try
                {
                    reply = JsonSerializer.Deserialize<MissionReply>(File.ReadAllText(responsePath), MissionJson);
                    return reply?.Id == id;
                }
                catch (IOException) { return false; }
            }, TimeSpan.FromSeconds(12));

            if (reply is not { Version: 1 } || reply.Record != session.World.Record)
                throw new InvalidDataException(T("De missiedata komt niet overeen met het actieve level.",
                    "The mission data does not match the active level."));
            if (reply.Error is { Length: > 0 } error) throw new InvalidOperationException(error);
            return reply;
        }
        catch (TimeoutException)
        {
            throw new InvalidOperationException(T("De 3D-editor heeft niet op de missieaanvraag gereageerd.",
                "The 3D editor did not respond to the mission request."));
        }
        finally { missionBridge.Release(); }
    }

    private static bool TryReadMissionIds(string text, out int[] values)
    {
        var parts = text.Split(',', StringSplitOptions.TrimEntries | StringSplitOptions.RemoveEmptyEntries);
        values = new int[parts.Length];
        for (var index = 0; index < parts.Length; ++index)
            if (!int.TryParse(parts[index], NumberStyles.None, CultureInfo.InvariantCulture, out values[index]) || values[index] <= 0)
                return false;
        return parts.Length <= 255;
    }

    // Older versions of the native bridge resolve an absent name as text entry zero.
    private static string MissionRowName(string name, string fallback, int oid) =>
        string.IsNullOrWhiteSpace(name) || name.StartsWith("Sly 3 © 2005 Sony Computer Entertainment", StringComparison.Ordinal)
            ? $"{fallback} {oid}" : $"{name} · {oid}";
}
