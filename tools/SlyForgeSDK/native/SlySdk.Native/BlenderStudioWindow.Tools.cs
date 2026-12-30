using System.IO;
using System.Windows;
using System.Windows.Controls;
using Microsoft.Win32;

namespace SlySdk.Native;

public partial class BlenderStudioWindow
{
    private static byte[] ReadBounded(string path,int max)
    {
        using var file = File.OpenRead(path);
        if (file.Length < 8 || file.Length > max)
            throw new InvalidDataException($"File outside supported size range (max {max / 1048576} MiB).");
        var data = new byte[file.Length];
        file.ReadExactly(data);
        return data;
    }
    private void OpenGlb(object sender,RoutedEventArgs e) => ChooseGlb(false);
    private void ReplaceJetpackBody(object sender,RoutedEventArgs e) => ChooseGlb(true);
    private void ChooseGlb(bool replaceBody) => Protect(() =>
    {
        if (replaceBody && !IsJetpack) return;
        var picker = new OpenFileDialog { Filter = "GLB|*.glb",CheckFileExists = true };
        if (picker.ShowDialog(this) != true) return;
        ImportGlb(picker.FileName,replaceBody);
    });

    private void ImportGlb(string path, bool replaceBody = false)
    {
        var bytes = ReadBounded(path,BlenderBackend.MaxGlb);
        var next = replaceBody && IsJetpack
            ? new Draft(bytes,current.Recipe with { Clip = -1, Flames = false },Jetpack:true)
            : Draft.Model(Path.GetFileNameWithoutExtension(path),bytes);
        Replace(next,true);
        ViewModel.IsChecked = true;
        TabModel.IsChecked = true;
        ShowMessage(next.Jetpack ? T("Jetpackmodel vervangen. Controleer de bevestiging.","Jetpack model replaced. Check the mount.")
            : T("GLB geopend in een bewerkbare kopie.","Opened an editable copy of the GLB."));
    }

    private void OpenExample(object sender,RoutedEventArgs e) => SelectTemplate(sender == DemoPro);
    private void StartShape(object sender,RoutedEventArgs e) => Protect(() =>
    {
        if (HasModel || sender is not Button { Tag:string tag, Content:string label } ||
            !Enum.TryParse<ModelBuilderShape>(tag,out var shape)) return;
        var model = new ModelBuilderDocument(label,[ModelBuilderDocument.Primitive(shape,label,0)],PreservePartPivots:true);
        ApplyGeometry(model,null);
    });

    private string? Output(string extension)
    {
        var name = string.Concat(current.Recipe.Name.Split(Path.GetInvalidFileNameChars())).Trim(' ','.');
        var picker = new SaveFileDialog { Filter = $"{extension.ToUpperInvariant()}|*.{extension}", DefaultExt = "." + extension,
            AddExtension = true, OverwritePrompt = true, FileName = (name.Length == 0 ? "Model" : name)+"."+extension };
        if (picker.ShowDialog(this) != true) return null;
        if (!Path.GetExtension(picker.FileName).Equals("." + extension,StringComparison.OrdinalIgnoreCase))
            throw new InvalidDataException(T($"Kies een .{extension}-bestand.",$"Choose a .{extension} file."));
        return picker.FileName;
    }
    private void Export(string file,byte[] data)
    {
        var temp = Path.Combine(Path.GetDirectoryName(file)!,".sf-"+Guid.NewGuid().ToString("N")+".tmp");
        try
        {
            using (var stream = new FileStream(temp,FileMode.CreateNew,FileAccess.Write,FileShare.None))
            {
                stream.Write(data);
                stream.Flush(true);
            }
            File.Move(temp,file,overwrite:true);
        }
        finally { if (File.Exists(temp)) File.Delete(temp); }
        ShowMessage(T("Model opgeslagen","Model saved") + "   ·   " + Path.GetFileName(file));
    }
    private void SaveGlb(object sender,RoutedEventArgs e) => Protect(() =>
    {
        if (HasModel && Output("glb") is { } path) ExportGlb(path);
    });
    private void ExportGlb(string path)
    {
        if (!HasModel) return;
        Export(path,current.Glb);
        if (!IsJetpack) { saved = current; Buttons(); }
    }
    private void SaveBlend(object sender,RoutedEventArgs e) => Protect(() =>
    {
        if (HasModel && blender != null && Output("blend") is { } path) _ = Transform(BlenderBackend.Tool.Blend,path);
    });
    private void Command(object sender,RoutedEventArgs e)
    {
        if (sender is Button {Tag: string tag} && Enum.TryParse<BlenderBackend.Tool>(tag,out var action))
            _ = Transform(action);
    }
    private void CancelWork(object sender,RoutedEventArgs e) => job?.Cancel();
    private async Task Transform(BlenderBackend.Tool action,string? destination = null)
    {
        if (job != null || !ready || !HasModel || (action == BlenderBackend.Tool.Pulse && !IsJetpack)) return;
        using var token = new CancellationTokenSource();
        job = token;
        double amount = action switch
        {
            BlenderBackend.Tool.Bevel => Bevel.Value,
            BlenderBackend.Tool.Reduce => Ratio.Value,
            BlenderBackend.Tool.Cube or BlenderBackend.Tool.Pack or BlenderBackend.Tool.Unwrap => UvSpace.Value,
            BlenderBackend.Tool.Pulse => 1,
            _ => 0
        };
        bool resume = playing;
        Resume(false);
        TopActions.IsEnabled = PartsPane.IsEnabled = InspectorFrame.IsEnabled = TimelineBar.IsEnabled =
            Actions.IsEnabled = ModelName.IsEnabled = false;
        Progress.Text = "Blender   ·   " + T("Model verwerken…","Processing model…");
        Busy.Visibility = Visibility.Visible;
        try
        {
            var result = await BlenderBackend.TransformAsync(current.Glb,action,amount,token.Token,blender);
            token.Token.ThrowIfCancellationRequested();
            if (destination != null) { Export(destination,result); return; }
            int index = current.Recipe.Clip;
            if (action == BlenderBackend.Tool.Pulse) index = 0;
            else if (animation != null && !KeepsAnimations(current.Glb,animation,result))
                throw new InvalidDataException(T("Blender heeft een clip, koppeling of sleutel gewijzigd.",
                    "Blender changed a clip, binding or keyframe."));
            Replace(current with { Glb = result, Recipe = current.Recipe with { Clip = index } });
            if (action is BlenderBackend.Tool.Cube or BlenderBackend.Tool.Pack or BlenderBackend.Tool.Unwrap)
                ViewUV.IsChecked = true;
            if (action == BlenderBackend.Tool.Pulse) resume = true;
            ShowMessage(T("Blender heeft het model bijgewerkt. Ctrl+Z om te herstellen.",
                "Blender updated the model. Press Ctrl+Z to undo."));
        }
        catch (OperationCanceledException)
        {
            ShowMessage(T("Geannuleerd. Het model is ongewijzigd.","Cancelled. The model is unchanged."));
        }
        catch (Exception issue)
        {
            ShowMessage(T("Model ongewijzigd. ","Model unchanged. ") + issue.Message,true);
        }
        finally
        {
            Busy.Visibility = Visibility.Collapsed;
            TopActions.IsEnabled = PartsPane.IsEnabled = InspectorFrame.IsEnabled = TimelineBar.IsEnabled =
                Actions.IsEnabled = ModelName.IsEnabled = true;
            job = null;
            Resume(resume);
        }
    }

    // Validate every clip even in the rest pose. Keep its ordinal so two clips
    // with the same display name cannot silently exchange their bindings.
    internal static bool KeepsAnimations(byte[] source,GltfAnimation before,byte[] result)
    {
        var oldNodes = GltfMaterialEdit.ReadDocument(source,out _)["nodes"]?.AsArray();
        var output = GltfMaterialEdit.ReadDocument(result,out _);
        var newNodes = output["nodes"]?.AsArray();
        if (oldNodes == null || newNodes == null || oldNodes.Count != newNodes.Count ||
            output["animations"]?.AsArray().Count != before.Clips.Length) return false;
        var after = GltfModels.ReadAnimation(result);
        for (int i = 0; i < oldNodes.Count; i++)
            if (oldNodes[i]?["name"]?.GetValue<string>() != newNodes[i]?["name"]?.GetValue<string>() ||
                before.ParentOf(i) != after.ParentOf(i)) return false;
        for (int i = 0; i < before.Clips.Length; i++)
        {
            var old = before.Clips[i];
            var next = after.Clips[i];
            if (old.Error != null || next.Error != null || old.Name != next.Name || old.Duration != next.Duration ||
                old.Channels.Length != next.Channels.Length) return false;
            for (int j = 0; j < old.Channels.Length; j++)
            {
                var a = old.Channels[j];
                var b = next.Channels[j];
                if (a.Node != b.Node || a.Path != b.Path || a.Step != b.Step ||
                    !a.Times.SequenceEqual(b.Times) || !a.Values.SequenceEqual(b.Values) ||
                    (a.OriginalValues == null) != (b.OriginalValues == null) ||
                    a.OriginalValues != null && !a.OriginalValues.SequenceEqual(b.OriginalValues!)) return false;
            }
        }
        return true;
    }

    private void EditGeometry(object sender,RoutedEventArgs e) => Protect(() =>
    {
        var authored = HasModel ? current.EditableSource() : ModelBuilderDocument.Blank(english) with { PreservePartPivots = true };
        if (authored != null && !string.IsNullOrWhiteSpace(current.Recipe.Name))
            authored = authored with { Name = current.Recipe.Name };
        var before = authored ?? StudioGeometry.Read(current.Glb,current.Recipe.Name,current.Builder);
        var after = ModelBuilderWindow.EditJetpack(this,before,english,jetpack:IsJetpack);
        if (after == null || after.Parts.Length == 0 || after.Encode().AsSpan().SequenceEqual(before.Encode())) return;
        ApplyGeometry(after,authored == null ? before : null);
    });

    private void ApplyGeometry(ModelBuilderDocument after, ModelBuilderDocument? imported)
    {
        var data = imported == null ? after.BuildGlb() : StudioGeometry.Apply(current.Glb,imported,after);
        var recipe = IsJetpack ? current.Recipe : current.Recipe with { Name = after.Name[..Math.Min(after.Name.Length,48)] };
        Replace(current with { Glb = data, Builder = after.Encode(), Recipe = recipe },true);
        ShowMessage(T("Onderdelen toegepast in het ontwerp.","Updated the parts in your design."));
    }

    private void EditMotion(object sender,RoutedEventArgs e) => Protect(() =>
    {
        if (!HasModel) return;
        var edited = RigWorkshop.EditAnimation(this,current.Glb,current.Recipe.Name,english,
            brush,current.Recipe.Clip,parts[selected].NodeOrdinal);
        if (edited is not { } change) return;
        Replace(current with { Glb = change.Data, Recipe = current.Recipe with { Clip = change.Clip } });
        TabMotion.IsChecked = true;
        Resume(true);
        ShowMessage(IsJetpack ? T("Clip gekoppeld aan de vliegactie.","Animation bound to flight.")
            : T("Animatie bijgewerkt.","Animation updated."));
    });
}
