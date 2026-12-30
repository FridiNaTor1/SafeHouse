using System.IO;
using System.Text.Json.Nodes;
using System.Windows;
using System.Windows.Automation;

namespace SlySdk.Native;

public partial class ShaderFramePreview
{
    private sealed record Pipeline(string[] Passes, string Technique, string Debug,
        Dictionary<string,double> Params, string? Lut = null)
    {
        internal bool Bloom => Passes.Contains("bloom");
        internal bool Dormant(string id) => PreviewSchema.Dormant(id, Technique);

        internal static Pipeline Read(string raw)
        {
            var parsed = GuestShaderPipeline.Parse(raw);
            return new(parsed["passes"]!.AsArray().Select(p => p!.GetValue<string>()).ToArray(),
                parsed["technique"]!.GetValue<string>(),
                parsed["debug"]?.GetValue<string>() ?? "final", GuestShaderPipeline.Values(parsed),
                parsed["lut"]?.GetValue<string>());
        }
    }

    private static readonly string[] BloomSteps =
        ["threshold", "downsample", "quarter", "x2", "blur", "x4", "wide", "upsample", "final"];

    private static class PreviewSchema
    {
        internal static readonly JsonObject Catalog = GuestShaderPipeline.Schema;
        private sealed record Step(string En, string Nl, string? Preview, string[] Requires);
        private static readonly Dictionary<string, Step> Steps = Catalog["passes"]!.AsArray().Select(n => n!.AsObject())
            .ToDictionary(n => n["id"]!.GetValue<string>(),
                n => new Step(n["en"]!.GetValue<string>(), n["nl"]!.GetValue<string>(), n["preview"]?.GetValue<string>(),
                    n["requires"]!.AsArray().Select(key => key!.GetValue<string>()).ToArray()),
                StringComparer.Ordinal);
        private static readonly Dictionary<string,string> Producers = Catalog["debugPasses"]?.AsObject()
            .ToDictionary(pair => pair.Key, pair => pair.Value!.GetValue<string>(), StringComparer.Ordinal) ?? [];

        // Metadata may narrow local support. Adding a generated pass never registers a CPU implementation.
        internal static bool Supports(string id) =>
            id is ("look" or "bloom" or "grade" or "lens") && Steps.TryGetValue(id, out var step) &&
            step.Preview is (null or "colour");

        internal static bool Dormant(string id, string technique) =>
            Steps.TryGetValue(id, out var step) &&
            (technique == "raster" && step.Requires.Contains("depth") ||
             technique is not ("hybrid" or "software") && step.Requires.Contains("world.bvh"));

        internal static string? Producer(string id) =>
            Producers.GetValueOrDefault(id) ??
            (id != "final" && BloomSteps.Contains(id) ? "bloom" : null);

        internal static string Title(string id, bool dutch) => Steps.TryGetValue(id, out var step)
            ? (dutch ? step.Nl : step.En) : id;
    }

    private sealed record BufferView(Pipeline Pipeline, string Buffer)
    {
        internal string? MissingPass => PreviewSchema.Producer(Buffer) is { } id && !Pipeline.Passes.Contains(id)
            ? id : null;

        // Inspect only the requested prefix. A bloom step before lights can still be checked,
        // whereas the same step after lights requires the native inputs.
        internal bool GlowBuffer => Buffer != "final" && BloomSteps.Contains(Buffer);
        internal bool Unsupported => Operations == null;
        internal string[]? Operations
        {
            get
            {
                if (MissingPass != null) return null;
                if (Buffer == "scene") return [];
                string target = GlowBuffer ? "bloom" : Buffer;
                var sequence = new List<string>();
                foreach (string pass in Pipeline.Passes)
                {
                    if (Pipeline.Dormant(pass)) continue;
                    if (!PreviewSchema.Supports(pass)) return null;
                    if (pass != "bloom" || GlowBuffer || Pipeline.Params["amount"] != 0)
                        sequence.Add(pass);
                    if (pass == target) return sequence.ToArray();
                }
                return Buffer == "final" ? sequence.ToArray() : null;
            }
        }
    }

    private sealed record Choice(string Id, string Title);
    private Pipeline? pipeline;
    private bool settingBuffers;
    private bool bufferLanguage;

    private BufferView? SelectedBuffer() => pipeline == null ? null :
        new(pipeline, BufferPicker.SelectedValue as string ?? pipeline.Debug);

    private void ConfigureBuffers(string? raw)
    {
        var old = SelectedBuffer();
        try { pipeline = raw == null ? null : Pipeline.Read(raw); }
        catch (InvalidDataException) { pipeline = null; }
        if (pipeline == null)
        {
            BufferBar.Visibility = Visibility.Collapsed;
            return;
        }
        // Updating a slider must not rebind the picker or measure all the labels again.
        bool sameSelection = old != null && old.Pipeline.Debug == pipeline.Debug &&
            old.Pipeline.Passes.SequenceEqual(pipeline.Passes);
        if (sameSelection && bufferLanguage == dutch) return;
        bufferLanguage = dutch;
        var schema = PreviewSchema.Catalog;
        string language = dutch ? "nl" : "en";
        var labels = schema["debug"]!.AsArray().Concat(schema["passes"]!.AsArray())
            .GroupBy(n => n!["id"]!.GetValue<string>())
            .ToDictionary(g => g.Key, g => g.First()![language]!.GetValue<string>());
        labels["downsample"] = T("Verkleind · ½", "Downsample · ½");
        labels["quarter"] = T("Verkleind · ¼", "Downsample · ¼");
        labels["x2"] = T("Horizontaal · ½", "Horizontal blur · ½");
        labels["x4"] = T("Horizontaal · ¼", "Horizontal blur · ¼");
        labels["upsample"] = T("Gecombineerde gloed", "Combined glow");
        var ids = new List<string> { "scene" };
        foreach (var pass in pipeline.Passes)
        {
            if (!PreviewSchema.Supports(pass)) continue;
            if (pass == "bloom")
            {
                ids.AddRange(BloomSteps[..^1]);
                if (!pipeline.Passes.SkipWhile(p => p != "bloom").Skip(1).Any(PreviewSchema.Supports)) continue;
            }
            ids.Add(pass);
        }
        ids.Add("final");
        if (!ids.Contains(pipeline.Debug)) ids.Add(pipeline.Debug);
        // Keep inspecting the same step across parameter edits. Changing the project debug
        // target or pass order deliberately switches back to the project's selected view.
        string selected = sameSelection && old != null && ids.Contains(old.Buffer) ? old.Buffer : pipeline.Debug;
        settingBuffers = true;
        try
        {
            BufferLabel.Text = "Buffer";
            AutomationProperties.SetLabeledBy(BufferPicker, BufferLabel);
            var choices = ids.Select(id => new Choice(id, labels[id])).ToArray();
            var measure = new System.Windows.Controls.TextBlock
            {
                FontFamily = BufferPicker.FontFamily, FontSize = BufferPicker.FontSize, FontWeight = BufferPicker.FontWeight
            };
            double width = 162;
            foreach (var choice in choices)
            {
                measure.Text = choice.Title;
                measure.Measure(new Size(double.PositiveInfinity, double.PositiveInfinity));
                width = Math.Max(width, Math.Ceiling(measure.DesiredSize.Width)+39);
            }
            BufferPicker.Width = Math.Min(width, 244);
            BufferPicker.ItemsSource = choices;
            BufferPicker.SelectedValue = selected;
            BufferPicker.ToolTip = T("Bekijk een lokale tussenstap. De projectinstelling blijft behouden.",
                "Inspect a local step without changing the project's debug output.");
            BufferBar.Visibility = Visibility.Visible;
        }
        finally { settingBuffers = false; }
    }

    private bool CanShow(BufferView? view)
    {
        if (view == null)
        {
            Status(output == null
                ? T("Ongeldige pipeline.json · alleen bronbeeld.", "Invalid pipeline.json · input only.")
                : T("Ongeldige pipeline.json · vorig resultaat.", "Invalid pipeline.json · previous result."), true);
            return false;
        }
        if (!view.Unsupported) return true;
        output = null;
        Cut();
        Inspect();
        DrawHistogram(inputHistogram);
        TimeControls.Visibility = Visibility.Collapsed;
        if (view.MissingPass is { } id)
        {
            string title = PreviewSchema.Title(id, dutch);
            Status(T($"Bronbeeld · schakel ‘{title}’ in voor deze buffer.",
                $"Input only · enable ‘{title}’ for this buffer."), true);
        }
        else if (view.Pipeline.Passes.Any(pass => pass != "lights" && !PreviewSchema.Supports(pass)))
            Status(T("Bronbeeld · deze stap is lokaal niet beschikbaar. Test met F5 in een v2-speler.",
                "Input only · this step is unavailable locally. Test with F5 in a v2 player."), true);
        else
            Status(T("Bronbeeld · diepte en lichtdata ontbreken. Test met F5 in een v2-speler.",
                "Input only · no depth or light data. Test with F5 in a v2 player."), true);
        return false;
    }

    private void ReportBuffer(BufferView view, double intensity)
    {
        string mode = view.Buffer == "final" ? $"{intensity:P0}" : T("tussenbeeld", "inspection");
        var status = $"CPU · v2 · {mode} · " + T("alleen kleur", "colour only");
        string[] inactive = view.Pipeline.Passes.Where(view.Pipeline.Dormant)
            .Select(id => PreviewSchema.Title(id, dutch)).ToArray();
        if (inactive.Length != 0)
            status += T(" · inactief in deze modus · ", " · inactive in this mode · ") + string.Join(", ",inactive);
        if (view.Pipeline.Passes.Any(id => !view.Pipeline.Dormant(id) && !PreviewSchema.Supports(id)))
            status += T(" · spelstappen via F5", " · test game passes with F5");
        Status(status);
    }
}
