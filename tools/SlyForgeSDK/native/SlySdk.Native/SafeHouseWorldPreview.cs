using System.Diagnostics;
using System.Globalization;
using System.IO;
using System.Windows.Media;
using System.Windows.Media.Imaging;

namespace SlySdk.Native;

internal static class SafeHouseWorldPreview
{
    internal static async Task<BitmapSource> Render(
        SafeHouseInstallations.Installation installation, SafeHouseInstallations.World world,
        CancellationToken cancellationToken, string? modDirectory = null,
        byte[]? atmosphere = null, ProjectArchive.LevelPackage? level = null)
    {
        cancellationToken.ThrowIfCancellationRequested();
        if (level != null && (modDirectory != null || atmosphere != null))
            throw new InvalidOperationException("The generated map must carry its own environment.");
        var executable = installation.RuntimePath;
        if (!File.Exists(executable)) throw new InvalidOperationException("SafeHouse is needed to render this level.");

        var scratch = Directory.CreateTempSubdirectory("sly-sdk-preview-");
        try
        {
            var profile = Path.Combine(scratch.FullName, "profile");
            var output = Path.Combine(scratch.FullName, "level.png");
            Directory.CreateDirectory(Path.Combine(profile, "Mods"));
            var start = new ProcessStartInfo(executable!)
            {
                UseShellExecute = false, CreateNoWindow = true,
                WorkingDirectory = Path.GetDirectoryName(executable)!,
                RedirectStandardOutput = true, RedirectStandardError = true
            };
            SafeHousePlaytest.ApplyRuntimeDependencyPath(start, installation);
            start.Environment.Remove("SLYFORGE_COVERAGE_FRAME");
            start.Environment.Remove("SLYFORGE_STUDIO_LIGHTS");
            foreach (var argument in new[] {
                "--data-dir", installation.DataDirectory, "--user-dir", profile, "--mods", Path.Combine(profile, "Mods"),
                "--fixed-dt", "--frames", "120", "--screenshot", output })
                start.ArgumentList.Add(argument);
            if (level != null)
            {
                start.ArgumentList.Add("--mod-test-world");
                start.ArgumentList.Add("--mod-level-package");
                start.ArgumentList.Add(level.Stage(scratch, true));
            }
            else
            {
                start.ArgumentList.Add("--world");
                start.ArgumentList.Add(world.Record.ToString(CultureInfo.InvariantCulture));
                if (atmosphere != null)
                    await SafeHousePlaytest.StageAtmosphere(start, scratch, world, atmosphere,
                        "This player cannot preview this environment. Update the SlyForge runtime.").ConfigureAwait(false);
            }
            ConfigureRenderer(start, world, "1200x720", level != null);
            if (modDirectory is null) start.ArgumentList.Add("--no-mod-packages");
            else
            {
                start.ArgumentList.Add("--mod-package");
                start.ArgumentList.Add(modDirectory);
            }
            start.Environment.Remove("SLY3_MOD_PACKAGE");

            cancellationToken.ThrowIfCancellationRequested();
            using var timeout = CancellationTokenSource.CreateLinkedTokenSource(cancellationToken);
            timeout.CancelAfter(TimeSpan.FromSeconds(75));
            using var process = Process.Start(start) ?? throw new InvalidOperationException("SafeHouse could not start.");
            var stdout = process.StandardOutput.ReadToEndAsync();
            var stderr = process.StandardError.ReadToEndAsync();
            try { await process.WaitForExitAsync(timeout.Token).ConfigureAwait(false); }
            catch (OperationCanceledException)
            {
                try { if (!process.HasExited) process.Kill(entireProcessTree: true); }
                catch (InvalidOperationException) { }
                await process.WaitForExitAsync().ConfigureAwait(false);
                cancellationToken.ThrowIfCancellationRequested();
                throw new TimeoutException("SafeHouse did not render the level within 75 seconds.");
            }
            await Task.WhenAll(stdout, stderr).ConfigureAwait(false);
            if (process.ExitCode != 0 || !File.Exists(output))
            {
                var error = stderr.Result.Split('\n', StringSplitOptions.RemoveEmptyEntries | StringSplitOptions.TrimEntries).LastOrDefault();
                throw new InvalidDataException(error ?? $"SafeHouse exited with code {process.ExitCode}.");
            }

            cancellationToken.ThrowIfCancellationRequested();
            if (level != null && !stderr.Result.Contains("level design: base=", StringComparison.Ordinal) &&
                !stdout.Result.Contains("level design: base=", StringComparison.Ordinal))
                throw new InvalidDataException("The selected player did not load the generated level.");
            if (atmosphere != null || level?.HasAtmosphere == true)
            {
                var source = level == null ? "preview" : "package";
                var applied = $"atmosphere applied world={world.Record} source={source} ";
                if (!stderr.Result.Contains(applied, StringComparison.Ordinal) && !stdout.Result.Contains(applied, StringComparison.Ordinal))
                    throw new InvalidDataException("SafeHouse did not apply this environment to the requested map.");
            }
            using var imageFile = File.OpenRead(output);
            var image = BitmapFrame.Create(imageFile, BitmapCreateOptions.PreservePixelFormat, BitmapCacheOption.OnLoad);
            if (image.PixelWidth != 1200 || image.PixelHeight != 720 || !HasVisibleScene(image))
                throw new InvalidDataException("SafeHouse returned a blank level preview.");
            // A decoded frame still refers to its thread-affine decoder when a later caller encodes it.
            var pixels = new WriteableBitmap(image);
            pixels.Freeze();
            return pixels;
        }
        finally { CleanScratch(scratch); }
    }

    internal static void ConfigureRenderer(ProcessStartInfo start, SafeHouseInstallations.World world, string size, bool generated = false)
    {
        start.ArgumentList.Add("--headless");
        start.ArgumentList.Add("--renderer");
        start.ArgumentList.Add("opengl");
        start.ArgumentList.Add("--size");
        start.ArgumentList.Add(size);
        if (generated || world.Code != "v_ext") return;
        start.ArgumentList.Add("--camera");
        start.ArgumentList.Add("-3000,0,1800,0,-25");
    }

    private static bool HasVisibleScene(BitmapSource image)
    {
        var reduced = new TransformedBitmap(image, new ScaleTransform(0.1, 0.1));
        var sample = new FormatConvertedBitmap(reduced, PixelFormats.Bgr32, null, 0);
        var pixels = new byte[sample.PixelWidth * sample.PixelHeight * 4];
        sample.CopyPixels(pixels, sample.PixelWidth * 4, 0);
        int visible = 0;
        for (int i = 0; i < pixels.Length; i += 4)
            if (pixels[i] > 12 || pixels[i + 1] > 12 || pixels[i + 2] > 12) visible++;
        return visible >= sample.PixelWidth * sample.PixelHeight / 20;
    }

    private static void CleanScratch(DirectoryInfo scratch)
    {
        try { scratch.Delete(recursive: true); }
        catch (IOException) { }
        catch (UnauthorizedAccessException) { }
    }
}
