using System.IO;
using System.Text.Json;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Controls.Primitives;

namespace SlySdk.Native;

public partial class MainWindow
{
    private async Task SmokeProfile(DevInspection state, string proof)
    {
        var dock = OutputPane;
        dock.ProfileTab.IsChecked = true;
        await dock.MonitorRead;
        UpdateLayout();
        if (!dock.ProfilePanel.IsVisible || !dock.ProfileIcon.IsVisible || dock.ProfileTab.ToolTip == null ||
            !dock.ProfileRefresh.IsEnabled || dock.ProfileSample is not { } before || before.Pid != state.Pid ||
            before.WorldSerial != state.WorldSerial || before.BudgetNs != 2_000_000 ||
            before.Mods.Length != (state.Protocol == 4 ? 1 : 2) ||
            !dock.ProfileScope.Text.Contains($"PID {state.Pid}") || !dock.ProfileTime.Text.Contains("2 ms") ||
            !dock.ProfileLimits.Text.Contains("CPU") || !dock.ProfileLimits.Text.Contains($"{before.UpdateInstructionLimit:N0}"))
            throw new InvalidOperationException($"Missing profile data: {dock.ProfileScope.Text} {dock.ProfileStatus.Text}.");

        dock.ProfileFollow.IsChecked = false;
        dock.ProfileFollow.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
        for (int attempt = 0; attempt < 4; attempt++)
        {
            await Task.Delay(40);
            dock.ProfileRefresh.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
            await dock.MonitorRead;
            if (dock.ProfileSample?.Ticks > before.Ticks) break;
        }
        if (dock.ProfileSample is not { } after || after.Frame <= before.Frame || after.Ticks <= before.Ticks ||
            after.ElapsedNs < before.ElapsedNs || after.PeakNs < before.PeakNs || after.WorldSerial != before.WorldSerial ||
            after.Mods.Any(mod => !mod.Active || mod.MemoryBytes == 0) || !after.Mods.Any(mod => mod.Callbacks > 0) ||
            dock.ProfileGrid.Children.Count != (after.Mods.Length + 1) * 10)
            throw new InvalidOperationException("Profiler refresh did not advance active guest counters.");
        for (int i = 0; i < after.Mods.Length; ++i)
        {
            var mod = after.Mods[i];
            var row = dock.ProfileGrid.Children.Cast<TextBlock>().Skip((i + 1) * 10).Take(10).Select(c => c.Text).ToArray();
            if (row[0] != mod.ModId || row[3] != $"{mod.Callbacks:N0}" || row[4] != $"{mod.HostCalls:N0}" ||
                row[5] != $"{mod.ServiceCalls:N0}" || row[6] != $"{mod.Skipped:N0}" ||
                row[9] != $"{mod.MemoryBytes / 1024d:0.##} KiB")
                throw new InvalidOperationException($"Profiler row mismatch: {mod.ModId}.");
        }

        UpdateLayout();
        foreach (var control in new FrameworkElement[] { dock.ProfileTab, dock.ProfileRefresh, dock.ProfileFollow,
                     dock.ProfileScope, dock.ProfileStatus, dock.ProfileLimits, dock.ProfileTime }
                 .Concat(dock.ProfileGrid.Children.Cast<FrameworkElement>()))
        {
            var bounds = control.TransformToAncestor(this).TransformBounds(new Rect(control.RenderSize));
            if (!control.IsVisible || control.ActualHeight <= 0 || bounds.Right > ActualWidth || bounds.Bottom > ActualHeight ||
                LayoutInformation.GetLayoutClip(control) != null)
                throw new InvalidOperationException($"Profiler control clipped: {control.Name} {bounds}.");
        }
        if (dock.ProfileScroll.ScrollableWidth > 0 || dock.ProfileScroll.ScrollableHeight > 0)
            throw new InvalidOperationException($"Profile table did not fit: {dock.ProfileGrid.DesiredSize}.");
        File.WriteAllText(Path.Combine(proof, "profile.json"), JsonSerializer.Serialize(new { before, after }));
        dock.ProfileFollow.IsChecked = true;
        dock.ProfileFollow.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
        await dock.MonitorRead;
        await Capture(Path.Combine(proof, "profile-connected.png"));
    }
}
