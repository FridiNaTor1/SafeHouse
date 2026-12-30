using System.IO;
using System.Windows.Media;
using System.Windows.Media.Imaging;

namespace SlySdk.Native;

public partial class MainWindow
{
    private async Task SmokeTextureConflict(string output)
    {
        var report = Path.Combine(output, "texture-conflict.txt");
        File.WriteAllText(report, "");
        void Check(bool success, string detail)
        {
            File.AppendAllText(report, (success ? "PASS " : "FAIL ") + detail + "\n");
            if (!success) throw new InvalidDataException(detail);
        }
        static byte[] ColorPng(byte red, byte green, byte blue)
        {
            var bitmap = BitmapSource.Create(1, 1, 96, 96, PixelFormats.Bgra32, null,
                new byte[] { blue, green, red, 255 }, 4);
            var encoder = new PngBitmapEncoder();
            encoder.Frames.Add(BitmapFrame.Create(bitmap));
            using var png = new MemoryStream();
            encoder.Save(png);
            return png.ToArray();
        }
        Run("language-en");
        StartProject("Texture conflicts", "SlyForge", false, includeSourceExamples: false);
        var archive = project!;
        var red = ColorPng(255, 0, 0);
        var blue = ColorPng(0, 0, 255);
        var green = ColorPng(0, 255, 0);
        var gold = ColorPng(255, 204, 0);
        var a = ModelBuilderDocument.Primitive(ModelBuilderShape.Box, "A", 0) with { Png = red };
        var b = ModelBuilderDocument.Primitive(ModelBuilderShape.Cylinder, "B", 1) with { Png = blue };
        var original = new ModelBuilderDocument("Albedo", [a, b]);
        var path = CommitBuilderModel(original, original.BuildGlb());
        var draft = ModelBuilderSourcePath(path);
        Show("assets");
        AssetSource.SelectedIndex = 0;
        BrowserItem Select(ModelBuilderDocument document)
        {
            CommitBuilderModel(document, document.BuildGlb(), path);
            BrowserQuery.Clear();
            RefreshBrowser();
            var model = AssetTiles.Items.Cast<BrowserItem>().Single(item => item.FromProject && item.Value == path);
            AssetTiles.SelectedItem = model;
            MaterialSwatches.SelectedItem = MaterialSwatches.Items.Cast<MaterialSwatch>().Single(s => s.Index == 0);
            return model;
        }
        TextureEdit Start(BrowserItem model)
        {
            var edit = CreateMaterialEdit(model, (MaterialSwatch)MaterialSwatches.SelectedItem, output);
            textureEdit = edit;
            DisplayMaterial();
            Check(MaterialApplyButton.IsEnabled && CanReopenTextureEdit(edit, model, 0) &&
                !CanReopenTextureEdit(edit, model, 1), "Only the original material can reuse the working copy");
            File.WriteAllBytes(edit.Path, green);
            return edit;
        }
        void Reject(TextureEdit stale, BrowserItem current, string scenario)
        {
            var saved = archive.Entries.ToDictionary(row => row.Key, row => ArtifactHash(row.Value));
            Check(ReferenceEquals(stale, GetMaterialEdit()) && !CanReopenTextureEdit(stale, current, 0),
                scenario + " cannot reopen the stale copy at the same path and index");
            Run("material-apply");
            Check(ReferenceEquals(stale, textureEdit) && Status.Text.Contains(stale.Path) &&
                File.ReadAllBytes(stale.Path).SequenceEqual(green) && saved.Count == archive.Entries.Count &&
                saved.All(row => ArtifactHash(archive.Entries[row.Key]) == row.Value),
                scenario + " reports a conflict and preserves all project and PNG bytes");
        }

        var first = Start(Select(original));
        Reject(first, Select(original with { Parts = [a with { Png = gold }, b] }), "A replaced");
        Run("language-nl");
        var second = Start(Select(original));
        var shifted = Select(original with { Parts = [b] });
        Reject(second, shifted, "B now occupies A’s index");
        Check(Status.Text.StartsWith("Bron gewijzigd", StringComparison.Ordinal), "Dutch conflict notice");
        await Capture(Path.Combine(output, "texture-conflict-nl.png"));
        var independent = Start(shifted);
        Check(independent.Path != second.Path && File.ReadAllBytes(second.Path).SequenceEqual(green),
            "Restart uses an independent PNG");
        var third = Start(Select(original));
        archive.Entries[draft] = archive.Entries[draft].Append((byte)' ').ToArray();
        Reject(third, (BrowserItem)AssetTiles.SelectedItem, "Builder source changed without changing GLB");
        var modelEdit = Start(Select(original));
        foreach (var color in new[] { green, gold })
        {
            File.WriteAllBytes(modelEdit.Path, color);
            Run("material-apply");
            var parts = ModelBuilderDocument.Read(archive.Entries[draft]).Parts;
            Check(parts[0].Png!.SequenceEqual(color) && parts[1].Png!.SequenceEqual(blue) &&
                textureEdit is { } updated && updated.Path == modelEdit.Path &&
                CanReopenTextureEdit(updated, (BrowserItem)AssetTiles.SelectedItem, 0),
                "Successful application refreshes the revision and preserves B");
        }
        var loose = new BrowserItem("Loose", "assets/textures/loose.png", FromProject: true);
        archive.Entries[loose.Value] = red;
        textureEdit = CreateTextureEdit(loose, null, red, output);
        File.WriteAllBytes(textureEdit.Path, green);
        archive.Entries[loose.Value] = gold;
        ApplySavedTexture(textureEdit);
        Check(archive.Entries[loose.Value].SequenceEqual(gold) && !CanReopenTextureEdit(textureEdit, loose, null),
            "Independent project PNG replacement also wins over an older edit");
        File.WriteAllText(Path.Combine(output, "texture-conflict-pass.txt"), File.ReadAllText(report));
    }
}
