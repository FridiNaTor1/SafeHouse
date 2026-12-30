using System.ComponentModel;
using System.Diagnostics;
using System.IO;
using System.Runtime.InteropServices;
using System.Text;
using System.Windows;
using System.Windows.Input;
using System.Windows.Interop;
using System.Windows.Media;
using System.Windows.Threading;

namespace SlySdk.Native;

// Reserve an unobstructed rectangular cell. DWM composites directly onto the SDK's top-level
// window, outside WPF z-order. No frame data, window handles or input are sent to a guest.
public sealed partial class LiveGamePreview : FrameworkElement
{
    private const string GameTitle = "Sly 3: Honor Among Thieves";
    private readonly DispatcherTimer timer = new(DispatcherPriority.Background) { Interval = TimeSpan.FromMilliseconds(200) };
    private Process? game;
    private Window? owner;
    private HwndSource? compositorHost;
    private nint source, thumbnail;
    private PixelRect destination;
    private bool pressed;

    public bool IsAttached => game != null;
    public bool IsPresenting => thumbnail != 0 && Status == "live";
    public string Status { get; private set; } = "idle";
    public event EventHandler? StatusChanged;

    public LiveGamePreview()
    {
        timer.Tick += (_, _) => Refresh();
        Loaded += (_, _) => StartWatching();
        Unloaded += (_, _) => Detach();
        IsVisibleChanged += (_, _) => Refresh();
        MouseLeftButtonDown += (_, _) => pressed = IsPresenting;
        MouseLeave += (_, _) => pressed = false;
        MouseLeftButtonUp += (_, e) =>
        {
            if (!pressed) return;
            pressed = false;
            if (IsPresenting && IsMouseOver) e.Handled = FocusGame();
        };
    }

    // Called only for an explicitly authorized process launched by this SDK session.
    public void Attach(int processId, DateTime processStartTime)
    {
        VerifyAccess();
        Detach();
        if (processId <= 0 || processId == Environment.ProcessId) { ChangeStatus("unavailable"); return; }
        try
        {
            game = Process.GetProcessById(processId);
            // Hold the original process object open across polls. Never reopen by PID after exit.
            _ = game.SafeHandle;
            if (game.StartTime.ToUniversalTime() != processStartTime.ToUniversalTime() ||
                !string.Equals(Path.GetFileName(game.MainModule?.FileName), "Sly3-Release.exe", StringComparison.OrdinalIgnoreCase))
            {
                Close("unavailable");
                return;
            }
        }
        catch (Exception ex) when (ex is Win32Exception or InvalidOperationException or ArgumentException)
        {
            Close("unavailable");
            return;
        }
        ChangeStatus("waiting");
        StartWatching();
    }

    public void Detach()
    {
        VerifyAccess();
        Close("idle");
    }

    public bool FocusGame()
    {
        VerifyAccess();
        if (!IsPresenting) return false;
        Refresh();
        return IsPresenting && game != null && Matches(source, game.Id) && SetForegroundWindow(source);
    }

    private void StartWatching()
    {
        if (game == null || !IsLoaded || owner != null) return;
        owner = Window.GetWindow(this);
        if (owner == null) { Close("unavailable"); return; }
        compositorHost = PresentationSource.FromVisual(this) as HwndSource;
        compositorHost?.AddHook(OnDisplayChanged);
        owner.StateChanged += OnStateChanged;
        LayoutUpdated += OnLayoutUpdated;
        timer.Start();
        Refresh();
    }

    private void Close(string status)
    {
        timer.Stop();
        if (compositorHost is { IsDisposed: false }) compositorHost.RemoveHook(OnDisplayChanged);
        compositorHost = null;
        LayoutUpdated -= OnLayoutUpdated;
        if (owner != null) owner.StateChanged -= OnStateChanged;
        owner = null;
        game?.Dispose();
        game = null;
        Release(status);
    }

    private void ChangeStatus(string status)
    {
        if (Status == status) return;
        Status = status;
        Cursor = status == "live" ? Cursors.Hand : null;
        StatusChanged?.Invoke(this, EventArgs.Empty);
    }

    private void Release(string status)
    {
        pressed = false;
        if (thumbnail != 0) DwmUnregisterThumbnail(thumbnail);
        source = thumbnail = 0;
        destination = default;
        ChangeStatus(status);
    }

    protected override void OnRender(DrawingContext dc) =>
        dc.DrawRectangle(Brushes.Black, null, new Rect(RenderSize));

    protected override void OnDpiChanged(DpiScale oldDpi, DpiScale newDpi)
    {
        if (game != null) Release("waiting");
        base.OnDpiChanged(oldDpi, newDpi);
    }

    // A display or composition change can leave a handle alive with stale pixels.
    // Invalidate immediately and let the next poll reacquire the game window.
    private nint OnDisplayChanged(nint hwnd, int message, nint wParam, nint lParam, ref bool handled)
    {
        const int DisplayChange = 0x007E, CompositionChange = 0x031E;
        if (message is DisplayChange or CompositionChange && thumbnail != 0) Release("waiting");
        return 0;
    }

    private void OnStateChanged(object? sender, EventArgs e) => Refresh();
    private void OnLayoutUpdated(object? sender, EventArgs e)
    {
        if (thumbnail != 0) UpdateBounds();
    }

    private static bool Matches(nint window, int pid)
    {
        if (window == 0 || GetWindowThreadProcessId(window, out uint actual) == 0 || actual != pid ||
            !IsWindowVisible(window)) return false;
        var title = new StringBuilder(GameTitle.Length + 2);
        return GetWindowTextW(window, title, title.Capacity) == GameTitle.Length && title.ToString() == GameTitle;
    }

    private static bool Cloaked(nint window) =>
        DwmGetWindowAttribute(window, 14 /* DWMWA_CLOAKED */, out int value, sizeof(int)) != 0 || value != 0;

    private void Refresh()
    {
        if (game == null || owner == null) return;
        try
        {
            if (game.HasExited) { Close("exited"); return; }
            if (owner.WindowState == WindowState.Minimized) { Release("minimized"); return; }
            if (!IsVisible || !IsLoaded || PresentationSource.FromVisual(this) is not HwndSource host ||
                host.Handle == 0 || Cloaked(host.Handle)) { Release("waiting"); return; }
            if (source == 0) game.Refresh();
            nint window = source != 0 ? source : game.MainWindowHandle;
            if (!Matches(window, game.Id)) { Release("waiting"); return; }
            if (IsIconic(window)) { Release("minimized"); return; }
            if (Cloaked(window)) { Release("waiting"); return; }
            if (thumbnail == 0)
            {
                if (DwmRegisterThumbnail(host.Handle, window, out var registration) != 0 || registration == 0)
                {
                    Release("unavailable");
                    return;
                }
                source = window;
                thumbnail = registration;
                // A registration starts invisible. Check ownership again before making it visible.
                if (!Matches(source, game.Id) || game.HasExited) { Release("waiting"); return; }
            }
            if (DwmQueryThumbnailSourceSize(thumbnail, out var size) != 0 || size.Width <= 0 || size.Height <= 0)
            {
                Release("unavailable");
                return;
            }
            UpdateBounds();
        }
        catch (Exception ex) when (ex is Win32Exception or InvalidOperationException)
        {
            Release("unavailable");
        }
    }

    private void UpdateBounds()
    {
        if (!IsVisible || !IsArrangeValid || PresentationSource.FromVisual(this) is not HwndSource host ||
            host.CompositionTarget == null || !GetClientRect(source, out var client) ||
            client.Right <= 0 || client.Bottom <= 0 || !GetClientRect(host.Handle, out var target))
        {
            Release("waiting");
            return;
        }
        var bounds = new Rect(RenderSize);
        Visual visual = this;
        while (true)
        {
            if (VisualTreeHelper.GetClip(visual) is { } clip)
            {
                if (clip is not RectangleGeometry { RadiusX: 0, RadiusY: 0 }) { Release("waiting"); return; }
                bounds.Intersect(clip.Bounds);
            }
            if (visual is UIElement { ClipToBounds: true } element) bounds.Intersect(new Rect(element.RenderSize));
            if (bounds.IsEmpty || VisualTreeHelper.GetOpacity(visual) < 1) { Release("waiting"); return; }
            if (visual == host.RootVisual) break;
            if (VisualTreeHelper.GetParent(visual) is not Visual parent ||
                visual.TransformToAncestor(parent) is not Transform transform ||
                transform.Value.M12 != 0 || transform.Value.M21 != 0)
            {
                Release("waiting");
                return;
            }
            bounds = transform.TransformBounds(bounds);
            visual = parent;
        }
        bounds.Transform(host.CompositionTarget.TransformToDevice);
        bounds.Intersect(new Rect(0, 0, target.Right, target.Bottom));
        if (bounds.IsEmpty || bounds.Width < 2 || bounds.Height < 2) { Release("waiting"); return; }

        int left = (int)Math.Ceiling(bounds.Left), top = (int)Math.Ceiling(bounds.Top);
        int width = (int)Math.Floor(bounds.Right) - left, height = (int)Math.Floor(bounds.Bottom) - top;
        double scale = Math.Min((double)width / client.Right, (double)height / client.Bottom);
        int w = Math.Max(1, (int)Math.Round(client.Right * scale)), h = Math.Max(1, (int)Math.Round(client.Bottom * scale));
        left += (width - w) / 2;
        top += (height - h) / 2;
        var rect = new PixelRect(left, top, left + w, top + h);
        if (rect == destination) return;
        var properties = new ThumbnailProperties { Flags = 1 | 8 | 16, Destination = rect, Visible = 1, ClientOnly = 1 };
        if (DwmUpdateThumbnailProperties(thumbnail, ref properties) != 0) { Release("unavailable"); return; }
        destination = rect;
        ChangeStatus("live");
    }

    [StructLayout(LayoutKind.Sequential)] private readonly record struct PixelRect(int Left, int Top, int Right, int Bottom);
    [StructLayout(LayoutKind.Sequential)] private readonly record struct PixelSize(int Width, int Height);

    // dwmapi.h uses byte packing, including both 32-bit BOOLs after opacity.
    [StructLayout(LayoutKind.Sequential, Pack = 1)]
    private struct ThumbnailProperties
    {
        public uint Flags;
        public PixelRect Destination, Source;
        public byte Opacity;
        public int Visible, ClientOnly;
    }

    [DllImport("dwmapi.dll")] private static extern int DwmRegisterThumbnail(nint destination, nint source, out nint thumbnail);
    [DllImport("dwmapi.dll")] private static extern int DwmUnregisterThumbnail(nint thumbnail);
    [DllImport("dwmapi.dll")] private static extern int DwmUpdateThumbnailProperties(nint thumbnail, ref ThumbnailProperties properties);
    [DllImport("dwmapi.dll")] private static extern int DwmQueryThumbnailSourceSize(nint thumbnail, out PixelSize size);
    [DllImport("dwmapi.dll")] private static extern int DwmGetWindowAttribute(nint window, int attribute, out int value, int size);
    [DllImport("user32.dll")] private static extern uint GetWindowThreadProcessId(nint window, out uint pid);
    [DllImport("user32.dll", CharSet = CharSet.Unicode, ExactSpelling = true)]
    private static extern int GetWindowTextW(nint window, StringBuilder text, int length);
    [DllImport("user32.dll")] private static extern bool GetClientRect(nint window, out PixelRect rect);
    [DllImport("user32.dll")] private static extern bool IsIconic(nint window);
    [DllImport("user32.dll")] private static extern bool IsWindowVisible(nint window);
    [DllImport("user32.dll")] private static extern bool SetForegroundWindow(nint window);
}
