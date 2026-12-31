using System.IO;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Threading;

namespace SlySdk.Native;

public partial class MainWindow
{
    // Use only the bundled, unmodified guest entry point in a new temporary profile.
    private async Task SmokeShaderStage(string output, string[] arguments)
    {
        if (!IsSmokeTest() || Directory.EnumerateFileSystemEntries(output).Any())
            throw new InvalidOperationException("Use an empty evidence directory.");
        string report = Path.Combine(output, "stage.txt");
        void Check(bool success, string name)
        {
            if (!success) throw new InvalidDataException(name + " · " + StageMessage.Text + " · " + StageStatus.Text);
            File.AppendAllText(report, name + Environment.NewLine);
        }
        void Hit(Button b)
        {
            Check(b.IsEnabled && b.IsVisible && b.ActualWidth > 0, "button " + b.Name);
            b.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
        }
        bool usa = arguments.Contains("--usa");
        var game = installedGames.Single(item => item.Region == (usa ? "USA" : "Europe")) with { SettingsPath = null };
        var runtime = SafeHouseInstallations.GuestRuntime(game).RuntimePath ?? throw new InvalidOperationException(MissingPlaytestRuntime);
        SafeHousePlaytest.RequireBundledRuntime(runtime, "GuestRuntime");
        UseInstallation(game);
        Run(usa ? "language-en" : "language-nl");
        var weather = arguments.Contains("--shader-host");
        var sample = weather ? ReadShaderSample(ShaderSample("Venice Weather") ??
            throw new FileNotFoundException("Venice Weather")) : GuestShaders.Starter("Shader stage", "Studio QA");
        if (!weather) sample.SetText(GuestShaders.Pipeline, GuestShaderPipeline.Defaults);
        Open(GuestWorkspace.CreateRecovered(sample, Path.Combine(output, "project", "Stage.slyn")));
        Width = 1360;
        Height = 820;
        await Dispatcher.InvokeAsync(UpdateLayout, DispatcherPriority.ApplicationIdle);
        Check(ShaderEditing && ShaderStage.IsVisible && !ShaderPreview.IsVisible && !CodeEditor.IsVisible &&
            !ShaderGame.IsPlaying && StageIdle.IsVisible && ShaderExplorerOnly, "Visual first, no mock or automatic launch");
        Check(!StageBrowse.IsVisible && StageWorld.IsVisible && StageShot.IsVisible, "configured camera controls");
        if (weather)
        {
            Check(StageLens.IsVisible && StageLens.IsChecked == true, "lens option");
            var before = project!.ReadText(GuestShaders.Fragment);
            StageLens.RaiseEvent(new RoutedEventArgs(CheckBox.ClickEvent));
            Check(StageLens.IsChecked == false && project.ReadText(GuestShaders.Fragment).StartsWith(LensOff, StringComparison.Ordinal), "dry lens");
            StageLens.RaiseEvent(new RoutedEventArgs(CheckBox.ClickEvent));
            Check(StageLens.IsChecked == true && project.ReadText(GuestShaders.Fragment)==before, "restore weather source");
        }
        else Check(!StageLens.IsVisible, "no lens option without a weather source");
        CaptureValueForm(this,output,"stage-ready.png");
        var levels = StageWorld.Items.Cast<StageLocation>().ToArray();
        Check(levels.Length == game.Worlds.Count(LevelCatalog.Playable), "all playable worlds");
        StageWorld.SelectedItem = levels.Single(w => w.World.Code == "v_ext");
        StageShot.SelectedIndex = StageShot.Items.Count - 1;
        StagePosition.Text = "1,2,3,4,NaN";
        Check(!StageStart.IsEnabled, "invalid camera disables Start");
        StagePosition.Text = "3774,3220,917,105,-4";
        StageWorld.SelectedItem = levels.Single(w => w.World.Code == "v_canal");
        Check(StageCameraValue == "600,-1800,163,-84,-5", "canal preset");
        StageWorld.SelectedItem = levels.Single(w => w.World.Code == "v_ext");
        Check(StagePosition.IsVisible && StageCameraValue == "3774,3220,917,105,-4", "custom camera remembered per level");
        StageShot.SelectedIndex = 0;
        Hit(StagePicture);
        Check(ShaderPreview.IsVisible && !StageStart.IsVisible, "still frame opt-in");
        Hit(StagePicture);
        Hit(ShaderCodeButton);
        Check(CodeEditor.IsVisible && !ShaderStage.IsVisible, "code");
        Hit(ShaderPreviewButton);
        await Dispatcher.InvokeAsync(UpdateLayout, DispatcherPriority.ApplicationIdle);
        ShaderBackend.SelectedIndex = usa ? 2 : 1;
        FreeRoamMenu.IsChecked = true;
        Check(ShaderLiveSource.Allowed(project) && StageStart.IsEnabled && await CheckShaderSources(), "approved starter and valid GLSL");
        var playback = RunShaderStage(output);
        async Task Until(Func<bool> ready, string condition, bool readyDuringLaunch = false)
        {
            var end = DateTime.UtcNow.AddSeconds(readyDuringLaunch ? 240 : 70);
            while (!ready() && !playback.IsCompleted && DateTime.UtcNow < end) await Task.Delay(60);
            if (playback.IsFaulted) await playback;
            Check(ready(), condition);
        }
        try
        {
            await Until(() => ShaderGame.Attached && ShaderGame.View != 0 && ShaderGame.IsVisible &&
                shaderLink is {Confirmed:true, Pipeline:true} && ShaderGame.IsPlaying, "embedded renderer confirmed", readyDuringLaunch: true);
            await Dispatcher.InvokeAsync(UpdateLayout, DispatcherPriority.ApplicationIdle);
            Check(StageAuto.IsChecked == true && StageStart.IsEnabled && !StageWorld.IsEnabled, "live controls");
            Hit(StageDusk);
            await Until(() => shaderLink is {Confirmed:true, Selected:"studio-live-1"} && testedShaderLook=="studio-live-1",
                "renderer applied dusk");
            Hit(StageRevert);
            await Until(() => shaderLink is {Confirmed:true, Selected:GuestShaders.Effect} && testedShaderLook==GuestShaders.Effect,
                "renderer restored package");
            Hit(StageStart);
        }
        finally
        {
            if (ShaderGame.IsPlaying && !ShaderGame.Stopping) ShaderGame.RequestStop();
            await playback;
        }
        var args = File.ReadAllLines(Path.Combine(output,"arguments.txt"));
        string Value(string key) => Array.IndexOf(args,key) is var i && i>=0 ? args[i+1] : throw new InvalidDataException(key);
        Check(!ShaderGame.IsPlaying && !stageLaunch && shaderLink==null && !stageUpdates.IsEnabled &&
            !Directory.Exists(Value("--user-dir")) && Value("--world")=="3" && Value("--camera")=="3774,3220,917,105,-4" &&
            Value("--renderer")== (usa ? "vulkan" : "opengl"), "isolated session cleaned up");
    }
}
