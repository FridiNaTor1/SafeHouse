using System.Runtime.InteropServices;
using System.Windows.Interop;
using System.Windows.Media;

namespace SlySdk.Native;

public sealed class SafeHouseWorldEditorSurface : HwndHost
{
    protected override HandleRef BuildWindowCore(HandleRef hwndParent)
    {
        // WS_CHILD | WS_CLIPSIBLINGS | WS_CLIPCHILDREN | SS_BLACKRECT. Never expose
        // a white STATIC control while GLFW prepares its first frame on another thread.
        const uint style = 0x40000000 | 0x04000000 | 0x02000000 | 0x00000004;
        var host = CreateWindowEx(0, "STATIC", "", style, 0, 0, 1, 1, hwndParent.Handle, 0, 0, 0);
        if (host == 0) throw new System.ComponentModel.Win32Exception(Marshal.GetLastWin32Error());
        return new HandleRef(this, host);
    }

    internal void PrepareHiddenViewport()
    {
        // Hidden HwndHosts keep a WPF layout slot but Windows may still report 1 x 1.
        // Set the actual pixel size before the renderer reads the parent client rect.
        var dpi = VisualTreeHelper.GetDpi(this);
        int width = Math.Max(1, (int)Math.Round(ActualWidth * dpi.DpiScaleX));
        int height = Math.Max(1, (int)Math.Round(ActualHeight * dpi.DpiScaleY));
        const uint flags = 0x0002 | 0x0004 | 0x0010 | 0x0080; // NOMOVE, NOZORDER, NOACTIVATE, HIDEWINDOW
        if (!SetWindowPos(Handle, 0, 0, 0, width, height, flags))
            throw new System.ComponentModel.Win32Exception(Marshal.GetLastWin32Error());
    }

    [DllImport("user32.dll", SetLastError = true)]
    [return: MarshalAs(UnmanagedType.Bool)]
    private static extern bool SetWindowPos(nint hwnd, nint after, int x, int y, int width, int height, uint flags);

    protected override void DestroyWindowCore(HandleRef hwnd) => DestroyWindow(hwnd.Handle);

    [DllImport("user32.dll", CharSet = CharSet.Unicode, SetLastError = true)]
    private static extern nint CreateWindowEx(uint exStyle, string className, string title, uint style, int x, int y,
        int width, int height, nint parent, nint menu, nint instance, nint data);

    [DllImport("user32.dll")]
    [return: MarshalAs(UnmanagedType.Bool)]
    private static extern bool DestroyWindow(nint hwnd);
}
