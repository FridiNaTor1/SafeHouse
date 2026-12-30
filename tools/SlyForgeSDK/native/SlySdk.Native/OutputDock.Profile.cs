using System.Windows;
using System.Windows.Controls;
using System.Windows.Media;

namespace SlySdk.Native;

public partial class OutputDock
{
    internal DevProfile? ProfileSample { get; private set; }
    private bool profileUnavailable;

    private void LocalizeProfile()
    {
        Describe(ProfileTab, Label("Meet de verstreken tijd en het gebruik van mods in deze Testwereld.",
            "Inspect elapsed time and mod activity in this Test World."));
        Describe(ProfileFollow, Label("Vernieuw elke seconde zolang de profiler zichtbaar is.",
            "Refresh every second while the profiler is visible."));
        Describe(ProfileRefresh, Label("Haal de laatste meting op", "Read the latest sample"));
        ProfileTime.ToolTip = Label("Tijd van alle mods per simulatietick. Tijd voor services telt mee bij de aanroeper.",
            "Time spent in all mods per simulation tick. Service time is charged to the caller.");
        ProfileLimits.ToolTip = Label("Dit zijn limieten. De runtime meet geen CPU-tijd en rapporteert geen instructietellingen.",
            "These are limits. The runtime does not measure CPU time or report instruction counts.");
        DrawProfile();
    }

    private void ResetProfile()
    {
        ProfileTab.Visibility = Visibility.Collapsed;
        ProfileFollow.IsChecked = true;
        ProfileSample = null;
        profileUnavailable = false;
        ProfileScroll.ScrollToHome();
        DrawProfile();
    }

    private async Task ReadProfile(int pid, CancellationToken token)
    {
        var sample = await Task.Run(() => DevClient.ProfileAsync(pid, token), token);
        if (!CurrentMonitor(pid, token)) return;
        if (sample.Pid != pid) throw new InvalidOperationException();
        ProfileSample = sample;
        profileUnavailable = false;
        DrawProfile();
    }

    private static string Duration(double ns) => ns switch
    {
        >= 1_000_000 => $"{ns / 1_000_000:0.###} ms",
        >= 1_000 => $"{ns / 1_000:0.##} µs",
        _ => $"{ns:0.#} ns"
    };

    private static string TickCount(ulong ticks) => ticks == 1 ? "1 tick" : $"{ticks} ticks";

    private string ModState(DevModProfile mod) => mod.Active ? Label("Actief", "Active") : mod.Reason switch
    {
        "instructionLimit" => Label("Instructielimiet", "Instruction limit"),
        "hostCallLimit" => Label("Hostlimiet", "Host call limit"),
        "invalidResponse" => Label("Ongeldig antwoord", "Invalid response"),
        "dependencyStopped" => Label("Afhankelijkheid gestopt", "Dependency stopped"),
        "trap" => Label("Wasm-fout", "Wasm trap"),
        _ => Label("Gestopt", "Stopped")
    };

    private void DrawProfile()
    {
        UpdateProfileStatus();
        if (ProfileSample is not { } sample)
        {
            ProfileTime.Text = ProfileLimits.Text = "";
            ProfileGrid.Children.Clear();
            return;
        }

        string Mean(ulong ns) => sample.Ticks == 0 ? "—" : Duration((double)ns / sample.Ticks);
        string avg = Mean(sample.ElapsedNs), peak = Duration(sample.PeakNs), target = Duration(sample.BudgetNs);
        ProfileTime.Text = Label($"Per tick   ·   gem. {avg}   ·   piek {peak}   ·   doel {target}",
            $"Per tick   ·   avg {avg}   ·   peak {peak}   ·   target {target}") + $"   ·   {TickCount(sample.Overruns)} ≥ {target}";
        ProfileTime.Foreground = (Brush)FindResource(sample.Overruns > 0 ? "Warning" : "Good");
        ProfileLimits.Text = Label(
            $"Verstreken tijd · CPU-tijd niet gemeten   |   Per mod per tick max. {sample.HostCallLimit} hostaanroepen en {sample.ServiceCallLimit} serviceverzoeken   |   Max. {sample.UpdateInstructionLimit:N0} instructies per update",
            $"Elapsed time · CPU time not measured   |   Up to {sample.HostCallLimit} host calls and {sample.ServiceCallLimit} service requests per mod per tick   |   Max {sample.UpdateInstructionLimit:N0} instructions per update");

        string[] columns = ["Mod", Label("Type", "Kind"), "Status", "Callbacks", Label("Hostaanroepen", "Host calls"),
            Label("Serviceverzoeken", "Service requests"), Label("Overgeslagen", "Skipped"), Label("Gem./tick", "Avg/tick"),
            Label("Piek/tick", "Peak/tick"), Label("Geheugen", "Memory")];
        int rows = sample.Mods.Length == 0 ? 0 : sample.Mods.Length + 1;
        if (ProfileGrid.Children.Count != rows * columns.Length)
        {
            ProfileGrid.Children.Clear();
            ProfileGrid.ColumnDefinitions.Clear();
            ProfileGrid.RowDefinitions.Clear();
            int[] minimum = [150, 73, 125, 75, 90, 104, 97, 77, 77, 94];
            for (int col = 0; col < columns.Length; ++col)
                ProfileGrid.ColumnDefinitions.Add(new() { MinWidth = minimum[col],
                    Width = col == 0 ? new GridLength(1, GridUnitType.Star) : GridLength.Auto });
            for (int row = 0; row < rows; ++row)
            {
                ProfileGrid.RowDefinitions.Add(new() { Height = GridLength.Auto });
                for (int col = 0; col < columns.Length; ++col)
                {
                    var cell = new TextBlock { Margin = new Thickness(9, 1, 9, 1),
                        TextAlignment = col < 3 ? TextAlignment.Left : TextAlignment.Right };
                    Grid.SetRow(cell, row);
                    Grid.SetColumn(cell, col);
                    ProfileGrid.Children.Add(cell);
                }
            }
        }
        if (rows == 0) return;
        Put(0, columns, Label(
            "Totalen sinds de start van deze wereld. Callbacks tellen alleen directe simulatieaanroepen. Serviceverzoeken vallen ook onder hostaanroepen. Geheugen toont het huidige lineaire Wasm-geheugen.",
            "Totals since this world started. Callbacks count direct simulation calls only. Host calls include service requests. Memory shows current Wasm linear memory."));
        for (int i = 0; i < sample.Mods.Length; ++i)
        {
            var mod = sample.Mods[i];
            string id = mod.ModId.Length > 0 ? mod.ModId : Label("Testmodule", "Test module");
            string kind = mod.Kind switch
            {
                "hud" => "HUD",
                "ability" => Label("Vaardigheid", "Ability"),
                "vehicle" => Label("Voertuig", "Vehicle"),
                _ => mod.Kind
            };
            string state = mod.Active ? ModState(mod) : Label("Gestopt · ", "Stopped · ") + ModState(mod);
            Put(i + 1, [id, kind, state, $"{mod.Callbacks:N0}", $"{mod.HostCalls:N0}",
                $"{mod.ServiceCalls:N0}", $"{mod.Skipped:N0}", Mean(mod.ElapsedNs), Duration(mod.PeakNs),
                $"{mod.MemoryBytes / 1024d:0.##} KiB"],
                $"{id}   ·   {mod.Kind}   ·   {state}   ·   {mod.MemoryBytes:N0} bytes   ·   {Duration(mod.ElapsedNs)} " +
                Label("totaal", "total"), mod.Active);
        }

        void Put(int row, string[] values, string hint, bool active = false)
        {
            for (int col = 0; col < values.Length; ++col)
            {
                var cell = (TextBlock)ProfileGrid.Children[row * columns.Length + col];
                cell.Text = values[col];
                cell.ToolTip = hint;
                cell.Foreground = (Brush)FindResource(row == 0 ? "Muted" : col == 2 ? active ? "Good" : "Failure" :
                    col == 0 ? "AccentHover" : "Text");
            }
        }
    }

    private void UpdateProfileStatus()
    {
        bool running = worldRunning && !MonitorSession.IsCancellationRequested;
        ProfileRefresh.IsEnabled = MonitorReady && ProfilePanel.IsVisible;
        ProfileFollow.IsEnabled = running;
        var sample = ProfileSample;
        ProfileScope.Text = sample == null ? "" : $"PID {sample.Pid}   ·   {Label("Wereld", "World")} #{sample.WorldSerial}   ·   Frame {sample.Frame}   ·   {TickCount(sample.Ticks)}";
        ProfileStatus.Text = !running ? Label("Test gestopt", "Test stopped")
            : worldBusy ? Label("Wacht op Testwereld…", "Waiting for Test World…")
            : profileUnavailable ? Label("Meting mislukt · vernieuw", "Read failed · refresh")
            : sample == null ? Label("Verbinden…", "Connecting…")
            : ProfileFollow.IsChecked == true ? "" : Label("Momentopname", "Snapshot");
        ProfileStatus.Foreground = (Brush)FindResource(profileUnavailable ? "Warning" : "Muted");
        ProfileEmpty.Text = sample == null ? Label("Geen meting", "No sample") :
            sample.Mods.Length == 0 ? Label("Geen mods in deze wereld", "No mods in this world") : "";
    }
}
