using System.IO;
using System.Text.Json;
using System.Text.Json.Nodes;
using System.Windows;
using System.Windows.Threading;

namespace SlySdk.Native;

public partial class MainWindow
{
    private static string ShadowFixture(bool geometry = true, double contactStrength = .6) =>
        JsonSerializer.Serialize(new
        {
            requested = 64, capacity = 32, collected = 6, eligible = 6, culled = 1,
            submitted = 5, overflow = 0, maxTile = 5, shaded = (int?)null, shadowed = (int?)null,
            contact = contactStrength > 0 ? 4 : 0, fallback = "quality", tiles = Enumerable.Repeat(5, 144).ToArray(),
            lights = Enumerable.Range(0, 5).Select(i => new[] { 10 + i, 50, 25, 30, 350 }).ToArray(),
            lampShadows = new { version = 1, slots = new[] { 4, 0, 3, 2 }, geometry,
                strength = .8, sourceRadiusCm = 12, contactStrength, consumer = geometry ? "local" : "sfIrradiance" }
        });

    // A shadow candidate is independent of both a contact fallback and a measured contribution.
    private static void SmokeShadowReports()
    {
        static ShaderLightSnapshot? Read(string body) => ShaderLightSnapshot.Read(ShaderLightSnapshot.Prefix + body);
        string sample = ShadowFixture();
        if (Read(sample) is not { Shadowed: null, Shadows: { Geometry: true, Slots: [4, 0, 3, 2] } } ||
            Read(ShadowFixture(false)) is not { Shadows: { Geometry: false, Contact: true, Consumer: "sfIrradiance" } } ||
            Read(ShadowFixture(true, 0)) is not { Contact: 0, Shadows.Contact: false } ||
            Read(sample.Replace(@"""geometry"":true", @"""geometry"":true,""geometry"":false")) != null)
            throw new InvalidDataException("Shadow selection or duplicate field handling.");
        foreach (var (key, value) in new (string, string)[] {
            ("version", "2"), ("slots", "[4,4,0,1]"), ("slots", "[0,1,2,3,4]"), ("slots", "[5,0,1,2]"),
            ("slots", "[-1,0,1,2]"), ("geometry", "1"), ("consumer", "\"other\""), ("consumer", "\"sfIrradiance\""),
            ("strength", "0"), ("strength", "1.01"), ("contactStrength", "-1"), ("sourceRadiusCm", "101")
        })
        {
            var bad = JsonNode.Parse(sample)!.AsObject();
            bad["lampShadows"]![key] = JsonNode.Parse(value);
            if (Read(bad.ToJsonString()) != null) throw new InvalidDataException("Shadow validation · " + key);
        }
        foreach (string key in new[] { "submitted", "contact", "shadowed" })
        {
            var bad = JsonNode.Parse(sample)!.AsObject();
            bad[key] = key == "submitted" ? 6 : 0;
            if (Read(bad.ToJsonString()) != null) throw new InvalidDataException("Report mismatch · " + key);
        }
        var empty = JsonNode.Parse(sample)!.AsObject();
        empty["contact"] = 0;
        empty["lampShadows"]!["slots"] = new JsonArray();
        if (Read(empty.ToJsonString()) is not { Shadows.Slots.Length: 0 }) throw new InvalidDataException("Empty slots.");
        empty.Remove("lampShadows");
        if (Read(empty.ToJsonString()) is not { Shadowed: null, Shadows: null }) throw new InvalidDataException("Unknown shadows.");

        static bool Pinned(string body)
        {
            using var json = JsonDocument.Parse(body);
            try { return ShaderLampShadows.Read(json.RootElement, 5, capture: true) != null; }
            catch (FormatException) { return false; }
        }
        var frame = JsonNode.Parse(sample)!.AsObject();
        frame["lampShadows"]!["sha256"] = new string('z', 64);
        if (Pinned(sample) || Pinned(frame.ToJsonString())) throw new InvalidDataException("Missing or invalid shadow digest.");
        frame["lampShadows"]!["sha256"] = new string('a', 64);
        if (!Pinned(frame.ToJsonString())) throw new InvalidDataException("Pinned shadow digest.");
    }

    // Offline only. Optional inputs are the three synthetic raw reports from the renderer tests.
    private async Task SmokeShaderShadows(string output, string[] paths)
    {
        if (!IsSmokeTest() || paths.Length is not (0 or 3)) throw new InvalidOperationException();
        output = Path.GetFullPath(output);
        SmokeLightRecords();
        static string Load(string path)
        {
            var file = new FileInfo(path);
            if (!file.Exists || file.Length is < 1 or > 256 * 1024) throw new InvalidDataException("Fixture size.");
            return File.ReadAllText(file.FullName);
        }
        if (paths.Length == 3)
        {
            using var frame = JsonDocument.Parse(Load(paths[2]));
            var root = frame.RootElement;
            int count = root.GetProperty("submitted").GetInt32();
            var plan = ShaderLampShadows.Read(root, count, capture: true);
            if (plan is not { Geometry: true, Slots: [127, 0, 63, 24] } || count != 128)
                throw new InvalidDataException("Pinned renderer sample.");
        }
        var starter = GuestShaders.Starter("Luna Notte", "SlyForge");
        starter.SetText(GuestShaders.Pipeline, GuestShaderPipeline.Defaults);
        Open(GuestWorkspace.CreateRecovered(starter, Path.Combine(output, "lamp-project", "Studio.slyn")));
        OpenPipelineSource(PipelineFile, new RoutedEventArgs());
        shaderView = ShaderView.Code;
        LayoutShaderView(true);
        PipelinePanel.IsExpanded = false;
        foreach (var language in new[] { "en", "nl" })
        {
            bool nl = language == "nl";
            Run("language-" + language);
            FontSize = nl ? 16 : 13;
            Width = nl ? MinWidth : 1440;
            Height = nl ? MinHeight : 910;
            for (int i = 0; i < 2; i++)
            {
                string body = paths.Length == 0 ? ShadowFixture(i == 0) : Load(paths[i]);
                var sample = ShaderLightSnapshot.Read(ShaderLightSnapshot.Prefix + body)
                    ?? throw new InvalidDataException("Raw shadow fixture.");
                if (sample.Shadows is not { Slots.Length: 4 } plan || plan.Geometry != (i == 0) ||
                    sample.Shadowed != null || !plan.Contact) throw new InvalidDataException("Shadow selection.");
                ShaderLights.Begin(false);
                ShaderLights.Receive(sample, replay: true);
                ShaderLights.Section.IsExpanded = true;
                await Dispatcher.Yield(DispatcherPriority.ApplicationIdle);
                ShaderLights.Lamp.SelectedIndex = plan.Slots[0];
                ShaderLights.Report.Text = nl ? "Synthetische testgegevens" : "Synthetic test data";
                ShaderLights.TileCaption.BringIntoView();
                UpdateLayout();
                var text = ShaderLights.ShadowPlan;
                // DesiredSize includes the outside margin. ActualHeight excludes it.
                var expected = text.DesiredSize.Height - text.Margin.Top - text.Margin.Bottom;
                if (!text.IsVisible || text.ActualWidth < 100 || text.ActualHeight + 1 < expected ||
                    !ShaderLights.ShadowCount.Text.Contains(nl ? "onbekend" : "unknown") ||
                    !text.Text.Contains("4/4") || !text.Text.Contains(plan.Fallback(nl)) ||
                    !ShaderLights.LampDetails.Text.Contains(nl ? "rang 1" : "rank 1"))
                    throw new InvalidDataException($"Missing WPF shadow diagnostics ({language}, {plan.Consumer}, visible={text.IsVisible}, " +
                        $"width={text.ActualWidth}, height={text.ActualHeight}/{expected}, " +
                        $"{ShaderLights.ShadowCount.Text}, {text.Text}, {ShaderLights.LampDetails.Text}).");
                CaptureValueForm(this, output, $"lamp-shadows-{language}-{plan.Consumer}.png");
                ShaderLights.Lamp.SelectedIndex = Enumerable.Range(0, sample.Lamps.Length).First(j => !plan.Slots.Contains(j));
                if (!ShaderLights.LampDetails.Text.Contains(nl ? "Buiten" : "Outside"))
                    throw new InvalidDataException("Stale lamp selection.");
                int retained = ShaderLights.Lamp.SelectedIndex;
                ShaderLights.Begin(false);
                ShaderLights.Receive(sample, replay: true);
                if (ShaderLights.Lamp.SelectedIndex != retained ||
                    !ShaderLights.LampDetails.Text.Contains(nl ? "Buiten" : "Outside"))
                    throw new InvalidDataException("Lost lamp selection on the next sample.");
                ShaderLights.Receive(null);
                if (ShaderLights.Measurements.IsVisible) throw new InvalidDataException("Stale lamp data.");
            }
        }
        File.WriteAllText(Path.Combine(output, "lamp-shadow-checks.txt"),
            $"Synthetic · {paths.Length} external fixtures · EN and NL · geometry, contact fallback, unmeasured shadow count.");
    }
}
