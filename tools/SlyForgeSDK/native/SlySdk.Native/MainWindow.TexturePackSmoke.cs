using System.IO;
using System.IO.Compression;
using System.Security.Cryptography;
using System.Windows;

namespace SlySdk.Native;

public partial class MainWindow
{
    private async Task SmokeTexturePack(string output)
    {
        const string known = "128x128_000daebd420aebeb.png";
        Width = 1280;
        Height = 720;
        var wood = Path.Combine(Assets, "Textures", "dark-wood-albedo.png");
        var brick = Path.Combine(Assets, "Textures", "stone-brick-albedo.png");
        var fabric = Path.Combine(Assets, "Textures", "purple-fabric-albedo.png");
        var results = new List<string>();
        foreach (var region in new[] { "Europe", "USA" })
        {
            Run(region == "Europe" ? "language-nl" : "language-en");
            var game = installedGames.Single(item => item.Region == region);
            UseInstallation(game);
            var directory = Path.Combine(game.DataDirectory, "Textures");
            var original = Path.Combine(directory, known);
            var other = Directory.EnumerateFiles(directory, "128x128_*.png")
                .First(path => !path.Equals(original, StringComparison.OrdinalIgnoreCase) && SafeHouseTexturePack.IsTextureName(Path.GetFileName(path)));
            var second = Path.GetFileName(other);
            var originalHash = HashSource(original);
            var otherHash = HashSource(other);
            StartProject("Texture pack verification", "SlyForge", demo: false);
            Show("textures");
            if (TexturePackExportButton.IsEnabled || TexturePackRows.IsVisible)
                throw new InvalidOperationException("The empty pack allows export or displays an empty list.");
            RegisterTextureMapping(known, new BrowserItem("Wood", wood));
            RegisterTextureMapping(second, new BrowserItem("Brick", brick));
            TexturePackRows.SelectedItem = TexturePackRows.Items.Cast<TexturePackRow>().Single(row => row.Target == known);
            if (TexturePackRows.Items.Count != 2 || !TexturePackExportButton.IsEnabled || !TexturePackOriginalButton.IsEnabled
                || !TexturePackEditButton.IsEnabled || !TexturePackRemoveButton.IsEnabled)
                throw new InvalidOperationException("The mapped textures or their expected actions are missing.");
            if ((string)TexturePackOriginalButton.Content != (region == "Europe" ? "Origineel" : "Original"))
                throw new InvalidOperationException("Texture pack actions did not localize.");
            OpenOriginalTexturePackRow(this, new RoutedEventArgs());
            await pendingBrowserSelection;
            if (!IsGameTexture(textureAsset) || textureAsset!.Value != original || texture is not { PixelWidth: 128 })
                throw new InvalidOperationException("Viewing the original does not show the actual installation PNG.");
            OpenTexturePackRow(this, new RoutedEventArgs());
            if (textureAsset is not { FromProject: true } mapped || mapped.Value != textureMappings[known])
                throw new InvalidOperationException("Viewing the replacement does not show the mapped PNG.");
            var edit = Path.Combine(output, $"saved-external-edit-{region}.png");
            File.Copy(fabric, edit, overwrite: true);
            textureEdit = new TextureEdit(project!, mapped, null, edit, SHA256.HashData(project!.Entries[mapped.Value]));
            ApplySavedTexture(GetTextureEdit());
            if (!project.Entries[mapped.Value].AsSpan().SequenceEqual(File.ReadAllBytes(fabric)) || TexturePackRows.Items.Count != 2)
                throw new InvalidOperationException("Applying a saved PNG did not update only the selected replacement.");
            await Capture(Path.Combine(output, $"texture-pack-{region}.png"));

            var save = Path.Combine(output, $"texture-pack-{region}.slyn");
            WriteProject(save, export: false);
            Open(save);
            Show("textures");
            if (TexturePackRows.Items.Count != 2 || !TexturePackExportButton.IsEnabled)
                throw new InvalidOperationException("The texture mapping list is missing from the reopened SDK project.");
            TexturePackRows.SelectedItem = TexturePackRows.Items.Cast<TexturePackRow>().Single(row => row.Target == second);
            var otherAsset = textureMappings[second];
            RemoveTexturePackRow(this, new RoutedEventArgs());
            if (TexturePackRows.Items.Count != 1 || textureMappings.ContainsKey(second) || !project!.Entries.ContainsKey(otherAsset))
                throw new InvalidOperationException("Unmap changed the PNG asset or left the old target in the texture pack.");
            var package = Path.Combine(output, $"texture-pack-{region}.sly3mod");
            WriteTexturePack(package);
            using (var zip = ZipFile.OpenRead(package))
            {
                using var exported = zip.GetEntry("files/Textures/" + known)!.Open();
                if (!SHA256.HashData(exported).AsSpan().SequenceEqual(HashSource(fabric))
                    || zip.GetEntry("files/Textures/" + second) is not null)
                    throw new InvalidOperationException("SafeHouse export does not contain exactly the remaining edited PNG.");
            }
            if (!originalHash.AsSpan().SequenceEqual(HashSource(original)) || !otherHash.AsSpan().SequenceEqual(HashSource(other)))
                throw new InvalidOperationException("An original extraction PNG was modified.");
            results.Add($"{region}: two originals reviewed, mapped PNG edited and reopened, second unmapped, SafeHouse package verified, original hashes unchanged.");
        }
        File.WriteAllLines(Path.Combine(output, "texture-pack-pass.txt"), results);

        static byte[] HashSource(string path)
        {
            using var stream = File.OpenRead(path);
            return SHA256.HashData(stream);
        }
    }
}
