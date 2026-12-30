using System.Diagnostics;
using System.Globalization;
using System.IO;
using System.Security.Cryptography;
using System.Text;
using System.Text.Json;
using static System.Buffers.Binary.BinaryPrimitives;
using Installation = SlySdk.Native.SafeHouseInstallations.Installation;

namespace SlySdk.Native;

internal static partial class SafeHouseVehicleLibrary
{
    internal sealed record ModelPart(int Node, string Name, int Mesh);
    internal sealed record LocalModel(string Path, ModelPart[] Parts);

    // Explicit, local-only extraction. Keep the original grouping for reference.
    // These are static meshes without animation pivots, gameplay or mount bindings.
    internal static async Task<LocalModel> ExtractModelAsync(Installation game, Vehicle vehicle,
        string cacheRoot, CancellationToken token = default)
    {
        token.ThrowIfCancellationRequested();
        var world = game.Worlds.SingleOrDefault(w => w.Record == vehicle.WorldRecord && w.Code == vehicle.World);
        if (world is null || game.Region != vehicle.Region || game.Region is not ("Europe" or "USA")
            || world.Code.Length == 0 || !world.Code.All(c => char.IsAsciiLetterOrDigit(c) || c == '_'))
            throw new InvalidDataException("This vehicle belongs to a different world or game region.");
        var runtime = File.Exists(SafeHouseInstallations.BundledRuntimePath) ? SafeHouseInstallations.BundledRuntimePath : game.RuntimePath;
        if (!File.Exists(runtime)) throw new InvalidOperationException("The SlyForge world editor is missing.");

        // Resolve the identity again against the installation. Paths, classes and
        // object IDs used for extraction must never come from project metadata.
        var (source, key) = await Task.Run(() =>
        {
            var current = ReadWorld(game, world, token).SingleOrDefault(item => Identify(item) == Identify(vehicle));
            if (current is null) throw new InvalidDataException("The vehicle no longer matches the original world.");
            if (!current.CanExtractModel)
                throw new InvalidDataException("This template has no placed, individually indexed model in the world editor.");
            var objects = Path.Combine(game.DataDirectory, current.SourcePart);
            var graphics = Path.Combine(Path.GetDirectoryName(objects)!, "Graphics.bin");
            var stamp = new FileInfo(runtime);
            using var hash = IncrementalHash.CreateHash(HashAlgorithmName.SHA256);
            hash.AppendData(Encoding.UTF8.GetBytes(FormattableString.Invariant(
                $"vehicle-2|{game.ManifestPath}|{runtime}|{stamp.Length}|{stamp.LastWriteTimeUtc.Ticks}|{current.WorldHash}|{current.SourcePart}")));
            foreach (var file in new[] { objects, graphics })
            {
                token.ThrowIfCancellationRequested();
                hash.AppendData(ReadPart(Path.GetDirectoryName(file)!, Path.GetFileName(file)));
            }
            return (current, Convert.ToHexString(hash.GetHashAndReset()));
        }, token).ConfigureAwait(false);
        var folder = Directory.CreateDirectory(Path.Combine(Path.GetFullPath(cacheRoot), "Vehicle References"));
        RequireDirectory(folder.FullName);
        var name = FormattableString.Invariant($"{source.Region}-{source.WorldRecord:D3}-{source.GroupIndex:D3}-{source.Oid}-{key}.glb");
        var target = Path.Combine(folder.FullName, name);
        if (File.Exists(target)) return InspectModel(target, source);

        var scratch = Directory.CreateTempSubdirectory("sly-sdk-playtest-");
        try
        {
            var model = Path.Combine(scratch.FullName, "vehicle.glb");
            if (model.Contains(';')) throw new InvalidDataException("Choose a temporary directory without semicolons.");
            var start = SafeHousePlaytest.Prepare(game with { RuntimePath = runtime, SettingsPath = null }, null,
                scratch, null, new Dictionary<string, byte[]>());
            var command = FormattableString.Invariant($"sdkvehicle:{source.GroupIndex},{source.Oid},{source.ClassId}:{model};quit");
            foreach (var item in new[] { "--editor", source.WorldRecord.ToString(CultureInfo.InvariantCulture),
                "--editor-project", Path.Combine(scratch.FullName, "Preview"), "--editor-hidden",
                "--editor-size", "256x256", "--editor-do", command })
                start.ArgumentList.Add(item);
            token.ThrowIfCancellationRequested();
            using var process = Process.Start(start) ?? throw new InvalidOperationException("The SlyForge world editor could not start.");
            string? detail = null;
            bool verified = false;
            var expected = FormattableString.Invariant($"editor: vehicle preview ok oid={source.Oid} ");
            const string failure = "editor: vehicle preview: ";
            var output = SafeHousePlaytest.ReadOutput(process.StandardOutput, line =>
            {
                if (line.StartsWith(expected, StringComparison.Ordinal)) verified = true;
                if (line.StartsWith(failure, StringComparison.Ordinal)) detail = line[failure.Length..];
            });
            var errors = SafeHousePlaytest.ReadOutput(process.StandardError);
            try
            {
                await Task.WhenAll(process.WaitForExitAsync(), output, errors)
                    .WaitAsync(TimeSpan.FromMinutes(3), token).ConfigureAwait(false);
            }
            finally
            {
                if (!process.HasExited)
                {
                    process.Kill(entireProcessTree: true);
                    await process.WaitForExitAsync().ConfigureAwait(false);
                }
            }
            token.ThrowIfCancellationRequested();
            if (process.ExitCode != 0 || !verified || !File.Exists(model))
                throw new InvalidDataException(detail ?? "This world editor did not export the requested vehicle. Use a build with vehicle previews.");
            var result = InspectModel(model, source);
            var pending = Path.Combine(folder.FullName, $"{Guid.NewGuid():N}.building");
            try
            {
                File.Copy(model, pending);
                token.ThrowIfCancellationRequested();
                try { File.Move(pending, target); }
                catch (IOException) when (File.Exists(target)) { return InspectModel(target, source); }
                return result with { Path = target };
            }
            finally { File.Delete(pending); }
        }
        finally { SafeHousePlaytest.RemoveSession(scratch); }
    }

    private static LocalModel InspectModel(string file, Vehicle source)
    {
        var info = new FileInfo(file);
        if (!info.Exists || info.Length is < 28 or > SafeHouseWorldMeshes.MaxGlbBytes
            || (info.Attributes & FileAttributes.ReparsePoint) != 0)
            throw new InvalidDataException("Invalid local vehicle model.");
        var bytes = File.ReadAllBytes(file);
        if (ReadInt32LittleEndian(bytes.AsSpan(4)) != 2 || ReadInt32LittleEndian(bytes.AsSpan(8)) != bytes.Length)
            throw new InvalidDataException("Incomplete vehicle GLB.");
        SafeHouseWorldMeshes.ValidateModel(bytes);
        using var document = JsonDocument.Parse(bytes.AsMemory(20, ReadInt32LittleEndian(bytes.AsSpan(12))));
        var root = document.RootElement;
        var prefix = FormattableString.Invariant($"Vehicle_{source.Oid}_Part_");
        var parts = root.GetProperty("nodes").EnumerateArray().Select((node, id) =>
            new ModelPart(id, node.GetProperty("name").GetString() ?? "", node.GetProperty("mesh").GetInt32())).ToArray();
        if (parts.Length == 0 || parts.Length != root.GetProperty("meshes").GetArrayLength()
            || parts.Any(part => part.Mesh != part.Node || !part.Name.StartsWith(prefix, StringComparison.Ordinal)
                || !int.TryParse(part.Name.AsSpan(prefix.Length), NumberStyles.None, CultureInfo.InvariantCulture, out _))
            || parts.DistinctBy(part => part.Name).Count() != parts.Length)
            throw new InvalidDataException("The local GLB does not contain this vehicle's original mesh nodes.");
        return new(file, parts);
    }
}
