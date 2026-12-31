using System.IO;
using System.IO.Compression;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Input;
using System.Windows.Threading;

namespace SlySdk.Native;

public partial class MainWindow
{
    private async Task SmokeCampaign(string output)
    {
        output = Path.GetFullPath(output);
        Directory.CreateDirectory(output);
        var checks = new List<string>();
        void Expect(bool value, string what)
        {
            if (!value) throw new InvalidOperationException("Campaign · " + what);
            checks.Add("PASS " + what);
        }
        void Invalid(Action action, string what)
        {
            try { action(); }
            catch (InvalidDataException) { checks.Add("PASS " + what); return; }
            throw new InvalidOperationException("Expected rejection · " + what);
        }
        static void Click(Button b)
        {
            if (!b.IsEnabled) throw new InvalidOperationException("Disabled control " + b.Name);
            b.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
        }

        var root = Directory.CreateDirectory(Path.Combine(output, "Route-" + Guid.NewGuid().ToString("N")));
        var blank = CampaignDocument.Blank(true);
        var draft = CampaignProject.Save(Path.Combine(root.FullName, "Draft.slyn"), blank, true, null);
        Expect(draft.CanReplace && draft.Archive.ReadText(GuestWorkspace.CppMain).Contains("#error"), "blank draft saves with build guard");
        Invalid(() => CampaignSource.Project(blank, true), "blank release refused");
        var doc = CampaignDocument.Example(false);
        var file = Path.Combine(root.FullName, "Example.slyn");
        var archive = CampaignProject.Save(file, doc, false, null);
        var original = ProjectArchive.FileHash(file);
        Expect(archive.CanReplace && archive.Document.Encode().SequenceEqual(doc.Encode()), "portable .slyn round-trip");
        var external = CampaignProject.Read(file, false);
        var edited = CampaignDocument.Read(doc.Encode(), false);
        edited.Name += " 2";
        archive = CampaignProject.Save(file, edited, false, archive);
        bool refused = false;
        try { CampaignProject.Save(file, doc, false, external); }
        catch (IOException) { refused = true; }
        Expect(refused && ProjectArchive.FileHash(file) != original && ProjectArchive.FileHash(file) == archive.Revision,
            "stale writes rejected, newest project preserved");
        var defaults = archive.Archive.Snapshot();
        defaults.SetText("data/NativeScene.json", "[ ]\n");
        defaults.SetText("data/NativeTexturePack.json", "{ }\n");
        defaults.SaveChecked(file, archive.Revision);
        archive = CampaignProject.Read(file, false);
        Expect(archive.CanReplace, "empty scene and texture map are safe editor defaults");

        // Use the ordinary shell handlers. The modal callback runs after the
        // window loads, so this also detects accidental unpacking to C++.
        void OpenThroughShell(Action open, string expected, string replacement)
        {
            bool visited = false;
            Exception? failure = null;
            var pending = Dispatcher.InvokeAsync(() =>
            {
                var dialog = OwnedWindows.OfType<CampaignStudioWindow>().SingleOrDefault(w => w.IsVisible);
                if (dialog == null) return;
                visited = true;
                try
                {
                    Expect(dialog.CurrentFile?.PathName == file && dialog.GoalName.Text == expected, "shell reopened the saved route");
                    Expect(dialog.InputBindings.OfType<KeyBinding>().Any(b => b.Command == ApplicationCommands.Save &&
                        b.Key == Key.S && b.Modifiers == ModifierKeys.Control), "Ctrl+S mapped to campaign save");
                    dialog.GoalName.Text = replacement;
                    ApplicationCommands.Save.Execute(null, dialog.GoalName);
                    var stored = CampaignProject.Read(file, false);
                    Expect(stored.Document.Chapters[0].Missions[0].Goals[0].Label == replacement &&
                           stored.Archive.ReadText("data/NativeScene.json") == "[ ]\n" &&
                           stored.Archive.ReadText("data/NativeTexturePack.json") == "{ }\n",
                        "Ctrl+S updates one portable project and preserves empty editor data");
                }
                catch (Exception problem) { failure = problem; }
                finally { dialog.LoadFile(file); dialog.Close(); }
            }, DispatcherPriority.ApplicationIdle);
            open();
            if (!visited) pending.Abort();
            if (failure != null) throw failure;
            Expect(visited && !File.Exists(Path.Combine(root.FullName, GuestWorkspace.Marker)) &&
                !Directory.Exists(Path.Combine(root.FullName, "Example")), "no compulsory guest checkout");
        }
        OpenThroughShell(() => Open(file), "Fetch the lens", "Collect the mirror");
        var recent = settings.Recent.Single(entry => SameProject(entry.Path, file));
        OpenThroughShell(() => OpenRecentProject(recent), "Collect the mirror", "Bring the prism");
        OpenThroughShell(() => OpenAtStartup(file), "Bring the prism", "Light the lantern");
        archive = CampaignProject.Read(file, false);
        doc = archive.Document;
        var beforeBuild = ProjectArchive.FileHash(file);
        // The dashboard may resume a route. New Project must start independently.
        Expect(recentCampaign == file, "previous campaign available for resuming");
        bool sawWizard = false, sawBlank = false;
        DispatcherOperation? secondWindow = null;
        Exception? wizardError = null;
        var firstWindow = Dispatcher.InvokeAsync(() =>
        {
            var picker = OwnedWindows.OfType<QuickStartWindow>().Single(w => w.IsVisible);
            try
            {
                sawWizard = true;
                Click(picker.Goals.Children.OfType<Button>().Single(b => b.Tag is QuickGoal.Campaign));
                secondWindow = Dispatcher.InvokeAsync(() =>
                {
                    var fresh = OwnedWindows.OfType<CampaignStudioWindow>().Single(w => w.IsVisible);
                    try
                    {
                        sawBlank = fresh.CurrentFile == null && fresh.Document.Key != doc.Key &&
                            fresh.Document.Chapters.Count == 0 && !fresh.Export.IsEnabled;
                        Expect(fresh.Missions.Visibility == Visibility.Collapsed && fresh.Goals.Visibility == Visibility.Collapsed,
                            "A new campaign hides uneditable empty lists");
                        CaptureValueForm(fresh, output, "campaign-new.png");
                    }
                    catch (Exception issue) { wizardError = issue; }
                    finally { fresh.Close(); }
                }, DispatcherPriority.ApplicationIdle);
            }
            catch (Exception issue) { wizardError = issue; }
            finally { if (picker.IsVisible) picker.Close(); }
        }, DispatcherPriority.ApplicationIdle);
        Run("new");
        if (!sawWizard) firstWindow.Abort();
        if (!sawBlank) secondWindow?.Abort();
        if (wizardError != null) throw new InvalidOperationException("Campaign wizard", wizardError);
        Expect(sawWizard && sawBlank && recentCampaign == file && ProjectArchive.FileHash(file) == beforeBuild,
            "New campaign has a fresh identity, the previous campaign and its file stay intact");
        string work = GuestWorkspace.CreateRecovered(archive.Archive, Path.Combine(root.FullName, "Checkout", "Campaign.slyn"));
        var checkout = CampaignProject.Read(work, false);
        Expect(checkout.CanReplace && checkout.Workspace != null, "portable project opens in the ordinary C++ editor");
        checkout.Document.Chapters[1].Name = "Test \"B\" \\ safe";
        checkout = CampaignProject.Save(work, checkout.Document, false, checkout);
        var code = checkout.Archive.ReadText(GuestWorkspace.CppMain);
        Expect(code.Contains("Test \\\"B\\\" \\\\ safe") && code.Contains("testChapter = -1;") &&
            code.Contains("lv::usePortal") && code.Contains("job::setTask") && code.Contains("lv::setCheckpoint"),
            "checked source generation and manual release entry");
        var source = checkout.Workspace!.Safe(GuestWorkspace.CppMain);
        File.AppendAllText(source, "\n// external code\n");
        var changed = CampaignProject.Read(work, false);
        Expect(!changed.CanReplace, "edited C++ is protected");
        try { CampaignProject.Save(work, doc, false, changed); throw new InvalidOperationException("Replaced external source"); }
        catch (IOException) { Expect(File.ReadAllText(source).Contains("// external code"), "source preserved"); }

        foreach (var (bad, label) in new (Action<CampaignDocument>, string)[]
        {
            (d => d.Chapters.AddRange(Enumerable.Repeat(d.Chapters[0],3)), "zone overflow"),
            (d => d.Chapters[0].Missions.AddRange(Enumerable.Repeat(d.Chapters[0].Missions[0],8)), "mission overflow"),
            (d => d.Chapters[0].Missions[0].Goals.AddRange(Enumerable.Repeat(d.Chapters[0].Missions[0].Goals[0],8)), "task overflow"),
            (d => d.Chapters[0].Height[35]=4, "height overflow"),
            (d => d.Chapters[0].Start=36, "bad start"),
            (d => d.Chapters[0].Exit=d.Chapters[0].Start, "exit over start"),
            (d => d.Chapters[0].Missions[0].Goals[0].Cell=d.Chapters[0].Exit, "objective over exit"),
            (d => d.Chapters[0].Missions[0].Goals[0].Seconds=11, "duration overflow"),
            (d => d.Chapters[0].Missions[0].Name="a&b", "game markup"),
            (d => d.Chapters[0].Name="café", "unsupported game glyph"),
            (d => d.Chapters[0].Name=new string('x',32), "title would truncate"),
            (d => d.Version="1.2", "invalid version")
        })
        {
            var broken = CampaignDocument.Read(doc.Encode(), false);
            bad(broken);
            Invalid(() => CampaignSource.Project(broken, false), label);
        }

        foreach (bool nl in new[] { false, true })
        {
            var offline = new CampaignStudioWindow(this, nl, null,
                (_, _, _, _) => throw new InvalidOperationException("Offline F5 started a build"), _ => { })
            { ShowActivated = false, Width = 780, Height = 480 };
            try
            {
                offline.Show();
                offline.LoadFile(file);
                await Dispatcher.Yield(DispatcherPriority.ApplicationIdle);
                var key = new KeyEventArgs(Keyboard.PrimaryDevice, PresentationSource.FromVisual(offline)!,
                    Environment.TickCount, Key.F5) { RoutedEvent = Keyboard.PreviewKeyDownEvent };
                offline.RaiseEvent(key);
                offline.UpdateLayout();
                Expect(key.Handled && !offline.TestChapter.IsEnabled && offline.Export.IsEnabled &&
                    offline.StatusLine.Text.Contains(nl ? "Geen speltest gestart" : "No game is connected") &&
                    offline.TestHint.Text.Contains(nl ? "Koppel PAL of USA op Start" : "Connect PAL or USA on Start") &&
                    offline.StatusLine.Text != offline.TestHint.Text &&
                    Equals(offline.TestChapter.ToolTip, offline.TestHint.Text), "Offline F5 explains the missing game · " + offline.Title);
                Expect(offline.EditorScroll.HorizontalOffset < 1 && offline.EditorScroll.VerticalOffset < 1,
                    "Compact campaign opens on first column and first row · " + offline.Title);
                CaptureValueForm(offline, output, nl ? "campaign-offline-nl.png" : "campaign-offline-en.png");
            }
            finally { offline.Close(); }

            int? selected = null;
            var view = new CampaignStudioWindow(this, nl, nl ? "PAL" : "USA",
                (_, chapter, _, _) => { selected = chapter; return Task.FromResult("OK"); }, _ => { })
            { ShowActivated = false, Width = nl ? 1010 : 1140, Height = nl ? 635 : 790 };
            try
            {
                view.Show();
                await Dispatcher.Yield(DispatcherPriority.ApplicationIdle);
                Expect(view.Empty.IsVisible && !view.Export.IsEnabled, "empty project · " + view.Title);
                Click(view.FirstChapter);
                Click(view.UndoEdit);
                Expect(view.Document.Chapters.Count == 0, "undo add level");
                Click(view.RedoEdit);
                Expect(view.Document.Chapters.Count == 1, "redo add level");
                view.LoadFile(file);
                view.Chapters.SelectedIndex = 1;
                Click(view.TestChapter);
                Expect(selected == 1, "test selected chapter, independent of export");
                Click((Button)view.ChapterActions.Children[1]);
                Expect(view.Document.Chapters[0].Start == 25 && view.Chapters.SelectedIndex == 0, "reorder chapter and its portal");
                Click((Button)view.MissionActions.Children[0]);
                Click((Button)view.GoalActions.Children[0]);
                view.GoalName.Text = "Find the key";
                view.WaitTime.SelectedIndex = 3;
                Click((Button)view.MapTools.Children[1]);
                Click((Button)view.Map.Children[8]);
                var added = view.Document.Chapters[0].Missions[^1].Goals[^1];
                Expect(added.Cell == 26 && added.Label == "Find the key" && added.Seconds == 3, "map orientation, text and wait");
                Click((Button)view.MapTools.Children[2]);
                Click((Button)view.Map.Children[8]);
                Expect(!view.Export.IsEnabled && !view.TestChapter.IsEnabled, "route conflict prevents test and export");
                Click(view.UndoEdit);
                Expect(view.Export.IsEnabled && view.TestChapter.IsEnabled, "undo restores route");
                view.LoadFile(file);
                await Dispatcher.Yield(DispatcherPriority.ApplicationIdle);
                view.UpdateLayout();
                bool Fits(FrameworkElement element)
                {
                    var p = element.TranslatePoint(new Point(), view);
                    return p.X >= -1 && p.X + element.ActualWidth <= view.ActualWidth + 1 &&
                           p.Y >= -1 && p.Y + element.ActualHeight <= view.ActualHeight + 1 &&
                           element.IsVisible && element.ActualWidth > 0;
                }
                Expect(view.Missions.IsVisible && view.Goals.IsVisible, "Active chapter restores the lists · " + view.Title);
                Expect(view.Map.Children.Count == 36 && view.EditorScroll.ScrollableWidth < 2 &&
                    new[] { view.Export, view.SaveFile, view.ValidateRoute, view.RedoEdit, view.TestChapter }.All(Fits),
                    "header, scroll area and footer fit · " + view.Title);
                CaptureValueForm(view, output, nl ? "campaign-nl.png" : "campaign-en.png");
            }
            finally
            {
                // A failed assertion must not open the unsaved-changes prompt.
                view.LoadFile(file);
                view.Close();
            }
        }

        if (!Environment.GetCommandLineArgs().Contains("--campaign-ui-only"))
        {
            foreach (int? test in new int?[] { null, 1 })
            {
                var stage = root.CreateSubdirectory(test == null ? "Release" : "ChapterTest");
                var build = await Task.Run(() => CampaignProject.Build(stage, doc, false, test, _ => { }, CancellationToken.None));
                var sourceText = File.ReadAllText(Path.Combine(stage.FullName, "Source", "src", "main.cpp"));
                Expect(sourceText.Contains("testChapter = " + (test?.ToString() ?? "-1") + ";"), "selected entry point · " + stage.Name);
                using var package = ZipFile.OpenRead(build.Package);
                Expect(package.Entries.Select(item => item.FullName).Order().SequenceEqual(new[] { "binaries/main.wasm", "mod.json" }),
                    "one package without source or retail assets · " + stage.Name);
                var info = GuestLibrary.InspectBuild(build);
                Expect(info.Permissions.SequenceEqual(CampaignSource.Permissions) && !info.UiInput && !info.UsesCamera,
                    "exact reviewed grants · " + stage.Name);
                if (test == null)
                {
                    var destination = Path.Combine(root.FullName, "Export.sly3mod");
                    CopyGuestPackage(build, destination, path => ProjectDisk.CheckDestination(path, export: true));
                    Expect(ProjectArchive.FileHash(destination) == build.Sha256 && sourceText.Contains("Light the lantern") &&
                        !sourceText.Contains("// external code"), "export uses the reopened campaign and excludes unrelated C++ edits");
                }
                checks.Add(build.Package + " · SHA-256 " + build.Sha256);
            }
        }
        Expect(ProjectArchive.FileHash(file) == beforeBuild && File.ReadAllText(source).Contains("// external code") &&
            CampaignProject.Read(file, false).Document.Encode().SequenceEqual(doc.Encode()),
            "preview and export preserve project, objectives and separate source edits");
        File.WriteAllLines(Path.Combine(output, "campaign-pass.txt"), checks);
    }
}
