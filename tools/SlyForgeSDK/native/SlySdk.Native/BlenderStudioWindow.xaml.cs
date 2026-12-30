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
    internal sealed record Draft(byte[] Glb, JetpackRecipe Recipe, byte[]? Builder = null);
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
            ? new(Resource("pro.glb"), new() { Name = "Astra Jetpack Pro", Clip = 0, Color = "#2392FF", HalfSpanCm = 9.348 })
            : new(Resource("glb"), new() { Clip = 0, Color = "#33D7FF", HalfSpanCm = 9.35 }, Resource("json"));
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
        BlendFile.IsEnabled = blender != null;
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
        Install(start ?? Starter(), true);
        saved = current;
        ready = true;
        Buttons();
        Sections();
        LayoutForWidth(Width);
        ShowMessage(existing
            ? T("Je bewerkt het geopende jetpackproject.","Editing the open jetpack project.")
            : T("Wijzig een onderdeel of test de jetpack met F5.","Edit a part or press F5 to test the jetpack."));
        timer.Tick += Animate;
        Loaded += (_,_) => { Fit(); Resume(true); };
        Closed += (_,_) => { timer.Stop(); timer.Tick -= Animate; };
        IsVisibleChanged += (_,_) => RefreshTimer();
    }

    private string T(string nl, string en) => english ? en : nl;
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
        bool replace = current?.Glb != next.Glb;
        if (replace)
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
                PartSearch.Clear();
                CompactParts.ItemsSource = rows;
                Filter();
                Clips.ItemsSource = new[] { T("Geen animatie","No animation") }
                    .Concat(animation?.Clips.Select(c => c.Name) ?? []).ToArray();
                PulseButton.IsEnabled = blender != null && animation == null && rows.Any(r => r.Label.StartsWith("Nozzle_",StringComparison.Ordinal));
                ModelHint.Text = $"{parts.Length} " + T("onderdelen","parts") + "   ·   " +
                    $"{current.Glb.Length / 1024d:0.#} KiB";
                MeshCount.Text = $"{itemsVertexCount():N0} " + T("punten","vertices") + "   ·   " +
                    $"{parts.Sum(p => p.Triangles):N0} " + T("driehoeken","triangles");
                int itemsVertexCount() => parts.Sum(p => p.Geometry.Positions.Count);
                Pick(selected);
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
        if (!ready || updating || job != null || value == current.Recipe) return;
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
        Install(from[^1],false);
        to.Add(previous);
        from.RemoveAt(from.Count-1);
        lastControl = null;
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
        void Option(string name, bool pro, string detail)
        {
            var choice = new MenuItem { Header = name, ToolTip = detail };
            choice.Click += (_, _) => SelectTemplate(pro);
            menu.Items.Add(choice);
        }
        Option("Astra Pro", true, T("Met UV-texturen, bewegende turbines en geluid.",
            "Textured body, moving turbines and sound effects."));
        Option("Astra Classic", false, T("Licht model dat je per onderdeel kunt aanpassen.",
            "Lightweight model with individually editable parts."));
        menu.IsOpen = true;
    }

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
        if (!store(this,current,copy)) return;
        saved = current;
        PlaytestRequested = launch;
        DialogResult = true;
    });
    private void ApplyDesign(object sender, RoutedEventArgs e) => Commit(false, Keyboard.Modifiers.HasFlag(ModifierKeys.Shift));
    private void StartWorld(object sender, RoutedEventArgs e) => Commit(true);
    private void SaveAsset(object sender, RoutedEventArgs e) => Protect(() =>
    {
        if (asset?.Invoke(this,current,true) != true) return;
        saved = current;
        DialogResult = true;
    });
    private void ClosingStudio(object? sender, CancelEventArgs e)
    {
        if (closing) return;
        if (job != null) { e.Cancel = true; job.Cancel(); return; }
        if (!Dirty) return;
        var answer = MessageBox.Show(this,T("Wil je je wijzigingen in een jetpackproject bewaren?",
            "Save your edits to a jetpack project?"),"Model Studio",MessageBoxButton.YesNoCancel,
            MessageBoxImage.Question, MessageBoxResult.Cancel);
        e.Cancel = answer != MessageBoxResult.No;
        if (answer == MessageBoxResult.Yes) Dispatcher.BeginInvoke(() => Commit(false));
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
        CompactParts.Visibility = CompactTemplate.Visibility = compact ? Visibility.Visible : Visibility.Collapsed;
        BackendBadge.Visibility = width < 900 ? Visibility.Collapsed : Visibility.Visible;
        ModelName.Width = width < 920 ? 132 : 188;
        Message.MaxHeight = width < 980 ? 48 : 59;
        Clips.Width = width < 905 ? 123 : 171;
    }
}
