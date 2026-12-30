using System.ComponentModel;
using System.Diagnostics;
using System.Globalization;
using System.IO;
using System.Windows.Media.Imaging;

namespace SlySdk.Native;

internal static class SafeHouseLivePreview
{
    private const int FramesPerCapture = 6;
    private static readonly TimeSpan ReadInterval = TimeSpan.FromMilliseconds(70);
    private static readonly TimeSpan FrameTimeout = TimeSpan.FromSeconds(75);
    private static ReadOnlySpan<byte> PngEnd => [0, 0, 0, 0, 0x49, 0x45, 0x4e, 0x44, 0xae, 0x42, 0x60, 0x82];

    internal readonly record struct Frame(int Number, double? GameTime, BitmapSource Image);

    internal static async Task Run(
        ProcessStartInfo start, SafeHouseInstallations.World world, DirectoryInfo session,
        Func<Frame, Task> display, CancellationToken cancellationToken, Action<string>? onOutput = null)
    {
        var directory = session.CreateSubdirectory("Frames");
        start.WorkingDirectory = session.FullName;
        SafeHouseWorldPreview.ConfigureRenderer(start, world, "480x270");
        start.Environment["SDL_AUDIODRIVER"] = "dummy";
        // Earlier SafeHouse builds split this setting at the first colon. A relative path works on Windows too.
        start.Environment["SLY2N_SHOTEVERY"] = $"Frames:{FramesPerCapture}";
        start.Environment["SLY2N_SHOTFROM"] = "119";
        start.Environment.Remove("SLY2N_SHOTAT");
        start.Environment.Remove("SLY2N_FRAMEINTERP");
        start.Environment.Remove("SLY2N_RENDERALL");
        start.Environment["SLY2N_REALTIME"] = "1";

        cancellationToken.ThrowIfCancellationRequested();
        using var process = Process.Start(start) ?? throw new InvalidOperationException("SafeHouse could not start.");
        using var stop = cancellationToken.Register(() => StopProcess(process));
        var output = SafeHousePlaytest.ReadOutput(process.StandardOutput, onOutput);
        var errors = SafeHousePlaytest.ReadOutput(process.StandardError, onOutput);
        int lastNumber = 0;
        var sinceFrame = Stopwatch.StartNew();
        try
        {
            while (true)
            {
                cancellationToken.ThrowIfCancellationRequested();
                if (ReadLatestFrame(directory, lastNumber) is { } frame)
                {
                    lastNumber = frame.Number;
                    sinceFrame.Restart();
                    await display(frame).ConfigureAwait(false);
                }

                if (process.HasExited) break;
                if (sinceFrame.Elapsed >= FrameTimeout)
                    throw new TimeoutException("SafeHouse did not produce a preview frame within 75 seconds.");
                await Task.Delay(ReadInterval, cancellationToken).ConfigureAwait(false);
            }

            var errorLines = await errors.ConfigureAwait(false);
            cancellationToken.ThrowIfCancellationRequested();
            if (process.ExitCode != 0)
                throw new InvalidDataException(errorLines.LastOrDefault() ?? $"SafeHouse exited with code {process.ExitCode}.");
            if (lastNumber == 0) throw new InvalidDataException("SafeHouse stopped before writing a preview frame.");
        }
        finally
        {
            StopProcess(process);
            await process.WaitForExitAsync().ConfigureAwait(false);
            await Task.WhenAll(output, errors).ConfigureAwait(false);
        }
    }

    private static Frame? ReadLatestFrame(DirectoryInfo directory, int lastNumber)
    {
        var available = directory.EnumerateFiles("frame_*.png")
            .Select(file => (File: file, Number: FrameNumber(file.Name))).Where(item => item.Number > 0)
            .OrderByDescending(item => item.Number).ToArray();
        foreach (var (file, number) in available)
        {
            if (number <= lastNumber) break;
            if (ReadFrame(file, number) is not { } decoded) continue;
            foreach (var old in available.Where(item => item.Number < number))
            {
                try { old.File.Delete(); }
                catch (IOException) { }
                catch (UnauthorizedAccessException) { }
            }
            return decoded;
        }
        return null;
    }

    private static int FrameNumber(string name)
    {
        const int prefixLength = 6;
        var separator = name.IndexOf("_t", StringComparison.Ordinal);
        return separator > prefixLength
            && int.TryParse(name.AsSpan(prefixLength, separator - prefixLength), NumberStyles.None, CultureInfo.InvariantCulture, out int number)
            ? number : 0;
    }

    private static Frame? ReadFrame(FileInfo file, int number)
    {
        try
        {
            using var stream = file.Open(FileMode.Open, FileAccess.Read, FileShare.ReadWrite);
            Span<byte> tail = stackalloc byte[12];
            if (stream.Length < tail.Length) return null;
            stream.Seek(-tail.Length, SeekOrigin.End);
            stream.ReadExactly(tail);
            if (!tail.SequenceEqual(PngEnd)) return null;
            stream.Position = 0;
            var bitmap = BitmapFrame.Create(stream, BitmapCreateOptions.PreservePixelFormat, BitmapCacheOption.OnLoad);
            bitmap.Freeze();
            var clock = file.Name.AsSpan(file.Name.IndexOf("_t", StringComparison.Ordinal) + 2);
            var time = double.TryParse(clock[..^4], NumberStyles.AllowDecimalPoint, CultureInfo.InvariantCulture, out double seconds)
                ? (double?)seconds : null;
            return new Frame(number, time, bitmap);
        }
        catch (Exception issue) when (issue is IOException or NotSupportedException or FormatException or UnauthorizedAccessException)
        {
            return null;
        }
    }

    private static void StopProcess(Process process)
    {
        try { if (!process.HasExited) process.Kill(entireProcessTree: true); }
        catch (InvalidOperationException) { }
        catch (Win32Exception) when (process.HasExited) { }
    }
}
