using System.Runtime.InteropServices;
using System.Windows.Interop;

namespace SlySdk.Native;

public sealed class SafeHouseWorldEditorSurface : HwndHost
{
    protected override HandleRef BuildWindowCore(HandleRef hwndParent)
    {
        const uint style = 0x40000000 | 0x10000000 | 0x04000000 | 0x02000000;
        var host = CreateWindowEx(0, "STATIC", "", style, 0, 0, 1, 1, hwndParent.Handle, 0, 0, 0);
        if (host == 0) throw new System.ComponentModel.Win32Exception(Marshal.GetLastWin32Error());
        return new HandleRef(this, host);
    }

    protected override void DestroyWindowCore(HandleRef hwnd) => DestroyWindow(hwnd.Handle);

    [DllImport("user32.dll", CharSet = CharSet.Unicode, SetLastError = true)]
    private static extern nint CreateWindowEx(uint exStyle, string className, string title, uint style, int x, int y,
        int width, int height, nint parent, nint menu, nint instance, nint data);

    [DllImport("user32.dll")]
    [return: MarshalAs(UnmanagedType.Bool)]
    private static extern bool DestroyWindow(nint hwnd);
}
