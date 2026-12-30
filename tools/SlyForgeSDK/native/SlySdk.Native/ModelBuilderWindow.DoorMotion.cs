using System.Globalization;
using System.IO;
using System.Windows;
using System.Windows.Automation;
using System.Windows.Controls;
using System.Windows.Media.Media3D;

namespace SlySdk.Native;

public partial class ModelBuilderWindow
{
    private ModelBuilderDoorMotion[] doorMotions = [];
    private readonly List<GeometryModel3D> previewDoorParts = [];
    private ModelBuilderDoorMotion? SelectedDoorMotion => DoorMotionList.SelectedItem as ModelBuilderDoorMotion;
    private bool IsDoorPreview => DoorMotionFields.Visibility == Visibility.Visible;
    private ModelBuilderAttachmentPoint? PreviewHinge => IsDoorPreview && SelectedDoorMotion is { } motion
        ? Array.Find(attachmentPoints, point => SameName(point.Name, motion.Hinge))
        : null;

    private ModelBuilderDoorMotion? LinkedMotion => SelectedPart is { } part ?
        Array.Find(doorMotions, motion => motion.MeshParts.Contains(part.Name, StringComparer.OrdinalIgnoreCase)) : null;

    private void SelectLinkedMotion()
    {
        if (LinkedMotion is { } motion) DoorMotionList.SelectedItem = motion;
    }

    private void SelectLinkedHinge()
    {
        if (LinkedMotion is { } motion)
            AttachmentList.SelectedItem = Array.Find(attachmentPoints, point => SameName(point.Name, motion.Hinge));
    }

    private void ViewDoorClick(object sender, RoutedEventArgs e)
    {
        if (SelectedDoorMotion is not { } motion || ModelViewport.Camera is not PerspectiveCamera camera) return;
        var index = Array.FindIndex(parts, p => SameName(p.Name, motion.Part));
        if (index < 0) return;
        PartList.SelectedIndex = index;
        // Use the rest pose so scrubbing the animation cannot flip the camera to the other side.
        var body = Rect3D.Empty;
        foreach (var part in parts) body.Union(ModelBuilderDocument.Transform(part, ModelBuilderDocument.PivotOf(part)));
        var door = ModelBuilderDocument.Mesh(parts[index]).Geometry.Bounds;
        double x = door.X + door.SizeX * .5 - (body.X + body.SizeX * .5);
        double z = door.Z + door.SizeZ * .5 - (body.Z + body.SizeZ * .5);
        var outward = door.SizeX < door.SizeZ ? new Vector3D(Math.CopySign(1, x), .5, .55)
            : new Vector3D(.55, .5, Math.CopySign(1, z));
        camera.UpDirection = new Vector3D(0, 1, 0);
        camera.LookDirection = -outward;
        FrameSelection();
    }

    private void EditMountClick(object sender, RoutedEventArgs e)
    {
        if (DoorMotionHinge.SelectedItem is not string hinge) return;
        SetInspectorTab("attachment");
        AttachmentList.SelectedItem = Array.Find(attachmentPoints, point => SameName(point.Name, hinge));
        ShowMeshToolHint();
        FrameSelection();
    }

    private void PivotToHingeClick(object sender, RoutedEventArgs e) => TryEdit(() =>
    {
        if (LinkedMotion is not { } motion || SelectedPart is not { } part ||
            Array.Find(attachmentPoints, p => SameName(p.Name, motion.Hinge)) is not { } hinge) return;
        var inverse = ModelBuilderDocument.PartTransform(part);
        inverse.Invert();
        var local = inverse.Transform(hinge.Position.ToPoint());
        EditPart(item => item with { Pivot = new(local.X, local.Y, local.Z) });
        FrameSelection();
    });

    private void SetDoorMotionLabels()
    {
        DoorMotionTab.Content = T("Deuranimatie", "Door animation");
        AddDoorMotion.Content = T("＋ Beweging", "＋ Motion");
        RemoveDoorMotion.Content = T("Wis", "Remove");
        ApplyDoorMotion.Content = T("Pas beweging toe", "Apply motion");
        DoorMotionNameLabel.Text = T("Clipnaam", "Clip name");
        DoorMotionPartLabel.Text = T("Deuronderdeel", "Door part");
        DoorMotionHingeLabel.Text = T("Scharnierpunt", "Hinge point");
        DoorMotionAxisLabel.Text = T("Lokale as", "Local axis");
        DoorMotionAngleLabel.Text = T("Hoek (°)", "Angle (°)");
        DoorMotionSecondsLabel.Text = T("Duur (s)", "Time (s)");
        DoorMotionLinkedLabel.Text = T("Beweegt mee", "Moves with the door");
        DoorMotionLinkedParts.ToolTip = T("Klik op extra onderdelen die met de deur meedraaien, zoals de ruit.",
            "Click additional parts that rotate with the door, such as the window.");
        DoorMotionDirection.ItemsSource = new[] { T("Openen", "Open"), T("Sluiten", "Close") };
        DoorMotionAxis.ItemsSource = Enum.GetValues<ModelBuilderDoorAxis>();
        AutomationProperties.SetName(DoorMotionList, T("Deurbewegingen", "Door motions"));
        AutomationProperties.SetName(DoorMotionDirection, T("Previewrichting", "Preview direction"));
        AutomationProperties.SetName(DoorMotionScrub, T("Tijdlijn", "Timeline"));
        AutomationProperties.SetName(DoorMotionName, DoorMotionNameLabel.Text);
        AutomationProperties.SetName(DoorMotionPart, DoorMotionPartLabel.Text);
        AutomationProperties.SetName(DoorMotionHinge, DoorMotionHingeLabel.Text);
        AutomationProperties.SetName(DoorMotionAxis, DoorMotionAxisLabel.Text);
        AutomationProperties.SetName(DoorMotionAngle, DoorMotionAngleLabel.Text);
        AutomationProperties.SetName(DoorMotionSeconds, DoorMotionSecondsLabel.Text);
        AutomationProperties.SetName(DoorMotionLinkedParts, DoorMotionLinkedLabel.Text);
    }

    private void RebuildDoorMotions(int selected)
    {
        DoorMotionList.ItemsSource = doorMotions;
        DoorMotionList.SelectedIndex = doorMotions.Length == 0 ? -1 : Math.Clamp(selected, 0, doorMotions.Length - 1);
        UpdateDoorMotionFields();
    }

    private void UpdateDoorMotionFields()
    {
        var motion = SelectedDoorMotion;
        var freeParts = AvailableDoorParts(motion);
        var freeHinges = AvailableDoorHinges(motion);
        AddDoorMotion.IsEnabled = doorMotions.Length < ModelBuilderDocument.MaxAttachmentPoints
            && AvailableDoorParts().Length > 0 && AvailableDoorHinges().Length > 0;
        DoorMotionInputs.Visibility = motion is null ? Visibility.Collapsed : Visibility.Visible;
        DoorMotionHint.Visibility = motion is null ? Visibility.Visible : Visibility.Collapsed;
        DoorMotionList.IsEnabled = RemoveDoorMotion.IsEnabled = motion is not null;
        DoorMotionHint.Text = freeHinges.Length == 0
            ? T("Maak eerst een deurscharnier onder Koppelpunten.", "Create a door hinge under Mount points first.")
            : T("Selecteer het deuronderdeel links en voeg een beweging toe.", "Select the door part on the left and add a motion.");
        if (motion is null) return;
        DoorMotionPart.ItemsSource = freeParts;
        DoorMotionHinge.ItemsSource = freeHinges;
        DoorMotionName.Text = motion.Name;
        DoorMotionPart.SelectedItem = freeParts.FirstOrDefault(name => SameName(name, motion.Part));
        DoorMotionHinge.SelectedItem = freeHinges.FirstOrDefault(name => SameName(name, motion.Hinge));
        SetLinkedDoorChoices(motion.LinkedParts ?? []);
        DoorMotionAxis.SelectedItem = motion.Axis;
        DoorMotionAngle.Text = Number(motion.OpenDegrees);
        DoorMotionSeconds.Text = Number(motion.Seconds);
        DoorMotionDirection.SelectedIndex = 0;
        DoorMotionScrub.Value = 0;
    }

    private string[] AvailableDoorParts(ModelBuilderDoorMotion? current = null) =>
        parts.Select(part => part.Name).GroupBy(name => name, StringComparer.OrdinalIgnoreCase)
            .Where(group => group.Count() == 1
                && !doorMotions.Any(motion => motion != current && motion.MeshParts.Contains(group.Key, StringComparer.OrdinalIgnoreCase)))
            .Select(group => group.Key).ToArray();

    private void SetLinkedDoorChoices(string[] selected)
    {
        var choices = AvailableDoorParts(SelectedDoorMotion)
            .Where(name => !SameName(name, DoorMotionPart.SelectedItem as string))
            .OrderByDescending(name => selected.Contains(name, StringComparer.OrdinalIgnoreCase)).ToArray();
        DoorMotionLinkedParts.ItemsSource = choices;
        DoorMotionLinkedParts.SelectedItems.Clear();
        foreach (var choice in choices.Where(name => selected.Contains(name, StringComparer.OrdinalIgnoreCase)))
            DoorMotionLinkedParts.SelectedItems.Add(choice);
        if (DoorMotionLinkedParts.SelectedItem is { } first) DoorMotionLinkedParts.ScrollIntoView(first);
    }

    private string[] AvailableDoorHinges(ModelBuilderDoorMotion? current = null) =>
        attachmentPoints.Where(point => point.Kind == ModelBuilderAttachmentKind.Hinge
                && !doorMotions.Any(motion => motion != current && SameName(motion.Hinge, point.Name)))
            .Select(point => point.Name).ToArray();

    private void AddDoorMotionClick(object sender, RoutedEventArgs e) => TryEdit(() =>
    {
        var names = AvailableDoorParts();
        var part = names.FirstOrDefault(name => SameName(name, SelectedPart?.Name)) ?? names.FirstOrDefault();
        var hinge = AvailableDoorHinges().FirstOrDefault();
        if (part is null || hinge is null || doorMotions.Length >= ModelBuilderDocument.MaxAttachmentPoints) return;
        var stem = part[..Math.Min(part.Length, ModelBuilderDocument.MaxAttachmentName - 4)];
        var name = stem;
        for (var index = 2; doorMotions.Any(motion => SameName(motion.Name, name)); index++) name = $"{stem}_{index}";
        var newMotion = new ModelBuilderDoorMotion(name, part, hinge, ModelBuilderDoorAxis.Y, 70, .75);
        Commit(parts, PartList.SelectedIndex, VertexList.SelectedIndex,
            nextMotions: [.. doorMotions, newMotion], selectedMotion: doorMotions.Length);
    });

    private void RemoveDoorMotionClick(object sender, RoutedEventArgs e) => TryEdit(() =>
    {
        var index = DoorMotionList.SelectedIndex;
        if (index >= 0)
            Commit(parts, PartList.SelectedIndex, VertexList.SelectedIndex,
                nextMotions: doorMotions.Where((_, position) => position != index).ToArray(), selectedMotion: index);
    });

    private void ApplyDoorMotionClick(object sender, RoutedEventArgs e) => TryEdit(() =>
    {
        if (SelectedDoorMotion is not { } current) return;
        var next = ReadDoorMotionFields();
        if ((next with { LinkedParts = current.LinkedParts }) == current
            && (next.LinkedParts ?? []).SequenceEqual(current.LinkedParts ?? [])) return;
        var updated = doorMotions.ToArray();
        updated[DoorMotionList.SelectedIndex] = next;
        Commit(parts, PartList.SelectedIndex, VertexList.SelectedIndex, nextMotions: updated);
    });

    private ModelBuilderDoorMotion ReadDoorMotionFields()
    {
        if (DoorMotionPart.SelectedItem is not string part || DoorMotionHinge.SelectedItem is not string hinge
            || DoorMotionAxis.SelectedItem is not ModelBuilderDoorAxis axis)
            throw new InvalidDataException(T("Kies een deuronderdeel, scharnier en as.", "Choose a door part, hinge and axis."));
        var linked = parts.Select(item => item.Name).Where(DoorMotionLinkedParts.SelectedItems.Contains).ToArray();
        return new(DoorMotionName.Text.Trim(), part, hinge, axis,
            ReadNumber(DoorMotionAngle, SelectedDoorMotion?.OpenDegrees ?? 0), ReadNumber(DoorMotionSeconds, SelectedDoorMotion?.Seconds ?? 0),
            linked.Length == 0 ? null : linked);
    }

    private void OnDoorMotionChanged(object sender, SelectionChangedEventArgs e)
    {
        if (refreshing) return;
        refreshing = true;
        UpdateDoorMotionFields();
        refreshing = false;
        if (IsDoorPreview && SelectedDoorMotion is { } motion && LinkedMotion != motion)
            PartList.SelectedIndex = Array.FindIndex(parts, part => SameName(part.Name, motion.Part));
        UpdateDoorMotionPreview();
    }

    private void OnDoorMotionInputChanged(object sender, RoutedEventArgs e)
    {
        if (refreshing) return;
        dirty = true;
        if (sender != DoorMotionPart) return;
        refreshing = true;
        SetLinkedDoorChoices(DoorMotionLinkedParts.SelectedItems.Cast<string>().ToArray());
        refreshing = false;
    }

    private void OnDoorPreviewChanged(object sender, RoutedEventArgs e)
    {
        if (!refreshing) UpdateDoorMotionPreview();
    }

    private void UpdateDoorMotionPreview()
    {
        foreach (var previous in previewDoorParts) previous.Transform = Transform3D.Identity;
        previewDoorParts.Clear();
        if (PreviewHinge is { } hinge && SelectedDoorMotion is { } motion && MeshVisual.Content is Model3DGroup mesh)
        {
            var elapsed = DoorMotionScrub.Value;
            var transform = ModelBuilderDocument.PreviewDoorMotion(motion, hinge,
                DoorMotionDirection.SelectedIndex == 1 ? 1 - elapsed : elapsed);
            foreach (var name in motion.MeshParts)
            {
                var index = Array.FindIndex(parts, part => SameName(part.Name, name));
                if (index < 0 || index >= mesh.Children.Count || mesh.Children[index] is not GeometryModel3D model) continue;
                previewDoorParts.Add(model);
                model.Transform = transform;
            }
            var format = english ? CultureInfo.InvariantCulture : CultureInfo.GetCultureInfo("nl-BE");
            DoorMotionTime.Text = $"{(motion.Seconds * elapsed).ToString("F2", format)} s";
        }
        RenderAttachmentMarkers();
    }

    private static bool SameName(string? first, string? second) => string.Equals(first, second, StringComparison.OrdinalIgnoreCase);

    private static void RenameDoorPart(ModelBuilderDoorMotion[] motions, string oldName, string newName)
    {
        for (var index = 0; index < motions.Length; index++)
        {
            var motion = motions[index];
            if (SameName(motion.Part, oldName)) motions[index] = motion with { Part = newName };
            else if (motion.LinkedParts is { } linked && linked.Any(name => SameName(name, oldName)))
                motions[index] = motion with { LinkedParts = linked.Select(name => SameName(name, oldName) ? newName : name).ToArray() };
        }
    }

    private static void RenameDoorHinge(ModelBuilderDoorMotion[] motions, string oldName, string newName)
    {
        for (var index = 0; index < motions.Length; index++)
            if (SameName(motions[index].Hinge, oldName)) motions[index] = motions[index] with { Hinge = newName };
    }
}
