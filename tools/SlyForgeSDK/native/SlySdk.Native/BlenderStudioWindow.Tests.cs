using System.IO;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Media;
using System.Windows.Media.Imaging;
using System.Windows.Media.Media3D;
using System.Windows.Threading;

namespace SlySdk.Native;

public partial class MainWindow
{
    private async Task SmokeModelStudio(string output)
    {
        if (Directory.EnumerateFileSystemEntries(output).Any())
            throw new IOException("Choose a new, empty results directory.");
        int testWorldRequests = 0;
        var evidence = new List<string>();
        void CheckEntry(Action open, bool jetpack)
        {
            bool checkedWindow = false;
            var probe = Dispatcher.InvokeAsync(() =>
            {
                var editor = OwnedWindows.OfType<BlenderStudioWindow>().Single();
                checkedWindow = editor.Design.Jetpack == jetpack && (jetpack
                    ? editor.Design.Glb.Length > 0 && editor.Design.Recipe.Name == "Astra Jetpack Pro"
                    : editor.Design.Glb.Length == 0 && !editor.Design.Recipe.Flames);
                editor.Close();
            }, DispatcherPriority.ApplicationIdle);
            open();
            probe.Abort();
            if (!checkedWindow) throw new InvalidDataException("Incorrect initial model for Model Studio entry.");
        }
        CheckEntry(() => WelcomeBlender.RaiseEvent(new RoutedEventArgs(Button.ClickEvent)),false);
        CheckEntry(OpenJetpackStudio,true);
        evidence.Add("Welcome opens a blank Model Studio. The explicit new jetpack command opens Astra Pro.");
        var pro = BlenderStudioWindow.Starter();
        var draft = BlenderStudioWindow.Starter(false);
        var reference = new Lazy<GadgetPreviewRig?>(LoadGadgetPreviewRig);
        (Model3DGroup?,Matrix3D) Place(SafeHouseGadgetModels.Attachment attachment) =>
            reference.Value is { } rig && rig.Joints.TryGetValue(attachment.Joint,out var joint)
                ? (rig.Character,GadgetPreviewPlacement(attachment,joint)) : (null,Matrix3D.Identity);
        bool Submit(BlenderStudioWindow owner,BlenderStudioWindow.Draft saved,bool copy)
        {
            draft = saved;
            ++testWorldRequests;
            return false; // Verify wiring without sending controls to a running game.
        }
        foreach (bool en in new[] { true,false })
        {
            var window = new BlenderStudioWindow(this,en,null,false,CreateSurfaceBrush,Place,Submit,Submit)
            {
                ShowActivated = false, ShowInTaskbar = false, WindowStartupLocation = WindowStartupLocation.Manual,
                Left = -28000, Top = -28000
            };
            await window.VerifyStudio(output,evidence);
        }
        if (testWorldRequests != 2) throw new InvalidDataException("Only the two explicit jetpack actions should submit a project.");
        var proPath = JetpackProject.Create(Path.Combine(output, "Astra Jetpack Pro", "Astra Jetpack Pro.slyn"),
            pro.Glb, pro.Recipe, pro.Builder);
        var proProject = ProjectArchive.Load(proPath);
        var proFiles = GuestBehavior.Assets("jetpack", "astra-jetpack-pro", true);
        if (proProject.Manifest["cover"]?.ToString() is not string cover ||
            !proProject.Entries.ContainsKey(cover) || !JetpackProject.Source(proProject).AsSpan().SequenceEqual(pro.Glb) ||
            proFiles.Skip(2).Take(3).Any(p => !proProject.Entries[p].AsSpan().StartsWith("RIFF"u8)) ||
            proProject.Entries[proFiles[1]].AsSpan().IndexOf("Astra flame R"u8) < 0)
            throw new InvalidDataException("Missing Pro cover, sound, source model or exhaust.");
        var savedSound = (byte[])proProject.Entries[proFiles[2]].Clone();
        proProject.Entries[proFiles[2]] = (byte[])proProject.Entries[proFiles[3]].Clone();
        JetpackProject.Apply(proProject, pro.Glb, pro.Recipe with { Strength = 1.25 });
        if (proProject.Entries[proFiles[2]].AsSpan().SequenceEqual(savedSound))
            throw new InvalidDataException("Model changes replaced a custom sound.");
        evidence.Add("Astra Pro source, dynamic exhaust, cover and three cues retained across edits.");
        string file = Path.Combine(output,"Astra Jetpack","Astra Jetpack.slyn");
        var path = JetpackProject.Create(file,draft.Glb,draft.Recipe,draft.Builder);
        var reopened = ProjectArchive.Load(path);
        if (!JetpackProject.Source(reopened).AsSpan().SequenceEqual(draft.Glb) ||
            JetpackProject.Read(reopened) is not { Clip:0, Flames:true } ||
            JetpackProject.BuilderDocument(reopened) is not { Length: >0 } ||
            reopened.Manifest["regions"]?.ToJsonString() != "[\"Europe\",\"USA\"]")
            throw new InvalidDataException("Editor source or region list missing from the new Jetpack.");
        evidence.Add("Saved and reopened a self-contained PAL + USA jetpack project.");
        var copy = reopened.Snapshot();
        var main = copy.ReadText("src/main.cpp") + "\n// custom thrust\n";
        copy.SetText("src/main.cpp",main);
        var tweak = draft.Recipe with { Color = "#FF8430",Strength = .8 };
        JetpackProject.Apply(copy,draft.Glb,tweak,draft.Builder);
        if (copy.ReadText("src/main.cpp") != main || JetpackProject.Read(copy)?.Color != tweak.Color)
            throw new InvalidDataException("Lost manual custom code on preset edit.");
        copy.SetText(JetpackProject.HeaderPath,"// edited");
        bool prevented = false;
        try { JetpackProject.Apply(copy,draft.Glb,draft.Recipe,draft.Builder); }
        catch (InvalidDataException) { prevented = true; }
        if (!prevented || copy.ReadText(JetpackProject.HeaderPath) != "// edited")
            throw new InvalidDataException("Overwrote an edited design header.");
        evidence.Add("Custom C++ preserved. Conflicting header edit blocked.");
        await File.WriteAllLinesAsync(Path.Combine(output,"checks.txt"),evidence.Select(line => "PASS " + line));
    }
}

public partial class BlenderStudioWindow
{
    internal async Task VerifyStudio(string folder, List<string> evidence)
    {
        string lang = english ? "en" : "nl";
        void Check(bool success,string label)
        {
            if (!success) throw new InvalidDataException($"{lang}: {label} · {Message.Text}");
            evidence.Add(lang + "   " + label);
        }
        async Task Shot(string name,int w,int h)
        {
            Width = w;
            Height = h;
            UpdateLayout();
            Fit();
            await Dispatcher.Yield(DispatcherPriority.ApplicationIdle);
            await Task.Delay(140);
            UpdateLayout();
            var root = (FrameworkElement)Content;
            var sz = new Size(root.ActualWidth,root.ActualHeight);
            foreach (var b in Tree(root).OfType<FrameworkElement>()
                .Where(x => x.IsVisible && (x is Button or RadioButton or CheckBox or ComboBox)))
            {
                var bounds = b.TransformToAncestor(root).TransformBounds(new Rect(b.RenderSize));
                if (bounds.Left < -2 || bounds.Right > sz.Width+2 || b.ActualWidth < 13 ||
                    (b is ContentControl { Content:string c } && c.Contains('|')))
                    throw new InvalidOperationException($"Clipped or untranslated control {b.Name}: {b} {bounds} in {sz}.");
            }
            var pic = new RenderTargetBitmap((int)Math.Ceiling(sz.Width),(int)Math.Ceiling(sz.Height),96,96,PixelFormats.Pbgra32);
            pic.Render(root);
            var encoder = new PngBitmapEncoder();
            encoder.Frames.Add(BitmapFrame.Create(pic));
            using var png = File.Create(System.IO.Path.Combine(folder,lang+"-"+name+".png"));
            encoder.Save(png);
            evidence.Add($"{lang}   {name}   {w} × {h}");
        }
        try
        {
            Show();
            bool Empty() => !HasModel && !IsJetpack && current.Glb.Length == 0 && current.Builder == null &&
                !current.Recipe.Flames && current.Recipe.Clip == -1 && rows.Length == 0 && geometry.Length == 0 &&
                PartList.Items.Count == 0 && CompactParts.Items.Count == 0 && ObjectModel.Content == null &&
                Exhaust.Content == null && Character.Content == null && lips.Length == 0 && jets.Length == 0 &&
                !playing && !timer.IsEnabled && animation == null && motion == null && !TabMotion.IsEnabled &&
                ViewModel.IsChecked == true && View.IsVisible && Floor.Visible && !TabUV.IsEnabled &&
                !GlbFile.IsEnabled && !BlendFile.IsEnabled && !StoreAsset.IsEnabled && !TimelineBar.IsEnabled &&
                !Launch.IsVisible && !SaveProject.IsVisible && !TabFx.IsVisible && EditParts.IsEnabled && AddCube.IsEnabled;
            void Click(Button button) => button.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
            Check(Empty() && !Dirty && !UndoButton.IsEnabled && !RedoButton.IsEnabled,
                "new model has only a grid and no sample, rig, clip or exhaust");
            string cubePath = Path.Combine(folder,lang+"-cube.glb");
            StartWorld(this,new());
            SaveAsset(this,new());
            ExportGlb(cubePath);
            Play(this,new());
            Check(Empty() && !File.Exists(cubePath) && !Dirty,"empty model blocks save, playback and playtest");
            await Shot("blank",1270,820);
            await Shot("blank-compact",816,554);

            var build = Dispatcher.InvokeAsync(() =>
            {
                var editor = OwnedWindows.OfType<ModelBuilderWindow>().Single();
                try
                {
                    Check(editor.PartList.Items.Count == 0 && !editor.SaveModel.IsEnabled &&
                        !editor.Title.Contains("jetpack",StringComparison.OrdinalIgnoreCase),
                        "parts editor starts empty with neutral controls");
                    Click(editor.AddCylinder);
                    Click(editor.SaveModel);
                }
                finally { if (editor.IsVisible) editor.Close(); }
            }, DispatcherPriority.ApplicationIdle);
            Click(EditParts);
            if (build.Abort()) throw new InvalidDataException("The parts editor did not open.");
            await build.Task;
            Check(!IsJetpack && rows.Length == 1 && current.EditableSource()?.Parts[0].Shape == ModelBuilderShape.Cylinder,
                "editable cylinder returned to the empty workspace");
            Click(UndoButton);
            Check(Empty() && !Dirty,"undo first part restores the original blank draft");
            Click(RedoButton);
            Check(rows.Length == 1 && GlbFile.IsEnabled && StoreAsset.IsEnabled,"redo first part");
            Click(UndoButton);
            Click(AddCube);
            Check(!RedoButton.IsEnabled && !IsJetpack && rows.Length == 1 && parts[0].Triangles == 12 &&
                !SaveProject.IsVisible && !Launch.IsVisible && !TabFx.IsVisible && Exhaust.Content == null,
                "direct cube starts an ordinary model");
            StartWorld(this,new());
            ExportGlb(cubePath);
            Check(!Dirty && File.ReadAllBytes(cubePath).AsSpan().SequenceEqual(current.Glb),"exported generic GLB");
            await Shot("cube",1270,820);
            NewModel();
            Click(DemoPro);
            ImportGlb(cubePath,replaceBody:true);
            Check(IsJetpack && Launch.IsVisible && parts.Length == 1 && Exhaust.Content == null && motion == null,
                "explicit replacement keeps jetpack controls without the sample animation or flames");
            Click(UndoButton);
            Check(IsJetpack && jets.Length == 2 && motion != null,"undo jetpack replacement");
            TabFx.IsChecked = true;
            ImportGlb(cubePath);
            Check(!IsJetpack && parts.Length == 1 && current.Recipe.Name == lang+"-cube" && !current.Recipe.Flames &&
                jets.Length == 0 && lips.Length == 0 && Exhaust.Content == null && motion == null && !timer.IsEnabled &&
                !Launch.IsVisible && !SaveProject.IsVisible && TabModel.IsChecked == true,
                "GLB import does not inherit the sample's jetpack behavior");
            TabUV.IsChecked = true;
            NewModel();
            Check(Empty() && UvDrawing.Children.Count == 0 && UvAlbedo.Source == null && !UvBoard.IsVisible,
                "new model clears the old UV preview");
            Click(DemoPro);
            Resume(false);
            Check(rows.Length == 33 && motion is { Channels.Length:21, Error:null } &&
                lips.Length == 2 && jets.Length == 2 && current.Recipe.Name == "Astra Jetpack Pro",
                "explicit Pro example with two animated exhausts");
            var rotated = Matrix3D.Identity;
            rotated.Rotate(new Quaternion(new Vector3D(0,1,0), -90));
            rotated.Translate(new Vector3D(10, -20, 85));
            var rear = MountView(new MatrixTransform3D(rotated));
            Check(rear.X < -1 && rear.Y > 0 && rear.Z > 0, "camera looks at the mounted jetpack face");
            Position.Value = .5;
            await Shot("pro",1270,820);
            TabFx.IsChecked = true;
            Thrust.Value = 2;
            await Shot("pro-compact",816,554);
            if (placement(current.Recipe.Attachment).Body != null)
            {
                ViewBody.IsChecked = true;
                await Shot("pro-mount",1180,760);
                var axis = ObjectModel.Transform.Transform(new Vector3D(0,0,1));
                Check(View.Camera is PerspectiveCamera camera && Vector3D.DotProduct(axis,camera.LookDirection) < 0,
                    "the rig cannot hide the jetpack behind its torso");
                ViewModel.IsChecked = true;
            }
            SelectTemplate(false);
            Resume(false);
            Check(current.Recipe.Name == "Astra Jetpack", "choose Classic template");
            UndoEdit(this,new());
            Check(current.Recipe.Name == "Astra Jetpack Pro", "undo template choice");
            RedoEdit(this,new());
            Position.Value = 0;
            undo.Clear();
            redo.Clear();
            Buttons();
            Check(rows.Length == 43 && motion is { Channels.Length:12, Error:null } && current.Recipe.Clip == 0,
                "43 body parts, 12 boost channels");
            Check(current.Builder?.Length > 0 && jets.Length == 2 && Exhaust.Content != null,"editable source and plume geometry");
            var baseline = current;
            int nozzle = Array.FindIndex(rows,r => r.Label == "Nozzle_L");
            Check(nozzle >= 0,"found nozzle");
            PartSearch.Text = "Nozzle";
            Check(PartList.Items.Count == 2,"part search");
            PartList.SelectedIndex = 0;
            PartSearch.Clear();
            Pick(nozzle);
            var idle = geometry[nozzle].Positions[0];
            Position.Value = .5;
            Check((geometry[nozzle].Positions[0]-idle).Length > .001,"real moving nozzle");
            await Shot("studio",1270,820);
            await Shot("compact",816,554);
            TabUV.IsChecked = true;
            await Shot("uv",1170,792);
            Check(ViewUV.IsChecked == true && UvDrawing.Children.Count > 10,"UV atlas plus selection");
            ColorValue.Text = "#FAD33E";
            Paint(this,new());
            Check(parts[nozzle].Color.R >= 248 && current.Glb != baseline.Glb,"recolor material");
            EditUv(new Button { Tag = "Rotate" }, new());
            Check(undo.Count == 2 && animation?.Clips[0].Channels.Length == 12,"UV edit keeps rig");
            UndoEdit(this,new());
            UndoEdit(this,new());
            Check(current.Glb.AsSpan().SequenceEqual(baseline.Glb),"exact undo to original bytes");
            RedoEdit(this,new());
            Check(parts[nozzle].Color.R >= 248,"redo material");
            UndoEdit(this,new());
            TabMotion.IsChecked = true;
            Rate.Value = 1.5;
            Check(current.Recipe.Speed == 1.5,"bind playback rate");
            await Shot("timeline",955,613);
            TabFx.IsChecked = true;
            Thrust.Value = 1.25;
            FxColor.Text = "#B278FF";
            FlameColor(this,new());
            Check(current.Recipe.Color == "#B278FF" && current.Recipe.Strength == 1.25,"tune particles");
            await Shot("effects",1180,761);
            ShowJet.IsChecked = false;
            ToggleJet(this,new());
            Check(!current.Recipe.Flames && Exhaust.Content == null,"disable effects");
            TabModel.IsChecked = true;
            mount[2].Text = "31,5";
            StoreMount();
            Check(Math.Abs(current.Recipe.Attachment.Offset[0]-.315) < .000001,"fractional mount edit");
            mount[0].Text = "999";
            StoreMount();
            Check(current.Recipe.Attachment.Joint == 61,"reject invalid joint");
            ResetMount(this,new());
            if (placement(current.Recipe.Attachment).Body != null)
            {
                ViewBody.IsChecked = true;
                Check(Character.Content != null,"user's local preview rig");
                await Shot("mount",1180,760);
                ViewModel.IsChecked = true;
            }
            Install(baseline,true);
            if (english && Environment.GetCommandLineArgs().Contains("--with-blender"))
            {
                await Transform(BlenderBackend.Tool.Pack);
                Check(!current.Glb.AsSpan().SequenceEqual(baseline.Glb) && motion is { Channels.Length:12 },
                    "Blender Pack preserved animation");
                await Transform(BlenderBackend.Tool.Bevel);
                Check(current.Glb.Length > baseline.Glb.Length && parts.Length == 43 && animation?.Clips.Length == 1,
                    "Blender bevel kept identity");
                var blend = System.IO.Path.Combine(folder,"Astra.blend");
                await Transform(BlenderBackend.Tool.Blend,blend);
                Check(File.Exists(blend) && new FileInfo(blend).Length > 1024,"saved native Blender file");
                ViewModel.IsChecked = true;
                await Shot("bevel",1280,800);
                Install(baseline,true);
                using var early = new CancellationTokenSource();
                early.Cancel();
                bool cancelled = false;
                try { await BlenderBackend.TransformAsync(baseline.Glb,BlenderBackend.Tool.Copy,0,early.Token); }
                catch (OperationCanceledException) { cancelled = true; }
                Check(cancelled && baseline.Glb.AsSpan().SequenceEqual(current.Glb),"cancellation leaves model intact");
            }
            StartWorld(this,new());
        }
        finally { closing = true; Close(); }
    }
}
