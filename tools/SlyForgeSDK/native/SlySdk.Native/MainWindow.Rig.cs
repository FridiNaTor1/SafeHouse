using System.IO;
using System.Security.Cryptography;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Media.Media3D;
using Microsoft.Win32;

namespace SlySdk.Native;

public partial class MainWindow
{
    private GltfRig.Rig? rigPreview;
    private BrowserItem? lastPoseTarget;

    private BrowserItem? ActiveRigPose => current == "assets" && !IsGuestProject && RigFlag.IsChecked == true
        && rigPreview is { Skins: > 0 } && rigAnimationError is null
        && AssetTiles.SelectedItem is BrowserItem { FromProject: true } item
        && item.Value.StartsWith("assets/models/", StringComparison.Ordinal)
        && project?.Entries.ContainsKey(item.Value) == true ? item : null;

    private byte[] CurrentPoseModel(byte[] model)
    {
        if (rigAnimationClip is not { } clip) return model;
        PauseRigPlayback();
        LogBuild(T($"Vast beeld · {clip.Name} · {RigScrub.Value:F3} s", $"Fixed frame · {clip.Name} · {RigScrub.Value:F3} s"));
        return GltfMaterialEdit.FreezeFrame(model, clip, RigScrub.Value);
    }

    private ProjectArchive PosePreview(ProjectArchive source, BrowserItem item)
    {
        var copy = source.Snapshot();
        var name = System.Text.Encoding.UTF8.GetByteCount(item.Label) is > 0 and <= 96 ? item.Label : "Rig preview";
        SafeHousePlayerModelMod.Save(copy, new("rig-preview", name, item.Value, AuthoredPose: true), CurrentPoseModel(copy.Entries[item.Value]));
        LogBuild(T($"Tijdelijke vaste pose · {item.Label} · zonder animatie", $"Temporary fixed pose · {item.Label} · no animation"));
        return copy;
    }

    private void RefreshPoseTarget()
    {
        var target = ActiveRigPose;
        RigLinkPose.Content = rigAnimationClip is null ? T("Pose koppelen aan mod…", "Link pose to mod…")
            : T("Frame als pose koppelen…", "Link frame as pose…");
        RigLinkPose.Visibility = target is null ? Visibility.Collapsed : Visibility.Visible;
        if (ReferenceEquals(target, lastPoseTarget)) return;
        lastPoseTarget = target;
        UpdatePlaytestControls();
    }

    private void ReadRigPreview(BrowserItem item, IReadOnlyList<GltfModels.Part> parts)
    {
        CancelLevelClips();
        rigPreview = null;
        if (!IsPalObj(item))
        {
            using var source = item.FromProject
                ? (Stream)new MemoryStream(project!.Entries[item.Value], writable: false) : File.OpenRead(item.Value);
            var weightedJoints = parts.All(part => part.WeightedJoints is not null)
                ? parts.SelectMany(part => part.WeightedJoints!) : null;
            try { rigPreview = GltfRig.Read(source, weightedJoints); }
            catch (Exception issue) when (issue is IOException or System.Text.Json.JsonException
                or ArgumentException or InvalidOperationException or IndexOutOfRangeException)
            {
                Log(issue.Message, true);
            }
        }
        if (!BeginLevelClips(item) && rigPreview is null && item.CatalogTarget is not null)
        {
            InspectorDetails.Text += T(" · Statische pose", " · Static pose");
            InspectorDetails.ToolTip = T("Dit model bevat geen skelet voor de animatie-editor. Importeer een GLB met een skelet en clips.",
                "This model lacks a skeleton for the animation editor. Import a skinned GLB with clips.");
        }
        SetRigTimelineSource(rigPreview is { Clips.Length: > 0 } ? item : null);
        UpdateRigPanel();
    }

    private void UpdateRigPanel()
    {
        var rig = current == "assets" ? rigPreview : null;
        RigFlag.Content = RigTitle.Text = T("Skelet", "Skeleton");
        RigFlag.Visibility = rig is null ? Visibility.Collapsed : Visibility.Visible;
        RigControlsFlag.Content = T("Rigbesturing", "Rig controls");
        RigControlsFlag.ToolTip = T("Toon ook besturingsbotten die geen zichtbare mesh vervormen.",
            "Also show control joints outside the visible mesh’s deformation chains.");
        RigControlsFlag.Visibility = rig is { DeformerChain: { } chain } && chain.Count < rig.Joints.Length
            ? Visibility.Visible : Visibility.Collapsed;
        RigPanel.Visibility = rig is null ? Visibility.Collapsed : Visibility.Visible;
        RigInfo.Text = rig is null ? "" : T($"{rig.Joints.Length} joints · {rig.Skins} skins · {rig.Clips.Length} clips",
            $"{rig.Joints.Length} joints · {rig.Skins} skins · {rig.Clips.Length} clips");
        if (rig is { Clips.Length: 0 })
            RigInfo.Text += T("\nAlleen de ruststand is beschikbaar.", "\nOnly the bind pose is available.");
        UpdateRigTimelineLabels();
        RigMoveLabel.Text = T("Lokale botpositie · X / Y / Z", "Local joint position · X / Y / Z");
        RigSaveJoint.Content = T("Pas botpositie toe", "Apply joint position");
        RigLinkPose.ToolTip = T("Gebruik deze vaste pose ook buiten de skeleteditor en in de export.",
            "Include this fixed pose outside the skeleton editor and in the exported mod.");
        RigExportButton.Content = T("Exporteer model als GLB…", "Export model as GLB…");
        RigJoints.ItemsSource = rig?.Joints;
        ShowSelectedJoint();
        ShowRigLines(this, new RoutedEventArgs());
        UpdateEditorFocusButton();
        RefreshAnimationWorkspaceLayout();
    }

    private void ShowRigLines(object sender, RoutedEventArgs e)
    {
        var points = new Point3DCollection();
        var rig = current == "assets" ? rigPreview : null;
        RigControlsFlag.IsEnabled = RigFlag.IsChecked == true;
        if (rig is not null && RigFlag.IsChecked == true)
            foreach (var joint in rig.Joints)
                if (ShowParentLink(joint) && RigJointParentPosition(joint) is { } parent && parent != RigJointPosition(joint))
                {
                    points.Add(parent);
                    points.Add(RigJointPosition(joint));
                }
        points.Freeze();
        RigLines.Points = points;
        var selection = new Point3DCollection();
        if (current == "assets" && RigFlag.IsChecked == true && RigJoints.SelectedItem is GltfRig.Joint selected)
        {
            var position = RigJointPosition(selected);
            const double radius = .045;
            foreach (var axis in new[] { new Vector3D(radius, 0, 0), new Vector3D(0, radius, 0), new Vector3D(0, 0, radius) })
            {
                selection.Add(position - axis);
                selection.Add(position + axis);
            }
            if (ShowParentLink(selected) && RigJointParentPosition(selected) is { } parent && parent != position)
            {
                selection.Add(parent);
                selection.Add(position);
            }
        }
        selection.Freeze();
        RigSelectionLines.Points = selection;
        RefreshPoseTarget();
        RefreshJointMap();

        bool ShowParentLink(GltfRig.Joint joint) => RigControlsFlag.IsChecked == true
            || rig?.DeformerChain is not { } deformerChain || deformerChain.Contains(joint.Node);
    }

    private void SelectRigJoint(object sender, SelectionChangedEventArgs e)
    {
        if (RigJoints.SelectedItem is GltfRig.Joint) RigFlag.IsChecked = true;
        UpdateRigKeyTicks();
        ShowSelectedJoint();
        ShowRigLines(this, new RoutedEventArgs());
    }

    private void ShowSelectedJoint()
    {
        var selected = RigJoints.SelectedItem as GltfRig.Joint;
        RigMoveFields.IsEnabled = selected is not null && rigAnimationClip is null;
        RigMoveFields.Visibility = rigAnimationClip is null ? Visibility.Visible : Visibility.Collapsed;
        RefreshRigKeyEditor(selected);
        if (selected is null) return;
        RigX.Text = Format(selected.LocalPosition.X);
        RigY.Text = Format(selected.LocalPosition.Y);
        RigZ.Text = Format(selected.LocalPosition.Z);
    }

    private void ApplyRigJoint()
    {
        if (rigAnimationClip is not null) return;
        if (AssetTiles.SelectedItem is not BrowserItem model || RigJoints.SelectedItem is not GltfRig.Joint joint) return;
        var position = new Point3D(Number(RigX.Text), Number(RigY.Text), Number(RigZ.Text));
        if (!float.IsFinite((float)position.X) || !float.IsFinite((float)position.Y) || !float.IsFinite((float)position.Z))
            throw new InvalidDataException(T("Deze botpositie valt buiten het GLB-bereik.", "This joint position exceeds the GLB range."));
        var modifiedModel = GltfMaterialEdit.MoveJoint(CurrentRigData(model), joint.Node, position);
        StoreModelEdit(model, modifiedModel);
        RigFlag.IsChecked = true;
        RigJoints.SelectedItem = rigPreview?.Joints.FirstOrDefault(bone => bone.Node == joint.Node);
        RigJoints.ScrollIntoView(RigJoints.SelectedItem);
        ShowRigLines(this, new RoutedEventArgs());
        Log(T($"Botpositie opgeslagen in projectmodel · {joint.Label}", $"Joint position saved to project model · {joint.Label}"));
    }

    private void ExportRigModel()
    {
        if (AssetTiles.SelectedItem is not BrowserItem model) return;
        var picker = new SaveFileDialog { Filter = "Binary glTF|*.glb", DefaultExt = ".glb",
            CreateTestFile = false, OverwritePrompt = true, FileName = SafeName(model.Label) + ".glb" };
        if (picker.ShowDialog(this) != true) return;
        WriteRigModel(picker.FileName, model);
        Log(T($"GLB geëxporteerd · {picker.FileName}", $"GLB exported · {picker.FileName}"));
    }

    private void WriteRigModel(string file, BrowserItem model) =>
        AssetFileExport.Write(file, ".glb", stream => stream.Write(CurrentRigData(model)),
            T("Kies een nieuw .glb-bestand.", "Choose a new .glb file."));

    private async Task SmokeRig(string output)
    {
        Width = 1280;
        Height = 720;
        var pal = installedGames.FirstOrDefault(game => game.Region == "Europe")
            ?? throw new InvalidOperationException("The PAL installation is needed for the rig smoke check.");
        UseInstallation(pal);
        StartProject("Rig edit demonstration", "SlyForge SDK", false);
        Show("assets");
        Run("characters");
        await AwaitCharacterLibrary();
        var source = AssetTiles.Items.Cast<BrowserItem>().FirstOrDefault(model => model.Label == "Sly Cooper")
            ?? throw new InvalidOperationException("The local Sly Cooper asset is needed for the rig smoke check.");
        var originalHash = SHA256.HashData(File.ReadAllBytes(source.Value));
        AssetTiles.SelectedItem = source;
        if (rigPreview is not { Skins: > 0, Clips.Length: >= 2 } rig)
            throw new InvalidOperationException("The Sly preview did not expose its original skins and animation clips.");
        SmokeRigControls(rig);
        await SmokeRigClipGroups(output);
        await SmokeOriginalRigClips(output);
        var joint = rig.Joints.Single(joint => joint.Label.EndsWith("PAL_XF_73", StringComparison.Ordinal));
        RigJoints.SelectedItem = joint;
        if (!RigFlag.IsChecked.GetValueOrDefault() || RigSelectionLines.Points.Count < 6)
            throw new InvalidOperationException("Selecting a rig joint did not highlight it.");
        RigX.Text = Format(joint.LocalPosition.X + .25);
        ApplyRigJoint();
        if (AssetTiles.SelectedItem is not BrowserItem { FromProject: true } copy || rigPreview is not { } moved
            || Math.Abs(moved.Joints.Single(item => item.Node == joint.Node).LocalPosition.X - (joint.LocalPosition.X + .25)) > .002)
            throw new InvalidOperationException("The joint position was not persisted to a project GLB.");
        var saved = Path.Combine(output, "rig-edit.slyn");
        WriteProject(saved, false);
        Open(saved);
        if (!SHA256.HashData(File.ReadAllBytes(source.Value)).AsSpan().SequenceEqual(originalHash)
            || !project!.Entries.ContainsKey(copy.Value)) throw new InvalidOperationException("The original source or project roundtrip changed unexpectedly.");
        Show("assets");
        AssetSource.SelectedIndex = 0;
        AssetTiles.SelectedItem = AssetTiles.Items.Cast<BrowserItem>().Single(item => item.Value == copy.Value);
        RigJoints.SelectedItem = rigPreview?.Joints.FirstOrDefault(bone => bone.Node == joint.Node);
        await Capture(Path.Combine(output, "sly-cooper-rig-edit.png"));
        var reopenedOrdinal = Array.IndexOf(rigPreview?.Clips ?? [], "PAL_Sly_ASEG307");
        if (reopenedOrdinal < 0)
            throw new InvalidOperationException("The authored GLB lost the original clip after reopening.");
        SelectRigClipOrdinal(reopenedOrdinal);
        if (rigAnimationClip?.Name != "PAL_Sly_ASEG307" || rigAnimationPose is null)
            throw new InvalidOperationException("The authored GLB lost the original clip after reopening.");
        await SmokeAnimationKeyEdit(output, source, originalHash);
        File.WriteAllText(Path.Combine(output, "smoke-pass.txt"),
            "PASS · both original PAL clips · actual mesh skinning and joint motion · weighted skeleton and optional rig controls · playback, paused scrubbing and bind pose · position/rotation edit and restore · search and filter game and custom clips, front/side/back views, 3D joint picking, live pose preview, cancel and commit, retime, reject overlap, insert, delete, undo & redo · GLB and .slyn roundtrip · original glTF unchanged");
    }

    private void SmokeRigControls(GltfRig.Rig rig)
    {
        var control = rig.Joints.Single(joint => joint.Label.EndsWith("PAL_XF_8", StringComparison.Ordinal));
        RigJoints.SelectedItem = control;
        var weightedPoints = RigLines.Points.Count;
        if (!RigControlsFlag.IsVisible || weightedPoints == 0 || RigSelectionLines.Points.Count != 6)
            throw new InvalidOperationException("A selectable PAL control joint should not show its parent link by default.");
        RigControlsFlag.IsChecked = true;
        ShowRigLines(this, new RoutedEventArgs());
        if (RigLines.Points.Count <= weightedPoints || RigSelectionLines.Points.Count != 8)
            throw new InvalidOperationException("The PAL rig control toggle did not restore the full skeleton overlay.");
        RigControlsFlag.IsChecked = false;
        RigJoints.SelectedItem = null;
        ShowRigLines(this, new RoutedEventArgs());
        if (RigLines.Points.Count != weightedPoints)
            throw new InvalidOperationException("Turning off rig controls did not restore the deformation chains.");
    }

    private async Task SmokeOriginalRigClips(string output)
    {
        var initialMaterials = SurfaceTools.Visibility;
        if (!RigTimeline.IsVisible) throw new InvalidOperationException("The rig timeline is missing.");
        RigFlag.IsChecked = true;
        var expected = new[] { "PAL_Sly_ASEG307", "PAL_Sly_ASEG308" };
        for (int index = 0; index < expected.Length; index++)
        {
            var ordinal = Array.IndexOf(rigPreview!.Clips, expected[index]);
            if (ordinal < 0) throw new InvalidOperationException($"Original clip {expected[index]} is missing.");
            SelectRigClipOrdinal(ordinal);
            if (rigAnimationClip is not { } clip || clip.Name != expected[index] || clip.Duration < .6
                || rigAnimationPose is null || rigAnimatedGeometry.Length == 0)
                throw new InvalidOperationException($"Original clip {expected[index]} has no native preview: {rigAnimationError}");
            var keyedJoint = clip.Channels.First(channel => channel.Times.Length > 1
                && rigPreview!.Joints.Any(joint => joint.Node == channel.Node));
            RigJoints.SelectedItem = rigPreview!.Joints.Single(joint => joint.Node == keyedJoint.Node);
            if (RigScrub.Ticks.Count < 2)
                throw new InvalidOperationException("The selected joint's original key times are missing from the timeline.");
            var vertices = rigAnimatedGeometry.Select(group => group.Positions.ToArray()).ToArray();
            var joints = RigLines.Points.ToArray();
            RigScrub.Value = clip.Duration * .37;
            if (!vertices.SelectMany((points, mesh) => points.Zip(rigAnimatedGeometry[mesh].Positions))
                .Any(pair => (pair.First - pair.Second).Length > .01))
                throw new InvalidOperationException("Scrubbing an original clip did not move the rendered vertices.");
            if (joints.SequenceEqual(RigLines.Points) || RigLines.Points.Count < 2)
                throw new InvalidOperationException("The skeleton overlay did not follow the original motion.");
            var bounds = SceneVisual.Content.Bounds;
            if (bounds.IsEmpty || Math.Max(bounds.SizeX, Math.Max(bounds.SizeY, bounds.SizeZ)) > 6)
                throw new InvalidOperationException("The animated Sly mesh has invalid world bounds.");
            if (index == 0) await Capture(Path.Combine(output, "sly-cooper-animation-scrub.png"));
        }

        RewindRigClip(this, new RoutedEventArgs());
        ToggleRigPlayback(this, new RoutedEventArgs());
        for (int wait = 0; wait < 30 && RigScrub.Value < .05; wait++) await Task.Delay(50);
        if (RigScrub.Value < .05) throw new InvalidOperationException("Playback did not advance the clip position.");
        ToggleRigPlayback(this, new RoutedEventArgs());
        var paused = RigScrub.Value;
        await Task.Delay(100);
        if (RigScrub.Value != paused) throw new InvalidOperationException("Pausing did not stop the clip.");
        RigClipChoices.SelectedIndex = 0;
        if (rigAnimationPose is not null || rigAnimationTimer?.IsEnabled == true || RigScrub.IsEnabled)
            throw new InvalidOperationException("Bind pose did not stop and clear animation playback.");
        if (SurfaceTools.Visibility != initialMaterials || surfaceToolsBeforeAnimation is not null)
            throw new InvalidOperationException("Bind pose did not restore the character material panel.");
        SetSurfaceTools(true);
        SelectRigClipOrdinal(Array.IndexOf(rigPreview!.Clips, expected[0]));
        if (SurfaceTools.IsVisible) throw new InvalidOperationException("Animation did not collapse material tools.");
        SelectRigClipOrdinal(-1);
        if (!SurfaceTools.IsVisible) throw new InvalidOperationException("Bind pose lost the expanded material panel.");
        SetSurfaceTools(initialMaterials == Visibility.Visible);
    }
}
