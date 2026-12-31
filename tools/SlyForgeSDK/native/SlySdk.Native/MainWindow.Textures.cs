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
    private sealed record MaterialRevision(int Index, string Model, string? Builder);
    private sealed record TextureEdit(ProjectArchive Project, BrowserItem Source, int? Material, string Path, byte[] Hash,
        MaterialRevision? Revision = null);

    // A material index has meaning only within one version of a model. Include the
    // editable source as well, since StoreModelEdit can update both project entries.
    private MaterialRevision? CaptureMaterialRevision(BrowserItem item, int? material, out byte[]? model)
    {
        model = null;
        if (material is not int index) return null;
        model = ReadPortableModel(item);
        var draft = item.FromProject ? project!.Entries.GetValueOrDefault(ModelBuilderSourcePath(item.Value)) : null;
        return new(index, ArtifactHash(model), draft == null ? null : ArtifactHash(draft));
    }

    private bool TextureTargetUnchanged(TextureEdit edit, out byte[]? verifiedModel)
    {
        verifiedModel = null;
        if (!ReferenceEquals(edit.Project, project)) return false;
        var item = edit.Source;
        if (item.FromProject && !edit.Project.Entries.ContainsKey(item.Value)) return false;
        try
        {
            if (edit.Material != null)
                return edit.Revision != null && edit.Revision == CaptureMaterialRevision(item, edit.Material, out verifiedModel);
            if (IsGameTexture(item))
            {
                var name = Path.GetFileName(item.Value);
                if (textureMappings.ContainsKey(name) || edit.Project.Entries.ContainsKey("assets/textures/" + name.ToLowerInvariant()))
                    return false;
            }
            using var png = OpenTexture(item);
            return png.Length <= 32 * 1024 * 1024 && SHA256.HashData(png).AsSpan().SequenceEqual(edit.Hash);
        }
        catch (Exception issue) when (issue is IOException or UnauthorizedAccessException or InvalidDataException
            or InvalidOperationException or ArgumentException or System.Text.Json.JsonException or KeyNotFoundException)
        {
            // A missing model, unreadable sidecar or broken file is not a safe target.
            return false;
        }
    }

    private bool SameTextureTarget(TextureEdit edit, BrowserItem item, int? index) =>
        ReferenceEquals(edit.Project, project) && edit.Material == index &&
        edit.Source.FromProject == item.FromProject && edit.Source.Value == item.Value;

    private bool CanReopenTextureEdit(TextureEdit edit, BrowserItem item, int? index) =>
        SameTextureTarget(edit, item, index) && File.Exists(edit.Path) && TextureTargetUnchanged(edit, out _);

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
        if (textureEdit is { } previous && CanReopenTextureEdit(previous, item, material?.Index))
        {
            LaunchImageEditor(previous.Path);
            return;
        }
        if (textureEdit is { } pending && ReferenceEquals(pending.Project, project))
        {
            var prompt = SameTextureTarget(pending, item, material?.Index)
                ? T("De bron is gewijzigd of de werkkopie ontbreekt. Een nieuwe PNG maken van de huidige selectie?",
                    "The source changed or the working copy is missing. Create a new PNG from the current selection?")
                : T("Er staat al een werkkopie open. Een nieuwe kopie starten?",
                    "A working copy is already open. Start a new copy?");
            if (File.Exists(pending.Path))
                prompt += "\n\n" + T("Je vorige PNG blijft bewaard.", "Your previous PNG will be kept.") + "\n" + pending.Path;
            if (MessageBox.Show(this, prompt, "SlyForge Studio", MessageBoxButton.YesNo, MessageBoxImage.Question,
                MessageBoxResult.No) != MessageBoxResult.Yes) return;
        }

        TextureEdit edit;
        if (material != null) edit = CreateMaterialEdit(item, material);
        else
        {
            using var png = OpenTexture(item);
            if (png.Length > 32 * 1024 * 1024) throw new InvalidDataException(T("De PNG is groter dan 32 MB.", "The PNG exceeds 32 MB."));
            var source = new byte[checked((int)png.Length)];
            png.ReadExactly(source);
            EnsureAssetProject();
            edit = CreateTextureEdit(item, null, source);
        }
        LaunchImageEditor(edit.Path);
        textureEdit = edit;
        UpdateTextureEditControls();
        if (current == "assets") DisplayMaterial();
        Log(T($"Sla de PNG op in je foto-editor en klik op ‘Neem bewerking over’ · {edit.Path}",
            $"Save the PNG in your image editor, then click ‘Apply saved edit’ · {edit.Path}"));
    }

    private TextureEdit CreateMaterialEdit(BrowserItem item, MaterialSwatch swatch, string? workingRoot = null)
    {
        // A swatch cached before a file change can still be on screen. Obtain
        // pixels and version from the same model, including its glTF sidecars.
        var revision = CaptureMaterialRevision(item, swatch.Index, out var model);
        var current = model == null ? null : GltfModels.Read(model)
            .FirstOrDefault(part => part.MaterialIndex == swatch.Index && part.BaseColor != null);
        if (current?.BaseColor is not { } albedo || current.MaterialName != swatch.Parts[0].MaterialName)
            throw new InvalidOperationException(T("Dit materiaal is gewijzigd. Selecteer het model en het materiaal opnieuw.",
                "This material changed. Select the model and material again."));
        using var png = new MemoryStream();
        var encoder = new PngBitmapEncoder();
        encoder.Frames.Add(BitmapFrame.Create(albedo.SourcePixels));
        encoder.Save(png);
        EnsureAssetProject();
        return CreateTextureEdit(item, revision, png.ToArray(), workingRoot);
    }

    private TextureEdit CreateTextureEdit(BrowserItem item, MaterialRevision? revision, byte[] source, string? workingRoot = null)
    {
        var folder = Path.Combine(workingRoot ?? Local, "Texture edits", Guid.NewGuid().ToString("N"));
        Directory.CreateDirectory(folder);
        var file = Path.Combine(folder, SafeName(item.Label) + ".png");
        File.WriteAllBytes(file, source);
        return new TextureEdit(project!, item, revision?.Index, file, SHA256.HashData(source), revision);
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
        && AssetTiles.SelectedItem is BrowserItem model && SameTextureTarget(edit, model, index)
        && MaterialSwatches.SelectedItem is MaterialSwatch material && material.Index == index ? edit : null;

    private TextureEdit? GetTextureEdit() => textureEdit is { Material: null } edit
        && textureAsset is { } item && SameTextureTarget(edit, item, null) ? edit : null;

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
        if (!TextureTargetUnchanged(edit, out var verifiedModel))
        {
            var warning = T("Bron gewijzigd. Niets toegepast. Open de huidige selectie opnieuw in de foto-editor.",
                "Source changed. Nothing applied. Reopen the current selection in the image editor.");
            Log(warning + "\n" + edit.Path, true);
            Status.ToolTip = warning + "\n" + edit.Path;
            return;
        }
        var item = edit.Source;
        string destination;
        if (edit.Material is int material) destination = ApplyMaterial(item, material, null, replacement, verifiedModel);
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

        var updated = item with { Value = destination, FromProject = true, Gallery = null };
        textureEdit = edit with { Hash = hash, Source = updated, Revision = CaptureMaterialRevision(updated, edit.Material, out _) };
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
        var characterCount = GameMeshCatalog(game).Count;
        var meshCount = game.Region == "Europe" ? LinkedPalObjects(PalWorldCodes(game)).Count() : 0;
        if (characterCount + meshCount > 0)
            modelText = T($"{meshCount:N0} OBJ · {characterCount:N0} personagemodellen", $"{meshCount:N0} OBJ · {characterCount:N0} character models");

        GameAssetStatus.Text = $"{gameText} · {modelText}";
    }

    private BrowserItem[] FilterAssetRows(string query, out int total)
    {
        StopGameBrowser();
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
            return StartGamePage(files.Skip(start).Take(GameTexturePageSize)
                .Select(path => new BrowserItem(Path.GetFileNameWithoutExtension(path), path, Source: "SafeHouse")));
        }

        var filtered = (BrowsingPalMeshes ? browser.Concat(linkedPalMeshes) : browser).Where(Matches).ToArray();
        total = filtered.Length;
        var first = SetGameAssetPage(total);
        if (BrowsingOriginalCharacters) return filtered.Skip(first).Take(GameTexturePageSize).ToArray();
        return StartGamePage(filtered.Skip(first).Take(GameTexturePageSize));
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
