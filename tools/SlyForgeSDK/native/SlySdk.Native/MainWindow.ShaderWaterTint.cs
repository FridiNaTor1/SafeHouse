using System.Globalization;
using System.IO;
using System.Text;
using System.Text.Encodings.Web;
using System.Text.Json;
using System.Text.Json.Nodes;
using System.Text.RegularExpressions;
using System.Windows;
using System.Windows.Automation;
using System.Windows.Controls;
using System.Windows.Media;

namespace SlySdk.Native;

public partial class MainWindow
{
    // Match the shipped source and only our own reproducible edits. Treat even
    // an extra line in this module as a user edit, including after a reopen.
    private const string LagunaWater = "// One repeat covers four world metres. Keep the original depth colour.\n" +
        "const float waterMix = 0.42;\n" +
        "vec3 studioWater(vec3 rgb, vec2 uv) {\n" +
        "    vec2 p = sfWaterUV(uv);\n" +
        "    vec3 surfaceTint = sfWaterImage(p + vec2(0.013, -0.024)*time);\n" +
        "    float reach = sfWaterMask(uv) * sfHasWater();\n" +
        "    return mix(rgb * vec3(0.95, 1.0, 0.95), surfaceTint, waterMix * reach) * reach + rgb * (1.0 - reach);\n}\n";

    private readonly record struct WaterTint(Color Colour, int Strength)
    {
        internal string Hex => $"#{Colour.R:X2}{Colour.G:X2}{Colour.B:X2}";

        internal string Source() => Source(false);

        private string Source(bool legacy)
        {
            if (Strength == 0) return LagunaWater;
            // Keep the original image, motion and shading. Only the image needs
            // sfHasWater. The host supplies the coverage of all water in green.
            // A three-point ramp retains detail in dark and bright water, even
            // at full strength with a black or white swatch.
            // Laguna already uses 252 of the 256 allowed shader calls. The
            // equivalent ramp below adds only vec3, clamp and max. For L in
            // [0,1], L - max(0, 2L - 1) == min(L, 1 - L). Keep the old exact
            // form readable for lighter projects saved by earlier Dev builds.
            string ramp = legacy
                ? "    vec3 middle = mix(vec3(0.5), dye, 0.88);\n" +
                  "    float level = clamp(dot(waterBase, vec3(0.2126, 0.7152, 0.0722)), 0.0, 1.0);\n" +
                  "    vec3 tint = 2.0 * min(level, 1.0 - level) * middle + vec3(max(0.0, 2.0 * level - 1.0));\n" +
                  FormattableString.Invariant($"    return mix(waterBase, tint, wet * {Strength}.0 / 100.0);\n}}\n")
                : "    vec3 middle = 0.06 + dye * 0.88;\n" +
                  "    float level = clamp(0.2126 * waterBase.r + 0.7152 * waterBase.g + 0.0722 * waterBase.b, 0.0, 1.0);\n" +
                  "    float white = max(0.0, 2.0 * level - 1.0);\n" +
                  "    vec3 tint = 2.0 * (level - white) * middle + white;\n" +
                  FormattableString.Invariant($"    return waterBase + (tint - waterBase) * (wet * {Strength}.0 / 100.0);\n}}\n");
            return LagunaWater
                .Replace("float reach = sfWaterMask(uv)", "float wet = sfWaterMask(uv);\n    float reach = wet", StringComparison.Ordinal)
                .Replace("return mix(", "vec3 waterBase = mix(", StringComparison.Ordinal)
                .Replace("\n}\n",
                    FormattableString.Invariant($"\n    // Laguna tint {Hex} {Strength}\n") +
                    FormattableString.Invariant($"    vec3 dye = vec3({Colour.R}.0, {Colour.G}.0, {Colour.B}.0) / 255.0;\n") +
                    ramp,
                    StringComparison.Ordinal);
        }

        internal static bool ReadColour(string text, out Color colour)
        {
            colour = default;
            if (text.Length != 7 || text[0] != '#' ||
                text.AsSpan(1).IndexOfAnyExcept("0123456789ABCDEFabcdef") >= 0) return false;
            int value = int.Parse(text.AsSpan(1), NumberStyles.HexNumber, CultureInfo.InvariantCulture);
            colour = Color.FromRgb((byte)(value >> 16), (byte)(value >> 8), (byte)value);
            return true;
        }

        internal static bool Recognise(string source, out WaterTint tint)
        {
            tint = new(Color.FromRgb(40, 166, 184), 0);
            if (source == LagunaWater) return true;
            var match = Regex.Match(source, @"// Laguna tint (#[0-9A-F]{6}) ([0-9]{1,3})\n",
                RegexOptions.NonBacktracking);
            if (!match.Success || !ReadColour(match.Groups[1].Value, out var colour)) return false;
            int strength = int.Parse(match.Groups[2].Value, CultureInfo.InvariantCulture);
            if (strength is < 1 or > 100) return false;
            tint = new(colour, strength);
            return tint.Source() == source || tint.Source(true) == source;
        }
    }

    private sealed class WaterTintPanel
    {
        internal readonly Expander Section = new() { HorizontalContentAlignment = HorizontalAlignment.Stretch };
        internal readonly StackPanel Inputs = new();
        internal readonly TextBlock Title = AssetText(), Hint = AssetText(), Amount = AssetText(), Error = AssetText();
        internal readonly TextBox Hex = new()
        {
            MaxLength = 7, VerticalContentAlignment = VerticalAlignment.Center, MinHeight = 28, IsUndoEnabled = false
        };
        internal readonly Border Swatch = new() { Width = 36, CornerRadius = new CornerRadius(3), Margin = new Thickness(0, 0, 6, 0) };
        internal readonly Slider[] Channels = [Channel(255), Channel(255), Channel(255)];
        internal readonly Slider Strength = Channel(100);
        internal readonly Button Apply = ShaderAssetButton(), Reset = ShaderAssetButton();
        internal string? Source;
        internal bool Sync;

        private static Slider Channel(int maximum) => new()
        {
            Minimum = 0, Maximum = maximum, TickFrequency = 1, IsSnapToTickEnabled = true, MinHeight = 24,
            SmallChange = 1, LargeChange = maximum == 100 ? 10 : 16,
            AutoToolTipPlacement = System.Windows.Controls.Primitives.AutoToolTipPlacement.TopLeft
        };

        internal void ShowColour(Color colour)
        {
            Sync = true;
            try
            {
                Channels[0].Value = colour.R;
                Channels[1].Value = colour.G;
                Channels[2].Value = colour.B;
            }
            finally { Sync = false; }
            Swatch.Background = new SolidColorBrush(colour);
        }
    }

    private void BuildWaterTint(ShaderImageRow row, StackPanel body)
    {
        var ui = row.Tint = new WaterTintPanel();
        ui.Section.Header = ui.Title;
        ui.Section.Foreground = ShaderBrush("Text");
        ui.Title.Foreground = ShaderBrush("AccentHover");
        ui.Title.FontWeight = FontWeights.SemiBold;
        ui.Section.SizeChanged += (_, _) => ui.Title.MaxWidth = Math.Max(30, ui.Section.ActualWidth - 35);
        AutomationProperties.SetAutomationId(ui.Section, "ShaderWaterTint");
        var panel = new StackPanel { Margin = new Thickness(2, 0, 3, 5) };
        ui.Section.Content = panel;
        body.Children.Add(ui.Section);
        ui.Hint.Foreground = ShaderBrush("Muted");
        panel.Children.Add(ui.Hint);
        panel.Children.Add(ui.Inputs);
        var line = new DockPanel { Margin = new Thickness(0, 4, 0, 3) };
        line.Children.Add(ui.Swatch);
        line.Children.Add(ui.Hex);
        ui.Inputs.Children.Add(line);
        ui.Hex.ToolTip = T("Waterkleur · #RRGGBB", "Water colour · #RRGGBB");
        AutomationProperties.SetName(ui.Hex, (string)ui.Hex.ToolTip);
        AutomationProperties.SetAutomationId(ui.Hex, "ShaderWaterHex");
        ui.Error.Text = T("Gebruik 0–9 en A–F, bijvoorbeeld #28A6B8.", "Use six hex digits after #, such as #28A6B8.");
        ui.Error.Foreground = ShaderBrush("Warning");
        AutomationProperties.SetLiveSetting(ui.Error, AutomationLiveSetting.Polite);
        ui.Inputs.Children.Add(ui.Error);
        string[] labels = [T("Rood", "Red"), T("Groen", "Green"), T("Blauw", "Blue")];
        for (int i = 0; i < 3; i++)
        {
            var bar = ui.Channels[i];
            var band = new DockPanel();
            band.Children.Add(new TextBlock { Text = "RGB"[i].ToString(), Width = 24, VerticalAlignment = VerticalAlignment.Center });
            band.Children.Add(bar);
            ui.Inputs.Children.Add(band);
            AutomationProperties.SetName(bar, labels[i]);
            AutomationProperties.SetAutomationId(bar, "ShaderWater" + "RGB"[i]);
            bar.ValueChanged += (_, _) =>
            {
                if (ui.Sync) return;
                var colour = Color.FromRgb((byte)ui.Channels[0].Value, (byte)ui.Channels[1].Value, (byte)ui.Channels[2].Value);
                ui.Hex.Text = new WaterTint(colour, 0).Hex;
            };
        }
        ui.Inputs.Children.Add(ui.Amount);
        ui.Inputs.Children.Add(ui.Strength);
        AutomationProperties.SetName(ui.Strength, T("Kleursterkte", "Tint strength"));
        AutomationProperties.SetAutomationId(ui.Strength, "ShaderWaterStrength");
        var actions = new System.Windows.Controls.Primitives.UniformGrid { Columns = 2 };
        AssetLabel(ui.Apply, T("Toepassen", "Apply"));
        AssetLabel(ui.Reset, T("Origineel", "Original"));
        AutomationProperties.SetAutomationId(ui.Apply, "ShaderWaterApply");
        AutomationProperties.SetAutomationId(ui.Reset, "ShaderWaterReset");
        actions.Children.Add(ui.Apply);
        actions.Children.Add(ui.Reset);
        ui.Inputs.Children.Add(actions);
        ui.Strength.ValueChanged += (_, _) => UpdateWaterTint(ui);
        ui.Hex.TextChanged += (_, _) => UpdateWaterTint(ui);
        ui.Apply.Click += (_, _) => Try(() => ApplyWaterTint(row, false));
        ui.Reset.Click += (_, _) => Try(() => ApplyWaterTint(row, true));
    }

    private void UpdateWaterTint(WaterTintPanel ui)
    {
        int amount = (int)ui.Strength.Value;
        ui.Amount.Text = T($"Kleursterkte · {amount}%", $"Tint strength · {amount}%");
        bool valid = WaterTint.ReadColour(ui.Hex.Text, out var colour);
        if (valid) ui.ShowColour(colour);
        ui.Error.Visibility = valid ? Visibility.Collapsed : Visibility.Visible;
        ui.Apply.IsEnabled = valid && new WaterTint(colour, amount).Source() != ui.Source;
        ui.Reset.IsEnabled = ui.Source != LagunaWater;
    }

    private static bool WaterTintLinked(ProjectArchive p, JsonObject pipe)
    {
        if (!PassIds(pipe).Contains("look")) return false;
        string code = ShaderCodeOnly(p.ReadText(GuestShaders.Fragment));
        return code.Contains("#include \"lib/water.glsl\"", StringComparison.Ordinal) &&
               Regex.IsMatch(code, @"\bstudioWater\s*\(", RegexOptions.NonBacktracking);
    }

    private void RefreshWaterTint(WaterTintPanel ui, ProjectArchive p, JsonObject pipe, string? source)
    {
        ui.Section.Visibility = source == null ? Visibility.Collapsed : Visibility.Visible;
        ui.Title.Text = T("Waterkleur", "Water colour");
        bool recognised = WaterTint.Recognise(source ?? "", out var saved);
        bool linked = recognised && WaterTintLinked(p, pipe);
        ui.Inputs.Visibility = linked ? Visibility.Visible : Visibility.Collapsed;
        if (linked && saved.Strength > 0) ui.Title.Text += $" · {saved.Hex} · {saved.Strength}%";
        AutomationProperties.SetName(ui.Section, ui.Title.Text);
        ui.Hint.Text = !recognised
            ? T("Deze kleurkiezer werkt met de originele Laguna-module. Je eigen watercode blijft behouden. Kies GLSL bewerken om die aan te passen.",
                "This picker uses the original Laguna module. Your water code is preserved. Choose Edit GLSL to change it.")
            : !linked
            ? T("Schakel de GLSL-stijl in en roep studioWater aan in post.frag.", "Enable the GLSL look and call studioWater in post.frag.")
            : T("Kleurt alle herkende waterlagen, ook watervallen. Kies Toepassen en test met F5.",
                "Tints all detected water, including waterfalls. Choose Apply and test with F5.");
        if (source == ui.Source) return;
        ui.Source = source;
        if (!recognised) return;
        ui.Hex.Text = saved.Hex;
        ui.Strength.Value = saved.Strength == 0 ? 50 : saved.Strength;
        UpdateWaterTint(ui);
    }

    private void ApplyWaterTint(ShaderImageRow row, bool reset) =>
        ChangeShader((GuestShaders.Pipeline, PrepareWaterTint(row, reset)));

    private string PrepareWaterTint(ShaderImageRow row, bool reset)
    {
        if (!CanEditShaderAssets || row.Reading != null || project is not { } p || row.Tint is not { } ui ||
            shaderAssets?.Rows.GetValueOrDefault(GuestShaderImages.Water) != row)
            throw new InvalidOperationException(T("Wacht tot de lopende bewerking klaar is.", "Wait for the current operation to finish."));
        string before = p.ReadText(GuestShaders.Pipeline);
        var pipe = GuestShaderPipeline.Parse(before);
        using var doc = JsonDocument.Parse(before);
        bool validColour = WaterTint.ReadColour(ui.Hex.Text, out var colour);
        if (!doc.RootElement.TryGetProperty("libraries", out var libs) || !libs.TryGetProperty(row.Module.Key, out var module) ||
            !WaterTintLinked(p, pipe) || module.GetString() != ui.Source ||
            !WaterTint.Recognise(ui.Source ?? "", out _) || (!reset && !validColour))
            throw new InvalidDataException(T("Controleer de watermodule en de kleur.", "Check the water module and colour."));
        string source = reset ? LagunaWater : new WaterTint(colour, (int)ui.Strength.Value).Source();
        // Keep the rest of the pipeline byte-for-byte, including compact projects.
        string raw = module.GetRawText();
        var encoding = raw.Contains(@"\u002B", StringComparison.Ordinal)
            ? null : new JsonSerializerOptions { Encoder = JavaScriptEncoder.UnsafeRelaxedJsonEscaping };
        int offset = before.IndexOf(raw, StringComparison.Ordinal);
        if (offset < 0 || offset != before.LastIndexOf(raw, StringComparison.Ordinal) ||
            raw != JsonSerializer.Serialize(ui.Source, encoding))
            throw new InvalidDataException(T("Onbekende JSON-opmaak. Gebruik GLSL bewerken.", "Unrecognised JSON formatting. Use Edit GLSL."));
        string text = before.Remove(offset, raw.Length).Insert(offset, JsonSerializer.Serialize(source, encoding));
        var candidate = p.Snapshot();
        bool bom = p.Entries[GuestShaders.Pipeline].AsSpan().StartsWith(Encoding.UTF8.Preamble);
        candidate.SetText(GuestShaders.Pipeline, bom ? "\uFEFF" + text : text);
        _ = GuestShaders.SectionBytes(candidate);
        return text;
    }
}
