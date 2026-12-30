using System.IO;

namespace SlySdk.Native;

public partial class MainWindow
{
    private static void SeedJetpackExample(ProjectArchive archive)
    {
        const string id = "jetpack";
        var files = new Dictionary<string, byte[]>();
        var jetpack = new SafeHouseGadgetDefinitions.Definition("Survey Jetpack",
            "Reach rooftop ledges in short bursts. Cool the jetpack before your next climb.",
            FuelCapacity: 80, HeatPerSecond: 52, LiftAcceleration: 1200, MaxRiseSpeed: 650)
        {
            Attachment = SafeHouseGadgetModels.Default(id),
            Localized = new Dictionary<string, SafeHouseGadgetDefinitions.LocalizedText>
            {
                ["nl"] = new("Verkennersjetpack", "Bereik daken in korte vluchten. Laat de jetpack tussendoor afkoelen."),
                ["fr"] = new("Jetpack de reconnaissance", "Atteignez les toits par petites impulsions.")
            }
        };
        files.Add(SafeHouseGadgetModels.ProjectPath(id), ExampleAsset("Survey-Jetpack.glb"));
        foreach (var soundEvent in SafeHouseGadgetSoundFiles.Events)
        {
            files.Add(SafeHouseGadgetSoundFiles.ProjectPath(id, soundEvent), ExampleAsset($"Survey-{soundEvent}.wav"));
            jetpack = SafeHouseGadgetSoundFiles.WithFile(jetpack, soundEvent, SafeHouseGadgetSoundFiles.FileName(id, soundEvent));
        }
        SafeHouseGadgetDefinitions.Save(archive, new Dictionary<string, SafeHouseGadgetDefinitions.Definition> { [id] = jetpack }, files);
    }

    private static byte[] ExampleAsset(string name)
    {
        using var source = typeof(MainWindow).Assembly.GetManifestResourceStream("SlySdk.JetpackSample." + name)
            ?? throw new InvalidDataException("A Survey Jetpack example asset is missing: " + name);
        using var asset = new MemoryStream();
        source.CopyTo(asset);
        return asset.ToArray();
    }
}
