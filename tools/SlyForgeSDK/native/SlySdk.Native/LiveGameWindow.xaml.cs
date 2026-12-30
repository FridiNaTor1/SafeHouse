using System.Windows;
using System.Windows.Automation;
using System.Windows.Controls;
using System.Windows.Input;
using System.Windows.Data;
using System.Windows.Media;
using System.Windows.Threading;

namespace SlySdk.Native;

public partial class LiveGameWindow : Window
{
    private sealed record Row(DevEntity Entity, string Name, string Location);
    private readonly bool english;
    private readonly DispatcherTimer countdown = new() { Interval = TimeSpan.FromMilliseconds(200) };
    private readonly CancellationTokenSource lifetime = new();
    private CancellationTokenSource? presentation;
    private readonly bool canInspect;
    // A re-registered thumbnail is a new presentation, even for the same process.
    internal CancellationToken Presentation => presentation?.Token ?? new CancellationToken(canceled: true);
    private TaskCompletionSource<DevEntity?>? choice;
    private long deadline;
    private Row[] rows = [];
    private bool busy;
    internal bool IsPicking => choice != null;
    internal DevSelection? Selection { get; private set; }
    internal CancellationToken ClosedToken => lifetime.Token;
    internal event Action<bool>? ReadRequested;

    private string T(string nl, string en) => english ? en : nl;

    internal LiveGameWindow(bool en, int pid, DateTime start, bool inspect, string target)
    {
        english = en;
        canInspect = inspect;
        InitializeComponent();
        Title = $"SlyForge  ·  {T("Live game", "Live Game")}  ·  {target}  ·  PID {pid}";
        FocusLabel.Text = T("Naar game", "Focus game");
        PlayerLabel.Text = T("Speler", "Player");
        PickLabel.Text = T("Object kiezen", "Pick object");
        FocusButton.ToolTip = T("Breng dit testvenster naar voren.", "Bring this game window to the front.");
        Player.ToolTip = T("Lees de huidige speler opnieuw uit.", "Read the current player from a fresh frame.");
        Pick.ToolTip = T("Kies een object uit een nieuwe opname van de Testwereld.", "Select an object from a fresh Test World snapshot.");
        Filter.ToolTip = T("Zoek op nummer of klasse. Je filter blijft bij vernieuwen staan.",
            "Find by ID or class. Your filter stays in place across refreshes.");
        AutomationProperties.SetName(Filter, (string)Filter.ToolTip);
        AutomationProperties.SetName(Entities, T("Objecten in de opname", "Objects in snapshot"));
        SnapshotTitle.Text = T("Objecten in de Testwereld", "Test World objects");
        if (!inspect)
        {
            Inspector.Visibility = Splitter.Visibility = Player.Visibility = Pick.Visibility = Visibility.Collapsed;
            InspectorWidth.MinWidth = 0;
            InspectorWidth.Width = Divider.Width = new GridLength(0);
            MinWidth = 390;
            Hint.Text = T("Alleen beeld. Sluit dit venster om de voorvertoning te stoppen. De game blijft draaien.",
                "View only. Close this window to stop the preview. The game will keep running.");
        }
        else Hint.Text = T("Kies Speler of Object kiezen om een opname te inspecteren. De game blijft draaien.",
            "Use Player or Pick object to inspect one frame. The game keeps running.");
        Preview.StatusChanged += (_, _) => RenderStatus();
        Player.IsEnabled = Pick.IsEnabled = false;
        Loaded += (_, _) => { Preview.Attach(pid, start); RenderStatus(); };
        countdown.Tick += (_, _) => ShowRemaining();
        Closed += (_, _) =>
        {
            lifetime.Cancel();
            StopChoosing();
            ClearSample();
            Preview.Detach();
            lifetime.Dispose();
        };
        PreviewKeyDown += (_, e) =>
        {
            if (e.Key != Key.Escape) return;
            if (choice != null) choice.TrySetResult(null);
            else Close();
            e.Handled = true;
        };
    }

    private void RenderStatus()
    {
        DisplayStatus.Foreground = (Brush)FindResource(Preview.IsPresenting ? "Good" : "Muted");
        DisplayStatus.Text = Preview.Status switch
        {
            "live" => T("Live game", "Live Game"),
            "minimized" => T("Game geminimaliseerd", "Game minimized"),
            "waiting" => T("Wachten op gamevenster…", "Waiting for game window…"),
            "exited" => T("Test gestopt", "Test ended"),
            _ => T("Geen livebeeld", "Preview unavailable")
        };
        Placeholder.Visibility = Preview.IsPresenting ? Visibility.Collapsed : Visibility.Visible;
        Placeholder.Text = Preview.Status switch
        {
            "minimized" => T("Herstel het gamevenster om het beeld weer te zien.",
                "Restore the game window to resume the preview."),
            "unavailable" => T("Het spelbeeld is hier niet beschikbaar. Gebruik het gamevenster.",
                "Cannot show the game here. Switch to the game window."),
            _ => DisplayStatus.Text
        };
        FocusButton.IsEnabled = Preview.IsPresenting;
        if (!canInspect) return;
        if (Preview.IsPresenting && !lifetime.IsCancellationRequested)
        {
            presentation ??= new CancellationTokenSource();
            Player.IsEnabled = Pick.IsEnabled = !busy;
        }
        else
        {
            Player.IsEnabled = Pick.IsEnabled = false;
            if (presentation == null) return;
            var ended = presentation;
            presentation = null;
            ended.Cancel();
            ended.Dispose();
            ClearSample();
            Hint.Text = T("Opname gewist. Kies na herstel de speler of een object opnieuw.",
                "Snapshot cleared. Choose the player or an object again after reconnecting.");
        }
    }

    // The test-world dock owns the approved camera session and its countdown.
    // Share that state so the two buttons cannot create overlapping previews.
    internal void ConnectCamera(OutputDock dock, Action toggle)
    {
        if (!canInspect) return;
        LensLabel.Text = T("Beeldhoek", "Vertical FOV");
        Lens.SetBinding(VisibilityProperty, new Binding("Visibility") { Source = dock.CameraPanel });
        Lens.SetBinding(IsEnabledProperty, new Binding("IsEnabled") { Source = FocusButton });
        LensAngle.SetBinding(Slider.ValueProperty, new Binding("Value") { Source = dock.CameraFov, Mode = BindingMode.TwoWay });
        LensAngle.SetBinding(IsEnabledProperty, new Binding("IsEnabled") { Source = dock.CameraFov });
        LensAction.SetBinding(IsEnabledProperty, new Binding("IsEnabled") { Source = dock.CameraAction });
        LensAction.SetBinding(ToolTipProperty, new Binding("ToolTip") { Source = dock.CameraAction });
        LensAction.SetBinding(ContentControl.ContentProperty, new Binding("Content") { Source = dock.CameraAction });
        LensAction.Click += (_, _) => { if (LensAction.IsEnabled) toggle(); };
    }

    private void FocusClick(object sender, RoutedEventArgs e)
    {
        if (!Preview.FocusGame())
            Hint.Text = T("Het spelvenster kan nog niet naar voren komen.", "The game window is not ready for focus.");
    }

    private void PlayerClick(object sender, RoutedEventArgs e) => ReadRequested?.Invoke(true);
    private void PickClick(object sender, RoutedEventArgs e)
    {
        if (choice != null) choice.TrySetResult(null);
        else if (!busy) ReadRequested?.Invoke(false);
    }

    private void ClearSample()
    {
        Selection = null;
        rows = [];
        Entities.ItemsSource = null;
        Details.Text = "";
        Details.ToolTip = null;
        SnapshotTitle.Text = T("Objecten in de Testwereld", "Test World objects");
    }

    internal void BeginRead()
    {
        ClearSample();
        busy = true;
        Player.IsEnabled = Pick.IsEnabled = false;
        Hint.Text = T("Opname ophalen…", "Reading a fresh snapshot…");
    }

    internal void ShowSnapshot(DevInspection sample)
    {
        ClearSample();
        if (sample.World is not { } world) return;
        Hint.Text = T("Objecten komen uit de opname. Kies Speler of Object kiezen voor een nieuw frame.",
            "Objects are from a snapshot. Use Player or Pick object for a fresh frame.");
        SnapshotTitle.Text = T("Opname", "Snapshot") + $"  ·  {sample.Frame}  ·  " +
            $"{world.Entities.Length}{(world.Truncated ? "+" : "")} " + T("objecten", "objects");
        rows = world.Entities.Select((entity, index) => new Row(entity,
            (entity.Controlled ? T("Speler", "Player") : "#" + (index + 1)) + $"  ·  OID {entity.Oid}  ·  CID {entity.Cid}",
            XYZ(entity.Position) + " cm")).OrderByDescending(row => row.Entity.Controlled).ToArray();
        ApplyFilter();
    }

    private static string XYZ(float[] v)
    {
        static float N(float x) => Math.Abs(x) < 0.0005f ? 0 : x;
        return $"X {N(v[0]):0.###}   Y {N(v[1]):0.###}   Z {N(v[2]):0.###}";
    }

    internal async Task<DevEntity?> Choose(DevInspection sample, CancellationToken token)
    {
        token.ThrowIfCancellationRequested();
        ShowSnapshot(sample);
        if (rows.Length == 0) return null;
        var pending = choice = new(TaskCreationOptions.RunContinuationsAsynchronously);
        using var cancel = token.Register(() => pending.TrySetCanceled(token));
        Pick.IsEnabled = true;
        PickLabel.Text = T("Annuleren", "Cancel");
        deadline = Environment.TickCount64 + DevClient.SelectionSeconds * 1000;
        ShowRemaining();
        countdown.Start();
        Filter.Focus();
        try { return await pending.Task; }
        finally { StopChoosing(); }
    }

    private void ShowRemaining()
    {
        var seconds = Math.Max(0, (deadline - Environment.TickCount64 + 999) / 1000);
        Hint.Text = $"{seconds} s   ·   " + T("Klik op een object in de lijst om de transform van dit frame te lezen. Esc annuleert.",
            "Click an object in the list to read its transform for this frame. Esc cancels.");
    }

    private void StopChoosing()
    {
        choice = null;
        countdown.Stop();
        Pick.IsEnabled = !busy && presentation != null;
        PickLabel.Text = T("Object kiezen", "Pick object");
    }

    internal void Complete(DevSelection result)
    {
        var transform = ViewportBasis.ToPreviewMatrix(result.Matrix);
        ShowSnapshot(result.Inspection);
        Selection = result;
        var row = rows.Single(item => ReferenceEquals(item.Entity, result.Entity));
        if (!Entities.Items.Contains(row)) Filter.Clear();
        Entities.SelectedItem = row;
        Entities.ScrollIntoView(row);
        Hint.Text = T("Transform bevestigd voor deze opname. Kies opnieuw voor een actueel frame.",
            "Transform confirmed for this snapshot. Pick again to read a fresh frame.");
        var p = transform.Translation;
        var axis = transform;
        Details.Text = row.Name + "\n" + T("Game · Z omhoog", "Game · Z up") + "  ·  cm\n" + XYZ(row.Entity.Position)
            + "\n" + T("Scène · Y omhoog", "Scene · Y up") + "  ·  m\n" + XYZ([p.X, p.Y, p.Z]);
        Details.ToolTip = FormattableString.Invariant($"[{axis.M11:G5} {axis.M12:G5} {axis.M13:G5} {axis.M14:G5}]\n[{axis.M21:G5} {axis.M22:G5} {axis.M23:G5} {axis.M24:G5}]\n[{axis.M31:G5} {axis.M32:G5} {axis.M33:G5} {axis.M34:G5}]\n[{axis.M41:G5} {axis.M42:G5} {axis.M43:G5} {axis.M44:G5}]");
    }

    internal void Failed(string message)
    {
        ClearSample();
        Hint.Text = message;
    }

    internal void EndRead()
    {
        busy = false;
        StopChoosing();
        Player.IsEnabled = presentation != null;
    }

    private void SelectRow(object sender, SelectionChangedEventArgs e)
    {
        if (Entities.SelectedItem is not Row row) return;
        if (choice != null) { choice.TrySetResult(row.Entity); return; }
        if (ReferenceEquals(Selection?.Entity, row.Entity)) return;
        Selection = null;
        var p = ViewportBasis.ToPreviewPosition(row.Entity.Position);
        Details.Text = row.Name + "\n" + row.Location + "\n" + XYZ([p.X, p.Y, p.Z]) + " m";
        Details.ToolTip = null;
        Hint.Text = T("Positie uit een eerdere opname. Gebruik Object kiezen voor een nieuwe transform.",
            "Position from a previous snapshot. Use Pick object for a fresh transform.");
    }

    private void FilterChanged(object sender, TextChangedEventArgs e) { if (Entities != null) ApplyFilter(); }
    private void ApplyFilter()
    {
        string query = Filter.Text.Trim();
        Entities.ItemsSource = query == "" ? rows : rows.Where(row => row.Name.Contains(query, StringComparison.OrdinalIgnoreCase)).ToArray();
        Details.Text = Entities.Items.Count == 0 && rows.Length > 0 ? T("Geen resultaten", "No matches") : "";
        Details.ToolTip = null;
        Selection = null;
    }
}
