using Microsoft.Win32;
using System.IO;
using System.Text;
using System.Text.Json.Nodes;
using System.Windows;
using System.Windows.Automation;
using System.Windows.Controls;
using System.Windows.Media;
using System.Windows.Media.Imaging;

namespace SlySdk.Native;

public partial class MainWindow
{
    private sealed class LutPanel
    {
        internal readonly StackPanel Root = new() { Margin = new Thickness(0, 3, 0, 7) };
        internal readonly StackPanel Mix = new(), Fields = new();
        internal readonly TextBlock Description = new() { TextWrapping = TextWrapping.Wrap, Margin = new Thickness(0, 2, 0, 5) };
        internal readonly TextBlock Notice = new() { TextWrapping = TextWrapping.Wrap, Margin = new Thickness(0, 4, 0, 3), Visibility = Visibility.Collapsed };
        internal readonly Image Swatches = new() { Stretch = Stretch.Fill, Height = 20, Margin = new Thickness(0, 0, 0, 5) };
        internal readonly Button Import = new() { Padding = new Thickness(5, 3, 5, 3) };
        internal readonly Button Remove = new() { Padding = new Thickness(5, 3, 5, 3), Margin = new Thickness(4, 0, 0, 0) };
        internal CancellationTokenSource? Reading;
        internal string? Previous;
        internal bool Loaded;
    }

    private LutPanel? lutPanel;

    private void ResetLutPanel()
    {
        lutPanel?.Reading?.Cancel();
        lutPanel = null;
    }

    private StackPanel AddLutPanel(StackPanel host)
    {
        var ui = lutPanel = new LutPanel();
        var actions = new Grid();
        actions.ColumnDefinitions.Add(new ColumnDefinition());
        actions.ColumnDefinitions.Add(new ColumnDefinition { Width = GridLength.Auto });
        Grid.SetColumn(ui.Remove, 1);
        ui.Root.Children.Add(ui.Description);
        ui.Root.Children.Add(ui.Swatches);
        ui.Root.Children.Add(actions);
        ui.Root.Children.Add(ui.Notice);
        ui.Root.Children.Add(ui.Mix);
        host.Children.Add(ui.Root);
        host.Children.Add(ui.Fields);
        actions.Children.Add(ui.Import);
        actions.Children.Add(ui.Remove);
        RenderOptions.SetBitmapScalingMode(ui.Swatches, BitmapScalingMode.NearestNeighbor);
        ui.Swatches.ToolTip = T("9 blauwe lagen · rood naar rechts, groen naar beneden.",
            "9 blue slices · red increases to the right, green downwards.");
        ui.Import.ToolTip = T("Kies een SDR-tabel in sRGB. SlyForge bewaart een versie van 9 × 9 × 9 in het project.",
            "Choose an SDR table in sRGB. SlyForge saves a 9 × 9 × 9 version in the project.");
        AutomationProperties.SetName(ui.Swatches, (string)ui.Swatches.ToolTip);
        ui.Remove.Content = "×";
        ui.Remove.MinWidth = 30;
        ui.Remove.ToolTip = T("3D-LUT verwijderen · Ctrl+Z herstelt", "Remove 3D LUT · Ctrl+Z restores");
        AutomationProperties.SetAutomationId(ui.Import, "ShaderLutImport");
        AutomationProperties.SetAutomationId(ui.Remove, "ShaderLutRemove");
        AutomationProperties.SetName(ui.Remove, (string)ui.Remove.ToolTip);
        AutomationProperties.SetLiveSetting(ui.Notice, AutomationLiveSetting.Polite);
        ui.Import.Click += async (_, _) =>
        {
            if (ui.Reading != null) { ui.Reading.Cancel(); return; }
            var file = new OpenFileDialog
            {
                Title = T("Kies een 3D-LUT in sRGB", "Choose a 3D LUT in sRGB"),
                Filter = "3D LUT · SDR sRGB (*.cube)|*.cube", AddToRecent = false, RestoreDirectory = true,
                Multiselect = false, CheckFileExists = true
            };
            try
            {
                if (file.ShowDialog(this) == true && ui == lutPanel)
                    await ImportLut(file.FileName);
            }
            catch (Exception issue) when (issue is IOException or InvalidOperationException or
                System.Runtime.InteropServices.COMException or UnauthorizedAccessException)
            {
                LutOutcome(ui, T("Het bestand kon niet worden geopend.", "Could not open the file."), true);
            }
        };
        ui.Remove.Click += (_, _) => Try(() =>
        {
            if (ui == lutPanel && ui.Reading == null && ShaderEditing && project != null)
                CommitLut(GuestShaderLut.Replace(project.ReadText(GuestShaders.Pipeline), null));
        });
        return ui.Fields;
    }

    private void LutOutcome(LutPanel ui, string message, bool error = false)
    {
        ui.Notice.Text = message;
        ui.Notice.Foreground = ShaderBrush(error ? "Warning" : "Muted");
        ui.Notice.Visibility = message.Length == 0 ? Visibility.Collapsed : Visibility.Visible;
    }

    private void LutActions(LutPanel ui)
    {
        var label = ui.Reading != null ? T("Annuleren", "Cancel") :
            ui.Loaded ? T("LUT vervangen…", "Replace LUT…") : T("3D-LUT importeren…", "Import 3D LUT…");
        if (ui.Import.Content is not TextBlock current || current.Text != label)
            ui.Import.Content = new TextBlock { Text = label, TextWrapping = TextWrapping.Wrap, TextAlignment = TextAlignment.Center };
        AutomationProperties.SetName(ui.Import, label);
        ui.Remove.Visibility = ui.Loaded ? Visibility.Visible : Visibility.Collapsed;
        ui.Remove.IsEnabled = ui.Loaded && ui.Reading == null;
    }

    private void RefreshLutPanel(JsonObject data, string[] passes, Dictionary<string,double> values, List<string> notices)
    {
        if (lutPanel is not { } ui) return;
        var hex = data["lut"]?.GetValue<string>();
        bool active = passes.Contains("grade");
        ui.Loaded = hex != null;
        ui.Mix.Visibility = ui.Loaded && active ? Visibility.Visible : Visibility.Collapsed;
        ui.Fields.Visibility = active ? Visibility.Visible : Visibility.Collapsed;
        ui.Swatches.Visibility = ui.Loaded ? Visibility.Visible : Visibility.Collapsed;
        if (ui.Previous != hex)
        {
            ui.Previous = hex;
            ui.Swatches.Source = hex == null ? null : LutImage(hex);
            LutOutcome(ui, "");
        }
        LutActions(ui);
        string? paused = !active ? T("3D-LUT inactief. Voeg Kleurcorrectie toe.", "3D LUT inactive. Add Colour grade.")
            : values[GuestShaderLut.MixKey] == 0 ? T("3D-LUT inactief · menging 0", "3D LUT inactive · mix 0") : null;
        ui.Description.Foreground = ShaderBrush(ui.Loaded && paused != null ? "Warning" : "Muted");
        ui.Description.Text = !ui.Loaded ? T("Optionele kleurentabel · .cube · SDR sRGB", "Optional colour table · .cube · SDR sRGB") :
            paused ?? T("3D-LUT · 9 × 9 × 9 in je project", "3D LUT · 9 × 9 × 9 in this project");
        if (!ui.Loaded) return;
        ShaderCopy.IsEnabled = false;
        ShaderCopy.ToolTip = T("Bewaar het v2-project. Verwijder eerst de 3D-LUT voor een v1-kopie.",
            "Save your v2 project. Remove its 3D LUT before making a v1 copy.");
        if (!active && pipelineGroups.TryGetValue("grade", out var group))
        {
            group.Visibility = Visibility.Visible;
            notices.Add(paused!);
        }
    }

    private static BitmapSource LutImage(string hex)
    {
        var cube = Convert.FromHexString(hex);
        var bgra = new byte[81*9*4];
        for (int b = 0; b < 9; b++)
        for (int g = 0; g < 9; g++)
        for (int r = 0; r < 9; r++)
        {
            int from = ((b*9+g)*9+r)*3, to = (g*81+9*b+r)*4;
            bgra[to] = cube[from + 2]; bgra[to + 1] = cube[from + 1]; bgra[to + 2] = cube[from];
            bgra[to+3] = 255;
        }
        var image = BitmapSource.Create(81,9,96,96,PixelFormats.Bgra32,null,bgra,81*4);
        image.Freeze();
        return image;
    }

    private void CommitLut(string text)
    {
        if (!ShaderEditing || project is not { } p || !HasPipeline(p) || shaderSync) return;
        var prepared = p.Snapshot();
        bool bom = p.Entries[GuestShaders.Pipeline].AsSpan().StartsWith(Encoding.UTF8.Preamble);
        prepared.SetText(GuestShaders.Pipeline, bom ? "\uFEFF" + text : text);
        _ = GuestShaders.DraftSectionBytes(prepared);
        ChangeShader((GuestShaders.Pipeline, text));
    }

    private void MixLut(double? amount)
    {
        if (!ShaderEditing || project == null || !HasPipeline(project)) return;
        try { CommitLut(GuestShaderLut.Mix(project.ReadText(GuestShaders.Pipeline), amount)); }
        catch (InvalidDataException error)
        {
            RefreshShaderEditor();
            if (lutPanel is { } ui) LutOutcome(ui, ExplainShaderIssue(error.Message), true);
        }
    }

    private async Task ImportLut(string path, Func<GuestShaderLut.Cube, bool>? approval = null)
    {
        if (approval != null && !IsSmokeTest()) throw new InvalidOperationException();
        if (lutPanel is not { } ui || !ShaderEditing || project is not { } p || !HasPipeline(p) || ui.Reading != null) return;
        var initial = p.Entries[GuestShaders.Pipeline];
        using var request = new CancellationTokenSource();
        ui.Reading = request;
        LutActions(ui);
        LutOutcome(ui, T("Kleurentabel inlezen…", "Reading colour table…"));
        bool Current() => ui == lutPanel && project == p && ShaderEditing && IsVisible;
        bool Unchanged() => Current() && p.Entries.GetValueOrDefault(GuestShaders.Pipeline) == initial &&
            !playtestRunning && shaderCheck == null && guestCancellation == null;
        try
        {
            await Task.Yield();
            var cube = await GuestShaderLut.Read(path, settings.Language != "en", request.Token);
            request.Token.ThrowIfCancellationRequested();
            if (!Current()) return;
            if (!Unchanged()) { Skipped(); return; }
            string prompt = T(
                $"SlyForge zet deze sRGB-tabel van {cube.Size}³ om naar 9 × 9 × 9 met 8 bits per kleurkanaal. Alleen de nieuwe tabel wordt in het project bewaard. Je .cube-bestand blijft intact.",
                $"SlyForge resamples this {cube.Size}³ sRGB table to 9 × 9 × 9 at 8 bits per channel. Only the new table is saved in the project. The .cube file stays unchanged.");
            if (ui.Loaded) prompt += "\n\n" + T("De vorige tabel wordt vervangen. Ctrl+Z herstelt deze.", "This replaces the previous table. Ctrl+Z restores it.");
            bool accepted = approval?.Invoke(cube) ?? (MessageBox.Show(this,prompt,
                T("3D-LUT importeren","Import 3D LUT"), MessageBoxButton.OKCancel, MessageBoxImage.Question,
                MessageBoxResult.Cancel) == MessageBoxResult.OK);
            if (!Current()) return;
            request.Token.ThrowIfCancellationRequested();
            if (!accepted) { LutOutcome(ui,T("Import geannuleerd.", "Import cancelled.")); return; }
            if (!Unchanged()) { Skipped(); return; }
            CommitLut(GuestShaderLut.Replace(p.ReadText(GuestShaders.Pipeline), cube.Hex));
            LutOutcome(ui, "");
        }
        catch (OperationCanceledException) when (request.IsCancellationRequested)
        {
            if (Current()) LutOutcome(ui,T("Import geannuleerd.", "Import cancelled."));
        }
        catch (Exception issue) when (issue is InvalidDataException or IOException or UnauthorizedAccessException or
            InvalidOperationException or ArgumentException or NotSupportedException)
        {
            if (Current()) LutOutcome(ui, issue is InvalidDataException ? ExplainShaderIssue(issue.Message) :
                T("De tabel kon niet worden ingelezen. Controleer het bestand.", "Could not read the table. Check the file."), true);
        }
        finally
        {
            if (ui.Reading == request) ui.Reading = null;
            if (lutPanel == ui)
            {
                if (!Current()) LutOutcome(ui,"");
                LutActions(ui);
            }
        }

        void Skipped() => LutOutcome(ui,T("Het project is gewijzigd of bezet. Importeer opnieuw.",
            "The project changed or is busy. Import again."), true);
    }
}
