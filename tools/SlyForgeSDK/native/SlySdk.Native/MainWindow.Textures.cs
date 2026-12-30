using System.Diagnostics;
using System.IO;
using System.Security.Cryptography;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Media.Imaging;

namespace SlySdk.Native;

public partial class MainWindow
{
    private const int GameTexturePageSize = 48;
    private string? indexedTextureDirectory;
    private DateTime indexedTextureStamp;
    private string[] gameTextureFiles = [];
    private int gameTexturePage;
    private TextureEdit? textureEdit;
    private sealed record TextureEdit(ProjectArchive Project, BrowserItem Source, int? Material, string Path, byte[] Hash);

    private void EnsureAssetProject()
    {
        if (project is null) StartProject(T("Nieuw modproject", "New mod project"), Environment.UserName, false, includeSourceExamples: false);
    }

    private void ChooseImageEditor()
    {
        if (OpenFile(T("Kies het programma voor PNG-bewerking", "Choose your PNG editor"), T("Programma|*.exe", "Application|*.exe"))
            is not string executable) return;
        settings.ImageEditor = executable;
        WriteSettings();
        Log(T($"Foto-editor · {Path.GetFileName(executable)}", $"Image editor · {Path.GetFileName(executable)}"));
    }

    private void BeginTextureEdit(BrowserItem item, MaterialSwatch? material = null)
    {
        if (item.Usage != null) throw new InvalidOperationException(LinkedModelHint);
        RequirePortableAsset(item);
        if (material is null && IsGameTexture(item) && textureMappings.TryGetValue(Path.GetFileName(item.Value), out var mapped)
            && project?.Entries.ContainsKey(mapped) == true)
            item = ShowMappedTexture(mapped);

        if (!File.Exists(settings.ImageEditor)) ChooseImageEditor();
        if (!File.Exists(settings.ImageEditor)) return;
        if (textureEdit is { } previous && ReferenceEquals(previous.Project, project) && previous.Source.Value == item.Value
            && previous.Material == material?.Index && File.Exists(previous.Path))
        {
            LaunchImageEditor(previous.Path);
            return;
        }
        if (textureEdit is { } pending && ReferenceEquals(pending.Project, project)
            && MessageBox.Show(this, T(
                "Er staat al een werkkopie open. Een nieuwe kopie starten? Je vorige PNG blijft in de werkmap staan.",
                "A working copy is already open. Start a new copy? The previous PNG stays in the working folder."),
                "Sly SDK", MessageBoxButton.YesNo, MessageBoxImage.Question) != MessageBoxResult.Yes) return;

        byte[] source;
        if (material?.Albedo is { } albedo)
        {
            using var png = new MemoryStream();
            var encoder = new PngBitmapEncoder();
            encoder.Frames.Add(BitmapFrame.Create(albedo.SourcePixels));
            encoder.Save(png);
            source = png.ToArray();
        }
        else
        {
            using var png = OpenTexture(item);
            if (png.Length > 32 * 1024 * 1024) throw new InvalidDataException(T("De PNG is groter dan 32 MB.", "The PNG exceeds 32 MB."));
            source = new byte[checked((int)png.Length)];
            png.ReadExactly(source);
        }
        EnsureAssetProject();
        var edit = CreateTextureEdit(item, material?.Index, source);
        LaunchImageEditor(edit.Path);
        textureEdit = edit;
        UpdateTextureEditControls();
        if (current == "assets") DisplayMaterial();
        Log(T($"Sla de PNG op in je foto-editor en klik op ‘Neem bewerking over’ · {edit.Path}",
            $"Save the PNG in your image editor, then click ‘Apply saved edit’ · {edit.Path}"));
    }

    private TextureEdit CreateTextureEdit(BrowserItem item, int? material, byte[] source)
    {
        var folder = Path.Combine(Local, "Texture edits", Guid.NewGuid().ToString("N"));
        Directory.CreateDirectory(folder);
        var file = Path.Combine(folder, SafeName(item.Label) + ".png");
        File.WriteAllBytes(file, source);
        return new TextureEdit(project!, item, material, file, SHA256.HashData(source));
    }

    private void LaunchImageEditor(string path)
    {
        var info = new ProcessStartInfo(settings.ImageEditor!) { UseShellExecute = false };
        info.ArgumentList.Add(path);
        using var process = Process.Start(info);
    }

    private static byte[] ReadEditPng(string file)
    {
        using var input = File.OpenRead(file);
        if (input.Length > 32 * 1024 * 1024) throw new InvalidDataException("A replacement PNG can be at most 32 MB.");
        var data = new byte[checked((int)input.Length)];
        input.ReadExactly(data);
        using var copy = new MemoryStream(data, writable: false);
        var decoder = BitmapDecoder.Create(copy, BitmapCreateOptions.PreservePixelFormat, BitmapCacheOption.None);
        if (decoder is not PngBitmapDecoder || (long)decoder.Frames[0].PixelWidth * decoder.Frames[0].PixelHeight > 16_777_216)
            throw new InvalidDataException("Use a PNG with at most 16 megapixels.");
        return data;
    }

    private TextureEdit? GetMaterialEdit() => textureEdit is { Material: int index } edit
        && ReferenceEquals(edit.Project, project)
        && AssetTiles.SelectedItem is BrowserItem model && model.Value == edit.Source.Value
        && MaterialSwatches.SelectedItem is MaterialSwatch material && material.Index == index ? edit : null;

    private TextureEdit? GetTextureEdit() => textureEdit is { Material: null } edit
        && ReferenceEquals(edit.Project, project) && textureAsset?.Value == edit.Source.Value ? edit : null;

    private void UpdateTextureEditControls()
    {
        TextureAdjustButton.Content = AdjustTextureLabel;
        TextureAdjustButton.Visibility = AdjustmentSource(textureAsset) == null ? Visibility.Collapsed : Visibility.Visible;
        TextureAdjustButton.ToolTip = T("Pas de kleurkanalen en dekking aan en bewaar een nieuwe PNG in Mod.",
            "Adjust color channels and opacity and save a new PNG in Mod.");
        AssignModLabel.Text = T("Gebruik op model…", "Use on model…");
        AssignModButton.ToolTip = T("Kies een onderdeel en klik in Materiaal op Gebruik op onderdeel.",
            "Choose a part and click Assign to part in Material.");
        AssignModButton.Visibility = (textureAsset is { FromProject:true, Usage:null } or { Usage.OwnedPng:not null }) && EditableTextureModels().Any()
            ? Visibility.Visible : Visibility.Collapsed;
        var virtualImage = textureAsset?.Usage != null;
        TexturePartButton.Visibility = TextureUsers.Visibility = virtualImage ? Visibility.Visible : Visibility.Collapsed;
        TextureMapButton.Visibility = TextureEditButton.Visibility = TextureApplyButton.Visibility =
            virtualImage ? Visibility.Collapsed : Visibility.Visible;
        if (!virtualImage) TextureUsers.ItemsSource = null;
        TextureEditButton.IsEnabled = textureAsset is not null && !virtualImage;
        TextureApplyButton.IsEnabled = GetTextureEdit() is not null;
        TextureMapButton.IsEnabled = textureAsset is not null && !virtualImage;
        TextureMapButton.Content = IsGameTexture(textureAsset)
            ? T("Kies een vervangende PNG…", "Choose replacement PNG…")
            : T("Koppel als vervanging…", "Map as replacement…");
    }

    private void ApplySavedTexture(TextureEdit? edit)
    {
        if (edit is null || !ReferenceEquals(edit.Project, project)) return;
        var replacement = ReadEditPng(edit.Path);
        var hash = SHA256.HashData(replacement);
        if (hash.AsSpan().SequenceEqual(edit.Hash))
        {
            Log(T("Sla eerst je wijzigingen op in dezelfde PNG.", "Save your changes to the same PNG first."));
            return;
        }
        var item = edit.Source;
        string destination;
        if (edit.Material is int material) destination = ApplyMaterial(item, material, null, replacement);
        else if (IsGameTexture(item))
        {
            var target = Path.GetFileName(item.Value);
            RegisterTextureMapping(target, new BrowserItem(item.Label, edit.Path));
            destination = textureMappings[target];
        }
        else
        {
            destination = item.FromProject ? item.Value : $"assets/textures/{SafeName(item.Label)}-edit-{Guid.NewGuid():N}.png";
            ValidatePrivateAssetEdit(destination, replacement);
            project!.Entries[destination] = replacement;
            thumbnails.Remove(destination);
            modified = true;
        }

        textureEdit = edit with { Hash = hash, Source = item with { Value = destination, FromProject = true } };
        if (current == "textures")
        {
            if (AssetSource.SelectedIndex != 0) AssetSource.SelectedIndex = 0;
            BrowserQuery.Clear();
            RefreshBrowser();
            AssetTiles.SelectedItem = AssetTiles.Items.Cast<BrowserItem>().Single(asset => asset.Value == destination);
            UpdateTextureEditControls();
        }
        else if (current == "assets") DisplayMaterial();
        if (current == "textures") RefreshTexturePackRows();
        Log(T("Bewerkte PNG opgenomen in je modproject.", "Edited PNG added to your mod project."));
    }

    private void ImportTexture()
    {
        if (OpenFile(T("Importeer PNG in je modproject", "Import PNG into your mod project"), "PNG|*.png") is not string file) return;
        AddModTexture(file);
    }

    private void AddModTexture(string file)
    {
        var pixels = ReadEditPng(file);
        EnsureAssetProject();
        var asset = $"assets/textures/{SafeName(Path.GetFileNameWithoutExtension(file))}-{Guid.NewGuid():N}.png";
        project!.Entries[asset] = pixels;
        modified = true;
        if (AssetSource.SelectedIndex != 0) AssetSource.SelectedIndex = 0;
        BrowserQuery.Clear();
        RefreshBrowser();
        AssetTiles.SelectedItem = AssetTiles.Items.Cast<BrowserItem>().Single(item => item.Value == asset);
    }

    private bool BrowsingGameTextures => current == "textures" && AssetSource.SelectedIndex == 1;
    private static bool IsGameTexture(BrowserItem? item) => item is { FromProject: false, Source: "SafeHouse" };

    private void ChangeAssetSource(object sender, SelectionChangedEventArgs e)
    {
        if (!ready || selecting || !InAssetLibrary) return;
        gameTexturePage = 0;
        selecting = true;
        BrowserQuery.Clear();
        selecting = false;
        UpdateLibraryLabels();
        RefreshBrowser();
        SelectWorkspaceInTree(current);
    }

    private void PageGameTextures(int change)
    {
        gameTexturePage = Math.Max(0, gameTexturePage + change);
        FilterRows();
    }

    private void IndexGameTextures()
    {
        string? directory = activeInstallation is { } game ? Path.Combine(game.DataDirectory, "Textures") : null;
        try
        {
            bool exists = directory is not null && Directory.Exists(directory);
            var stamp = exists ? Directory.GetLastWriteTimeUtc(directory!) : DateTime.MinValue;
            if (indexedTextureDirectory == directory && stamp == indexedTextureStamp) return;
            gameTextureFiles = exists
                ? Directory.EnumerateFiles(directory!, "*.png").Where(path => SafeHouseTexturePack.IsTextureName(Path.GetFileName(path)))
                    .Order(StringComparer.OrdinalIgnoreCase).ToArray() : [];
            indexedTextureDirectory = directory;
            indexedTextureStamp = stamp;
        }
        catch (Exception issue) when (issue is IOException or UnauthorizedAccessException)
        {
            gameTextureFiles = [];
            indexedTextureDirectory = null;
            Log(issue.Message, true);
        }
    }

    private void UpdateAssetStatus()
    {
        AssetStatus.Visibility = project is not null ? Visibility.Visible : Visibility.Collapsed;
        if (project is { } archive)
        {
            var assets = archive.Entries.Keys.Where(path => path.StartsWith("assets/", StringComparison.OrdinalIgnoreCase));
            var meshes = assets.Count(path => path.EndsWith(".glb", StringComparison.OrdinalIgnoreCase));
            var textures = assets.Count(path => path.EndsWith(".png", StringComparison.OrdinalIgnoreCase));
            AssetStatus.Text = T($"Project · {meshes} modellen · {textures} texturen", $"Project · {meshes} models · {textures} textures");
        }
        IndexGameTextures();
        if (activeInstallation is not { } game)
        {
            GameAssetStatus.Text = "";
            return;
        }

        var gameText = T($"{gameTextureFiles.Length:N0} speltexturen", $"{gameTextureFiles.Length:N0} game textures");
        var modelText = T("Geen lokale modelexports", "No local model exports");
        if (game.Region == "Europe")
        {
            var worlds = PalWorldCodes(game);
            var characterCount = ReadPalModelCatalog(worlds).Count;
            var meshCount = LinkedPalObjects(worlds).Count();
            if (characterCount + meshCount > 0)
                modelText = T($"{meshCount:N0} OBJ · {characterCount:N0} personages", $"{meshCount:N0} OBJ · {characterCount:N0} characters");
        }

        GameAssetStatus.Text = $"{gameText} · {modelText}";
    }

    private BrowserItem[] FilterAssetRows(string query, out int total)
    {
        bool Matches(BrowserItem item) => item.Label.Contains(query, StringComparison.OrdinalIgnoreCase)
            || item.Source.Contains(query, StringComparison.OrdinalIgnoreCase)
            || Path.GetFileName(item.Value).Contains(query, StringComparison.OrdinalIgnoreCase)
            || (item.Usage != null && item.Description.Contains(query, StringComparison.OrdinalIgnoreCase))
            || (item.Actor is { } actor && actor.Group.Contains(query, StringComparison.OrdinalIgnoreCase));

        if (!PagedAssetSource)
        {
            GameTexturePages.Visibility = Visibility.Collapsed;
            total = browser.Count;
            return browser.Where(Matches).ToArray();
        }

        if (BrowsingGameTextures)
        {
            var files = query.Length == 0 ? gameTextureFiles : gameTextureFiles
                .Where(path => Path.GetFileName(path).Contains(query, StringComparison.OrdinalIgnoreCase)).ToArray();
            total = files.Length;
            var start = SetGameAssetPage(total);
            return files.Skip(start).Take(GameTexturePageSize).Select(path =>
            {
                var item = new BrowserItem(Path.GetFileNameWithoutExtension(path), path, Source: "SafeHouse");
                return item with { Thumbnail = AssetThumbnail(item) };
            }).ToArray();
        }

        var filtered = (BrowsingPalMeshes ? browser.Concat(linkedPalMeshes) : browser).Where(Matches).ToArray();
        total = filtered.Length;
        var first = SetGameAssetPage(total);
        if (BrowsingOriginalCharacters) return filtered.Skip(first).Take(GameTexturePageSize).ToArray();
        return filtered.Skip(first).Take(GameTexturePageSize)
            .Select(item => IsPalObj(item) || item.Actor is not null ? item : item with { Thumbnail = AssetThumbnail(item) }).ToArray();
    }

    private int SetGameAssetPage(int total)
    {
        gameTexturePage = Math.Min(gameTexturePage, Math.Max(0, total - 1) / GameTexturePageSize);
        GameTexturePages.Visibility = total > GameTexturePageSize ? Visibility.Visible : Visibility.Collapsed;
        GameTexturePrevious.IsEnabled = gameTexturePage > 0;
        GameTextureNext.IsEnabled = (gameTexturePage + 1) * GameTexturePageSize < total;
        return gameTexturePage * GameTexturePageSize;
    }

    private void SetTextureFileMenu(object sender, ContextMenuEventArgs e)
    {
        if (sender is not ListBoxItem { DataContext: BrowserItem item } row) return;
        if (current != "textures") { e.Handled = true; return; }
        var menu = new ContextMenu();
        if (AdjustmentSource(item) != null)
            AddMenuAction(menu, AdjustTextureLabel, () => AdjustTexture(item));
        if (item.Usage != null)
        {
            row.IsSelected = true;
            AddMenuAction(menu, TexturePartButton.Content.ToString()!, () => GoToTexturePart(this, new RoutedEventArgs()));
            row.ContextMenu = menu;
            return;
        }
        AddMenuAction(menu, T("Bewerk in foto-editor…", "Edit in image editor…"), () => BeginTextureEdit(item));
        AddMenuAction(menu, T("Neem bewerking over", "Apply saved edit"), () => ApplySavedTexture(GetTextureEdit()),
            textureEdit is { Material: null } edit && ReferenceEquals(project, edit.Project) && edit.Source.Value == item.Value);
        AddMenuAction(menu, IsGameTexture(item) ? T("Kies een vervangende PNG…", "Choose replacement PNG…")
            : T("Koppel aan een game-texture…", "Map to a game texture…"), () => ChooseTextureTarget(item));
        AddMenuAction(menu, T("Foto-editor kiezen…", "Choose image editor…"), ChooseImageEditor);
        row.ContextMenu = menu;
        row.IsSelected = true;
    }
}
