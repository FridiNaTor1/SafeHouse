using System.Globalization;
using System.IO;
using System.Runtime.CompilerServices;
using System.Windows;
using System.Windows.Automation;
using System.Windows.Controls;
using System.Windows.Controls.Primitives;
using System.Windows.Input;
using System.Windows.Media;
using System.Windows.Media.Imaging;
using System.Windows.Media.Media3D;
using Microsoft.Win32;

namespace SlySdk.Native;

public partial class ModelBuilderWindow : Window
{
    private enum MeshEditTool { Select, Vertex, Move, Rotate, Pivot, Scale, Face, Edge }
    private enum MeshScaleAxis { All, X, Y, Z }

    private sealed record Draft(ModelBuilderPart[] Parts, ModelBuilderAttachmentPoint[] AttachmentPoints,
        ModelBuilderDoorMotion[] DoorMotions, int Part, int Vertex, int Attachment, int Motion, bool Separate, int[] Points,
        MeshEditTool Tool, TopologyHit? UvHit, string? StarterName = null);

    private Draft CaptureDraft() => new(parts, attachmentPoints, doorMotions, PartList.SelectedIndex, VertexList.SelectedIndex,
        AttachmentList.SelectedIndex, DoorMotionList.SelectedIndex, PreservePartPivots.IsChecked == true, pointSelection, meshTool,
        UvOpen ? selectedFace : null);

    private readonly bool english;
    private readonly Func<string, byte[]> readPng;
    private readonly List<Draft> undo = [];
    private readonly List<Draft> redo = [];
    private readonly Dictionary<Model3D, (int Part, int[] Vertices)> hits = [];
    private readonly ConditionalWeakTable<byte[], TexturePreview> textures = new();
    private ModelBuilderPart[] parts;
    private MeshEditTool meshTool;
    private MeshScaleAxis meshScaleAxis;
    private bool refreshing = true;
    internal event Action? DraftChanged;
    private bool edited;
    private bool dirty
    {
        get => edited;
        set { edited = value; if (value) DraftChanged?.Invoke(); }
    }

    // Use the same candidate as Save to include valid, unapplied Inspector text.
    // The evolving geometry of a drag is never a recovery checkpoint.
    internal ModelBuilderDocument? CaptureRecoveryModel() =>
        refreshing || meshDrag != null || boxStart.HasValue || uvDrag != null ? null : CollectDocument();

    internal ModelBuilderDocument? SavedDocument { get; private set; }
    internal byte[]? SavedGlb { get; private set; }
    internal Action<byte[]>? ValidateProjectModel { get; init; }
    internal bool AddToScene => PlaceInScene.IsChecked == true;

    private readonly bool localPreview;
    private readonly Dictionary<string,ModelBuilderPart>? baseParts;
    private int PartLimit => localPreview ? ModelBuilderDocument.MaxPreviewParts : ModelBuilderDocument.MaxParts;
    internal ModelBuilderWindow(ModelBuilderDocument initial, bool english, Func<string, byte[]> readPng, bool existing,
        ModelBuilderDocument? linkedBase = null)
    {
        localPreview = linkedBase != null;
        baseParts = linkedBase?.Parts.ToDictionary(p => p.LocalReference ?? throw new InvalidDataException("Missing local part ID."));
        this.english = english;
        this.readPng = readPng;
        parts = initial.Parts;
        attachmentPoints = initial.AttachmentPoints ?? [];
        doorMotions = initial.DoorMotions ?? [];
        InitializeComponent();
        Width = Math.Min(Width, SystemParameters.WorkArea.Width);
        Height = Math.Min(Height, SystemParameters.WorkArea.Height);
        ModelFooter.SizeChanged += (_, _) => DockPanel.SetDock(ModelActions,
            ModelFooter.ActualWidth < 84 * FontSize ? Dock.Bottom : Dock.Right);
        InitializeTopologyEditing();
        InitializeHandles();
        SetLabels();
        InitializeInspector();
        InitializeWorkshop();
        InitializeBlender();
        if (localPreview)
        {
            Title = T("Modelbouwer \u00b7 lokaal spelmodel", "Model Builder \u00b7 linked game model");
            BuilderTitle.Text = T("Gekoppeld spelmodel", "Linked game model");
            ResetGamePart.Content = T("Herstel onderdeel", "Reset part");
            ResetGamePart.ToolTip = T("Herstel vorm, positie en materiaal uit het spel. De naam blijft behouden. Ctrl+Z maakt dit ongedaan.",
                "Restore the original shape, transform and material. Keep the name. Press Ctrl+Z to undo.");
            ResetGamePart.Visibility = Visibility.Visible;
            ExportGlb.Visibility = Visibility.Collapsed;
            PreservePartPivots.Visibility = Visibility.Collapsed;
            SaveModel.ToolTip = T("Bewaar je wijzigingen in het project. De originele bestanden blijven intact.",
                "Save your edits in the project. Original game files stay unchanged.");
        }
        SetMeshTool(MeshEditTool.Move);
        ModelName.Text = initial.Name;
        PreservePartPivots.IsChecked = initial.PreservePartPivots;
        PlaceInScene.Visibility = existing ? Visibility.Collapsed : Visibility.Visible;
        ModelViewport.Camera = new PerspectiveCamera(new Point3D(4, 3.5, 6), new Vector3D(-4, -3, -6), new Vector3D(0, 1, 0), 52);
        Rebuild(parts.Length > 0 ? 0 : -1);
        foreach (var input in new[] { PartName, PosX, PosY, PosZ, RotX, RotY, RotZ, ScaleX, ScaleY, ScaleZ,
            DimensionX, DimensionY, DimensionZ, PartPivotX, PartPivotY, PartPivotZ, VertexX, VertexY, VertexZ,
            ColorHex, UvScaleU, UvScaleV, UvOffsetU, UvOffsetV })
            input.TextChanged += (_, _) =>
            {
                if (!refreshing && meshDrag == null) dirty = true;
            };
        Loaded += (_, _) =>
        {
            PartLibrary.IsEnabled = ReadLibrary != null;
            ShowSlyReference.IsEnabled = ReadSlyReference != null;
            RefreshInspector();
            FrameModel();
            RefreshTexturePalette();
        };
        // A blank workbench draft also hides the project-placement checkbox.
        // Compare its actual contents instead of using the dialog's destination.
        string? blankName = initial.Parts.Length == 0 && initial.AttachmentPoints is not { Length: > 0 } &&
            initial.DoorMotions is not { Length: > 0 } ? initial.Name : null;
        bool initialPivots = initial.PreservePartPivots;
        Closing += (_, args) =>
        {
            if (blenderWork != null) { args.Cancel = true; blenderWork.Cancel(); return; }
            bool backAtStart = parts.Length == 0 && attachmentPoints.Length == 0 && doorMotions.Length == 0 &&
                ModelName.Text == blankName && PreservePartPivots.IsChecked == initialPivots;
            if (SavedDocument is null && dirty && !backAtStart && MessageBox.Show(this,
                T("De modelbouwer sluiten en de niet-opgeslagen wijzigingen verwijderen?", "Close the model builder and discard draft changes?"),
                Title, MessageBoxButton.YesNo, MessageBoxImage.Question, MessageBoxResult.No) != MessageBoxResult.Yes)
                args.Cancel = true;
        };
        PreviewKeyDown += (_, e) =>
        {
            if (blenderWork != null)
            {
                if (e.Key == Key.Escape) blenderWork.Cancel();
                if (e.Key is not (Key.Enter or Key.Space or Key.Tab)) e.Handled = true;
                return;
            }
            if (uvDrag != null)
            {
                if (e.Key == Key.Escape) EndUvDrag(false);
                e.Handled = true;
                return;
            }
            if (boxStart.HasValue)
            {
                if (e.Key == Key.Escape) EndPointBox(false);
                e.Handled = true;
                return;
            }
            if (e.Key == Key.Escape && meshDrag is not null) { FinishMeshDrag(save: false); e.Handled = true; return; }
            if (meshDrag is not null) { e.Handled = true; return; }
            if (e.OriginalSource is not TextBoxBase and not ComboBox && !IsDoorPreview && HandleMeshKey(e.Key))
            {
                e.Handled = true;
                return;
            }
            if (Keyboard.Modifiers != ModifierKeys.Control) return;
            if (e.Key == Key.S) { if (SaveModel.IsEnabled) SaveModelClick(this, e); e.Handled = true; }
            if (e.OriginalSource is TextBoxBase) return;
            if (e.Key == Key.Z) { ChangeHistory(undo, redo); e.Handled = true; }
            if (e.Key == Key.Y) { ChangeHistory(redo, undo); e.Handled = true; }
        };
    }

    private string T(string nl, string en) => english ? en : nl;
    private ModelBuilderPart? SelectedPart => PartList.SelectedItem as ModelBuilderPart;
    private static string Number(double value) => value.ToString("G6", CultureInfo.InvariantCulture);

    private void SetLabels()
    {
        Title = T("SlyForge SDK · Modelbouwer", "SlyForge SDK · Model Builder");
        BuilderTitle.Text = T("Modelbouwer", "Model Builder");
        PartsTitle.Text = T("Onderdelen", "Parts");
        ModelNameLabel.Text = T("Modelnaam", "Model name");
        PartNameLabel.Text = T("Onderdeelnaam", "Part name");
        ViewportCaption.Text = T("3D-weergave", "3D view");
        ShowEdges.Content = T("Randen", "Edges");
        ShowSlyReference.Content = T("Sly-referentie", "Sly reference");
        ShowSlyReference.ToolTip = T("Toon Sly in de bind pose op zijn originele schaal.", "Show Sly in the bind pose at his original scale.");
        InspectorCaption.Text = "Inspector";
        PositionLabel.Text = T("Positie · X / Y / Z", "Position · X / Y / Z");
        RotationLabel.Text = T("Rotatie (graden) · X / Y / Z", "Rotation (degrees) · X / Y / Z");
        ScaleLabel.Text = T("Schaalfactor · X / Y / Z", "Scale factor · X / Y / Z");
        DimensionsLabel.Text = T("Afmetingen (m) · X / Y / Z", "Dimensions (m) · X / Y / Z");
        PivotLabel.Text = T("Lokaal draaipunt (m) · X / Y / Z", "Local pivot (m) · X / Y / Z");
        VertexTitle.Text = T("Meshpunten", "Mesh vertices");
        SurfaceTitle.Text = T("Materiaal en UV", "Material and UV");
        UvScaleLabel.Text = T("UV-schaal · U / V", "UV scale · U / V");
        UvOffsetLabel.Text = T("UV-verschuiving · U / V", "UV offset · U / V");
        PlaceInScene.Content = T("Plaats in scène", "Place in scene");
        PreservePartPivots.Content = T("Behoud onderdelen en draaipunten", "Keep parts and pivots");
        PreservePartPivots.ToolTip = T("Bewaar elk onderdeel als apart GLB-object. Eigen draaipunten en deurclips houden onderdelen automatisch apart.",
            "Save each part as a separate GLB node. Custom pivots and door clips keep parts separate automatically.");
        Label(AddBox, "＋ Blok", "＋ Box");
        Label(AddWedge, "＋ Wig", "＋ Wedge");
        Label(AddCylinder, "＋ Cilinder", "＋ Cylinder");
        Label(AddPlane, "＋ Vlak", "＋ Plane");
        Label(PartLibrary, "Modelbibliotheek…", "Model library…");
        Label(MeshPickMode, "Selecteer", "Select");
        Label(MeshVertexMode, "Punt", "Vertex");
        Label(MeshMoveMode, "Verplaats", "Move");
        Label(MeshRotateMode, "Draai", "Rotate");
        Label(MeshPivotMode, "Pivot", "Pivot");
        Label(MeshScaleMode, "Schaal", "Scale");
        MeshPickMode.ToolTip = MeshToolHint(MeshEditTool.Select);
        MeshVertexMode.ToolTip = MeshToolHint(MeshEditTool.Vertex);
        MeshMoveMode.ToolTip = MeshToolHint(MeshEditTool.Move);
        MeshRotateMode.ToolTip = MeshToolHint(MeshEditTool.Rotate);
        MeshPivotMode.ToolTip = MeshToolHint(MeshEditTool.Pivot);
        MeshScaleMode.ToolTip = MeshToolHint(MeshEditTool.Scale);
        MeshScaleAll.ToolTip = T("Schaal alle assen proportioneel.", "Scale all axes proportionally.");
        MeshScaleX.ToolTip = T("Schaal langs de lokale X-as.", "Scale along the local X axis.");
        MeshScaleY.ToolTip = T("Schaal langs de lokale Y-as.", "Scale along the local Y axis.");
        MeshScaleZ.ToolTip = T("Schaal langs de lokale Z-as.", "Scale along the local Z axis.");
        AddBox.ToolTip = T("Voeg een blok toe aan dit model.", "Add a box to this model.");
        AddWedge.ToolTip = T("Voeg een schuine wig toe aan dit model.", "Add a wedge to this model.");
        AddCylinder.ToolTip = T("Voeg een cilinder toe aan dit model.", "Add a cylinder to this model.");
        AddPlane.ToolTip = T("Voeg een enkel vlak toe, bijvoorbeeld voor een ruit.", "Add a single plane, for example for a window.");
        PartLibrary.ToolTip = T("Bekijk project- en spelmodellen en kopieer bewerkbare projectonderdelen.",
            "Browse project and game models and copy editable project parts.");
        Label(DuplicatePart, "Kopieer", "Duplicate");
        Label(RemovePart, "Wis", "Delete");
        Label(FrameAll, "Kader alles", "Frame all");
        Label(TransformTab, "Onderdeel", "Part");
        Label(VertexTab, "Punten", "Vertices");
        Label(MaterialTab, "Materiaal", "Material");
        Label(ApplyPart, "Pas onderdeel toe", "Apply part");
        Label(ApplyDimensions, "Pas afmetingen toe", "Apply dimensions");
        Label(ApplyPartPivot, "Pas draaipunt toe", "Apply pivot");
        Label(ResetPartPivot, "Centreer", "Center pivot");
        Label(ApplyVertex, "Pas meshpunt toe", "Apply vertex");
        Label(ApplySurface, "Pas materiaal toe", "Apply material");
        Label(AddTexture, "Koppel PNG…", "Assign PNG…");
        Label(RemoveTexture, "Wis PNG", "Clear PNG");
        Label(ExportGlb, "Exporteer GLB…", "Export GLB…");
        Label(SaveModel, "Bewaar in project", "Save to project");
        UndoEdit.ToolTip = T("Ongedaan maken · Ctrl+Z", "Undo · Ctrl+Z");
        RedoEdit.ToolTip = T("Opnieuw · Ctrl+Y", "Redo · Ctrl+Y");
        SaveModel.ToolTip = T("Bewaar het bewerkbare model en de GLB in je project · Ctrl+S", "Save the editable model and its GLB in the project · Ctrl+S");
        AutomationProperties.SetName(UndoEdit, T("Ongedaan maken", "Undo"));
        AutomationProperties.SetName(RedoEdit, T("Opnieuw", "Redo"));
        AutomationProperties.SetName(ModelName, ModelNameLabel.Text);
        AutomationProperties.SetName(PartName, PartNameLabel.Text);
        AutomationProperties.SetName(VertexList, VertexTitle.Text);
        AxisNames([PosX, PosY, PosZ], PositionLabel.Text, "XYZ");
        AxisNames([RotX, RotY, RotZ], RotationLabel.Text, "XYZ");
        AxisNames([ScaleX, ScaleY, ScaleZ], ScaleLabel.Text, "XYZ");
        AxisNames([DimensionX, DimensionY, DimensionZ], DimensionsLabel.Text, "XYZ");
        AxisNames([PartPivotX, PartPivotY, PartPivotZ], PivotLabel.Text, "XYZ");
        AxisNames([VertexX, VertexY, VertexZ], VertexTitle.Text, "XYZ");
        AxisNames([UvScaleU, UvScaleV], UvScaleLabel.Text, "UV");
        AxisNames([UvOffsetU, UvOffsetV], UvOffsetLabel.Text, "UV");
        SetModelToolLabels();
        SetAttachmentLabels();
        SetDoorMotionLabels();

        void Label(Button button, string nl, string en) => button.Content = T(nl, en);
        static void AxisNames(TextBox[] fields, string label, string axes)
        {
            for (int index = 0; index < fields.Length; index++) AutomationProperties.SetName(fields[index], $"{label} · {axes[index]}");
        }
    }

    private Button[] MeshToolButtons() => [MeshPickMode, MeshVertexMode, MeshMoveMode, MeshRotateMode, MeshPivotMode, MeshScaleMode, MeshFaceMode, MeshEdgeMode];
    private Button[] MeshScaleAxisButtons() => [MeshScaleAll, MeshScaleX, MeshScaleY, MeshScaleZ];

    private void SelectMeshTool(object sender, RoutedEventArgs e)
    {
        int index = Array.IndexOf(MeshToolButtons(), sender);
        if (index >= 0) SetMeshTool((MeshEditTool)index);
    }

    private void SetMeshTool(MeshEditTool tool)
    {
        hotAxis = null;
        ModelViewport.Cursor = null;
        if (meshTool != tool) SetMeshScaleAxis(MeshScaleAxis.All);
        if (meshTool != tool && (tool == MeshEditTool.Edge || !IsPointTool)) pointSelection = SingleVertex();
        meshTool = tool;
        var buttons = MeshToolButtons();
        for (int index = 0; index < buttons.Length; index++) SetModeButton(buttons[index], index == (int)tool);
        MeshScaleAxes.Visibility = tool is MeshEditTool.Select or MeshEditTool.Face ? Visibility.Collapsed : Visibility.Visible;
        SetMeshScaleAxis(meshScaleAxis);
        CornerResize.Visibility = tool == MeshEditTool.Scale ? Visibility.Visible : Visibility.Collapsed;
        LocalAxes.Visibility = tool == MeshEditTool.Scale ? Visibility.Collapsed : Visibility.Visible;
        PivotFields.Visibility = tool == MeshEditTool.Pivot ? Visibility.Visible : Visibility.Collapsed;
        if (tool is MeshEditTool.Vertex or MeshEditTool.Edge) SetInspectorTab("vertex");
        else if (tool == MeshEditTool.Face) SetInspectorTab("face");
        else SetInspectorTab("part");
        ShowMeshToolHint();
        if (IsLoaded && tool == MeshEditTool.Pivot) InspectorScroll.ScrollToBottom();
    }

    private void SelectMeshScaleAxis(object sender, RoutedEventArgs e)
    {
        int index = Array.IndexOf(MeshScaleAxisButtons(), sender);
        if (index >= 0) SetMeshScaleAxis((MeshScaleAxis)index);
    }

    private void SetMeshScaleAxis(MeshScaleAxis axis)
    {
        meshScaleAxis = axis;
        overlay.InvalidateVisual();
        var buttons = MeshScaleAxisButtons();
        for (int index = 0; index < buttons.Length; index++) SetModeButton(buttons[index], index == (int)axis);
    }

    private void SetModeButton(Button button, bool active)
    {
        button.Background = (Brush)FindResource(active ? "Selected" : "Raised");
        button.BorderBrush = (Brush)FindResource(active ? "Warning" : "Line");
        if (button.Content is StackPanel row)
        {
            var ink = (Brush)FindResource(active ? "Warning" : "Text");
            foreach (var icon in row.Children.OfType<System.Windows.Shapes.Path>()) icon.Stroke = ink;
            foreach (var label in row.Children.OfType<TextBlock>()) label.Foreground = ink;
        }
        AutomationProperties.SetItemStatus(button, active ? T("Actief", "Active") : "");
    }

    private string MeshToolHint(MeshEditTool tool) => tool switch
    {
        MeshEditTool.Vertex => T("Shift+klik voor meer punten. Shift+sleep voor kaderselectie.", "Shift-click to toggle a vertex. Shift-drag for box selection."),
        MeshEditTool.Edge => T("Sleep een rand of as. Dubbeltik om de rand te delen.", "Drag an edge or axis. Double-click to split."),
        MeshEditTool.Move => T("Sleep het onderdeel of een as. Shift voor precisie. Esc annuleert.", "Drag a part or an axis. Shift for precision. Esc cancels."),
        MeshEditTool.Rotate => T("Sleep een ring rond het draaipunt. Ctrl voor stappen van 15°.", "Drag a ring around the pivot. Ctrl toggles 15° steps."),
        MeshEditTool.Pivot => T("Sleep het gele draaipunt of een as. Rechtsklik om het te plaatsen.", "Drag the gold pivot or an axis. Right-click to place it."),
        MeshEditTool.Scale => T("Sleep een witte hoek, gekleurde as of het midden.", "Drag a white corner, colored axis or the center."),
        MeshEditTool.Face => T("Sleep een vlakke zijde om die uit te trekken. Rechtsklik voor meer acties.", "Drag a planar face to extrude. Right-click for more actions."),
        _ => T("Klik om te selecteren. Rechtsklik voor meshgereedschap.", "Click to select. Right-click for mesh tools.")
    };

    private void ShowMeshToolHint()
    {
        BuilderStatus.Text = parts.Length == 0 && AttachmentFields.Visibility != Visibility.Visible
            ? T("Kies een vorm om te beginnen.", "Choose a shape to start.")
            : IsDoorPreview
            ? T("Sleep de tijdlijn om de beweging te bekijken. Kies Scharnier om het draaipunt aan te passen.",
                "Drag the timeline to preview motion. Choose Edit hinge to adjust the rotation center.")
            : UvOpen
            ? T("Sleep een UV-vlak. Het wiel schaalt. Esc annuleert.", "Drag a UV face. Scroll to scale. Esc cancels.")
            : AttachmentFields.Visibility == Visibility.Visible
            ? T("Sleep een as om het koppelpunt te verplaatsen.", "Drag an axis to move the mount point.")
            : MeshToolHint(meshTool);
        BuilderStatus.Foreground = (Brush)FindResource("Muted");
    }

    private void SelectInspectorTab(object sender, RoutedEventArgs e)
    {
        if (sender is not Button { Tag: string tab }) return;
        if (tab == "face") SetMeshTool(MeshEditTool.Face);
        else if (tab == "vertex") SetMeshTool(MeshEditTool.Vertex);
        else if (tab == "part" && meshTool is MeshEditTool.Face or MeshEditTool.Vertex or MeshEditTool.Edge) SetMeshTool(MeshEditTool.Move);
        else
        {
            if (tab != "part") SetMeshTool(MeshEditTool.Select);
            SetInspectorTab(tab);
            ShowMeshToolHint();
        }
    }

    private void SetInspectorTab(string tab)
    {
        if (tab != "surface" && UvOpen) SetUvOpen(false);
        if (tab != "surface") RestoreSurfacePreview();
        InspectorScroll.ScrollToTop();
        FaceFields.Visibility = tab == "face" ? Visibility.Visible : Visibility.Collapsed;
        TransformFields.Visibility = tab == "part" ? Visibility.Visible : Visibility.Collapsed;
        VertexFields.Visibility = tab == "vertex" ? Visibility.Visible : Visibility.Collapsed;
        MaterialFields.Visibility = tab == "surface" ? Visibility.Visible : Visibility.Collapsed;
        AttachmentFields.Visibility = tab == "attachment" ? Visibility.Visible : Visibility.Collapsed;
        DoorMotionFields.Visibility = tab == "door-motion" ? Visibility.Visible : Visibility.Collapsed;
        MeshTools.IsEnabled = parts.Length > 0 && !IsDoorPreview;
        if (tab == "door-motion") SelectLinkedMotion();
        if (tab == "attachment") SelectLinkedHinge();
        if (IsolatePart.IsChecked == true) ApplyIsolation();
        foreach (Button button in InspectorTabs.Children)
        {
            button.IsTabStop = Equals(button.Tag, tab);
            SetModeButton(button, button.IsTabStop);
        }
        RefreshInspector();
        UpdateDoorMotionPreview();
        MarkSelection();
    }

    private void AddPrimitive(object sender, RoutedEventArgs e)
    {
        if (parts.Length >= PartLimit || sender is not Button { Tag: string tag }
            || !Enum.TryParse<ModelBuilderShape>(tag, out var shape)) return;
        var type = shape switch
        {
            ModelBuilderShape.Box => T("Blok", "Box"), ModelBuilderShape.Wedge => T("Wig", "Wedge"),
            ModelBuilderShape.Cylinder => T("Cilinder", "Cylinder"), _ => T("Vlak", "Plane")
        };
        var part = ModelBuilderDocument.Primitive(shape, UniqueName(type), 0);
        // Keep new parts near the current selection even in a 2,048-part model.
        if (SelectedPart is { } anchor)
        {
            var p = ModelBuilderDocument.Transform(anchor, ModelBuilderDocument.PivotOf(anchor));
            part = PlacePivot(part, ModelBuilderDocument.PivotOf(part), p + new Vector3D(.35, .35, 0));
        }
        TryEdit(() =>
        {
            Commit([.. parts, part], parts.Length);
            SetMeshTool(MeshEditTool.Move);
            if (parts.Length == 1) FrameModel();
            else FrameSelection();
        });
    }

    private void DuplicatePartClick(object sender, RoutedEventArgs e) => TryEdit(() =>
    {
        if (SelectedPart is not { } part || parts.Length >= PartLimit) return;
        var copy = part with { Name = UniqueName(part.Name), Translation = part.Translation with { X = part.Translation.X + .33 } };
        Commit([.. parts, copy], parts.Length);
    });

    private void RemovePartClick(object sender, RoutedEventArgs e) => TryEdit(() =>
    {
        var index = PartList.SelectedIndex;
        if (index >= 0) Commit(parts.Where((_, position) => position != index).ToArray(), index);
    });

    private string UniqueName(string stem)
    {
        var label = stem;
        for (var number = 2; parts.Any(part => part.Name.Equals(label, StringComparison.OrdinalIgnoreCase)); number++)
            label = stem[..Math.Min(stem.Length, 83)] + " " + number;
        return label;
    }

    private void Commit(ModelBuilderPart[] next, int selected, int vertex = -1,
        ModelBuilderAttachmentPoint[]? nextAttachments = null, int? selectedAttachment = null,
        ModelBuilderDoorMotion[]? nextMotions = null, int? selectedMotion = null, bool? separate = null)
    {
        var nextPoints = nextAttachments ?? attachmentPoints;
        nextMotions ??= doorMotions;
        var name = string.IsNullOrWhiteSpace(ModelName.Text) ? "Model" : ModelName.Text.Trim();
        var preserve = separate ?? (PreservePartPivots.IsChecked == true);
        new ModelBuilderDocument(name, next, PreservePartPivots: preserve,
            AttachmentPoints: nextPoints, DoorMotions: nextMotions).Validate();
        undo.Add(CaptureDraft());
        PreservePartPivots.IsChecked = preserve;
        if (undo.Count > 32) undo.RemoveAt(0);
        redo.Clear();
        var keepPoints = selected == PartList.SelectedIndex && selected >= 0 && selected < next.Length &&
            parts[selected].Vertices.Length == next[selected].Vertices.Length && vertex == VertexList.SelectedIndex;
        parts = next;
        attachmentPoints = nextPoints;
        doorMotions = nextMotions;
        dirty = true;
        Rebuild(selected, vertex, selectedAttachment, selectedMotion, keepPoints ? pointSelection : null);
    }

    private void UndoEditClick(object sender, RoutedEventArgs e) => ChangeHistory(undo, redo);
    private void RedoEditClick(object sender, RoutedEventArgs e) => ChangeHistory(redo, undo);

    private void ChangeHistory(List<Draft> from, List<Draft> to)
    {
        if (from.Count == 0) return;
        var draft = from[^1];
        to.Add(CaptureDraft() with { StarterName = draft.StarterName == null ? null : ModelName.Text });
        if (draft.StarterName != null) ModelName.Text = draft.StarterName;
        parts = draft.Parts;
        attachmentPoints = draft.AttachmentPoints;
        doorMotions = draft.DoorMotions;
        from.RemoveAt(from.Count - 1);
        dirty = true;
        PreservePartPivots.IsChecked = draft.Separate;
        Rebuild(draft.Part, draft.Vertex, draft.Attachment, draft.Motion,
            meshTool == MeshEditTool.Edge && draft.Tool != meshTool ? null : draft.Points);
        if (UvOpen && draft.UvHit is { } hit && hit.Part == PartList.SelectedIndex)
        {
            SelectFace(hit);
            UpdateSurfacePreview();
        }
    }

    private void Rebuild(int selected, int vertex = -1, int? selectedAttachment = null, int? selectedMotion = null, int[]? points = null)
    {
        refreshing = true;
        PartList.ItemsSource = parts;
        PartList.SelectedIndex = parts.Length == 0 ? -1 : Math.Clamp(selected, 0, parts.Length - 1);
        UpdateFields(vertex);
        pointSelection = points ?? SingleVertex();
        RebuildAttachments(selectedAttachment ?? AttachmentList.SelectedIndex);
        RebuildDoorMotions(selectedMotion ?? DoorMotionList.SelectedIndex);
        refreshing = false;
        SelectFace(null);
        bool hasParts = parts.Length != 0;
        if (!hasParts)
        {
            IsolatePart.IsChecked = false;
            FindPart.Clear();
            InspectorScroll.ScrollToTop();
        }
        FrameAll.IsEnabled = FindPart.IsEnabled = ShowEdges.IsEnabled = hasParts;
        PartList.Visibility = hasParts ? Visibility.Visible : Visibility.Collapsed;
        PartsHint.Visibility = hasParts ? Visibility.Collapsed : Visibility.Visible;
        PartsHint.Text = T("Je onderdelen verschijnen hier. Kies een vorm of open je model.", "Your parts will appear here. Pick a shape or open a model.");
        MeshSnap.IsEnabled = MeshStep.IsEnabled = PlaceInScene.IsEnabled = PreservePartPivots.IsEnabled = hasParts;
        MeshTools.IsEnabled = hasParts && !IsDoorPreview;
        AddJetpack.Visibility = hasParts || localPreview ? Visibility.Visible : Visibility.Collapsed;
        RenderModel();
        ScrollToPart();
        UndoEdit.IsEnabled = undo.Count > 0;
        RedoEdit.IsEnabled = redo.Count > 0;
        DuplicatePart.IsEnabled = SelectedPart is not null && parts.Length < PartLimit;
        RemovePart.IsEnabled = SelectedPart is not null;
        var spaceForPart = parts.Length < PartLimit;
        AddJetpack.IsEnabled = parts.Length + jetpackPartCount <= PartLimit;
        UvMode.IsEnabled = SelectedPart != null;
        if (SelectedPart is null && UvOpen) SetUvOpen(false);
        foreach (var button in new[] { AddBox, AddWedge, AddCylinder, AddPlane, DuplicatePart })
        {
            button.IsEnabled = spaceForPart && (button != DuplicatePart || SelectedPart is not null);
            ToolTipService.SetShowOnDisabled(button, true);
        }
        UpdateSaveButtons();
        ShowMeshToolHint();
    }

    private void UpdateFields(int vertex = -1)
    {
        FramePart.IsEnabled = IsolatePart.IsEnabled = PartFields.IsEnabled = SelectedPart is not null;
        RefreshInspector();
        RefreshFinishGroup();
        if (localPreview)
        {
            ResetGamePart.IsEnabled = SelectedPart?.LocalReference is { } key && baseParts!.ContainsKey(key);
            PartsTitle.Text = SelectedPart is null ? T("Onderdelen","Parts") :
                ResetGamePart.IsEnabled ? T("Spelonderdeel","Game part") : T("Eigen onderdeel","Custom part");
        }
        if (SelectedPart is not { } part)
        {
            ViewportCaption.ToolTip = null;
            PartName.Text = "";
            ColorHex.Text = "";
            VertexList.ItemsSource = null;
            foreach (var field in new[] { PosX, PosY, PosZ, RotX, RotY, RotZ, ScaleX, ScaleY, ScaleZ,
                DimensionX, DimensionY, DimensionZ, PartPivotX, PartPivotY, PartPivotZ,
                VertexX, VertexY, VertexZ, UvScaleU, UvScaleV, UvOffsetU, UvOffsetV })
                field.Text = "";
            ColorSwatch.Background = null;
            UvMaterialPreview.Source = null;
            return;
        }
        PartName.Text = part.Name;
        ViewportCaption.ToolTip = part.Name;
        SetVector(part.Translation, PosX, PosY, PosZ);
        SetVector(part.Rotation, RotX, RotY, RotZ);
        SetVector(part.Scale, ScaleX, ScaleY, ScaleZ);
        SetVector(ModelBuilderDocument.PivotOf(part), PartPivotX, PartPivotY, PartPivotZ);
        var extents = LocalExtents(part);
        SetVector(new(extents.X * part.Scale.X, extents.Y * part.Scale.Y, extents.Z * part.Scale.Z), DimensionX, DimensionY, DimensionZ);
        DimensionX.IsReadOnly = extents.X == 0;
        DimensionY.IsReadOnly = extents.Y == 0;
        DimensionZ.IsReadOnly = extents.Z == 0;
        ColorHex.Text = part.Hex;
        ColorSwatch.Background = new SolidColorBrush(ModelBuilderDocument.ReadColor(part.Hex));
        UvScaleU.Text = Number(part.UvScale.U);
        UvScaleV.Text = Number(part.UvScale.V);
        UvOffsetU.Text = Number(part.UvOffset.U);
        UvOffsetV.Text = Number(part.UvOffset.V);
        VertexList.ItemsSource = Enumerable.Range(1, part.Vertices.Length).Select(index => T($"Punt {index}", $"Vertex {index}")).ToArray();
        VertexList.SelectedIndex = Math.Clamp(vertex, 0, part.Vertices.Length - 1);
        RemoveTexture.IsEnabled = part.Png is not null;
        RefreshTextureOrigin();
        UpdateVertexFields();
    }

    private void OnPartChanged(object sender, SelectionChangedEventArgs e)
    {
        if (refreshing) return;
        RestoreSurfacePreview();
        UvMode.IsEnabled = SelectedPart != null;
        if (SelectedPart is null && UvOpen) SetUvOpen(false);
        refreshing = true;
        UpdateFields();
        pointSelection = SingleVertex();
        refreshing = false;
        DuplicatePart.IsEnabled = SelectedPart is not null && parts.Length < PartLimit;
        RemovePart.IsEnabled = SelectedPart is not null;
        SelectFace(null);
        if (IsDoorPreview) SelectLinkedMotion();
        if (IsolatePart.IsChecked == true) { ApplyIsolation(); FrameSelection(); }
        MarkSelection();
        ScrollToPart();
    }

    private void OnVertexChanged(object sender, SelectionChangedEventArgs e)
    {
        if (refreshing) return;
        pointSelection = SingleVertex();
        UpdateVertexFields();
        MarkSelection();
    }

    private void UpdateVertexFields()
    {
        if (SelectedPart is { } part && VertexList.SelectedIndex is var index && index >= 0)
        {
            bool previous = refreshing;
            refreshing = true;
            SetVector(part.Vertices[index], VertexX, VertexY, VertexZ);
            refreshing = previous;
        }
    }

    private static void SetVector(ModelBuilderPoint point, TextBox x, TextBox y, TextBox z)
    {
        Show(x, point.X);
        Show(y, point.Y);
        Show(z, point.Z);
        static void Show(TextBox input, double value)
        {
            input.Text = Number(value);
            string full = value.ToString("R", CultureInfo.InvariantCulture);
            input.ToolTip = full == input.Text ? null : full;
        }
    }

    // The compact Inspector rounds to six significant digits. Preserve source precision on
    // untouched coordinates, including baked primitives and non-axis-aligned wheel pivots.
    private double ReadNumber(TextBox field, double previous) => field.Text == Number(previous) ? previous : ReadNumber(field);
    private ModelBuilderPoint ReadVector(TextBox x, TextBox y, TextBox z, ModelBuilderPoint previous) =>
        new(ReadNumber(x, previous.X), ReadNumber(y, previous.Y), ReadNumber(z, previous.Z));

    private double ReadNumber(TextBox field)
    {
        if ((double.TryParse(field.Text, NumberStyles.Float, CultureInfo.InvariantCulture, out var value)
            || double.TryParse(field.Text, NumberStyles.Float, CultureInfo.GetCultureInfo(T("nl-BE", "en-US")), out value))
            && double.IsFinite(value)) return value;
        throw new InvalidDataException(T("Vul geldige getallen in, bijvoorbeeld 1,25.", "Enter valid numbers, for example 1.25."));
    }

    private ModelBuilderPart WithVertex(ModelBuilderPart part)
    {
        var index = VertexList.SelectedIndex;
        if (index < 0) return part;
        var value = ReadVector(VertexX, VertexY, VertexZ, part.Vertices[index]);
        if (part.Vertices[index] == value) return part;
        var delta = value.ToPoint() - part.Vertices[index].ToPoint();
        var edited = EditPoints(part, i => i == index ? value : OffsetMeshPoint(part.Vertices[i], delta));
        CheckTriangles(part, edited);
        return edited;
    }

    private ModelBuilderPart WithTransform(ModelBuilderPart part)
    {
        var edited = part with
        {
            Name = PartName.Text.Trim(), Translation = ReadVector(PosX, PosY, PosZ, part.Translation),
            Rotation = ReadVector(RotX, RotY, RotZ, part.Rotation), Scale = ReadVector(ScaleX, ScaleY, ScaleZ, part.Scale)
        };
        if (edited.Rotation == part.Rotation && edited.Scale == part.Scale) return edited;
        var pivot = ModelBuilderDocument.PivotOf(part);
        var positionEdit = edited.Translation.ToPoint() - part.Translation.ToPoint();
        return PlacePivot(edited, pivot, ModelBuilderDocument.Transform(part, pivot) + positionEdit);
    }

    private static ModelBuilderPoint LocalExtents(ModelBuilderPart part) => new(
        part.Vertices.Max(p => p.X) - part.Vertices.Min(p => p.X),
        part.Vertices.Max(p => p.Y) - part.Vertices.Min(p => p.Y),
        part.Vertices.Max(p => p.Z) - part.Vertices.Min(p => p.Z));

    private static ModelBuilderPart PlacePivot(ModelBuilderPart part, ModelBuilderPoint pivot, Point3D worldPosition)
    {
        var shift = worldPosition - ModelBuilderDocument.Transform(part, pivot);
        var translation = part.Translation.ToPoint() + shift;
        return part with { Translation = new(translation.X, translation.Y, translation.Z) };
    }

    private ModelBuilderPart WithDimensions(ModelBuilderPart part)
    {
        var extents = LocalExtents(part);
        var scale = new ModelBuilderPoint(DimensionScale(DimensionX, extents.X, part.Scale.X),
            DimensionScale(DimensionY, extents.Y, part.Scale.Y), DimensionScale(DimensionZ, extents.Z, part.Scale.Z));
        scale = ConstrainDimensions(part.Scale, scale);
        if (scale == part.Scale) return part;
        var pivot = ModelBuilderDocument.PivotOf(part);
        return PlacePivot(part with { Scale = scale }, pivot, ModelBuilderDocument.Transform(part, pivot));
    }

    private double DimensionScale(TextBox field, double extent, double currentScale)
    {
        if (extent == 0 || field.Text == Number(extent * currentScale)) return currentScale;
        var dimension = ReadNumber(field);
        if (dimension <= 0) throw new InvalidDataException(T("Vul een positieve afmeting in.", "Enter a positive dimension."));
        return dimension / extent;
    }

    private ModelBuilderPart WithSurface(ModelBuilderPart part) => part with
    {
        Hex = ColorHex.Text.Trim(), UvScale = new(ReadNumber(UvScaleU, part.UvScale.U), ReadNumber(UvScaleV, part.UvScale.V)),
        UvOffset = new(ReadNumber(UvOffsetU, part.UvOffset.U), ReadNumber(UvOffsetV, part.UvOffset.V))
    };

    private void ApplyPartClick(object sender, RoutedEventArgs e) => TryEdit(() => EditPart(WithTransform));
    private void ApplyDimensionsClick(object sender, RoutedEventArgs e) => TryEdit(() => EditPart(WithDimensions));
    private void ApplyPartPivotClick(object sender, RoutedEventArgs e) => TryEdit(() =>
        EditPart(part => part with { Pivot = ReadVector(PartPivotX, PartPivotY, PartPivotZ, ModelBuilderDocument.PivotOf(part)) }));
    private void ResetPartPivotClick(object sender, RoutedEventArgs e) => TryEdit(() =>
        EditPart(part => part with { Pivot = null }));
    private void ApplyVertexClick(object sender, RoutedEventArgs e) => TryEdit(() => EditPart(WithVertex));
    private void ApplySurfaceClick(object sender, RoutedEventArgs e) => TryEdit(() => EditFinish(WithSurface));

    private void EditPart(Func<ModelBuilderPart, ModelBuilderPart> change)
    {
        if (SelectedPart is not { } part) return;
        var next = change(part);
        if (next == part) return;
        if (IsPointTool) CheckTriangles(part, next);
        var updated = parts.ToArray();
        updated[PartList.SelectedIndex] = next;
        var motions = doorMotions.ToArray();
        if (part.Name != next.Name) RenameDoorPart(motions, part.Name, next.Name);
        Commit(updated, PartList.SelectedIndex, VertexList.SelectedIndex, nextMotions: motions);
    }

    private void ResetGamePartClick(object sender, RoutedEventArgs e) => TryEdit(() =>
    {
        if (SelectedPart?.LocalReference is not { } key || baseParts == null || !baseParts.TryGetValue(key,out var basis)) return;
        var restored = parts.ToArray();
        restored[PartList.SelectedIndex] = basis with { Name = SelectedPart.Name };
        Commit(restored,PartList.SelectedIndex);
    });

    private void AddTextureClick(object sender, RoutedEventArgs e) => TryEdit(() =>
    {
        var picker = new OpenFileDialog { Filter = "PNG|*.png", CheckFileExists = true };
        if (picker.ShowDialog(this) != true) return;
        ApplyPartTexture(readPng(picker.FileName));
    });

    internal void ApplyPartTexture(byte[] png)
    {
        _ = ReadTexture(png);
        EditFinish(part => WithSurface(part) with { Png = png });
        RefreshTexturePalette();
    }

    private void RemoveTextureClick(object sender, RoutedEventArgs e) => TryEdit(() => EditFinish(part => WithSurface(part) with { Png = null }));

    private sealed class TexturePreview(BitmapSource source)
    {
        private Color tint;
        private BitmapSource? tintedImage;
        internal BitmapSource Source { get; } = source;

        internal BitmapSource Surface(Color color)
        {
            if (tintedImage is null || tint != color)
            {
                tint = color;
                tintedImage = GltfBaseColor.StyleImage(Source, color, "OPAQUE", 0);
            }
            return tintedImage;
        }
    }

    private TexturePreview ReadTexture(byte[] bytes) => textures.GetValue(bytes, data =>
    {
        if (data.Length is 0 or > ModelBuilderDocument.MaxPartPngBytes)
            throw new InvalidDataException(T("Een albedo-PNG mag maximaal 4 MiB zijn.", "An albedo PNG may be up to 4 MiB."));
        using var buffer = new MemoryStream(data, false);
        var decoder = BitmapDecoder.Create(buffer, BitmapCreateOptions.PreservePixelFormat, BitmapCacheOption.None);
        if (decoder is not PngBitmapDecoder || (long)decoder.Frames[0].PixelWidth * decoder.Frames[0].PixelHeight > 4_194_304)
            throw new InvalidDataException(T("Kies een PNG van maximaal 4 megapixels.", "Choose a PNG with up to 4 megapixels."));
        var image = new CachedBitmap(decoder.Frames[0], BitmapCreateOptions.PreservePixelFormat, BitmapCacheOption.OnLoad);
        image.Freeze();
        return new TexturePreview(image);
    });

    private void RenderModel()
    {
        RestoreSurfacePreview();
        var mesh = new Model3DGroup();
        hits.Clear();
        int triangles = 0;
        for (int index = 0; index < parts.Length; index++)
        {
            var part = parts[index];
            var (geometry, vertices) = ModelBuilderDocument.Mesh(part);
            var material = new DiffuseMaterial(SelectBrush(part));
            var model = new GeometryModel3D(geometry, material) { BackMaterial = material };
            mesh.Children.Add(model);
            hits[model] = (index, vertices);
            triangles += geometry.TriangleIndices.Count / 3;
        }
        MeshVisual.Content = mesh;
        ApplyIsolation();
        UpdateSlyReferencePlacement();
        ViewportCaption.Text = parts.Length == 0 ? T("Leeg werkvlak", "Blank canvas") : T("3D-weergave", "3D view");
        MeshBudget.Text = T($"{parts.Length}/{PartLimit} onderdelen · {triangles} driehoeken",
            $"{parts.Length}/{PartLimit} parts · {triangles} triangles");
        MarkSelection();
        UpdateDoorMotionPreview();
    }

    private Brush SelectBrush(ModelBuilderPart part)
    {
        var color = ModelBuilderDocument.ReadColor(part.Hex);
        if (part.Png is not { } png) return new SolidColorBrush(color);
        var brush = new ImageBrush(ReadTexture(png).Surface(color))
        {
            Stretch = Stretch.Fill, TileMode = TileMode.Tile,
            Viewport = new Rect(0, 0, 1, 1), ViewportUnits = BrushMappingMode.Absolute
        };
        brush.Freeze();
        return brush;
    }

    private void MarkSelection()
    {
        var edges = new Point3DCollection();
        var vertex = new Point3DCollection();
        var cornerHandles = new Point3DCollection();
        var index = PartList.SelectedIndex;
        if (index >= 0 && index < parts.Length && MeshVisual.Content is Model3DGroup mesh && index < mesh.Children.Count)
        {
            var part = parts[index];
            var geometry = (MeshGeometry3D)((GeometryModel3D)mesh.Children[index]).Geometry;
            var points = geometry.Positions;
            if (ShowEdges.IsChecked == true && !IsDoorPreview)
                for (int corner = 0; corner < points.Count; corner += 3)
                {
                    edges.Add(points[corner]); edges.Add(points[corner + 1]);
                    edges.Add(points[corner + 1]); edges.Add(points[corner + 2]);
                    edges.Add(points[corner + 2]); edges.Add(points[corner]);
                }
            if (VertexList.SelectedIndex >= 0 && !IsDoorPreview && (meshTool is MeshEditTool.Vertex or MeshEditTool.Pivot || AttachmentFields.Visibility == Visibility.Visible))
                vertex.Add(ModelBuilderDocument.Transform(part, part.Vertices[VertexList.SelectedIndex]));
            if (!IsDoorPreview && IsPointTool)
                cornerHandles = new Point3DCollection(part.Vertices.Select(point => ModelBuilderDocument.Transform(part, point)));
            if (meshDrag is null && MaterialFields.Visibility == Visibility.Visible) UpdateSurfacePreview();
        }
        RefreshPointPanel();
        SelectedEdges.Points = edges;
        MeshCornerHandles.Points = cornerHandles;
        SelectedVertex.Points = vertex;
        UseAttachmentVertex.IsEnabled = vertex.Count > 0;
        UseAttachmentPivot.IsEnabled = SelectedPart is not null;
        PivotToHinge.Visibility = !IsDoorPreview && LinkedMotion is not null ? Visibility.Visible : Visibility.Collapsed;
        if (meshTool == MeshEditTool.Pivot && VertexList.SelectedIndex >= 0)
            PivotToVertex.Content = T($"Plaats op punt {VertexList.SelectedIndex + 1}", $"Place at vertex {VertexList.SelectedIndex + 1}");
        overlay.InvalidateVisual();
    }

    private void SelectMesh(object sender, MouseButtonEventArgs e)
    {
        if (UvOpen && ModelViewport.Viewport is { } viewport && FindTopologyHit(viewport, e.GetPosition(viewport)) is { } face)
        {
            SelectFace(face);
            UpdateSurfacePreview();
            return;
        }
        if (ActiveTool is MeshEditTool.Face or MeshEditTool.Edge || ModelViewport.Viewport is not { } view || FindModelVertex(view, e.GetPosition(view)) is not { } target) return;
        PartList.SelectedIndex = target.Part;
        VertexList.SelectedIndex = target.Vertex;
    }

    private void OnEdgesChanged(object sender, RoutedEventArgs e) => MarkSelection();
    private void FrameModelClick(object sender, RoutedEventArgs e)
    {
        IsolatePart.IsChecked = false;
        ApplyIsolation();
        FrameModel();
    }
    private void FrameModel()
    {
        if (MeshVisual.Content?.Bounds is { IsEmpty: false } bounds) ModelViewport.ZoomExtents(bounds, 0);
    }

    private void OnModelNameChanged(object sender, TextChangedEventArgs e)
    {
        if (refreshing) return;
        dirty = true;
        UpdateSaveButtons();
    }

    private void UpdateSaveButtons() =>
        SaveModel.IsEnabled = ExportGlb.IsEnabled = parts.Length > 0 && !string.IsNullOrWhiteSpace(ModelName.Text);

    private void ChangeExportLayout(object sender, RoutedEventArgs e) => dirty = true;

    private ModelBuilderDocument CollectDocument()
    {
        var current = parts.ToArray();
        var points = attachmentPoints.ToArray();
        var motions = doorMotions.ToArray();
        if (DoorMotionList.SelectedIndex >= 0) motions[DoorMotionList.SelectedIndex] = ReadDoorMotionFields();
        if (SelectedPart is { } part)
        {
            var pendingPivot = ReadVector(PartPivotX, PartPivotY, PartPivotZ, ModelBuilderDocument.PivotOf(part));
            var source = pendingPivot == ModelBuilderDocument.PivotOf(part) ? part : part with { Pivot = pendingPivot };
            var nextPart = WithSurface(WithTransform(WithVertex(source)));
            var extents = LocalExtents(part);
            var active = LocalExtents(nextPart);
            var scale = new ModelBuilderPoint(
                Pending(DimensionX, extents.X * part.Scale.X, active.X, nextPart.Scale.X),
                Pending(DimensionY, extents.Y * part.Scale.Y, active.Y, nextPart.Scale.Y),
                Pending(DimensionZ, extents.Z * part.Scale.Z, active.Z, nextPart.Scale.Z));
            scale = ConstrainDimensions(nextPart.Scale, scale);
            if (scale != nextPart.Scale)
            {
                var pivot = ModelBuilderDocument.PivotOf(nextPart);
                nextPart = PlacePivot(nextPart with { Scale = scale }, pivot, ModelBuilderDocument.Transform(nextPart, pivot));
            }
            double Pending(TextBox field, double old, double extent, double current) =>
                field.Text == Number(old) ? current : DimensionScale(field, extent, current);
            if (MatchFinish.IsChecked == true && part.Hex != nextPart.Hex)
                for (int i = 0; i < current.Length; i++)
                    if (SameFinish(part, current[i])) current[i] = current[i] with { Hex = nextPart.Hex };
            current[PartList.SelectedIndex] = nextPart;
            if (part.Name != nextPart.Name) RenameDoorPart(motions, part.Name, nextPart.Name);
        }
        if (SelectedAttachment is { } point)
        {
            var nextPoint = ReadAttachmentFields();
            points[AttachmentList.SelectedIndex] = nextPoint;
            if (point.Name != nextPoint.Name) RenameDoorHinge(motions, point.Name, nextPoint.Name);
        }
        return new ModelBuilderDocument(ModelName.Text.Trim(), current, PreservePartPivots: PreservePartPivots.IsChecked == true,
            AttachmentPoints: points.Length == 0 ? null : points, DoorMotions: motions.Length == 0 ? null : motions);
    }

    private void SaveModelClick(object sender, RoutedEventArgs e) => TryEdit(() =>
    {
        if (!SaveModel.IsEnabled) return;
        var document = CollectDocument();
        var glb = localPreview ? document.BuildLocalPreview() : document.BuildGlb();
        ValidateProjectModel?.Invoke(glb);
        SavedDocument = document;
        SavedGlb = glb;
        DialogResult = true;
    });

    private void ExportGlbClick(object sender, RoutedEventArgs e) => TryEdit(() =>
    {
        if (localPreview || !ExportGlb.IsEnabled) return;
        var document = CollectDocument();
        var glb = document.BuildGlb();
        var filename = string.Join("-", document.Name.Split(Path.GetInvalidFileNameChars(), StringSplitOptions.RemoveEmptyEntries));
        var picker = new SaveFileDialog { FileName = filename + ".glb", Filter = "Binary glTF|*.glb", DefaultExt = ".glb",
            CreateTestFile = false, OverwritePrompt = true };
        if (picker.ShowDialog(this) != true) return;
        AssetFileExport.Write(picker.FileName, ".glb", stream => stream.Write(glb),
            T("Kies een nieuw .glb-bestand.", "Choose a new .glb file."));
        BuilderStatus.Text = T($"GLB geëxporteerd · {picker.FileName}", $"GLB exported · {picker.FileName}");
    });

    private void TryEdit(Action apply)
    {
        try { apply(); }
        catch (Exception issue) when (issue is IOException or InvalidDataException or UnauthorizedAccessException
            or ArgumentException or FormatException or NotSupportedException)
        {
            BuilderStatus.Text = issue.Message;
            BuilderStatus.Foreground = (Brush)FindResource("Failure");
        }
    }
}
