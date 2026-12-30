using System.Diagnostics;
using System.IO;
using System.Windows;
using Result = SlySdk.Native.ShaderRayProbe.Result;

namespace SlySdk.Native;

public partial class MainWindow
{
    private CancellationTokenSource? rayCheck;
    private Task rayTask = Task.CompletedTask;
    private bool rayClosing, rayRunning, rayTried, rayMalformed;
    private ShaderRayReport? rayReport;
    private Result rayTest;
    private ShaderRayPreference? rayChoice;

    private void ResetRayCheck()
    {
        rayCheck?.Cancel();
        rayTest = Result.Untested;
        rayChoice = null;
        rayRunning = rayTried = rayMalformed = false;
        rayReport = null;
    }

    private static bool RayWorld(ProjectArchive? p)
    {
        if (p == null || !HasPipeline(p)) return false;
        try
        {
            var graph = GuestShaderPipeline.Parse(p.ReadText(GuestShaders.Pipeline));
            return graph["technique"]!.GetValue<string>() is "hybrid" or "software" && PassIds(graph).Contains("world");
        }
        catch (InvalidDataException) { return false; }
    }

    private void RayProbeClick(object sender, RoutedEventArgs e)
    {
        if (rayCheck != null) { rayCheck.Cancel(); UpdateRayPanel(); return; }
        if (!ShaderEditing || !HasPipeline(project) || ShaderBackend.SelectedIndex != 2 || playtestRunning || rayClosing) return;
        if (ShaderPreview.IsCapturing || preparingEditorPlay || EditorGame.IsPlaying)
        {
            ShaderRayStatus.Text = T("Wacht tot de actieve speltest of opname klaar is.",
                "Wait for the running playtest or capture to finish.");
            return;
        }
        rayTask = ProbeShaderVulkan();
    }

    private async Task ProbeShaderVulkan()
    {
        int session = projectSession;
        var choice = rayChoice;
        using var request = new CancellationTokenSource();
        rayCheck = request;
        rayTest = Result.Untested;
        rayTried = rayMalformed = false;
        rayReport = null;
        UpdateShaderTest();
        ShaderPreview.RefreshGameSource();
        try
        {
            var result = await ShaderRayProbe.Run(request.Token);
            if (session == projectSession && choice == rayChoice)
                rayTest = request.IsCancellationRequested && result != Result.Cleanup ? Result.Cancelled : result;
        }
        finally
        {
            rayCheck = null;
            UpdateShaderTest();
            ShaderPreview.RefreshGameSource();
        }
    }

    private void RayChoiceClick(object sender, RoutedEventArgs e)
    {
        if (rayTest == Result.Passed && ShaderRayChoice.IsEnabled && !playtestRunning && RayWorld(project) &&
            ShaderBackend.SelectedIndex == 2 && rayCheck == null)
            rayChoice?.Set(ShaderRayChoice.IsChecked == true);
        UpdateRayPanel();
    }

    private string DescribeRayTest(Result result) => result switch
    {
        Result.Passed => T("Vulkan bevestigd in beide kamers.", "Vulkan confirmed in both rooms."),
        Result.DriverHold => T("Ray queries uit wegens een eerdere driverfout. Softwarestralen blijven beschikbaar.",
            "Ray queries are off after a driver fault. Software tracing remains available."),
        Result.Unsupported => T("Deze Vulkan-driver biedt geen ray queries.", "This Vulkan driver does not offer ray queries."),
        Result.Fallback => T("De proef gebruikte softwaretracering.", "The test used software tracing."),
        Result.Empty => T("Geen bruikbare scène in de proef.", "No usable scene during the test."),
        Result.Unconfirmed => T("Geen bevestiging. Controleer de versie van de v2-kit.", "No confirmation. Check the v2 kit version."),
        Result.Invalid => T("Ongeldig Vulkan-testrapport.", "Invalid Vulkan test report."),
        Result.Image => T("De proef leverde geen twee geldige, verschillende beelden op.", "The test did not produce two valid, different images."),
        Result.Kit => T("Gebruik de volledige v2-kit met bijbehorende runtimes.", "Use the full v2 kit with matched runtimes."),
        Result.Failed => T("Vulkan-test mislukt. Controleer de runtime en driver.", "Vulkan test failed. Check the runtime and driver."),
        Result.Timeout => T("De Vulkan-test duurde langer dan 60 seconden.", "The Vulkan test exceeded 60 seconds."),
        Result.Cancelled => T("Vulkan-test geannuleerd.", "Vulkan test cancelled."),
        Result.Cleanup => T("Tijdelijke testmap kon niet worden opgeruimd.", "Could not remove the temporary test folder."),
        _ => T("Test ray queries in twee kleine kamers.", "Test ray queries in two small rooms.")
    };

    private string DescribeRayFrame()
    {
        string prefix = rayRunning ? "F5 · " : T("Laatste F5 · ", "Last F5 · ");
        if (rayMalformed) return prefix + T("Ongeldige Vulkan-meting.", "Invalid Vulkan measurement.");
        if (testedShaderBackend == "OpenGL") return prefix + T("OpenGL zonder ray queries.", "OpenGL without ray queries.");
        if (rayReport is not { } s) return prefix + T("Nog geen bevestiging.", "No confirmation yet.");
        if (s.Bound) return prefix + T($"Ray queries actief · {s.Triangles} driehoeken.", $"Ray queries active · {s.Triangles} triangles.");
        if (s.NoScene) return prefix + T("Wachten op scènegegevens.", "Waiting for scene data.");
        if (s.State == "unsupported") return prefix + T("Ray queries niet ondersteund.", "Ray queries unsupported.") +
            (s.Software > 0 ? T(" Software actief.", " Software active.") : "");
        if (s.Software > 0) return prefix + T("Terugval op softwaretracering.", "Using software tracing as fallback.");
        return prefix + T("Geen actieve ray queries bevestigd.", "No active ray queries confirmed.");
    }

    private void UpdateRayPanel()
    {
        bool pipeline = HasPipeline(project);
        ShaderRayPanel.Visibility = pipeline ? Visibility.Visible : Visibility.Collapsed;
        if (!pipeline) return;
        rayChoice ??= new(IsSmokeTest() ? null : Local, projectPath, project!.Manifest["projectGuid"]?.ToString());
        bool testing = rayCheck != null, vulkan = ShaderBackend.SelectedIndex == 2;
        bool passed = rayTest == Result.Passed, world = RayWorld(project);
        ShaderRayProbeButton.Content = testing ? T("Annuleer test", "Cancel test") : T("Vulkan testen", "Test Vulkan");
        ShaderRayProbeButton.ToolTip = T(
            "Start een aparte proef van maximaal 60 seconden zonder speldata, mods of eigen shader. De tijdelijke beelden worden verwijderd.",
            "Run an isolated test for up to 60 seconds without game data, mods or your shader. The temporary images are removed.");
        ShaderRayProbeButton.IsEnabled = testing ? !rayCheck!.IsCancellationRequested :
            vulkan && !playtestRunning;
        ShaderRayChoice.Visibility = passed ? Visibility.Visible : Visibility.Collapsed;
        ShaderRayChoiceLabel.Text = T("Ray queries voor F5", "Ray queries for F5");
        ShaderRayChoice.IsEnabled = passed && vulkan && world && !playtestRunning && !testing;
        ShaderRayChoice.IsChecked = passed && rayChoice.Wanted;
        ShaderRayChoice.ToolTip = T("Alleen voor dit project. Test opnieuw na heropenen. De spelinstellingen blijven gelijk.",
            "Only for this project. Retest after reopening. Game settings stay unchanged.");
        string text = testing ? rayCheck!.IsCancellationRequested ? T("Test stoppen…", "Stopping test…")
            : T("Twee kamers testen…", "Testing two rooms…")
            : !vulkan ? T("Kies Vulkan om ray queries te testen.", "Select Vulkan to test ray queries.")
            : DescribeRayTest(rayTest);
        if (!testing && vulkan && !world)
            text += " " + T("Kies Hybride of Software met Wereldbelichting voor F5.",
                "Select Hybrid or Software with World lighting for F5.");
        if (!testing && !passed && rayChoice.Wanted)
            text += " " + T("Voorkeur bewaard. Test opnieuw om ze te gebruiken.", "Preference saved. Retest to use it.");
        if (rayChoice.Temporary) text += " " + T("Keuze alleen voor deze sessie.", "Choice for this session only.");
        ShaderRayStatus.Text = text + (rayTried ? "\n" + DescribeRayFrame() : "");
        ShaderRayStatus.Foreground = ShaderBrush(rayMalformed || rayTest is not (Result.Passed or Result.Untested or Result.Cancelled)
            ? "Warning" : rayTried && rayReport?.Bound == true ? "Good" : "Muted");
    }

    // Only the command line of the newly staged private F5 process changes.
    private void ConfigureRayTest(ProcessStartInfo start, DirectoryInfo session, bool paired)
    {
        rayRunning = rayTried = rayMalformed = false;
        rayReport = null;
        start.Environment.Remove(ShaderRayProbe.Key);
        int renderer = start.ArgumentList.IndexOf("--renderer"), profile = start.ArgumentList.IndexOf("--user-dir");
        if (!paired || rayTest != Result.Passed || rayChoice?.Wanted != true || rayCheck != null ||
            !RayWorld(project) || ShaderBackend.SelectedIndex != 2 || renderer < 0 ||
            start.ArgumentList[renderer + 1] != "vulkan" || profile < 0 ||
            !session.Name.StartsWith("sly-sdk-playtest-", StringComparison.Ordinal) ||
            !string.Equals(start.ArgumentList[profile + 1], Path.Combine(session.FullName, "Profile"), StringComparison.OrdinalIgnoreCase) ||
            !string.Equals(start.FileName, SafeHouseInstallations.GuestRuntimePath, StringComparison.OrdinalIgnoreCase)) return;
        start.Environment[ShaderRayProbe.Key] = "1";
        rayRunning = rayTried = true;
    }

    private void ObserveRayReport(int session, string line)
    {
        if (projectSession != session || !rayRunning) return;
        rayReport = ShaderRayReport.Read(line, ShaderRayReport.Live);
        rayMalformed = rayReport == null;
        if (ShaderEditing) UpdateRayPanel();
    }
}
