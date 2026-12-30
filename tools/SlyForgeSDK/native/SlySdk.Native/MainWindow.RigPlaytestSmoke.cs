using System.IO;
using System.IO.Compression;
using System.Text.Json;
using System.Windows;

namespace SlySdk.Native;

public partial class MainWindow
{
    private async Task SmokeRigPlaytest(string output, string modelPath, string edition)
    {
        Width = 1280;
        Height = 720;
        Run(edition == "Europe" ? "language-en" : "language-nl");
        var game = installedGames.Single(item => item.Region == edition);
        UseInstallation(game);
        CreateModProject("Outback Survey Jetpack", "SlyForge", ModKinds().Single(template => template.Id == "gadgets"),
            includeHelloWorld: true);
        SeedJetpackExample(project!);
        var source = await File.ReadAllBytesAsync(modelPath);
        bool animated = GltfRig.Read(new MemoryStream(source)) is { Clips.Length: > 0 };
        var asset = animated ? "assets/models/Animated.glb" : "assets/models/Doberman-Guard-edit.glb";
        project!.Entries[asset] = source;
        Show("assets");
        AssetSource.SelectedIndex = 0;
        AssetTiles.SelectedItem = AssetTiles.Items.Cast<BrowserItem>().Single(item => item.Value == asset);
        OpenRigWorkspace(animate: animated);
        if (animated)
        {
            int index = Array.IndexOf(rigPreview!.Clips, "PAL_Sly_ASEG307");
            SelectRigClipOrdinal(index);
            var clip = rigAnimationClip ?? throw new InvalidOperationException("Missing run clip.");
            RigScrub.Value = clip.Duration * .35;
            var expected = rigAnimationPose!.Positions.SelectMany(p => p).ToArray();
            var frozen = CurrentPoseModel(source);
            var actual = GltfModels.Read(frozen).SelectMany(p => p.Geometry.Positions).ToArray();
            if (actual.Length != expected.Length || actual.Zip(expected).Any(p => (p.First - p.Second).Length > .0001))
                throw new InvalidOperationException("Frame capture changed the skinned mesh.");
            await Capture(Path.Combine(output, "rig.png"));
            await CheckLaunch("frame", true);
            if (!ReferenceEquals(project.Entries[asset], source) || HasPlayerModelEdit)
                throw new InvalidOperationException("Frame preview changed the project.");
            File.WriteAllText(Path.Combine(output, "rig-frame-pass.txt"), $"PASS {clip.Name} {RigScrub.Value} {expected.Length} vertices");
            return;
        }
        if (rigPreview is not { Skins: 2, Joints.Length: 60 } rig || ActiveRigPose?.Value != asset)
            throw new InvalidOperationException("The selected two-skin project rig is missing.");
        var joint = rig.Joints.Single(j => j.Label.EndsWith("_XF_25", StringComparison.Ordinal));
        RigJoints.SelectedItem = joint;

        await CheckLaunch("before", true);
        RigX.Text = Format(joint.LocalPosition.X + .5);
        RigY.Text = Format(joint.LocalPosition.Y + .35);
        ApplyRigJoint();
        if (ActiveRigPose?.Value != asset || !RigLinkPose.IsVisible || !GameToolbarButton.IsEnabled
            || !ModTestWorldButton.IsEnabled || DescribePlaytestAction().Original)
            throw new InvalidOperationException("The edited rig lost its test target.");
        await Capture(Path.Combine(output, "rig.png"));
        await CheckLaunch("after", true);
        if (File.ReadAllBytes(Path.Combine(output, "before", "flight.png")).AsSpan()
            .SequenceEqual(File.ReadAllBytes(Path.Combine(output, "after", "flight.png"))))
            throw new InvalidOperationException("Changing the joint did not change the rendered frame.");
        await CheckLaunch("level", false);
        if (HasPlayerModelEdit || project.Entries[asset].AsSpan().SequenceEqual(source))
            throw new InvalidOperationException("A preview modified the player binding or discarded the edit.");
        RigFlag.IsChecked = false;
        ShowRigLines(this, new RoutedEventArgs());
        if (ActiveRigPose is not null || RigLinkPose.IsVisible)
            throw new InvalidOperationException("Skeleton off did not restore ordinary playtest.");
        Show("overview");
        var definition = new SafeHousePlayerModelMod.Definition("guard", "Guard", asset, AuthoredPose: true);
        SafeHousePlayerModelMod.Save(project, definition, project.Entries[asset]);
        var file = Path.Combine(output, "Guard.slyn");
        WriteProject(file, false);
        Open(file);
        if (SafeHousePlayerModelMod.Read(project!) != definition) throw new InvalidOperationException("Lost pose binding.");
        var plan = GetJetpackBuildPlan(project!, game);
        var package = Path.Combine(output, "Guard.sly3mod");
        var session = Directory.CreateTempSubdirectory("sly-sdk-pose-");
        try { await BuildJetpackPackage(plan, package, session); }
        finally { SafeHousePlaytest.RemoveSession(session); }
        using var zip = ZipFile.OpenRead(package);
        using var selector = zip.GetEntry("files/PlayerModels/sly.json")!.Open();
        using var metadata = JsonDocument.Parse(selector);
        if (metadata.RootElement.GetProperty("pose").GetString() != "authored"
            || zip.GetEntry("files/PlayerModels/guard.glb") == null || zip.GetEntry("scripts/main.lua") == null
            || !zip.Entries.Any(e => e.FullName.StartsWith("files/Gadgets/Definitions/", StringComparison.Ordinal)))
            throw new InvalidOperationException("Missing linked player, Lua or gadget.");
        await CheckLaunch("linked", true, "guard");
        if (!File.ReadAllBytes(Path.Combine(output, "after", "flight.png")).AsSpan()
            .SequenceEqual(File.ReadAllBytes(Path.Combine(output, "linked", "flight.png"))))
            throw new InvalidOperationException("Linked pose differs from the temporary preview.");
        File.WriteAllText(Path.Combine(output, "rig-playtest-pass.txt"), "PASS " + edition);

        async Task CheckLaunch(string name, bool floor, string id = "rig-preview")
        {
            var path = Directory.CreateDirectory(Path.Combine(output, name)).FullName;
            await PlaytestAsync(testWorld: floor, dependencyProof: path);
            if (!floor) VerifyFreeRoam(path);
            if (!File.ReadAllText(Path.Combine(path, "game.log")).Contains($"player variant: {id} authored pose applied", StringComparison.Ordinal))
                throw new InvalidOperationException("Runtime did not apply " + name);
        }
    }
}
