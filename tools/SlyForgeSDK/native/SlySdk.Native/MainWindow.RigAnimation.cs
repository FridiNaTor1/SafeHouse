using System.Diagnostics;
using System.IO;
using System.Text.Json;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Media;
using System.Windows.Media.Media3D;
using System.Windows.Threading;

namespace SlySdk.Native;

public partial class MainWindow
{
    private BrowserItem? rigAnimationSource;
    private GltfAnimation? rigAnimation;
    private GltfAnimation.Clip? rigAnimationClip;
    private GltfAnimation.Frame? rigAnimationPose;
    private MeshGeometry3D[] rigAnimatedGeometry = [];
    private DispatcherTimer? rigAnimationTimer;
    private readonly Stopwatch rigAnimationClock = new();
    private double rigPlaybackStart;
    private string? rigAnimationError;
    private bool updatingRigTimeline;
    private bool? surfaceToolsBeforeAnimation;

    private void SetRigTimelineSource(BrowserItem? source)
    {
        StopRigPlayback();
        rigAnimationSource = source;
        rigAnimation = null;
        rigAnimationClip = null;
        rigAnimationPose = null;
        rigAnimatedGeometry = [];
        rigAnimationError = null;
        UpdateSurfaceToolsForAnimation(playingClip: false);
        RigTimeline.Visibility = current == "assets" && source is not null ? Visibility.Visible : Visibility.Collapsed;
        updatingRigTimeline = true;
        RigClipChoices.ItemsSource = source is null ? null : RigClipLabels();
        RigClipChoices.SelectedIndex = source is null ? -1 : 0;
        RigScrub.Maximum = 1;
        RigScrub.Value = 0;
        updatingRigTimeline = false;
        UpdateRigKeyTicks();
        UpdateRigTimelineLabels();
    }

    private string[] RigClipLabels() => [T("Ruststand", "Bind pose"), .. (rigPreview?.Clips ?? [])];

    private void UpdateRigTimelineLabels()
    {
        if (RigClipChoices.Items.Count > 0 && RigClipChoices.Items[0] is string bind && bind != T("Ruststand", "Bind pose"))
        {
            var selected = RigClipChoices.SelectedIndex;
            updatingRigTimeline = true;
            RigClipChoices.ItemsSource = RigClipLabels();
            RigClipChoices.SelectedIndex = selected;
            updatingRigTimeline = false;
        }

        Name(RigClipChoices, T("Animatieclip", "Animation clip"), T("Kies een glTF-clip of de ruststand.", "Choose a glTF clip or the bind pose."));
        Name(RigRewind, T("Naar begin van clip", "Jump to clip start"), T("Ga naar het begin van de clip.", "Go to the start of the clip."));
        Name(RigScrub, T("Animatietijd", "Animation time"), T("Sleep naar een tijdstip. De streepjes tonen de sleutels van het geselecteerde bot.",
            "Scrub to a time. Tick marks show the keys of the selected joint."));
        var playing = rigAnimationTimer?.IsEnabled == true;
        RigPlay.Content = playing ? "Ⅱ" : "▶";
        var play = playing ? T("Pauzeren", "Pause") : T("Afspelen", "Play");
        Name(RigPlay, play, play);
        RigLoop.Content = T("Herhaal", "Loop");
        Name(RigLoop, T("Clip herhalen", "Loop clip"), T("Herhaal de clip vanaf het begin.", "Repeat playback from the start."));
        RigPlay.IsEnabled = RigRewind.IsEnabled = RigLoop.IsEnabled = RigScrub.IsEnabled = rigAnimationClip is not null;
        RigClipTime.Text = rigAnimationClip is { } clip ? $"{RigScrub.Value:F2} / {clip.Duration:F2} s" : "";
        RigClips.Text = rigAnimationError ?? (rigAnimationClip is { } active
            ? T($"{active.Channels.Length} kanalen · clippreview", $"{active.Channels.Length} channels · clip preview") : "");
        RigClips.Visibility = RigClips.Text.Length > 0 ? Visibility.Visible : Visibility.Collapsed;
        RigMoveFields.ToolTip = T("Bewerk lokale botposities in de ruststand.", "Edit local joint positions in the bind pose.");
        var materialLabel = SurfaceTools.Visibility == Visibility.Visible
            ? T("Materiaaltools inklappen", "Collapse material tools") : T("Materiaaltools uitklappen", "Expand material tools");
        Name(ToggleSurfaceTools, materialLabel, materialLabel);

        static void Name(FrameworkElement element, string label, string hint)
        {
            System.Windows.Automation.AutomationProperties.SetName(element, label);
            element.ToolTip = hint;
        }
    }

    private void SelectRigClip(object sender, SelectionChangedEventArgs e)
    {
        if (!ready || updatingRigTimeline || rigAnimationSource is not { } source) return;
        PauseRigPlayback();
        rigAnimationError = null;
        rigAnimationClip = null;
        rigAnimationPose = null;
        rigAnimatedGeometry = [];
        var ordinal = RigClipChoices.SelectedIndex - 1;
        try
        {
            if (ordinal >= 0)
            {
                rigAnimation ??= source.FromProject
                    ? GltfModels.ReadAnimation(project!.Entries[source.Value])
                    : GltfModels.ReadAnimation(File.ReadAllBytes(source.Value), IsGltf(source)
                        ? file => GltfModels.ReadSidecar(Path.GetDirectoryName(source.Value)!, file)
                        : null);
                var clip = rigAnimation.Clips[ordinal];
                if (clip.Error is { } error) throw new InvalidDataException(error);
                rigAnimationClip = clip;
            }
            SetRigScrub(0, rigAnimationClip?.Duration ?? 1);
            UpdateSurfaceToolsForAnimation(playingClip: rigAnimationClip is not null);
            if (rigAnimationClip is not null)
            {
                RenderRigSample(0);
                FitModels();
            }
            else
            {
                PreviewAsset(source, frame: false);
                FitModels();
            }
        }
        catch (Exception issue) when (RigPreviewError(issue))
        {
            HandleRigAnimationError(issue);
        }
        UpdateRigKeyTicks();
        UpdateRigTimelineLabels();
        ShowSelectedJoint();
        ShowRigLines(this, new RoutedEventArgs());
    }

    private void UpdateRigKeyTicks()
    {
        var node = (RigJoints.SelectedItem as GltfRig.Joint)?.Node;
        var keys = rigAnimationClip?.Channels.Where(channel => channel.Node == node)
            .SelectMany(channel => channel.Times).Distinct().Order().ToArray() ?? [];
        var spacing = Math.Max(1, (int)Math.Ceiling(keys.Length / 256.0));
        RigScrub.Ticks = new DoubleCollection(keys.Where((_, index) => index % spacing == 0 || index == keys.Length - 1));
        RigScrub.TickPlacement = keys.Length > 0 ? System.Windows.Controls.Primitives.TickPlacement.BottomRight
            : System.Windows.Controls.Primitives.TickPlacement.None;
    }

    private void ToggleMaterialTools(object sender, RoutedEventArgs e)
    {
        SetSurfaceTools(SurfaceTools.Visibility != Visibility.Visible);
        FitModels();
    }

    private void UpdateSurfaceToolsForAnimation(bool playingClip)
    {
        if (playingClip && surfaceToolsBeforeAnimation is null)
        {
            surfaceToolsBeforeAnimation = SurfaceTools.Visibility == Visibility.Visible;
            SetSurfaceTools(false);
        }
        else if (!playingClip && surfaceToolsBeforeAnimation is bool previous)
        {
            surfaceToolsBeforeAnimation = null;
            SetSurfaceTools(previous);
        }
    }

    private void SetSurfaceTools(bool expanded)
    {
        SurfaceTools.Visibility = expanded ? Visibility.Visible : Visibility.Collapsed;
        ToggleSurfaceTools.Content = expanded ? "▾" : "▸";
        UpdateRigTimelineLabels();
    }

    private void RewindRigClip(object sender, RoutedEventArgs e)
    {
        PauseRigPlayback();
        SetRigScrub(0);
        TryRigSample(0);
    }

    private void ToggleRigPlayback(object sender, RoutedEventArgs e)
    {
        if (rigAnimationClip is not { } clip) return;
        if (rigAnimationTimer?.IsEnabled == true)
        {
            PauseRigPlayback();
            return;
        }
        if (RigScrub.Value >= clip.Duration) SetRigScrub(0);
        rigPlaybackStart = RigScrub.Value;
        rigAnimationClock.Restart();
        if (rigAnimationTimer is null)
        {
            rigAnimationTimer = new DispatcherTimer(DispatcherPriority.Background) { Interval = TimeSpan.FromSeconds(1.0 / 30) };
            rigAnimationTimer.Tick += AdvanceRigPlayback;
        }
        rigAnimationTimer.Start();
        UpdateRigTimelineLabels();
    }

    private void AdvanceRigPlayback(object? sender, EventArgs e)
    {
        if (current != "assets" || rigAnimationClip is not { } clip || !IsVisible)
        {
            PauseRigPlayback();
            return;
        }
        var time = rigPlaybackStart + rigAnimationClock.Elapsed.TotalSeconds;
        if (time >= clip.Duration)
        {
            if (RigLoop.IsChecked == true) time %= clip.Duration;
            else { time = clip.Duration; PauseRigPlayback(); }
        }
        SetRigScrub(time);
        TryRigSample(time);
    }

    private void ScrubRigClip(object sender, RoutedPropertyChangedEventArgs<double> e)
    {
        if (!ready || updatingRigTimeline || rigAnimationClip is null) return;
        if (rigAnimationTimer?.IsEnabled == true) PauseRigPlayback();
        TryRigSample(e.NewValue);
    }

    private void SetRigScrub(double seconds, double? duration = null)
    {
        updatingRigTimeline = true;
        if (duration is { } limit) RigScrub.Maximum = limit;
        RigScrub.Value = seconds;
        updatingRigTimeline = false;
    }

    private void TryRigSample(double time)
    {
        if (rigAnimationClip is null) return;
        try { RenderRigSample(time); }
        catch (Exception issue) when (RigPreviewError(issue)) { HandleRigAnimationError(issue); }
    }

    private void RenderRigSample(double time)
    {
        var animation = rigAnimation!;
        rigAnimationPose = animation.Sample(rigAnimationClip!, time);
        if (rigAnimatedGeometry.Length == 0) RefreshRigAnimationVisual();
        else ApplyRigAnimationVisual();
        RigClipTime.Text = $"{time:F2} / {rigAnimationClip!.Duration:F2} s";
        ShowRigLines(this, new RoutedEventArgs());
    }

    private void RefreshRigAnimationVisual()
    {
        var pose = rigAnimationPose!;
        var parts = rigAnimation!.Parts.Select((part, index) => part with
        {
            Geometry = new MeshGeometry3D
            {
                Positions = pose.Positions[index],
                TriangleIndices = part.Geometry.TriangleIndices,
                TextureCoordinates = part.Geometry.TextureCoordinates
            }
        }).ToArray();
        rigAnimatedGeometry = parts.Select(part => part.Geometry).ToArray();
        var wireframe = WireFlag.IsChecked == true ? new Point3DCollection() : null;
        SceneVisual.Content = Render(parts, null, Matrix3D.Identity, wireframe);
        SetWireframe(wireframe);
    }

    private void ApplyRigAnimationVisual()
    {
        var pose = rigAnimationPose!;
        var wireframe = WireFlag.IsChecked == true ? new Point3DCollection() : null;
        for (int mesh = 0; mesh < rigAnimatedGeometry.Length; mesh++)
        {
            var geometry = rigAnimatedGeometry[mesh];
            geometry.Positions = pose.Positions[mesh];
            if (wireframe is not null) AddWireframe(geometry, Matrix3D.Identity, wireframe);
        }
        SetWireframe(wireframe);
    }

    private Point3D RigJointPosition(GltfRig.Joint joint) => rigAnimationPose is { } pose
        ? pose.WorldTransforms[joint.Node].Transform(new Point3D()) : joint.Position;

    private Point3D? RigJointParentPosition(GltfRig.Joint joint) => rigAnimationPose is { } pose && joint.ParentNode is { } node
        ? pose.WorldTransforms[node].Transform(new Point3D()) : joint.ParentPosition;

    private void StopRigPlayback()
    {
        rigAnimationTimer?.Stop();
        rigAnimationClock.Stop();
    }

    private void PauseRigPlayback()
    {
        StopRigPlayback();
        UpdateRigTimelineLabels();
    }

    private void HandleRigAnimationError(Exception issue)
    {
        StopRigPlayback();
        rigAnimationError = issue.Message;
        rigAnimationClip = null;
        rigAnimationPose = null;
        rigAnimatedGeometry = [];
        SetRigScrub(0, 1);
        UpdateSurfaceToolsForAnimation(playingClip: false);
        if (rigAnimationSource is { } source) PreviewAsset(source, frame: false);
        UpdateRigKeyTicks();
        UpdateRigTimelineLabels();
        ShowSelectedJoint();
        ShowRigLines(this, new RoutedEventArgs());
        Log(T($"Clippreview onbeschikbaar · {issue.Message}", $"Clip preview unavailable · {issue.Message}"), true);
    }

    private static bool RigPreviewError(Exception issue) => issue is IOException or InvalidDataException or JsonException or ArgumentException
        or IndexOutOfRangeException or InvalidOperationException or NotSupportedException or KeyNotFoundException or OverflowException;
}
