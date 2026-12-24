using System.ComponentModel;
using System.IO;
using System.Runtime.InteropServices;
using System.Text;

namespace SlySdk.Native;

internal static class SafeHouseWorldEditorModule
{
    private const uint SearchDllDirectory = 0x00000100;
    private const uint SearchDefaultDirectories = 0x00001000;
    private static readonly string LibraryPath = Path.Combine(AppContext.BaseDirectory, "WorldEditor", "SlyForgeWorldEditor.dll");

    internal static bool IsInstalled => File.Exists(LibraryPath);

    internal static Task Run(int world, string data, string profile, string project, nint parent,
        string link, string? automatedCheck, CancellationToken token) =>
        Task.Factory.StartNew(() => RunOnWindowThread(world, data, profile, project, parent, link, automatedCheck),
            token, TaskCreationOptions.LongRunning, TaskScheduler.Default);

    private static void RunOnWindowThread(int world, string data, string profile, string project, nint parent,
        string link, string? automatedCheck)
    {
        // GLFW owns this thread's Win32 windows and OpenGL context. WPF keeps its own message queue.
        var dpi = GetWindowDpiAwarenessContext(parent);
        var previousDpi = dpi == 0 ? 0 : SetThreadDpiAwarenessContext(dpi);
        try
        {
            var library = LoadLibraryExW(LibraryPath, 0, SearchDllDirectory | SearchDefaultDirectories);
            if (library == 0) throw new Win32Exception(Marshal.GetLastWin32Error());
            try
            {
                var version = NativeLibrary.GetExport(library, "SlyForgeEditorVersion");
                if (Marshal.GetDelegateForFunctionPointer<GetVersion>(version)() != 1)
                    throw new InvalidDataException("This SlyForge world editor uses an incompatible ABI.");
                var entry = NativeLibrary.GetExport(library, "SlyForgeEditorRun");
                var error = new byte[2048];
                var status = Marshal.GetDelegateForFunctionPointer<RunEditor>(entry)(
                    world, data, profile, project, parent, link, automatedCheck, error, (nuint)error.Length);
                if (status == 0) return;
                var end = Array.IndexOf(error, (byte)0);
                var message = Encoding.UTF8.GetString(error, 0, end < 0 ? error.Length : end);
                throw new InvalidOperationException(string.IsNullOrWhiteSpace(message)
                    ? $"The SlyForge world editor closed with code {status}." : message);
            }
            finally { FreeLibrary(library); }
        }
        finally
        {
            if (previousDpi != 0) SetThreadDpiAwarenessContext(previousDpi);
        }
    }

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    private delegate uint GetVersion();

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    private delegate int RunEditor(int world, [MarshalAs(UnmanagedType.LPUTF8Str)] string data,
        [MarshalAs(UnmanagedType.LPUTF8Str)] string profile, [MarshalAs(UnmanagedType.LPUTF8Str)] string project, nint parent,
        [MarshalAs(UnmanagedType.LPUTF8Str)] string link, [MarshalAs(UnmanagedType.LPUTF8Str)] string? automatedCheck,
        [Out] byte[] error, nuint errorCapacity);

    [DllImport("kernel32.dll", CharSet = CharSet.Unicode, ExactSpelling = true, SetLastError = true)]
    private static extern nint LoadLibraryExW(string path, nint file, uint flags);

    [DllImport("kernel32.dll")]
    [return: MarshalAs(UnmanagedType.Bool)]
    private static extern bool FreeLibrary(nint library);

    [DllImport("user32.dll")]
    private static extern nint GetWindowDpiAwarenessContext(nint window);

    [DllImport("user32.dll")]
    private static extern nint SetThreadDpiAwarenessContext(nint context);
}
