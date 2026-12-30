using System.IO;
using System.Text;
using System.Text.Json.Nodes;
using System.Windows;
using System.Windows.Controls;

namespace SlySdk.Native;

public partial class MainWindow
{
    // Construct the fixture here. No imported C++, source directory or .cube path.
    private static string LivePipelineExample(string previous)
    {
        var data = GuestShaderPipeline.Parse(previous);
        var cube = GuestShaderLut.Parse(Encoding.ASCII.GetBytes("LUT_3D_SIZE 2\n" +
            "0 0 0\n0 0 1\n1 0 0\n1 0 1\n0 1 0\n0 1 1\n1 1 0\n1 1 1\n"));
        data["lut"] = cube.Hex;
        data["params"]![GuestShaderLut.MixKey] = .7;
        if (!PassIds(data).Contains("grade")) data["passes"]!.AsArray().Add("grade");
        if (data["points"] == null) data["points"] = new JsonArray();
        data["points"]!.AsArray().Add(new JsonArray(56, 3, 6880, 4796, 370, 460, 92, 161, 255, 75));
        return GuestShaderPipeline.Encode(data);
    }

    private static void SmokeLiveV2Files()
    {
        var original = GuestShaders.Starter("Luna Notte", "SlyForge");
        string initial = GuestShaderPipeline.Defaults;
        string revised = LivePipelineExample(initial);
        original.SetText(GuestShaders.Pipeline, initial);
        var next = original.Snapshot();
        next.SetText(GuestShaders.Pipeline, revised);
        string first = ShaderLiveSource.Hash(initial), second = ShaderLiveSource.Hash(revised);
        using var lifetime = new CancellationTokenSource();
        var session = Directory.CreateTempSubdirectory("sly-sdk-playtest-");
        try
        {
            string mods = session.CreateSubdirectory(Path.Combine("Profile", "Mods")).FullName;
            string config = Path.Combine(Directory.CreateDirectory(Path.Combine(mods, ".slyforge")).FullName, "shader-engine.json");
            string choice = "{\"selected\":\"studio-look\",\"watch\":false,\"paths\":0}";
            File.WriteAllText(config, choice);
            var link = new ShaderPlaySession(session, mods, original, lifetime.Token);
            void Reject(ProjectArchive p)
            {
                string before = File.ReadAllText(config);
                try { link.Apply(p); }
                catch (InvalidOperationException) when (File.ReadAllText(config) == before) { return; }
                throw new InvalidDataException("Unexpected change to the private selection.");
            }
            Reject(next);
            if (link.Confirm("studio-live-1", first) || link.Confirm(GuestShaders.Effect, second) ||
                !link.Confirm(GuestShaders.Effect, first))
                throw new InvalidDataException("Initial pipeline confirmation.");
            var different = next.Snapshot();
            different.SetText(GuestWorkspace.CppMain, "// unrelated entry point\n");
            Reject(different);
            different = next.Snapshot();
            different.SetText("src/other.cpp", "// additional file\n");
            Reject(different);
            different = next.Snapshot();
            different.Entries.Remove(GuestShaders.Pipeline);
            Reject(different);
            different = next.Snapshot();
            different.SetText(GuestWorkspace.Manifest, next.ReadText(GuestWorkspace.Manifest) + " ");
            Reject(different);
            different = next.Snapshot();
            different.SetText(GuestWorkspace.Manifest, next.ReadText(GuestWorkspace.Manifest).Replace("world.read", "world.write"));
            if (ShaderLiveSource.Allowed(different)) throw new InvalidDataException("Different permissions allowed.");
            different = next.Snapshot();
            different.SetText(GuestShaders.Pipeline, "{}");
            try { link.Apply(different); throw new InvalidOperationException("Bad pipeline staged."); }
            catch (InvalidDataException) { }
            if (File.ReadAllText(config) != choice) throw new InvalidDataException("Rejected update changed selection.");
            link.Apply(next);
            string folder = Path.Combine(mods, "ShaderPacks", "studio-live-1");
            if (link.Selected != "studio-live-1" || link.Confirmed ||
                Directory.GetFileSystemEntries(folder).Length != 4 ||
                GuestShaders.Read(next).Any(pair => !Encoding.UTF8.GetBytes(pair.Value)
                    .SequenceEqual(File.ReadAllBytes(Path.Combine(folder, pair.Key)))) ||
                link.Confirm(link.Selected, first) || !link.Confirm(link.Selected, second))
                throw new InvalidDataException("The selected v2 files or fingerprint differ.");
            link.Restore();
            if (link.Confirmed || File.ReadAllText(config) != choice || link.Confirm("studio-live-1", second) ||
                !link.Confirm(link.Selected, first) || original.ReadText(GuestShaders.Pipeline) != initial)
                throw new InvalidDataException("Failed to restore the approved package.");
            lifetime.Cancel();
            try { link.Apply(next); throw new InvalidDataException("Expired session accepted."); }
            catch (OperationCanceledException) { }
        }
        finally { SafeHousePlaytest.RemoveSession(session); }
        if (Directory.Exists(session.FullName)) throw new InvalidDataException("Temporary v2 profile was left over.");
    }

    private string? liveOriginal, liveEdited;

    // Fingerprints are reported after activation by the paired v2 renderer.
    // Wait for the requested private capture before changing its initial look.
    private void AdvanceLivePipeline()
    {
        if (project == null || replayRequested || !ShaderSend.IsEnabled ||
            shaderLink is not { Confirmed: true, Pipeline: true } link || testedShaderLook != link.Selected) return;
        if (shaderLiveStep == 0 && link.Selected == GuestShaders.Effect)
        {
            shaderLiveStep = 1;
            liveOriginal = project.ReadText(GuestShaders.Pipeline);
            liveEdited = LivePipelineExample(liveOriginal);
            ChangeShader((GuestShaders.Pipeline, liveEdited));
            ShaderSend.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
        }
        else if (shaderLiveStep == 1 && link.Selected == "studio-live-1")
        {
            shaderLiveStep = 2;
            shaderFields["radius"].Slider.Value = 5;
            ShaderSend.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
        }
        else if (shaderLiveStep == 2 && link.Selected == "studio-live-2" && ShaderRestore.IsEnabled)
        {
            shaderLiveStep = 3;
            ShaderRestore.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
        }
        else if (shaderLiveStep == 3 && link.Selected == GuestShaders.Effect)
        {
            shaderLiveStep = 4;
            shaderFields["radius"].Slider.Value = 4;
            ChangeShader((GuestShaders.Pipeline, liveOriginal!));
        }
    }

    private void VerifyLivePipeline(string output, string[] trace, string backend)
    {
        if (shaderLiveStep != 4 || liveOriginal == null || liveEdited == null || liveOriginal == liveEdited ||
            project?.ReadText(GuestShaders.Pipeline) != liveOriginal || shaderFields["radius"].Slider.Value != 4 ||
            shaderLink != null || ShaderLive.IsChecked == true)
            throw new InvalidDataException($"Live v2 proof stopped at {shaderLiveStep}. " + ShaderLinkState.Text);
        int start = 0;
        var evidence = new List<string>();
        foreach (var (id, text) in new[] { (GuestShaders.Effect, liveOriginal), ("studio-live-1", liveEdited),
            ("studio-live-2", liveEdited), (GuestShaders.Effect, liveOriginal) })
        {
            string applied = $"shader-engine: applied {id} ({backend})";
            string active = $"studio-v2: active id={id} pipelineSha256={ShaderLiveSource.Hash(text)}";
            int chosen = Array.FindIndex(trace, start, s => s.StartsWith(applied, StringComparison.Ordinal));
            int seen = chosen < 0 ? -1 : Array.IndexOf(trace, active, chosen + 1);
            if (seen < 0) throw new InvalidDataException("Missing pipeline confirmation for " + id);
            evidence.Add(trace[chosen]);
            evidence.Add(trace[seen]);
            start = seen + 1;
        }
        File.WriteAllLines(Path.Combine(output, "shader-live-v2.txt"), evidence);
    }
}
