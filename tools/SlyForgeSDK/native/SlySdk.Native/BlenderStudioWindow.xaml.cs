using System.ComponentModel;
using System.IO;
using System.Text.Json.Nodes;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Controls.Primitives;
using System.Windows.Input;
using System.Windows.Media;
using System.Windows.Media.Media3D;
using System.Windows.Threading;
using Microsoft.Win32;

namespace SlySdk.Native;

// Everything in this window is a draft. The main window commits only a validated
// snapshot, either as a model asset or as an independently buildable guest.
public partial class BlenderStudioWindow : Window
{
    internal sealed record Draft(byte[] Glb, JetpackRecipe Recipe, byte[]? Builder = null, bool Jetpack = false)
    {
        internal static Draft Model(string name, byte[] glb, byte[]? source = null) =>
            new(glb, new() { Name = name[..Math.Min(name.Length,48)], Flames = false }, source);

        // Only a source that actually reproduces this GLB may replace its
        // geometry. A texture, rig or Blender edit can invalidate the sidecar.
        internal ModelBuilderDocument? EditableSource()
        {
            if (Jetpack || Builder is not { Length: > 0 }) return null;
            try
            {
                var doc = ModelBuilderDocument.Read(Builder);
                return doc.BuildGlb().AsSpan().SequenceEqual(Glb) ? doc : null;
            }
            catch (Exception ex) when (ex is InvalidDataException or System.Text.Json.JsonException or ArgumentException)
            { return null; }
        }
    }
    internal delegate bool Store(BlenderStudioWindow owner, Draft value, bool copy);
    internal delegate (Model3DGroup? Body, Matrix3D Pose) Placement(SafeHouseGadgetModels.Attachment attachment);
    private sealed record Row(int Index, string Label, Brush Swatch);

    private readonly bool english;
    private readonly bool existing;
    private readonly Func<GltfModels.Part,Brush> brush;
    private readonly Placement placement;
    private readonly Store store;
    private readonly Store? asset;
    private readonly string? blender = BlenderBackend.Locate();
    private readonly List<Draft> undo = [], redo = [];
    private readonly DispatcherTimer timer = new(DispatcherPriority.Background) { Interval = TimeSpan.FromMilliseconds(33) };
    private CancellationTokenSource? job;
    private Draft current = null!;
    private Draft saved = null!;
    private bool ready, updating, closing;
    private string? lastControl;
    private long lastChange;
    private int selected;
    private Row[] rows = [];
    private GltfModels.Part[] parts = [];
    private GltfAnimation? animation;
    private bool Dirty => saved != current;
    private bool HasModel => parts.Length != 0;
    private bool IsJetpack => HasModel && current.Jetpack;
    private Draft Blank() => Draft.Model(ModelBuilderDocument.Blank(english).Name, []);
    internal bool PlaytestRequested { get; private set; }
    internal Draft Design => current;
    internal static Draft Starter(bool pro = true)
    {
        static byte[] Resource(string extension)
        {
            using var source = typeof(BlenderStudioWindow).Assembly.GetManifestResourceStream("SlyForge.Modeling.Astra." + extension)
                ?? throw new InvalidDataException("Astra jetpack source is missing.");
            using var data = new MemoryStream();
            source.CopyTo(data);
            return data.ToArray();
        }
        return pro
            ? new(Resource("pro.glb"), new() { Name = "Astra Jetpack Pro", Clip = 0, Color = "#2392FF", HalfSpanCm = 9.348 }, Jetpack: true)
            : new(Resource("glb"), new() { Clip = 0, Color = "#33D7FF", HalfSpanCm = 9.35 }, Resource("json"), Jetpack: true);
    }

    internal BlenderStudioWindow(Window owner, bool english, Draft? start, bool existing,
        Func<GltfModels.Part,Brush> brush, Placement placement, Store store, Store? asset)
    {
        this.english = english;
        this.existing = existing;
        this.brush = brush;
        this.placement = placement;
        this.store = store;
        this.asset = asset;
        InitializeComponent();
        Owner = owner;
        Translate(this);
        Title = "SlyForge   ·   Model Studio";
        var area = SystemParameters.WorkArea;
        Width = Math.Min(Width, area.Width);
        Height = Math.Min(Height, area.Height);
        BackendName.Text = blender == null ? T("Blender ontbreekt","Blender unavailable") : "Blender 4.5";
        BackendBadge.ToolTip = blender ?? T("Installeer Blender 4.5 LTS om de Blender-gereedschappen te gebruiken.",
            "Install Blender 4.5 LTS to enable Blender tools.");
        foreach (var panel in new[] { ModelOptions, UvOptions, MotionOptions })
            foreach (var action in Tree(panel).OfType<Button>().Where(b => b.Tag is string tag &&
                Enum.TryParse<BlenderBackend.Tool>(tag, out _)))
                if (blender == null) { action.IsEnabled = false; action.ToolTip = BackendBadge.ToolTip; ToolTipService.SetShowOnDisabled(action,true); }
        StoreAsset.Visibility = asset != null ? Visibility.Visible : Visibility.Collapsed;
        StoreAsset.ToolTip = T("Voeg een kopie als GLB toe aan het huidige project.","Add a GLB copy to the current project.");
        if (existing)
        {
            SaveProject.Content = T("Project bijwerken","Update project");
            SaveProject.ToolTip = T("Met Shift sla je een nieuw project op.","Hold Shift to save a new project.");
            var menu = new ContextMenu();
            var copy = new MenuItem { Header = T("Als nieuw jetpackproject opslaan…","Save as new jetpack project…") };
            copy.Click += (_,_) => Commit(false, true);
            menu.Items.Add(copy);
            SaveProject.ContextMenu = menu;
        }
        CreateInspector();
        ViewModel.IsChecked = TabModel.IsChecked = true;
        Install(start ?? Blank(), true);
        saved = current;
        ready = true;
        Buttons();
        Sections();
        LayoutForWidth(Width);
        ShowMessage(IsJetpack
            ? existing ? T("Je bewerkt het geopende jetpackproject.","Editing the open jetpack project.")
                       : T("Wijzig een onderdeel of test de jetpack met F5.","Edit a part or press F5 to test the jetpack.")
            : HasModel ? T("Je bewerkt een kopie van het model.","Editing a copy of the model.") : EmptyHint);
        timer.Tick += Animate;
        Loaded += (_,_) => { Fit(); Resume(true); };
        Closed += (_,_) => { timer.Stop(); timer.Tick -= Animate; };
        IsVisibleChanged += (_,_) => RefreshTimer();
    }

    private string T(string nl, string en) => english ? en : nl;
    private string EmptyHint => T("Kies een vorm of open een GLB-bestand.","Choose a shape or open a GLB file.");
    private static IEnumerable<DependencyObject> Tree(DependencyObject root)
    {
        yield return root;
        foreach (var child in LogicalTreeHelper.GetChildren(root).OfType<DependencyObject>().ToList())
            foreach (var item in Tree(child)) yield return item;
    }
    private void Translate(DependencyObject root)
    {
        string Text(string s) => s.IndexOf('|') is int pos && pos >= 0 ? T(s[..pos],s[(pos+1)..]) : s;
        foreach (var item in Tree(root).ToArray())
        {
            if (item is FrameworkElement { ToolTip: string hint } ui) ui.ToolTip = Text(hint);
            if (item is ContentControl { Content: string label } control) control.Content = Text(label);
            if (item is TextBlock block && block.Text.Contains('|')) block.Text = Text(block.Text);
        }
    }

    private void Install(Draft next, bool frame)
    {
        bool replace = current == null || current.Glb != next.Glb || current.Jetpack != next.Jetpack;
        if (replace && next.Glb.Length == 0)
        {
            parts = [];
            rows = [];
            animation = null;
            selected = 0;
        }
        else if (replace)
        {
            var bytes = PlayerGlbBuffer.Pack(next.Glb);
            BlenderBackend.ValidateSource(bytes);
            var json = GltfMaterialEdit.ReadDocument(bytes, out _);
            var anim = json["animations"] is JsonArray { Count: > 0 } ? GltfModels.ReadAnimation(bytes) : null;
            var items = (anim?.Parts ?? GltfModels.Read(bytes)).ToArray();
            if (items.Length == 0) throw new InvalidDataException(T("Geen zichtbare onderdelen.","No visible parts."));
            var nodes = json["nodes"]!.AsArray();
            var labels = items.Select((p, i) => new Row(i, p.NodeOrdinal >= 0 && nodes[p.NodeOrdinal]?["name"]?.GetValue<string>() is { Length: > 0 } name
                 ? name : p.MaterialName ?? T($"Onderdeel {i+1}",$"Part {i+1}"), new SolidColorBrush(p.Color))).ToArray();
            var key = selected < rows.Length ? rows[selected].Label : null;
            int pick = Array.FindIndex(labels, x => x.Label == key);
            selected = pick >= 0 ? pick : 0;
            if (next.Recipe.Clip < -1 || next.Recipe.Clip >= (anim?.Clips.Length ?? 0))
                next = next with { Recipe = next.Recipe with { Clip = -1 } };
            next = next with { Glb = bytes };
            parts = items;
            animation = anim;
            rows = labels;
        }
        current = next;
        updating = true;
        try
        {
            if (replace)
            {
                BuildScene();
                SetModelControls();
                PartSearch.Clear();
                CompactParts.ItemsSource = rows;
                Filter();
                Clips.ItemsSource = new[] { T("Geen animatie","No animation") }
                    .Concat(animation?.Clips.Select(c => c.Name) ?? []).ToArray();
                PulseButton.IsEnabled = IsJetpack && blender != null && animation == null && rows.Any(r => r.Label.StartsWith("Nozzle_",StringComparison.Ordinal));
                ModelHint.Text = HasModel ? $"{parts.Length} " + (parts.Length == 1 ? T("onderdeel","part") : T("onderdelen","parts")) +
                    $"   ·   {current.Glb.Length / 1024d:0.#} KiB" : T("Begin met een vorm of bouw zelf een model uit onderdelen.",
                        "Start with a shape or build a model from parts.");
                MeshCount.Text = $"{itemsVertexCount():N0} " + T("punten","vertices") + "   ·   " +
                    $"{parts.Sum(p => p.Triangles):N0} " + T("driehoeken","triangles");
                int itemsVertexCount() => parts.Sum(p => p.Geometry.Positions.Count);
                if (HasModel) Pick(selected);
                else
                {
                    SceneLabel.Text = T("Lege scène","Empty scene");
                    SceneLabel.ToolTip = null;
                    SurfaceName.Text = ColorValue.Text = "";
                    UvAlbedo.Source = null;
                    UvDrawing.Children.Clear();
                    ShowMessage(EmptyHint);
                }
            }
            SyncSettings();
            if (replace || Clips.SelectedIndex != current.Recipe.Clip + 1)
            {
                Clips.SelectedIndex = current.Recipe.Clip + 1;
                SyncClip();
            }
        }
        finally { updating = false; }
        ApplyPlacement();
        ResetExhaust();
        RenderFrame();
        if (frame && IsLoaded) Fit();
        Buttons();
    }

    private void SetModelControls()
    {
        if (!HasModel || (!IsJetpack && (ViewBody.IsChecked == true || TabFx.IsChecked == true)))
        {
            ViewModel.IsChecked = TabModel.IsChecked = true;
            View.Visibility = Visibility.Visible;
            UvBoard.Visibility = Visibility.Collapsed;
            Sections();
        }
        EmptyTools.Visibility = HasModel ? Visibility.Collapsed : Visibility.Visible;
        BlenderTools.Visibility = HasModel ? Visibility.Visible : Visibility.Collapsed;
        EditParts.Content = HasModel ? T("Onderdelen bewerken…","Edit parts…") : T("Model bouwen…","Build model…");
        CompactParts.Visibility = HasModel ? CompactTemplate.Visibility : Visibility.Collapsed;
        PartSearch.IsEnabled = ModelName.IsEnabled = HasModel;
        FocusButton.IsEnabled = ViewUV.IsEnabled = TabUV.IsEnabled = TabMotion.IsEnabled = HasModel;
        GlbFile.IsEnabled = StoreAsset.IsEnabled = TimelineBar.IsEnabled = HasModel;
        BlendFile.IsEnabled = HasModel && blender != null;
        MountOptions.Visibility = ViewBody.Visibility = TabFx.Visibility = PulseButton.Visibility =
            JetpackMotionHint.Visibility = Launch.Visibility = SaveProject.Visibility = IsJetpack ? Visibility.Visible : Visibility.Collapsed;
        MotionHint.Text = IsJetpack
            ? T("De gekozen clip speelt tijdens het vliegen.","The selected clip plays during flight.")
            : T("Kies een clip onderaan of maak een animatie op de tijdlijn.","Choose a clip below or create an animation on the timeline.");
    }

    private void Replace(Draft next, bool frame = false)
    {
        var old = current;
        if (old == next) return;
        try { Install(next,frame); }
        catch
        {
            if (current != old) Install(old,true);
            throw;
        }
        Remember(old, null);
    }
    private void Configure(JetpackRecipe value, string? group = null)
    {
        if (!ready || !HasModel || updating || job != null || value == current.Recipe) return;
        var old = current;
        current = current with { Recipe = value };
        Remember(old,group);
    }
    private void Remember(Draft old, string? group)
    {
        long now = Environment.TickCount64;
        if (group == null || lastControl != group || now - lastChange > 600)
        {
            undo.Add(old);
            while (undo.Count > 1 && (undo.Count > 60 || undo.SelectMany(x => new[] { x.Glb,x.Builder })
                        .Distinct().Sum(b => b?.LongLength ?? 0) > 112L*1024*1024)) undo.RemoveAt(0);
        }
        lastControl = group;
        lastChange = now;
        redo.Clear();
        Buttons();
    }
    private void History(List<Draft> from, List<Draft> to)
    {
        if (from.Count == 0 || job != null) return;
        var previous = current;
        var target = from[^1];
        Install(target,!HasModel || target.Glb.Length == 0 || target.Jetpack != current.Jetpack);
        to.Add(previous);
        from.RemoveAt(from.Count-1);
        lastControl = null;
        if (HasModel) ShowMessage(T("Hersteld","Restored") + "   ·   " + current.Recipe.Name);
        Buttons();
    }
    private void UndoEdit(object sender, RoutedEventArgs e) => Protect(() => History(undo,redo));
    private void RedoEdit(object sender, RoutedEventArgs e) => Protect(() => History(redo,undo));
    private void Buttons()
    {
        UndoButton.IsEnabled = undo.Count > 0;
        RedoButton.IsEnabled = redo.Count > 0;
        Title = (Dirty ? "●  " : "") + "SlyForge   ·   Model Studio   /   " + current.Recipe.Name;
    }
    private void ShowMessage(string text, bool warn = false)
    {
        Message.Text = text.Split('\n')[0].Trim();
        Message.ToolTip = text;
        Message.Foreground = (Brush)FindResource(warn ? "Warning" : "Muted");
    }
    private void Protect(Action action)
    {
        if (job != null) return;
        try { action(); } catch (Exception issue) { ShowMessage(issue.Message,true); }
    }

    private void NewFromTemplate(object sender, RoutedEventArgs e)
    {
        var menu = new ContextMenu { PlacementTarget = (Button)sender, Placement = PlacementMode.Bottom };
        var empty = new MenuItem { Header = T("Leeg model","Blank model"), IsEnabled = HasModel };
        empty.Click += (_,_) => NewModel();
        menu.Items.Add(empty);
        menu.Items.Add(new Separator());
        void Option(string name, bool pro, string detail)
        {
            var choice = new MenuItem { Header = name, ToolTip = detail };
            choice.Click += (_, _) => SelectTemplate(pro);
            menu.Items.Add(choice);
        }
        Option(T("Voorbeeld · Astra Pro","Example · Astra Pro"), true, T("Met UV-texturen, bewegende turbines en geluid.",
            "Textured body, moving turbines and sound effects."));
        Option(T("Voorbeeld · Astra Classic","Example · Astra Classic"), false, T("Licht model dat je per onderdeel kunt aanpassen.",
            "Lightweight model with individually editable parts."));
        menu.IsOpen = true;
    }

    private void NewModel() => Protect(() =>
    {
        if (!HasModel) return;
        Replace(Blank(),true);
        ShowMessage(T("Lege scène. Met Ctrl+Z herstel je het vorige model.","Empty scene. Use Ctrl+Z to restore the previous model."));
    });

    private void SelectTemplate(bool pro) => Protect(() =>
    {
        Replace(Starter(pro),true);
        ViewModel.IsChecked = true;
        TabModel.IsChecked = true;
        Resume(true);
        ShowMessage(T("Nieuw ontwerp. Ctrl+Z brengt je vorige model terug.","New design. Use Ctrl+Z to restore the previous model."));
    });
    private void Commit(bool launch, bool copy = false) => Protect(() =>
    {
        if (!HasModel) { ShowMessage(EmptyHint); return; }
        if (!IsJetpack)
        {
            if (launch) ShowMessage(T("F5 is beschikbaar voor jetpackprojecten.","F5 is available for jetpack projects."));
            else SaveGlb(this,new());
            return;
        }
        if (!store(this,current,copy)) return;
        saved = current;
        PlaytestRequested = launch;
        DialogResult = true;
    });
    private void ApplyDesign(object sender, RoutedEventArgs e) => Commit(false, Keyboard.Modifiers.HasFlag(ModifierKeys.Shift));
    private void StartWorld(object sender, RoutedEventArgs e) => Commit(true);
    private void SaveAsset(object sender, RoutedEventArgs e) => Protect(() =>
    {
        if (!HasModel || asset?.Invoke(this,current,true) != true) return;
        saved = current;
        DialogResult = true;
    });
    private void ClosingStudio(object? sender, CancelEventArgs e)
    {
        if (closing) return;
        if (job != null) { e.Cancel = true; job.Cancel(); return; }
        if (!Dirty) return;
        if (!HasModel)
        {
            e.Cancel = MessageBox.Show(this,T("De scène is leeg. Sluiten en de vorige bewerkingen vergeten?",
                "The scene is empty. Close and discard earlier edits?"),"Model Studio",MessageBoxButton.OKCancel,
                MessageBoxImage.Question, MessageBoxResult.Cancel) != MessageBoxResult.OK;
            return;
        }
        var prompt = IsJetpack ? T("Wil je je wijzigingen in een jetpackproject bewaren?", "Save your edits to a jetpack project?")
            : T("Wil je het model opslaan als GLB?","Save the model as a GLB file?");
        var answer = MessageBox.Show(this,prompt,"Model Studio",MessageBoxButton.YesNoCancel,
            MessageBoxImage.Question, MessageBoxResult.Cancel);
        e.Cancel = answer != MessageBoxResult.No;
        if (answer == MessageBoxResult.Yes) Dispatcher.BeginInvoke(() =>
        {
            bool model = !IsJetpack;
            Commit(false);
            if (model && !Dirty) Close();
        });
        else closing = !e.Cancel;
    }
    private void KeyCommand(object sender, KeyEventArgs e)
    {
        if (e.Handled || !ready) return;
        if (job != null)
        {
            if (e.Key == Key.Escape) { job.Cancel(); e.Handled = true; }
            return;
        }
        var typing = Keyboard.FocusedElement is TextBoxBase;
        if (e.Key == Key.F5) Commit(true);
        else if (Keyboard.Modifiers == ModifierKeys.Control)
        {
            if (e.Key == Key.S) Commit(false);
            else if (e.Key == Key.O) OpenGlb(this, e);
            else if (e.Key == Key.N) NewModel();
            else if (!typing && e.Key == Key.Z) UndoEdit(this,e);
            else if (!typing && e.Key == Key.Y) RedoEdit(this,e);
            else return;
        }
        else if (!typing && Keyboard.Modifiers == ModifierKeys.None)
        {
            if (e.Key == Key.F) Fit();
            else if (e.Key == Key.Space && Keyboard.FocusedElement is not ButtonBase) Play(this,e);
            else return;
        }
        else return;
        e.Handled = true;
    }

    private void WindowResized(object sender,SizeChangedEventArgs e)
    {
        if (ready) LayoutForWidth(e.NewSize.Width);
    }
    private void LayoutForWidth(double width)
    {
        bool compact = width < 1040;
        PartsColumn.Width = new GridLength(compact ? 0 : width < 1200 ? 181 : 209);
        PartsPane.Visibility = compact ? Visibility.Collapsed : Visibility.Visible;
        InspectorColumn.Width = new GridLength(width < 905 ? 283 : 311);
        CompactTemplate.Visibility = compact ? Visibility.Visible : Visibility.Collapsed;
        CompactParts.Visibility = compact && HasModel ? Visibility.Visible : Visibility.Collapsed;
        BackendBadge.Visibility = width < 900 ? Visibility.Collapsed : Visibility.Visible;
        ModelName.Width = width < 920 ? 132 : 188;
        Message.MaxHeight = width < 980 ? 48 : 59;
        Clips.Width = width < 905 ? 123 : 171;
    }
}
