using System.Diagnostics;
using System.IO;
using System.IO.Compression;
using System.Security.Cryptography;
using System.Text.Json.Nodes;
using System.Text.RegularExpressions;
using System.Windows;
using System.Windows.Controls;

namespace SlySdk.Native;

public partial class MainWindow
{
    private async Task SmokeWorldMeshes(string output, string? runtimePath)
    {
        const int DoorOid = 137905;
        const string PartRoot = "Worlds/v_ext/World/070 v_door_apt/";
        const string Part = PartRoot + "Objects.bin";
        const string MovePart = "Worlds/v_ext/World/002 v_bouncer/Objects.bin";
        var pal = installedGames.Single(game => game.Region == "Europe");
        if (runtimePath is not null) pal = pal with { RuntimePath = Path.GetFullPath(runtimePath) };
        if (!File.Exists(pal.RuntimePath)) throw new InvalidOperationException("The static mesh smoke needs a native Sly 3 runtime.");
        var venice = pal.Worlds.Single(world => world.Code == "v_ext");
        var objects = Path.Combine(pal.DataDirectory, Part);
        var graphics = Path.Combine(pal.DataDirectory, PartRoot + "Graphics.bin");
        var objectBytes = File.ReadAllBytes(objects);
        var objectHash = SHA256.HashData(objectBytes);
        var graphicsHash = SHA256.HashData(File.ReadAllBytes(graphics));
        var fixture = Path.Combine(Assets, "Models", "wooden-crate.glb");
        var staticGlb = File.ReadAllBytes(fixture);
        var triangles = SafeHouseWorldMeshes.ValidateModel(staticGlb);
        var invalid = GltfMaterialEdit.ReadDocument(staticGlb, out var jsonLength);
        invalid["skins"] = new JsonArray(new JsonObject());
        var rejected = false;
        try { SafeHouseWorldMeshes.ValidateModel(GltfMaterialEdit.WriteDocument(staticGlb, jsonLength, invalid)); }
        catch (InvalidDataException) { rejected = true; }
        if (!rejected) throw new InvalidOperationException("The project accepted a skinned model for static replacement.");

        Width = 1280;
        Height = 720;
        UseInstallation(pal);
        StartProject("Venice static mesh", "SlyForge SDK", false);
        await SelectObject(DoorOid);
        if (!WorldMeshFields.IsVisible || !WorldMeshImport.IsEnabled)
            throw new InvalidOperationException("The native ALO has no model replacement controls.");
        ImportWorldMesh(fixture);
        if (worldEdits is not [{ Mesh: { Oid: DoorOid, Group: 70, TargetPart: Part } mesh }]
            || WorldMeshChoices.SelectedItem is not WorldMeshOption { Asset: "assets/models/wooden-crate.glb" })
            throw new InvalidOperationException("The SDK did not associate the GLB with the original door record.");

        WorldMeshRemove.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
        if (worldEdits.Count != 0 || !project!.Entries.ContainsKey(mesh.Asset))
            throw new InvalidOperationException("Removing a replacement should keep its editable project model.");
        WorldMeshQueue.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
        if (worldEdits is not [{ Mesh: { Oid: DoorOid } }]) throw new InvalidOperationException("The project model could not be reassigned.");
        await Capture(Path.Combine(output, "world-mesh-assignment.png"));
        await SelectObject(30844);
        WorldMoveX.Text = "125";
        QueueWorldMove();
        var projectPath = Path.Combine(output, "venice-static-mesh.slyn");
        WriteProject(projectPath, false);
        Open(projectPath);
        if (worldEdits is not [{ Mesh: { Oid: DoorOid, Group: 70, TargetPart: Part } reopened }, { Move: { Oid: 30844, X: 125 } }]
            || !project!.Entries[reopened.Asset].AsSpan().SequenceEqual(staticGlb))
            throw new InvalidOperationException("The mixed world draft did not survive the .slyn roundtrip.");

        var overlay = Path.Combine(output, "venice-static-mesh.sly3mod");
        using var deadline = new CancellationTokenSource(TimeSpan.FromMinutes(3));
        await SafeHouseWorldMods.Build(pal, worldEdits, project.Manifest, GetTextureReplacements(project), overlay,
            deadline.Token, assetEntries: project.Entries);
        using (var zip = ZipFile.OpenRead(overlay))
        {
            if (zip.GetEntry("files/" + Part) is not { Length: > 0 } content
                || zip.GetEntry("files/" + MovePart) is not { Length: > 0 }
                || zip.GetEntry("files/" + PartRoot + "Graphics.bin") is not null)
                throw new InvalidOperationException("The mixed package did not contain both object edits or overwrote the original graphics.");
            using var stream = content.Open();
            using var edited = new MemoryStream();
            await stream.CopyToAsync(edited, deadline.Token);
            if (edited.GetBuffer().AsSpan(0, (int)edited.Length).SequenceEqual(objectBytes))
                throw new InvalidOperationException("The door's native object part did not change.");
        }

        var session = Directory.CreateTempSubdirectory("sly-sdk-playtest-");
        try
        {
            var duplicate = Path.Combine(session.FullName, "reopen.sly3mod");
            File.Copy(overlay, duplicate);
            var start = SafeHousePlaytest.Prepare(pal, null, session, project.Manifest, new Dictionary<string, byte[]>(), duplicate);
            // The editor opens its project over the installed data. Use the extracted playtest package as that project.
            foreach (var argument in new[] { "--editor", "3", "--editor-hidden", "--editor-size", "800x600",
                "--editor-project", Path.Combine(session.FullName, "Package"), "--editor-do", $"select:{DoorOid};modelinfo;quit" })
                start.ArgumentList.Add(argument);
            using var process = Process.Start(start) ?? throw new InvalidOperationException("SafeHouse did not start.");
            var stdout = process.StandardOutput.ReadToEndAsync();
            var stderr = process.StandardError.ReadToEndAsync();
            try { await process.WaitForExitAsync(deadline.Token); }
            catch (OperationCanceledException)
            {
                if (!process.HasExited) process.Kill(entireProcessTree: true);
                throw;
            }
            var log = await stdout;
            var errors = await stderr;
            File.WriteAllText(Path.Combine(output, "world-mesh-reopen.log"), log + Environment.NewLine + errors);
            var marker = FormattableString.Invariant($"editor: model info oid={DoorOid} triangles={triangles} globs=");
            if (process.ExitCode != 0 || !Regex.IsMatch(log, "^" + Regex.Escape(marker) + @"[1-9]\d*\r?$", RegexOptions.Multiline))
                throw new InvalidOperationException("SafeHouse did not reopen the compiled static mesh from the package.");
        }
        finally { SafeHousePlaytest.RemoveSession(session); }

        if (!SHA256.HashData(File.ReadAllBytes(objects)).AsSpan().SequenceEqual(objectHash)
            || !SHA256.HashData(File.ReadAllBytes(graphics)).AsSpan().SequenceEqual(graphicsHash))
            throw new InvalidOperationException("The original extracted game files were modified.");
        File.WriteAllText(Path.Combine(output, "world-mesh-pass.txt"),
            $"PASS · native PAL v_ext OID {DoorOid} replaced by {triangles} authored triangles · .slyn roundtrip · same native package as Move · runtime re-open · source Objects and Graphics unchanged");

        async Task SelectObject(int oid)
        {
            if (current != "worlds")
            {
                Show("worlds");
                BrowserRows.SelectedItem = BrowserRows.Items.Cast<BrowserItem>().Single(item => item.Value == "3");
                CancelWorldRender();
                await worldIndexTask;
            }
            ShowWorldTab(map: false);
            WorldObjectQuery.Text = oid.ToString(System.Globalization.CultureInfo.InvariantCulture);
            ShowWorldObjects();
            WorldObjects.SelectedItem = WorldObjects.Items.Cast<WorldObjectRow>().Single(row => row.Object.Oid == oid);
        }
    }
}
