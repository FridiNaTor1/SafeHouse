using System.IO;
using System.Text;
using System.Text.Json;
using System.Windows;
using System.Windows.Controls;

namespace SlySdk.Native;

public partial class MainWindow
{
    // Private documents only. No file chooser, installation, shader compiler or game.
    private async Task SmokeShaderLut(string output, string[] options)
    {
        if (!IsSmokeTest()) throw new InvalidOperationException();
        output = Path.GetFullPath(output);
        var checks = new List<string>();
        void Require(bool good, string description)
        {
            if (!good) throw new InvalidDataException("3D LUT · " + description + "\n" + lutPanel?.Notice.Text);
            checks.Add(description);
        }
        static void Reject(Action run)
        {
            try { run(); }
            catch (InvalidDataException) { return; }
            throw new InvalidOperationException("The 3D LUT check accepted invalid input.");
        }

        // Every input corner is a different colour. The output rotates the axes.
        const string header = "# Studio\r\nTITLE \"Warm #1 · Δ\" # title\r\n\r\n" +
            "DOMAIN_MAX 1. 1 +1e0\r\nLUT_3D_SIZE 002\r\nDOMAIN_MIN .0 -0 0\r\n";
        const string rows = "0 0 0 # black\r\n0 0 1\r\n1 0 0\r\n1 0 1\r\n" +
            "0 1 0\r\n0 1 1\r\n1 1 0\r\n1 1 1\r\n";
        var fixture = Encoding.UTF8.GetBytes("\uFEFF" + header + rows);
        var cube = GuestShaderLut.Parse(fixture);
        var bytes = Convert.FromHexString(cube.Hex);
        Require(cube.Size == 2 && cube.Hex.Length == 4374 && Enumerable.Range(0,729).All(i =>
            bytes[3*i] == ((i/9%9)*255+4)/8 && bytes[3*i+1] == ((i/81)*255+4)/8 &&
            bytes[3*i+2] == ((i%9)*255+4)/8), "729 RGB entries · red first, trilinear, nearest byte");
        string[] invalid =
        [
            "", "\uFEFF\uFEFF" + header + rows, "TITLE \"a\"\n" + header + rows, "TITLE a\nLUT_3D_SIZE 2\n" + rows,
            "LUT_3D_SIZE 66\n" + rows, "LUT_3D_SIZE 1\n" + rows, "LUT_1D_SIZE 2\n" + rows,
            "LUT_3D_SIZE +2\n" + rows, "LUT_3D_SIZE 2\n" + header + rows, header + rows + "0 1 0",
            "DOMAIN_MIN 0 0 0\n" + header + rows, "DOMAIN_MAX 1 1 .9\nLUT_3D_SIZE 2\n" + rows,
            header + rows[..^7], header + rows + "TITLE \"late\"", header + rows + "#\0"
        ];
        foreach (var item in invalid) Reject(() => GuestShaderLut.Parse(Encoding.UTF8.GetBytes(item)));
        foreach (var token in new[] { "Inf", "NaN", "1.01", "-.1", "3,0", "0e500x", "1e500", "0 0", "0x0", new string('0',65) })
            Reject(() => GuestShaderLut.Parse(Encoding.UTF8.GetBytes(header + token + rows[1..])));
        Reject(() => GuestShaderLut.Parse([0xff]));
        Reject(() => GuestShaderLut.Parse(new byte[GuestShaderLut.Limit + 1]));
        Require(GuestShaderLut.Parse(Encoding.UTF8.GetBytes(header + ".5" + rows[1..])).Hex.StartsWith("80"),
            "strict cube headers, domains, row count, RGB, UTF-8, size and tie rounding");

        const string key = GuestShaders.Pipeline;
        const string styled = "{\r\n  \"version\": 2, \"technique\": \"raster\",\r\n" +
            "  \"passes\": [\"grade\"], \"params\": { \"gradeGain\": 1.0 },\r\n" +
            "  \"libraries\": {\"lib/tag.glsl\":\"// Δ \\u03a9\\n\"}\r\n}\r\n";
        string full = GuestShaderLut.Replace(styled, cube.Hex);
        string first = "{\"lut\":\"" + cube.Hex + "\"," + styled[1..];
        Require(GuestShaderLut.Replace(full,null) == styled &&
            GuestShaderLut.Mix(GuestShaderLut.Mix(full,.45),null) == full &&
            GuestShaderPipeline.Parse(GuestShaderLut.Replace(first,null))["lut"] == null &&
            GuestShaderLut.Replace(first,cube.Hex) == first, "non-target bytes, order, escapes and CRLF retained");
        foreach (var replacement in new[] { "\"\"", "null", "[]", "123", "\""+cube.Hex[..^1]+"\"",
                     "\""+cube.Hex+"0\"", "\""+cube.Hex.ToUpperInvariant()+"\"", "\""+cube.Hex[1..]+"g\"" })
            Reject(() => GuestShaderPipeline.Parse(first.Replace("\""+cube.Hex+"\"",replacement)));
        Reject(() => GuestShaderPipeline.Parse(full.Replace("\"version\"", "\"lut\":\"" + cube.Hex + "\",\"version\"")));
        Reject(() => GuestShaderLut.Mix(styled,1.1));
        Reject(() => GuestShaderLut.Replace(styled.PadRight(GuestShaders.MaxFileBytes),cube.Hex));
        checks.Add("invalid, duplicate, uppercase and oversized tables rejected");

        string initial = styled[..styled.IndexOf(",\r\n  \"libraries\"", StringComparison.Ordinal)] + "\r\n}\r\n";
        string loaded = GuestShaderLut.Replace(initial,cube.Hex);
        const string control = PipelineFieldPrefix + GuestShaderLut.MixKey;
        string path = Path.Combine(output,"table.cube");
        File.WriteAllBytes(path,fixture);
        string broken = Path.Combine(output,"invalid.cube");
        File.WriteAllText(broken,"LUT_3D_SIZE 3\n0 0 0\n");
        var starter = GuestShaders.Starter("LUT verification","SlyForge");
        starter.SetText(key,"\uFEFF" + initial);
        var file = GuestWorkspace.CreateRecovered(starter,Path.Combine(output,"lut-project","Table.slyn"));
        Open(file);
        void Undo() => UndoShader(ShaderUndo,new RoutedEventArgs());
        string Text() => project!.ReadText(key);
        bool Exact(string text) => project!.Entries[key].SequenceEqual(Encoding.UTF8.GetBytes("\uFEFF"+text));
        Require(ShaderEditing && lutPanel is { Loaded: false } && shaderFields[control].Slider.Value == 1 &&
            Exact(initial), "opened v2 without table or manual mix");
        await ImportLut(path,_ => false);
        Require(Exact(initial) && !modified, "declined resampling");
        var cancelled = ImportLut(path,_ => throw new InvalidOperationException("Confirmation after cancellation."));
        lutPanel!.Import.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
        await cancelled;
        Require(lutPanel.Reading == null && Exact(initial) && !modified, "cancel during file read");
        await ImportLut(broken,_ => true);
        Require(lutPanel.Notice.Text.Length > 0 && !lutPanel.Loaded && Exact(initial) && !modified,
            "incomplete cube leaves project intact");
        string second = GuestWorkspace.CreateRecovered(starter,Path.Combine(output,"other","Other.slyn"));
        var stale = ImportLut(path,_ => true);
        Open(second);
        await stale;
        Require(projectPath == second && Exact(initial) && !modified, "switch project during read");
        Open(file);
        await ImportLut(path,_ => { ChangeShader((key,initial + " ")); return true; });
        Require(Exact(initial+" "), "preserve user edit during confirmation");
        Undo();
        Require(Exact(initial), "no extra undo from stale import");
        string edge = initial + new string(' ',GuestShaders.MaxFileBytes - 2 - Encoding.UTF8.GetByteCount(loaded));
        ChangeShader((key,edge));
        await ImportLut(path,_ => true);
        Require(Exact(edge) && lutPanel!.Notice.Text.Length > 0, "include the BOM in the 16 KiB check");
        Undo();
        await ImportLut(path,_ => true);
        Require(Exact(loaded) && lutPanel!.Loaded && !ShaderCopy.IsEnabled, "import the resampled table");
        Undo();
        Require(Exact(initial) && !lutPanel!.Loaded && ShaderCopy.IsEnabled, "single undo for import");
        UndoShader(ShaderRedo,new RoutedEventArgs());
        Require(Exact(loaded), "redo table");
        string other = Path.Combine(output,"replace.cube");
        File.WriteAllText(other,header + rows.Replace("0 0 0 # black","1 0 0 # red"));
        await ImportLut(other,_ => true);
        Require(!Exact(loaded) && lutPanel!.Loaded && Text().Contains("ff0000"), "confirmed replacement");
        Undo();
        Require(Exact(loaded), "undo replacement restores the first table");
        var before = project!;
        Reject(() => CreateShaderVersionCopy(before, Path.Combine(output,"refused","NoTable.slyn")));
        Require(!File.Exists(Path.Combine(output,"refused","NoTable.slyn")), "no lossy v1 copy");
        var mix = shaderFields[control];
        mix.Slider.Value = 0;
        Require(lutPanel!.Loaded && mix.Slider.Value == 0 && Text() == GuestShaderLut.Mix(loaded,0), "zero mix retains table");
        mix.Reset.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
        Require(Exact(loaded) && mix.Slider.Value == 1, "reset removes only explicit mix");
        mix.Slider.Value = .65;
        string edited = GuestShaderLut.Mix(loaded,.65);
        Require(Exact(edited), "65 percent preserves the original JSON tokens");
        ChangeShader((key,edited.Replace("\"grade\"","\"look\"")));
        Require(lutPanel.Loaded && pipelineGroups["grade"].Visibility == Visibility.Visible &&
            lutPanel.Mix.Visibility == Visibility.Collapsed && lutPanel.Remove.IsEnabled && !ShaderCopy.IsEnabled,
            "inactive table remains accessible without grade");
        Undo();
        lutPanel.Remove.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
        Require(Exact(GuestShaderLut.Mix(initial,.65)) && !lutPanel.Loaded && ShaderCopy.IsEnabled, "remove keeps explicit mix");
        Undo();
        Require(Exact(edited) && lutPanel.Loaded, "single undo for removal");
        Save(false);
        Open(file);
        Require(Exact(edited) && GuestShaders.SectionBytes(project!) <= GuestShaders.MaxSectionBytes &&
            GuestShaders.Stages.All(k => project!.Entries[k].SequenceEqual(starter.Entries[k])) &&
            File.ReadAllBytes(path).SequenceEqual(fixture), "save and reopen, retain BOM, GLSL and input file");

        foreach (var language in new[] { "nl", "en" })
        {
            Run("language-" + language);
            bool nl = language == "nl";
            Width = nl ? MinWidth : 1440;
            Height = nl ? MinHeight : 910;
            FontSize = nl ? 16 : 13;
            shaderView = ShaderView.Preview;
            LayoutShaderView(true);
            PipelinePanel.IsExpanded = true;
            pipelineGroups["grade"].IsExpanded = true;
            var ui = lutPanel!;
            var field = shaderFields[control];
            await System.Windows.Threading.Dispatcher.Yield(System.Windows.Threading.DispatcherPriority.ApplicationIdle);
            await ShaderPreview.Pending;
            ui.Root.BringIntoView();
            await System.Windows.Threading.Dispatcher.Yield(System.Windows.Threading.DispatcherPriority.ApplicationIdle);
            UpdateLayout();
            Require(ShaderPreview.IsCurrent && ui.Swatches.IsVisible &&
                ui.Swatches.Source is System.Windows.Media.Imaging.BitmapSource { PixelWidth:81, PixelHeight:9 } &&
                field.Slider.IsVisible && field.Slider.Value == .65 && Exact(edited), language + " · current graded frame");
            Require(ui.Import.IsVisible && ui.Remove.IsVisible && ui.Import.Content is TextBlock heading &&
                heading.Text == (nl ? "LUT vervangen…" : "Replace LUT…") &&
                heading.ActualHeight + 1 >= heading.DesiredSize.Height &&
                heading.TranslatePoint(new Point(),ui.Import).X + heading.ActualWidth <= ui.Import.ActualWidth + 1 &&
                ui.Remove.TranslatePoint(new Point(),ui.Root).X + ui.Remove.ActualWidth <= ui.Root.ActualWidth + 1 &&
                field.Row.ActualWidth <= ui.Root.ActualWidth + 1, language + " · visible controls and fitting labels");
            CaptureValueForm(this,output,"lut-" + language + ".png");
        }

        if (options.Contains("--shader-host")) Require(await CheckShaderSources(), "v2 host check");
        if (options.SingleOrDefault(x => x.EndsWith(".slyn",StringComparison.OrdinalIgnoreCase)) is { } input)
        {
            // The browser fixture maps input to G,B,R. Never run or edit the supplied snapshot.
            string digest = ProjectArchive.FileHash(input);
            var browser = ProjectArchive.Load(input);
            var pipe = GuestShaderPipeline.Parse(browser.ReadText(key));
            Require(pipe["lut"]?.GetValue<string>() == cube.Hex, "browser import matches all 729 cells");
            string copy = GuestWorkspace.CreateRecovered(browser,Path.Combine(output,"from-web","Roundtrip.slyn"));
            Open(copy);
            Require(ShaderEditing && lutPanel!.Loaded, "browser table in the editor");
            Save(false);
            var saved = ProjectArchive.Load(copy);
            Require(GuestShaders.Stages.Append(key).Append(GuestWorkspace.Manifest)
                .All(name => saved.Entries[name].SequenceEqual(browser.Entries[name])) &&
                ProjectArchive.FileHash(input) == digest, "browser to WPF preserves shader files and original archive");
        }
        File.WriteAllText(Path.Combine(output,"lut-pass.json"),JsonSerializer.Serialize(new
        {
            project = Path.GetRelativePath(output,file), fixture = Path.GetFileName(path),
            hexLength = cube.Hex.Length, mix = .65, checks
        }));
    }
}
