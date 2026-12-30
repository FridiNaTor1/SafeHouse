using System.IO;
using System.IO.Compression;
using System.Text.Json;

namespace SlySdk.Native;

public partial class MainWindow
{
    private async Task SmokePlayerModel(string output, string modelPath, string runtimePath)
    {
        var source = await File.ReadAllBytesAsync(modelPath);
        foreach (var edition in new[] { "Europe", "USA" })
        {
            var game = installedGames.Single(item => item.Region == edition) with { RuntimePath = runtimePath };
            UseInstallation(game);
            CreateModProject("Dock Runner", "SlyForge", ModKinds().Single(template => template.Id == "player-model"));
            var archive = project!;
            var model = new SafeHousePlayerModelMod.Definition("dock-runner", "Dock Runner", NextModelAsset("Dock Runner"));
            SafeHousePlayerModelMod.Save(archive, model, source);
            SafeHouseGadgetDefinitions.Save(archive, new Dictionary<string, SafeHouseGadgetDefinitions.Definition>
                { ["jetpack"] = NewJetpack() with { Name = "Survey Jetpack", FuelCapacity = 80 } });
            Validate();
            if (lastValidationPassed != true || !HasPlayerModelEdit || SuggestedGameplayWorld(game)?.Code != "v_ext")
                throw new InvalidOperationException("The playable model project did not select its game test.");
            var path = Path.Combine(output, $"Dock Runner {edition}.slyn");
            WriteProject(path, false);
            var reopened = ProjectArchive.Load(path);
            if (SafeHousePlayerModelMod.Read(reopened) != model
                || !reopened.Entries[model.Asset].AsSpan().SequenceEqual(source))
                throw new InvalidOperationException("The playable GLB was lost after reopening the project.");

            var session = Directory.CreateTempSubdirectory("sly-sdk-playtest-");
            try
            {
                await SafeHousePlayerModelMod.CheckRuntimeModel(game, reopened, session,
                    "The SafeHouse player adapter is unavailable.", "The authored GLB failed runtime validation.", CancellationToken.None);
            }
            finally { SafeHousePlaytest.RemoveSession(session); }

            var package = Path.Combine(output, $"Dock Runner {edition}.sly3mod");
            await SafeHouseWorldMods.Build(game, [], reopened.Manifest, new Dictionary<string, byte[]>(), package,
                assetEntries: reopened.Entries);
            using var zip = ZipFile.OpenRead(package);
            using var selector = zip.GetEntry("files/PlayerModels/sly.json")!.Open();
            using var definition = JsonDocument.Parse(selector);
            using var modelEntry = zip.GetEntry("files/PlayerModels/dock-runner.glb")!.Open();
            var payload = new byte[source.Length];
            await modelEntry.ReadExactlyAsync(payload);
            if (definition.RootElement.GetProperty("model").GetString() != "dock-runner.glb"
                || definition.RootElement.GetProperty("id").GetString() != "dock-runner"
                || !payload.AsSpan().SequenceEqual(source)
                || !zip.Entries.Any(entry => entry.FullName.StartsWith("files/Gadgets/Definitions/", StringComparison.Ordinal)))
                throw new InvalidOperationException("The regional package lost its playable model or gadget.");
        }
        File.WriteAllText(Path.Combine(output, "player-model-pass.txt"),
            "PASS · skinned GLB and custom gadget · runtime model validation · .slyn reopen · PAL and USA export");
    }
}
