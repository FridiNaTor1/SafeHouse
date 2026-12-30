using System.ComponentModel;
using System.Diagnostics;
using System.Runtime.InteropServices;
using System.Security.Cryptography;
using System.Windows;
using System.Windows.Automation;
using System.Windows.Controls;
using System.Windows.Input;
using System.Windows.Media;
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
    private bool dutch, slow, closing, focusOnShow;
    private bool? lastFocus;
    private string profileLabel = "";
    internal bool IsPlaying => Visibility == Visibility.Visible;
    internal bool Attached { get; private set; }
    internal bool Stopping { get; private set; }
    internal nint View => parent == 0 ? 0 : GetWindow(parent, 5 /* GW_CHILD */);
    internal bool GameFocused => HasGameFocus(View);
    private string T(string nl, string en) => dutch ? nl : en;

    internal bool PreviewOnly { get; set; }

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
        Header.Visibility = PreviewOnly ? Visibility.Collapsed : Visibility.Visible;
        Attached = Stopping = closing = slow = focusOnShow = false;
        lastFocus = null;
        watch.Interval = TimeSpan.FromMilliseconds(85);
        Title.Text = title;
        Profile.Text = profileLabel = edition + T("   ·   Apart testprofiel", "   ·   Separate test profile");
        Title.ToolTip = title + "   ·   " + Profile.Text;
        Profile.ToolTip = T("Je gebruikt de besturing en camera-instellingen van SafeHouse.",
            "The game uses your SafeHouse controls and camera settings.");
        State.Text = T("Laden", "Loading");
        Signal.Fill = Brushes.LightSkyBlue;
        Resume.Visibility = ReleaseHint.Visibility = Visibility.Collapsed;
        ResumeText.Text = T("Verder spelen", "Resume control");
        Resume.ToolTip = T("Klik in het spel of druk op F5 om de besturing over te nemen.",
            "Click the game or press F5 to take control.");
        ReleaseHint.Text = T("Shift+F1  ·  Muis vrijgeven", "Shift+F1  ·  Release mouse");
        ReleaseHint.ToolTip = T("De test blijft lopen. Klik in het spel of druk op F5 om verder te spelen.",
            "The game keeps running. Click the game or press F5 to resume control.");
        AutomationProperties.SetName(Resume, ResumeText.Text);
        StopText.Text = T("Stoppen", "Stop");
        AutomationProperties.SetName(Stop, StopText.Text);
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
        if (!PreviewOnly) Focus();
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
        var view = View;
        if (Attached)
        {
            // Never take focus back on a timer after Shift+F1 or Alt+Tab.
            if (focusOnShow && IsWindowVisible(view))
            {
                focusOnShow = false;
                if (!Stop.IsKeyboardFocusWithin) ResumeControl();
            }
            UpdateInputHint(HasGameFocus(view));
            return;
        }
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
        watch.Interval = TimeSpan.FromMilliseconds(140);
        // The WPF HWND can still be hidden until its next layout pass.
        focusOnShow = !PreviewOnly && ForegroundParent(parent) && !IsWindowVisible(view);
        if (!PreviewOnly && !focusOnShow && !Stop.IsKeyboardFocusWithin) ResumeControl();
        UpdateInputHint(HasGameFocus(view));
    }

    private bool Owns(nint view) =>
        view != 0 && game != null && GetWindowThreadProcessId(view, out var pid) != 0 && pid == game.Id;

    private static bool ForegroundParent(nint hwnd)
    {
        var root = hwnd == 0 ? 0 : GetAncestor(hwnd, 2 /* GA_ROOT */);
        return root != 0 && GetForegroundWindow() == root;
    }

    private bool HasGameFocus(nint view)
    {
        if (!Attached || Stopping || !Owns(view) || !ForegroundParent(parent) || !IsWindowVisible(view)) return false;
        // The foreground HWND is Studio, even with full keyboard focus inside
        // the GLFW child. Inspect the input queue that owns that child.
        var thread = GetWindowThreadProcessId(view, out _);
        var info = new GuiThreadInfo { Size = (uint)Marshal.SizeOf<GuiThreadInfo>() };
        return thread != 0 && GetGUIThreadInfo(thread, ref info) && info.Focus == view;
    }

    private void UpdateInputHint(bool focused)
    {
        if (lastFocus == focused || !Attached || Stopping) return;
        lastFocus = focused;
        State.Text = focused ? T("Spelen", "Playing") : T("Muis vrij", "Mouse free");
        Signal.Fill = focused ? Brushes.Aquamarine : Brushes.Gold;
        Profile.Text = focused ? profileLabel : T("Klik in het spel of druk op F5.", "Click the game or press F5.");
        Resume.Visibility = focused ? Visibility.Collapsed : Visibility.Visible;
        ReleaseHint.Visibility = focused ? Visibility.Visible : Visibility.Collapsed;
    }

    private void ResumePlay(object sender, RoutedEventArgs args) => ResumeControl();

    private void ResumeControl()
    {
        if (!IsPlaying || !Attached || Stopping || !ForegroundParent(parent) ||
            cookie == 0 || GetPropW(parent, Property) != cookie) return;
        var view = View;
        if (!Owns(view) || !IsWindowVisible(view)) return;
        focusOnShow = false;
        if (Resume.IsKeyboardFocusWithin) Focus();
        if (!HasGameFocus(view)) SetFocus(view);
        UpdateInputHint(HasGameFocus(view));
    }

    internal static void RestoreEditorFocus(SafeHouseWorldEditorSurface surface)
    {
        if (!ForegroundParent(surface.Handle)) return;
        surface.Focus();
        _ = surface.Dispatcher.InvokeAsync(() =>
        {
            // Focus the live editor itself, not the STATIC HWND hosting it.
            if (!surface.IsVisible || !surface.IsKeyboardFocusWithin || !ForegroundParent(surface.Handle)) return;
            var child = GetWindow(surface.Handle, 5 /* GW_CHILD */);
            if (child != 0 && IsWindowVisible(child) && GetWindowThreadProcessId(child, out var pid) != 0 &&
                pid == Environment.ProcessId) SetFocus(child);
        }, DispatcherPriority.Input);
    }

    internal bool HandleShortcut(KeyEventArgs e)
    {
        if (!IsPlaying) return false;
        if (e.Key == Key.F5 && Keyboard.Modifiers is ModifierKeys.None or ModifierKeys.Shift)
        {
            e.Handled = true;
            if (!e.IsRepeat)
            {
                if (Keyboard.Modifiers == ModifierKeys.Shift) RequestStop();
                else ResumeControl();
            }
        }
        // Keep Tab, Enter and Space working for the accessible Stop button.
        return true;
    }

    private void StopPlay(object sender, RoutedEventArgs args) => RequestStop();

    internal void RequestStop()
    {
        if (!IsPlaying || Stopping) return;
        Stopping = true;
        focusOnShow = false;
        Stop.IsEnabled = false;
        State.Text = T("Afsluiten", "Stopping");
        Signal.Fill = Brushes.LightSkyBlue;
        Resume.Visibility = ReleaseHint.Visibility = Visibility.Collapsed;
        WaitLabel.Text = T("Terug naar de editor", "Returning to the editor");
        WaitHelp.Text = Profile.Text = profileLabel;
        Revoke();
        Surface.Visibility = Visibility.Hidden;
        WaitPane.Visibility = Visibility.Visible;
        WaitProgress.IsIndeterminate = true;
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
        Attached = Stopping = focusOnShow = false;
        lastFocus = null;
        WaitProgress.IsIndeterminate = false;
        Surface.Visibility = Visibility.Hidden;
        Visibility = Visibility.Collapsed;
    }

    [StructLayout(LayoutKind.Sequential)] private struct Rect { public int Left, Top, Right, Bottom; }
    [StructLayout(LayoutKind.Sequential)] private struct GuiThreadInfo
    {
        public uint Size, Flags;
        public nint Active, Focus, Capture, MenuOwner, MoveSize, Caret;
        public Rect CaretRect;
    }
    [DllImport("user32.dll")] private static extern bool GetClientRect(nint hwnd, out Rect rect);
    [DllImport("user32.dll")] private static extern nint GetForegroundWindow();
    [DllImport("user32.dll")] private static extern nint GetAncestor(nint hwnd, uint flag);
    [DllImport("user32.dll")] private static extern bool IsWindowVisible(nint hwnd);
    [DllImport("user32.dll")] private static extern bool GetGUIThreadInfo(uint thread, ref GuiThreadInfo info);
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
