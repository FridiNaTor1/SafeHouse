using System.IO;
using System.IO.Compression;
using System.Text.Json;
using System.Windows.Media.Imaging;

namespace SlySdk.Native;

public partial class MainWindow
{
    // Private regression replay with ImGui pointer events inside the hosted viewport.
    // Use real lamp records. No desktop cursor or input device is controlled.
    private async Task SmokeSceneContext(string output)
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
        StartProject("Viewport lamp test", "SlyForge", demo: false, includeSourceExamples: false);
        project!.UpdateMetadata(project.Name, project.Author, "1.0.0", "Viewport editing regression", null, "world");
        recoveryFolder = Path.Combine(output, "drafts");
        const string waterPart = "Worlds/v_gauntlet/World/225 v_gauntlet/Objects.bin";
        var waterPath = Path.Combine(game.DataDirectory, waterPart);
        var originalWater = File.ReadAllBytes(waterPath);
        var surface = usa ? 143449 : 143457;
        var selectWater = $"waterpick:{surface};wait:8;";
        var cave = game.Worlds.Single(item => item.Code == "o_cave_a");
        const string part = "Worlds/o_cave_a/World/166 o_cave_a/Objects.bin";
        var installed = Path.Combine(game.DataDirectory, part);
        var stock = File.ReadAllBytes(installed);
        var stockCount = BitConverter.ToInt16(stock);
        string PathFor(string name) => Path.Combine(output, name);
        string Shot(string name) => $"shot:{PathFor(name + ".png")};";
        string Zip(string name) => $"zip:{PathFor(name + ".sly3mod")};";
        // A third lamp leaves the previous multi-selection. The E click after a
        // right-drag must find no open context menu. All clicks go through ImGui.
        const string selectLamp = "select:127496;wait:2;select:33726;wait:5;";
        var script = "select:33726;frame;dock:0;tool:1;wait:8;" + Shot("initial") +
            "scenegesture:fly;wait:5;scenegesture:E;wait:5;" + Shot("flight") +
            "frame;wait:20;scenegesture:open;wait:5;" + Shot("menu") +
            "scenegesture:E;wait:4;" + Shot("rotate") +
            "wait:20;scenegesture:open;scenegesture:R;wait:4;" + Shot("scale") +
            "wait:20;scenegesture:open;scenegesture:W;wait:4;" + Shot("move") +
            "inspectgesture:swatch;wait:8;" + Shot("moonlight") + Zip("moonlight") +
            "undo;wait:8;" + Zip("undo-moonlight") + selectLamp +
            "selectadd:33740;frame;wait:8;scenegesture:open;wait:5;" + Shot("group") +
            "scenegesture:Ctrl+D;wait:8;" + Shot("duplicate") + Zip("duplicate") +
            "undo;wait:8;" + Zip("undo-copy") + "redo;wait:8;" + Zip("redo-copy") +
            "undo;wait:8;tool:0;selectnear:-3217,-4380,-694;cam:-3120,-4730,-490,105,-20;wait:8;" + Shot("chair") +
            "selectnear:-3430,-4403,-687;cam:-3200,-4750,-443,125,-20;wait:8;" + Shot("table") +
            "tool:1;" + selectLamp + "inspectgesture:frame;wait:5;" + Shot("inspector") +
            "wait:55;" + Shot("compact") + "inspectgesture:dragx;wait:5;" + Shot("drag") + Zip("drag") +
            "selectadd:33740;mirror:x;wait:5;" + Zip("drag-mirror") +
            "undo;wait:5;" + Zip("undo-drag-mirror") + selectLamp +
            "inspectgesture:reset;wait:5;" + Shot("reset") + Zip("reset") +
            "undo;wait:5;" + Zip("undo-reset") + "undo;wait:5;" + Zip("undo-drag") +
            selectLamp + "selectadd:33740;mirror:x;frame;wait:4;" + Zip("mirror") +
            "undo;wait:4;" + Zip("undo-mirror") + "redo;wait:4;" + Zip("redo-mirror") + Shot("reflected");

        Run("worlds");
        OpenWorldSelection(cave, script);
        var session = nativeWorldSession ?? throw new InvalidOperationException("Missing SDK level session.");
        try
        {
            await WaitForNativeWorld(session, () => session.Ready, TimeSpan.FromSeconds(110));
            RequireSdkEditorWindow(session);
            var tools = new Dictionary<string, string>();
            foreach (var (shot, expected) in new[] { ("flight", "move"), ("rotate", "rotate"), ("scale", "scale"), ("move", "move") })
            {
                await WaitForNativeWorld(session, () => File.Exists(PathFor(shot + ".png")), TimeSpan.FromSeconds(45));
                var tool = ReadNativeIndicator(session.Link("tool.txt"));
                if (tool != expected)
                    throw new InvalidOperationException($"After {shot}, the editor reported {tool ?? "no tool"} instead of {expected}.");
                tools.Add(shot, tool);
            }
            await WaitForNativeWorld(session, () => File.Exists(PathFor("inspector.png")), TimeSpan.FromSeconds(100));
            Width = MinWidth;
            Height = MinHeight;
            UpdateLayout();
            await WaitForNativeWorld(session, () => File.Exists(PathFor("reflected.png")), TimeSpan.FromSeconds(100));
            var normal = ImageSize("inspector");
            var compact = ImageSize("compact");
            if (compact.Width >= normal.Width || compact.Height >= normal.Height)
                throw new InvalidOperationException("The level scene did not resize with the compact SDK window.");
            if (ReadNativeIndicator(session.Link("ui-language.txt")) != language)
                throw new InvalidOperationException("Native menu did not follow the SDK language.");
            var duplicate = ReadEdit("duplicate");
            CheckHistory("copy", duplicate);
            var reflected = ReadEdit("mirror");
            VerifyLampEdits(duplicate, reflected);
            CheckHistory("mirror", reflected);
            if (!await SaveNativeWorldEdits() || session.Dirty)
                throw new InvalidOperationException("The reflected placement failed to save.");
            var saved = PathFor("Reflected.slyn");
            WriteProject(saved, false);
            var savedPart = SafeHouseNativeWorldProject.Read(ProjectArchive.Load(saved), game, cave).Single().Parts[part];
            if (!savedPart.AsSpan().SequenceEqual(reflected) || !stock.AsSpan().SequenceEqual(File.ReadAllBytes(installed)))
                throw new InvalidOperationException("Project and export differ or the original level was modified.");
            await CloseViewport(session);
            Width = 1510;
            Height = 900;
            UpdateLayout();
            var venice = game.Worlds.Single(item => item.Code == "v_gauntlet");
            var modes = new[] { "all", "lights", "selection" };
            OpenWorldSelection(venice, "dock:0;wait:10;" + Shot("gauntlet-default") +
                string.Concat(modes.Select(mode => $"scenemarkers:{mode};wait:6;" + Shot("gauntlet-" + mode))) + "wait:5;" + Shot("gauntlet-end") +
                selectWater + Shot("water") + Zip("before-water") +
                "inspectgesture:watergentle;wait:18;" + Shot("gentle") + Zip("gentle") +
                "inspectgesture:waterreverse;wait:12;" + Zip("reverse") +
                "undo;wait:14;" + Zip("water-undo") + "redo;wait:14;" + Zip("water-redo") + Shot("water-end"));
            session = nativeWorldSession ?? throw new InvalidOperationException("Missing Venice level session.");
            await WaitForNativeWorld(session, () => session.Ready && File.Exists(PathFor("gauntlet-end.png")), TimeSpan.FromSeconds(110));
            RequireSdkEditorWindow(session);
            await WaitForNativeWorld(session, () => File.Exists(PathFor("water-end.png")), TimeSpan.FromSeconds(110));
            CheckStock("before-water");
            if (modes.Any(mode => ImageSize("gauntlet-" + mode) != ImageSize("gauntlet-default")))
                throw new InvalidOperationException("Changing scene markers affected project data or viewport size.");
            VerifyCurrent();
            File.WriteAllText(PathFor("scene-context-pass.json"), JsonSerializer.Serialize(new
            {
                game.Region, cave.Code, language, tools, stockCount, normal, compact,
                duplicateCount = BitConverter.ToInt16(duplicate), mirrorAxis = "X", lamps = new[] { 33726, 33740 },
                undoRedo = new[] { "copy", "mirror" }, undo = new[] { "moonlight", "drag", "drag-mirror", "reset" },
                markerScreenshots = new { venice.Code, modes }, surface, saved = ProjectArchive.FileHash(saved)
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

        System.Drawing.Size ImageSize(string name)
        {
            using var stream = File.OpenRead(PathFor(name + ".png"));
            var frame = BitmapFrame.Create(stream, BitmapCreateOptions.DelayCreation, BitmapCacheOption.None);
            return new System.Drawing.Size(frame.PixelWidth, frame.PixelHeight);
        }

        void VerifyCurrent()
        {
            // This unfiltered top-level surface has no saved current. Adding
            // option 928 inserts only its ID and a local float3 in this record.
            const int start = 3484210;
            const int length = 8817;
            var gentle = ReadEdit("gentle", waterPart);
            var reverse = ReadEdit("reverse", waterPart);
            var vector = new byte[14];
            BitConverter.GetBytes((short)928).CopyTo(vector, 0);
            BitConverter.GetBytes(75f).CopyTo(vector, 2);
            var relative = gentle.AsSpan(start + 13, length + vector.Length).IndexOf(vector);
            if (relative < 0 || BitConverter.ToInt32(originalWater, start + 3) != surface ||
                BitConverter.ToInt32(originalWater, start + 9) != length)
                throw new InvalidDataException("Expected a gentle horizontal flow on the selected water surface.");
            var at = start + 13 + relative;
            byte[] expected = [.. originalWater.AsSpan(0, at), .. vector, .. originalWater.AsSpan(at)];
            BitConverter.GetBytes(length + vector.Length).CopyTo(expected, start + 9);
            if (!expected.AsSpan().SequenceEqual(gentle) ||
                !ReadEdit("water-undo", waterPart).AsSpan().SequenceEqual(gentle))
                throw new InvalidDataException("Unexpected bytes on setting or undoing the current.");
            for (var i = 0; i < 3; i++)
            {
                var offset = at + 2 + i * 4;
                BitConverter.GetBytes(-BitConverter.ToSingle(gentle, offset)).CopyTo(expected, offset);
            }
            if (!expected.AsSpan().SequenceEqual(reverse) ||
                !ReadEdit("water-redo", waterPart).AsSpan().SequenceEqual(reverse) ||
                !File.ReadAllBytes(waterPath).AsSpan().SequenceEqual(originalWater))
                throw new InvalidDataException("Reversing the flow or redoing changed unexpected data.");
        }

        byte[] ReadEdit(string name, string target = part)
        {
            using var zip = ZipFile.OpenRead(PathFor(name + ".sly3mod"));
            var entry = zip.GetEntry("files/" + target);
            if (entry == null || zip.Entries.Count != 2 || zip.GetEntry("mod.json") == null)
                throw new InvalidOperationException($"Expected one edited object file in {name}.");
            using var stream = entry.Open();
            using var bytes = new MemoryStream();
            stream.CopyTo(bytes);
            return bytes.ToArray();
        }

        void CheckHistory(string name, byte[] expected)
        {
            CheckStock("undo-" + name);
            if (!ReadEdit("redo-" + name).AsSpan().SequenceEqual(expected))
                throw new InvalidOperationException($"Redo failed for {name}.");
        }

        void CheckStock(string name)
        {
            using var zip = ZipFile.OpenRead(PathFor(name + ".sly3mod"));
            if (zip.Entries.Count == 1 && zip.GetEntry("mod.json") != null) return;
            // Reset is an edit restoring original values. Undo removes the edit itself.
            if (name == "reset" && ReadEdit(name).AsSpan().SequenceEqual(stock)) return;
            throw new InvalidOperationException($"Expected an unmodified level after {name}.");
        }

        void VerifyLampEdits(byte[] copy, byte[] actual)
        {
            // The two fixtures are independent identity-basis lamps. Read the
            // original object table once to locate them and the stock trailer.
            var offsets = new List<int>();
            using var reader = new BinaryReader(new MemoryStream(stock, writable: false));
            reader.ReadInt16();
            for (int i = 0; i < stockCount; ++i)
            {
                int mode = reader.ReadByte();
                if (mode == 1)
                {
                    int skip = 2 * reader.ReadByte() + 4 * reader.ReadByte();
                    reader.BaseStream.Position += skip;
                }
                int type = reader.ReadInt16(), id = reader.ReadInt32(), script = reader.ReadInt16();
                int size = reader.ReadInt32();
                if (id is 33726 or 33740)
                {
                    if (mode != 0 || type != 4 || script != -1 || size != 104)
                        throw new InvalidOperationException("The expected lamp layout changed.");
                    offsets.Add((int)reader.BaseStream.Position + 2);
                }
                reader.BaseStream.Position += size;
            }
            if (offsets.Count != 2) throw new InvalidOperationException("Expected two original lamps.");
            // Duplicate inserts two records after the last object, before the stock trailer.
            const int record = 117;
            int end = (int)reader.BaseStream.Position;
            if (BitConverter.ToInt16(copy) != stockCount + 2 || copy.Length != stock.Length + 2 * record ||
                !copy.AsSpan(2, end - 2).SequenceEqual(stock.AsSpan(2, end - 2)) ||
                !copy.AsSpan(end + 2 * record).SequenceEqual(stock.AsSpan(end)))
                throw new InvalidOperationException("Right-click did not duplicate exactly the two selected lights.");
            var ids = new HashSet<int>();
            // Mirror X around the midpoint. Preserve every other byte.
            var expected = stock.ToArray();
            for (int i = 0; i < 2; ++i)
            {
                var matrix = offsets[i];
                var clone = stock.AsSpan(matrix - 15, record).ToArray();
                var newId = BitConverter.ToInt32(copy, end + record * i + 3);
                BitConverter.GetBytes(newId).CopyTo(clone, 3);
                BitConverter.GetBytes(BitConverter.ToSingle(stock, matrix + 36) + 250f).CopyTo(clone, 15 + 36);
                if (newId is 33726 or 33740 || !ids.Add(newId) || !copy.AsSpan(end + record * i, record).SequenceEqual(clone))
                    throw new InvalidOperationException("Duplicate did not preserve the lights, offset or unique IDs.");
                BitConverter.GetBytes(-1f).CopyTo(expected, matrix);
                Array.Copy(stock, offsets[1 - i] + 36, expected, matrix + 36, sizeof(float));
            }
            if (!expected.AsSpan().SequenceEqual(actual))
                throw new InvalidOperationException("Mirror X did not preserve the level outside the two reflected transforms.");

            // The Moonlight preset (#83B5FF) may change only this lamp's HSV field.
            var moon = ReadEdit("moonlight");
            int hsv = offsets[0] + 60;
            if (moon.Length != stock.Length || !moon.AsSpan(0, hsv).SequenceEqual(stock.AsSpan(0, hsv)) ||
                !moon.AsSpan(hsv + 12).SequenceEqual(stock.AsSpan(hsv + 12)) ||
                !(Math.Abs(BitConverter.ToSingle(moon, hsv) - 215.80645f) < .001f) ||
                !(Math.Abs(BitConverter.ToSingle(moon, hsv + 4) - 124) < .001f) ||
                BitConverter.ToSingle(moon, hsv + 8) != 255)
                throw new InvalidOperationException("The selected colour did not reach exactly the first lamp.");
            CheckStock("undo-moonlight");
            var drag = ReadEdit("drag");
            int firstX = offsets[0] + 36;
            float moved = BitConverter.ToSingle(drag, firstX);
            var positionOnly = stock.ToArray();
            BitConverter.GetBytes(moved).CopyTo(positionOnly, firstX);
            if (!float.IsFinite(moved) || moved <= BitConverter.ToSingle(stock, firstX) ||
                !drag.AsSpan().SequenceEqual(positionOnly) ||
                !ReadEdit("undo-drag-mirror").AsSpan().SequenceEqual(drag) ||
                !ReadEdit("undo-reset").AsSpan().SequenceEqual(drag))
                throw new InvalidOperationException("The inspector X drag or undo changed an unexpected field.");
            CheckStock("reset");
            CheckStock("undo-drag");
            BitConverter.GetBytes(moved).CopyTo(expected, offsets[1] + 36);
            if (!ReadEdit("drag-mirror").AsSpan().SequenceEqual(expected))
                throw new InvalidOperationException("Mirroring did not use the position edited in the inspector.");
        }
    }
}
