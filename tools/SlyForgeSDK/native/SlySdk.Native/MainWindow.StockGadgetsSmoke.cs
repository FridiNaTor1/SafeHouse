using System.IO;
using System.IO.Compression;
using System.Text.Json;

namespace SlySdk.Native;

public partial class MainWindow
{
    private async Task SmokeStockGadgetTuning(string output)
    {
        foreach (var edition in new[] { "Europe", "USA" })
        {
            var installed = installedGames.Single(game => game.Region == edition);
            var game = installed with { RuntimePath = SafeHouseInstallations.BundledRuntimePath };
            UseInstallation(game);
            StartProject("Rocket Boots tuning", "SlyForge", demo: false, includeSourceExamples: false);
            var archive = project!;
            var gadgets = await SafeHouseGadgetTuning.ReadAsync(game, GadgetRuntimeRequired, CancellationToken.None);
            var boots = gadgets.Single(item => item.Id == 35);
            if (gadgets.Length < 30 || boots.Name != "Rocket Boots" || boots.Original != new SafeHouseGadgetTuning.Values(1, 5, 600))
                throw new InvalidOperationException("The selected game did not provide its authentic gadget catalog.");
            var changes = new SafeHouseGadgetTuning.Values(4, 10, 450);
            if (!SafeHouseGadgetTuning.Set(archive, boots, changes) || !HasGadgetEdits)
                throw new InvalidOperationException("The gadget edit did not become a project change.");
            var path = Path.Combine(output, $"Rocket Boots {edition}.slyn");
            WriteProject(path, false);
            var reopened = ProjectArchive.Load(path);
            if (SafeHouseGadgetTuning.ReadProjectValues(reopened, boots.Id) != changes)
                throw new InvalidOperationException("The gadget settings were lost after reopening the project.");
            var package = Path.Combine(output, $"Rocket Boots {edition}.sly3mod");
            await SafeHouseWorldMods.Build(game, [], reopened.Manifest, new Dictionary<string, byte[]>(), package,
                assetEntries: reopened.Entries);
            using var zip = ZipFile.OpenRead(package);
            using var manifest = JsonDocument.Parse(zip.GetEntry("mod.json")!.Open());
            using var payload = JsonDocument.Parse(zip.GetEntry("files/Gadgets/35.json")!.Open());
            if (manifest.RootElement.GetProperty("regions")[0].GetString() != edition
                || payload.RootElement.GetProperty("powerCost").GetInt32() != 4
                || payload.RootElement.GetProperty("powerDrainPerSecond").GetInt32() != 10
                || payload.RootElement.GetProperty("price").GetInt32() != 450)
                throw new InvalidOperationException("The exported gadget mod lost its settings or its intended edition.");
        }
        File.WriteAllText(Path.Combine(output, "stock-gadget-pass.txt"),
            "PASS · actual PAL and USA gadget catalogs · Rocket Boots original settings · .slyn reopen · real regional .sly3mod export");
    }
}
