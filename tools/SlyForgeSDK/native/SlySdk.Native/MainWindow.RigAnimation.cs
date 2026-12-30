using System.Diagnostics;
using System.IO;
using System.Text.Json;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Controls.Primitives;
using System.Windows.Data;
using System.Windows.Media;
using System.Windows.Media.Imaging;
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
    private sealed record RigClipChoice(int Ordinal, string Label, string Category, int CategoryOrder);

    private int SelectedRigClipOrdinal => (RigClipChoices.SelectedItem as RigClipChoice)?.Ordinal ?? -1;

    private void SelectRigClipOrdinal(int ordinal) => RigClipChoices.SelectedValue = ordinal;

    private async Task SmokeRigClipGroups(string output)
    {
        var choices = RigClipChoices.Items.OfType<RigClipChoice>().ToArray();
        var sourceClips = rigPreview!.Clips;
        if (RigClipChoices.ItemsSource is not ListCollectionView { Groups: { Count: >= 2 } }
            || choices[0].Ordinal != -1 || choices.Length != sourceClips.Length + 1
            || !choices.Skip(1).Select(item => item.Ordinal).Order().SequenceEqual(Enumerable.Range(0, sourceClips.Length))
            || !choices.Select(item => item.CategoryOrder).SequenceEqual(choices.Select(item => item.CategoryOrder).Order())
            || !choices.Any(item => item.Label.Contains("(307)") && item.Category == T("Beweging", "Locomotion")))
            throw new InvalidOperationException("Original animation categories did not preserve the source clip identities.");

        var imported = BuildRigClipChoices(rigAnimationSource! with { FromProject = true });
        if (imported.Groups is not null
            || !imported.Cast<RigClipChoice>().Skip(1).Select(item => (item.Ordinal, item.Label))
                .SequenceEqual(sourceClips.Select((name, ordinal) => (ordinal, name))))
            throw new InvalidOperationException("Imported animation names or source order changed.");

        RigClipChoices.IsDropDownOpen = true;
        try
        {
            await Dispatcher.Yield(DispatcherPriority.ApplicationIdle);
            if (RigClipChoices.Template.FindName("PART_Popup", RigClipChoices) is not Popup { Child: FrameworkElement panel }
                || panel.ActualWidth <= 0 || panel.ActualHeight <= 0)
                throw new InvalidOperationException("The animation category popup did not render.");
            var dpi = VisualTreeHelper.GetDpi(panel);
            var bitmap = new RenderTargetBitmap((int)Math.Ceiling(panel.ActualWidth * dpi.DpiScaleX),
                (int)Math.Ceiling(panel.ActualHeight * dpi.DpiScaleY), dpi.PixelsPerInchX, dpi.PixelsPerInchY, PixelFormats.Pbgra32);
            bitmap.Render(panel);
            var encoder = new PngBitmapEncoder();
            encoder.Frames.Add(BitmapFrame.Create(bitmap));
            using var stream = File.Create(Path.Combine(output, "sly-cooper-animation-categories.png"));
            encoder.Save(stream);
        }
        finally { RigClipChoices.IsDropDownOpen = false; }
    }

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
        RigClipChoices.ItemsSource = source is null ? null : BuildRigClipChoices(source);
        if (source is not null) SelectRigClipOrdinal(-1);
        RigScrub.Maximum = 1;
        RigScrub.Value = 0;
        updatingRigTimeline = false;
        UpdateRigKeyTicks();
        UpdateRigTimelineLabels();
    }

    private ListCollectionView BuildRigClipChoices(BrowserItem source, bool library = false)
    {
        var choices = new List<RigClipChoice> { new(-1, T("Ruststand", "Bind pose"), T("Skelet", "Skeleton"), -1) };
        bool original = !source.FromProject && source.CatalogTarget is not null;
        var clips = rigPreview?.Clips ?? [];
        for (int ordinal = 0; ordinal < clips.Length; ordinal++)
        {
            var name = clips[ordinal];
            var category = (library || original) && rigPreview?.ClipCategories is { } categories && ordinal < categories.Length
                ? categories[ordinal] : null;
            (string Label, string? Category) identity = original || (library && category is not null && category != "custom")
                ? name switch
                {
                    "PAL_Sly_ASEG307" => (T("Rennen · lage input (307)", "Run · low input (307)"), "locomotion"),
                    "PAL_Sly_ASEG308" => (T("Rennen · hoge input (308)", "Run · high input (308)"), "locomotion"),
                    "PAL_Sly_ASEG200" => (T("Sprong (200)", "Jump (200)"), "airborne"),
                    "PAL_Sly_ASEG208" => (T("Dubbele sprong (208)", "Double jump (208)"), "airborne"),
                    "PAL_Sly_ASEG194" => (T("Op de spits (194)", "Spire mount loop (194)"), "traversal"),
                    "PAL_Sly_ASEG206" => (T("Spits naderen (206)", "Spire approach (206)"), "traversal"),
                    "PAL_Sly_ASEG213" or "PAL_Sly_ASEG214" or "PAL_Sly_ASEG215" =>
                        (T($"Haakzwaai ({name[12..]})", $"Hook swing ({name[12..]})"), "traversal"),
                    "PAL_Sly_ASEG732" or "PAL_Sly_ASEG733" =>
                        (T($"Trainingsstation ({name[12..]})", $"Training station ({name[12..]})"), "traversal"),
                    "PAL_Sly_ASEG1711" => (T("Begin kruipen (1711)", "Enter crawl (1711)"), "traversal"),
                    "PAL_Sly_ASEG1712" => (T("Stop kruipen (1712)", "Exit crawl (1712)"), "traversal"),
                    "PAL_Sly_ASEG1714" or "PAL_Sly_ASEG1715" or "PAL_Sly_ASEG1717" or "PAL_Sly_ASEG1719" or "PAL_Sly_ASEG1721" =>
                        (T($"Kruipen ({name[12..]})", $"Crawl ({name[12..]})"), "traversal"),
                    "PAL_Sly_ASEG14722" => (T("Kruipen · wachtstand (14722)", "Crawl idle (14722)"), "traversal"),
                    "PAL_Sly_ASEG8212" => (T("Stilstaan (8212)", "Idle stand (8212)"), "idle"),
                    "PAL_Bentley_ASEG534" or "PAL_Bentley_ASEG535" => (AsegLabel(name), "locomotion"),
                    _ => (AsegLabel(name), category)
                }
                : (name, null);
            var (categoryLabel, categoryOrder) = identity.Category switch
            {
                "locomotion" => (T("Beweging", "Locomotion"), 0),
                "airborne" => (T("Springen en landen", "Jump and land"), 1),
                "traversal" => (T("Klimmen en balanceren", "Traversal"), 2),
                "combat" => (T("Gevecht", "Combat"), 3),
                "idle" => (T("Stilstaan", "Idle"), 4),
                "level" => (T("Uit het level", "Level motions"), 6),
                _ => (T("Overige originele clips", "Other original clips"), 5)
            };
            choices.Add(new RigClipChoice(ordinal, identity.Label, categoryLabel, categoryOrder));
        }

        var view = new ListCollectionView(original ? choices.OrderBy(item => item.CategoryOrder).ToList() : choices);
        if (original) view.GroupDescriptions.Add(new PropertyGroupDescription(nameof(RigClipChoice.Category)));
        return view;

        static string AsegLabel(string name)
        {
            var start = name.LastIndexOf("_ASEG", StringComparison.Ordinal);
            var id = start < 0 ? ReadOnlySpan<char>.Empty : name.AsSpan(start + 5);
            return int.TryParse(id, out var number) && number > 0 ? $"ASEG {number}" : name;
        }
    }

    private void UpdateRigTimelineLabels()
    {
        if (rigAnimationSource is { } source && RigClipChoices.Items.Count > 0
            && RigClipChoices.Items[0] is RigClipChoice bind && bind.Label != T("Ruststand", "Bind pose"))
        {
            var ordinal = SelectedRigClipOrdinal;
            updatingRigTimeline = true;
            RigClipChoices.ItemsSource = BuildRigClipChoices(source);
            SelectRigClipOrdinal(ordinal);
            updatingRigTimeline = false;
        }

        RefreshRigLibrary();
        Name(RigClipChoices, T("Animatieclip", "Animation clip"), T("Kies een animatie of de ruststand.", "Choose an animation or the bind pose."));
        Name(RigRewind, T("Naar begin van clip", "Jump to clip start"), T("Ga naar het begin van de clip.", "Go to the start of the clip."));
        Name(RigScrub, T("Animatietijd", "Animation time"), T("Sleep naar een tijdstip. De streepjes tonen de sleutels van het geselecteerde bot.",
            "Scrub to a time. Tick marks show the keys of the selected joint."));
        var playing = rigAnimationTimer?.IsEnabled == true;
        RigPlayIcon.Data = Geometry.Parse(playing ? "M5 4 H10 V20 H5 Z M15 4 H20 V20 H15 Z" : "M6 3 L21 12 6 21 Z");
        var play = playing ? T("Pauzeren", "Pause") : T("Afspelen", "Play");
        Name(RigPlay, play, play);
        RigLoop.Content = T("Herhaal", "Loop");
        Name(RigLoop, T("Clip herhalen", "Loop clip"), T("Herhaal de clip vanaf het begin.", "Repeat playback from the start."));
        RigEnd.IsEnabled = RigSpeed.IsEnabled = RigPlay.IsEnabled = RigRewind.IsEnabled = RigLoop.IsEnabled = RigScrub.IsEnabled = rigAnimationClip is not null;
        RigClipTime.Text = rigAnimationClip is { } clip ? $"{RigScrub.Value:F3} / {clip.Duration:F3} s" : "";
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
        pendingLevelPreview = ApplyRigSelection(source);
    }

    private async Task ApplyRigSelection(BrowserItem source)
    {
        motionSampleRequest?.Cancel();
        using var request = new CancellationTokenSource();
        motionSampleRequest = request;
        var token = request.Token;
        if (selectedMotion != null) rigAnimation = null;
        selectedMotion = null;
        PauseRigPlayback();
        rigAnimationError = null;
        rigAnimationClip = null;
        rigAnimationPose = null;
        rigAnimatedGeometry = [];
        var ordinal = SelectedRigClipOrdinal;
        try
        {
            if (ordinal >= 0)
            {
                if (levelMotions is { } level && ordinal >= level.Embedded)
                {
                    rigAnimationError = T("Clip laden…", "Loading clip…");
                    UpdateRigTimelineLabels();
                    var result = await Task.Run(async () => {
                        var glb = await level.Decode(ordinal, token);
                        token.ThrowIfCancellationRequested();
                        return (glb, animation: GltfModels.ReadAnimation(glb));
                    }, token);
                    if (token.IsCancellationRequested || source != rigAnimationSource || ordinal != SelectedRigClipOrdinal) return;
                    selectedMotion = result.glb;
                    rigAnimation = result.animation;
                    rigAnimationError = null;
                }
                rigAnimation ??= source.FromProject
                    ? GltfModels.ReadAnimation(project!.Entries[source.Value])
                    : GltfModels.ReadAnimation(File.ReadAllBytes(source.Value), IsGltf(source)
                        ? file => GltfModels.ReadSidecar(Path.GetDirectoryName(source.Value)!, file)
                        : null);
                var clip = rigAnimation.Clips[PhysicalMotion];
                if (clip.Error is { } error) throw new InvalidDataException(error);
                rigAnimationClip = clip;
            }
            SetRigScrub(0, rigAnimationClip?.Duration ?? 1);
            UpdateSurfaceToolsForAnimation(playingClip: InAnimationWorkspace || rigAnimationClip is not null);
            if (rigAnimationClip is not null)
            {
                if (InAnimationWorkspace && RigJoints.SelectedItem is null)
                    SelectFirstAnimatedJoint();
                RenderRigSample(0);
                FitModels();
            }
            else
            {
                PreviewAsset(source, frame: false);
                FitModels();
            }
        }
        catch (OperationCanceledException) when (token.IsCancellationRequested) { return; }
        catch (Exception issue) when (RigPreviewError(issue) || issue is System.ComponentModel.Win32Exception or UnauthorizedAccessException)
        {
            if (token.IsCancellationRequested) return;
            HandleRigAnimationError(issue);
        }
        finally { if (motionSampleRequest == request) motionSampleRequest = null; }
        UpdateRigKeyTicks();
        UpdateRigTimelineLabels();
        ShowSelectedJoint();
        ShowRigLines(this, new RoutedEventArgs());
    }

    private void UpdateRigKeyTicks()
    {
        var node = (RigJoints.SelectedItem as GltfRig.Joint)?.Node;
        rigWorkspaceKeyTimes = rigAnimationClip?.Channels.Where(channel => channel.Node == node)
            .SelectMany(channel => channel.Times).Distinct().Order().ToArray() ?? [];
        var spacing = Math.Max(1, (int)Math.Ceiling(rigWorkspaceKeyTimes.Length / 256.0));
        RigScrub.Ticks = new DoubleCollection(rigWorkspaceKeyTimes.Where((_, index) => index % spacing == 0 || index == rigWorkspaceKeyTimes.Length - 1));
        RigScrub.TickPlacement = rigWorkspaceKeyTimes.Length > 0 ? System.Windows.Controls.Primitives.TickPlacement.BottomRight
            : System.Windows.Controls.Primitives.TickPlacement.None;
        RefreshAnimationWorkspaceLabels();
    }

    private void ToggleMaterialTools(object sender, RoutedEventArgs e)
    {
        materialPanelBeforeLayout = null;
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
        var time = rigPlaybackStart + rigAnimationClock.Elapsed.TotalSeconds * PlaybackRate;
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
        RigClipTime.Text = $"{time:F3} / {rigAnimationClip!.Duration:F3} s";
        UpdateRigCursor();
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
        RefreshJointMap();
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
