using System.Diagnostics;
using System.Globalization;
using System.IO;
using System.Text.Json;
using System.Text.Json.Serialization;

namespace SlySdk.Native;

internal static class SafeHouseGadgetTuning
{
    private const string StoredFolder = "gadget-edits/";
    private const string CatalogPrefix = "sly3-gadgets:";
    internal const string Version = "sly3-gadget-config:1";
    internal const string VersionArgument = "--gadget-config-version";

    private static readonly JsonSerializerOptions Json = new(JsonSerializerDefaults.Web)
    {
        DefaultIgnoreCondition = JsonIgnoreCondition.WhenWritingNull,
        WriteIndented = true
    };

    internal sealed record Values(int? PowerCost = null, int? PowerDrainPerSecond = null, int? Price = null);
    internal sealed record Gadget(int Id, JsonElement Character, int Use, int NameTextId, int DescriptionTextId,
        Values Original, Values Effective, string[] Editable, string? Name = null, string? Actor = null,
        string? NameNl = null, string? Description = null, string? DescriptionNl = null);

    private sealed record Catalog(int Schema, string Region, Gadget[] Gadgets);
    private sealed record Override(int Schema, int? PowerCost, int? PowerDrainPerSecond, int? Price);

    private static string ProjectPath(int id) => $"{StoredFolder}{id}.json";

    internal static bool HasEdits(ProjectArchive? project) =>
        project?.Entries.Keys.Any(path => path.StartsWith(StoredFolder, StringComparison.Ordinal)) == true;

    internal static Values ReadProjectValues(ProjectArchive project, int id) =>
        project.Entries.TryGetValue(ProjectPath(id), out var bytes) ? Parse(bytes) : new Values();

    internal static bool Set(ProjectArchive project, Gadget gadget, Values values)
    {
        if (values.PowerCost.HasValue && !gadget.Editable.Contains("powerCost")
            || values.PowerDrainPerSecond.HasValue && !gadget.Editable.Contains("powerDrainPerSecond")
            || values.Price.HasValue && !gadget.Editable.Contains("price"))
            throw new InvalidDataException("This gadget does not support one of the selected fields.");

        var path = ProjectPath(gadget.Id);
        if (values == new Values()) return project.Entries.Remove(path);
        var bytes = JsonSerializer.SerializeToUtf8Bytes(
            new Override(1, values.PowerCost, values.PowerDrainPerSecond, values.Price), Json);
        _ = Parse(bytes);
        if (project.Entries.TryGetValue(path, out var previous) && previous.AsSpan().SequenceEqual(bytes)) return false;
        project.Entries[path] = bytes;
        return true;
    }

    internal static IEnumerable<(string Path, byte[] Bytes)> PackageEntries(IReadOnlyDictionary<string, byte[]>? files)
    {
        if (files is null) yield break;
        foreach (var (path, bytes) in files.OrderBy(pair => pair.Key, StringComparer.Ordinal))
        {
            if (!path.StartsWith(StoredFolder, StringComparison.Ordinal)) continue;
            var idText = Path.GetFileNameWithoutExtension(path);
            if (!int.TryParse(idText, NumberStyles.None, CultureInfo.InvariantCulture, out var id)
                || id < 0 || path != ProjectPath(id))
                throw new InvalidDataException("Invalid gadget project file: " + path);
            _ = Parse(bytes);
            yield return ($"files/Gadgets/{id}.json", bytes);
        }
    }

    private static Values Parse(byte[] bytes)
    {
        if (bytes.Length is < 2 or > 4096) throw new InvalidDataException("Invalid gadget settings file size.");
        var value = JsonSerializer.Deserialize<Override>(bytes, Json);
        if (value is not { Schema: 1 } || value.PowerCost is < 0 or > 100 || value.PowerDrainPerSecond is < 0 or > 100
            || value.Price is < 1 or > 9999
            || value is { PowerCost: null, PowerDrainPerSecond: null, Price: null })
            throw new InvalidDataException("Invalid stock gadget settings. Use power values from 0 to 100 and a price from 1 to 9999.");
        return new Values(value.PowerCost, value.PowerDrainPerSecond, value.Price);
    }

    internal static async Task<Gadget[]> ReadAsync(SafeHouseInstallations.Installation game, string unavailable, CancellationToken token)
    {
        await SafeHousePlaytest.RequireCapability(game, VersionArgument, Version, unavailable, token).ConfigureAwait(false);
        var session = Directory.CreateTempSubdirectory("sly-sdk-playtest-");
        try
        {
            var start = SafeHousePlaytest.Prepare(game, null, session, null, new Dictionary<string, byte[]>());
            start.ArgumentList.Add("--list-gadgets");
            using var timeout = CancellationTokenSource.CreateLinkedTokenSource(token);
            timeout.CancelAfter(TimeSpan.FromSeconds(20));
            using var process = Process.Start(start) ?? throw new InvalidOperationException(unavailable);
            var output = SafeHousePlaytest.ReadOutput(process.StandardOutput);
            var errors = SafeHousePlaytest.ReadOutput(process.StandardError);
            try { await process.WaitForExitAsync(timeout.Token).ConfigureAwait(false); }
            catch (OperationCanceledException)
            {
                if (!process.HasExited) process.Kill(entireProcessTree: true);
                await process.WaitForExitAsync().ConfigureAwait(false);
                token.ThrowIfCancellationRequested();
                throw new IOException(unavailable);
            }
            await Task.WhenAll(output, errors).ConfigureAwait(false);
            var data = output.Result.LastOrDefault(line => line.StartsWith(CatalogPrefix, StringComparison.Ordinal));
            if (process.ExitCode != 0 || data is null) throw new IOException(unavailable);
            var catalog = JsonSerializer.Deserialize<Catalog>(data[CatalogPrefix.Length..], Json);
            if (catalog is not { Schema: 1, Gadgets.Length: > 0 }
                || !string.Equals(catalog.Region, game.Region, StringComparison.OrdinalIgnoreCase))
                throw new InvalidDataException("The gadget catalog did not match the selected game edition.");
            return catalog.Gadgets;
        }
        finally { SafeHousePlaytest.RemoveSession(session); }
    }
}
