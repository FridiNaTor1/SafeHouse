using System.Diagnostics;
using System.IO;
using System.Text.RegularExpressions;
using System.Windows;

namespace SlySdk.Native;

public partial class MainWindow
{
    private string? testedShaderBackend, testedShaderLook;
    private bool shaderRejected, shaderStarted;
    private ShaderPlaySession? shaderLink;

    private void ConnectShaderTest(DirectoryInfo session, string staged, ProjectArchive snapshot, CancellationToken lifetime)
    {
        try { shaderLink = new(session, staged, snapshot, lifetime); }
        catch (Exception issue)
        {
            shaderLink = null;
            LogBuild(T("Live GLSL niet beschikbaar. ", "Live GLSL unavailable. ") + issue.Message, OutputLevel.Warning);
        }
    }

    private void EndShaderLink()
    {
        rayRunning = false;
        ShaderLights.End();
        shaderLink = null;
        ShaderLive.IsChecked = false;
        ShaderLivePanel.Visibility = Visibility.Collapsed;
    }

    private async void SendShaderClick(object sender, RoutedEventArgs e)
    {
        CancelStageUpdate();
        if (shaderLink is not { IsClosed: false, Confirmed: true } link || !ShaderEditing || project is not { } p ||
            shaderCheck != null || replayRequested) return;
        ShaderSend.IsEnabled = false;
        try
        {
            var candidate = p.Snapshot();
            if (!link.Accepts(candidate))
            {
                ShaderLinkState.Text = T("Herstart voor gewijzigde instellingen of broncode buiten de shader.",
                    "Restart for changed settings or code outside the shader.");
                return;
            }
            if (!await CheckShaderSources(liveSource: candidate) || link != shaderLink || link.IsClosed ||
                p != project || !shaderPassed || !ShaderLiveSource.Same(candidate, p)) return;
            link.Apply(candidate);
            ShaderLinkState.Text = T("Verstuurd. Wacht op de renderer.", "Sent. Waiting for the renderer.");
        }
        catch (Exception issue) { ShaderLinkError(issue); }
        finally { if (link == shaderLink) UpdateShaderTest(); }
    }

    private void RestoreShaderClick(object sender, RoutedEventArgs e)
    {
        CancelStageUpdate();
        if (shaderLink is not { IsClosed: false } link || !ShaderEditing) return;
        CancelShaderCheck();
        UpdateShaderFeedback();
        try
        {
            link.Restore();
            ShaderLinkState.Text = T("Herstel aangevraagd.", "Requested the original package.");
            UpdateShaderTest();
        }
        catch (Exception issue) { ShaderLinkError(issue); }
    }

    private void ShaderLinkError(Exception issue)
    {
        ShaderLinkState.Text = T("Geen wijziging. Controleer de spelkeuze of herstart de test.",
            "No change. Check the game selection or restart the test.");
        LogBuild(ShaderLinkState.Text + " " + issue.Message, OutputLevel.Warning);
    }

    private void ResetShaderTest()
    {
        ResetRayCheck();
        ClearReplay();
        EndShaderLink();
        ShaderLights.Begin(false);
        shaderStarted = shaderRejected = false;
        testedShaderBackend = testedShaderLook = null;
        ShaderBackend.SelectedIndex = 0;
    }

    private void ConfigureShaderTest(ProcessStartInfo start)
    {
        // With Auto, retain the native choice and its existing fallback.
        // Explicit requests apply to this process only.
        if (ShaderBackend.SelectedIndex is 1 or 2 && !start.ArgumentList.Contains("--renderer"))
        {
            start.Environment.Remove("SLY2N_RENDERER");
            start.ArgumentList.Add("--renderer");
            start.ArgumentList.Add(ShaderBackend.SelectedIndex == 1 ? "opengl" : "vulkan");
        }
    }

    private void BeginShaderTest()
    {
        ShaderLights.Begin(true);
        shaderStarted = true;
        shaderRejected = false;
        testedShaderBackend = testedShaderLook = null;
        ShaderLinkState.Text = shaderLink?.Pipeline == true
            ? T("Wachten op de v2-bevestiging. Gebruik de bijbehorende testversie van SafeHouse.",
                "Waiting for v2 confirmation. Use the paired SafeHouse test build.")
            : T("Alleen GLSL. Herstart voor intensiteit of C++.",
                "GLSL only. Restart for intensity or C++ changes.");
        UpdateShaderTest();
    }

    private void ObserveShaderTest(int session, string line)
    {
        if (projectSession != session || !shaderStarted) return;
        var match = Regex.Match(line, @"^shader-engine: applied ([a-z0-9-]+) \((Vulkan|OpenGL)\)");
        if (match.Success)
        {
            testedShaderLook = match.Groups[1].Value;
            testedShaderBackend = match.Groups[2].Value;
            shaderRejected = false;
            if (shaderLink is { Pipeline: false } link && link.Selected == testedShaderLook)
                ShaderLinkState.Text = T("Keuze bevestigd door de renderer.", "Selection confirmed by the renderer.");
            else if (shaderLink is { Pipeline: true, Confirmed: false })
                ShaderLinkState.Text = T("Geen v2-bevestiging ontvangen. Bij oudere runtimes is een nieuwe F5-test nodig.",
                    "No v2 confirmation received yet. Older runtimes need a new F5 test.");
        }
        else if (line.StartsWith("studio-v2: active id=", StringComparison.Ordinal))
        {
            var active = Regex.Match(line, @"^studio-v2: active id=([a-z0-9-]+) pipelineSha256=([0-9a-f]{64})$");
            if (!active.Success || shaderRejected || testedShaderLook != active.Groups[1].Value ||
                shaderLink?.Confirm(testedShaderLook, active.Groups[2].Value) != true) return;
            ShaderLinkState.Text = replayRequested
                ? T("V2 bevestigd. Wacht tot de opname klaar is.", "V2 confirmed. Waiting for the capture to finish.")
                : T("V2-pipeline bevestigd door de renderer.", "Renderer confirmed the v2 pipeline.");
        }
        else if (line.StartsWith("shader-engine: rejected ", StringComparison.Ordinal) ||
                 line.StartsWith("studio-v2: frame bypassed", StringComparison.Ordinal))
        {
            shaderRejected = true;
            ShaderLinkState.Text = T("Geen bevestiging voor dit beeld. Zie het logboek.", "Frame unconfirmed. See the log.");
            LogBuild(line, OutputLevel.Error);
        }
        else return;
        UpdateShaderTest();
        if (shaderLiveProof && !shaderRejected) ContinueShaderLiveProof();
    }

    private string ShaderStarterWarning => T(
        "Live GLSL vereist de meegeleverde Shader Studio-starter, de oorspronkelijke C++ en rechten en de bijbehorende runtime.",
        "Live GLSL requires the bundled Shader Studio starter with its original C++ and permissions and the matching runtime.");

    private string PipelinePlaytestWarning => T(
        "F5 vereist de volledige v2-kit met dezelfde runtime en shaderc in WorldEditor en GuestRuntime. Gebruik anders een v1-kopie.",
        "F5 requires the full v2 kit with matching runtime and shaderc in WorldEditor and GuestRuntime. Otherwise use a v1 copy.");

    private void UpdateShaderTest()
    {
        if (!ShaderEditing) return;
        ShaderBackendLabel.Text = T("Renderer voor test", "Test renderer");
        bool pipeline = HasPipeline(project);
        UpdateReplayPanel(pipeline);
        ShaderBackend.IsEnabled = !playtestRunning && rayCheck == null;
        UpdateRayPanel();
        bool eligible = ShaderLiveSource.Allowed(project);
        ShaderLive.IsEnabled = !playtestRunning && (eligible || ShaderLive.IsChecked == true);
        System.Windows.Controls.ToolTipService.SetShowOnDisabled(ShaderLive, true);
        if (pipeline) ShaderPlayGuide.Text = T(
            "F5 gebruikt een tijdelijk profiel. Controleer de rechten. Kies vóór F5 eventueel Live GLSL voor shaders, stappen, kleurentabel en lampen. Herstart voor een andere intensiteit.",
            "F5 uses a temporary profile. Review permissions. Choose Live GLSL before F5 for shaders, passes, the colour table and lights. Restart for a new intensity.");
        ShaderLive.ToolTip = !eligible ? ShaderStarterWarning : pipeline ? T(
            "Voor één test. Toepassen controleert de drie shaders en pipeline.json samen. Pakket herstelt de goedgekeurde versie.",
            "For one test. Apply checks the three shaders and pipeline.json together. Package restores the approved version.")
            : T("Voor één test. Stuur na controle alleen de GLSL-bronnen. Bij intensiteit of C++ is een nieuwe test nodig.",
            "For one test. Send only checked GLSL sources. Intensity and C++ changes need a new test.");
        bool linked = shaderLink is { IsClosed: false };
        ShaderLivePanel.Visibility = linked ? Visibility.Visible : Visibility.Collapsed;
        ShaderSend.Content = T("Toepassen", "Apply");
        ShaderRestore.Content = T("Pakket", "Package");
        ShaderRestore.ToolTip = T("Keer terug naar het goedgekeurde pakket.", "Go back to the approved package.");
        ShaderSend.IsEnabled = linked && shaderCheck == null && !replayRequested && shaderLink!.Confirmed;
        ShaderRestore.IsEnabled = linked && shaderLink!.Selected != GuestShaders.Effect;
        ShaderBackend.ToolTip = T("Alleen voor deze speltest. Auto behoudt de bestaande keuze.",
            "Only for this playtest. Auto keeps the existing selection.");
        bool live = activePlayWindow is { } game && !game.Stop.IsCancellationRequested;
        ShaderPlayButton.Content = live ? T("Live game", "Live Game") : ShortcutKey("playtest");
        string active = testedShaderLook switch { "off" => T("Uit", "Off"), "studio-look" => "Studio Look", _ => testedShaderLook ?? "" };
        string label = live ? T("Spel", "Game") : T("Laatste test", "Last test");
        ShaderGameState.Foreground = ShaderBrush(shaderRejected ? "Failure" : testedShaderBackend == null ? "Muted" : "Good");
        ShaderGameState.Text = !shaderStarted ? T("Nog geen speltest.", "No game test yet.") :
            shaderRejected ? T("De game wees de shader af. Zie het logboek.", "Game rejected the shader. See the log.") :
            testedShaderBackend != null ? $"{label} · {testedShaderBackend} · {active}" :
            live ? T("Wachten op de renderer…", "Waiting for renderer…") :
                T("Geen toepassing bevestigd.", "No shader application confirmed.");
        RefreshShaderStage(eligible);
    }
}
