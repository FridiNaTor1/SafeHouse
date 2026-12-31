using System.IO;
using System.IO.Compression;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Controls.Primitives;
using System.Windows.Threading;

namespace SlySdk.Native;

public partial class MainWindow
{
    private static void CheckRigSource(bool ok, string step)
    {
        if (!ok) throw new InvalidOperationException("Rig sources · " + step);
    }

    private static void ClickRigSource(Button button)
    {
        CheckRigSource(button.IsVisible && button.IsEnabled, button.Name + " unavailable");
        button.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
    }

    private static async Task WaitRigSource(Func<bool> done, Func<string> error, int seconds = 12)
    {
        for (int i = 0; i < seconds * 25 && !done(); i++) await Task.Delay(40);
        CheckRigSource(done(), error());
    }

    private static void RigBounds(Window owner, params FrameworkElement[] controls)
    {
        owner.UpdateLayout();
        foreach (var control in controls)
        {
            var p = control.TranslatePoint(new Point(), owner);
            var clip = LayoutInformation.GetLayoutClip(control);
            // Viewport and timeline deliberately clip their children at their bounds.
            var area = new Rect(1, 1, Math.Max(0,control.ActualWidth - 2), Math.Max(0,control.ActualHeight - 2));
            CheckRigSource(control.IsVisible && control.ActualWidth > 0 && control.ActualHeight > 0 &&
                p.X >= -1 && p.Y >= -1 && p.X + control.ActualWidth <= owner.ActualWidth + 1 &&
                p.Y + control.ActualHeight <= owner.ActualHeight + 1 && (clip == null || clip.Bounds.Contains(area)),
                control.Name + " clipped at " + owner.ActualWidth + " × " + owner.ActualHeight);
        }
    }

    // Exercise the real modal routes. A failed assertion must also release any
    // nested picker so that automation can report the error instead of hanging.
    private async Task DriveRigSource(Action open, Func<RigSourcePicker, Task> visit)
    {
        var drive = Dispatcher.InvokeAsync(async () =>
        {
            try
            {
                var picker = OwnedWindows.OfType<RigSourcePicker>().SingleOrDefault(w => w.IsVisible)
                    ?? throw new InvalidOperationException("The command did not open the model chooser.");
                await visit(picker);
            }
            finally
            {
                foreach (var picker in OwnedWindows.OfType<RigSourcePicker>().Where(w => w.IsVisible).ToArray()) picker.Close();
                foreach (var editor in OwnedWindows.OfType<RigWorkshop>().Where(w => w.IsVisible).ToArray()) editor.CloseTest();
            }
        }, DispatcherPriority.Background);
        open();
        await drive.Task.Unwrap();
    }

    private async Task<RigWorkshop> OpenSmokeRigEditor(RigSourcePicker picker, int seconds = 12)
    {
        await WaitRigSource(() => OwnedWindows.OfType<RigWorkshop>().Any(w => w.IsVisible) ||
            picker.IsVisible && picker.Browse.IsEnabled, () => "editor timeout · " + picker.Status.Text, seconds);
        await Dispatcher.Yield(DispatcherPriority.Background);
        return OwnedWindows.OfType<RigWorkshop>().SingleOrDefault(w => w.IsVisible)
            ?? throw new InvalidOperationException("Rig editor unavailable · " + picker.Status.Text);
    }

    private async Task SmokeRigSources(string output)
    {
        var originalGames = installedGames;
        var originalGame = activeInstallation;
        // This smoke is intentionally independent of local game files and readers.
        installedGames = [];
        activeInstallation = null;
        try
        {
            Run("language-nl");
            Run("home");
            await DriveRigSource(() => WelcomeRigButton.RaiseEvent(new RoutedEventArgs(Button.ClickEvent)), async picker =>
            {
                CheckRigSource(picker.Heading.Text == "Kies een model" && picker.Editor == null, "welcome opens a chooser");
                picker.Width = 720;
                picker.Height = 460;
                ClickRigSource(picker.Characters);
                await Dispatcher.Yield(DispatcherPriority.Background);
                CheckRigSource(picker.Results.Items.Count == 0 && picker.GameFolder.IsVisible && !picker.OpenModel.IsEnabled,
                    "no connected game handling");
                RigBounds(picker, picker.Characters, picker.Project, picker.Objects, picker.GameFolder, picker.Sample,
                    picker.Search, picker.Browse, picker.Cancel, picker.OpenModel, picker.SampleLabel, picker.CharactersLabel,
                    picker.ProjectLabel, picker.ObjectsLabel, picker.BrowseLabel);
                CaptureValueForm(picker, output, "rig-sources-offline-nl.png");
                ClickRigSource(picker.Objects);
                picker.Search.Text = "Survey Jetpack";
                await WaitRigSource(() => picker.Results.SelectedItem is RigSourcePicker.Item { Label: "Survey Jetpack" },
                    () => "embedded offline object · " + picker.Status.Text);
                ClickRigSource(picker.Sample);
                var studio = await OpenSmokeRigEditor(picker);
                CheckRigSource(studio.ModelLabel == "Voorbeeld · Lamp" && studio.Bones.Items.Count == 4 &&
                    studio.OpenButton.IsVisible, "lamp opened explicitly");
                var close = Dispatcher.InvokeAsync(() =>
                {
                    var second = studio.OwnedWindows.OfType<RigSourcePicker>().Single(w => w.IsVisible);
                    try { ClickRigSource(second.Cancel); }
                    finally { if (second.IsVisible) second.Close(); }
                }, DispatcherPriority.Background);
                ClickRigSource(studio.OpenButton);
                await close;
                CheckRigSource(studio.IsVisible && studio.Bones.Items.Count == 4, "cancel keeps current editor");
            });

            Run("language-en");
            StartProject("Rig source checks", "SlyForge", false, includeSourceExamples:false);
            var plain = new ModelBuilderDocument("Panel", [ModelBuilderDocument.Primitive(ModelBuilderShape.Box, "Panel", 0)]).BuildGlb();
            var actor = RigWorkshopSample.Build();
            const string model = "assets/models/Motion-rig.glb";
            const string panel = "assets/models/Instrument-panel.glb";
            project!.Entries[model] = actor;
            project.Entries[panel] = plain;
            Show("assets");
            AssetSource.SelectedIndex = 0;
            RefreshBrowser();
            AssetTiles.SelectedItem = AssetTiles.Items.Cast<BrowserItem>().Single(x => x.Value == model);
            var local = Path.Combine(output, "Import-panel.glb");
            await File.WriteAllBytesAsync(local, plain);
            await DriveRigSource(() => RigWorkshopMenu.RaiseEvent(new RoutedEventArgs(MenuItem.ClickEvent)), async picker =>
            {
                CheckRigSource(picker.Heading.Text == "Choose a model" && picker.ModelName.Text == "Motion-rig" &&
                    picker.Results.Items.Count == 2, "menu honours the selected project GLB");
                picker.Search.Text = "not-a-match";
                CheckRigSource(picker.Results.Items.Count == 0 && !picker.OpenModel.IsEnabled, "empty filter blocks open");
                ClickRigSource(picker.ResetSearch);
                picker.Search.Text = "Motion";
                CheckRigSource(picker.Results.Items.Count == 1, "project search");
                await WaitRigSource(() => picker.ModelInfo.Text.Contains("4 joints") && picker.ModelInfo.Text.Contains("1 clip"),
                    () => "project skeleton and clip count before opening · " + picker.ModelInfo.Text);
                CaptureValueForm(picker, output, "rig-sources-project-en.png");
                ClickRigSource(picker.OpenModel);
                var studio = await OpenSmokeRigEditor(picker);
                studio.Width = 800;
                studio.Height = 530;
                await Dispatcher.Yield(DispatcherPriority.Background);
                RigBounds(studio, studio.OpenButton, studio.Export, studio.Save, studio.SaveProject,
                    studio.Library, studio.ShowRig, studio.View, studio.Timeline, studio.MoreClip, studio.MorePose, studio.KeyValue);
                CheckRigSource(studio.ReplaceProjectModel && studio.ModelLabel == "Motion-rig" && studio.Bones.Items.Count == 4 &&
                    studio.Timeline.Tracks.Any(track => track != null), "project skeleton and first animated joint");
                CheckRigCompactSelection(studio);
                CaptureValueForm(studio, output, "rig-sources-editor-compact-en.png");
                ClickRigSource(studio.MoreClip);
                ClickRigSource(studio.MorePose);
                CheckRigSource(studio.ClipName.IsVisible && studio.AddMotion.IsVisible && studio.Delete.IsVisible &&
                    studio.PastePose.IsVisible, "compact clip and pose tools remain accessible");
                ClickRigSource(studio.MoreClip);
                ClickRigSource(studio.MorePose);
                var replace = Dispatcher.InvokeAsync(async () =>
                {
                    var second = studio.OwnedWindows.OfType<RigSourcePicker>().Single(w => w.IsVisible);
                    try
                    {
                        second.OpenFile(Path.Combine(output, "missing-model.glb"));
                        await WaitRigSource(() => second.Browse.IsEnabled, () => "failed file did not release picker");
                        CheckRigSource(second.IsVisible && studio.IsVisible && second.Editor == null &&
                            second.Status.Text.Contains("missing-model.glb"), "failed open is atomic");
                        second.OpenFile(local);
                        await WaitRigSource(() => !second.IsVisible || second.Browse.IsEnabled, () => "import timeout");
                        CheckRigSource(second.Result?.Model.Key == local, "import · " + second.Status.Text);
                    }
                    finally { if (second.IsVisible) second.Close(); }
                }, DispatcherPriority.Background);
                ClickRigSource(studio.OpenButton);
                await replace.Task.Unwrap();
                await WaitRigSource(() => OwnedWindows.OfType<RigWorkshop>().Any(w => w.IsVisible && w != studio),
                    () => "source switch did not open a second editor");
                var next = OwnedWindows.OfType<RigWorkshop>().Single(w => w.IsVisible);
                CheckRigSource(!next.ReplaceProjectModel && next.ModelLabel == "Import-panel" && next.Bones.Items.Count == 1 &&
                    next.Hierarchy.Text == "PARTS", "import is a separate, animatable object");
                ClickRigSource(next.Save);
            });
            CheckRigSource(project.Entries[model].SequenceEqual(actor) && project.Entries[panel].SequenceEqual(plain) &&
                File.ReadAllBytes(local).SequenceEqual(plain) && ProjectRigItems().Length == 3, "source switch never replaced the previous project GLB");
            File.WriteAllText(Path.Combine(output, "rig-sources-pass.txt"),
                "PASS · welcome + menu · offline · explicit lamp · cancel · project search · joint selection · failed load · switch GLB · independent project copy · NL/EN");
        }
        finally { installedGames = originalGames; activeInstallation = originalGame; }
    }

    private async Task SmokeRigSourcesGame(string output, string region)
    {
        if (region.Equals("pal", StringComparison.OrdinalIgnoreCase)) region = "Europe";
        var game = installedGames.FirstOrDefault(g => g.Region.Equals(region, StringComparison.OrdinalIgnoreCase))
            ?? throw new InvalidOperationException("Missing local game edition · " + region);
        var previous = activeInstallation;
        var cache = characterCacheRoot;
        var report = new List<string>();
        var projects = new List<(ProjectDisk Disk,string Package)>();
        try
        {
            characterCacheRoot = Path.Combine(output, "private-preview");
            activeInstallation = game;
            Run(game.Region == "Europe" ? "language-nl" : "language-en");
            Run("home");
            await DriveRigSource(() => WelcomeRigButton.RaiseEvent(new RoutedEventArgs(Button.ClickEvent)), async picker =>
            {
                if (!picker.GameFolder.IsVisible) ClickRigSource(picker.Characters);
                await WaitRigSource(() => picker.Results.Items.Count > 0, () => picker.Empty.Text + " · " + picker.Status.Text, 60);
                picker.Search.Text = "Sly Cooper i_trainer";
                CheckRigSource(picker.Results.Items.Count == 1 && picker.Level.IsVisible && picker.Level.Items.Count > 0,
                    "multi-term level search");
                picker.Width = 720;
                picker.Height = 460;
                await Dispatcher.Yield(DispatcherPriority.Background);
                RigBounds(picker, picker.Characters, picker.Project, picker.Objects, picker.GameFolder, picker.Edition,
                    picker.Level, picker.Outfit, picker.Sample, picker.Catalog, picker.OpenModel, picker.Browse, picker.Search);
                CaptureValueForm(picker, output, "rig-sources-characters-" + game.Region + ".png");
                ClickRigSource(picker.OpenModel);
                var editor = await OpenSmokeRigEditor(picker, 180);
                CheckRigSource(editor.IsGameMotion && editor.Bones.Items.Count > 4 && editor.SaveMotionMod.IsVisible &&
                    !editor.Save.IsVisible && !editor.Export.IsVisible && !editor.SaveProject.IsVisible, "game motion isolation");
                if (!editor.LibraryPanel.IsVisible) ClickRigSource(editor.Library);
                int count = editor.LibraryItems.Items.Count;
                CheckRigSource(count > 10, "level animation list");
                foreach (var term in new[] { "ASEG 173","173","aseg 173 @696630","@696630" })
                {
                    editor.LibrarySearch.Text = term;
                    CheckRigSource(editor.LibraryItems.Items.Count == 1 && editor.LibraryOpen.IsEnabled &&
                        editor.LibraryStatus.Text.StartsWith("ASEG 173  ·  @696630",StringComparison.Ordinal),
                        "exact workshop identity " + term);
                }
                editor.LibrarySearch.Text = "ASEG 173 @556323";
                CheckRigSource(editor.LibraryItems.Items.Count == 0 && !editor.LibraryOpen.IsEnabled,
                    "mismatched clip and offset cannot open");
                editor.LibrarySearch.Text = "ASEG 751";
                CheckRigSource(editor.LibraryItems.Items.Count == 1, "unique original ASEG 751");
                CaptureValueForm(editor, output, "rig-sources-animations-" + game.Region + ".png");
                ClickRigSource(editor.LibraryOpen);
                await WaitRigSource(() => !editor.LibraryPanel.IsVisible || editor.LibraryOpen.IsEnabled,
                    () => "decode timeout · " + editor.LibraryStatus.Text, 40);
                CheckRigSource(!editor.LibraryPanel.IsVisible && editor.SaveMotionMod.IsEnabled && editor.PosePanel.IsEnabled,
                    "original clip binding · " + editor.LibraryStatus.Text + " " + editor.MotionTarget.Text);
                var doc = new RigWorkshopDocument(editor.Data);
                var clip = doc.Animation.Clips[editor.ActiveClip];
                var before = doc.Animation.Sample(clip, 0).Positions;
                var after = doc.Animation.Sample(clip, clip.Duration * .45).Positions;
                CheckRigSource(before.Zip(after).Any(parts => parts.First.Zip(parts.Second).Any(pair =>
                    (pair.First - pair.Second).Length > .000001)), "body vertices move");
                CaptureValueForm(editor, output, "rig-sources-rig-" + game.Region + ".png");
                var previous = editor.Data;
                editor.Time.Text = (clip.Duration * .415).ToString("G8", System.Globalization.CultureInfo.InvariantCulture);
                ClickRigSource(editor.Go);
                DragRigPoint(editor, editor.ActiveNode, new Vector(12, -9));
                CheckRigSource(editor.Data == previous, "game drag remains a preview until release");
                CaptureValueForm(editor, output, "rig-sources-drag-" + game.Region + ".png");
                editor.EndJointDrag(cancel:false);
                CheckRigSource(editor.Data != previous && editor.Timeline.Tracks[0]?.Times.Contains(editor.Timeline.Seconds) == true,
                    "game drag created a position key");
                var package = await editor.BuildMotionPackage(CancellationToken.None);
                var file = Path.Combine(output, package.Id + ".sly3mod");
                package.Save(file);
                using var zip = ZipFile.OpenRead(file);
                CheckRigSource(package.Aseg == 751 && package.TrackCount > 0 && zip.Entries.Count == 2 &&
                    zip.GetEntry(package.Entry) != null && !zip.Entries.Any(e => e.FullName.EndsWith(".glb")),
                    "changes-only package");
                report.Add($"PASS · {game.Region} · {editor.ModelLabel} · {count} clips · {editor.Bones.Items.Count} nodes · mesh motion · 3D drag · ASEG 751 · {package.TrackCount} changed tracks · {package.Regions}");
                var name = "resume-" + game.Region + "-" + Guid.NewGuid().ToString("N")[..8];
                CheckRigSource(editor.MotionProjectButton.IsVisible && editor.UnsavedMotionProject,
                    "mod export does not mark editable project as saved");
                var first = editor.StoreMotionProject(Path.Combine(output,name+"-one.slyn"));
                projects.Add((first,package.Id));
                CheckRigSource(!editor.UnsavedMotionProject, "single saved state");
                report.Add(await SmokeNativeMotionSet(editor, output, game.Region));
                editor.AutoKey.IsChecked = false;
                editor.Fps.SelectedIndex = 2;
                editor.Snap.IsChecked = true;
                editor.Snap.RaiseEvent(new RoutedEventArgs(ButtonBase.ClickEvent));
                var both = editor.StoreMotionProject(Path.Combine(output,name+"-two.slyn"),true);
                projects.Add((both,(await editor.BuildMotionSet(CancellationToken.None)).Id));
                CheckRigSource(!editor.UnsavedMotionProject && ProjectDisk.Matches(first.PathName,first.Revision,false),
                    "bundle saved as an independent copy");
                var prior = editor.Data;
                ClickRigSource(editor.Library);
                editor.LibraryScope.SelectedIndex = 3;
                CheckRigSource(editor.LibraryItems.Items.Count == 2, "edited includes both saved clips");
                editor.LibrarySearch.Text = "ASEG 751";
                CheckRigSource(editor.LibraryItems.Items.Count == 1 && editor.LibraryStatus.Text.StartsWith("ASEG 751 ",StringComparison.Ordinal),
                    "exact search still resolves a loaded clip");
                ClickRigSource(editor.LibraryCancel);
                CheckRigSource(editor.Data == prior && !editor.UnsavedMotionProject, "search does not rewrite the bundle");
                report.Add("PASS · exact ASEG and @offset · edited clips after save");
                report.Add(await editor.SmokeMotionReplacement(output,MotionProject.Read(first),MotionProject.Read(both)));
            });
            CheckRigSource(projects.Count == 2,"missing animation project fixtures");
            foreach (var (disk,id) in projects) report.Add(await SmokeResumeMotion(disk,id,output));
            report.Add(await SmokeMissingMotionSource(projects[0].Disk.PathName,output));
            File.WriteAllLines(Path.Combine(output, "rig-sources-game-" + game.Region + "-pass.txt"), report);
        }
        finally { activeInstallation = previous; characterCacheRoot = cache; }
    }
}
