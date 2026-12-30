using System.Collections.ObjectModel;
using System.IO;
using System.Windows;
using System.Windows.Media.Media3D;
using System.Windows.Threading;
using Game = SlySdk.Native.SafeHouseInstallations.Installation;

namespace SlySdk.Native;

public partial class MainWindow
{
    // The portable body.glb is the SDK starter. A linked tile owns its own
    // preview, never the project GLB, scene cache or exportable source.
    private sealed record VehicleTile(int Session, Game? Game, byte[]? Reference, byte[] Edits, string? Kind,
        IReadOnlyList<GltfModels.Part>? Parts = null, string? Name = null, string? Error = null);

    private CancellationTokenSource? vehicleTileRequest;
    private Task pendingVehicleTile = Task.CompletedTask;

    private bool IsLinkedVehicleAsset(string path) => path == GuestVehicleLink.Body && VehicleModelEdits.Linked(project);

    private bool LinkedTile(BrowserItem item) => item.Vehicle != null || item.FromProject && IsLinkedVehicleAsset(item.Value);

    private bool CurrentVehicleTile(VehicleTile tile) => tile.Session == projectSession && tile.Game == activeInstallation
        && project is { } archive && VehicleModelEdits.Linked(archive) && ObjectSamples.Of(archive)?.Kind == tile.Kind
        && archive.Entries.GetValueOrDefault(SafeHouseVehicleLibrary.ReferencePath) == tile.Reference
        && archive.Entries.GetValueOrDefault(VehicleModelEdits.PathInProject) == tile.Edits;

    private string LinkedModelHint => T("Bewerk dit lokale spelmodel in de modelbouwer. Alleen je wijzigingen worden opgeslagen.",
        "Edit this local game model in Model Builder. Only your changes are saved.");

    private void RequirePortableAsset(BrowserItem item)
    {
        if (LinkedTile(item)) throw new InvalidOperationException(LinkedModelHint);
    }

    private void RefreshLinkedVehicleAssets()
    {
        if (current == "assets" && AssetSource.SelectedIndex == 0 && VehicleModelEdits.Linked(project))
            RefreshBrowser();
    }

    private void AddVehicleTile(BrowserItem item)
    {
        var archive = project!;
        var link = new VehicleTile(projectSession, activeInstallation,
            archive.Entries.GetValueOrDefault(SafeHouseVehicleLibrary.ReferencePath),
            archive.Entries[VehicleModelEdits.PathInProject], ObjectSamples.Of(archive)?.Kind);
        var source = GuestEditions(archive) switch
        {
            ["Europe"] => "Project · Sly 3 PAL",
            ["USA"] => "Project · Sly 3 USA",
            _ => "Project"
        };
        var tile = item with { Vehicle = link, Source = source };
        browser.Add(tile);
        pendingVehicleTile = LoadVehicleTile(tile, link);
    }

    private async Task LoadVehicleTile(BrowserItem item, VehicleTile link)
    {
        using var request = new CancellationTokenSource();
        vehicleTileRequest = request;
        var token = request.Token;
        bool Active() => !token.IsCancellationRequested && IsLoaded && current == "assets"
            && AssetSource.SelectedIndex == 0 && CurrentVehicleTile(link) && browser.Contains(item);
        try
        {
            // Let the browser finish binding its pending tile, even for an invalid link.
            await Dispatcher.Yield(DispatcherPriority.Background);
            if (!Active()) return;
            BrowserItem next;
            try
            {
                if (link.Game is not { } game || link.Reference is not { } reference)
                    throw new InvalidDataException("Missing game installation or vehicle reference.");
                var preview = await Task.Run(async () =>
                {
                    var (_, model) = await ResolveVehicleEdit(game, reference, link.Edits, link.Kind, token);
                    token.ThrowIfCancellationRequested();
                    var parts = GltfModels.Read(model.BuildLocalPreview());
                    return link with { Parts = parts, Name = model.Name };
                }, token);
                if (!Active()) return;
                next = item with { Vehicle = preview };
                next = next with { Thumbnail = AssetThumbnail(next) };
            }
            catch (OperationCanceledException) when (token.IsCancellationRequested) { return; }
            catch (Exception issue)
            {
                if (!Active()) return;
                next = item with { Vehicle = link with { Error = issue.Message } };
                Log(T("Gekoppeld model niet beschikbaar", "Linked model unavailable") + " · " + issue.Message, true);
            }
            if (!Active()) return;
            browser[browser.IndexOf(item)] = next;
            // A filtered or unselected tile must never take over the viewport.
            if (AssetTiles.ItemsSource is not ObservableCollection<BrowserItem> rows) return;
            var index = rows.IndexOf(item);
            if (index < 0) return;
            bool selected = ReferenceEquals(AssetTiles.SelectedItem, item);
            rows[index] = next;
            if (selected) AssetTiles.SelectedItem = next;
        }
        finally
        {
            if (vehicleTileRequest == request) vehicleTileRequest = null;
        }
    }

    private void ShowVehicleTileStatus(BrowserItem item)
    {
        ClearAssetPreview();
        var link = item.Vehicle;
        var message = link?.Error == null
            ? T("Gekoppeld spelmodel laden…", "Loading linked game model…")
            : link.Game == null || project != null && !GuestEditionMatches(project, link.Game)
                ? T("Kies op Start de juiste spelversie voor dit model.", "Choose this model’s game edition on Start.") + "\n" + item.Source
                : T("Het gekoppelde model is niet beschikbaar. Controleer de spelbestanden en de koppeling in je project.",
                    "The linked model is unavailable. Check your game files and the link in your project.");
        SceneWorkspace.Visibility = Visibility.Collapsed;
        CharacterSourcePreview.Visibility = Visibility.Visible;
        CharacterSourceLevel.Visibility = Visibility.Collapsed;
        CharacterSourceMessage.Text = message;
        CharacterSourceMessage.ToolTip = link?.Error;
        InspectorName.Text = Path.GetFileName(item.Value);
        InspectorDetails.Text = message;
        InspectorDetails.ToolTip = link?.Error;
    }

    // Fit the projected vertices, leaving a margin for the whole model. A box
    // around tall masts and a long bow otherwise leaves most of the view empty.
    private static PerspectiveCamera LinkedVehicleCamera(IReadOnlyList<GltfModels.Part> parts, Point3D center, double width, double height)
    {
        var direction = new Vector3D(1, .44, .64);
        direction.Normalize();
        var right = Vector3D.CrossProduct(new Vector3D(0, 1, 0), direction);
        right.Normalize();
        var up = Vector3D.CrossProduct(direction, right);
        const double fov = 52;
        var scale = Math.Tan(fov * Math.PI / 360) * .84;
        var aspect = Math.Max(1, width) / Math.Max(1, height);
        var distance = .15;
        foreach (var part in parts)
        foreach (var point in part.Geometry.Positions)
        {
            var delta = point - center;
            var extent = Math.Max(Math.Abs(Vector3D.DotProduct(delta, right)), Math.Abs(Vector3D.DotProduct(delta, up)) * aspect);
            distance = Math.Max(distance, Vector3D.DotProduct(delta, direction) + extent / scale + .03);
        }
        return new PerspectiveCamera(center + direction * distance, -direction * distance, up, fov)
            { NearPlaneDistance = .005, FarPlaneDistance = Math.Max(150, distance * 3) };
    }
}
