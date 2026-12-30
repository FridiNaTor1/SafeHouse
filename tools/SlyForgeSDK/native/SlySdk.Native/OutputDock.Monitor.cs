using System.Windows;
using System.Windows.Threading;

namespace SlySdk.Native;

public partial class OutputDock
{
    // One pipe per game. Inspection, reload and camera preview first mark the world busy,
    // then await this task. A tab change during a read only follows the last selection.
    private readonly DispatcherTimer monitorPoll = new() { Interval = TimeSpan.FromSeconds(1) };
    private bool monitorReading;
    internal CancellationToken MonitorSession { get; set; } = new(true);
    internal Task MonitorRead { get; private set; } = Task.CompletedTask;

    private bool MonitorReady => worldRunning && !worldBusy && !monitorReading && worldSample != null &&
        !MonitorSession.IsCancellationRequested;
    private bool CurrentMonitor(int pid, CancellationToken token) => token == MonitorSession &&
        !token.IsCancellationRequested && worldRunning && worldSample?.Pid == pid;

    private void RefreshMonitor(object sender, RoutedEventArgs args) => RequestMonitor(manual:true);
    private void ToggleMonitorFollow(object sender, RoutedEventArgs args) => FollowMonitor();
    private void MonitorVisibilityChanged(object sender, DependencyPropertyChangedEventArgs args) => FollowMonitor();

    private void FollowMonitor()
    {
        UpdateMonitor();
        if (!monitorPoll.IsEnabled) return;
        if (filter == "events" && EventList.Items.Count > 0) EventList.ScrollIntoView(EventList.Items[^1]);
        RequestMonitor();
    }

    private void UpdateMonitor()
    {
        monitorPoll.IsEnabled = MonitorReady && (filter switch
        {
            "events" => EventPanel.IsVisible && EventFollow.IsChecked == true && !eventUnavailable,
            "profile" => ProfilePanel.IsVisible && ProfileFollow.IsChecked == true && !profileUnavailable,
            _ => false
        });
        UpdateEventStatus();
        UpdateProfileStatus();
    }

    private void RequestMonitor(bool manual = false)
    {
        if (!MonitorReady || (!manual && !monitorPoll.IsEnabled)) return;
        if (!(filter == "events" && EventPanel.IsVisible || filter == "profile" && ProfilePanel.IsVisible)) return;
        MonitorRead = ReadMonitor(worldSample!.Pid, MonitorSession);
    }

    private async Task ReadMonitor(int pid, CancellationToken session)
    {
        string selected;
        do
        {
            selected = filter;
            monitorReading = true;
            UpdateMonitor();
            try
            {
                if (selected == "profile") await ReadProfile(pid, session);
                else await ReadEvents(pid, session);
            }
            catch (OperationCanceledException) when (session.IsCancellationRequested) { }
            catch (InvalidOperationException failure)
            {
                if (!CurrentMonitor(pid, session)) return;
                if (selected == "profile") profileUnavailable = true;
                else
                {
                    eventChanged |= failure is DevStreamChangedException;
                    eventUnavailable = true;
                }
            }
            finally
            {
                monitorReading = false;
                UpdateMonitor();
            }
        }
        while (selected != filter && monitorPoll.IsEnabled && CurrentMonitor(pid, session));
    }
}
