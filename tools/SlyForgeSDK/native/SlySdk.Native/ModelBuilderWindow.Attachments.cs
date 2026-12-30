using System.IO;
using System.Windows;
using System.Windows.Automation;
using System.Windows.Controls;
using System.Windows.Media.Media3D;

namespace SlySdk.Native;

public partial class ModelBuilderWindow
{
    private sealed record AttachmentChoice(ModelBuilderAttachmentKind Kind, string Label);

    private ModelBuilderAttachmentPoint[] attachmentPoints = [];
    private ModelBuilderAttachmentPoint? SelectedAttachment => AttachmentList.SelectedItem as ModelBuilderAttachmentPoint;

    private void SetAttachmentLabels()
    {
        AttachmentTab.Content = T("Koppelpunten", "Mount points");
        AddAttachment.Content = T("＋ Punt", "＋ Point");
        RemoveAttachment.Content = T("Wis punt", "Remove point");
        AttachmentHint.Text = T("Voeg een punt toe voor een zitplaats, instap of scharnier.",
            "Add a point for a seat, an entry or a hinge.");
        AttachmentNameLabel.Text = T("Naam", "Name");
        AttachmentKindLabel.Text = T("Type", "Type");
        AttachmentPositionLabel.Text = T("Lokale positie (m) · X / Y / Z", "Local position (m) · X / Y / Z");
        AttachmentRotationLabel.Text = T("Lokale rotatie (°) · X / Y / Z", "Local rotation (°) · X / Y / Z");
        ApplyAttachment.Content = T("Pas koppelpunt toe", "Apply mount point");
        UseAttachmentVertex.Content = T("Neem gekozen meshpunt", "Use selected vertex");
        UseAttachmentVertex.ToolTip = T("Klik eerst op de mesh om het dichtstbijzijnde punt te kiezen.",
            "Click the mesh first to choose its nearest vertex.");
        AttachmentKind.ItemsSource = new AttachmentChoice[]
        {
            new(ModelBuilderAttachmentKind.Seat, T("Zitplaats", "Seat")),
            new(ModelBuilderAttachmentKind.Interaction, T("Instap / interactie", "Entry / interaction")),
            new(ModelBuilderAttachmentKind.Hinge, T("Scharnier / as", "Hinge / axle")),
            new(ModelBuilderAttachmentKind.Light, T("Lichtpunt", "Light mount"))
        };
        AutomationProperties.SetName(AttachmentList, T("Koppelpunten", "Mount points"));
        AutomationProperties.SetName(AttachmentName, AttachmentNameLabel.Text);
        AutomationProperties.SetName(AttachmentKind, AttachmentKindLabel.Text);
        NameAxes([AttachmentPosX, AttachmentPosY, AttachmentPosZ], T("Lokale positie", "Local position"));
        NameAxes([AttachmentRotX, AttachmentRotY, AttachmentRotZ], T("Lokale rotatie", "Local rotation"));

        static void NameAxes(TextBox[] fields, string label)
        {
            for (int index = 0; index < fields.Length; index++) AutomationProperties.SetName(fields[index], $"{label} · {"XYZ"[index]}");
        }
    }

    private void RebuildAttachments(int selected)
    {
        AttachmentList.ItemsSource = attachmentPoints;
        AttachmentList.SelectedIndex = attachmentPoints.Length == 0 ? -1 : Math.Clamp(selected, 0, attachmentPoints.Length - 1);
        UpdateAttachmentFields();
    }

    private void UpdateAttachmentFields()
    {
        MatchPartRotation.IsChecked = false;
        var point = SelectedAttachment;
        AddAttachment.IsEnabled = attachmentPoints.Length < ModelBuilderDocument.MaxAttachmentPoints;
        RemoveAttachment.IsEnabled = point is not null;
        AttachmentInputs.Visibility = point is null ? Visibility.Collapsed : Visibility.Visible;
        AttachmentHint.Visibility = point is null ? Visibility.Visible : Visibility.Collapsed;
        if (point is null) return;
        AttachmentName.Text = point.Name;
        AttachmentKind.SelectedItem = AttachmentKind.Items.Cast<AttachmentChoice>().Single(item => item.Kind == point.Kind);
        SetVector(point.Position, AttachmentPosX, AttachmentPosY, AttachmentPosZ);
        SetVector(point.Rotation, AttachmentRotX, AttachmentRotY, AttachmentRotZ);
    }

    private void OnAttachmentChanged(object sender, SelectionChangedEventArgs e)
    {
        if (refreshing) return;
        refreshing = true;
        UpdateAttachmentFields();
        refreshing = false;
        RenderAttachmentMarkers();
    }

    private void OnAttachmentInputChanged(object sender, RoutedEventArgs e)
    {
        if (!refreshing) dirty = true;
    }

    private void AddAttachmentClick(object sender, RoutedEventArgs e) => TryEdit(() =>
    {
        if (attachmentPoints.Length >= ModelBuilderDocument.MaxAttachmentPoints) return;
        var names = attachmentPoints.Select(point => point.Name).ToHashSet(StringComparer.OrdinalIgnoreCase);
        names.UnionWith(parts.Select(part => part.Name));
        names.Add(ModelName.Text.Trim());
        var name = "seat";
        for (var index = 2; names.Contains(name); index++) name = $"seat-{index}";
        var bounds = MeshVisual.Content?.Bounds ?? Rect3D.Empty;
        var center = bounds.IsEmpty ? default : new ModelBuilderPoint(
            bounds.X + bounds.SizeX / 2, bounds.Y + bounds.SizeY / 2, bounds.Z + bounds.SizeZ / 2);
        if (SelectedPart is { } selected)
        {
            var pivot = ModelBuilderDocument.Transform(selected, ModelBuilderDocument.PivotOf(selected));
            center = new(pivot.X, pivot.Y, pivot.Z);
        }
        var point = new ModelBuilderAttachmentPoint(name, ModelBuilderAttachmentKind.Seat, center, default);
        Commit(parts, PartList.SelectedIndex, VertexList.SelectedIndex, [.. attachmentPoints, point], attachmentPoints.Length);
    });

    private void RemoveAttachmentClick(object sender, RoutedEventArgs e) => TryEdit(() =>
    {
        var index = AttachmentList.SelectedIndex;
        if (index >= 0)
            Commit(parts, PartList.SelectedIndex, VertexList.SelectedIndex,
                attachmentPoints.Where((_, position) => position != index).ToArray(), index);
    });

    private void ApplyAttachmentClick(object sender, RoutedEventArgs e) => TryEdit(ApplyAttachmentFields);

    private void UseAttachmentPivotClick(object sender, RoutedEventArgs e) => TryEdit(() =>
    {
        if (SelectedAttachment is null || SelectedPart is not { } part) return;
        var pivot = ModelBuilderDocument.Transform(part, ModelBuilderDocument.PivotOf(part));
        PlaceAttachment(part, pivot);
    });

    private void PlaceAttachment(ModelBuilderPart part, Point3D position)
    {
        SetVector(new(position.X, position.Y, position.Z), AttachmentPosX, AttachmentPosY, AttachmentPosZ);
        if (MatchPartRotation.IsChecked == true) SetVector(part.Rotation, AttachmentRotX, AttachmentRotY, AttachmentRotZ);
        ApplyAttachmentFields();
    }

    private void UseAttachmentVertexClick(object sender, RoutedEventArgs e) => TryEdit(() =>
    {
        if (SelectedAttachment is null || SelectedPart is not { } part || VertexList.SelectedIndex < 0) return;
        var position = ModelBuilderDocument.Transform(part, part.Vertices[VertexList.SelectedIndex]);
        PlaceAttachment(part, position);
    });

    private ModelBuilderAttachmentPoint ReadAttachmentFields()
    {
        if (AttachmentKind.SelectedItem is not AttachmentChoice kind)
            throw new InvalidDataException(T("Kies het type koppelpunt.", "Choose a mount point type."));
        return new(AttachmentName.Text.Trim(), kind.Kind,
            ReadVector(AttachmentPosX, AttachmentPosY, AttachmentPosZ, SelectedAttachment?.Position ?? default),
            ReadVector(AttachmentRotX, AttachmentRotY, AttachmentRotZ, SelectedAttachment?.Rotation ?? default));
    }

    private void ApplyAttachmentFields()
    {
        if (SelectedAttachment is not { } selected) return;
        var point = ReadAttachmentFields();
        if (point == selected) return;
        var index = AttachmentList.SelectedIndex;
        var next = attachmentPoints.ToArray();
        next[index] = point;
        var motions = doorMotions.ToArray();
        if (selected.Name != point.Name) RenameDoorHinge(motions, selected.Name, point.Name);
        Commit(parts, PartList.SelectedIndex, VertexList.SelectedIndex, next, index, motions);
    }

    private void RenderAttachmentMarkers()
    {
        overlay.InvalidateVisual();
        var visible = AttachmentFields.Visibility == Visibility.Visible;
        var selected = visible ? SelectedAttachment : PreviewHinge;
        AttachmentMarkers.Points = new Point3DCollection(visible ? attachmentPoints.Select(point => point.Position.ToPoint())
            : selected is null ? [] : [selected.Position.ToPoint()]);
        if (selected is null)
        {
            AttachmentAxisX.Points = new Point3DCollection();
            AttachmentAxisY.Points = new Point3DCollection();
            AttachmentAxisZ.Points = new Point3DCollection();
            return;
        }
        var bounds = MeshVisual.Content?.Bounds ?? Rect3D.Empty;
        var size = bounds.IsEmpty ? .3 : Math.Clamp(Math.Max(bounds.SizeX, Math.Max(bounds.SizeY, bounds.SizeZ)) * .13, .08, 3);
        var origin = selected.Position.ToPoint();
        var orientation = Matrix3D.Identity;
        orientation.Rotate(ModelBuilderDocument.Orientation(selected.Rotation));
        AttachmentAxisX.Points = Axis(new Vector3D(size, 0, 0));
        AttachmentAxisY.Points = Axis(new Vector3D(0, size, 0));
        AttachmentAxisZ.Points = Axis(new Vector3D(0, 0, size));

        Point3DCollection Axis(Vector3D offset) => new([origin, origin + orientation.Transform(offset)]);
    }
}
