using System.Text.Json;
using System.Windows.Input;
using System.Windows.Media.Imaging;

namespace SlySdk.Native;

public partial class ShaderFramePreview
{
    // Explicit, separate smoke route. The normal Studio and F5 smoke tests never press this button.
    internal async Task VerifyCaptureAsync(string expectedRegion)
    {
        RefreshGameSource();
        if (IsCapturing || !IsVisible || !GameFrame.IsVisible || !GameFrame.IsEnabled ||
            target == null || SourceActions.Children[0] != GameFrame ||
            !GameAction.Text.Contains(LevelName(target.World.Code), StringComparison.Ordinal))
            throw new InvalidOperationException("The capture button is unavailable.");
        var old = input;
        GameFrame.RaiseEvent(new System.Windows.RoutedEventArgs(System.Windows.Controls.Button.ClickEvent));
        using var limit = new CancellationTokenSource(TimeSpan.FromSeconds(95));
        try
        {
            while (IsCapturing) await Task.Delay(50, limit.Token);
            await Pending.WaitAsync(limit.Token);
        }
        catch (OperationCanceledException) when (limit.IsCancellationRequested)
        {
            capture?.Cancel();
            throw new TimeoutException("Timed out capturing a SafeHouse reference.");
        }
        if (input == old || input is not { Origin: Origin.World, Width: 1200, Height: 720 } ||
            input.Level?.Region != expectedRegion || input.Level != target ||
            Before.Source != input.Image || !IsCurrent || !GameFrame.IsEnabled || !LocalImage.IsEnabled ||
            !SourceLabel.Text.Contains(LevelName(target.World.Code), StringComparison.Ordinal) ||
            !SourceLabel.Text.Contains(target.World.Code, StringComparison.Ordinal) ||
            !SourceLabel.Text.Contains(target.Edition, StringComparison.Ordinal) ||
            !ExportFrame.IsEnabled || !ExportResult.IsEnabled || !ClearFrames.IsVisible)
            throw new InvalidOperationException("SafeHouse reference capture failed. " + Notice.Text + " " + ResultLabel.Text);

        // Verify cache isolation and explicit restore with Busy set to forbid a second player.
        var savedSource = GameSource!;
        var selected = savedSource();
        var captured = input;
        var game = selected.Game!;
        var world = target.World;
        var id = target;
        var foreign = game with { ManifestPath = game.ManifestPath + ".other" };
        try
        {
            GameSource = () => (foreign, world, true);
            RefreshGameSource();
            if (IsCapturing || CachedFrame() != null || input?.Origin != Origin.Quay)
                throw new InvalidOperationException("A capture crossed installations.");
            GameSource = () => (game, world, true);
            RefreshGameSource();
            if (input != captured || target != id || !restored || IsCapturing)
                throw new InvalidOperationException("The selected level was not restored.");
            Quay.RaiseEvent(new System.Windows.RoutedEventArgs(System.Windows.Controls.Button.ClickEvent));
            if (input?.Origin != Origin.Quay || CachedFrame() != captured || !GameFrame.IsEnabled)
                throw new InvalidOperationException("The sample lost the session capture.");
            GameFrame.RaiseEvent(new System.Windows.RoutedEventArgs(System.Windows.Controls.Button.ClickEvent));
            await Pending.WaitAsync(limit.Token);
            if (IsCapturing || input != captured || !restored || !IsCurrent || ExportImage(false) != captured.Image ||
                ExportImage(true) != output?.Image || ExportImage(false) == ExportImage(true))
                throw new InvalidOperationException("The explicit frame restore or export selection failed.");
        }
        finally
        {
            GameSource = savedSource;
            RefreshGameSource();
        }
    }

    // Invoked only by the desktop Shader Studio smoke route. Export only the synthetic test raster.
    internal async Task VerifyReferenceAsync(string? evidenceFolder = null)
    {
        static void Check(bool success, string detail)
        {
            if (!success) throw new InvalidOperationException("Shader reference: " + detail);
        }

        await Pending;
        if (!IsVisible || !IsLoaded || input == null || sources == null || rendering != null)
            throw new InvalidOperationException("Shader reference is not visible or its sample is unavailable.");
        var saved = input;
        var text = sources;
        var priorSplit = Divider.Value;
        var priorDiff = Difference.IsChecked;
        var priorZoom = ActualSize.IsChecked;
        var priorTime = PinnedTime.Value;

        const int w = 41, h = 29;
        var pixels = new byte[w * h * 4];
        for (int y = 0, i = 0; y < h; y++)
        for (int x = 0; x < w; x++, i += 4)
        {
            int grain = (x + 3 * y) % 7 == 1 ? 12 : 0;
            pixels[i] = (byte)((3 * x + 4 * y + grain) % 244);
            pixels[i+1] = (byte)((6 * x + 2 * y + grain) % 244);
            pixels[i+2] = (byte)((5 * x + 3 * y + grain) % 244);
            if ((x == 9 || x == 27) && (y == 3 || y == 7 || y == 21))
                pixels[i] = pixels[i+1] = pixels[i+2] = 255;
            pixels[i+3] = (byte)((x + 7 * y) % 256);
        }
        var png = new PngBitmapEncoder();
        png.Frames.Add(BitmapFrame.Create(Bitmap(w, h, pixels)));
        using var buffer = new System.IO.MemoryStream();
        png.Save(buffer);
        buffer.Position = 0;
        var fixture = Decode(buffer, Origin.Picture);
        Check(fixture.Pixels.SequenceEqual(pixels), "BGRA input");
        var jpeg = new JpegBitmapEncoder();
        jpeg.Frames.Add(BitmapFrame.Create(fixture.Image));
        using var photo = new System.IO.MemoryStream();
        jpeg.Save(photo);
        photo.Position = 0;
        var decoded = Decode(photo, Origin.Picture);
        Check(decoded.Width == w && decoded.Height == h &&
            decoded.Pixels.Where((_, i) => i%4 == 3).All(a => a == 255), "JPEG input");
        foreach (var bad in new[] { Array.Empty<byte>(), new byte[8] })
        {
            using var invalid = new System.IO.MemoryStream(bad);
            try { Decode(invalid, Origin.Picture); Check(false, "unknown image accepted"); }
            catch (System.IO.InvalidDataException) { }
        }
        Result Run(SourceText source, float time = 0) => Process(source, fixture, time, CancellationToken.None)
            ?? throw new InvalidOperationException("Shader reference: catalog mismatch.");
        foreach (var look in ShaderCatalog.Presets)
        {
            var code = new SourceText(look.Vertex, look.Common, look.Fragment, 1);
            var result = Run(code);
            Check(result.Id == look.Id && result.Histogram.Sum() == w*h, look.Id);
            Check(result.Pixels.SequenceEqual(pixels) == (look.Id == "bypass"), look.Id + " identity");
            Check(Run(code with { Intensity = 0 }).Pixels.SequenceEqual(pixels), look.Id + " zero");
            if (look.Id == "ripple")
                Check(!result.Pixels.SequenceEqual(Run(code, 1.5f).Pixels), "pinned time");
        }

        var luna = ShaderCatalog.Presets.Single(p => p.Id == "luna-notte");
        var fragment = ShaderCatalog.Set(luna.Fragment, "radius", 4) + "\n// café · 石\n";
        var edited = new SourceText(luna.Vertex, luna.Common, fragment, 1);
        var full = Run(edited);
        var mix = edited with { Intensity = .65 };
        var graded = Run(mix);
        // Pinned RGB from the generated WebGL 2 shader at radius 4. Use one code value of
        // tolerance for bilinear arithmetic and UNORM8 rounding. Alpha is checked separately.
        void Reference(Result result, int x, int y, int r, int g, int b)
        {
            int i = 4 * (y*w+x);
            Check(Math.Abs(result.Pixels[i+2] - r) <= 1 && Math.Abs(result.Pixels[i+1] - g) <= 1 &&
                Math.Abs(result.Pixels[i] - b) <= 1, $"WebGL reference ({x}, {y})");
        }
        Reference(graded, 5, 3, 35, 40, 34);
        Reference(graded, 9, 3, 246, 239, 229);
        Reference(graded, 32, 20, 236, 15, 191);
        Reference(graded, 40, 28, 36, 50, 233);
        Reference(full, 5, 3, 36, 43, 38);
        Reference(full, 9, 3, 241, 230, 215);
        Reference(full, 10, 4, 72, 81, 59);
        Reference(full, 27, 21, 244, 232, 211);
        Reference(full, 40, 2, 225, 13, 144);
        for (int i = 0; i < pixels.Length; i++)
        {
            if (i % 4 == 3) Check(graded.Pixels[i] == pixels[i], "alpha");
            else Check(Math.Abs(pixels[i] * .35 + full.Pixels[i] * .65 - graded.Pixels[i]) <= 1, "SDR mix");
        }
        foreach (var param in ShaderCatalog.Params)
        {
            var changed = edited with { Fragment = ShaderCatalog.Set(fragment, param.Id, param.Min) };
            Check(!Run(changed).Pixels.SequenceEqual(full.Pixels), param.Id);
        }
        Check(Process(mix with { Vertex = "vec2 sfVertex(vec2 uv) { return 1.0 - uv; }" },
            fixture, 0, CancellationToken.None) == null, "changed vertex");
        Check(Process(mix with { Common = mix.Common + "\nfloat handEdit = 0.1;\n" },
            fixture, 0, CancellationToken.None) == null, "changed helpers");

        const string standalone = """{"version":2,"technique":"raster","passes":["bloom"],"params":{}}""";
        const string combined = """{"version":2,"technique":"raster","passes":["look","bloom"],"params":{}}""";
        Result Graph(string json, string buffer, double strength, float time = 0)
        {
            var v = new BufferView(Pipeline.Read(json),buffer);
            return Process(mix with { Pipeline = json, Intensity = strength },fixture,time,CancellationToken.None,v)
                ?? throw new InvalidOperationException("Shader reference: missing " + buffer);
        }
        // The odd dimensions exercise ceil division and edge clamping at both scales.
        int[] spot = [196, 66, 48, 49, 39, 28, 27, 37, 255];
        for (int j=0; j<BloomSteps.Length; j++)
        {
            var stage = Graph(standalone, BloomSteps[j], .65);
            Reference(stage,9,3,spot[j],spot[j],spot[j]);
            if (BloomSteps[j] != "final")
                Check(stage.Pixels.SequenceEqual(Graph(standalone,BloomSteps[j],0).Pixels), "debug strength independence");
        }
        foreach (var json in new[] { standalone, combined })
        {
            Check(Graph(json,"scene",1).Pixels.SequenceEqual(pixels), "pre-look scene");
            Check(Graph(json,"final",0).Pixels.SequenceEqual(pixels), "graph zero");
            var a = Graph(json,"final",.65);
            var b = Graph(json,"final",1);
            for (int i=0; i<pixels.Length; i++)
                Check(i%4 == 3 ? a.Pixels[i] == pixels[i] :
                    Math.Abs(a.Pixels[i] - .35*pixels[i] - .65*b.Pixels[i]) <= 1, "graph single blend");
        }
        Reference(Graph(standalone,"final",.65),32,20,233,51,190);
        Reference(Graph(combined,"final",.65),32,20,237,60,193);
        Reference(Graph(combined,"final",.65),8,3,50,57,42);
        var lit = Pipeline.Read("""{"version":2,"technique":"screen","passes":["look","lights","bloom"],"params":{}}""");
        Check(new BufferView(lit,"final").Unsupported && new BufferView(lit,"threshold").Unsupported &&
            !new BufferView(lit,"look").Unsupported && new BufferView(lit,"depth").Unsupported, "missing native buffers");
        Check(!new BufferView(lit with { Passes = ["look","bloom","lights"] },"blur").Unsupported &&
            !new BufferView(lit with { Technique = "raster" },"final").Unsupported, "pass order and dormant lights");
        var opaque = lit with { Passes = ["look","future","bloom"] };
        Check(new BufferView(opaque,"final").Unsupported && new BufferView(opaque,"blur").Unsupported &&
            !new BufferView(opaque,"look").Unsupported && !new BufferView(opaque,"scene").Unsupported,
            "unknown pass blocks only downstream buffers");
        Check(!new BufferView(opaque with { Passes = ["bloom","future"] },"wide").Unsupported &&
            new BufferView(opaque with { Passes = ["look"] },"wide").MissingPass == "bloom" &&
            new BufferView(opaque with { Passes = ["future"], Technique = "raster" },"final").Unsupported,
            "unimplemented local pass and missing producer");
        foreach (var spec in PreviewSchema.Catalog["passes"]!.AsArray())
        {
            string id = spec!["id"]!.GetValue<string>();
            if (PreviewSchema.Supports(id)) continue;
            var nativeFirst = lit with { Passes = [id,"bloom"], Technique = "hybrid" };
            Check(new BufferView(nativeFirst,"final").Unsupported && new BufferView(nativeFirst,"blur").Unsupported &&
                !new BufferView(nativeFirst with { Passes = ["bloom",id] },"blur").Unsupported, id + " native prefix");
            bool needsDepth = spec["requires"]!.AsArray().Any(k => k!.GetValue<string>() == "depth");
            Check(new BufferView(nativeFirst with { Technique = "raster" },"final").Unsupported == !needsDepth,
                id + " raster availability");
        }

        var colourFrames = VerifyColourStages(Graph, pixels);
        Reference(colourFrames["grade"],8,3,53,59,39);
        Reference(colourFrames["lens"],9,3,239,226,191);
        Reference(colourFrames["grade-lens"],32,20,241,45,189);
        Reference(colourFrames["lens-grade"],8,3,53,77,77);
        Reference(colourFrames["grade-bloom-lens"],40,28,42,52,228);
        Reference(colourFrames["lens-grade-bloom"],32,20,242,69,194);
        if (!string.IsNullOrEmpty(evidenceFolder))
        {
            var targets = colourFrames.ToDictionary(p => p.Key, p => p.Value.Pixels);
            await System.IO.File.WriteAllBytesAsync(System.IO.Path.Combine(evidenceFolder, "reference-colour.json"),
                JsonSerializer.SerializeToUtf8Bytes(targets));
        }

        try
        {
            if (saved.Origin == Origin.Quay)
            {
                Check(saved.Width == 1152 && saved.Height == 648, "synthetic quay dimensions");
                UpdateSources(luna.Vertex, luna.Common, fragment, .65, dutch);
                await Pending;
                Check(CurrentLook == luna.Id && output != null, "quay at 65%");
                void QuaySpot(int x, int y, int r, int g, int b)
                {
                    int i = 4 * (y*saved.Width+x);
                    var q = output!.Pixels;
                    Check(Math.Abs(q[i+2] - r) <= 1 && Math.Abs(q[i+1] - g) <= 1 && Math.Abs(q[i] - b) <= 1,
                        $"WebGL quay ({x}, {y})");
                }
                QuaySpot(222, 283, 249, 239, 227);
                QuaySpot(696, 112, 249, 235, 201);
                QuaySpot(858, 527, 7, 17, 37);
                QuaySpot(837, 517, 141, 94, 69);
                QuaySpot(5, 4, 28, 28, 50);
                QuaySpot(365, 477, 23, 50, 79);
            }
            Difference.IsChecked = false;
            AcceptFrame(fixture);
            UpdateSources(luna.Vertex, luna.Common, fragment, 0, dutch);
            UpdateSources(luna.Vertex, luna.Common, fragment, .65, dutch);
            await Pending;
            Check(CurrentLook == luna.Id && output != null && output.Pixels.SequenceEqual(graded.Pixels), "latest request");
            var lastGood = After.Source;
            Divider.Value = 23;
            Check(lastGood != null && After.Source == lastGood && IsCurrent, "independent divider");
            void ExpectKey(Key key, double expected)
            {
                if (Keyboard.Modifiers == ModifierKeys.None)
                {
                    // Route the WPF event to this slider only. No desktop-wide input simulation.
                    var source = System.Windows.PresentationSource.FromVisual(Divider)
                        ?? throw new InvalidOperationException("No WPF presentation source.");
                    var args = new KeyEventArgs(Keyboard.PrimaryDevice, source, Environment.TickCount, key)
                        { RoutedEvent = Keyboard.PreviewKeyDownEvent };
                    Divider.RaiseEvent(args);
                    Check(args.Handled, "unhandled divider key " + key);
                }
                else Check(ApplyImageKey(key, ModifierKeys.None), "divider shortcut");
                Check(Divider.Value == expected && After.Source == lastGood, "divider key " + key);
                if (expected is > 0 and < 100)
                    Check(Picture.Width > 0 && Math.Abs(Before.Clip.Bounds.Width - Picture.Width * expected / 100) < .001,
                        "divider clipping");
            }
            ExpectKey(Key.Left,22);
            ExpectKey(Key.PageUp,32);
            ExpectKey(Key.Home,0);
            ExpectKey(Key.End,100);
            ExpectKey(Key.Space,50);
            var oldPixel = PixelCodes.Text;
            Check(ApplyImageKey(Key.Right,ModifierKeys.Shift) && probeX == w/2+1 && probeY == h/2 &&
                PixelCodes.Text != oldPixel && Divider.Value == 50, "keyboard pixel inspection");
            Check(!ApplyImageKey(Key.Z,ModifierKeys.Control), "editor shortcut preserved");
            ActualSize.IsChecked = true;
            UpdateLayout();
            var dpi = System.Windows.Media.VisualTreeHelper.GetDpi(Picture);
            Check(Math.Abs(Picture.Width * dpi.DpiScaleX - w) < .001 &&
                Math.Abs(Picture.Height * dpi.DpiScaleY - h) < .001, "physical pixel scale");
            ActualSize.IsChecked = false;
            Difference.IsChecked = true;
            Check(After.Source == output?.Difference, "difference layer");
            Check(ExportImage(false) == fixture.Image && ExportImage(true) == lastGood, "full-frame input and result");
            using (var originalPng = new System.IO.MemoryStream(EncodePng(ExportImage(false)!)))
            using (var resultPng = new System.IO.MemoryStream(EncodePng(ExportImage(true)!)))
            {
                Check(Decode(originalPng,Origin.Picture).Pixels.SequenceEqual(pixels), "PNG before");
                Check(Decode(resultPng,Origin.Picture).Pixels.SequenceEqual(graded.Pixels), "PNG after without overlay");
            }
            UpdateSources(luna.Vertex, luna.Common, fragment + "\nvec3 broken(", .65, dutch);
            await Pending;
            Check(!IsCurrent && output?.Image == lastGood && !ExportResult.IsEnabled && ExportImage(true) == null,
                "stale after edit");
            UpdateSources(luna.Vertex, luna.Common, fragment, .65, dutch, combined);
            await Pending;
            Check(IsCurrent && BufferPicker.SelectedValue as string == "final" && BufferPicker.Items.Count == 11,
                "local v2 inspector");
            BufferPicker.SelectedValue = "blur";
            await Pending;
            Check(IsCurrent && output!.Pixels.SequenceEqual(Graph(combined,"blur",.65).Pixels) &&
                !ExportResult.IsEnabled && ExportImage(true) == null, "local buffer switch");
            string live = """{"version":2,"technique":"raster","passes":["grade","lens"],"params":{"lensGrain":0.65,"lensGrainRate":12}}""";
            PinnedTime.Value = 0;
            UpdateSources(luna.Vertex, luna.Common, fragment, .65, dutch, live);
            await Pending;
            Check(IsCurrent && TimeControls.IsVisible && output!.Pixels.SequenceEqual(Graph(live,"final",.65).Pixels),
                "animated grain uses pinned time");
            PinnedTime.Value = .25;
            PinnedTime.Value = 1.5;
            await Pending;
            Check(IsCurrent && output!.Pixels.SequenceEqual(Graph(live,"final",.65,1.5f).Pixels), "latest grain time");
            UpdateSources(luna.Vertex, luna.Common, fragment, .65, dutch, "{");
            await Pending;
            Check(!IsCurrent && !BufferPicker.IsVisible, "invalid graph stale");
        }
        finally
        {
            Divider.Value = priorSplit;
            Difference.IsChecked = priorDiff;
            PinnedTime.Value = priorTime;
            AcceptFrame(saved);
            ActualSize.IsChecked = priorZoom;
            LayoutPicture();
            UpdateSources(text.Vertex, text.Common, text.Fragment, text.Intensity, dutch, text.Pipeline);
            await Pending;
        }
    }

    private static Dictionary<string, Result> VerifyColourStages(
        Func<string, string, double, float, Result> graph, byte[] original)
    {
        static void Require(bool ok, string detail)
        {
            if (!ok) throw new InvalidOperationException("Colour reference: " + detail);
        }
        static string Config(string order, Dictionary<string,double> values) => JsonSerializer.Serialize(new
            { version = 2, technique = "raster", passes = order.Split('-'), @params = values });
        Result Apply(string order, Dictionary<string,double> values, double amount = 1) =>
            graph(Config(order,values),"final",amount,1.5f);

        foreach (string pass in new[] { "grade", "lens" })
            Require(Apply(pass,[]).Pixels.SequenceEqual(original), pass + " neutral");
        Require(ColourMath.Noise.Length == 1024, "blue noise length");
        int controls = 0;
        foreach (var spec in PreviewSchema.Catalog["params"]!.AsArray())
        {
            string group = spec!["group"]!.GetValue<string>();
            if (group is not ("grade" or "lens")) continue;
            string id = spec["id"]!.GetValue<string>();
            var values = new Dictionary<string,double>();
            if (id == GuestShaderLut.MixKey)
            {
                // R,G,B -> B,R,G tests all axes independently, including cell edges.
                var grid = new byte[9*9*9*3];
                for (int j = 0; j < grid.Length / 3; j++)
                {
                    grid[3*j] = (byte)(((j/81)*255+4)/8);
                    grid[3*j+1] = (byte)(((j%9)*255+4)/8);
                    grid[3*j+2] = (byte)(((j/9%9)*255+4)/8);
                }
                string lut = Convert.ToHexStringLower(grid);
                byte[] RenderTable(double mix, double strength, string pass = "grade") =>
                    graph(JsonSerializer.Serialize(new { version = 2, technique = "raster",
                        passes = new[] { pass }, @params = new { gradeLut = mix }, lut }),
                        "final", strength, 1.5f).Pixels;
                Require(Apply("grade", new() { [id] = .42 }).Pixels.SequenceEqual(original), "mix without table");
                Require(RenderTable(1,1,"lens").SequenceEqual(original), "table without grade");
                Require(RenderTable(0,1).SequenceEqual(original), "zero table mix");
                var full = RenderTable(1,1);
                var partial = RenderTable(.4,.65);
                for (int j = 0; j < original.Length; j++)
                {
                    int k = j%4;
                    if (k == 3)
                        Require(full[j] == original[j] && partial[j] == original[j], "lookup alpha");
                    else
                    {
                        int source = original[j-k+(k+1)%3];
                        Require(Math.Abs(full[j]-source) <= 1 &&
                            Math.Abs(partial[j] - .74*original[j] - .26*source) <= 1, "lookup RGB and single blend");
                    }
                }
                controls++;
                continue;
            }
            switch (id)
            {
                case "gradeDither": values["gradeGain"] = .946; break;
                case "gradeGamut": values["gradeSaturation"] = 2; break;
                case "lensRadius": values["lensDiffusion"] = 1; break;
                case "lensGrainRate": values["lensGrain"] = 1; break;
                case "lensThreshold": values["lensStreak"] = 1; break;
            }
            var before = Apply(group,values);
            values[id] = spec["max"]!.GetValue<double>();
            Require(!Apply(group,values).Pixels.SequenceEqual(before.Pixels), id);
            controls++;
        }
        Require(controls == 31, "grade, 3D LUT and lens controls");
        var previous = original;
        for (int curve = 1; curve <= 4; curve++)
        {
            var current = Apply("grade", new() { ["gradeCurve"] = curve }).Pixels;
            Require(!current.SequenceEqual(previous), "curve " + curve);
            previous = current;
        }

        // Same input and controls as the WebGL comparison. The alpha ramp remains unwarped.
        var sample = new Dictionary<string,double>
        {
            ["gradeExposure"]=.25, ["gradeTint"]=.075, ["gradeTemperature"]=.21, ["gradeGamma"]=.98,
            ["gradeRecover"]=.4, ["gradeVibrance"]=.38, ["gradeContrast"]=1.08, ["gradeShoulder"]=.55,
            ["gradeShadows"]=-.46, ["gradeHighlights"]=.25, ["gradeSharpen"]=.45, ["gradeLocal"]=.23,
            ["gradeDeband"]=.22, ["gradeDither"]=.75, ["gradeGamut"]=1, ["lensHalation"]=.45,
            ["lensDiffusion"]=.18, ["lensStreak"]=.16, ["lensVignette"]=.3, ["lensDispersion"]=.55,
            ["lensGrain"]=.12, ["lensGhost"]=.13, ["lensDistortion"]=-.025, ["lensRadius"]=7
        };
        var frames = new Dictionary<string,Result>();
        foreach (string order in new[] { "grade","lens","grade-lens","lens-grade","grade-bloom-lens","lens-grade-bloom" })
        {
            var frame = Apply(order,sample,.65);
            var full = Apply(order,sample);
            Require(Apply(order,sample,0).Pixels.SequenceEqual(original), order + " zero");
            for (int i = 0; i < original.Length; i++)
                Require(i%4 == 3 ? frame.Pixels[i] == original[i] :
                    Math.Abs(frame.Pixels[i] - .35*original[i] - .65*full.Pixels[i]) <= 1, order);
            frames.Add(order,frame);
        }
        Require(!frames["grade-lens"].Pixels.SequenceEqual(frames["lens-grade"].Pixels), "operation order");
        var prefix = graph(Config("grade-bloom-lens",sample),"blur",0,1.5f);
        Require(prefix.Pixels.SequenceEqual(graph(Config("grade-bloom",sample),"blur",1,1.5f).Pixels), "bloom prefix");
        return frames;
    }
}
