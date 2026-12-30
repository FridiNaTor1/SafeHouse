using System.Text.Json.Nodes;
using System.Windows;
using System.Windows.Automation;
using System.Windows.Controls;
using System.Windows.Controls.Primitives;
using System.Windows.Media;
using System.Windows.Media.Imaging;

namespace SlySdk.Native;

public partial class ShaderFramePreview
{
    // Use the same allow-listed CPU kernels as the colour inspector, on a
    // small colour chart. No preview control, game image or GLSL interpreter.
    internal static (BitmapSource Input, BitmapSource Output, string Name)? AiColourChart(
        ProjectArchive snapshot, bool lookOnly, bool dutch)
    {
        var files = GuestShaders.Read(snapshot);
        double intensity = ShaderStrength.Read(snapshot.ReadText(GuestWorkspace.Manifest))?.Value ?? 1;
        string? raw = lookOnly ? null : files.GetValueOrDefault(GuestShaders.Pipeline[4..]);
        var source = new SourceText(files[GuestShaders.Vertex[4..]], files[GuestShaders.Common[4..]],
            files[GuestShaders.Fragment[4..]], intensity, raw);
        var pipeline = raw == null ? null : Pipeline.Read(raw);
        if (pipeline != null && pipeline.Debug != "final") return null;
        var view = pipeline == null ? null : new BufferView(pipeline, pipeline.Debug);
        if (view?.Unsupported == true) return null;

        const int width = 216, height = 48;
        ReadOnlySpan<int> colours = [0x424761, 0x7B82DE, 0x57ACD7, 0x61C595, 0xF5D17A,
            0xE3845A, 0xC3567A, 0xB093D6, 0xFFFFFF];
        byte[] pixels = new byte[width*height*4];
        for (int y = 0, i = 0; y < height; ++y)
        for (int x = 0; x < width; ++x, i += 4)
        {
            int c = colours[x*colours.Length/width];
            double t = 1 - y/(height-1d);
            for (int channel = 0; channel < 3; channel++)
            {
                int value = (c >> (channel*8)) & 255;
                pixels[i+channel] = (byte)Math.Round(t < .75 ? value*t/.75 : value+(255-value)*(t-.75)*4);
            }
            pixels[i+3] = 255;
        }
        var chart = new Frame(Origin.Picture, Bitmap(width, height, pixels), pixels, null);
        var result = Process(source, chart, 0, CancellationToken.None, view);
        if (result == null) return null;
        string title = result.Look is { } look ? (dutch ? look.Nl : look.En) : PreviewSchema.Title(result.Stage, dutch);
        return (chart.Image, result.Image, $"{title} · {intensity*100:0.#}%");
    }
}

internal sealed partial class StudioAiCanvas
{
    private Page? ShaderPage(ProjectArchive snapshot, string operation)
    {
        if (!GuestShaders.Present(snapshot)) return null;
        if (operation is "shader.look" or "shader.pipeline")
        {
            bool look = operation == "shader.look";
            if (ShaderFramePreview.AiColourChart(snapshot, look, dutch) is { } chart)
            {
                string heading = look ? T("Kleurprofiel", "Colour profile") : T("Kleurtest", "Colour test");
                return new Page(heading, chart.Name, () =>
                {
                    var chartRows = new UniformGrid { Rows = 2 };
                    void Strip(string label, BitmapSource image)
                    {
                        var row = new DockPanel { Margin = new(0,3,0,3) };
                        var caption = Label(label);
                        caption.Width = 65;
                        row.Children.Add(caption);
                        var raster = new Image { Source = image, Stretch = Stretch.Fill };
                        AutomationProperties.SetName(raster, label);
                        row.Children.Add(raster);
                        chartRows.Children.Add(row);
                    }
                    Strip(T("Testkaart", "Chart"), chart.Input);
                    Strip(look ? T("Profiel", "Profile") : T("Uitvoer", "Output"), chart.Output);
                    return chartRows;
                });
            }
        }

        // A native pass needs actual engine inputs. Present the authored
        // settings or light positions rather than guessing their appearance.
        if (!snapshot.Entries.TryGetValue(GuestShaders.Pipeline, out var bytes)) return null;
        var p = GuestShaderPipeline.Parse(GuestShaders.ReadStage(GuestShaders.Pipeline, bytes));
        if (operation is "shader.point" or "shader.removePoint")
        {
            var points = p["points"]?.AsArray() ?? new JsonArray();
            if (points.Count == 0) return null;
            return new Page(T("Puntlichten", "Point lights"), $"{points.Count} · XYZ (cm)", () =>
            {
                var rows = new StackPanel();
                foreach (var item in points)
                {
                    var point = ShaderPointEditor.Point.Read(item!.AsArray().Select(v => v!.GetValue<int>()).ToArray());
                    string world = T($"Wereld {point.World}", $"World {point.World}");
                    var row = new DockPanel { Margin = new(1,3,2,4) };
                    row.Children.Add(new Border
                    {
                        Width = 16, Height = 16, Margin = new(1,0,10,0), CornerRadius = new(8),
                        Background = point.Tint, BorderBrush = Ink(0xBAC9E1), BorderThickness = new(1),
                        ToolTip = $"#{point.Red:X2}{point.Green:X2}{point.Blue:X2}"
                    });
                    var text = Label($"#{point.Id} · {world} · {point.X}, {point.Y}, {point.Z}\n" +
                        T($"Straal {point.Radius} cm · vermogen {point.Power}%", $"Radius {point.Radius} cm · power {point.Power}%"));
                    text.TextWrapping = TextWrapping.Wrap;
                    row.Children.Add(text);
                    rows.Children.Add(row);
                }
                return Scroll(rows);
            });
        }
        string technique = p["technique"]!.GetValue<string>();
        string debug = p["debug"]?.GetValue<string>() ?? "final";
        return new Page(T("Shaderstappen", "Shader passes"), $"{technique} · {debug}", () =>
        {
            var schema = GuestShaderPipeline.Schema;
            var rows = new StackPanel();
            void Setting(string section, string id, string value)
            {
                var spec = schema[section]!.AsArray().FirstOrDefault(n => n!["id"]!.GetValue<string>() == id);
                string name = spec?[dutch ? "nl" : "en"]?.GetValue<string>() ?? id;
                var text = Label($"{name} · {value}");
                text.Margin = new(1,3,1,3);
                text.TextWrapping = TextWrapping.Wrap;
                rows.Children.Add(text);
            }
            int n = 0;
            foreach (var pass in p["passes"]!.AsArray()) Setting("passes", pass!.GetValue<string>(), $"#{++n}");
            foreach (var (key, value) in p["params"]!.AsObject()) Setting("params", key, value!.ToString());
            return Scroll(rows);
        });
    }

    private static ScrollViewer Scroll(FrameworkElement child) => new()
    {
        Content = child, HorizontalScrollBarVisibility = ScrollBarVisibility.Disabled,
        VerticalScrollBarVisibility = ScrollBarVisibility.Auto
    };
}
