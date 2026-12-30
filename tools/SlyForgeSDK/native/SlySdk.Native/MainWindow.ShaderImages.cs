using Microsoft.Win32;
using System.IO;
using System.Text.Json.Nodes;
using System.Windows;
using System.Windows.Automation;
using System.Windows.Controls;
using System.Windows.Media;

namespace SlySdk.Native;

public partial class MainWindow
{
    private sealed class ShaderImageRow(string path, StudioModule module)
    {
        internal readonly string Path = path;
        internal readonly StudioModule Module = module;
        internal readonly Button Drop = ShaderAssetButton(), Link = ShaderAssetButton(), Remove = ShaderAssetButton();
        internal readonly Image Preview = new() { Height = 90, Stretch = Stretch.Uniform, Margin = new Thickness(0, 3, 0, 3) };
        internal readonly TextBlock Title = AssetText(), Prompt = AssetText(), Status = AssetText(), Notice = AssetText();
        internal WaterTintPanel? Tint;
        internal CancellationTokenSource? Reading;
        internal byte[]? Previous;
    }

    private sealed class ShaderAssetPanel
    {
        internal readonly Expander Pictures = new(), Modules = new();
        internal readonly StackPanel PicturesBody = new(), ModulesBody = new(), MyLibraries = new();
        internal readonly TextBlock PictureTitle = AssetText(), ModuleTitle = AssetText();
        internal readonly Dictionary<string, ShaderImageRow> Rows = new(StringComparer.Ordinal);
        internal readonly Dictionary<string, Button> Buttons = new(StringComparer.Ordinal);
        internal string? Names;
    }

    private ShaderAssetPanel? shaderAssets;
    private static TextBlock AssetText() => new() { TextWrapping = TextWrapping.Wrap, Margin = new Thickness(1, 2, 1, 2) };
    private static Button ShaderAssetButton() => new()
    {
        HorizontalContentAlignment = HorizontalAlignment.Stretch, Padding = new Thickness(4, 3, 4, 3),
        Margin = new Thickness(0, 0, 3, 3), MinHeight = 28
    };

    private static void AssetLabel(Button control, string label, string? spoken = null)
    {
        if (control.Content is not TextBlock text || text.Text != label)
            control.Content = new TextBlock { Text = label, TextWrapping = TextWrapping.Wrap, TextAlignment = TextAlignment.Center };
        AutomationProperties.SetName(control, spoken ?? label);
    }

    private void CancelShaderImages()
    {
        if (shaderAssets != null)
            foreach (var row in shaderAssets.Rows.Values) row.Reading?.Cancel();
    }

    private void ResetShaderImages()
    {
        CancelShaderImages();
        shaderAssets = null;
        ShaderAssets.Children.Clear();
    }

    private void BuildShaderAssets()
    {
        bool images = shaderAssets?.Pictures.IsExpanded ?? (project != null && GuestShaderImages.Present(project));
        bool modules = shaderAssets?.Modules.IsExpanded == true;
        ResetShaderImages();
        if (!HasPipeline(project)) return;
        var ui = shaderAssets = new ShaderAssetPanel();

        void Section(Expander section, TextBlock title, StackPanel body, string id, bool open)
        {
            section.Header = title;
            section.Content = body;
            section.HorizontalContentAlignment = HorizontalAlignment.Stretch;
            section.Foreground = ShaderBrush("Text");
            title.Foreground = ShaderBrush("AccentHover");
            title.FontWeight = FontWeights.SemiBold;
            section.SizeChanged += (_, _) => title.MaxWidth = Math.Max(30, section.ActualWidth - 35);
            section.IsExpanded = open;
            AutomationProperties.SetAutomationId(section, id);
            ShaderAssets.Children.Add(section);
        }
        void Note(StackPanel body, string text)
        {
            var line = AssetText();
            line.Text = text;
            line.Foreground = ShaderBrush("Muted");
            line.Margin = new Thickness(1, 3, 1, 5);
            body.Children.Add(line);
        }
        Section(ui.Pictures, ui.PictureTitle, ui.PicturesBody, "ShaderImages", images);
        Note(ui.PicturesBody, T("PNG of JPEG · volledig geschaald. Transparantie wordt zwart. Koppel GLSL apart en test in het spel met F5.",
            "PNG or JPEG · full image resized. Transparency becomes black. Link GLSL separately and test in game with F5."));
        foreach (var path in new[] { GuestShaderImages.Sky, GuestShaderImages.Water })
        {
            var module = StudioModules.Single(x => x.Key == GuestShaderImages.Module(path));
            var row = new ShaderImageRow(path, module);
            ui.Rows.Add(path, row);
            BuildPictureRow(row, ui.PicturesBody);
        }
        Section(ui.Modules, ui.ModuleTitle, ui.ModulesBody, "ShaderModules", modules);
        Note(ui.ModulesBody, T("Kies + om een voorbeeld te koppelen. Een bestaande module opent in de code-editor.",
            "Choose + to link an example. Existing modules open in the code editor."));
        var grid = new System.Windows.Controls.Primitives.UniformGrid { Columns = 2 };
        ui.ModulesBody.Children.Add(grid);
        foreach (var module in StudioModules)
        {
            var action = ShaderAssetButton();
            ui.Buttons.Add(module.Key, action);
            AutomationProperties.SetAutomationId(action, "ShaderModule_" + module.Function);
            action.Click += (_, _) => Try(() => UseStudioModule(module));
            grid.Children.Add(action);
        }
        ui.ModulesBody.Children.Add(ui.MyLibraries);
        var all = ShaderAssetButton();
        AssetLabel(all, T("Bibliotheken beheren…", "Manage libraries…"));
        AutomationProperties.SetAutomationId(all, "ShaderModuleManager");
        all.Click += EditShaderLibraries;
        ui.ModulesBody.Children.Add(all);
    }

    private void BuildPictureRow(ShaderImageRow row, StackPanel body)
    {
        string name = T(row.Module.Nl, row.Module.En);
        var contents = new StackPanel();
        row.Title.Text = $"{name} · {GuestShaderImages.Width(row.Path)} × {GuestShaderImages.Height(row.Path)}";
        row.Title.FontWeight = FontWeights.SemiBold;
        row.Title.TextAlignment = row.Prompt.TextAlignment = TextAlignment.Center;
        row.Prompt.Foreground = row.Status.Foreground = ShaderBrush("Muted");
        row.Notice.Foreground = ShaderBrush("Warning");
        row.Notice.Visibility = Visibility.Collapsed;
        contents.Children.Add(row.Title);
        contents.Children.Add(row.Preview);
        contents.Children.Add(row.Prompt);
        row.Drop.Content = contents;
        row.Drop.AllowDrop = true;
        bool sky = row.Path == GuestShaderImages.Sky;
        row.Drop.ToolTip = T("Eén PNG of JPEG tot 32 MiB en 32 megapixels. Maximaal 16.384 pixels per zijde.",
            "One PNG or JPEG up to 32 MiB and 32 megapixels. Up to 16,384 pixels per side.") +
            (sky ? T("\nRadiance RGBE (.hdr) · 2:1, tot 8192 × 4096 en 144 MiB.\nOmgezet naar sRGB. Geen HDR-uitvoer of omgevingslicht.",
                "\nRadiance RGBE (.hdr) · 2:1, up to 8192 × 4096 and 144 MiB.\nConverted to sRGB. No HDR output or environment lighting.") : "");
        RenderOptions.SetBitmapScalingMode(row.Preview, BitmapScalingMode.HighQuality);
        row.Remove.MinWidth = 34;
        row.Remove.Margin = new Thickness(1, 0, 3, 3);
        row.Remove.ToolTip = T("Afbeelding verwijderen. De GLSL-code blijft behouden. Ctrl+Z herstelt het beeld.",
            "Remove the image. Keep the GLSL source. Ctrl+Z restores the picture.");
        AssetLabel(row.Remove, "×", name + " · " + (string)row.Remove.ToolTip);
        AutomationProperties.SetName(row.Preview, name + " · sRGB");
        AutomationProperties.SetLiveSetting(row.Notice, AutomationLiveSetting.Polite);
        AutomationProperties.SetAutomationId(row.Drop, "ShaderImport_" + row.Module.Function);
        AutomationProperties.SetAutomationId(row.Link, "ShaderLink_" + row.Module.Function);
        AutomationProperties.SetAutomationId(row.Remove, "ShaderRemove_" + row.Module.Function);

        var actions = new DockPanel();
        DockPanel.SetDock(row.Remove, Dock.Right);
        actions.Children.Add(row.Remove);
        actions.Children.Add(row.Link);
        body.Children.Add(row.Drop);
        body.Children.Add(row.Status);
        body.Children.Add(actions);
        body.Children.Add(row.Notice);
        if (row.Path == GuestShaderImages.Water) BuildWaterTint(row, body);
        row.Status.Margin = new Thickness(1, 0, 1, 4);
        row.Drop.Margin = new Thickness(0, 4, 3, 2);

        row.Drop.PreviewDragOver += (_, e) =>
        {
            e.Handled = true;
            e.Effects = CanEditShaderAssets && row.Reading == null && (e.AllowedEffects & DragDropEffects.Copy) != 0 &&
                ShaderDropFile(row, e.Data) != null ? DragDropEffects.Copy : DragDropEffects.None;
        };
        row.Drop.PreviewDrop += async (_, e) =>
        {
            e.Handled = true;
            e.Effects = DragDropEffects.None;
            if ((e.AllowedEffects & DragDropEffects.Copy) == 0) return;
            if (ShaderDropFile(row, e.Data) != null && CanEditShaderAssets && row.Reading == null)
                e.Effects = DragDropEffects.Copy;
            await DropShaderPicture(row, e.Data);
        };
        row.Drop.Click += async (_, _) =>
        {
            if (row.Reading != null) { row.Reading.Cancel(); return; }
            var picker = new OpenFileDialog
            {
                Title = name + (sky ? " · PNG / JPEG / Radiance HDR" : " · PNG / JPEG"),
                Filter = sky ? "PNG, JPEG, Radiance HDR|*.png;*.jpg;*.jpeg;*.hdr|Radiance RGBE (*.hdr)|*.hdr|PNG, JPEG|*.png;*.jpg;*.jpeg"
                    : "PNG, JPEG|*.png;*.jpg;*.jpeg",
                Multiselect = false, AddToRecent = false, CheckFileExists = true, RestoreDirectory = true
            };
            try
            {
                if (picker.ShowDialog(this) == true) await ImportShaderPicture(row, picker.FileName);
            }
            catch (Exception issue) when (issue is IOException or InvalidOperationException or
                System.Runtime.InteropServices.COMException or UnauthorizedAccessException)
            {
                PictureNotice(row, T("Bestand kon niet worden geopend.", "Could not open the file."));
            }
        };
        row.Link.Click += (_, _) => Try(() => UseStudioModule(row.Module));
        row.Remove.Click += (_, _) => Try(() =>
        {
            if (shaderAssets?.Rows.GetValueOrDefault(row.Path) != row || row.Reading != null) return;
            CommitShaderPicture(row.Path, null);
            PictureNotice(row, "");
        });
    }

    private static bool RadianceSky(string path, string file) => path == GuestShaderImages.Sky &&
        Path.GetExtension(file).Equals(".hdr", StringComparison.OrdinalIgnoreCase);

    private static string? ShaderDropFile(ShaderImageRow row, IDataObject data)
    {
        try
        {
            if (data.GetDataPresent(DataFormats.FileDrop, false) &&
                data.GetData(DataFormats.FileDrop, false) is string[] { Length: 1 } paths &&
                !string.IsNullOrWhiteSpace(paths[0]) && (ShaderImageExtension(paths[0]) || RadianceSky(row.Path, paths[0]))) return paths[0];
        }
        catch (Exception issue) when (issue is IOException or ArgumentException or
            System.Runtime.InteropServices.COMException or InvalidOperationException) { }
        return null;
    }

    private static void PictureNotice(ShaderImageRow row, string message)
    {
        row.Notice.Text = message;
        row.Notice.Visibility = string.IsNullOrEmpty(message) ? Visibility.Collapsed : Visibility.Visible;
    }

    private void RefreshShaderAssets(ProjectArchive p, JsonObject pipe)
    {
        if (shaderAssets is not { } ui) return;
        var libraries = GuestShaderPipeline.Libraries(pipe);
        SyncShaderExplorer(p, libraries.Keys);
        var count = ui.Rows.Keys.Count(p.Entries.ContainsKey);
        ui.PictureTitle.Text = T($"Lucht en water · {count}/2", $"Sky and water · {count}/2");
        ui.ModuleTitle.Text = T($"GLSL-modules · {libraries.Count}/8", $"GLSL modules · {libraries.Count}/8");
        AutomationProperties.SetName(ui.Pictures, ui.PictureTitle.Text);
        AutomationProperties.SetName(ui.Modules, ui.ModuleTitle.Text);
        if (count != 0 || pipe.ContainsKey("libraries"))
        {
            ShaderCopy.IsEnabled = false;
            ShaderCopy.ToolTip = T("Behoud dit v2-project. v1 ondersteunt geen beelden of GLSL-bibliotheken.",
                "Keep this v2 project. v1 does not support images or GLSL libraries.");
        }
        foreach (var row in ui.Rows.Values)
        {
            var image = p.Entries.GetValueOrDefault(row.Path);
            if (row.Previous != image)
            {
                row.Preview.Source = image == null ? null : ShaderThumbnail(row.Path, image);
                row.Previous = image;
                PictureNotice(row, "");
            }
            row.Preview.Visibility = image == null ? Visibility.Collapsed : Visibility.Visible;
            bool exists = libraries.ContainsKey(row.Module.Key);
            AssetLabel(row.Link, exists ? T("GLSL bewerken…", "Edit GLSL…") : T("GLSL koppelen…", "Link GLSL…"),
                T(row.Module.Nl, row.Module.En) + " · " + row.Module.Key);
            row.Status.Text = image == null && row.Tint != null &&
                WaterTint.Recognise(libraries.GetValueOrDefault(row.Module.Key) ?? "", out _) ?
                T("De waterkleur werkt ook zonder afbeelding.", "Water colour also works without an image.") :
                image == null ? T("Zonder beeld blijft de standaardmodule neutraal.", "The default module has no effect without an image.") :
                !PassIds(pipe).Contains("look") ? T("Schakel de GLSL-stijl in.", "Enable the GLSL look pass.") :
                exists ? row.Module.Key + " · " + T("Controleer met F5.", "Check with F5.") :
                T("Opgeslagen in het project. Koppel GLSL of gebruik je eigen functie.", "Stored in project. Link GLSL or use a custom function.");
            if (row.Tint is { } tint)
                RefreshWaterTint(tint, p, pipe, libraries.GetValueOrDefault(row.Module.Key));
            PictureActions(row);
        }
        string names = string.Join('|', libraries.Keys);
        if (ui.Names == names) return;
        ui.Names = names;
        ui.MyLibraries.Children.Clear();
        foreach (var module in StudioModules)
        {
            bool exists = libraries.ContainsKey(module.Key);
            var button = ui.Buttons[module.Key];
            var name = T(module.Nl, module.En);
            var hint = (exists ? T("Bewerken", "Edit") : T("Koppelen", "Link")) + " · " + module.Key;
            AssetLabel(button, (exists ? "" : "+ ") + name, hint);
            button.ToolTip = hint;
        }
        foreach (var key in libraries.Keys.Except(ui.Buttons.Keys))
        {
            var edit = ShaderAssetButton();
            AssetLabel(edit, key, T("Bewerken", "Edit") + " · " + key);
            edit.Click += (_, _) => Try(() => OpenShaderLibraries(key));
            ui.MyLibraries.Children.Add(edit);
        }
    }

    private void PictureActions(ShaderImageRow row)
    {
        bool busy = row.Reading != null;
        row.Prompt.Text = busy ? T("Annuleren", "Cancel") :
            row.Previous != null ? T("Vervangen of hierheen slepen", "Replace or drop here") :
            T("Klik of sleep hier een afbeelding", "Click or drop an image here");
        if (!busy && row.Path == GuestShaderImages.Sky)
            row.Prompt.Text += T("\nOok .hdr · 2:1-panorama", "\nAlso .hdr · 2:1 panorama");
        AutomationProperties.SetName(row.Drop, row.Title.Text + " · " + row.Prompt.Text);
        row.Remove.Visibility = row.Previous == null ? Visibility.Collapsed : Visibility.Visible;
        row.Remove.IsEnabled = row.Link.IsEnabled = !busy;
        if (row.Tint != null) row.Tint.Inputs.IsEnabled = !busy;
    }

    private Task DropShaderPicture(ShaderImageRow row, IDataObject data, Func<string, bool>? approval = null)
    {
        if (ShaderDropFile(row, data) is { } file) return ImportShaderPicture(row, file, approval);
        PictureNotice(row, row.Path == GuestShaderImages.Sky
            ? T("Sleep één PNG, JPEG of Radiance-hemel (.hdr) naar dit vak.", "Drop one PNG, JPEG or Radiance sky (.hdr) here.")
            : T("Sleep één PNG of JPEG naar dit vak.", "Drop one PNG or JPEG in this box."));
        return Task.CompletedTask;
    }

    private async Task ImportShaderPicture(ShaderImageRow row, string file, Func<string, bool>? approval = null)
    {
        if (approval != null && !IsSmokeTest()) throw new InvalidOperationException();
        if (row.Reading != null || project is not { } p || shaderAssets?.Rows.GetValueOrDefault(row.Path) != row) return;
        if (!CanEditShaderAssets)
        {
            PictureNotice(row, T("Beëindig eerst de test, build of controle.", "Finish the test, build or check first."));
            return;
        }
        var original = CaptureProject();
        bool nl = settings.Language != "en";
        using var request = new CancellationTokenSource();
        row.Reading = request;
        PictureActions(row);
        PictureNotice(row, "");
        bool Current() => project == p && ShaderEditing && IsVisible && shaderAssets?.Rows.GetValueOrDefault(row.Path) == row;
        bool Fresh() => Current() && CanEditShaderAssets && SameWorkingCopy(original, CaptureProject());
        try
        {
            bool hdr = RadianceSky(row.Path, file);
            var asset = await Task.Run(() => hdr ? DecodeRadianceSky(file, nl, request.Token)
                : DecodeShaderImage(row.Path, file, nl, request.Token), request.Token);
            request.Token.ThrowIfCancellationRequested();
            if (!Current()) return;
            if (!Fresh()) { Stale(); return; }
            string prompt = T($"{asset.Width} × {asset.Height} wordt volledig geschaald naar",
                              $"{asset.Width} × {asset.Height} will be resized in full to") +
                $" {GuestShaderImages.Width(row.Path)} × {GuestShaderImages.Height(row.Path)} · RGB8 sRGB.\n\n" +
                (hdr ? T("2:1-panorama · automatische belichting en Reinhard-tonemapping. Alleen een luchtbeeld, zonder HDR-uitvoer of omgevingslicht. Het origineel blijft behouden. Koppel GLSL apart.",
                    "2:1 panorama · auto exposure and Reinhard tone mapping. Sky image only, without HDR output or environment lighting. The original stays intact. Link GLSL separately.")
                : T("Transparantie wordt zwart. Je originele foto en code blijven behouden. Koppel GLSL apart.",
                  "Transparency becomes black. Your original photo and code stay intact. Link GLSL separately."));
            if (row.Previous != null)
                prompt += "\n\n" + T("Het vorige beeld wordt vervangen. Ctrl+Z herstelt het.", "This replaces the previous image. Ctrl+Z restores it.");
            bool accepted = approval?.Invoke(prompt) ?? MessageBox.Show(this, prompt, T(row.Module.Nl, row.Module.En),
                MessageBoxButton.OKCancel, MessageBoxImage.Question, MessageBoxResult.Cancel) == MessageBoxResult.OK;
            request.Token.ThrowIfCancellationRequested();
            if (!accepted || !Current()) return;
            if (!Fresh()) { Stale(); return; }
            CommitShaderPicture(row.Path, asset.Rgb);
        }
        catch (OperationCanceledException) when (request.IsCancellationRequested) { }
        catch (Exception issue) when (issue is InvalidDataException or IOException or ArgumentException or
            UnauthorizedAccessException or NotSupportedException or InvalidOperationException or FormatException or
            System.Runtime.InteropServices.COMException or System.Security.SecurityException)
        {
            if (Current()) PictureNotice(row, issue is InvalidDataException ? issue.Message :
                RadianceSky(row.Path, file) ? T("Kan de Radiance-hemel niet lezen. Controleer het .hdr-bestand.",
                    "Could not read the Radiance sky. Check the .hdr file.") :
                T("Kan dit beeld niet lezen. Controleer het PNG- of JPEG-bestand.", "Could not read the PNG or JPEG. Check the file."));
        }
        finally
        {
            if (row.Reading == request) row.Reading = null;
            if (Current()) PictureActions(row);
        }

        void Stale() => PictureNotice(row, T("Het project is gewijzigd. Kies je afbeelding opnieuw.",
            "The project changed. Choose the image again."));
    }
}
