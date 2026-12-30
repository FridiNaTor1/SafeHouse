using System.Diagnostics;
using System.Globalization;
using System.IO;
using System.Security.Cryptography;
using System.Text.Json;
using Game = SlySdk.Native.SafeHouseInstallations.Installation;
using World = SlySdk.Native.SafeHouseInstallations.World;

namespace SlySdk.Native;

// One instance per visible editor. No project, game files, profile or cache is
// shared with the hidden editor. Only validated metadata and small tiles cross
// the boundary, into the current session's temporary EditorLink directory.
internal sealed class SafeHouseSourceWorld
{
    internal sealed record Request(World World, string Region, string Hash, string Action, int[] Images,
        long Ticket = 0, bool Fresh = false);
    private sealed record Source(string Index, string Region, string Hash, long IndexTime, long RuntimeTime);
    private sealed record Catalog(Source Source, HashSet<int> Images, byte[] Digest);
    private readonly Dictionary<int, Catalog> cache = new();
    private int launches;
    internal int Launches => Volatile.Read(ref launches);
    private const int TileBytes = 128 * 128 * 4;
    private const int MaxCatalog = 32 * 1024 * 1024;
    private static string DirectoryFor(string link, World world) =>
        Path.Combine(link, "inventory", world.Record.ToString(CultureInfo.InvariantCulture));
    private static string Tile(string directory, int image) =>
        Path.Combine(directory, image.ToString(CultureInfo.InvariantCulture) + ".rgba");

    private static JsonDocument Read(string path, int limit)
    {
        using var stream = File.OpenRead(path);
        if (stream.Length < 2 || stream.Length > limit) throw new InvalidDataException("Invalid inventory file size.");
        return JsonDocument.Parse(stream);
    }

    internal static Request? Take(Game game, World current, string link)
    {
        var path = Path.Combine(link, "inventory-request.json");
        if (!File.Exists(path)) return null;
        // Claim the file before reading. Do not delete a newer request from the native thread.
        var claimed = Path.Combine(link, "inventory-reading.json");
        File.Move(path, claimed, overwrite: true);
        try
        {
            using var document = Read(claimed, 4096);
            var root = document.RootElement;
            var record = root.GetProperty("record").GetInt32();
            var code = root.GetProperty("code").GetString();
            var world = game.Worlds.FirstOrDefault(w => w.Record == record && w.Code == code);
            var region = root.GetProperty("region").GetString();
            var hash = root.GetProperty("fnv64").GetString();
            var action = root.GetProperty("action").GetString();
            var ticket = root.TryGetProperty("ticket", out var number) ? number.GetInt64() : 0;
            var fresh = root.TryGetProperty("fresh", out var reload) && reload.GetBoolean();
            var images = root.TryGetProperty("images", out var ids)
                ? ids.EnumerateArray().Select(id => id.GetInt32()).ToArray() : Array.Empty<int>();
            if (root.GetProperty("version").GetInt32() != 1 || world == null || world == current ||
                world.Code is "dvd_menu" or "sampler_menu" || region == null ||
                (region == "Europe v1.00" ? "Europe" : region) != game.Region ||
                hash is not { Length: 16 } || !hash.All(char.IsAsciiHexDigit) ||
                ticket < 0 || (fresh && action != "scan") ||
                action is not ("scan" or "preview" or "open" or "cancel") ||
                (action == "preview" ? images.Length is < 1 or > 32 : images.Length != 0) ||
                images.Any(i => i is < 0 or > 65535))
                throw new InvalidDataException("Invalid source level request.");
            return new Request(world, region, hash, action, images.Distinct().ToArray(), ticket, fresh);
        }
        finally { File.Delete(claimed); }
    }

    private static Source VerifyInput(Game game, Request request)
    {
        using var document = Read(game.ManifestPath, MaxCatalog);
        var manifest = document.RootElement;
        var entry = manifest.GetProperty("worlds").EnumerateArray().Single(
            item => item.GetProperty("record").GetInt32() == request.World.Record);
        var index = entry.GetProperty("path").GetString();
        if (manifest.GetProperty("region").GetString() != request.Region ||
            entry.GetProperty("code").GetString() != request.World.Code ||
            index == null || !index.StartsWith($"Worlds/{request.World.Code}/", StringComparison.Ordinal))
            throw new InvalidDataException("This level belongs to a different installation.");
        ProjectArchive.ValidatePath(index);
        var path = Path.Combine(game.DataDirectory, index);
        var stamp = File.GetLastWriteTimeUtc(path).Ticks;
        using var world = Read(path, MaxCatalog);
        if (world.RootElement.GetProperty("fnv64").GetString() != request.Hash)
            throw new InvalidDataException("The selected source level has changed.");
        return new Source(path, request.Region, request.Hash, stamp,
            File.GetLastWriteTimeUtc(SafeHouseInstallations.BundledRuntimePath).Ticks);
    }

    private static HashSet<int> ValidateCatalog(string path, Request request)
    {
        using var document = Read(path, MaxCatalog);
        var root = document.RootElement;
        if (root.GetProperty("version").GetInt32() != 1 ||
            root.GetProperty("record").GetInt32() != request.World.Record ||
            root.GetProperty("code").GetString() != request.World.Code ||
            root.GetProperty("region").GetString() != request.Region ||
            root.GetProperty("fnv64").GetString() != request.Hash)
            throw new InvalidDataException("Source catalog identity mismatch.");
        var items = root.GetProperty("items");
        if (items.GetArrayLength() is 0 or > 65536) throw new InvalidDataException("Invalid inventory size.");
        var ids = new HashSet<int>();
        foreach (var item in items.EnumerateArray())
        {
            var image = item.GetProperty("image").GetInt32();
            if (image is < -1 or > 65535) throw new InvalidDataException("Invalid inventory tile.");
            if (image >= 0) ids.Add(image);
        }
        if (!request.Images.All(ids.Contains)) throw new InvalidDataException("Unknown inventory tile.");
        return ids;
    }

    // Empty files are an intentional negative cache for non-renderable objects.
    private static bool ValidTile(string path) => new FileInfo(path) is { Exists: true, Length: 0 or TileBytes };

    internal async Task ProcessAsync(Game game, string link, Request request, CancellationToken token)
    {
        token.ThrowIfCancellationRequested();
        var source = VerifyInput(game, request);
        if (request.Action is "open" or "cancel") return;
        var record = request.World.Record;
        var destination = DirectoryFor(link, request.World);
        var catalog = Path.Combine(destination, "catalog.json");
        Directory.CreateDirectory(destination);
        File.Delete(Path.Combine(destination, "error.txt"));
        var ready = cache.TryGetValue(record, out var saved) && !request.Fresh &&
            saved.Source == source && File.Exists(catalog);
        if (ready)
        {
            using var stream = File.OpenRead(catalog);
            ready = stream.Length is > 1 and <= MaxCatalog && SHA256.HashData(stream).SequenceEqual(saved!.Digest);
        }
        // A preview refers to image numbers from the acknowledged generation.
        // On a cache mismatch require a fresh scan before authorizing any tile.
        if (request.Action == "preview" && !ready)
            throw new InvalidDataException("The inventory changed. Reload the source catalog.");
        if (ready && !request.Images.All(saved!.Images.Contains))
            throw new InvalidDataException("Requested thumbnail is not in this catalog.");
        var missing = request.Images.Where(i => !ready || !ValidTile(Tile(destination, i))).ToArray();
        if (ready && missing.Length == 0) return;

        SafeHousePlaytest.RequireBundledRuntime(SafeHouseInstallations.BundledRuntimePath, "WorldEditor");
        var scratch = Directory.CreateTempSubdirectory("sly-sdk-playtest-");
        try
        {
            var output = scratch.CreateSubdirectory("Inventory").FullName;
            File.WriteAllBytes(Path.Combine(output, "images.json"), JsonSerializer.SerializeToUtf8Bytes(missing));
            await ExportAsync(Start(game, request.World, scratch, output), token).ConfigureAwait(false);
            token.ThrowIfCancellationRequested();
            if (!File.Exists(Path.Combine(output, "done")) || VerifyInput(game, request) != source)
                throw new InvalidDataException("The editor could not confirm this source level.");
            var generated = Path.Combine(output, "catalog.json");
            var images = ValidateCatalog(generated, request);
            // Matching image numbers alone do not prove the same object order.
            byte[] digest;
            using (var stream = File.OpenRead(generated)) digest = SHA256.HashData(stream);
            if ((ready && !digest.SequenceEqual(saved!.Digest)) || missing.Any(i => !ValidTile(Tile(output, i))))
                throw new InvalidDataException("Incomplete inventory preview.");
            token.ThrowIfCancellationRequested();
            var incoming = ready ? destination : scratch.CreateSubdirectory("Ready").FullName;
            foreach (var image in missing)
                File.Move(Tile(output, image), Tile(incoming, image), overwrite: true);
            if (!ready)
            {
                // Publish a complete new generation. An image number must not refer
                // to a tile from a failed export or an older version of the level.
                File.Move(generated, Path.Combine(incoming, "catalog.json"));
                token.ThrowIfCancellationRequested();
                Directory.Move(destination, Path.Combine(scratch.FullName, "Retired"));
                cache.Remove(record);
                Directory.Move(incoming, destination);
                cache[record] = new Catalog(source, images, digest);
            }
        }
        finally { SafeHousePlaytest.RemoveSession(scratch); }
    }

    internal static void Complete(string link, Request request, bool ok)
    {
        if (request.Ticket == 0 || request.Action is not ("scan" or "preview")) return;
        var directory = Directory.CreateDirectory(DirectoryFor(link, request.World)).FullName;
        var pending = Path.Combine(directory, "reply.tmp");
        var reply = new { version = 1, record = request.World.Record, code = request.World.Code,
            region = request.Region, fnv64 = request.Hash, action = request.Action, ticket = request.Ticket, ok };
        File.WriteAllBytes(pending, JsonSerializer.SerializeToUtf8Bytes(reply));
        var ticket = request.Ticket.ToString(CultureInfo.InvariantCulture);
        File.Move(pending, Path.Combine(directory, $"reply-{ticket}.json"), overwrite: true);
    }

    internal static void Report(string link, World world, string message)
    {
        var directory = Directory.CreateDirectory(DirectoryFor(link, world));
        var pending = Path.Combine(directory.FullName, "error.tmp");
        File.WriteAllText(pending, message);
        File.Move(pending, Path.Combine(directory.FullName, "error.txt"), overwrite: true);
    }

    private static ProcessStartInfo Start(Game game, World world, DirectoryInfo scratch, string output)
    {
        if (output.Contains(';')) throw new InvalidDataException("Invalid inventory temporary directory.");
        var start = new ProcessStartInfo(SafeHouseInstallations.BundledRuntimePath)
        {
            CreateNoWindow = true, UseShellExecute = false, WorkingDirectory = scratch.FullName,
            RedirectStandardOutput = true, RedirectStandardError = true
        };
        foreach (var arg in new[] {
            "--data-dir", game.DataDirectory, "--user-dir", scratch.CreateSubdirectory("Profile").FullName,
            "--mods", scratch.CreateSubdirectory("Mods").FullName, "--no-mod-packages",
            "--editor", world.Record.ToString(CultureInfo.InvariantCulture), "--editor-size", "512x512",
            "--editor-hidden", "--editor-project", Path.Combine(scratch.FullName, "Project"),
            "--editor-do", $"inventoryexport:{output};quit" })
            start.ArgumentList.Add(arg);
        foreach (var key in start.Environment.Keys.ToArray())
            if (key.StartsWith("SLY2", StringComparison.OrdinalIgnoreCase) ||
                key.StartsWith("SLY3", StringComparison.OrdinalIgnoreCase) ||
                key.StartsWith("SLYFORGE_", StringComparison.OrdinalIgnoreCase) ||
                key.StartsWith("SAFEHOUSE_", StringComparison.OrdinalIgnoreCase))
                start.Environment.Remove(key);
        return start;
    }

    private async Task ExportAsync(ProcessStartInfo start, CancellationToken token)
    {
        token.ThrowIfCancellationRequested();
        using var child = Process.Start(start) ?? throw new InvalidOperationException("The background editor could not start.");
        Interlocked.Increment(ref launches);
        var output = SafeHousePlaytest.ReadOutput(child.StandardOutput);
        var errors = SafeHousePlaytest.ReadOutput(child.StandardError);
        try
        {
            await Task.WhenAll(child.WaitForExitAsync(), output, errors)
                .WaitAsync(TimeSpan.FromSeconds(90), token).ConfigureAwait(false);
        }
        finally
        {
            if (!child.HasExited)
            {
                try { child.Kill(entireProcessTree: true); }
                catch (InvalidOperationException) when (child.HasExited) { }
                await child.WaitForExitAsync().ConfigureAwait(false);
            }
        }
        if (child.ExitCode != 0)
            throw new InvalidDataException(errors.Result.LastOrDefault() ?? $"Source editor exited with code {child.ExitCode}.");
    }
}
