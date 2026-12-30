using Microsoft.Win32;
using System.Diagnostics;
using System.IO;
using System.Text.Json;
using System.Windows;

namespace SlySdk.Native;

public partial class MainWindow
{
    private sealed record ReplayDestination(string Path, string? Workspace);
    private sealed record ReplayJob(ReplayDestination Destination, string Metadata, string? Renderer);
    private ReplayDestination? replayDestination;
    private ShaderCaptureFile.Summary? replaySaved;
    private bool replayRequested, replayFailed;

    private void ClearReplay()
    {
        replayDestination = null;
        replaySaved = null;
        replayRequested = replayFailed = false;
    }

    private void UpdateReplayPanel(bool pipeline)
    {
        ShaderReplay.Visibility = pipeline ? Visibility.Visible : Visibility.Collapsed;
        if (!pipeline)
        {
            ClearReplay();
            return;
        }
        ShaderReplaySave.Content = replayDestination == null ? T("F5-opname bewaren…", "Save F5 capture…")
            : T("Opname annuleren", "Cancel capture");
        ShaderReplaySave.IsEnabled = !playtestRunning;
        ShaderReplaySave.ToolTip = T("Eén beeld vóór de HUD met kleur, diepte en lampen. Tijdelijk op eigen resolutie zonder MSAA. Houd je opname privé.",
            "One pre-HUD view with colour, depth and lights. Native resolution without MSAA for this test. Keep it private.");
        ShaderReplayState.Foreground = ShaderBrush(replayFailed ? "Warning" : replaySaved == null ? "Muted" : "Good");
        ShaderReplayState.Text = replaySaved is { } saved
            ? T($"Bewaard · wereld {saved.World} · {saved.Width} × {saved.Height} · {saved.Submitted} lampen. Open je .sfcapture in het lab.",
                $"Saved · world {saved.World} · {saved.Width} × {saved.Height} · {saved.Submitted} lights. Open your .sfcapture in the lab.") +
                "\n" + ReplayLighting(saved, settings.Language != "en")
            : replayDestination != null
            ? T("Start F5 voor één opname. Gebruik de volledige v2-kit. Houd de game open tot de bevestiging.",
                "Start F5 for one capture. Use the full v2 kit. Keep the game open until confirmation.")
            : replayFailed
            ? T("Geen opname bewaard. Controleer Studio Look, de v2-kit en de bestemming. Kies een nieuw bestand en probeer opnieuw.",
                "Capture not saved. Check Studio Look, your v2 kit and the destination. Choose a new file to retry.")
            : replayRequested
            ? T("Wachten op beeld 87 na de start of camerawissel…", "Waiting for view 87 after start or a camera cut…")
            : T("Kleur, diepte en lampen in één privébestand voor het lab.", "Colour, depth and lights in one private file for the lab.");
    }

    internal static string ReplayLighting(ShaderCaptureFile.Summary summary, bool nl)
    {
        string note = ShaderLampShadows.CaptureNote(nl);
        return summary.Shadows is { } plan
            ? $"{plan.Selection(nl)}\n{plan.Route(nl)} {plan.Fallback(nl)}\n{note}"
            : note;
    }

    private void ChooseReplayDestination(object sender, RoutedEventArgs e)
    {
        if (playtestRunning || !ShaderEditing || !HasPipeline(project)) return;
        if (replayDestination != null)
        {
            ClearReplay();
            UpdateShaderTest();
            return;
        }
        var picker = new SaveFileDialog
        {
            Title = T("Kies een nieuw privébestand buiten je project", "Choose a new private file outside your project"),
            Filter = T("Lokale spelopname", "Local game capture") + " (*.sfcapture)|*.sfcapture",
            FileName = "Studio-" + DateTime.Now.ToString("yyyyMMdd-HHmmss", System.Globalization.CultureInfo.InvariantCulture),
            AddExtension = true, DefaultExt = ".sfcapture", CheckPathExists = true, OverwritePrompt = false,
            AddToRecent = false, RestoreDirectory = true
        };
        PortableProjects.Configure(picker);
        if (picker.ShowDialog(this) != true) return;
        Try(() =>
        {
            var target = new ReplayDestination(Path.GetFullPath(picker.FileName), guestWorkspace?.Root);
            if (!ReplayAvailable(target))
                throw new InvalidOperationException(T("Kies een nieuw .sfcapture-bestand op een lokaal station buiten je project.",
                    "Choose a new .sfcapture file on a local drive outside your project."));
            ArmReplay(target);
        });
    }

    private void ArmReplay(ReplayDestination target)
    {
        ClearReplay();
        replayDestination = target;
        UpdateShaderTest();
    }

    private static bool ReplayAvailable(ReplayDestination destination)
    {
        string path = destination.Path;
        if (!Path.IsPathFullyQualified(path) || path.StartsWith(@"\\", StringComparison.Ordinal) ||
            !path.EndsWith(".sfcapture", StringComparison.OrdinalIgnoreCase) || path.AsSpan(2).Contains(':') ||
            File.Exists(path) || Directory.Exists(path)) return false;
        var drive = new DriveInfo(Path.GetPathRoot(path)!);
        if (drive.DriveType is not (DriveType.Fixed or DriveType.Removable or DriveType.Ram)) return false;
        for (var dir = Directory.GetParent(path); dir != null; dir = dir.Parent)
        {
            if (!dir.Exists || (dir.Attributes & FileAttributes.ReparsePoint) != 0 ||
                destination.Workspace is { } workspace &&
                Path.TrimEndingDirectorySeparator(dir.FullName).Equals(Path.TrimEndingDirectorySeparator(
                    Path.GetFullPath(workspace)), StringComparison.OrdinalIgnoreCase)) return false;
        }
        return true;
    }

    private ReplayDestination? TakeReplay()
    {
        var request = replayDestination;
        if (request != null)
        {
            replayDestination = null;
            replayRequested = true;
        }
        return request;
    }

    private static ReplayJob PrepareReplay(ProcessStartInfo start, DirectoryInfo session, ReplayDestination destination)
    {
        int profile = start.ArgumentList.IndexOf("--user-dir");
        if (!ReplayAvailable(destination) || !session.Name.StartsWith("sly-sdk-playtest-", StringComparison.Ordinal)
            || (session.Attributes & FileAttributes.ReparsePoint) != 0 ||
            profile < 0 || !string.Equals(start.ArgumentList[profile + 1], Path.Combine(session.FullName, "Profile"),
                StringComparison.OrdinalIgnoreCase) || !string.Equals(start.FileName, SafeHouseInstallations.GuestRuntimePath,
                StringComparison.OrdinalIgnoreCase))
            throw new InvalidOperationException("A fresh local output and isolated F5 profile are required.");
        var folder = session.CreateSubdirectory("Capture-" + Guid.NewGuid().ToString("N"));
        if ((folder.Attributes & FileAttributes.ReparsePoint) != 0 || folder.EnumerateFileSystemInfos().Any())
            throw new IOException("Unable to create a fresh capture folder.");
        start.WorkingDirectory = folder.FullName;
        start.Environment["SLYFORGE_COVERAGE_FRAME"] = ShaderCaptureFile.Frame.ToString(System.Globalization.CultureInfo.InvariantCulture);
        start.Environment["SLYFORGE_STUDIO_LIGHTS"] = "1";
        foreach (string arg in new[] { "--msaa", "0", "--upscale", "0", "--internal-res", "0" })
            start.ArgumentList.Add(arg);
        int renderer = start.ArgumentList.IndexOf("--renderer");
        return new(destination, Path.Combine(folder.FullName, ShaderCaptureFile.Metadata),
            renderer < 0 ? null : start.ArgumentList[renderer + 1]);
    }

    private static ShaderCaptureFile.Summary SaveReplay(ReplayJob job)
    {
        var (info, bytes) = ShaderCaptureFile.Encode(job.Metadata, job.Renderer);
        if (!ReplayAvailable(job.Destination)) throw new IOException("Private output unavailable.");
        // CreateNew is the final overwrite check. Do not retain partial files.
        using var output = new FileStream(job.Destination.Path, FileMode.CreateNew, FileAccess.Write, FileShare.None);
        try
        {
            output.Write(bytes);
            output.Flush(true);
        }
        catch
        {
            output.Dispose();
            try { File.Delete(job.Destination.Path); }
            catch (Exception issue) when (issue is IOException or UnauthorizedAccessException) { }
            throw;
        }
        return info;
    }

    // Completion is joined before the private directory is removed. Read only
    // this launch's files, and only after the approved mod and look ran.
    private async Task CollectReplay(ReplayJob job, int session, Func<bool> active, Task<bool> finished)
    {
        try
        {
            while (true)
            {
                if (session != projectSession || finished.IsCompletedSuccessfully && !finished.Result) return;
                if (active() && File.Exists(job.Metadata))
                {
                    bool readable;
                    try
                    {
                        using var stream = File.Open(job.Metadata, FileMode.Open, FileAccess.Read, FileShare.None);
                        readable = stream.Length > 0;
                    }
                    catch (IOException) { readable = false; }
                    if (readable) break;
                }
                if (finished.IsCompleted) throw new InvalidDataException("No matching F5 frame.");
                await Task.WhenAny(Task.Delay(200), finished);
            }
            var saved = await Task.Run(() => SaveReplay(job));
            if (session == projectSession)
            {
                replaySaved = saved;
                replayRequested = replayFailed = false;
                UpdateShaderTest();
                LogBuild(ShaderReplayState.Text);
                if (!shaderRejected && shaderLink is { Pipeline: true, Confirmed: true })
                    ShaderLinkState.Text = T("V2-pipeline bevestigd door de renderer.", "Renderer confirmed the v2 pipeline.");
                if (shaderLiveProof && !shaderRejected) ContinueShaderLiveProof();
            }
        }
        catch (Exception issue) when (issue is IOException or UnauthorizedAccessException or InvalidDataException or
            InvalidOperationException or JsonException or KeyNotFoundException or FormatException or ArgumentException or
            OverflowException or IndexOutOfRangeException or NotSupportedException)
        {
            if (session == projectSession)
            {
                replayRequested = false;
                replayFailed = true;
                UpdateShaderTest();
                LogBuild(ShaderReplayState.Text, OutputLevel.Warning);
            }
            if (IsSmokeTest()) throw;
        }
    }

    private async Task SmokeShaderReplay(string output, string metadata)
    {
        if (!IsSmokeTest()) throw new InvalidOperationException();
        var job = new ReplayJob(new(Path.Combine(Path.GetFullPath(output), "view.sfcapture"), null),
            Path.GetFullPath(metadata), null);
        var saved = await Task.Run(() => SaveReplay(job));
        if (ReplayAvailable(job.Destination)) throw new InvalidOperationException("Existing capture accepted.");
        var reopened = await Task.Run(() => ShaderCaptureFile.SurfaceView.Open(job.Destination.Path));
        if (reopened.World != saved.World || reopened.Width != saved.Width || reopened.Height != saved.Height)
            throw new InvalidDataException("SFCAP2 round trip.");
        File.WriteAllText(Path.Combine(output, "replay-lighting.txt"),
            ReplayLighting(saved, false) + "\n\n" + ReplayLighting(saved, true));
        File.WriteAllText(Path.Combine(output, "replay-pass.txt"),
            $"{saved.Backend} · {saved.World} · {saved.Width} × {saved.Height} · {saved.Submitted} lights");
    }
}
