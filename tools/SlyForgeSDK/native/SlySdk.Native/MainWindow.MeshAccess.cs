using System.IO;
using System.Runtime.CompilerServices;
using System.Text.Json;
using System.Text.Json.Nodes;

namespace SlySdk.Native;

public partial class MainWindow
{
    // Published guest samples carry their GLB but no authoring document. Match the actual
    // output of this version of the builder, never a project title, filename or mod ID.
    private static readonly Lazy<(byte[] Source, byte[] Model)> coupeSource = new(() =>
    {
        using var sample = typeof(MainWindow).Assembly.GetManifestResourceStream("SlySdk.VehicleSample.CanalCoupe.json")
            ?? throw new InvalidDataException("Missing Canal Coupe model source.");
        using var stream = new MemoryStream();
        sample.CopyTo(stream);
        var source = stream.ToArray();
        return (source, ModelBuilderDocument.Read(source).BuildGlb());
    });

    private ModelBuilderDocument? EditableModelSource(string asset, byte[] model)
    {
        if (project == null || IsLinkedVehicleAsset(asset)) return null;
        return EditableModelSource(project.Entries.GetValueOrDefault(ModelBuilderSourcePath(asset)), model);
    }

    private static ModelBuilderDocument? EditableModelSource(byte[]? source, byte[] model)
    {
        if (source != null) return ModelBuilderDocument.Read(source);
        return model.AsSpan().SequenceEqual(coupeSource.Value.Model)
            ? ModelBuilderDocument.Read(coupeSource.Value.Source) : null;
    }

    private readonly ConditionalWeakTable<byte[], MeshNode[]> meshNodes = new();

    private bool CanEditProjectMesh(string asset) =>
        asset.EndsWith(".glb", StringComparison.OrdinalIgnoreCase) && project != null &&
        project.Entries.TryGetValue(asset, out var model) &&
        (CanEditModelBuilderAsset(asset) || model.AsSpan().SequenceEqual(coupeSource.Value.Model)
            || meshNodes.GetValue(model, ReadMeshNodes).Length > 0);

    private void EditProjectMesh(string asset, bool fromScene = false)
    {
        if (project is not { } archive || !CanEditProjectMesh(asset)) return;
        PauseRigPlayback();
        if (CanEditModelBuilderAsset(asset))
        {
            EditModelBuilderAsset(asset, fromScene);
            return;
        }
        var original = archive.Entries[asset];
        if (EditableModelSource(asset, original) is { } editable)
        {
            OpenModelBuilder(editable, asset, fromScene);
            return;
        }
        var edited = EditMeshNodes(asset, original, meshNodes.GetValue(original, ReadMeshNodes));
        if (edited == null || edited.AsSpan().SequenceEqual(original)) return;
        if (project != archive || archive.Entries.GetValueOrDefault(asset) != original || IsLinkedVehicleAsset(asset))
            throw new InvalidOperationException(T("Het model is intussen gewijzigd. Open het opnieuw.",
                "The model changed while editing. Open it again."));
        StoreModelEdit(new BrowserItem(Path.GetFileNameWithoutExtension(asset), asset, FromProject: true), edited);
        if (fromScene || current != "assets") ShowEditedMesh(asset, fromScene);
        Log(T($"Model toegepast · {asset} · Bewaar het project met Ctrl+S.",
            $"Model applied · {asset} · Save the project with Ctrl+S."));
    }

    private bool IsStandaloneGuestCar(string asset) =>
        IsGuestProject && asset == GuestVehicleLink.Body && ObjectSamples.Of(project) == null &&
        GuestBehavior.Kind(project!) == "coupe" && !IsLinkedVehicleAsset(asset);

    private void ValidateMeshEdit(string asset, byte[] data)
    {
        if (IsGuestProject && asset.StartsWith("files/", StringComparison.Ordinal) && data.Length > 1024 * 1024)
            throw new InvalidDataException(T("Het model mag maximaal 1 MiB groot zijn. Verklein de textures of de mesh.",
                "This model may be at most 1 MiB. Reduce the textures or mesh."));
        ValidatePrivateAssetEdit(asset, data);
        if (IsStandaloneGuestCar(asset)) UpdateGuestCarMounts(data, validateOnly: true);
    }

    // A rejected texture or mesh edit must leave the previous buildable file intact.
    private void ValidatePrivateAssetEdit(string path, byte[] data)
    {
        if (!IsGuestProject || !GuestLibrary.AssetName(path)) return;
        GuestLibrary.CheckAsset(path, data);
        long otherBytes = project!.Entries.Where(entry => entry.Key != path && GuestLibrary.AssetName(entry.Key))
            .Sum(entry => entry.Value.LongLength);
        GuestLibrary.CheckAssetTotal(otherBytes + data.LongLength);
    }

    // Reuse the vehicle exporter for the wheel, seat and mount contracts. Keep unrelated
    // settings and user formatting untouched if the author only changed the mesh.
    private bool UpdateGuestCarMounts(byte[] glb, bool validateOnly = false)
    {
        const string key = "files/vehicles.json";
        var archive = project!;
        var mounts = Mounts(glb);
        if (JsonNode.DeepEquals(mounts, Mounts(archive.Entries[GuestVehicleLink.Body]))) return false;
        try
        {
            var json = JsonNode.Parse(archive.ReadText(key));
            if (json?["vehicles"] is not JsonArray { Count: 1 } cars || cars[0] is not JsonObject car ||
                car["model"]?.GetValue<string>() != "assets/models/vehicles/body.glb")
                throw new JsonException();
            if (validateOnly) return true;
            car["mounts"] = mounts.DeepClone();
            archive.Entries[key] = JsonSerializer.SerializeToUtf8Bytes(json, new JsonSerializerOptions { WriteIndented = true });
            return true;
        }
        catch (Exception issue) when (issue is JsonException or InvalidOperationException)
        {
            throw new InvalidDataException(T("Controleer het voertuig en het modelpad in files/vehicles.json.",
                "Check the vehicle and its model path in files/vehicles.json."), issue);
        }

        static JsonNode Mounts(byte[] model)
        {
            const string asset = "assets/models/body.glb";
            var temporary = ProjectArchive.Create("Vehicle", "", "");
            temporary.Entries[asset] = model;
            SafeHouseVehicleAppearance.Save(temporary, asset, addon: true);
            var definition = SafeHouseVehicleAppearance.PackageEntries(temporary.Entries, temporary.Manifest).First();
            return JsonNode.Parse(definition.Bytes)!["vehicles"]![0]!["mounts"]!;
        }
    }
}
