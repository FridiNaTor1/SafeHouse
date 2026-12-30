using MoonSharp.Interpreter;
using System.Diagnostics;
using System.IO;
using System.IO.Compression;
using System.Text.Json;
using Gadget = SlySdk.Native.SafeHouseGadgetTuning.Gadget;

namespace SlySdk.Native;

// Headless proof. Every sample goes through the normal save, reopen and mod packaging paths.
// One --list-gadgets run then resolves all exported packages for this edition in an isolated profile.
internal static class GadgetSamplesSmoke
{
    internal static async Task RunAsync(SafeHouseInstallations.Installation game, string output, CancellationToken token)
    {
        var catalog = await GadgetSamples.ReadCatalogAsync(game, token).ConfigureAwait(false);
        var region = game.Region;
        var folder = Path.Combine(output, region);
        if (Directory.Exists(folder) || File.Exists(folder))
            throw new IOException($"Choose an unused output folder for {region}.");
        Directory.CreateDirectory(folder);
        if (catalog.Samples.Length == 0 || !catalog.Samples.Select(item => item.Actor).ToHashSet().SetEquals(["Sly", "Bentley", "Murray"]))
            throw new InvalidDataException($"Missing character samples in {region}.");
        await SafeHouseLuaMods.RequireRuntime(game, "Original gadget samples require Lua API 1.", token).ConfigureAwait(false);
        var staged = new List<string>();
        var report = new List<object>();
        foreach (var sample in catalog.Samples)
        {
            token.ThrowIfCancellationRequested();
            string file = Path.Combine(folder, sample.Actor, sample.FileName);
            ProjectDisk.CheckDestination(file);
            var project = GadgetSamples.Create(sample, "SlyForge");
            project.SaveChecked(file, null);
            var disk = ProjectDisk.Open(file);
            var archive = disk.Archive;
            string source = SafeHouseLuaMods.ProjectSource;
            string valuePath = $"gadget-edits/{sample.Id}.json";
            if (!archive.Regions.SequenceEqual([region]) || archive.Category != "stock-gadget" ||
                disk.Session.ActiveDocument != source || !archive.Entries.Keys.ToHashSet().SetEquals([source, valuePath, "editor/session.json"]) ||
                SafeHouseGadgetTuning.ReadProjectValues(archive, sample.Id) != sample.Values)
                throw new InvalidDataException($"Incomplete {region} project for gadget {sample.Id}.");

            // Reset on an independent snapshot. The saved project must remain untouched.
            var reset = archive.Snapshot();
            if (!SafeHouseGadgetTuning.Set(reset, sample.Source, new()) || SafeHouseGadgetTuning.HasEdits(reset) ||
                !SafeHouseGadgetTuning.HasEdits(archive))
                throw new InvalidDataException($"Could not reset gadget {sample.Id} in isolation.");

            var package = Path.ChangeExtension(file, ".sly3mod");
            await SafeHouseLuaMods.Build(archive, game, [], new Dictionary<string, byte[]>(), package, token).ConfigureAwait(false);
            var stage = Path.Combine(folder, "stage", $"{sample.Id}");
            string entry = $"files/Gadgets/{sample.Id}.json";
            using (var zip = ZipFile.OpenRead(package))
            {
                if (!zip.Entries.Select(item => item.FullName).Order().SequenceEqual(new[] { entry, "mod.json", "scripts/main.lua" }.Order()))
                    throw new InvalidDataException($"Unexpected payload for gadget {sample.Id}.");
                zip.ExtractToDirectory(stage);
            }
            using var manifest = JsonDocument.Parse(File.ReadAllBytes(Path.Combine(stage, "mod.json")));
            var metadata = manifest.RootElement;
            var script = File.ReadAllText(Path.Combine(stage, "scripts/main.lua"));
            if (metadata.GetProperty("regions").GetArrayLength() != 1 || metadata.GetProperty("regions")[0].GetString() != region ||
                metadata.GetProperty("runtime").GetProperty("entry").GetString() != "scripts/main.lua" ||
                !File.ReadAllBytes(Path.Combine(stage, entry)).AsSpan().SequenceEqual(archive.Entries[valuePath]) ||
                script != archive.ReadText(source))
                throw new InvalidDataException($"Export mismatch for {region} gadget {sample.Id}.");

            var message = TestMessage(script, sample);
            report.Add(new { sample.Id, sample.Name, sample.Actor, sample.Use, sample.Values, sample.Original, message,
                project = Path.GetRelativePath(folder, file), package = Path.GetRelativePath(folder, package),
                sha256 = ProjectArchive.FileHash(package) });
            staged.Add(stage);
        }

        var resolved = await CheckRuntime(game, folder, staged, token).ConfigureAwait(false);
        if (resolved.Length != catalog.Samples.Length + catalog.Fixed.Length)
            throw new InvalidDataException($"Runtime catalog size changed for {region}.");
        foreach (var item in catalog.Samples)
        {
            var row = resolved.Single(candidate => candidate.Id == item.Id);
            var expected = new SafeHouseGadgetTuning.Values(
                item.Values.PowerCost ?? item.Original.PowerCost,
                item.Values.PowerDrainPerSecond ?? item.Original.PowerDrainPerSecond,
                item.Values.Price ?? item.Original.Price);
            if (expected == item.Original || row.Effective != expected || row.Original != item.Original || row.Use != item.Use ||
                row.Actor != item.Actor || row.Editable.Length != item.Source.Editable.Length)
                throw new InvalidDataException($"Runtime failed to resolve {region} gadget {item.Id}.");
        }
        foreach (var item in catalog.Fixed)
        {
            var row = resolved.Single(candidate => candidate.Id == item.Id);
            if (row.Editable.Length != 0 || row.Original != row.Effective)
                throw new InvalidDataException($"An untunable gadget changed in {region}, item {item.Id}.");
        }
        var result = new { region, tested = report.Count, untouched = catalog.Fixed.Select(item => item.Id), samples = report };
        File.WriteAllText(Path.Combine(folder, "pass.json"), JsonSerializer.Serialize(result, new JsonSerializerOptions { WriteIndented = true }));
    }

    private static string TestMessage(string lua, GadgetSamples.Sample sample)
    {
        // Evaluate only the generated script, with no files, network or system libraries.
        var engine = new Script(CoreModules.None);
        var callback = engine.DoString(lua).Table.Get("on_world_ready");
        DynValue Call(string world) => engine.Call(callback, DynValue.NewTable(
            new Table(engine) { ["region"] = sample.Region, ["world"] = world, ["record"] = 2 }));
        var result = Call("v_ext");
        if (result.Type != DataType.String || result.String.Length is < 1 or > 80 ||
            result.String.Any(c => c is < ' ' or > '~') || !result.String.Contains(sample.Actor) ||
            !Call("dvd_menu").IsNil() || !Call("sampler_menu").IsNil())
            throw new InvalidDataException($"Lua level tip failed for gadget {sample.Id}.");
        return result.String;
    }

    private static async Task<Gadget[]> CheckRuntime(SafeHouseInstallations.Installation game, string folder,
        List<string> staged, CancellationToken token)
    {
        var session = Directory.CreateDirectory(Path.Combine(folder, "validation"));
        var start = SafeHousePlaytest.Prepare(game with { SettingsPath = null }, null, session, null,
            new Dictionary<string, byte[]>());
        foreach (var path in staged)
        {
            start.ArgumentList.Add("--mod-package");
            start.ArgumentList.Add(path);
        }
        start.ArgumentList.Add("--list-gadgets");
        using var process = Process.Start(start) ?? throw new IOException("Unable to start the gadget catalog reader.");
        var stdout = SafeHousePlaytest.ReadOutput(process.StandardOutput);
        var stderr = SafeHousePlaytest.ReadOutput(process.StandardError);
        using var timeout = CancellationTokenSource.CreateLinkedTokenSource(token);
        timeout.CancelAfter(TimeSpan.FromSeconds(90));
        try { await process.WaitForExitAsync(timeout.Token).ConfigureAwait(false); }
        catch (OperationCanceledException)
        {
            if (!process.HasExited) process.Kill(entireProcessTree: true);
            await process.WaitForExitAsync().ConfigureAwait(false);
            throw;
        }
        var lines = await stdout.ConfigureAwait(false);
        var errors = await stderr.ConfigureAwait(false);
        File.WriteAllLines(Path.Combine(folder, "runtime-errors.log"), errors);
        const string prefix = "sly3-gadgets:";
        var line = lines.LastOrDefault(text => text.StartsWith(prefix, StringComparison.Ordinal));
        if (process.ExitCode != 0 || line == null)
            throw new InvalidDataException($"Could not verify the {game.Region} packages against the runtime.");
        using var document = JsonDocument.Parse(line[prefix.Length..]);
        var root = document.RootElement;
        if (root.GetProperty("region").GetString() != game.Region || root.GetProperty("schema").GetInt32() != 1)
            throw new InvalidDataException("Mismatched runtime response.");
        return root.GetProperty("gadgets").Deserialize<Gadget[]>(JsonSerializerOptions.Web)
            ?? throw new InvalidDataException("Missing runtime gadget list.");
    }
}
