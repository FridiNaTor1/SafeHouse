using System.Globalization;
using System.Windows;
using System.Windows.Automation;
using System.Windows.Controls;
using System.Windows.Input;
using System.Windows.Media.Media3D;
using PathKind = SlySdk.Native.GltfAnimation.ChannelPath;

namespace SlySdk.Native;

public partial class RigWorkshop
{
    private readonly int[] frameRates = [24,30,60];
    private bool syncingScroll, compactTools, compactPose;

    private static readonly int[] rangeMs = [0,50,100,200,400,800];

    private void UpdateKeyRange()
    {
        KeyRange.IsEnabled = !ReadOnlyMotion && Mode.SelectedIndex == 0 && Track?.Step != true;
        var radius = KeyRange.IsEnabled && KeyRange.SelectedIndex >= 0 ? rangeMs[KeyRange.SelectedIndex]*.001 : 0;
        if (radius == Timeline.KeyRadius) return;
        Timeline.KeyRadius = radius;
        Timeline.InvalidateVisual();
    }

    private void InitTimelineTools()
    {
        RangeLabel.Content = T("Bereik","Range");
        KeyRange.ItemsSource = rangeMs.Select(ms => ms == 0 ? T("1 sleutel","1 key") : $"±{ms} ms").ToArray();
        KeyRange.SelectedIndex = 0;
        KeyRange.ToolTip = RangeLabel.ToolTip = T(
            "Laat de wijziging op dit spoor geleidelijk afnemen aan beide kanten van de gele lijn. Kies een bereik en sleep een bot of druk op I. Alleen voor vloeiende sporen.",
            "Fade the change on this track to either side of the yellow line. Pick a range and drag a joint or press I. Linear tracks only.");
        KeyRange.SelectionChanged += (_,_) => UpdateKeyRange();
        Mode.SelectionChanged += (_,_) => { if (!syncing) UpdateKeyRange(); };
        MotionLabel.Text = T("Nieuwe clip voor selectie","New clip for selection");
        Motion.ItemsSource = new[] { T("Zweven","Hover"), T("Stuwkracht","Boost"), T("Ronddraaien","Spin") };
        Motion.SelectedIndex = 0;
        AddMotion.Content = T("Maak","Create");
        AddMotion.ToolTip = T("Maak een aparte clip voor dit onderdeel met de opgegeven duur en bekijk de beweging.",
            "Create and preview a separate clip for this part using the duration above.");
        GroupParts.Content = T("Geheel animeren","Animate all parts");
        GroupParts.ToolTip = T("Groepeer alle onderdelen onder één nieuw draaipunt. Elke bestaande clip blijft behouden.",
            "Group all parts under a new pivot while preserving the original clips.");
        Ghost.Content = T("Vorige pose","Previous pose");
        Ghost.ToolTip = T("Toon het model bij de vorige sleutel van dit spoor als een transparant voorbeeld.",
            "Show a translucent reference of the model at this track’s previous key.");
        AutoKey.Content = T("Auto-key","Auto key");
        AutoKey.ToolTip = T("Plaats een sleutel bij het loslaten in 3D of bij wisselen van tijd, spoor, onderdeel of clip. Uitgeschakeld? Druk op I om te bevestigen of Esc om te annuleren.",
            "Set a key on release in 3D or when changing time, track, part or clip. When off, press I to confirm or Esc to cancel.");
        KeyValue.ToolTip = T("Leg de huidige waarde vast  ·  I","Set the current value  ·  I");
        PoseKey.Content = T("Hele pose","Key pose");
        PoseKey.ToolTip = T("Leg alle drie de sporen vast op dit tijdstip  ·  Shift+I",
            "Record all three tracks at this time  ·  Shift+I");
        CloneKey.Content = T("Kopieer +1","Clone +1");
        CloneKey.ToolTip = T("Kopieer deze sleutel naar het volgende vrije frame  ·  Ctrl+D",
            "Copy this key to the next free frame  ·  Ctrl+D");
        CopyPose.ToolTip = "Ctrl+C";
        PastePose.ToolTip = "Ctrl+V";
        Delete.ToolTip = "Delete";
        Play.ToolTip = T("Afspelen of pauzeren  ·  Spatie","Play or pause  ·  Space");
        BackFrame.ToolTip = T("Vorig frame  ·  ←","Previous frame  ·  ←");
        ForwardFrame.ToolTip = T("Volgend frame  ·  →","Next frame  ·  →");
        Previous.ToolTip += "  ·  Shift+←";
        Next.ToolTip += "  ·  Shift+→";
        ZoomIn.ToolTip = T("Inzoomen rond de afspeelkop","Zoom in at the playhead");
        ZoomOut.ToolTip = T("Uitzoomen","Zoom out");
        ZoomReset.ToolTip = T("Toon de volledige clip","Fit whole clip");
        Fps.ToolTip = T("Framerooster voor uitlijnen en stapjes. De clipduur blijft gelijk.",
            "Frame grid for snapping and stepping. Clip duration stays the same.");
        Fps.ItemsSource = frameRates.Select(fps => $"{fps} fps").ToArray();
        Fps.SelectedIndex = 1;
        Fps.SelectionChanged += (_,_) =>
        {
            if (Fps.SelectedIndex < 0) return;
            Timeline.Fps = frameRates[Fps.SelectedIndex];
            CloneKey.IsEnabled = KeyIndex >= 0 && DuplicateTarget(KeyIndex) != null;
            Timeline.InvalidateVisual();
        };
        Timeline.ViewChanged += RefreshZoom;
        Timeline.Insert += () => { if (!ReadOnlyMotion) Guard(SetKey); };
        FindBone.ToolTip = T("Zoek een bot of onderdeel  ·  Ctrl+J", "Find a joint or part  ·  Ctrl+J");
        var regular = (group:GroupParts.Margin, padding:GroupParts.Padding, pane:PosePanel.Margin,
            selection:Selection.Margin, key:KeyValue.Margin, height:GroupParts.MinHeight, filter:BoneFilter.Margin);
        GroupParts.GotKeyboardFocus += (_,_) => RevealAction(GroupParts,BonePanel);
        MorePose.GotKeyboardFocus += (_,_) => RevealAction(MorePose,PoseScroll);
        SizeChanged += (_,_) =>
        {
            if (compactTools != (ActualHeight < 700))
            {
                compactTools = ActualHeight < 700;
                MoreClip.Visibility = compactTools && !nativeMod ? Visibility.Visible : Visibility.Collapsed;
                ModeLabel.Visibility = compactTools ? Visibility.Collapsed : Visibility.Visible;
                Mode.ToolTip = ModeLabel.Text;
                ShowClipDetails(!compactTools && !nativeMod);
            }
            if (compactPose != (ActualHeight < 630))
            {
                compactPose = ActualHeight < 630;
                // Keep both actions in view with a two-line status, without shrinking the bone list.
                GroupParts.Margin = compactPose ? new Thickness(0,0,0,1) : regular.group;
                GroupParts.MinHeight = compactPose ? 22 : regular.height;
                BoneFilter.Margin = compactPose ? new Thickness(0,0,0,1) : regular.filter;
                GroupParts.Padding = compactPose ? new Thickness(8,2,8,2) : regular.padding;
                PosePanel.Margin = compactPose ? new Thickness(11,2,11,1) : regular.pane;
                Selection.Margin = compactPose ? new Thickness(0,0,0,2) : regular.selection;
                KeyValue.Margin = compactPose ? new Thickness(0,4,0,2) : regular.key;
                MorePose.Visibility = compactPose ? Visibility.Visible : Visibility.Collapsed;
                ShowPoseTools(!compactPose);
            }
            Timeline.Height = ActualHeight < 580 ? 84 : ActualHeight < 680 ? 96 : 117;
            PageTitle.FontSize = ActualWidth < 960 ? 13 : 16;
            Fit.Content = ActualWidth < 864 ? T("In beeld", "Fit") : T("In beeld", "Fit view");
            Fit.ToolTip = T("Toon de volledige beweging in beeld", "Fit the entire motion in view");
            HeaderActions.MaxWidth = Math.Max(310, ActualWidth - 234);
            PoseColumn.Width = new GridLength(ActualWidth < 864 ? 238 : 260);
            UpdateMoveTools();
        };
        View.ToolTip = T("Klik op een onderdeel of bot  ·  rechts slepen draait  ·  scrol om te zoomen",
            "Click a part or joint  ·  right-drag to orbit  ·  scroll to zoom");
        ToolTipService.SetInitialShowDelay(View,2000);
        PoseHelp.Text = T("Sleep X, Y of Z om te wijzigen. Houd Shift ingedrukt voor kleine stappen.",
            "Drag X, Y or Z to adjust. Hold Shift for fine control.");
        foreach (var item in new FrameworkElement[] { Timeline,BackFrame,ForwardFrame,ZoomIn,ZoomOut,ZoomReset,Fps,Motion })
            AutomationProperties.SetName(item,item.ToolTip?.ToString() ?? MotionLabel.Text);
        foreach (var (label,box) in new[] { (DragX,AxisX),(DragY,AxisY),(DragZ,AxisZ) })
            BindAxis(label,box);
    }

    private void ToggleClipTools(object sender,RoutedEventArgs e)
    {
        var show = ClipDetails.Visibility != Visibility.Visible;
        ShowClipDetails(show);
        if (show) BonePanel.ScrollToTop();
        else RevealSelectedBone();
    }

    private void ShowClipDetails(bool show)
    {
        ClipDetails.Visibility = show ? Visibility.Visible : Visibility.Collapsed;
        MoreClip.Content = (show ? "▾  " : "▸  ") + T("Clip en sjablonen","Clip and presets");
    }

    private void TogglePoseTools(object sender,RoutedEventArgs e)
    {
        var show = PoseTools.Visibility != Visibility.Visible;
        ShowPoseTools(show);
        if (show)
        {
            PosePanel.UpdateLayout();
            Delete.BringIntoView();
        }
    }

    private void ShowPoseTools(bool show)
    {
        PoseTools.Visibility = show ? Visibility.Visible : Visibility.Collapsed;
        MorePose.Content = (show ? "▾  " : "▸  ") + (nativeMod
            ? T("Pose en sleutels", "Pose and keys") : T("Pose, sleutels en kleur", "Pose, keys and color"));
    }

    private void RefreshZoom()
    {
        syncingScroll = true;
        try
        {
            ZoomOut.IsEnabled = ZoomReset.IsEnabled = Timeline.Zoom > 1;
            ZoomIn.IsEnabled = Timeline.Zoom < 256;
            ZoomReset.Content = $"{Timeline.Zoom:0}×";
            TimelineScroll.Visibility = Timeline.Zoom > 1 ? Visibility.Visible : Visibility.Collapsed;
            TimelineScroll.Maximum = Timeline.Duration-Timeline.Visible;
            TimelineScroll.ViewportSize = Timeline.Visible;
            TimelineScroll.SmallChange = Timeline.Visible/12;
            TimelineScroll.LargeChange = Timeline.Visible*.9;
            TimelineScroll.Value = Timeline.Start;
        }
        finally { syncingScroll = false; }
    }

    private void ZoomTimeline(object sender,RoutedEventArgs e)
    {
        Timeline.ZoomTo(sender == ZoomReset ? 1 : Timeline.Zoom*(sender == ZoomIn ? 2 : .5));
        Timeline.Focus();
    }

    private void ScrollTimeline(object sender,RoutedPropertyChangedEventArgs<double> e)
    {
        if (!syncingScroll) Timeline.Pan(e.NewValue);
    }

    private void StepFrame(object sender,RoutedEventArgs e) => Guard(() =>
    {
        var next = FrameTime(time,sender == ForwardFrame);
        Seek(next,kind);
        Timeline.Focus();
    });

    private double FrameTime(double at,bool forward)
    {
        // Keys are stored as float seconds. Treat a float representation of a frame boundary as exact.
        var position = at*Timeline.Fps;
        if ((float)(Math.Round(position)/Timeline.Fps) == (float)at) position = Math.Round(position);
        var frameNumber = forward ? Math.Floor(position)+1 : Math.Ceiling(position)-1;
        return Math.Clamp((double)(float)(frameNumber/Timeline.Fps),0,ActiveMotion.Duration);
    }

    private float? DuplicateTarget(int index)
    {
        if (Track is not { } track || index < 0) return null;
        var candidate = (float)FrameTime(time,true);
        if (candidate <= (float)time || (index+1 < track.Times.Length && candidate >= track.Times[index+1])) return null;
        return candidate;
    }

    private void DuplicateKey(object sender,RoutedEventArgs e) => Guard(() =>
    {
        if (DuplicateTarget(KeyIndex) is not { } at) return;
        AutoCommit();
        Change(doc.SetKey(clipIndex,node,kind,at,ReadValue(),Mode.SelectedIndex == 1),at:at);
        Timeline.Focus();
    });

    private void AutoCommit()
    {
        if (!pending || AutoKey.IsChecked != true) return;
        var name = ClipName.Text;
        var length = Seconds.Text;
        SetKey();
        ClipName.Text = name;
        Seconds.Text = length;
    }

    private float LocalHeight()
    {
        var size = group.Bounds;
        var extent = Math.Max(size.SizeY,Math.Max(size.SizeX,size.SizeZ));
        var parent = doc.Bones.First(b => b.Id == node).Parent;
        if (parent >= 0 && frame is not null)
        {
            var scale = frame.WorldTransforms[parent].Transform(new Vector3D(0,1,0)).Length;
            if (scale > .000001) extent /= scale;
        }
        return double.IsFinite(extent) && extent > 0 ? (float)extent : 1;
    }

    private void MakeMotion(object sender,RoutedEventArgs e) => Guard(() =>
    {
        AutoCommit();
        var preset = (RigWorkshopDocument.Preset)Motion.SelectedIndex;
        var name = UniqueName(Motion.SelectedItem.ToString()!,doc.Animation.Clips.Select(c => c.Name));
        var data = doc.NewMotion(name,Duration(),node,preset,LocalHeight());
        Change(data,doc.Animation.Clips.Length,at:0,path:preset == RigWorkshopDocument.Preset.Spin
            ? PathKind.Rotation : PathKind.Translation);
        FitModel();
        TogglePlay(Play,e);
        Timeline.Focus();
    });

    private void GroupSelection(object sender,RoutedEventArgs e) => Guard(() =>
    {
        AutoCommit();
        var name = UniqueName(T("Hele model","Whole model"),doc.Bones.Select(b => b.Name));
        var data = doc.GroupParts(name,out var id);
        Change(data,joint:id,path:PathKind.Rotation);
        Note(T("Alle onderdelen volgen nu dit draaipunt. Kies een beweging of plaats een sleutel.",
            "All parts now follow this pivot. Choose a motion or add a key."));
    });

    private static string UniqueName(string stem,IEnumerable<string> names)
    {
        var used = names.ToHashSet(StringComparer.OrdinalIgnoreCase);
        if (!used.Contains(stem)) return stem;
        for (int i=2;;i++) if (!used.Contains($"{stem} {i}")) return $"{stem} {i}";
    }

    private void BindAxis(TextBlock label,TextBox input)
    {
        double origin = 0;
        float start = 0;
        double unit = 1;
        bool moved = false;
        AutomationProperties.SetName(input,label.Text[..1]);
        label.ToolTip = input.ToolTip = T("Sleep de as of gebruik ↑ en ↓ in het veld. Shift verfijnt de stap.",
            "Drag the axis or use ↑ and ↓ in the field. Shift makes a finer adjustment.");
        label.MouseLeftButtonDown += (_,args) => Guard(() =>
        {
            Stop();
            start = ReadNumber(input);
            unit = AxisUnit();
            origin = args.GetPosition(Surface).X;
            moved = false;
            args.Handled = label.CaptureMouse();
        });
        label.MouseMove += (_,args) =>
        {
            if (!label.IsMouseCaptured) return;
            var delta = args.GetPosition(Surface).X-origin;
            if (!moved && Math.Abs(delta) < 2) return;
            moved = true;
            AdjustAxis(input,start,delta,unit);
        };
        label.MouseLeftButtonUp += (_,_) =>
        {
            if (!label.IsMouseCaptured) return;
            label.ReleaseMouseCapture();
            if (moved) { Guard(AutoCommit); Timeline.Focus(); }
            else { input.Focus(); input.SelectAll(); }
        };
    }

    private double AxisUnit() => kind switch { PathKind.Rotation => 1d, PathKind.Scale => .01, _ => LocalHeight()*.005 };

    private void AdjustAxis(TextBox input,float origin,double amount,double? dragUnit = null)
    {
        var unit = dragUnit ?? AxisUnit();
        if (Keyboard.Modifiers.HasFlag(ModifierKeys.Shift)) unit *= .1;
        input.Text = ((float)(origin+amount*unit)).ToString("R",CultureInfo.CurrentCulture);
    }
}
