using System.IO;
using System.Windows;
using Game = SlySdk.Native.SafeHouseInstallations.Installation;

namespace SlySdk.Native;

public partial class MainWindow
{
    private static string GameModelCache => smokeVehicleCache ??
        (SafeHouseInstallations.PairedRoot is null
            ? Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData),"SlyForge","Cache")
            : Path.Combine(Local,"Cache"));

    private static async Task<(ModelBuilderDocument Original, ModelBuilderDocument Edited)> ResolveVehicleEdit(
        Game game, ProjectArchive archive)
    {
        if (!VehicleModelEdits.Linked(archive)) throw new InvalidDataException("This project has no local model.");
        return await ResolveVehicleEdit(game, archive.Entries[SafeHouseVehicleLibrary.ReferencePath],
            archive.Entries[VehicleModelEdits.PathInProject], ObjectSamples.Of(archive)?.Kind);
    }

    private static async Task<(ModelBuilderDocument Original, ModelBuilderDocument Edited)> ResolveVehicleEdit(
        Game game, byte[] reference, byte[] edits, string? kind, CancellationToken token = default)
    {
        var source = await Task.Run(() => SafeHouseVehicleLibrary.Resolve(reference, SafeHouseVehicleLibrary.Read(game, token)), token);
        if (!VehicleModelEdits.Supports(source) || kind != source!.Kind)
            throw new InvalidDataException("Select the game's matching edition on Start. The world or vehicle record has changed.");
        var local = await SafeHouseVehicleLibrary.ExtractModelAsync(game, source, GameModelCache, token);
        token.ThrowIfCancellationRequested();
        var original = SafeHouseVehicleLibrary.Builder(local, source.Group);
        var edited = VehicleModelEdits.Apply(original, edits);
        return (original, edited);
    }

    private bool editingLocalVehicle;
    private async void OpenLocalVehicleModel(BrowserItem? tile = null, int? surface = null)
    {
        if (editingLocalVehicle || project is not { } archive || !VehicleModelEdits.Linked(archive)) return;
        editingLocalVehicle = true;
        try
        {
            var game = activeInstallation ?? throw new InvalidOperationException(ChooseGameFilesTip);
            Log(T("Gekoppeld spelmodel laden…","Loading the linked game model…"));
            var reference = archive.Entries[SafeHouseVehicleLibrary.ReferencePath];
            var edits = archive.Entries[VehicleModelEdits.PathInProject];
            bool Current() => ReferenceEquals(project, archive) && activeInstallation == game && IsLoaded
                && archive.Entries.GetValueOrDefault(SafeHouseVehicleLibrary.ReferencePath) == reference
                && archive.Entries.GetValueOrDefault(VehicleModelEdits.PathInProject) == edits
                && (tile == null || current == "assets" && ReferenceEquals(tile, AssetTiles.SelectedItem));
            ModelBuilderDocument original, currentModel;
            try { (original, currentModel) = await ResolveVehicleEdit(game, archive); }
            catch (Exception) when (!Current()) { return; }
            if (!Current()) return;
            var window = CreateLocalVehicleWindow(currentModel, original);
            if (surface is int part) window.ShowSurface(part);
            if (window.ShowDialog() != true || window.SavedDocument is not { } edited)
            {
                if (Current()) Log(T("Model gesloten zonder wijzigingen.", "Model closed without changes."));
                return;
            }
            if (!Current())
                throw new InvalidOperationException("The selected game or project changed while editing.");
            var delta = VehicleModelEdits.Encode(original,edited);
            VehicleModelEdits.Apply(original,delta);
            archive.Entries[VehicleModelEdits.PathInProject] = delta;
            modified = true;
            RefreshLinkedVehicleAssets();
            if (current == "textures") RefreshBrowser();
            Save(false);
            if (!modified) Log(ShortcutTip("Modelwijzigingen bewaard. Test met F5.", "Model edits saved. Press F5 to test."));
        }
        catch (Exception ex)
        {
            LogBuild(ex.Message, OutputLevel.Error);
            MessageBox.Show(this, ex.Message, T("Gekoppeld model","Linked model"), MessageBoxButton.OK, MessageBoxImage.Warning);
        }
        finally { editingLocalVehicle = false; }
    }

    private ModelBuilderWindow CreateLocalVehicleWindow(ModelBuilderDocument model, ModelBuilderDocument original) =>
        new(model, settings.Language == "en", ReadEditPng, existing:true, linkedBase:original)
        {
            Owner = this, Icon = Icon, FontSize = FontSize, FontFamily = FontFamily, ReadLibrary = ReadModelBuilderLibrary,
            ReadSlyReference = LoadModelBuilderSlyReference, ReadModTextures = ModPngLibrary
        };

    private async Task RequireObjectRuntime(Game game, string mode, bool linked)
    {
        var error = T("Werk de runtime bij om dit model te testen.", "Update the runtime to test this model.");
        if (mode == "ground")
        {
            await SafeHousePlaytest.RequireCapability(game, "--guest-ground-preview-support",
                "slyforge-guest-ground-preview/1", error, CancellationToken.None);
            return;
        }
        await SafeHousePlaytest.RequireCapability(game, "--guest-object-support", "slyforge-guest-object/1",
            error, CancellationToken.None);
        if (linked) await SafeHousePlaytest.RequireCapability(game, "--guest-object-preview-support",
            "slyforge-guest-object-preview/1", error, CancellationToken.None);
    }

    // F5 and Mod Library both use the package copied into the approved test profile.
    private static async Task<string> StageLocalVehicle(Game game, GuestLibrary.Info info, string staging, DirectoryInfo session)
    {
        var link = await Task.Run(() => GuestLibrary.StagedVehicle(staging, info.Id, game.Region, info.Digest));
        if (info.ObjectMode != link.Mode || info.LocalVehicleWorld != link.World)
            throw new InvalidDataException("This model no longer matches the approved vehicle.");
        var (_, model) = await ResolveVehicleEdit(game, link.Reference, link.Edits, link.Kind);
        var bytes = model.BuildLocalPreview();
        var profile = Directory.CreateDirectory(Path.Combine(session.FullName, "Profile"));
        string path = Path.Combine(profile.FullName, "object-preview.glb");
        await using var target = new FileStream(path, FileMode.CreateNew, FileAccess.Write, FileShare.None);
        await target.WriteAsync(bytes);
        return path;
    }
}
