using System.Windows;
using System.Windows.Automation;
using System.Windows.Controls;
using System.Windows.Media;

namespace SlySdk.Native;

public partial class OutputDock
{
    private const int EventCapacity = 256;
    private readonly List<DevEvent> eventHistory = [];
    internal IReadOnlyList<DevEvent> EventHistory => eventHistory;
    private string? eventStream;
    private ulong eventCursor, eventsMissed, eventsEvicted;
    private bool eventUnavailable, eventChanged;
    private sealed record EventRow(string Number, string Frame, string Action, string Location, string Mod,
        Brush Color, string Hint);

    private void LocalizeEvents()
    {
        EventCaption.Text = Label("Gebeurtenissen", "Events");
        Describe(EventTab, Label("Volg werelden, mods en herlaadacties in deze test.",
            "Follow worlds, mods and reloads in this test."));
        Describe(EventFollow, Label("Lees automatisch en volg de laatste melding zolang dit tabblad open is.",
            "Refresh automatically and follow the latest event while this tab is open."));
        Describe(EventClear, Label("Wis de lokale lijst en behoud de leespositie.", "Clear the local list and keep the cursor."));
        EventQueryHint.Text = Label("Zoek mod, wereld, actie…", "Find mod, world, action…");
        Describe(EventQuery, Label("Filter op tekst, frame of gebeurtenistype, bv. reload.rejected",
            "Filter by text, frame or event type, e.g. reload.rejected"));
        DrawEvents();
    }

    private static void Describe(FrameworkElement control, string text)
    {
        control.ToolTip = text;
        AutomationProperties.SetName(control, text);
    }

    private void ResetEvents()
    {
        EventTab.Visibility = Visibility.Collapsed;
        EventFollow.IsChecked = true;
        EventQuery.Clear();
        eventUnavailable = eventChanged = false;
        eventStream = null;
        eventCursor = 0;
        ClearEventHistory();
    }

    private void ClearEventHistory()
    {
        eventHistory.Clear();
        eventsMissed = eventsEvicted = 0;
        DrawEvents();
    }

    private void ClearEvents(object sender, RoutedEventArgs args) => ClearEventHistory();
    private void SearchEvents(object sender, TextChangedEventArgs args) => DrawEvents();

    private async Task ReadEvents(int pid, CancellationToken session)
    {
        // Only a manual refresh can opt into a new stream after a mismatch.
        bool resync = eventChanged;
        for (int page = 0; page < 4; page++)
        {
            var stream = resync ? null : eventStream;
            var cursor = resync ? 0 : eventCursor;
            var data = await Task.Run(() => DevClient.EventsAsync(pid, stream, cursor, session), session);
            if (!CurrentMonitor(pid, session)) return;
            if (resync)
            {
                ClearEventHistory();
                resync = false;
            }
            eventUnavailable = eventChanged = false;
            eventStream = data.Stream;
            eventCursor = data.Next;
            eventsMissed += data.Dropped;
            if (data.Events.Length > 0)
            {
                eventHistory.AddRange(data.Events);
                if (eventHistory.Count > EventCapacity)
                {
                    eventsEvicted += (ulong)(eventHistory.Count - EventCapacity);
                    eventHistory.RemoveRange(0, eventHistory.Count - EventCapacity);
                }
                DrawEvents();
            }
            if (!data.More || worldBusy || !EventPanel.IsVisible) break;
        }
    }

    private string EventAction(string kind) => kind switch
    {
        "world.loaded" => Label("Wereld geladen", "World loaded"),
        "world.unloaded" => Label("Wereld afgesloten", "World unloaded"),
        "world.paused" => Label("Spel gepauzeerd", "Game paused"),
        "world.resumed" => Label("Spel hervat", "Game resumed"),
        "mod.started" => Label("Mod gestart", "Mod started"),
        "mod.stopped" => Label("Mod gestopt", "Mod stopped"),
        "mod.failed" => Label("Mod mislukt", "Mod failed"),
        "reload.applied" => Label("Code herladen", "Code reloaded"),
        "reload.rejected" => Label("Build geweigerd", "Build rejected"),
        "reload.restartRequired" => Label("Herstart vereist", "Restart required"),
        _ => kind
    };

    private void DrawEvents()
    {
        EventQueryHint.Visibility = EventQuery.Text.Length == 0 ? Visibility.Visible : Visibility.Collapsed;
        var query = EventQuery.Text.Trim();
        var rows = new List<EventRow>();
        foreach (var item in eventHistory)
        {
            string action = EventAction(item.Kind);
            string location = Label("Wereld", "World") + $" #{item.WorldSerial}  ·  record {item.Record}";
            string hint = $"#{item.Sequence} · Frame {item.Frame} · {item.Kind} · {location} · {item.ModId}";
            if (!hint.Contains(query, StringComparison.OrdinalIgnoreCase) && !action.Contains(query, StringComparison.OrdinalIgnoreCase)) continue;
            var color = item.Kind switch
            {
                "mod.failed" or "reload.rejected" => "Failure",
                "world.paused" or "reload.restartRequired" => "Warning",
                "mod.started" or "reload.applied" => "Good",
                _ => "AccentHover"
            };
            rows.Add(new($"#{item.Sequence}", $"Frame {item.Frame}", action, location, item.ModId,
                (Brush)FindResource(color), hint));
        }
        EventList.ItemsSource = rows;
        if (rows.Count > 0 && EventFollow.IsChecked == true && EventPanel.IsVisible)
            EventList.ScrollIntoView(rows[^1]);
        UpdateEventStatus();
    }

    private void UpdateEventStatus()
    {
        bool running = worldRunning && !MonitorSession.IsCancellationRequested;
        bool follow = EventFollow.IsChecked == true;
        EventRefresh.IsEnabled = MonitorReady && EventPanel.IsVisible;
        EventClear.IsEnabled = !monitorReading && (eventHistory.Count > 0 || eventsMissed > 0);
        EventFollow.IsEnabled = running;
        Describe(EventRefresh, eventChanged
            ? Label("Vervang de lijst door de huidige sessie.", "Replace the list with the current session.")
            : Label("Nieuwe gebeurtenissen ophalen", "Read new events"));
        string scope = eventStream == null ? "" : $"  ·  {Label("sessie", "session")} {eventStream[..8]}";
        EventScope.Text = worldSample == null ? "" : $"PID {worldSample.Pid}{scope}  ·  {EventList.Items.Count}/{eventHistory.Count}";
        EventScope.ToolTip = Label($"Sessie {eventStream} · maximaal {EventCapacity} recente gebeurtenissen",
            $"Session {eventStream} · up to {EventCapacity} recent events");
        string state = !running ? Label("Gestopt · laatste lijst", "Stopped · last events")
            : worldBusy ? Label("Wacht op Testwereld…", "Waiting for Test World…")
            : eventChanged ? Label("Sessie gewijzigd · vernieuw om te synchroniseren", "Session changed · refresh to resync")
            : eventUnavailable ? Label("Niet beschikbaar · probeer te vernieuwen", "Unavailable · refresh to retry")
            : !follow ? Label("Volgen gepauzeerd", "Following paused")
            : eventStream == null ? Label("Verbinden…", "Connecting…")
            : Label("Verbonden", "Connected");
        if (eventsMissed > 0) state += Label($"  ·  {eventsMissed} gemist", $"  ·  {eventsMissed} missed");
        if (eventsEvicted > 0) state += Label($"  ·  {eventsEvicted} oudere verwijderd", $"  ·  {eventsEvicted} older removed");
        EventStatus.Text = state;
        EventStatus.Foreground = (Brush)FindResource(eventUnavailable || eventsMissed > 0 ? "Warning" :
            running && !worldBusy && follow && eventStream != null ? "Good" : "Muted");
        EventEmpty.Text = EventList.Items.Count > 0 ? "" : eventHistory.Count == 0
            ? Label("Nog geen gebeurtenissen", "No events yet") : Label("Geen resultaten", "No matches");
    }
}
