using System.Windows;
using System.Windows.Media;
using System.Windows.Media.Media3D;

namespace SlySdk.Native;

public partial class ModelBuilderWindow
{
    internal sealed record ScaleReference(Model3DGroup? Geometry, string Status);

    internal Func<Task<ScaleReference>>? ReadSlyReference { get; init; }
    private Model3DGroup? slyReference;

    private async void OnSlyReferenceClick(object sender, RoutedEventArgs e)
    {
        if (ShowSlyReference.IsChecked != true)
        {
            UpdateSlyReferencePlacement();
            return;
        }
        if (slyReference is not null)
        {
            UpdateSlyReferencePlacement();
            return;
        }

        ShowSlyReference.IsEnabled = false;
        BuilderStatus.Text = T("Lokale Sly-referentie laden…", "Loading the local Sly reference…");
        try
        {
            var reference = ReadSlyReference is null
                ? new ScaleReference(null, T("Geen lokale Sly-referentie beschikbaar.", "No local Sly reference is available."))
                : await ReadSlyReference();
            slyReference = reference.Geometry;
            if (slyReference is null) ShowSlyReference.IsChecked = false;
            ShowSlyReference.ToolTip = BuilderStatus.Text = reference.Status;
            BuilderStatus.Foreground = (Brush)FindResource("Muted");
            UpdateSlyReferencePlacement();
        }
        catch (Exception issue) when (IsReferenceReadError(issue))
        {
            ShowSlyReference.IsChecked = false;
            BuilderStatus.Text = T("De lokale Sly-referentie kon niet worden geladen.", "The local Sly reference could not be loaded.");
            ShowSlyReference.ToolTip = issue.Message;
        }
        finally { ShowSlyReference.IsEnabled = true; }
    }

    private static bool IsReferenceReadError(Exception issue) => issue is System.IO.IOException or System.IO.InvalidDataException or UnauthorizedAccessException
        or System.Text.Json.JsonException or InvalidOperationException or ArgumentException or NotSupportedException
        or KeyNotFoundException or IndexOutOfRangeException or FormatException or OverflowException;

    private void UpdateSlyReferencePlacement()
    {
        if (ShowSlyReference.IsChecked != true || slyReference is null)
        {
            SlyReferenceVisual.Content = null;
            return;
        }
        var bounds = slyReference.Bounds;
        var model = MeshVisual.Content?.Bounds ?? Rect3D.Empty;
        var edge = model.IsEmpty ? 0 : model.X;
        var depth = model.IsEmpty ? 0 : model.Z + model.SizeZ * .7;
        var placed = new Model3DGroup { Transform = new TranslateTransform3D(edge - .6 - bounds.X - bounds.SizeX,
            -bounds.Y, depth - bounds.Z - bounds.SizeZ / 2) };
        placed.Children.Add(slyReference);
        SlyReferenceVisual.Content = placed;
    }
}
