using System.Windows;
using System.Windows.Controls;

namespace SlySdk.Native;

public partial class LuaDebuggerView : UserControl
{
    internal event Action<string>? CommandRequested;
    internal event Action<int>? JumpRequested;

    public LuaDebuggerView() => InitializeComponent();

    internal void Refresh(bool english, string status, SafeHouseLuaDebug.Update? update, bool running, bool resuming)
    {
        ContinueButton.Content = english ? "Continue" : "Verder";
        ContinueButton.ToolTip = english ? "Continue running Lua (F8)" : "Voer Lua verder uit (F8)";
        StepButton.Content = english ? "Step" : "Stap";
        StepButton.ToolTip = english ? "Pause at the next executed Lua line (F10)" : "Pauzeer op de volgende uitgevoerde Lua-regel (F10)";
        StopButton.Content = "Stop";
        StopButton.ToolTip = english ? "Close the isolated SafeHouse preview" : "Sluit de afzonderlijke SafeHouse-preview";
        LocalsTitle.Text = english ? "Local variables" : "Lokale variabelen";
        StackTitle.Text = english ? "Call stack" : "Aanroepstack";
        ExecutionStatus.Text = status;
        ContinueButton.IsEnabled = StepButton.IsEnabled = update is not null && !resuming && running;
        StopButton.IsEnabled = running;
        SnapshotBody.Visibility = update is null ? Visibility.Collapsed : Visibility.Visible;
        Locals.ItemsSource = update?.Locals?.Select(local => new LocalRow(local.Name, local.Value)).ToArray();
        Stack.ItemsSource = update?.Stack?.Where(frame => frame.Line > 0)
            .Select(frame => new StackRow(frame.Line, $"{frame.Name} · {frame.Line}")).ToArray();
    }

    private void Command(object sender, RoutedEventArgs e)
    {
        if (sender is Button { Tag: string action }) CommandRequested?.Invoke(action);
    }

    private void OpenFrame(object sender, RoutedEventArgs e)
    {
        if (sender is Button { Tag: int line }) JumpRequested?.Invoke(line);
    }

    private sealed record LocalRow(string Name, string Value)
    {
        public string Hint => $"{Name} = {Value}";
    }

    private sealed record StackRow(int Line, string Hint);
}
