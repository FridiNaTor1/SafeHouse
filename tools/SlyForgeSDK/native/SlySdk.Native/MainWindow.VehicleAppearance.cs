using System.IO;
using System.Windows.Controls;

namespace SlySdk.Native;

public partial class MainWindow
{
    private bool HasVehicleAppearance => SafeHouseVehicleAppearance.HasBinding(project);
    private bool HasVehicleAddon => SafeHouseVehicleAppearance.HasAddon(project);

    private void AddVehicleAppearanceMenu(ContextMenu menu, BrowserItem model)
    {
        if (!model.FromProject || project is not { } archive
            || !model.Value.EndsWith(".glb", StringComparison.OrdinalIgnoreCase)) return;

        AddMenuAction(menu, T("Maak bestuurbaar voertuig", "Use as drivable vehicle"), () => LinkVehicle(addon: true));
        AddMenuAction(menu, T("Vervang origineel RC-model", "Replace stock RC model"), () => LinkVehicle(addon: false));

        if (SafeHouseVehicleAppearance.Read(archive)?.Asset != model.Value) return;
        AddMenuAction(menu, T("Voertuiginstellingen…", "Vehicle settings…"), OpenVehicleSettings);
        if (platformDeveloperMode)
            AddMenuAction(menu, T("Open voertuigcode (C++)…", "Open vehicle code (C++)…"), OpenVehicleEngine);
        AddMenuAction(menu, T("Ontkoppel voertuig", "Unlink vehicle"), () =>
        {
            if (!ReferenceEquals(project, archive) || !archive.Entries.Remove(SafeHouseVehicleAppearance.ProjectPath)) return;
            modified = true;
            UpdatePlaytestControls();
            Log(T("Voertuig ontkoppeld", "Vehicle unlinked"));
        });

        void LinkVehicle(bool addon)
        {
            if (!ReferenceEquals(project, archive)) return;
            SafeHouseVehicleAppearance.Save(archive, model.Value, addon);
            modified = true;
            UpdateTree();
            UpdatePlaytestControls();
            Log(addon ? T($"Bestuurbaar voertuig gekoppeld · {model.Label}", $"Drivable vehicle linked · {model.Label}")
                : T($"RC-model gekoppeld · {model.Label}", $"RC model linked · {model.Label}"));
        }
    }

    private void OpenVehicleSettings()
    {
        if (project is not { } archive) return;
        if (!archive.Entries.ContainsKey(SafeHouseVehicleAppearance.SettingsPath))
        {
            SafeHouseVehicleAppearance.SeedOptions(archive);
            modified = true;
            UpdateTree();
        }
        OpenModValueForm(SafeHouseVehicleAppearance.SettingsPath);
    }

    private void OpenVehicleModel()
    {
        if (SafeHouseVehicleAppearance.Read(project) is not { } binding) return;
        if (CanEditModelBuilderAsset(binding.Asset)) EditModelBuilderAsset(binding.Asset);
        else
        {
            Show("assets");
            AssetSource.SelectedIndex = 0;
            BrowserQuery.Text = Path.GetFileNameWithoutExtension(binding.Asset);
            RefreshBrowser();
            AssetTiles.SelectedItem = AssetTiles.Items.OfType<BrowserItem>().FirstOrDefault(item => item.Value == binding.Asset);
        }
    }

    private void OpenVehicleStarter()
    {
        using var sample = typeof(MainWindow).Assembly.GetManifestResourceStream("SlySdk.VehicleSample.CanalCoupe.json")
            ?? throw new InvalidDataException("The Canal Coupe starter model is missing from this build.");
        using var source = new MemoryStream();
        sample.CopyTo(source);
        var model = ModelBuilderDocument.Read(source.ToArray());
        var asset = CommitBuilderModel(model, model.BuildGlb());
        SafeHouseVehicleAppearance.Save(project!, asset, addon: true);
        UpdateTree();
        Show("scene");
        PlaceModel(asset, model.Name);
        UpdatePlaytestControls();
        Log(T("Selecteer de Canal Coupe en klik op Model bewerken. Kies Testwereld om de auto te plaatsen en te rijden.",
            "Select the Canal Coupe and choose Edit model. Use Test World to place and drive the car."));
    }

    private void OpenVehicleEngine()
    {
        if (!platformDeveloperMode) return;
        if (HasVehicleAddon) OpenText(RuntimeSourceKey(VehicleRuntimeSources[0]));
        else
        {
            if (settings.NativeSourceDirectory is null && !ChooseNativeSourceDirectory()) return;
            OpenText(NativeCheckoutPrefix + "Sly3-Release/game/rccar3.cpp");
        }
        CodeEditor.Focus();
    }
}
