using System.Windows;
using System.Windows.Automation;
using System.Windows.Controls;
using System.Windows.Input;
using System.Windows.Media.Media3D;

namespace SlySdk.Native;

public partial class ModelBuilderWindow
{
    private void SetModelToolLabels()
    {
        LocalAxes.Content = T("Lokaal", "Local");
        LocalAxes.ToolTip = T("Volg de gedraaide assen van het onderdeel. Schalen gebruikt altijd lokale assen.",
            "Follow the rotated axes of the selected part. Scale always uses local axes.");
        PivotToHinge.Content = T("Plaats pivot op scharnier", "Move pivot to hinge");
        UseAttachmentPivot.Content = T("Plaats op draaipunt", "Place at part pivot");
        EditMount.Content = T("Scharnier…", "Edit hinge");
        ViewDoor.Content = T("Toon deur", "View door");
        ViewDoor.ToolTip = T("Richt de camera op de buitenkant van de deur.", "View the door from the outside.");
        MatchPartRotation.Content = T("Neem rotatie over", "Match part rotation");
        MatchPartRotation.ToolTip = T("Neem bij plaatsing ook de lokale assen van het onderdeel over.",
            "When placing the mount, also match the selected part’s local axes.");
        FramePart.Content = T("Focus · F", "Focus · F");
        FramePart.ToolTip = T("Kader het gekozen onderdeel. Rechts slepen draait de camera, het wiel zoomt.",
            "Frame the selected part. Right-drag to orbit, scroll to zoom.");
        IsolatePart.Content = T("Isoleer · I", "Isolate · I");
        IsolatePart.ToolTip = T("Toon alleen het geselecteerde onderdeel. De export blijft volledig.",
            "Show only the selected part. Export still includes every part.");
        MeshSnap.Content = T("Stappen", "Snap");
        MeshSnap.ToolTip = MeshStep.ToolTip = T(
            "Kies de verplaatsingsstap. Rotatie gebruikt 15° en schaal 10%. Houd Ctrl vast om te wisselen.",
            "Choose a distance step. Rotation uses 15° and scale uses 10%. Hold Ctrl to toggle.");
        AutomationProperties.SetName(MeshStep, T("Verplaatsingsstap", "Snap distance"));
        FindPartLabel.Text = T("Zoek onderdeel", "Find part");
        AutomationProperties.SetName(FindPart, FindPartLabel.Text);
        PivotToVertex.Content = T("Plaats op gekozen punt", "Place at selected vertex");
        MeshFaceMode.Content = T("Zijde", "Face");
        FaceTab.Content = T("Zijden", "Faces");
        ExtrudeLabel.Text = T("Afstand (m)", "Distance (m)");
        InsetLabel.Text = T("Insprong (%)", "Inset (%)");
        AutomationProperties.SetName(ExtrudeDistance, ExtrudeLabel.Text);
        AutomationProperties.SetName(InsetAmount, InsetLabel.Text);
        ExtrudeFace.Content = T("Uittrekken", "Extrude");
        InsetFace.Content = T("Inspringen", "Inset");
        AddFacePoint.Content = T("Voeg hier een punt toe", "Add vertex here");
        SplitFaceEdge.Content = T("Splits dichtstbijzijnde rand", "Split nearest edge");
        MirrorLabel.Text = T("Spiegel onderdeel rond draaipunt", "Mirror part about pivot");
        FlipNormal.Content = T("Keer alle normalen om", "Flip all normals");

        InitPointTools();
        string[] labels = ["Q", "V", "W", "E", "P", "R", "B", "G"];
        var buttons = MeshToolButtons();
        for (int i = 0; i < buttons.Length; i++)
        {
            var button = buttons[i];
            button.ToolTip = $"{button.Content}  ·  {labels[i]}\n{MeshToolHint((MeshEditTool)i)}";
            AutomationProperties.SetAcceleratorKey(button, labels[i]);
            ToolTipService.SetInitialShowDelay(button, 240);
        }
        DrawToolIcons();
        MeshScaleAll.ToolTip = T("Vrij slepen of proportioneel schalen", "Free drag or proportional scale");
        foreach (var axis in MeshScaleAxisButtons().Skip(1))
            axis.ToolTip = T($"Beperk slepen tot {axis.Content}. Schalen gebruikt de lokale as.",
                $"Constrain dragging to {axis.Content}. Scaling uses the local axis.");
        PartList.ToolTip = T("F om te focussen · I om te isoleren · Ctrl+D om te kopiëren · Del om te wissen",
            "F to frame · I to isolate · Ctrl+D to duplicate · Del to delete");
    }

    private bool HandleMeshKey(Key key)
    {
        if (parts.Length == 0 && key is not (Key.NumPad1 or Key.NumPad3 or Key.NumPad7 or Key.NumPad0) &&
            !(key == Key.Delete && AttachmentFields.IsVisible)) return false;
        if (key == Key.A && Keyboard.Modifiers == ModifierKeys.Control && IsPointTool)
        {
            SelectPointsClick(AllVertices, new());
            return true;
        }
        if (key == Key.D && Keyboard.Modifiers == ModifierKeys.Control && PartFields.IsEnabled)
        {
            DuplicatePartClick(this, new());
            return true;
        }
        if (Keyboard.Modifiers != ModifierKeys.None) return false;
        switch (key)
        {
            case Key.U when UvMode.IsEnabled: ToggleUvClick(UvMode, new()); break;
            case Key.NumPad1: ViewPreset(ViewFront, new()); break;
            case Key.NumPad3: ViewPreset(ViewSide, new()); break;
            case Key.NumPad7: ViewPreset(ViewTop, new()); break;
            case Key.NumPad0: ViewPreset(ViewThreeQuarter, new()); break;
            case Key.Q: SetMeshTool(MeshEditTool.Select); break;
            case Key.W: SetMeshTool(MeshEditTool.Move); break;
            case Key.E: SetMeshTool(MeshEditTool.Rotate); break;
            case Key.R: SetMeshTool(MeshEditTool.Scale); break;
            case Key.V: SetMeshTool(MeshEditTool.Vertex); break;
            case Key.P: SetMeshTool(MeshEditTool.Pivot); break;
            case Key.G: SetMeshTool(MeshEditTool.Edge); break;
            case Key.B: SetMeshTool(MeshEditTool.Face); break;
            case Key.I when IsolatePart.IsEnabled: ToggleIsolation(); break;
            case Key.F: FrameSelection(); break;
            case Key.Delete when AttachmentFields.IsVisible: RemoveAttachmentClick(this, new()); break;
            case Key.Delete when IsPointTool || meshTool == MeshEditTool.Face:
                BuilderStatus.Text = T("Ctrl+Z herstelt de mesh. Kies Verplaats om een volledig onderdeel te wissen.",
                    "Ctrl+Z reverts a mesh edit. Switch to Move to delete a whole part.");
                break;
            case Key.Delete: RemovePartClick(this, new()); break;
            case Key.X or Key.Y or Key.Z:
                var axis = key == Key.X ? MeshScaleAxis.X : key == Key.Y ? MeshScaleAxis.Y : MeshScaleAxis.Z;
                SetMeshScaleAxis(meshScaleAxis == axis ? MeshScaleAxis.All : axis);
                break;
            default: return false;
        }
        return true;
    }

    private void ScrollToPart()
    {
        if (SelectedPart is { } part) PartList.ScrollIntoView(part);
    }

    private void FindPartChanged(object sender, TextChangedEventArgs e)
    {
        string filter = FindPart.Text.Trim();
        if (filter.Length == 0) return;
        var index = Array.FindIndex(parts, p => p.Name.Contains(filter, StringComparison.OrdinalIgnoreCase));
        if (index >= 0)
        {
            PartList.SelectedIndex = index;
            ScrollToPart();
            ShowMeshToolHint();
        }
        else BuilderStatus.Text = T("Geen onderdeel gevonden.", "No matching part.");
    }

    private void FramePartClick(object sender, RoutedEventArgs e) => FrameSelection();
    private void FrameSelection()
    {
        int selected = PartList.SelectedIndex;
        if (MeshVisual.Content is not Model3DGroup mesh || selected < 0 || selected >= mesh.Children.Count) return;
        var bounds = mesh.Children[selected].Bounds;
        if (bounds.IsEmpty) return;
        // Allow breathing room around handles. A custom off-centre hinge must remain reachable.
        if (ActiveTool is MeshEditTool.Pivot or MeshEditTool.Scale or MeshEditTool.Rotate)
            bounds.Union(ModelBuilderDocument.Transform(parts[selected], ModelBuilderDocument.PivotOf(parts[selected])));
        if (EditingMount) bounds.Union(SelectedAttachment!.Position.ToPoint());
        var margin = .12 * Math.Max(.05, Math.Max(bounds.SizeX, Math.Max(bounds.SizeY, bounds.SizeZ)));
        ModelViewport.ZoomExtents(new Rect3D(bounds.X - margin, bounds.Y - margin, bounds.Z - margin,
            bounds.SizeX + 2 * margin, bounds.SizeY + 2 * margin, bounds.SizeZ + 2 * margin), 0);
    }

    private void ToggleIsolation()
    {
        IsolatePart.IsChecked = IsolatePart.IsChecked != true;
        IsolatePartClick(this, new());
    }

    private void IsolatePartClick(object sender, RoutedEventArgs e)
    {
        ApplyIsolation();
        if (IsolatePart.IsChecked == true) FrameSelection();
        else FrameModel();
    }

    private void ApplyIsolation()
    {
        if (MeshVisual.Content is not Model3DGroup group) return;
        int selected = PartList.SelectedIndex;
        for (int i = 0; i < group.Children.Count; i++)
        {
            var model = (GeometryModel3D)group.Children[i];
            if (IsolatePart.IsChecked == true && selected != i &&
                !(IsDoorPreview && SelectedDoorMotion is { } motion &&
                motion.MeshParts.Contains(parts[i].Name, StringComparer.OrdinalIgnoreCase))) model.Geometry = null;
            else if (model.Geometry is null) model.Geometry = ModelBuilderDocument.Mesh(parts[i]).Geometry;
        }
    }

    private void PivotToVertexClick(object sender, RoutedEventArgs e) => TryEdit(() =>
        EditPart(part => part with { Pivot = part.Vertices[VertexList.SelectedIndex] }));
}
