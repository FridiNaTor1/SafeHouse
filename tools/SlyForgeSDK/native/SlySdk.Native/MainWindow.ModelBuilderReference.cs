using System.IO;
using System.Windows.Media.Media3D;

namespace SlySdk.Native;

public partial class MainWindow
{
    private async Task<ModelBuilderWindow.ScaleReference> LoadModelBuilderSlyReference()
    {
        if (activeInstallation is not { } game)
            return new(null, T("Koppel eerst Sly 3-speldata op Start.", "Connect Sly 3 game data on Start first."));

        const string trainerSly = "i_trainer:128:24";
        List<BrowserItem> models;
        if (game.Region == "Europe")
            models = ReadPalModelCatalog(PalWorldCodes(game)).Where(model => model.CatalogTarget == trainerSly).ToList();
        else
        {
            if (!characterIndexes.TryGetValue(game.ManifestPath, out var index))
                characterIndexes[game.ManifestPath] = index = Task.Run(() => SafeHouseCharacterIndex.Read(game));
            var slyActors = (await index).Where(actor => actor.Group == "jt").ToArray();
            models = ReadUsaCharacterPreviews(game, slyActors);
        }

        var source = models.FirstOrDefault(model => model.CatalogTarget == trainerSly) ?? models.FirstOrDefault();
        if (source is null)
            return new(null, T($"Geen lokale bind pose van Sly voor {GameLabel(game)} beschikbaar.",
                $"No local Sly bind pose is available for {GameLabel(game)}."));

        var directory = Path.GetDirectoryName(source.Value)!;
        var geometry = new Model3DGroup();
        foreach (var part in GltfModels.Read(File.ReadAllBytes(source.Value), name => GltfModels.ReadSidecar(directory, name)))
            geometry.Children.Add(GadgetPreviewSurface(part));
        if (geometry.Bounds.IsEmpty || geometry.Bounds.SizeY <= 0)
            return new(null, T("Het lokale Sly-model bevat geen bruikbare schaalreferentie.",
                "The local Sly model has no usable geometry for a scale reference."));
        geometry.Freeze();
        return new(geometry, T($"Sly · {GameLabel(game)} · originele schaal", $"Sly · {GameLabel(game)} · original scale"));
    }
}
