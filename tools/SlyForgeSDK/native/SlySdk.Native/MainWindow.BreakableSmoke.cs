using System.IO;
using System.IO.Compression;
using System.Text.Json;

namespace SlySdk.Native;

public partial class MainWindow
{
    // Exercise the hosted ImGui inspector using its own mouse queue. No desktop input.
    private async Task SmokeBreakable(string output)
    {
        if (output.Contains(';') || Directory.EnumerateFileSystemEntries(output).Any())
            throw new InvalidOperationException("Use an empty evidence directory without a semicolon.");
        var usa = Environment.GetCommandLineArgs().Contains("--usa");
        var language = usa ? "nl" : "en";
        Width = 1510;
        Height = 900;
        Run("language-" + language);
        var game = installedGames.Single(item => item.Region == (usa ? "USA" : "Europe")) with { RuntimePath = null };
        installedGames = [game];
        UseInstallation(game);
        StartProject("Cave chair", "SlyForge", demo: false, includeSourceExamples: false);
        project!.UpdateMetadata(project.Name, project.Author, "1.0.0", "Breakable placement regression", null, "world");
        recoveryFolder = Path.Combine(output, "drafts");
        var cave = game.Worlds.Single(item => item.Code == "o_cave_a");
        const string world = "Worlds/o_cave_a/World/";
        const string part = world + "166 o_cave_a/Objects.bin";
        const string chair = world + "161 chair/Objects.bin";
        const string groups = world + "Groups.bin";
        const string cart = world + "005 o_minecart_hide/Objects.bin";
        const string table = world + "159 o_table_bar/Objects.bin";
        const int secondProxy = 38116, cartDrop = 14924;
        var cartProxy = usa ? 127729 : 127735;
        var cartId = usa ? 119017 : 119023;
        var tableProxy = usa ? 122271 : 122277;
        var tableId = usa ? 110229 : 110235;
        var proxyId = usa ? 122261 : 122267;
        var templateId = usa ? 59021 : 59024;
        string Stock(string name) => Path.Combine(game.DataDirectory, name);
        var hashes = new[] { part, chair, cart, table, groups, world + "Options.bin" }
            .ToDictionary(name => name, name => ProjectArchive.FileHash(Stock(name)));
        var stock = File.ReadAllBytes(Stock(part));
        var template = File.ReadAllBytes(Stock(chair));
        var cartTemplate = File.ReadAllBytes(Stock(cart));
        var expectedGroups = File.ReadAllBytes(Stock(groups));
        var objects = Records(stock);
        var proxy = objects.Single(r => r.Id == proxyId && r.Type == 8);
        var source = Records(template).Single();
        // Both retail editions use the same local offsets in this specific fixture.
        // Confirm the event, drop and group before using them as independent expectations.
        const int firstEvent = 5413, drop = 5441;
        var countOffset = expectedGroups.Length - (175 - 161) * 88 + 80;
        if (proxy.End - proxy.Start != 79 || source.Type != 0x6f || source.Id != templateId ||
            !template.AsSpan(firstEvent, 8).SequenceEqual(Convert.FromHexString("68040600FFFFFFFF")) ||
            !template.AsSpan(drop, 10).SequenceEqual(Convert.FromHexString("6F040500FFFFFFFFFFFF")) ||
            BitConverter.ToInt16(expectedGroups, expectedGroups.Length - 175 * 88 - 2) != 175 ||
            BitConverter.ToInt32(expectedGroups, countOffset) != 8)
            throw new InvalidDataException("This Cave installation does not match the shared chair fixture.");
        if (Records(cartTemplate).Single().Id != cartId ||
            !cartTemplate.AsSpan(cartDrop, 10).SequenceEqual(Convert.FromHexString("6F040500FFFFFFFFFFFF")) ||
            Records(File.ReadAllBytes(Stock(table))).Single().Id != tableId ||
            !objects.Any(o => o.Id == tableProxy && o.Type == 8 && o.End - o.Body == 90))
            throw new InvalidDataException("This Cave installation does not match the minecart and protected table fixtures.");
        var expectedLevel = WithoutProxies(proxyId);
        var twoChairsLevel = WithoutProxies(proxyId, secondProxy);
        var cartLevel = WithoutProxies(proxyId, secondProxy, cartProxy);

        string PathFor(string name) => Path.Combine(output, name);
        string Shot(string name) => $"shot:{PathFor(name + ".png")};";
        string Zip(string name) => $"zip:{PathFor(name + ".sly3mod")};";
        // Changes to the length of an event rebuild the world and invalidate old hit targets.
        string Click(string key) => $"inspectgesture:{key};wait:16;";
        const string view = "dock:0;tool:0;selectnear:-3217,-4380,-694;cam:-3120,-4730,-490,105,-20;wait:12;";
        var script = view + Shot("proxy") +
            Click("uniqueprop") + Zip("unique") + Shot("unique") +
            Click("hits") + Zip("hits") + Shot("hits") + "undo;wait:16;" + Zip("undo-hits") +
            Click("fixedloot") + Zip("fixed") + Shot("fixed") +
            Click("noloot") + Zip("none") + Shot("none") +
            "undo;wait:16;" + Zip("undo") + "redo;wait:16;" + Zip("redo") +
            Click("autoloot") + Zip("auto") + Shot("auto") +
            Click("breakable") + Zip("unbreakable") + Shot("unbreakable") +
            Click("breakable") + Zip("restored") + Shot("restored") +
            Click("fixedloot") + Zip("final") + "wait:6;" + Shot("final");
        Run("worlds");
        OpenWorldSelection(cave, script);
        var session = nativeWorldSession ?? throw new InvalidOperationException("Missing SDK level session.");
        var stages = new List<string>();
        try
        {
            await WaitForNativeWorld(session, () => session.Ready, TimeSpan.FromSeconds(110));
            RequireSdkEditorWindow(session);
            await WaitForNativeWorld(session, () => File.Exists(PathFor("final.png")), TimeSpan.FromSeconds(240));
            if (ReadNativeIndicator(session.Link("ui-language.txt")) != language)
                throw new InvalidOperationException("Native inspector did not follow the SDK language.");
            var unique = ReadEdit("unique", expectedLevel);
            var uniqueId = CheckCopy("first chair", template, unique, proxyId);
            var five = Replace(unique, drop, 8, Convert.FromHexString("6F04050005000000"));
            var none = Replace(unique, drop, 8, []);
            var disabled = Replace(unique, firstEvent, 0, Convert.FromHexString("68040600FFFFFFFF6A040500FFFFFFFF"));
            // An empty event with threshold two absorbs two hits. The third runs the original actions.
            Check("hits", Replace(unique, firstEvent, 0, Convert.FromHexString("68040600FFFFFFFF6A04050002000000")));
            Check("undo-hits", unique);
            Check("fixed", five);
            Check("none", none);
            Check("undo", five);
            Check("redo", none);
            Check("auto", unique);
            Check("unbreakable", disabled);
            Check("restored", unique);
            Check("final", five);

            if (!await SaveNativeWorldEdits() || session.Dirty)
                throw new InvalidOperationException("Could not save the edited chair.");
            var saved = PathFor("Breakable.slyn");
            WriteProject(saved, false);
            await CloseViewport(session);
            var savedHash = ProjectArchive.FileHash(saved);
            Open(saved);
            var parts = SafeHouseNativeWorldProject.Read(project!, game, cave).Single().Parts;
            if (parts.Count != 2 || !parts[chair].AsSpan().SequenceEqual(five) || !parts[part].AsSpan().SequenceEqual(expectedLevel))
                throw new InvalidDataException("The reopened .slyn does not contain exactly the expected edits.");
            // Exercise further edits in a disposable viewport restored from the first chair's project.
            // Keep the protected selection last so its exact identity can be checked in the SDK tree.
            var extra = view + Zip("reopened") + "wait:5;" + Shot("reopened") +
                "selectnear:-3577,-4276,-686;frame;wait:12;" + Shot("second-proxy") +
                Click("uniqueprop") + Zip("second") + Shot("second") +
                "selectnear:-631,2636,1274;frame;wait:12;" + Shot("cart-proxy") +
                Click("uniqueprop") + Zip("cart") + Shot("cart") +
                Click("noloot") + Zip("cart-none") + Shot("cart-none") +
                "selectnear:-3430,-4403,-687;frame;wait:12;" + Shot("table") +
                Click("uniqueprop") + Zip("protected") + "wait:5;" + Shot("protected");
            StartNativeWorld(game, cave, extra);
            session = nativeWorldSession ?? throw new InvalidOperationException("Missing reopened Cave viewport.");
            await WaitForNativeWorld(session, () => session.Ready && File.Exists(PathFor("reopened.png")), TimeSpan.FromSeconds(110));
            RequireSdkEditorWindow(session);
            Check("reopened", five);
            await WaitForNativeWorld(session, () => File.Exists(PathFor("protected.png")), TimeSpan.FromSeconds(180));
            var twoChairs = ReadEdit("second", twoChairsLevel);
            var secondId = CheckCopy("second chair", five, twoChairs, secondProxy);
            var cartUnique = ReadEdit("cart", cartLevel, twoChairs);
            var uniqueCartId = CheckCopy("minecart", cartTemplate, cartUnique, cartProxy);
            if (uniqueCartId == uniqueId || uniqueCartId == secondId)
                throw new InvalidDataException("The minecart reused an isolated chair ID.");
            var cartNone = Replace(cartUnique, cartDrop, 8, []);
            if (!ReadEdit("cart-none", cartLevel, twoChairs).AsSpan().SequenceEqual(cartNone))
                throw new InvalidDataException("No loot must remove exactly one drop action from the isolated minecart.");
            var tree = ReadSceneIndicator<LiveSceneSnapshot>(session.Link("scene-tree.json"));
            var selection = ReadSceneIndicator<LiveSceneSelection>(session.Link("scene-selection.json"));
            if (tree == null || selection == null || tree.Epoch != selection.Epoch ||
                !tree.Objects.Any(row => row.Id == selection.Primary && row.Oid == tableId && row.Instance == tableProxy))
                throw new InvalidDataException($"Protected table test did not select table {tableId}, proxy {tableProxy}.");
            if (!ReadEdit("protected", cartLevel, twoChairs).AsSpan().SequenceEqual(cartNone))
                throw new InvalidDataException("Attempting to isolate a protected table modified the minecart.");
            await CloseViewport(session);
            if (ProjectArchive.FileHash(saved) != savedHash)
                throw new InvalidDataException("The disposable editing session changed Breakable.slyn.");
            foreach (var (file, hash) in hashes)
                if (ProjectArchive.FileHash(Stock(file)) != hash)
                    throw new InvalidDataException($"Original game data changed in {file}.");
            File.WriteAllText(PathFor("breakable-pass.json"), JsonSerializer.Serialize(new
            {
                game.Region, cave.Code, language, proxyId, templateId, uniqueId, hits = 3, stages,
                secondProxy, secondId, cartProxy, cartId, uniqueCartId, tableProxy, tableId,
                stock = hashes, saved = savedHash
            }, new JsonSerializerOptions { WriteIndented = true }));
        }
        finally
        {
            if (session == nativeWorldSession) await CloseViewport(session);
        }

        async Task CloseViewport(NativeWorldSession viewport)
        {
            viewport.DiscardOnClose = true;
            var task = nativeWorldTask;
            StopNativeWorld();
            await task.WaitAsync(TimeSpan.FromSeconds(25));
        }

        // Only the listed top-level proxies disappear, including their bytes and count.
        // Removing the highest offsets first preserves offsets into the original fixture.
        byte[] WithoutProxies(params int[] ids)
        {
            var bytes = stock;
            foreach (var placement in ids.Select(id => objects.Single(r => r.Id == id && r.Type == 8))
                         .OrderByDescending(r => r.Start))
            {
                if (placement.End - placement.Start != 79)
                    throw new InvalidDataException($"Unexpected proxy length for {placement.Id}.");
                bytes = [.. bytes.AsSpan(0, placement.Start), .. bytes.AsSpan(placement.End)];
            }
            BitConverter.GetBytes(checked((short)(objects.Count - ids.Length))).CopyTo(bytes, 0);
            return bytes;
        }

        // A mode 2 record loads once. Its group retains all earlier records and padding.
        // Both template matrices are identity, so the copy must have the proxy's placement.
        int CheckCopy(string name, byte[] before, byte[] after, int placementId)
        {
            var placement = objects.Single(o => o.Id == placementId && o.Type == 8);
            var existing = Records(before);
            var original = existing[0];
            var result = Records(after);
            if (result.Count != existing.Count + 1)
                throw new InvalidDataException($"Expected one new record for the {name}.");
            var copy = result[^1];
            if (copy.Start != existing[^1].End || after[copy.Start] != 2 || copy.Type != original.Type ||
                copy.Id <= objects.Max(o => o.Id) || existing.Any(o => o.Id == copy.Id) ||
                copy.End - copy.Start != original.End - original.Start ||
                !after.AsSpan(2, copy.Start - 2).SequenceEqual(before.AsSpan(2, copy.Start - 2)) ||
                !after.AsSpan(copy.End).SequenceEqual(before.AsSpan(existing[^1].End)))
                throw new InvalidDataException($"Isolating the {name} failed to preserve the template or a previous copy.");
            var expected = before[original.Start..original.End];
            expected[0] = 2;
            BitConverter.GetBytes(copy.Id).CopyTo(expected, 3);
            for (var i = 0; i < 48; i += 4)
            {
                var oldValue = BitConverter.ToSingle(stock, placement.Body + 7 + i);
                var newValue = BitConverter.ToSingle(after, copy.Start + 24 + i);
                if (!float.IsFinite(newValue) || Math.Abs(newValue - oldValue) > 0.001f)
                    throw new InvalidDataException($"The isolated {name} moved or rotated.");
            }
            // Matrix multiplication can change the sign of zero.
            Array.Copy(after, copy.Start + 24, expected, 24, 48);
            if (!after.AsSpan(copy.Start, expected.Length).SequenceEqual(expected))
                throw new InvalidDataException($"The isolated {name} lost template data.");
            return copy.Id;
        }

        static byte[] Replace(byte[] group, int templateOffset, int remove, byte[] insert)
        {
            var records = Records(group);
            var copy = records[^1];
            var at = copy.Start + templateOffset - records[0].Start;
            byte[] bytes = [.. group.AsSpan(0, at), .. insert, .. group.AsSpan(at + remove)];
            BitConverter.GetBytes(copy.End - copy.Body + insert.Length - remove).CopyTo(bytes, copy.Body - 4);
            return bytes;
        }

        void Check(string name, byte[] expected)
        {
            if (!ReadEdit(name, expectedLevel).AsSpan().SequenceEqual(expected))
                throw new InvalidDataException($"Unexpected chair event, length or unrelated bytes after {name}.");
        }

        byte[] ReadEdit(string name, byte[] level, byte[]? chairs = null)
        {
            using var zip = ZipFile.OpenRead(PathFor(name + ".sly3mod"));
            byte[] Read(string file)
            {
                var entry = zip.GetEntry("files/" + file) ?? throw new InvalidDataException($"Missing {file} in {name}.");
                using var stream = entry.Open();
                using var bytes = new MemoryStream();
                stream.CopyTo(bytes);
                return bytes.ToArray();
            }
            if (zip.Entries.Count != (chairs == null ? 3 : 4) || zip.GetEntry("mod.json") == null)
                throw new InvalidDataException($"Unexpected exported parts in {name}. Groups.bin and the table must be unchanged.");
            if (!Read(part).AsSpan().SequenceEqual(level))
                throw new InvalidDataException($"Missing or unrelated level placement changes in {name}.");
            stages.Add(name);
            if (chairs == null) return Read(chair);
            if (!Read(chair).AsSpan().SequenceEqual(chairs))
                throw new InvalidDataException($"A previously isolated chair was modified in {name}.");
            return Read(cart);
        }

        // Sly 3 top-level Objects.bin records, including mode 1's variable filter prefix.
        static List<(int Start, int Body, int End, int Type, int Id)> Records(byte[] data)
        {
            using var reader = new BinaryReader(new MemoryStream(data));
            var count = reader.ReadInt16();
            var records = new List<(int, int, int, int, int)>(count);
            for (var i = 0; i < count; i++)
            {
                var start = (int)reader.BaseStream.Position;
                if (reader.ReadByte() == 1)
                {
                    var prefix = reader.ReadByte() * 2 + reader.ReadByte() * 4;
                    reader.BaseStream.Position += prefix;
                }
                var type = reader.ReadInt16();
                var id = reader.ReadInt32();
                reader.ReadInt16(); // script
                var size = reader.ReadInt32();
                var body = (int)reader.BaseStream.Position;
                if (size < 0 || size > data.Length - body)
                    throw new InvalidDataException($"Invalid record length at {start}.");
                records.Add((start, body, body + size, type, id));
                reader.BaseStream.Position = body + size;
            }
            return records;
        }
    }
}
