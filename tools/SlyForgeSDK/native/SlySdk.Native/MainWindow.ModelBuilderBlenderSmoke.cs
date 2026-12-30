using System.IO;
using System.Text;
using System.Text.Json.Nodes;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Threading;

namespace SlySdk.Native;

public partial class MainWindow
{
    private async Task SmokeBlenderBuilder(string output)
    {
        var proof = new List<string>();
        var folder = Directory.CreateDirectory(Path.Combine(output,"working-"+Guid.NewGuid().ToString("N"))).FullName;
        bool interactive = Environment.GetCommandLineArgs().Contains("--with-blender-ui");
        foreach (var language in new[] { "nl","en" })
        {
            Run("language-"+language);
            Run("home");
            await Dispatcher.Yield(DispatcherPriority.ApplicationIdle);
            var original = project;
            bool pending = modified;
            var observer = Dispatcher.InvokeAsync(async () =>
            {
                var editor = OwnedWindows.OfType<ModelBuilderWindow>().Single();
                try
                {
                    await editor.VerifyBlenderBuilder(folder,proof,interactive,filename => CaptureValueForm(editor,output,filename));
                }
                finally { editor.CancelBlankSmoke(); }
            },DispatcherPriority.ApplicationIdle);
            WelcomeModelButton.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
            if (observer.Abort()) throw new InvalidDataException("Model Builder did not open.");
            await observer.Task.Unwrap();
            if (project != original || modified != pending) throw new InvalidDataException("The draft modified the host project.");
        }
        await File.WriteAllLinesAsync(Path.Combine(output,"blender-builder-pass.txt"),proof);
    }
}

public partial class ModelBuilderWindow
{
    // Only the explicit smoke command runs this script, on a fresh test-owned
    // file. The user's Blender process has no script and no automatic shutdown.
    private const string BlenderSmokeEdit = """
        import bpy, json, os
        from pathlib import Path
        def edit():
            try:
                assert not any(obj.type == 'MESH' for obj in bpy.context.scene.objects), "Blank file had a mesh"
                ui = not bpy.app.background
                if ui:
                    assert any(area.type == 'VIEW_3D' for win in bpy.context.window_manager.windows for area in win.screen.areas)
                bpy.ops.mesh.primitive_cube_add(size=1.0, location=(1.25, 0, 0))
                bpy.context.object.name = "From Blender"
                bpy.context.preferences.filepaths.save_version = 0
                assert 'FINISHED' in bpy.ops.wm.save_as_mainfile(filepath=bpy.data.filepath, check_existing=False)
                Path(os.environ["SLYFORGE_RESULT"]).write_text(json.dumps({
                    "blender": bpy.app.version_string, "ui": ui, "file": bpy.data.filepath
                }), encoding="utf-8")
            finally:
                if not bpy.app.background:
                    bpy.ops.wm.quit_blender()
        if bpy.app.background:
            edit()
        else:
            bpy.app.timers.register(edit, first_interval=2)
        """;

    internal async Task VerifyBlenderBuilder(string folder,List<string> proof,bool interactive,Action<string> capture)
    {
        var language = english ? "en" : "nl";
        void Check(bool success,string label)
        {
            if (!success) throw new InvalidDataException(language+" · "+label+" · "+BuilderStatus.Text);
            proof.Add("PASS "+language+" · "+label);
        }
        void Inside(FrameworkElement child)
        {
            var root = (FrameworkElement)Content;
            var p = child.TranslatePoint(default,root);
            Check(child.IsVisible && child.ActualWidth >= 20 && p.X >= -1 && p.Y >= -1 &&
                p.X + child.ActualWidth <= root.ActualWidth + 1 && p.Y + child.ActualHeight <= root.ActualHeight + 1,
                child.Name+" fits at "+Width+" × "+Height);
        }
        static void Click(Button button) => button.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
        ModelBuilderDocument Snapshot() => CaptureRecoveryModel() ?? throw new InvalidDataException("No draft.");
        var exe = blenderExe ?? throw new FileNotFoundException("Blender not installed.");
        Width = MinWidth;
        Height = MinHeight;
        FontSize = 16;
        UpdateLayout();
        Check(parts.Length == 0 && BlenderOpen.IsEnabled && BlenderTools.IsEnabled && !BlenderPull.IsVisible,
            "Blank scene, manual Blender launch only");
        Inside(BlenderOpen);
        Inside(BlenderTools);
        Inside(SaveModel);
        Check(ViewportGrid.ActualHeight >= 130,"Usable compact viewport");
        capture("builder-blender-blank-"+language+".png");
        if (english)
        {
            var source = Path.Combine(folder,"builder.glb");
            var expected = ModelBuilderDocument.Blank(true) with
            {
                Parts = [ModelBuilderDocument.Primitive(ModelBuilderShape.Wedge,"Wedge",0)], PreservePartPivots = true
            };
            await File.WriteAllBytesAsync(source,expected.BuildGlb());
            await ImportBlenderFile(source,(_,_) => true);
            Check(parts is [{ Name:"Wedge" }] && !BlenderPull.IsVisible,"Direct GLB import");
            Click(UndoEdit);
            Check(parts.Length == 0,"Undo GLB import");
            await VerifyBlenderBindings(folder,Check);
            return;
        }

        string blank = Path.Combine(folder,"first model.blend");
        bool prepared = false;
        await PrepareBlenderCopy(blank,(app,path) => prepared = app == exe && path == blank);
        UpdateLayout();
        Check(prepared && parts.Length == 0 && File.Exists(blank) && !dirty,"Created a new empty .blend without changing the model");
        Inside(BlenderPull);
        Inside(BlenderTools);
        Inside(BlenderOpen);
        var original = File.ReadAllBytes(blank);
        await PrepareBlenderCopy(blank,(_,_) => prepared = false);
        Check(prepared && File.ReadAllBytes(blank).AsSpan().SequenceEqual(original),"No overwrite of an existing .blend");

        var marker = await ModelBuilderBlender.RunAsync(exe,blank,BlenderSmokeEdit,"proof.json",8192,
            CancellationToken.None,background:!interactive);
        var result = JsonNode.Parse(marker)!;
        Check(result["ui"]?.GetValue<bool>() == interactive && result["file"]?.GetValue<string>() is { } opened &&
            string.Equals(Path.GetFullPath(opened),Path.GetFullPath(blank),StringComparison.OrdinalIgnoreCase),
            $"Blender {result["blender"]} saved a new cube · "+(interactive ? "real UI with 3D viewport" : "background process"));
        await File.WriteAllTextAsync(Path.Combine(folder,"blender.json"),Encoding.UTF8.GetString(marker));
        await ImportBlenderFile(blank,(_,_) => true);
        Check(parts is [{ Name:"From Blender" }] && Math.Abs(parts[0].Translation.X-1.25) < .001 &&
            MeshVisual.Content?.Bounds.IsEmpty == false,"Pulled Blender geometry and its real position");
        UpdateLayout();
        capture("builder-blender-pull-compact.png");
        Click(UndoEdit);
        Check(parts.Length == 0 && !SaveModel.IsEnabled,"Undo pull to blank");
        Click(RedoEdit);
        Check(parts is [{ Name:"From Blender" }],"Redo pull");
        Click(UndoEdit);
        Width = 1280;
        Height = 800;
        FontSize = 13;
        UpdateLayout();
        Click(AddBox);
        PosX.Text = "0.375";
        var before = Snapshot();
        string built = Path.Combine(folder,"builder model.blend");
        await PrepareBlenderCopy(built,(_,_) => { });
        Check(File.Exists(built) && Snapshot().Encode().SequenceEqual(before.Encode()),"Nonempty working copy includes pending inspector edits without committing");
        await ImportBlenderFile(built,(_,_) => false);
        Check(Snapshot().Encode().SequenceEqual(before.Encode()),"Declining replacement preserves the draft");
        await ImportBlenderFile(built,(_,_) => true);
        Check(parts is [{ ImportedMesh:true }] && Math.Abs(parts[0].Translation.X-.375) < .001,
            "Built mesh survived the Blender .blend round trip");
        Click(UndoEdit);
        Check(Snapshot().Encode().SequenceEqual(before.Encode()),"Undo restores unapplied transform and original primitive");
        await ApplyBlenderTool("Bevel",BlenderBackend.Tool.Bevel,35);
        Check(parts[0].Topology is { Length: > 12 } && parts[0].Hex == before.Parts[0].Hex,"Real Blender bevel adds triangles and keeps the material");
        UpdateLayout();
        capture("builder-blender-bevel.png");
        var bevel = Snapshot().Encode();
        Click(UndoEdit);
        Check(Snapshot().Encode().SequenceEqual(before.Encode()),"Undo Blender bevel exactly");
        Click(RedoEdit);
        Check(Snapshot().Encode().SequenceEqual(bevel),"Redo Blender bevel exactly");
        Click(UndoEdit);
        await ApplyBlenderTool("Smart UV",BlenderBackend.Tool.Unwrap,3);
        Check(UvOpen && parts[0].Topology is { Length: 12 } &&
            !ModelBuilderDocument.Mesh(parts[0]).Geometry.TextureCoordinates.SequenceEqual(
                ModelBuilderDocument.Mesh(before.Parts[0]).Geometry.TextureCoordinates),"Blender smart UV changed the actual map");
        UpdateLayout();
        capture("builder-blender-uv.png");
        Click(UndoEdit);
        Check(Snapshot().Encode().SequenceEqual(before.Encode()),"Undo UV exactly");
        var invalid = Path.Combine(folder,"bad.glb");
        await File.WriteAllBytesAsync(invalid,"not a glb"u8.ToArray());
        var count = undo.Count;
        await ImportBlenderFile(invalid,(_,_) => true);
        Check(undo.Count == count && Snapshot().Encode().SequenceEqual(before.Encode()),"Invalid import preserves model and history");
    }

    private async Task VerifyBlenderBindings(string folder,Action<bool,string> check)
    {
        var doors = new ModelBuilderDocument("Door", [
            ModelBuilderDocument.Primitive(ModelBuilderShape.Box,"Door",0),
            ModelBuilderDocument.Primitive(ModelBuilderShape.Box,"Door_2",1) with { Hex = "#23A581" }
        ], PreservePartPivots:true);
        var valid = doors.BuildGlb();
        byte[] Variant(Action<JsonObject> edit)
        {
            var root = GltfMaterialEdit.ReadDocument(valid,out int size);
            edit(root);
            return GltfMaterialEdit.WriteDocument(valid,size,root);
        }
        void Invalid(Action action,string label)
        {
            try { action(); }
            catch (InvalidDataException ex) when (RigSourcePicker.CanReport(ex)) { check(true,label); return; }
            throw new InvalidDataException("Unexpected acceptance of "+label);
        }
        Invalid(() => GltfMaterialEdit.EmbedGltf("null"u8.ToArray(),null),"Picker reports a null glTF root");
        Invalid(() => GltfMaterialEdit.ReadDocument(Convert.FromBase64String("Z2xURgIAAAAYAAAABAAAAEpTT05udWxs"),out _),
            "Picker reports a null GLB root");
        var shortHeader = valid.ToArray();
        shortHeader[8] ^= 4;
        Invalid(() => GltfMaterialEdit.ReadDocument(shortHeader,out _),"Picker reports an incorrect GLB length");
        var invalidMatrix = Variant(root =>
        {
            var node = root["nodes"]![0]!.AsObject();
            node.Remove("translation");
            node.Remove("scale");
            node.Remove("rotation");
            node["matrix"] = JsonNode.Parse("[1,0,0,0,0,1,0,0,0,0,1,0,0,0,null,1]");
        });
        Invalid(() => new RigWorkshopDocument(invalidMatrix),"Picker reports a null matrix component");
        Invalid(() => new RigWorkshopDocument(Variant(r => r["nodes"]![1]!["translation"]![2] = null)),
            "Picker reports a null position");

        byte[] Animate(string name = "Pulse",float time = 1f/60,float x = .5f,int node = 1) => Variant(root =>
        {
            var clip = new JsonObject { ["name"] = name, ["samplers"] = new JsonArray(), ["channels"] = new JsonArray() };
            root["animations"] = new JsonArray(clip);
            RigWorkshopDocument.AddTrack(root,clip,node,GltfAnimation.ChannelPath.Translation,
                [0,time,1f/30,1], [default,new(x,0,0,0),default,default]);
        });
        var source = Animate();
        var original = GltfModels.ReadAnimation(source);
        bool Kept(byte[] data) => BlenderStudioWindow.KeepsAnimations(source,original,data);
        check(Kept(source) && !Kept(Animate("Renamed")) && !Kept(Animate(time:1f/120)) &&
            !Kept(Animate(x:.75f)) && !Kept(Animate(node:0)) && !Kept(valid),
            "Check the only clip, its subframe key, position, target and presence");

        var bound = StudioGeometry.Read(valid,"Door",null);
        Commit(bound.Parts,0,separate:true);
        var state = CollectDocument().Encode();
        int history = undo.Count;
        var path = Path.Combine(folder,"siblings.glb");
        var split = (doors with { PreservePartPivots = false }).BuildGlb();
        var duplicate = Variant(r => r["nodes"]![1]!["name"] = "Door");
        check(StudioGeometry.Read(split,"Door",null).Parts is [{ Name:"Door" },{ Name:"Door_2" }],
            "Unbound multipart meshes still get useful display labels");
        foreach (var bad in new[] { split,duplicate })
        {
            await File.WriteAllBytesAsync(path,bad);
            bool prompted = false;
            await ImportBlenderFile(path,(_,_) => prompted = true);
            check(!prompted && BuilderStatus.Text == AmbiguousBindingError && undo.Count == history &&
                CollectDocument().Encode().SequenceEqual(state) && parts is [{ ImportSlot:0 },{ ImportSlot:1 }],
                "A generated label cannot inherit a sibling's binding or alter history");
        }
        var reversed = doors with { Parts = [doors.Parts[1],doors.Parts[0]] };
        await File.WriteAllBytesAsync(path,reversed.BuildGlb());
        await ImportBlenderFile(path,(_,_) => true);
        check(parts is [{ Name:"Door_2",ImportSlot:1 },{ Name:"Door",ImportSlot:0 }],
            "Distinct named meshes keep their slots when Blender reorders them");
        ChangeHistory(undo,redo);
        check(parts is [{ Name:"Door",ImportSlot:0 },{ Name:"Door_2",ImportSlot:1 }] &&
            CollectDocument().Encode().SequenceEqual(state),"Undo restores both bindings");
    }
}
