using System.IO;
using System.Text.Json;
using System.Windows;
using System.Windows.Controls;

namespace SlySdk.Native;

public partial class MainWindow
{
    private sealed record WorldMeshOption(string Asset, string Label);

    private WorldObjectRow? WorldMeshTarget()
    {
        if (WorldObjects.SelectedItem is not WorldObjectRow { Object: { Oid: > 0, ClassId: 0x2F } } row
            || string.IsNullOrEmpty(row.Group.ObjectsPart)
            || openWorld?.Groups.SelectMany(group => group.Objects).Count(item => item.Oid == row.Object.Oid) != 1)
            return null;
        return row;
    }

    private int WorldMeshDraftIndex(SafeHouseInstallations.Installation game, SafeHouseInstallations.World world, WorldObjectRow row) =>
        worldEdits.FindIndex(edit => edit.Region == game.Region && edit.Record == world.Record && edit.Mesh?.Oid == row.Object.Oid);

    private void UpdateWorldMeshControls(bool hasRuntime)
    {
        if (IsGuestProject || WorldMeshTarget() is not { } target || activeInstallation is not { } game || activeWorld is not { } world)
        {
            WorldMeshFields.Visibility = Visibility.Collapsed;
            return;
        }

        WorldMeshFields.Visibility = Visibility.Visible;
        var index = WorldMeshDraftIndex(game, world, target);
        var queued = index < 0 ? null : worldEdits[index].Mesh;
        var previous = (WorldMeshChoices.SelectedItem as WorldMeshOption)?.Asset;
        var assets = project?.Entries.Keys
            .Where(path => path.StartsWith("assets/models/", StringComparison.OrdinalIgnoreCase)
                && Path.GetExtension(path).Equals(".glb", StringComparison.OrdinalIgnoreCase))
            .Order(StringComparer.OrdinalIgnoreCase)
            .Select(path => new WorldMeshOption(path, Path.GetFileNameWithoutExtension(path))).ToArray() ?? [];
        WorldMeshChoices.ItemsSource = assets;
        WorldMeshChoices.Visibility = assets.Length > 0 ? Visibility.Visible : Visibility.Collapsed;
        WorldMeshChoices.SelectedItem = assets.FirstOrDefault(model => model.Asset == (queued?.Asset ?? previous))
            ?? assets.FirstOrDefault();
        WorldMeshLabel.Text = T("Statisch model vervangen", "Replace static model");
        WorldMeshImport.Content = T("Importeer GLB…", "Import GLB…");
        WorldMeshImport.ToolTip = T("Voeg een zelfstandige statische GLB toe aan het project en koppel die aan dit object.",
            "Add a self-contained static GLB to the project and assign it to this object.");
        WorldMeshQueue.Content = T("Koppel projectmodel", "Assign project model");
        WorldMeshQueue.ToolTip = T("Gebruik het gekozen projectmodel bij de volgende wereldexport of Playtest.",
            "Use the selected project model for the next world export or playtest.");
        WorldMeshRemove.Content = T("Wis modelwissel", "Remove replacement");
        WorldMeshRemove.IsEnabled = queued is not null && !buildingWorldMod;
        WorldMeshImport.IsEnabled = hasRuntime && !buildingWorldMod;
        var caption = queued is null ? T("Materiaal en botsing komen uit het originele object.",
            "The original object supplies the material and collision.")
            : T($"Gekoppeld · {Path.GetFileName(queued.Asset)}", $"Assigned · {Path.GetFileName(queued.Asset)}");
        if (!target.Group.Level)
            caption += "\n" + T("Gedeeld bronobject · geldt voor alle exemplaren in deze wereld.",
                "Shared source object · applies to every instance in this world.");
        WorldMeshStatus.Text = caption;
        var sourceLabel = T("Projectmodel voor vervanging", "Project model for replacement");
        System.Windows.Automation.AutomationProperties.SetName(WorldMeshChoices, sourceLabel);
        WorldMeshChoices.ToolTip = sourceLabel;
        UpdateWorldMeshSelection();
    }

    private void SelectWorldMeshAsset(object sender, SelectionChangedEventArgs e) => UpdateWorldMeshSelection();

    private void UpdateWorldMeshSelection()
    {
        if (!ready) return;
        var choice = WorldMeshChoices.SelectedItem as WorldMeshOption;
        WorldMeshQueue.Visibility = choice is not null ? Visibility.Visible : Visibility.Collapsed;
        WorldMeshQueue.IsEnabled = !buildingWorldMod && choice is not null && activeInstallation is { } game && File.Exists(game.RuntimePath);
    }

    private void ImportWorldMesh(object sender, RoutedEventArgs e) => Try(() =>
    {
        if (WorldMeshTarget() is null || activeInstallation is null || activeWorld is null) return;
        var path = OpenFile(T("Importeer een statisch vervangingsmodel", "Import a static replacement model"), "Binary glTF|*.glb");
        if (path is not null) ImportWorldMesh(path);
    });

    private void ImportWorldMesh(string path)
    {
        if (new FileInfo(path).Length > SafeHouseWorldMeshes.MaxGlbBytes)
            throw new InvalidDataException(T("Een statisch vervangingsmodel mag maximaal 32 MiB groot zijn.",
                "A static replacement model may be up to 32 MiB."));
        var data = File.ReadAllBytes(path);
        SafeHouseWorldMeshes.ValidateModel(data);
        EnsureAssetProject();
        var asset = NextModelAsset(Path.GetFileNameWithoutExtension(path));
        QueueWorldMesh(asset, data);
    }

    private void QueueSelectedWorldMesh(object sender, RoutedEventArgs e) => Try(() =>
    {
        if (WorldMeshChoices.SelectedItem is not WorldMeshOption model || project is not { } archive) return;
        SafeHouseWorldMeshes.ValidateModel(archive.Entries[model.Asset]);
        QueueWorldMesh(model.Asset);
    });

    private void QueueWorldMesh(string asset, byte[]? imported = null)
    {
        if (project is not { } archive || WorldMeshTarget() is not { } row || activeInstallation is not { } game
            || activeWorld is not { } world || buildingWorldMod) return;
        CheckWorldEditRegion(game);
        var mesh = new SafeHouseWorldMeshes.Draft(row.Object.Oid, row.Group.Index, row.Group.ObjectsPart, asset);
        var edit = new SafeHouseWorldMods.Draft(game.Region, world.Record, Mesh: mesh);
        var index = WorldMeshDraftIndex(game, world, row);
        if (index >= 0 && worldEdits[index] == edit) return;
        if (imported is not null) archive.Entries.Add(asset, imported);
        if (index < 0) worldEdits.Add(edit);
        else worldEdits[index] = edit;
        PersistWorldMeshEdits(archive);
        Log(T($"Modelwissel opgeslagen · {world.Code} · OID {mesh.Oid}",
            $"Model replacement queued · {world.Code} · OID {mesh.Oid}"));
    }

    private void RemoveWorldMesh(object sender, RoutedEventArgs e)
    {
        if (project is not { } archive || WorldMeshTarget() is not { } row || activeInstallation is not { } game
            || activeWorld is not { } world || buildingWorldMod) return;
        var index = WorldMeshDraftIndex(game, world, row);
        if (index < 0) return;
        worldEdits.RemoveAt(index);
        PersistWorldMeshEdits(archive);
    }

    private void PersistWorldMeshEdits(ProjectArchive archive)
    {
        archive.SetText(WorldEditsPath, JsonSerializer.Serialize(worldEdits));
        modified = true;
        UpdateWorldEditControls();
    }
}
