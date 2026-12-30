using System.Windows;

namespace SlySdk.Native;

public partial class MainWindow
{
    private int assetMatchTotal;

    private void UpdateAssetSourceLabels()
    {
        var edition = activeInstallation is { } game ? $" · {GameLabel(game)}" : "";
        AssetLibraryChoice.Content = T("Projectbestanden", "Project assets");
        GameAssetChoice.Content = (current == "textures" ? T("Speltexturen", "Game textures") : T("Spelmeshes", "Game meshes")) + edition;
        CharacterAssetChoice.Content = T("Spelpersonages", "Game characters") + edition;
        System.Windows.Automation.AutomationProperties.SetName(AssetSource, T("Assetbron", "Asset source"));
        AssetSource.ToolTip = T("Kies originele spelbestanden of assets die je aan je project hebt toegevoegd.",
            "Choose original game files or assets you added to your project.");
        PalMeshSourcePicker.Visibility = BrowsingPalMeshes && activeInstallation is { Region: "Europe" }
            ? Visibility.Visible : Visibility.Collapsed;
        PalMeshSourcePicker.ToolTip = T("Kies een map met lokale PAL-OBJ-exports per wereld.",
            "Choose a folder of local PAL OBJ exports arranged by world.");
    }

    private void UpdateAssetSummary(int matchCount)
    {
        bool single = assetMatchTotal == 1;
        var kind = BrowsingOriginalCharacters ? (single ? T("personage", "character") : T("personages", "characters"))
            : current == "textures" ? (single ? T("textuur", "texture") : T("texturen", "textures"))
            : single ? "model" : T("modellen", "models");
        var start = gameTexturePage * GameTexturePageSize;
        var count = matchCount == assetMatchTotal ? $"{matchCount:N0}"
            : PagedAssetSource ? $"{start + 1:N0}–{start + matchCount:N0} / {assetMatchTotal:N0}"
            : $"{matchCount:N0} / {assetMatchTotal:N0}";
        AssetCount.Text = $"{count} {kind}";
        if (BrowsingOriginalCharacters && BrowserQuery.Text.Length == 0 && !characterIndexPending)
            AssetCount.Text += T($" · {characterPreviewCount:N0} previews", $" · {characterPreviewCount:N0} previews");
        AssetEmpty.Visibility = matchCount == 0 ? Visibility.Visible : Visibility.Collapsed;
        AssetEmpty.Text = matchCount == 0 ? AssetEmptyMessage() : "";
    }

    private string AssetEmptyMessage()
    {
        if (!PagedAssetSource && !string.IsNullOrWhiteSpace(BrowserQuery.Text) && browser.Count > 0)
            return T("Geen resultaten. Wis de zoekterm om alle projectbestanden te tonen.",
                "No matches. Clear the search to see all project files.");
        if (current == "textures" && !BrowsingGameTextures) return TextureEmptyText();
        if (!PagedAssetSource && IsGuestProject)
            return ShortcutTip("Open de modelbouwer via Ctrl+K om een GLB te maken.",
                "Open Model Builder with Ctrl+K to create a GLB.");
        if (!PagedAssetSource)
            return ShortcutTip("Maak een model of importeer een GLB via Ctrl+K.",
                "Create a model or import a GLB via Ctrl+K.");
        if (activeInstallation is not { } game)
            return T("Koppel een spelinstallatie op het startscherm om originele assets te bekijken.",
                "Connect a game installation on the welcome screen to view original assets.");
        if (BrowsingGameTextures && gameTextureFiles.Length == 0)
            return T($"Geen PNG-exports voor {GameLabel(game)}. Exporteer de speltexturen in SafeHouse en open deze bron opnieuw.",
                $"No PNG exports for {GameLabel(game)}. Export the game textures in SafeHouse and reopen this source.");
        if (BrowsingPalMeshes && game.Region != "Europe")
            return T($"Geen lokale modelexports voor {GameLabel(game)} gevonden.",
                $"No local model exports found for {GameLabel(game)}.");
        if (BrowsingPalMeshes && browser.Count + linkedPalMeshes.Length == 0)
            return T("Geen lokale PAL-modelexports gevonden. Kies met ‘…’ een map met PAL-OBJ-exports per wereld.",
                "No local PAL model exports found. Use ‘…’ to choose a folder of PAL OBJ exports arranged by world.");
        if (BrowsingOriginalCharacters && characterIndexPending)
            return T("Spelpersonages laden…", "Loading game characters…");
        if (BrowsingOriginalCharacters && browser.Count == 0)
            return T("Geen personages gevonden in de wereldindexen van deze installatie.",
                "No characters found in the world indices for this installation.");
        return T("Geen resultaten voor deze zoekopdracht.", "No results match this search.");
    }
}
