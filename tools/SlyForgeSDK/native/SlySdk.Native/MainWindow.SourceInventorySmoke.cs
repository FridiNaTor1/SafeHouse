using System.IO;
using System.Text.Json;
using World = SlySdk.Native.SafeHouseInstallations.World;

namespace SlySdk.Native;

public partial class MainWindow
{
    // Exercise the real native link and the verified WorldEditor binary. Never
    // keep the catalog or game imagery in the smoke report.
    private async Task SmokeSourceInventory(string output, string[] arguments)
    {
        if (!IsSmokeTest() || !arguments.Contains("--smoke-game-profile") ||
            Directory.EnumerateFileSystemEntries(output).Any())
            throw new InvalidOperationException("Use an isolated smoke profile and an empty evidence directory.");
        void Check(bool success, string label)
        {
            File.AppendAllText(Path.Combine(output, "inventory.txt"), (success ? "PASS " : "FAIL ") + label + Environment.NewLine);
            if (!success) throw new InvalidOperationException(label);
        }
        bool us = arguments.Contains("--usa");
        var game = installedGames.Single(item => item.Region == (us ? "USA" : "Europe"));
        var target = game.Worlds.Single(item => item.Code == "v_ext");
        var canal = game.Worlds.Single(item => item.Code == "v_canal");
        var island = game.Worlds.Single(item => item.Code == "m_ext");
        using var installation = JsonDocument.Parse(File.ReadAllBytes(game.ManifestPath));
        var region = installation.RootElement.GetProperty("region").GetString();
        installedGames = [game];
        UseInstallation(game);
        Run(us ? "language-en" : "language-nl");
        StartProject("Source inventory", "Studio QA", demo: false, includeSourceExamples: false);
        recoveryFolder = Path.Combine(output, "drafts");
        Run("worlds");
        OpenWorldSelection(target, preferEditor: true);
        var session = nativeWorldSession ?? throw new InvalidOperationException("No editor viewport.");
        var queue = session.Inventory;
        var job = session.Link("inventory-request.json");
        var root = session.Link("inventory");
        string Results(World w) => Path.Combine(root, w.Record.ToString(System.Globalization.CultureInfo.InvariantCulture));
        string IndexHash(World w)
        {
            using var index = JsonDocument.Parse(File.ReadAllBytes(Path.Combine(game.DataDirectory, "Worlds", w.Code, w.Code + ".world.json")));
            return index.RootElement.GetProperty("fnv64").GetString()!;
        }
        void Send(World w, string action, int[]? ids = null, string? hash = null, long ticket = 0, bool fresh = false)
        {
            var message = new { version = 1, record = w.Record, code = w.Code, region, fnv64 = hash ?? IndexHash(w),
                action, ticket, fresh, images = ids ?? Array.Empty<int>() };
            File.WriteAllBytes(job + ".tmp", JsonSerializer.SerializeToUtf8Bytes(message));
            File.Move(job + ".tmp", job);
        }
        Task Finish() => WaitForNativeWorld(session,
            () => !File.Exists(job) && queue.Next == null && queue.Running.IsCompleted, TimeSpan.FromSeconds(110));
        try
        {
            await WaitForNativeWorld(session, () => session.Ready, TimeSpan.FromSeconds(110));
            var viewport = RequireSdkEditorWindow(session, dataOnly: false);
            Check(queue.Cache.Launches == 0 && !Directory.Exists(root), $"{game.Region} · no background launch at startup");
            Send(canal, "preview", Enumerable.Range(0, 33).ToArray());
            bool rejected = false;
            try { SafeHouseSourceWorld.Take(game, target, session.LinkDirectory); }
            catch (InvalidDataException) { rejected = true; }
            Check(rejected && !File.Exists(job), "Oversized batch rejected and consumed");
            Send(canal, "scan", hash: IndexHash(canal) == "0000000000000000" ? "1111111111111111" : "0000000000000000");
            await Finish();
            var catalog = Path.Combine(Results(canal), "catalog.json");
            var error = Path.Combine(Results(canal), "error.txt");
            Check(File.Exists(error) && !File.Exists(catalog) && queue.Cache.Launches == 0, "Stale level rejected before launch");
            Send(canal, "scan");
            await Finish();
            Check(!File.Exists(error) && File.Exists(catalog) && queue.Cache.Launches == 1 &&
                Directory.GetDirectories(root).Length == 1, "Only requested source loaded after retry");
            using var index = JsonDocument.Parse(File.ReadAllBytes(catalog));
            var ids = index.RootElement.GetProperty("items").EnumerateArray()
                .OrderByDescending(item => item.TryGetProperty("width", out var w) && w.GetInt32() >= 64 &&
                    item.TryGetProperty("height", out var h) && h.GetInt32() >= 64)
                .Select(item => item.GetProperty("image").GetInt32()).Where(i => i >= 0).Distinct().Take(12).ToArray();
            Check(ids.Length > 0, "Canal inventory advertises previews");
            Send(canal, "preview", ids);
            await Finish();
            var tiles = ids.Select(id => File.ReadAllBytes(Path.Combine(Results(canal), $"{id}.rgba"))).ToArray();
            Check(queue.Cache.Launches == 2 && tiles.All(bytes => bytes.Length is 0 or 65536) &&
                tiles.Any(bytes => Enumerable.Range(0, bytes.Length / 4).Where(i => bytes[4 * i + 3] != 0)
                    .Select(i => BitConverter.ToUInt32(bytes, i * 4) & 0xFFFFFFu).Distinct().Take(8).Count() >= 8),
                "Visible non-uniform 128 by 128 thumbnail in a single batch");
            Send(canal, "preview", ids);
            await Finish();
            Check(!File.Exists(error) && queue.Cache.Launches == 2, "Warm thumbnail request launches no editor");
            Send(island, "scan");
            await WaitForNativeWorld(session, () => queue.Cache.Launches == 3, TimeSpan.FromSeconds(30));
            Send(island, "cancel");
            PollSourceInventory(session);
            await Finish();
            Check(!File.Exists(Path.Combine(Results(island), "catalog.json")) &&
                !File.Exists(Path.Combine(Results(island), "error.txt")), "Cancellation publishes no partial catalog");
            Check(nativeWorldSession == session && activeWorld == target && !session.Dirty &&
                RequireSdkEditorWindow(session, dataOnly: false) == viewport, "Visible world and viewport preserved");
            // Preserve a valid JSON shape while changing the bytes of a cached
            // catalog. A warm preview must verify the whole source generation.
            File.AppendAllText(catalog, " ");
            Send(canal, "preview", ids, ticket: 41);
            await Finish();
            var reply = Path.Combine(Results(canal), "reply-41.json");
            using (var failure = JsonDocument.Parse(File.ReadAllBytes(reply)))
                Check(failure.RootElement.GetProperty("ticket").GetInt64() == 41 &&
                    !failure.RootElement.GetProperty("ok").GetBoolean() && File.Exists(error) &&
                    queue.Cache.Launches == 3, "Changed cache rejected without launching a preview");
            Send(canal, "scan", ticket: 42, fresh: true);
            await Finish();
            using (var recovered = JsonDocument.Parse(File.ReadAllBytes(Path.Combine(Results(canal), "reply-42.json"))))
                Check(recovered.RootElement.GetProperty("ticket").GetInt64() == 42 &&
                    recovered.RootElement.GetProperty("ok").GetBoolean() && !File.Exists(error) &&
                    queue.Cache.Launches == 4 && activeWorld == target && nativeWorldSession == session &&
                    !session.Dirty, "Explicit retry replaces old failure without switching or editing the world");
            Send(canal, "open");
            using var timeout = new CancellationTokenSource(TimeSpan.FromSeconds(110));
            while (nativeWorldSession == session || nativeWorldSession is not { Ready: true })
                await Task.Delay(50, timeout.Token);
            Check(activeWorld == canal && !Directory.Exists(session.Scratch.FullName), "Explicit Open switched level and removed old cache");
        }
        finally
        {
            StopNativeWorld();
            await nativeWorldTask;
        }
    }
}
