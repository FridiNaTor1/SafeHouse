using System.Diagnostics;
using System.IO;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Threading;
using Result = SlySdk.Native.ShaderRayProbe.Result;

namespace SlySdk.Native;

public partial class MainWindow
{
    private static void SetRayFixture(ProjectArchive sample)
    {
        var plan = GuestShaderPipeline.Parse(GuestShaderPipeline.Defaults);
        plan["technique"] = "hybrid";
        plan["passes"]!.AsArray().Add("world");
        sample.SetText(GuestShaders.Pipeline, GuestShaderPipeline.Encode(plan));
    }

    private static void RayAssert(bool condition, string item)
    {
        if (!condition) throw new InvalidDataException("Vulkan · " + item);
    }

    private async Task RunRayButton()
    {
        RayAssert(ShaderRayProbeButton.IsEnabled && ShaderRayChoice.Visibility == Visibility.Collapsed, "initial gate");
        ShaderRayProbeButton.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
        await rayTask;
        RayAssert(rayCheck == null && ShaderBackend.IsEnabled, "cleanup");
    }

    private void CheckRayOptIn()
    {
        RayAssert(rayTest == Result.Passed && ShaderRayChoice.Visibility == Visibility.Visible &&
            ShaderRayChoice.IsEnabled && ShaderRayChoice.IsChecked == false, "explicit opt-in");
        ShaderRayChoice.IsChecked = true;
        ShaderRayChoice.RaiseEvent(new RoutedEventArgs(CheckBox.ClickEvent));
        RayAssert(rayChoice?.Wanted == true, "F5 preference");
    }

    private async Task SmokeRayActivation(string output)
    {
        if (!IsSmokeTest()) throw new InvalidOperationException();
        await RunRayButton();
        File.WriteAllText(Path.Combine(output, "vulkan-test.txt"), rayTest.ToString());
        CheckRayOptIn();
    }

    private void VerifyRayGame(string output, string[] trace)
    {
        string[] lines = trace.Where(s => s.StartsWith(ShaderRayReport.Live, StringComparison.Ordinal)).ToArray();
        var reports = lines.Select(s => ShaderRayReport.Read(s, ShaderRayReport.Live)).ToArray();
        RayAssert(rayTried && !rayRunning && reports.Length > 0 && reports.All(r => r != null) &&
            reports.Any(r => r!.Bound) && reports.All(r => r!.Bound || r.NoScene), "F5 ray queries");
        File.WriteAllLines(Path.Combine(output, "shader-ray-f5.txt"), lines);
    }

    private async Task SmokeShaderRay(string output, string[] options)
    {
        if (!IsSmokeTest()) throw new InvalidOperationException();
        bool hold = options.Contains("--expect-driver-hold");
        bool probe = hold || options.Contains("--probe");
        output = Path.GetFullPath(output);
        const string prefix = ShaderRayReport.Fixture;
        const string bound = """{"triangles":6,"state":"bound","active":true,"softwareDraws":0,"queryDraws":1}""";
        const string software = """{"active":false,"state":"pipeline","queryDraws":0,"softwareDraws":1,"triangles":0}""";
        const string empty = """{"state":"no-scene","active":false,"queryDraws":0,"softwareDraws":0,"triangles":0}""";
        Result Check(string first, string second = bound, bool changed = true) => ShaderRayProbe.Validate(
            ["shader-engine: applied studio-look (Vulkan)", prefix + first, prefix + second, "studio-test: passed"], () => changed);
        RayAssert(Check(bound) == Result.Passed && Check(bound, changed: false) == Result.Image, "distinct room images");
        RayAssert(Check(software) == Result.Fallback && Check(empty) == Result.Empty &&
            Check(software.Replace("pipeline","unsupported")) == Result.Unsupported, "fallback classification");
        var skip = prefix + software.Replace("pipeline","unsupported");
        string[] guarded = ["shader-engine: applied studio-look (Vulkan)",skip,skip,
            "Vulkan post ray query: using software BVH (driver hold)","studio-test: passed"];
        RayAssert(ShaderRayProbe.Validate(guarded, () => true) == Result.DriverHold &&
            ShaderRayProbe.Validate([..guarded,"Vulkan: the GPU device was lost"], () => true) == Result.Failed,
            "hold faulty driver, reject stale success");
        RayAssert(Check("invalid") == Result.Invalid && Check(bound.Replace("6", "-6")) == Result.Invalid &&
            Check(bound.Replace("{", "{\"active\":false,")) == Result.Invalid &&
            Check(bound.Replace("\"queryDraws\":1", "\"queryDraws\":0")) != Result.Passed &&
            Check(bound.Replace("\"softwareDraws\":0", "\"softwareDraws\":1")) != Result.Passed &&
            Check(bound.Replace("6", "0")) != Result.Passed &&
            ShaderRayProbe.Validate(["studio-test: passed"], () => true) == Result.Unconfirmed, "reject ambiguous, missing or stale reports");
        _ = GuestShaderPipeline.Parse(ShaderRayProbe.Graph);
        var temp = Directory.CreateTempSubdirectory("sly-sdk-playtest-");
        try
        {
            var start = ShaderRayProbe.Prepare(temp);
            RayAssert(start.ArgumentList.Contains("--studio-selftest") && !start.ArgumentList.Contains("--data-dir") &&
                start.Environment[ShaderRayProbe.Key] == "1" &&
                !start.Environment.ContainsKey("SLY3_MOD_PACKAGE") &&
                File.ReadAllText(Path.Combine(temp.FullName, "pipeline.json")) == ShaderRayProbe.Graph &&
                Directory.GetFiles(temp.FullName).Length == 5, "isolated fixture");
            using var cancel = new CancellationTokenSource();
            cancel.Cancel();
            RayAssert(await ShaderRayProbe.Run(cancel.Token) == Result.Cancelled, "cancel before launch");
            var guid = Guid.NewGuid().ToString("D");
            var path = Path.Combine(output, "mock.slyn");
            var preference = new ShaderRayPreference(temp.FullName, path, guid);
            preference.Set(true);
            RayAssert(!preference.Temporary && new ShaderRayPreference(temp.FullName, path, guid).Wanted &&
                !new ShaderRayPreference(temp.FullName, path + ".copy", guid).Wanted &&
                !new ShaderRayPreference(temp.FullName, path, Guid.NewGuid().ToString("D")).Wanted, "project-scoped opt-in");
            preference.Set(false);
            RayAssert(!new ShaderRayPreference(temp.FullName, path, guid).Wanted, "opt-out");
        }
        finally { SafeHousePlaytest.RemoveSession(temp); }
        RayAssert(!Directory.Exists(temp.FullName), "private cleanup");

        var v1 = GuestShaders.Starter("Ray test", "SlyForge");
        Open(GuestWorkspace.CreateRecovered(v1, Path.Combine(output, "v1", "Studio.slyn")));
        RayAssert(ShaderRayPanel.Visibility == Visibility.Collapsed && !RayWorld(v1), "v1 unchanged");
        var sample = v1.Snapshot();
        SetRayFixture(sample);
        var path2 = GuestWorkspace.CreateRecovered(sample, Path.Combine(output, "v2", "Studio.slyn"));
        Open(path2);
        LoadShaderExample("luna-notte");
        var original = ProjectArchive.FileHash(path2);
        var originalText = project!.ReadText(GuestShaders.Pipeline);
        OpenPipelineSource(PipelineFile, new RoutedEventArgs());
        shaderView = ShaderView.Code;
        LayoutShaderView(true);
        PipelinePanel.IsExpanded = false;
        ShaderBackend.SelectedIndex = 1;
        RayAssert(!ShaderRayProbeButton.IsEnabled && ShaderRayChoice.Visibility == Visibility.Collapsed &&
            RayWorld(project), "OpenGL unavailable");
        ShaderBackend.SelectedIndex = 2;
        if (probe)
        {
            await RunRayButton();
            if (rayTest == Result.Passed) CheckRayOptIn();
            else RayAssert(ShaderRayChoice.Visibility == Visibility.Collapsed, "blocked on unsupported device");
        }
        foreach (var language in new[] { "nl", "en" })
        {
            Run("language-" + language);
            FontSize = language == "nl" ? 16 : 13;
            Width = language == "nl" ? MinWidth : 1440;
            Height = language == "nl" ? MinHeight : 910;
            await Dispatcher.Yield(DispatcherPriority.ApplicationIdle);
            ShaderRayPanel.BringIntoView();
            UpdateLayout();
            RayAssert(ShaderRayPanel.IsVisible && ShaderRayStatus.ActualWidth >= 100 &&
                ShaderRayStatus.ActualHeight + 1 >= ShaderRayStatus.DesiredSize.Height, "ray inspector fit");
            CaptureValueForm(this, output, $"ray-{language}.png");
        }
        var actual = rayTest;
        ShaderBackend.SelectedIndex = 1;
        RayAssert(!ShaderRayChoice.IsEnabled, "OpenGL gate after probe");
        ShaderBackend.SelectedIndex = 2;
        RayAssert(project!.ReadText(GuestShaders.Pipeline) == originalText && ProjectArchive.FileHash(path2) == original,
            "project untouched");
        Open(path2);
        RayAssert(rayTest == Result.Untested && ShaderRayChoice.Visibility == Visibility.Collapsed, "reopen needs fresh proof");
        File.WriteAllText(Path.Combine(output, "shader-ray-checks.txt"),
            $"Offline checks passed. Vulkan probe requested = {probe}. Result = {actual}.");
        if (probe) RayAssert(actual == (hold ? Result.DriverHold : Result.Passed), "probe result " + actual);
    }
}
