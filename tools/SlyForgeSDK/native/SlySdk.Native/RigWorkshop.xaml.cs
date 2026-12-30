using System.Diagnostics;
using System.Globalization;
using System.IO;
using System.Text.Json;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Input;
using System.Windows.Media;
using System.Windows.Media.Media3D;
using System.Windows.Threading;
using Microsoft.Win32;
using PathKind = SlySdk.Native.GltfAnimation.ChannelPath;
using Vector4 = System.Numerics.Vector4;

namespace SlySdk.Native;

public partial class RigWorkshop : Window
{
    private sealed record Snapshot(byte[] Data, int Clip, int Node, PathKind Kind, double Time);
    private sealed record SurfaceChoice(int Index, string Label, Color Color);
    private readonly List<Snapshot> undo = [], redo = [];
    private readonly bool english;
    private readonly Func<GltfModels.Part,Brush> surfaceBrush;
    private readonly DispatcherTimer timer = new(DispatcherPriority.Input) { Interval = TimeSpan.FromSeconds(1d / 30) };
    private readonly Stopwatch clock = new();
    private double playedFrom;
    private readonly double[] rates = [.25,.5,1,1.5,2];
    private RigWorkshopDocument doc = null!;
    private int clipIndex, node;
    private double time;
    private PathKind kind = PathKind.Rotation;
    private bool syncing = true, discard, pending;
    private byte[] original = [];
    private Vector4[]? clipboard;
    private string T(string nl, string en) => english ? en : nl;
    private GltfAnimation.Clip ActiveMotion => doc.Animation.Clips[clipIndex];
    private GltfAnimation.Channel? Track => Timeline.Tracks[(int)kind];
    private int KeyIndex => Track == null ? -1 : Array.BinarySearch(Track.Times, (double)(float)time);
    private bool Changed => pending || (nativeMod ? MotionChanged() : !ReferenceEquals(original, doc.Data));
    internal bool ReplaceProjectModel { get; private set; }
    internal string ModelLabel { get; private set; } = "";
    internal byte[] Data => doc.Data;
    internal int ActiveClip => clipIndex;
    internal int ActiveNode => node;
    internal bool SaveWholeProject { get; private set; }
    internal bool IsGameMotion => nativeMod;
    internal Action<SafeHouseInstallations.Installation, SafeHouseCharacterIndex.Actor, int>? OpenCatalogClip { get; set; }
    private Action? chooseSource;

    internal static (byte[] Data, int Clip)? EditAnimation(Window owner, byte[] data, string label, bool english,
        Func<GltfModels.Part,Brush> surfaceBrush, int clip = -1, int node = -1)
    {
        var editor = new RigWorkshop(data,label,false,english,surfaceBrush,clip,node,true)
            { Owner = owner, Icon = owner.Icon };
        return editor.ShowDialog() == true ? (editor.Data,editor.ActiveClip) : null;
    }

    internal RigWorkshop(byte[] data, string label, bool replace, bool english, Func<GltfModels.Part,Brush> surfaceBrush,
        int initialClip = -1, int initialNode = -1, bool bound = false, LevelSource? levels = null, bool projectSave = false)
    {
        this.english = english;
        this.surfaceBrush = surfaceBrush;
        InitializeComponent();
        PageTitle.Text = T("Model- en animatiestudio","Model & Animation Studio");
        Title = "SlyForge  ·  " + PageTitle.Text;
        Width = Math.Min(Width,SystemParameters.WorkArea.Width);
        Height = Math.Min(Height,SystemParameters.WorkArea.Height);
        Labels();
        InitLibrary();
        levelSource = levels;
        if (projectSave && !bound) SaveProject.Visibility = Visibility.Visible;
        InitTimelineTools();
        InitJointDrag();
        Rate.ItemsSource = rates.Select(speed => $"{speed:0.##}×").ToArray();
        Rate.SelectedIndex = 2;
        Rate.SelectionChanged += (_,_) => { playedFrom = time; if (timer.IsEnabled) clock.Restart(); };
        Snap.Click += (_,_) => Timeline.Snap = Snap.IsChecked == true;
        Timeline.Seek += (path,t) => Guard(() => Seek(t,path));
        Timeline.Retime += (path,key,t) => Guard(() =>
        {
            if (ReadOnlyMotion) return;
            if (path != kind || Track is not { } track || (uint)key >= track.Times.Length) return;
            if (key > 0 && t <= track.Times[key-1] || key+1 < track.Times.Length && t >= track.Times[key+1])
            {
                Note(T("Verplaats de sleutel tussen zijn twee buren.","Keep the key between its neighbours."),true);
                return;
            }
            Change(GltfAnimationKeyEdit.MoveKey(Data,clipIndex,track,key,t), at:t);
        });
        timer.Tick += (_,_) => Guard(Advance);
        foreach (var box in new[] { AxisX,AxisY,AxisZ })
        {
            box.SetBinding(ToolTipProperty, new System.Windows.Data.Binding(nameof(TextBox.Text)) { Source = box });
            box.GotKeyboardFocus += (_,_) => { if (!syncing) Stop(); };
            box.TextChanged += (_,_) =>
            {
                if (syncing) return;
                pending = true;
                Guard(() =>
                {
                    Render(ReadValue());
                    Note(AutoKey.IsChecked == true
                        ? T("Automatisch · je pose wordt vastgelegd zodra je verdergaat. Esc herstelt het voorbeeld.",
                            "Auto key · your pose will be recorded when you move on. Esc resets the preview.")
                        : T("Voorbeeld · plaats de sleutel vóór je naar een andere tijd of een ander bot gaat.",
                            "Preview · set the key before changing time or joint."));
                });
            };
        }
        Mode.SelectionChanged += (_,_) => { if (!syncing) { Stop(); pending = true; } };
        Time.GotKeyboardFocus += (_,_) => Stop();
        Hex.TextChanged += (_,_) =>
        {
            Tint.IsEnabled = ValidTint;
            if (ValidTint) Swatch.Background = new SolidColorBrush((Color)ColorConverter.ConvertFromString(Hex.Text));
        };
        View.CameraChanged += (_,_) => DrawRig();
        View.SizeChanged += (_,_) =>
        {
            // The navigation overlays would obscure joints on a short viewport.
            View.ShowViewCube = View.ActualWidth >= 365 && View.ActualHeight >= 225;
            View.ShowCoordinateSystem = View.ActualWidth >= 300 && View.ActualHeight >= 198;
            DrawRig();
        };
        Loaded += (_,_) => FitModel();
        Closing += (_,e) =>
        {
            EndJointDrag(cancel:true);
            Stop();
            if (!discard && DialogResult != true && Changed && !ConfirmDiscard()) e.Cancel = true;
        };
        LoadModel(data,label,replace,initialClip,initialNode,levels?.Bound == true);
        InitMotionExport();
        InitMotionProject();
        if (bound)
        {
            OpenButton.Visibility = Visibility.Collapsed;
            Save.Content = T("Toepassen","Apply");
            Save.ToolTip = T("Stuur dit model en de gekozen clip terug naar de editor.",
                "Return this model and selected clip to the editor.");
        }
    }

    private void Labels()
    {
        OpenButton.Content = T("Open GLB…","Open GLB…");
        Undo.Content = T("Ongedaan","Undo");
        Redo.Content = T("Opnieuw","Redo");
        Export.Content = T("GLB opslaan…","Save GLB…");
        Export.ToolTip = T("Sla een zelfstandig GLB-bestand op  ·  Ctrl+Shift+S","Save a standalone GLB file  ·  Ctrl+Shift+S");
        ClipHeading.Text = "CLIPS";
        NameLabel.Text = T("Clipnaam","Clip name");
        NewClip.Content = T("Nieuw","New");
        Duplicate.Content = T("Kopie","Copy");
        Rename.Content = T("Hernoem","Rename");
        LengthLabel.Text = T("Duur in seconden","Duration in seconds");
        Retime.Content = T("Pas duur aan","Retime");
        Retime.ToolTip = T("Schaal de sleuteltijden op alle sporen van deze clip.","Scale all key times across this clip.");
        Hierarchy.Text = T("SELECTIE","SELECTION");
        PivotTools.Header = T("Nieuw draaipunt","New pivot");
        FindBone.ToolTip = FindHint.Text = T("Filter op naam…","Filter by name…");
        PivotLabel.Text = T("Naam van nieuw draaipunt","New pivot name");
        Offset.Content = T("Lokale verschuiving","Local offset");
        Offset.ToolTip = T("Verschuif het draaipunt ten opzichte van de rustpositie.","Offset the pivot from the local rest position.");
        Pivot.Content = T("Voeg draaipunt toe","Add pivot");
        Pivot.ToolTip = T("Voeg boven dit bot een draaipunt toe op zijn lokale rustpositie. De beweging blijft behouden.",
            "Insert a pivot above this node at its local rest position. Existing motion stays intact.");
        Fit.Content = T("In beeld","Fit view");
        ShowRig.Content = T("Skelet","Skeleton");
        ShowMesh.Content = T("Model","Model");
        CameraHelp.Text = T("Klik op een bot  ·  rechts slepen draait  ·  scrollen zoomt","Pick a joint  ·  right-drag to orbit  ·  scroll to zoom");
        TransformHeading.Text = T("LOKALE POSE","LOCAL POSE");
        Timeline.Labels = [T("Positie","Position"),T("Rotatie","Rotation"),T("Schaal","Scale")];
        Kind.ItemsSource = new[] { Timeline.Labels[0], T("Rotatie · graden","Rotation · degrees"), Timeline.Labels[2] };
        ModeLabel.Text = T("Interpolatie van dit spoor","Track interpolation");
        Mode.ItemsSource = new[] { T("Vloeiend · LINEAR","Smooth · LINEAR"), T("Vasthouden · STEP","Hold · STEP") };
        ResetValue.Content = T("Rustwaarde","Rest value");
        Delete.Content = T("Wis sleutel","Delete key");
        CopyPose.Content = T("Kopieer pose","Copy pose");
        PastePose.Content = T("Plak pose","Paste pose");
        PoseHelp.Text = T("Een pose bevat positie, rotatie en schaal van het gekozen bot.","A pose includes the selected joint’s position, rotation and scale.");
        Tint.Content = T("Pas kleur toe","Apply color");
        foreach (var code in new[] { "#F58277","#FFBC62","#F6E991","#48D5AF","#67B6FE","#B497FD","#E9ECF3","#39465D" })
        {
            var button = new Button { Background = new SolidColorBrush((Color)ColorConverter.ConvertFromString(code)),
                ToolTip = code, Padding = new Thickness(), MinHeight = 19, Height = 19 };
            System.Windows.Automation.AutomationProperties.SetName(button,code);
            button.Click += (_,_) => Hex.Text = code;
            Palette.Children.Add(button);
        }
        Start.ToolTip = T("Begin","Start");
        Previous.ToolTip = T("Vorige sleutel","Previous key");
        Next.ToolTip = T("Volgende sleutel","Next key");
        End.ToolTip = T("Einde","End");
        Loop.Content = T("Herhaal","Loop");
        Rate.ToolTip = T("Afspeelsnelheid","Playback speed");
        Snap.Content = T("Uitlijnen","Snap");
        Snap.ToolTip = T("Klik en sleep in stappen van één frame.","Snap timeline clicks and drags to full frames.");
        Go.Content = T("Ga naar","Go");
        Time.ToolTip = T("Tijd in seconden","Time in seconds");
        Timeline.ToolTip = T("Dubbelklik voor een sleutel · sleep een ruit om te verplaatsen · scrol om te zoomen · Shift + scrol om te schuiven",
            "Double-click to add a key · drag a diamond to move it · scroll to zoom · Shift + scroll to pan");
        foreach (var control in new Control[] { Start,Previous,Next,End,Time,Rate,FindBone })
            System.Windows.Automation.AutomationProperties.SetName(control,control.ToolTip.ToString());
    }

    private void Guard(Action action)
    {
        try { action(); }
        catch (Exception issue) when (issue is IOException or UnauthorizedAccessException or InvalidDataException or FormatException
            or ArgumentException or InvalidOperationException or JsonException or OverflowException or KeyNotFoundException
            or IndexOutOfRangeException or NotSupportedException)
        {
            Stop();
            if (pending && !syncing)
            {
                // Keep selection and document in sync if an invalid number prevented auto-key.
                syncing = true;
                try
                {
                    if (Clips.SelectedIndex != clipIndex) Clips.SelectedIndex = clipIndex;
                    if (Kind.SelectedIndex != (int)kind) Kind.SelectedIndex = (int)kind;
                    if (Bones.SelectedItem is RigWorkshopDocument.Bone selected && selected.Id != node)
                        Bones.SelectedItem = doc.Bones.FirstOrDefault(bone => bone.Id == node && BoneMatch(bone));
                }
                finally { syncing = false; }
            }
            Note(issue.Message,true);
        }
    }

    private void FileNote(string label,string file)
    {
        // Long paths otherwise take a second status line away from the compact pose panel.
        Note(label + " · " + (ActualHeight < 630 ? Path.GetFileName(file) : file));
        Status.ToolTip = label + " · " + file;
    }

    private void Note(string message, bool error = false)
    {
        Status.ToolTip = Status.Text = message;
        Status.Foreground = (Brush)FindResource(error ? "Failure" : "Muted");
    }

    private void LoadModel(byte[] bytes, string label, bool replace, int index = -1, int joint = -1,
        bool boundLevel = false)
    {
        var next = new RigWorkshopDocument(bytes);
        if ((uint)index >= next.Animation.Clips.Length || next.Animation.Clips[index].Error != null)
            index = Array.FindIndex(next.Animation.Clips,c => c.Error == null);
        if (index < 0) throw new InvalidDataException(next.Animation.Clips.FirstOrDefault()?.Error ?? "No playable animation.");
        if (!next.Bones.Any(b => b.Id == joint))
        {
            var nodes = next.Bones.ToDictionary(b => b.Id);
            var selected = next.Animation.Clips[index];
            // Direct catalogue opens bypass OpenLibrarySelection. Respect an explicit source joint.
            var visible = boundLevel && selected.Channels.Length > 0 ? next.Animation.FirstSkinChannel(selected) : null;
            joint = visible != null && nodes.ContainsKey(visible.Node) ? visible.Node :
                selected.Channels.Where(c => nodes.ContainsKey(c.Node))
                .OrderByDescending(c => nodes[c.Node].Joint)
                .ThenByDescending(c => c.Path == PathKind.Rotation)
                .ThenByDescending(c => c.Times.Length).FirstOrDefault()?.Node ?? next.Bones[0].Id;
        }
        Stop();
        original = next.Data;
        ReplaceProjectModel = replace;
        ModelLabel = label;
        Save.Content = replace ? T("Bijwerken","Update") : T("Toevoegen","Add to project");
        Save.ToolTip = replace ? T("Werk dit model in het geopende project bij.","Update this model in your open project.")
            : T("Voeg dit model toe aan het geopende project.","Add this model to your open project.");
        clipboard = null;
        undo.Clear();
        redo.Clear();
        var channel = next.Animation.Clips[index].Channels.FirstOrDefault(c => c.Node == joint);
        Refresh(new(next.Data,index,joint,channel?.Path ?? PathKind.Rotation,0),next);
        Timeline.ZoomTo(1);
        Note(next.Seeded ? T("Dit model had geen clips. ‘Motion 01’ is een nieuwe clip van 2 seconden.",
            "This model had no clips. ‘Motion 01’ is a new two-second clip.")
            : Timeline.ToolTip.ToString()!);
        if (levelSource is { } level)
            Note((level.Bound ? "" : T("Alleen het skelet beweegt. ","Only the skeleton moves. ")) +
                T("Ctrl+F toont alle beschikbare animaties uit dit level.","Ctrl+F shows all available animations from this level."));
    }

    private void Refresh(Snapshot state, RigWorkshopDocument next)
    {
        Stop();
        pending = false;
        var resetZoom = doc == null || clipIndex != state.Clip;
        syncing = true;
        try
        {
            doc = next;
            clipIndex = state.Clip;
            node = state.Node;
            kind = state.Kind;
            time = Math.Clamp(state.Time,0,ActiveMotion.Duration);
            var joints = doc.Bones.Count(b => b.Joint);
            var countLabel = joints == 0 ? T($"Onderdelen {doc.Bones.Length}",$"Parts {doc.Bones.Length}") :
                joints == doc.Bones.Length ? T($"Botten {joints}",$"Joints {joints}") :
                T($"Botten {joints}  ·  Onderdelen {doc.Bones.Length-joints}",$"Joints {joints}  ·  Parts {doc.Bones.Length-joints}");
            ShowRig.Content = joints > 0 ? T("Skelet","Skeleton") : T("Punten","Pivots");
            RefreshTurnTool();
            MoveLabel.Text = joints > 0 ? T("Sleep bot", "Drag joint") : T("Sleep punt", "Drag pivot");
            Hierarchy.Text = joints > 0 ? T("BOTTEN","JOINTS") : T("DELEN","PARTS");
            if (joints > 0 && joints < doc.Bones.Length) Hierarchy.Text = T("SELECTIE","SELECTION");
            var count = levelSource?.Names.Length ?? doc.Animation.Clips.Length;
            var clipLabel = count == 1 ? "1 clip" : $"{count} clips";
            Library.Content = T("Zoek clips","Find clips") + $" ({count})";
            Library.ToolTip = T("Alle clips van dit model doorzoeken  ·  Ctrl+F","Search all clips for this model  ·  Ctrl+F");
            Meta.ToolTip = Meta.Text = $"{ModelLabel}   ·   {countLabel}   ·   {clipLabel}";
            Clips.ItemsSource = doc.Animation.Clips;
            Clips.SelectedIndex = clipIndex;
            Clips.ToolTip = ActiveMotion.Name;
            ClipName.Text = ActiveMotion.Name;
            Seconds.Text = ((float)ActiveMotion.Duration).ToString("R",CultureInfo.CurrentCulture);
            DescribeTracks();
            RevealBone(doc.Bones.Single(b => b.Id == node));
            ReloadBones();
            var activeMaterial = (Materials.SelectedItem as SurfaceChoice)?.Index;
            var materials = doc.Animation.Parts.Where(p => p.MaterialIndex != null).DistinctBy(p => p.MaterialIndex)
                .Select(p => new SurfaceChoice(p.MaterialIndex!.Value,p.MaterialName ?? $"Material {p.MaterialIndex.Value+1}",p.Color)).ToArray();
            Materials.ItemsSource = materials;
            Materials.SelectedItem = materials.FirstOrDefault(m => m.Index == activeMaterial) ?? materials.FirstOrDefault();
            TintPanel.Visibility = materials.Length > 0 && !nativeMod ? Visibility.Visible : Visibility.Collapsed;
            MaterialTitle.Text = materials.Length > 0 ? T("MATERIAAL","MATERIAL") : T("Geen materiaal","No material");
            Undo.IsEnabled = undo.Count > 0;
            Redo.IsEnabled = redo.Count > 0;
            PastePose.IsEnabled = clipboard != null;
            GroupParts.Visibility = doc.CanGroup && !nativeMod ? Visibility.Visible : Visibility.Collapsed;
            RefreshMotionTarget();
            BuildMesh();
            Timeline.Duration = ActiveMotion.Duration;
            if (resetZoom) Timeline.ZoomTo(1);
            else Timeline.Pan(Timeline.Start);
            UpdateTracks();
        }
        finally { syncing = false; }
        Seek(time,kind);
        KeepMotionInView(resetZoom);
    }

    private Snapshot Current => new(Data,clipIndex,node,kind,time);
    private void Change(byte[] data, int? clip = null, int? joint = null, double? at = null, PathKind? path = null,
        bool loadingLevel = false)
    {
        if (ReadOnlyMotion && !loadingLevel) { Note(MotionTarget.Text); return; }
        var next = new RigWorkshopDocument(data);
        var index = clip ?? clipIndex;
        if (next.Animation.Clips[index].Error is string error) throw new InvalidDataException(error);
        // Keep a native clip exportable when its sole last key is moved or removed.
        if (!loadingLevel && levelSource?.Mod?.Original(NativeOrdinal(index)) is { } original &&
            Math.Abs(ActiveMotion.Duration-original.Duration) <= 1e-5 &&
            Math.Abs(next.Animation.Clips[index].Duration-original.Duration) > 1e-5)
            throw new InvalidDataException(T("Behoud de oorspronkelijke duur voor een spelanimatie.",
                "Keep the original duration for a game animation."));
        undo.Add(Current);
        while (undo.Count > 1 && (undo.Count > 40 || undo.Sum(s => (long)s.Data.Length) > 64L*1024*1024)) undo.RemoveAt(0);
        redo.Clear();
        Refresh(new(data,index,joint ?? node,path ?? kind,at ?? time),next);
        if (nativeMod)
        {
            Note(SaveMotionMod.IsEnabled ? T("Ctrl+S  ·  Project opslaan     Ctrl+E  ·  Mod exporteren",
                "Ctrl+S  ·  Save project     Ctrl+E  ·  Export mod") : MotionTarget.Text);
            return;
        }
        Note(T("Wijziging toegepast in de studio. Bewaar het model in je project of exporteer als GLB.",
            "Edit applied in Studio. Save the model to your project or export a GLB."));
    }

    private void History(List<Snapshot> source, List<Snapshot> target) => Guard(() =>
    {
        if (source.Count == 0) return;
        var state = source[^1];
        var next = new RigWorkshopDocument(state.Data);
        target.Add(Current);
        source.RemoveAt(source.Count-1);
        Refresh(state,next);
        Note(T("Geschiedenis hersteld.","History restored."));
    });
    private void UndoEdit(object sender, RoutedEventArgs e) => History(undo,redo);
    private void RedoEdit(object sender, RoutedEventArgs e) => History(redo,undo);

    private bool ConfirmDiscard() => nativeMod ? ConfirmMotionClose() : MessageBox.Show(this,T("Niet-opgeslagen wijzigingen in de studio weggooien?",
        "Discard unsaved Studio edits?"),Title,MessageBoxButton.YesNo,MessageBoxImage.Question,MessageBoxResult.No) == MessageBoxResult.Yes;

    private void OpenFile(object sender, RoutedEventArgs e) => Guard(() =>
    {
        Stop();
        if (chooseSource != null) { chooseSource(); return; }
        var picker = new OpenFileDialog { Filter = "GLB / glTF|*.glb;*.gltf" };
        if (picker.ShowDialog(this) != true || Changed && !ConfirmDiscard()) return;
        var file = picker.FileName;
        using var stream = File.OpenRead(file);
        if (stream.Length is < 1 or > GltfMaterialEdit.MaxDocumentBytes)
            throw new InvalidDataException(T("Kies een model van maximaal 128 MiB.", "Choose a model up to 128 MiB."));
        var bytes = new byte[(int)stream.Length];
        stream.ReadExactly(bytes);
        if (Path.GetExtension(file).Equals(".gltf",StringComparison.OrdinalIgnoreCase))
            bytes = GltfMaterialEdit.EmbedGltf(bytes,sidecar => GltfModels.ReadSidecar(Path.GetDirectoryName(file)!,sidecar));
        LoadModel(bytes,Path.GetFileNameWithoutExtension(file),false);
        RememberGlb(file, bytes);
        levelSource = null;
        FileNote(T("Model geopend","Model opened"),file);
        FitModel();
    });

    private void ExportModel(object sender, RoutedEventArgs e) => Guard(() =>
    {
        Stop();
        ResolvePendingPose();
        var picker = new SaveFileDialog { Filter = "GLB|*.glb", FileName = Path.GetFileNameWithoutExtension(ModelLabel) + "-studio.glb" };
        if (picker.ShowDialog(this) != true) return;
        SaveGlbCopy(picker.FileName);
    });

    // Remember the original bytes, before a static model is seeded with an animation.
    private readonly Dictionary<string,string> glbRevisions = new(StringComparer.OrdinalIgnoreCase);
    internal void RememberGlb(string path, byte[] raw)
    {
        if (Path.GetExtension(path).Equals(".glb",StringComparison.OrdinalIgnoreCase))
            glbRevisions[Path.GetFullPath(path)] = MotionProject.Hash(raw);
    }

    internal void SaveGlbCopy(string path)
    {
        Stop();
        ResolvePendingPose();
        var target = Path.GetFullPath(path);
        if (!Path.GetExtension(target).Equals(".glb",StringComparison.OrdinalIgnoreCase))
            throw new InvalidDataException(T("Kies een .glb-bestand.", "Choose a .glb file."));
        ProjectArchive.ValidatePath(Path.GetFileName(target));
        var before = File.Exists(target) ? ProjectArchive.FileHash(target) : null;
        var conflict = T("Dit model is intussen gewijzigd. Bewaar een nieuwe kopie.",
            "This model changed on disk. Save a new copy.");
        if (glbRevisions.TryGetValue(target,out var prior) && prior != before) throw new IOException(conflict);
        var temp = Path.Combine(Path.GetDirectoryName(target)!, $".sly-rig-{Guid.NewGuid():N}.tmp");
        try
        {
            using (var stream = new FileStream(temp,FileMode.CreateNew,FileAccess.Write,FileShare.None))
            {
                stream.Write(Data);
                stream.Flush(flushToDisk:true);
            }
            if (before == null) File.Move(temp,target);
            else
            {
                if (ProjectArchive.FileHash(target) != before) throw new IOException(conflict);
                File.Replace(temp,target,null);
            }
        }
        finally { if (File.Exists(temp)) File.Delete(temp); }
        RememberGlb(target,Data);
        original = Data;
        FileNote(T("GLB opgeslagen","GLB saved"),target);
    }

    private void Commit(object sender, RoutedEventArgs e) => Guard(() =>
    {
        Stop();
        ResolvePendingPose();
        SaveWholeProject = sender == SaveProject && SaveProject.Visibility == Visibility.Visible;
        DialogResult = true;
    });

    internal void EnableSourcePicker(Action choose)
    {
        chooseSource = choose;
        OpenButton.Visibility = Visibility.Visible;
        OpenButton.Content = T("Model kiezen…", "Change model…");
        OpenButton.ToolTip = T("Personages, projectmodellen en GLB of glTF  ·  Ctrl+O",
            "Characters, project models and GLB or glTF files  ·  Ctrl+O");
    }

    internal bool AcceptSourceChange()
    {
        if (Changed && !ConfirmDiscard()) return false;
        CloseWithoutCommit();
        return true;
    }

    private CancellationTokenSource? switchingClip;

    internal async Task<RigWorkshop?> ResolveCatalogClip(Func<CancellationToken, Task<RigWorkshop>> prepare)
    {
        if (switchingClip != null || !IsVisible) return null;
        using var request = new CancellationTokenSource();
        switchingClip = request;
        Stop();
        Surface.IsEnabled = false;
        Note(T("Levelanimatie laden…  Esc annuleert.", "Loading level animation…  Esc cancels."));
        void CancelLoad(object? sender, EventArgs e) => request.Cancel();
        Closed += CancelLoad;
        try
        {
            var editor = await prepare(request.Token);
            if (!request.IsCancellationRequested && IsVisible) return editor;
            editor.CloseWithoutCommit();
        }
        catch (OperationCanceledException) when (request.IsCancellationRequested)
        {
            Note(T("Laden geannuleerd.", "Loading cancelled."));
        }
        catch (Exception issue) when (RigSourcePicker.CanReport(issue)) { Note(issue.Message, true); }
        finally
        {
            Closed -= CancelLoad;
            switchingClip = null;
            Surface.IsEnabled = true;
        }
        return null;
    }

    internal void CloseWithoutCommit() { discard = true; Close(); }
    internal void CloseTest() => CloseWithoutCommit();
}
