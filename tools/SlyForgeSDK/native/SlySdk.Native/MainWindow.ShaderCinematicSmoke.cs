using System.IO;
using System.Text.Json;
using System.Windows;
using System.Windows.Automation;
using System.Windows.Controls;
using System.Windows.Media;
using System.Windows.Media.Imaging;

namespace SlySdk.Native;

public partial class MainWindow
{
    // Use the ordinary menu action and a private destination. No file chooser,
    // package activation, game, user profile, or source from the current user.
    // Only --shader-host also asks the installed shader validator to check GLSL.
    private async Task SmokeCinematicExample(string output)
    {
        if (!IsSmokeTest()) throw new InvalidOperationException();
        static void Need(bool condition, string detail)
        {
            if (!condition) throw new InvalidDataException("Cinematic v2 · " + detail);
        }
        // Surface shading runs while drawing the actual mesh. Its stored ordinal is stable,
        // and it cannot trap the neighbouring screen passes in the ordering control.
        string[] mixed = ["world", "material", "atmosphere", "bloom", "look"];
        Need(NeighbourScreenPass(mixed, 0, 1) == 2 && NeighbourScreenPass(mixed, 2, -1) == 0 &&
             NeighbourScreenPass(mixed, 1, 1) < 0 && NeighbourScreenPass(mixed, 1, -1) < 0 &&
             NeighbourScreenPass(mixed, 3, 1) < 0 && NeighbourScreenPass(mixed, 4, -1) < 0 &&
             NeighbourScreenPass(mixed, 0, -1) < 0 && NeighbourScreenPass(mixed, 5, 1) < 0,
            "surface pass and final grade stay fixed");
        output = Path.GetFullPath(output);
        var sample = ShaderSample(CinematicTitle) ?? throw new FileNotFoundException("Missing Cinematic v2.slyn in Studio Samples.");
        var digest = ProjectArchive.FileHash(sample);
        var original = ReadShaderSample(sample);
        var keys = GuestShaders.Stages.Concat(new[] { GuestShaders.Pipeline, GuestWorkspace.Manifest, GuestWorkspace.CppMain }).ToArray();
        var guid = original.Manifest["projectGuid"]?.ToString();
        Need(!string.IsNullOrEmpty(guid), "sample identity");
        var ids = new HashSet<string> { guid! };
        string prior = GuestWorkspace.CreateRecovered(GuestShaders.Starter("Starter", "Studio"),
            Path.Combine(output, "previous", "Starter.slyn"));
        Open(prior);
        Need(ShaderEditing && !HasPipeline(project), "v1 starting project");
        var source = project!;
        await SmokeShaderViews(output, prior);
        const string note = "\n// before opening the sample · vóór de kopie\n";
        CodeEditor.Document.Insert(CodeEditor.Document.TextLength, note);

        void Choose(string? folder, string id = CinematicMenuId)
        {
            var menu = ShaderExampleChoices(() => folder);
            var pick = menu.Items.OfType<MenuItem>().Single(item => AutomationProperties.GetAutomationId(item) == id);
            int samples = ShaderStarterTitles.Count(title => ShaderSample(title) != null);
            Need(pick.IsEnabled && samples >= 3 && menu.Items[samples] is Separator, "separate editable project action");
            pick.RaiseEvent(new RoutedEventArgs(MenuItem.ClickEvent));
        }

        Choose(null);
        Need(source == project && modified && source.ReadText(GuestShaders.Fragment).EndsWith(note, StringComparison.Ordinal),
            "cancel preserves unsaved GLSL and active project");
        Save(false);
        var priorHash = ProjectArchive.FileHash(prior);
        Need(!modified && ProjectArchive.Load(prior).ReadText(GuestShaders.Fragment).EndsWith(note, StringComparison.Ordinal),
            "previous project retained");
        try { ShaderStarterDestination(Path.GetDirectoryName(prior)!, CinematicTitle); throw new InvalidOperationException("Nested checkout allowed."); }
        catch (IOException) { }

        foreach (var language in new[] { "nl", "en" })
        {
            Run("language-" + language);
            bool nl = language == "nl";
            Width = nl ? MinWidth : 1440;
            Height = nl ? MinHeight : 910;
            FontSize = nl ? 16 : 13;
            await System.Windows.Threading.Dispatcher.Yield(System.Windows.Threading.DispatcherPriority.ApplicationIdle);
            await CheckShaderStarters(output, language);
            var menu = ShaderExampleChoices();
            menu.IsOpen = true;
            try
            {
                await System.Windows.Threading.Dispatcher.Yield(System.Windows.Threading.DispatcherPriority.ApplicationIdle);
                menu.UpdateLayout();
                var titles = new[] { StudioLookTitle, LunaTitle, nl ? "Filmisch v2" : CinematicTitle };
                for (int i = 0; i < titles.Length; ++i)
                {
                    var item = (MenuItem)menu.Items[i];
                    Need(item.IsVisible && item.ActualWidth >= 170 && item.ActualHeight >= 16 &&
                        item.Header.ToString()!.StartsWith(titles[i], StringComparison.Ordinal),
                        "localised entry for " + titles[i]);
                }
                CaptureCinematicMenu(menu, Path.Combine(output, $"cinematic-menu-{language}.png"));
            }
            finally { menu.IsOpen = false; }

            string folder = Path.Combine(output, "copy-" + language);
            Directory.CreateDirectory(folder);
            string expected = ShaderStarterDestination(folder, CinematicTitle);
            Choose(folder);
            await System.Windows.Threading.Dispatcher.Yield(System.Windows.Threading.DispatcherPriority.ApplicationIdle);
            Need(projectPath == expected && ShaderEditing && sourcePath == GuestShaders.Fragment &&
                !CodeEditor.IsReadOnly && HasPipeline(project) && PipelinePanel.IsExpanded && !playtestRunning,
                "editable copy and pipeline");
            var copy = project!;
            var actualId = copy.Manifest["projectGuid"]?.ToString();
            Need(!string.IsNullOrEmpty(actualId) && ids.Add(actualId), "independent project identity");
            Need(keys.All(k => original.Entries[k].SequenceEqual(copy.Entries[k])), "source and technique match sample");
            string pristine = copy.ReadText(GuestShaders.Fragment);
            CaptureValueForm(this, output, $"cinematic-{language}.png");
            CodeEditor.Document.Insert(CodeEditor.Document.TextLength, note);
            Need(copy.ReadText(GuestShaders.Fragment) == pristine + note, "editable GLSL");
            UndoShader(ShaderUndo, new RoutedEventArgs());
            Need(copy.ReadText(GuestShaders.Fragment) == pristine, "undo edit");
            if (modified) Save(false);
            string untouched = ProjectArchive.FileHash(expected);
            try { Choose(folder); throw new InvalidOperationException("Existing copy replaced."); }
            catch (IOException) { }
            Need(project?.Manifest["projectGuid"]?.ToString() == actualId && ProjectArchive.FileHash(expected) == untouched,
                "no replacement");
        }
        foreach (var (title, id, variant) in new[] {
            (StudioLookTitle, StudioLookMenuId, QuickVariant.StudioV2),
            (LunaTitle, LunaMenuId, QuickVariant.LunaV2) })
        {
            var template = ShaderSample(title) ?? throw new FileNotFoundException(title);
            var fingerprint = ProjectArchive.FileHash(template);
            var snapshot = ReadShaderSample(template);
            var copy = CreateShaderProject("My shader", "Studio", variant);
            Need(copy.Manifest["name"]?.ToString() == "My shader" &&
                keys.All(k => snapshot.Entries[k].SequenceEqual(copy.Entries[k])), "Quick start " + title);
            var expected = ShaderStarterDestination(output, title);
            Choose(output, id);
            await System.Windows.Threading.Dispatcher.Yield(System.Windows.Threading.DispatcherPriority.ApplicationIdle);
            Need(SameProject(projectPath, expected) && ShaderEditing &&
                sourcePath == GuestShaders.Fragment && !CodeEditor.IsReadOnly && HasPipeline(project) &&
                keys.All(k => snapshot.Entries[k].SequenceEqual(project!.Entries[k])) &&
                project!.Manifest["projectGuid"]?.ToString() is { Length: > 0 } unique &&
                unique != snapshot.Manifest["projectGuid"]?.ToString() && ids.Add(unique) &&
                ProjectArchive.FileHash(template) == fingerprint, "editable independent copy of " + title);
            CaptureValueForm(this, output, $"sample-{variant}.png");
            if (variant == QuickVariant.StudioV2) await SmokeStudioProfiles(output, expected, snapshot);
            else Need(studioProfileButton?.IsVisible != true, "unrelated sample has no Studio Look performance controls");
        }
        Need(ProjectArchive.FileHash(prior) == priorHash && ProjectArchive.FileHash(sample) == digest, "inputs unchanged");
        File.WriteAllText(Path.Combine(output, "cinematic-pass.json"), JsonSerializer.Serialize(new
        {
            digest, copies = ids.Count - 1, preservedSources = keys, languages = new[] { "nl", "en" },
            cancelPreservedEdit = true, refusedOverwrite = true, launched = false
        }));
    }

    private async Task CheckShaderStarters(string output, string language)
    {
        static void Check(bool ok, string detail)
        {
            if (!ok) throw new InvalidDataException("Shader starters · " + detail);
        }
        static async Task Layout(QuickStartWindow window)
        {
            await System.Windows.Threading.Dispatcher.Yield(System.Windows.Threading.DispatcherPriority.ApplicationIdle);
            window.UpdateLayout();
        }
        var available = ShaderStarterTitles.Where(t => ShaderSample(t) != null).ToArray();
        var picker = new QuickStartWindow(this, ShortcutTip, [], available) { ShowActivated = false };
        picker.SetParent(output);
        picker.ShowSetup(QuickGoal.Shader);
        if (language == "nl") { picker.Width = 780; picker.Height = 485; picker.FontSize = 16; }
        picker.Show();
        try
        {
            await Layout(picker);
            var choices = picker.Variants.Children.OfType<RadioButton>().Concat(picker.Blanks.Children.OfType<RadioButton>())
                .ToDictionary(b => (QuickVariant)b.Tag);
            foreach (var (variant, title, v2) in QuickStartWindow.ShaderTemplates)
            {
                if (ShaderSample(title) is not { } sample) continue;
                var button = choices[variant];
                button.IsChecked = true;
                Check(picker.ShaderKind == variant && picker.PreviewNote.Text == button.Content.ToString() &&
                    picker.Preview.Content != null && !picker.IsAtmosphere, "choice " + title);
                if (language != "en") continue;
                string hash = ProjectArchive.FileHash(sample);
                var template = ReadShaderSample(sample);
                var copy = CreateShaderProject("Copy " + variant, "Studio QA", variant);
                var file = GuestWorkspace.CreateRecovered(copy, Path.Combine(output, "picker-" + variant, "Copy.slyn"));
                var saved = ProjectDisk.Open(file).Archive;
                Check(HasPipeline(saved) == v2 && GuestShaders.Present(saved) &&
                    template.Entries.Where(x => x.Key.StartsWith("src/", StringComparison.Ordinal))
                        .All(x => saved.Entries[x.Key].AsSpan().SequenceEqual(x.Value)) &&
                    template.Manifest["projectGuid"]?.ToString() != saved.Manifest["projectGuid"]?.ToString() &&
                    ProjectArchive.FileHash(sample) == hash, "source copy " + title);
            }
            foreach (var variant in new[] { QuickVariant.Afterglow, QuickVariant.BlueHour })
            {
                choices[variant].IsChecked = true;
                await Layout(picker);
                Check(picker.IsAtmosphere && picker.ShaderKind == variant && picker.Preview.Content is Grid &&
                    picker.Requirements.Text.Contains("v_canal") && choices.Values.Count(b => b.IsChecked == true) == 1,
                    "native preview " + variant);
                string file = Path.Combine(output, $"picker-{variant}-{language}.slyn");
                var draft = ProjectArchive.Create(variant.ToString(), "Studio QA", "");
                var bytes = VeniceProfile(variant);
                SetVeniceProfile(draft, bytes);
                draft.SaveChecked(file, null);
                var saved = ProjectDisk.Open(file).Archive;
                Check(HasPairedVeniceProfile(saved) && !GuestWorkspace.IsGuest(saved) &&
                    saved.Entries[SafeHouseNativeWorldProject.AtmosphereKey("USA", VeniceCanal)].AsSpan().SequenceEqual(bytes),
                    "reopen atmosphere " + variant);
                var values = System.Text.Json.Nodes.JsonNode.Parse(bytes)!.AsObject();
                values["waterReflection"] = 0.41;
                SetVeniceProfile(saved, JsonSerializer.SerializeToUtf8Bytes(values));
                Check(HasPairedVeniceProfile(saved) &&
                    !saved.Entries[SafeHouseNativeWorldProject.AtmosphereKey("Europe", VeniceCanal)].AsSpan().SequenceEqual(bytes),
                    "edit water " + variant);
            }
            choices[QuickVariant.AfterglowWorlds].IsChecked = true;
            await Layout(picker);
            Check(picker.IsAtmosphere && picker.Requirements.Text.Contains("38") &&
                picker.Preview.Content is Grid, "all-level environment choice");
            var worlds = AfterglowProfiles.Worlds;
            var multi = ProjectArchive.Create("Afterglow Worlds","SlyForge",
                "38 level palettes with the original Venice canal water. Use one environment per level.");
            multi.Manifest["category"] = "world";
            var canal = VeniceProfile(QuickVariant.Afterglow);
            AfterglowProfiles.AddToNewProject(multi,canal);
            string environmentPath = Path.Combine(output,"Afterglow-Worlds-"+language+".slyn");
            multi.SaveChecked(environmentPath,null);
            var reloaded = ProjectDisk.Open(environmentPath).Archive;
            Check(worlds.Length==38 && worlds.All(w=>AfterglowProfiles.Paired(reloaded,w)), "all paired profiles");
            string mod = Path.Combine(output,"Afterglow-Worlds-"+language+".sly3mod");
            var game = new SafeHouseInstallations.Installation(output,output,language=="nl"?"Europe":"USA",null,worlds);
            await SafeHouseWorldMods.Build(game,[],reloaded.Manifest,new Dictionary<string,byte[]>(),mod,
                assetEntries:reloaded.Entries,shareAtmosphere:true);
            var imported = ProjectArchive.Load(mod);
            foreach (var w in worlds)
            {
                string key = SafeHouseNativeWorldProject.AtmosphereKey(game.Region,w);
                var payload = imported.Entries[key];
                using var settings = JsonDocument.Parse(payload);
                Check(AfterglowProfiles.Paired(imported,w) && reloaded.Entries[key].AsSpan().SequenceEqual(payload) &&
                    (w.Record == 4 ? canal.AsSpan().SequenceEqual(payload) :
                     !settings.RootElement.GetProperty("water").GetBoolean() &&
                     !settings.RootElement.TryGetProperty("waterCenter",out _)), "water isolation " + w.Code);
            }
            if (language=="en")
                Check(ProjectArchive.FileHash(mod)==ProjectArchive.FileHash(Path.Combine(output,"Afterglow-Worlds-nl.sly3mod")),
                    "byte-identical regional exports");
            var desert = worlds.Single(w=>w.Record==8);
            var changed = JsonSerializer.SerializeToUtf8Bytes(new { version=1,world=8,exposure=.25 });
            AfterglowProfiles.SetPair(imported,desert,changed);
            Check(AfterglowProfiles.Paired(imported,desert) &&
                imported.Entries[SafeHouseNativeWorldProject.AtmosphereKey("USA",desert)].AsSpan().SequenceEqual(changed) &&
                imported.Entries[SafeHouseNativeWorldProject.AtmosphereKey("USA",VeniceCanal)].AsSpan().SequenceEqual(canal),
                "edits scoped to selected level");
            picker.ChooseFolder.BringIntoView();
            await Layout(picker);
            var label = picker.ChooseFolderLabel;
            var point = label.TranslatePoint(new Point(), picker.Scroll);
            Check(label.IsVisible && label.ActualWidth >= label.DesiredSize.Width - 1 &&
                label.ActualHeight >= label.DesiredSize.Height - 1 && point.X >= -1 && point.Y >= -1 &&
                point.X + label.ActualWidth <= picker.Scroll.ViewportWidth + 1 &&
                point.Y + label.ActualHeight <= picker.Scroll.ViewportHeight + 1 && picker.Scroll.ScrollableWidth < 1,
                "folder button visible " + language);
            CaptureValueForm(picker, output, $"shader-starters-{language}.png");
        }
        finally { picker.Close(); }
    }

    private static void CaptureCinematicMenu(ContextMenu menu, string path)
    {
        var dpi = VisualTreeHelper.GetDpi(menu);
        var bmp = new RenderTargetBitmap((int)Math.Ceiling(menu.ActualWidth * dpi.DpiScaleX),
            (int)Math.Ceiling(menu.ActualHeight * dpi.DpiScaleY), dpi.PixelsPerInchX, dpi.PixelsPerInchY, PixelFormats.Pbgra32);
        bmp.Render(menu);
        var encoder = new PngBitmapEncoder();
        encoder.Frames.Add(BitmapFrame.Create(bmp));
        using var output = File.Create(path);
        encoder.Save(output);
    }
}
