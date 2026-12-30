using System.Windows;
using System.Windows.Automation;
using System.Windows.Controls;

namespace SlySdk.Native;

public partial class OutputDock
{
    internal event Action? WorldRequested;
    internal event Action<float>? CameraRequested;
    internal event Action? CameraResetRequested;
    private int cameraSeconds;
    private sealed record SpatialRow(string Text, bool Controlled);
    private DevInspection? worldSample;
    private string? worldName;
    private bool worldRunning, worldBusy, worldFailed;
    private SpatialRow[] worldRows = [];

    private string Label(string nl, string en) => english ? en : nl;
    private void LocalizeWorld()
    {
        WorldTab.Content = Label("Testwereld", "Test World");
        WorldQueryHint.Text = Label("Zoek OID, CID…", "Find OID, CID…");
        WorldQuery.ToolTip = Label("Filter op object-ID, klasse of positie", "Filter by object ID, class or position");
        AutomationProperties.SetName(WorldQuery, (string)WorldQuery.ToolTip);
        WorldRefresh.Content = Label("Vernieuwen", "Refresh");
        CameraLabel.Text = Label("Beeldhoek", "Vertical FOV");
        WorldObjects.ToolTip = Label("Object-ID · klasse · oorsprong in cm (X, Y, Z)", "Object ID · class · origin in cm (X, Y, Z)");
        if (worldSample != null) DrawWorld();
    }

    internal void ResetInspection()
    {
        if (filter is "world" or "events" or "profile") ShowBuildLog();
        worldSample = null;
        monitorPoll.Stop();
        MonitorSession = new(true);
        ResetEvents();
        ResetProfile();
        CameraPanel.Visibility = Visibility.Collapsed;
        CameraFov.Value = 65;
        cameraSeconds = 0;
        worldRows = [];
        WorldObjects.ItemsSource = null;
        WorldHeading.Text = WorldTitle.Text = WorldDetails.Text = "";
        WorldQuery.Clear();
        WorldTab.Visibility = Visibility.Collapsed;
    }

    internal void SetWorldState(bool running, bool busy, bool failed = false)
    {
        worldRunning = running;
        worldBusy = busy;
        worldFailed = failed;
        cameraSeconds = 0;
        WorldRefresh.IsEnabled = running && !busy;
        FollowMonitor();
        if (worldSample != null) UpdateWorldHeading();
    }

    internal void ShowInspection(DevInspection sample, string? code)
    {
        worldSample = sample;
        worldName = code;
        worldFailed = false;
        WorldTab.Visibility = Visibility.Visible;
        EventTab.Visibility = ProfileTab.Visibility = Visibility.Visible;
        WorldTab.IsChecked = true;
        DrawWorld();
    }

    internal void SetCameraCountdown(int seconds)
    {
        cameraSeconds = seconds;
        UpdateWorldHeading();
    }

    private void ToggleCamera(object sender, RoutedEventArgs args)
    {
        if (!CameraAction.IsEnabled) return;
        if (cameraSeconds > 0) CameraResetRequested?.Invoke();
        else CameraRequested?.Invoke((float)CameraFov.Value);
    }

    private void UpdateWorldHeading()
    {
        if (worldSample is not { } sample) return;
        CameraPanel.Visibility = sample is { Protocol:3, Write:true } && worldRunning ? Visibility.Visible : Visibility.Collapsed;
        bool ready = sample.World is { Paused:false, Camera:not null } && !worldBusy && !worldFailed;
        CameraFov.IsEnabled = ready;
        CameraAction.IsEnabled = ready || cameraSeconds > 0;
        CameraAction.Content = cameraSeconds > 0 ? Label("Herstel", "Reset") + $" ({cameraSeconds} s)"
            : $"Preview {DevClient.PreviewSeconds} s";
        CameraAction.ToolTip = cameraSeconds > 0 ? Label("Herstel de camera nu", "Reset the camera now")
            : ready ? Label("Test tijdelijk een verticale beeldhoek van 20° tot 110°.", "Try a vertical field of view from 20° to 110°.")
            : Label("Hervat het spel en vernieuw de teststatus.", "Resume gameplay and refresh Test World status.");
        ToolTipService.SetShowOnDisabled(CameraAction, true);
        string status = !worldRunning ? Label("Gestopt · laatste opname", "Stopped · last snapshot")
            : cameraSeconds > 0 ? Label($"Preview {CameraFov.Value:0}° · opname", $"Preview {CameraFov.Value:0}° · snapshot")
            : worldBusy ? Label("Bezig…", "Working…")
            : worldFailed ? Label("Geen verbinding · vorige opname", "Unavailable · previous snapshot")
            : sample is { Protocol:4, Write:true } ? Label("Live test", "Live test")
            : sample is { Protocol:3, Write:true } ? Label("Camerapreview", "Camera preview")
            : Label("Alleen lezen", "Read only");
        WorldHeading.Text = $"{status}   ·   PID {sample.Pid}   ·   Frame {sample.Frame}";
        if (sample.World is not { } world) return;
        string count = $"{WorldObjects.Items.Count}/{world.Entities.Length}" + (world.Truncated ? "+" : "");
        WorldHeading.Text += $"   ·   {count} " + Label("objecten", "objects");
        if (world.Paused) WorldHeading.Text += "   ·   Menu open";
    }

    private void DrawWorld()
    {
        if (worldSample is not { } sample) return;
        static string XYZ(float[]? v) => v == null ? "—" : $"{v[0]:0.0}   {v[1]:0.0}   {v[2]:0.0}";
        var rows = new List<SpatialRow>();
        WorldTitle.Text = sample.InWorld ? Label("Wereld", "World") + $" #{sample.WorldSerial}" : Label("Laden…", "Loading…");
        WorldDetails.Text = "";
        if (sample.World is { } world)
        {
            WorldTitle.Text = $"{worldName ?? Label("Wereld", "World")}  ·  record {world.Record}  ·  " +
                Label("instantie", "instance") + $" {sample.WorldSerial}  ·  X / Y / Z";
            var camera = world.Camera;
            WorldDetails.Text = string.Join("\n",
                Label("Speler", "Player") + $"     {XYZ(world.PlayerPosition)} cm",
                Label("Snelheid", "Velocity") + $"   {XYZ(world.PlayerVelocity)} cm/s",
                camera == null ? "Camera     —" : $"Camera     {XYZ(camera.Position)} cm   ·   {camera.Mode}   ·   FOV {camera.FovY:0.0}°");
            foreach (var e in world.Entities)
            {
                string tag = e.Controlled ? Label(" · Speler", " · Player") : "";
                rows.Add(new($"OID {e.Oid,-6}  CID {e.Cid,-5}  {XYZ(e.Position)} cm{tag}", e.Controlled));
            }
        }
        else if (sample.Protocol == 1) WorldDetails.Text = Label("Protocol 1 toont enkel de status.", "Protocol 1 provides status only.");
        worldRows = rows.ToArray();
        FilterEntities();
    }

    private void FilterEntities()
    {
        var search = WorldQuery.Text.Trim();
        WorldObjects.ItemsSource = search.Length == 0 ? worldRows :
            worldRows.Where(row => row.Text.Contains(search, StringComparison.OrdinalIgnoreCase)).ToArray();
        UpdateWorldHeading();
    }

    private void SearchEntities(object sender, TextChangedEventArgs args)
    {
        if (WorldObjects != null && worldSample != null) FilterEntities();
    }
    private void RefreshWorld(object sender, RoutedEventArgs args)
    {
        if (WorldRefresh.IsEnabled) WorldRequested?.Invoke();
    }
}
