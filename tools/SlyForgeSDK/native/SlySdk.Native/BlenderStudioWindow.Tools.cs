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
    private void OpenGlb(object sender,RoutedEventArgs e) => Protect(() =>
    {
        var picker = new OpenFileDialog { Filter = "GLB|*.glb",CheckFileExists = true };
        if (picker.ShowDialog(this) != true) return;
        var bytes = PlayerGlbBuffer.Pack(ReadBounded(picker.FileName,BlenderBackend.MaxGlb));
        var name = Path.GetFileNameWithoutExtension(picker.FileName);
        var r = current.Recipe with { Name = name[..Math.Min(name.Length,48)],Clip = -1,Flames = false };
        Replace(new(bytes,r),true);
        ViewModel.IsChecked = true;
        TabModel.IsChecked = true;
        ShowMessage(T("GLB geopend in een bewerkbare kopie.","Opened an editable copy of the GLB."));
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
        if (Output("glb") is { } path) Export(path,current.Glb);
    });
    private void SaveBlend(object sender,RoutedEventArgs e) => Protect(() =>
    {
        if (Output("blend") is { } path) _ = Transform(BlenderBackend.Tool.Blend,path);
    });
    private void Command(object sender,RoutedEventArgs e)
    {
        if (sender is Button {Tag: string tag} && Enum.TryParse<BlenderBackend.Tool>(tag,out var action))
            _ = Transform(action);
    }
    private void CancelWork(object sender,RoutedEventArgs e) => job?.Cancel();
    private async Task Transform(BlenderBackend.Tool action,string? destination = null)
    {
        if (job != null || !ready) return;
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
            else if (motion != null)
            {
                var animations = GltfModels.ReadAnimation(result);
                int found = Array.FindIndex(animations.Clips,c => c.Name == motion.Name);
                if (found >= 0) index = found;
                else if (animations.Clips.Length > 1)
                    throw new InvalidDataException(T("Blender heeft een clip hernoemd. Je model blijft ongewijzigd.",
                        "Blender renamed a clip. The existing model has been preserved."));
            }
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
        catch (Exception issue) { ShowMessage(issue.Message,true); }
        finally
        {
            Busy.Visibility = Visibility.Collapsed;
            TopActions.IsEnabled = PartsPane.IsEnabled = InspectorFrame.IsEnabled = TimelineBar.IsEnabled =
                Actions.IsEnabled = ModelName.IsEnabled = true;
            job = null;
            Resume(resume);
        }
    }

    private void EditGeometry(object sender,RoutedEventArgs e) => Protect(() =>
    {
        var before = StudioGeometry.Read(current.Glb, current.Recipe.Name,current.Builder);
        var after = ModelBuilderWindow.EditJetpack(this,before,english);
        if (after == null || after.Encode().AsSpan().SequenceEqual(before.Encode())) return;
        var data = StudioGeometry.Apply(current.Glb,before,after);
        Replace(current with { Glb = data, Builder = after.Encode() },true);
        ShowMessage(T("Onderdelen toegepast in het ontwerp.","Updated the parts in your design."));
    });
    private void EditMotion(object sender,RoutedEventArgs e) => Protect(() =>
    {
        var edited = RigWorkshop.EditAnimation(this,current.Glb,current.Recipe.Name,english,
            brush,current.Recipe.Clip,parts[selected].NodeOrdinal);
        if (edited is not { } change) return;
        Replace(current with { Glb = change.Data, Recipe = current.Recipe with { Clip = change.Clip } });
        TabMotion.IsChecked = true;
        Resume(true);
        ShowMessage(T("Clip gekoppeld aan de vliegactie.","Animation bound to flight."));
    });
}
