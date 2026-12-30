using System.ComponentModel;
using System.Diagnostics;
using System.Runtime.InteropServices;
using System.Security.Cryptography;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Input;
using System.Windows.Threading;

namespace SlySdk.Native;

// The editor keeps its own renderer alive. The child belongs to a fresh,
// disposable game process which checks this per-run cookie and our process ID.
internal sealed partial class EditorPlayHost : UserControl
{
    internal const string Variable = "SLY3_STUDIO_VIEWPORT";
    private const string Property = "SlyForgePlayTarget";
    private readonly DispatcherTimer watch;
    private readonly Stopwatch elapsed = new();
    private nint parent, cookie;
    private Process? game;
    private bool dutch, slow, closing;
    internal bool IsPlaying => Visibility == Visibility.Visible;
    internal bool Attached { get; private set; }
    internal bool Stopping { get; private set; }
    internal nint View => parent == 0 ? 0 : GetWindow(parent, 5 /* GW_CHILD */);
    private string T(string nl, string en) => dutch ? nl : en;

    public EditorPlayHost()
    {
        InitializeComponent();
        watch = new DispatcherTimer(DispatcherPriority.Background, Dispatcher) { Interval = TimeSpan.FromMilliseconds(85) };
        watch.Tick += CheckChild;
        Unloaded += (_,_) => { if (IsPlaying) End(); };
    }

    internal async Task Prepare(ProcessStartInfo start, string title, string edition, bool nl)
    {
        if (IsPlaying || parent != 0 || game != null) throw new InvalidOperationException("Play session already open.");
        dutch = nl;
        Attached = Stopping = closing = slow = false;
        Title.Text = title;
        Profile.Text = edition + T("   ·   Apart testprofiel", "   ·   Separate test profile");
        Title.ToolTip = title + "   ·   " + Profile.Text;
        State.Text = T("Laden", "Loading");
        StopText.Text = T("Stoppen", "Stop");
        Stop.ToolTip = T("Terug naar je level en selectie", "Return to your level and selection");
        Stop.IsEnabled = true;
        WaitLabel.Text = T("SafeHouse start je level", "SafeHouse is starting your level");
        WaitHelp.Text = T("Je selectie en de camerastand blijven bewaard.", "Your selection and editor camera will stay in place.");
        Surface.Visibility = Visibility.Hidden;
        WaitPane.Visibility = Visibility.Visible;
        WaitProgress.IsIndeterminate = true;
        Visibility = Visibility.Visible;
        await Dispatcher.Yield(DispatcherPriority.Loaded);
        UpdateLayout();
        if (!IsPlaying || Stopping) return;
        Focus();
        Surface.PrepareHiddenViewport();
        parent = Surface.Handle;
        if (parent == 0 || !GetClientRect(parent, out var rect) || rect.Right < 2 || rect.Bottom < 2)
            throw new InvalidOperationException(T("Het speelvlak is niet klaar.", "The play surface is not ready."));
        cookie = RandomNumberGenerator.GetInt32(1, int.MaxValue);
        if (!SetPropW(parent, Property, cookie)) throw new Win32Exception(Marshal.GetLastWin32Error());
        start.Environment[Variable] = FormattableString.Invariant($"{(nuint)parent}:{(nuint)cookie}");
        if (!start.ArgumentList.Contains("--size"))
        {
            start.ArgumentList.Add("--size");
            start.ArgumentList.Add(FormattableString.Invariant($"{Math.Clamp(rect.Right, 320, 3840)}x{Math.Clamp(rect.Bottom, 200, 2160)}"));
        }
    }

    internal void Follow(Process process)
    {
        game = process;
        elapsed.Restart();
        watch.Start();
    }

    private void CheckChild(object? sender, EventArgs args)
    {
        if (game == null || !IsPlaying || parent == 0 || game.HasExited) { watch.Stop(); return; }
        if (Stopping)
        {
            // The child observes the missing cookie in its render loop. If still
            // loading, do not send keys to an unrelated foreground window.
            if (elapsed.Elapsed.TotalSeconds > 12 && !closing)
            {
                closing = true;
                var child = View;
                if (Owns(child)) PostMessageW(child, 0x0010 /* WM_CLOSE */, 0, 0);
                WaitHelp.Text = T("Bezig met het afsluiten van het testprofiel…", "Closing the test profile…");
            }
            return;
        }
        if (Attached) return;
        var view = View;
        if (!Owns(view))
        {
            if (!slow && elapsed.Elapsed.TotalSeconds > 8)
            {
                slow = true;
                WaitHelp.Text = T("De simulatie wordt geladen. Je kunt op elk moment stoppen.",
                                   "Loading the simulation. You can stop at any time.");
            }
            return;
        }
        Attached = true;
        WaitPane.Visibility = Visibility.Hidden;
        WaitProgress.IsIndeterminate = false;
        Surface.Visibility = Visibility.Visible;
        State.Text = T("Spelen", "Playing");
        if (Window.GetWindow(this)?.IsActive == true) SetFocus(view);
        watch.Stop();
    }

    private bool Owns(nint view) =>
        view != 0 && game != null && GetWindowThreadProcessId(view, out var pid) != 0 && pid == game.Id;

    internal bool HandleShortcut(KeyEventArgs e)
    {
        if (!IsPlaying) return false;
        if (e.Key == Key.F5 && Keyboard.Modifiers == ModifierKeys.Shift)
        {
            if (!e.IsRepeat) RequestStop();
            e.Handled = true;
        }
        // Keep Tab, Enter and Space working for the accessible Stop button.
        return true;
    }

    private void StopPlay(object sender, RoutedEventArgs args) => RequestStop();

    internal void RequestStop()
    {
        if (!IsPlaying || Stopping) return;
        Stopping = true;
        Stop.IsEnabled = false;
        State.Text = T("Afsluiten", "Stopping");
        WaitLabel.Text = T("Terug naar de editor", "Returning to the editor");
        WaitHelp.Text = Profile.Text;
        Revoke();
        elapsed.Restart();
        if (game != null) watch.Start();
    }

    private void Revoke()
    {
        if (parent != 0 && cookie != 0 && GetPropW(parent, Property) == cookie) RemovePropW(parent, Property);
        cookie = 0;
    }

    internal void End()
    {
        watch.Stop();
        elapsed.Reset();
        Revoke();
        parent = 0;
        game = null;
        Attached = Stopping = false;
        WaitProgress.IsIndeterminate = false;
        Surface.Visibility = Visibility.Hidden;
        Visibility = Visibility.Collapsed;
    }

    [StructLayout(LayoutKind.Sequential)] private struct Rect { public int Left, Top, Right, Bottom; }
    [DllImport("user32.dll")] private static extern bool GetClientRect(nint hwnd, out Rect rect);
    [DllImport("user32.dll")] private static extern nint GetWindow(nint hwnd, uint command);
    [DllImport("user32.dll")] private static extern uint GetWindowThreadProcessId(nint hwnd, out uint pid);
    [DllImport("user32.dll")] private static extern nint SetFocus(nint hwnd);
    [DllImport("user32.dll", ExactSpelling=true)] private static extern bool PostMessageW(nint hwnd, uint msg, nuint w, nint l);
    [DllImport("user32.dll", CharSet=CharSet.Unicode, ExactSpelling=true, SetLastError=true)]
    private static extern bool SetPropW(nint hwnd, string key, nint value);
    [DllImport("user32.dll", CharSet=CharSet.Unicode, ExactSpelling=true)]
    private static extern nint GetPropW(nint hwnd, string key);
    [DllImport("user32.dll", CharSet=CharSet.Unicode, ExactSpelling=true)]
    private static extern nint RemovePropW(nint hwnd, string key);
}
