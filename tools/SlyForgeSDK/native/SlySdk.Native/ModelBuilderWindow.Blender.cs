using System.IO;
using System.Text.Json.Nodes;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Controls.Primitives;
using System.Windows.Media;
using Microsoft.Win32;

namespace SlySdk.Native;

public partial class ModelBuilderWindow
{
    private readonly string? blenderExe = BlenderBackend.Locate();
    private CancellationTokenSource? blenderWork;
    private string? blenderFile;

    private void InitializeBlender()
    {
        BlenderOpen.Content = T("In Blender openen…","Open in Blender…");
        BlenderPull.Content = T("Terughalen","Pull changes");
        BlenderTools.Content = T("Blender-tools  ▾","Blender tools  ▾");
        CancelBlender.Content = T("Annuleren","Cancel");
        var blocked = localPreview ? T("Gekoppelde spelonderdelen blijven in de lokale editor.",
                "Linked game parts stay in the local editor.")
            : blenderExe == null ? T("Installeer Blender 4.5 LTS of de Blender-module van SlyForge.",
                "Install Blender 4.5 LTS or the SlyForge Blender component.") : null;
        BlenderOpen.IsEnabled = blocked == null;
        BlenderOpen.ToolTip = blocked ?? T(
            "Kies een nieuw .blend-bestand. De volledige Blender-editor opent met een kopie. Sla op met Ctrl+S en kies Terughalen.",
            "Choose a new .blend file. The full Blender editor opens a copy. Save with Ctrl+S and choose Pull changes.");
        BlenderTools.IsEnabled = !localPreview;
        BlenderTools.ToolTip = blocked ?? T("Bewerk het gekozen onderdeel of laad een model uit een bestand.",
            "Process the selected part or load a model from a file.");
        ToolTipService.SetShowOnDisabled(BlenderTools,true);
        ToolTipService.SetShowOnDisabled(BlenderOpen,true);
    }

    private void ShowBlenderTools(object sender,RoutedEventArgs e)
    {
        if (localPreview || blenderWork != null) return;
        var menu = new ContextMenu { PlacementTarget = BlenderTools, Placement = PlacementMode.Bottom };
        var chosen = SelectedPart;
        menu.Items.Add(new MenuItem { IsEnabled = false, Header = chosen == null
            ? T("Kies eerst een onderdeel","Select a part to use these tools")
            : T("Onderdeel","Part") + "   ·   " + (chosen.Name.Length > 30 ? chosen.Name[..29] + "…" : chosen.Name) });
        void Tool(string label,BlenderBackend.Tool operation,double amount = 0)
        {
            var item = new MenuItem { Header = label, Tag = operation, IsEnabled = chosen != null && blenderExe != null };
            item.Click += async (_,_) => await ApplyBlenderTool(label,operation,amount);
            menu.Items.Add(item);
        }
        Tool(T("Randen afronden · fijn","Bevel edges · fine"),BlenderBackend.Tool.Bevel,8);
        Tool(T("Randen afronden · breed","Bevel edges · wide"),BlenderBackend.Tool.Bevel,35);
        Tool(T("Driehoeken verminderen · 50%","Decimate · 50%"),BlenderBackend.Tool.Reduce,50);
        Tool(T("Spiegelen over X","Mirror across X"),BlenderBackend.Tool.Mirror);
        Tool(T("Punten lassen en normalen herstellen","Weld vertices and repair normals"),BlenderBackend.Tool.Repair);
        menu.Items.Add(new Separator());
        Tool(T("UV · slim uitvouwen","UV · smart unwrap"),BlenderBackend.Tool.Unwrap,3);
        Tool(T("UV · kubusprojectie","UV · cube projection"),BlenderBackend.Tool.Cube,3);
        Tool(T("UV · eilanden inpakken","UV · pack islands"),BlenderBackend.Tool.Pack,3);
        menu.Items.Add(new Separator());
        var load = new MenuItem { Header = T("Model laden uit GLB…","Load model from GLB…") };
        load.Click += async (_,_) => await LoadBlenderFile(false);
        menu.Items.Add(load);
        var blend = new MenuItem { Header = T("Opgeslagen .blend laden…","Load saved .blend…"), IsEnabled = blenderExe != null };
        blend.Click += async (_,_) => await LoadBlenderFile(true);
        menu.Items.Add(blend);
        if (blenderFile is { } path)
        {
            var reopen = new MenuItem { Header = T("Werkkopie opnieuw openen","Reopen working copy"), ToolTip = path };
            reopen.Click += (_,_) => TryEdit(() => ModelBuilderBlender.OpenEditor(blenderExe!,path));
            menu.Items.Add(reopen);
        }
        menu.IsOpen = true;
    }

    private async void OpenBlenderCopy(object sender,RoutedEventArgs e)
    {
        if (localPreview || blenderExe == null || blenderWork != null) return;
        var name = string.Join("-",ModelName.Text.Split(Path.GetInvalidFileNameChars())).Trim(' ','.');
        var picker = new SaveFileDialog { Filter = "Blender|*.blend", DefaultExt = ".blend", AddExtension = true,
            FileName = (name.Length > 0 ? name : "Model") + ".blend", OverwritePrompt = false,
            Title = T("Nieuwe werkkopie voor Blender · kies een vrije naam","New Blender working copy · choose an unused name") };
        if (picker.ShowDialog(this) != true) return;
        await PrepareBlenderCopy(picker.FileName,(exe,path) => ModelBuilderBlender.OpenEditor(exe,path));
    }

    private Task PrepareBlenderCopy(string file,Action<string,string> open) =>
        WithBlender(T("Werkkopie maken…","Creating working copy…"),async (before,token) =>
        {
            if (Path.Exists(file)) throw new IOException(T("Kies een nieuwe bestandsnaam om je bestaande model te behouden.",
                "Choose a new filename to keep your existing model."));
            await ModelBuilderBlender.CreateAsync(blenderExe!,file,before,token);
            LinkBlenderFile(file);
            open(blenderExe!,file);
            BlenderStatus(T("Sla op in Blender met Ctrl+S en klik op Terughalen.",
                "Save in Blender with Ctrl+S, then click Pull changes."));
        });

    private void LinkBlenderFile(string file)
    {
        blenderFile = file;
        BlenderPull.Visibility = Visibility.Visible;
        BlenderPull.ToolTip = T("Haal statische meshes met basiskleur en één UV-laag op. Koppelpunten en deuranimaties blijven hier.",
            "Import static meshes with base color and one UV layer. Mounts and door animations stay here.") + Environment.NewLine + file;
    }

    private async void PullBlenderCopy(object sender,RoutedEventArgs e)
    {
        if (blenderFile != null) await ImportBlenderFile(blenderFile,ConfirmBlenderImport);
    }

    private async Task LoadBlenderFile(bool blend)
    {
        var picker = new OpenFileDialog { Filter = blend ? "Blender|*.blend" : "GLB|*.glb", CheckFileExists = true };
        if (picker.ShowDialog(this) == true) await ImportBlenderFile(picker.FileName,ConfirmBlenderImport);
    }

    private bool ConfirmBlenderImport(ModelBuilderDocument before,ModelBuilderDocument after)
    {
        if (before.Parts.Length == 0) return true;
        string changes = T($"Huidig model vervangen door de opgeslagen geometrie? {before.Parts.Length} → {after.Parts.Length} onderdelen.",
            $"Replace the current model with the saved geometry? {before.Parts.Length} → {after.Parts.Length} parts.");
        return MessageBox.Show(this,changes + "\n\n" + T(
            "Ook tussentijdse wijzigingen in Modelbouwer worden vervangen. Met Ctrl+Z herstel je het huidige ontwerp.",
            "This includes any edits made in Model Builder since opening Blender. Ctrl+Z restores the current draft."),
            "Blender",MessageBoxButton.OKCancel,MessageBoxImage.Question,MessageBoxResult.Cancel) == MessageBoxResult.OK;
    }

    private Task ImportBlenderFile(string file,Func<ModelBuilderDocument,ModelBuilderDocument,bool> confirm) =>
        WithBlender(T("Opgeslagen model controleren…","Checking saved model…"), async (before,token) =>
        {
            bool blend = Path.GetExtension(file).Equals(".blend",StringComparison.OrdinalIgnoreCase);
            byte[] data;
            if (blend) data = await ModelBuilderBlender.ReadSavedAsync(blenderExe!,file,token);
            else
            {
                await using var stream = File.OpenRead(file);
                if (stream.Length is < 28 or > BlenderBackend.MaxGlb)
                    throw new InvalidDataException(T("Kies een GLB tot 32 MiB.","Choose a GLB up to 32 MiB."));
                data = new byte[stream.Length];
                await stream.ReadExactlyAsync(data,token);
                BlenderBackend.ValidateSource(data);
            }
            var json = GltfMaterialEdit.ReadDocument(data,out _);
            if (json["animations"] is JsonArray { Count: > 0 })
                throw new InvalidDataException(T("Open GLB-animaties in Model Studio. Hier kun je statische meshes laden.",
                    "Open animated GLBs in Model Studio. This importer accepts static meshes."));
            bool bound = before.Parts.Any(p => p.ImportSlot != null) || before.DoorMotions is { Length: > 0 };
            var imported = StudioGeometry.Read(data,before.Name,before.Encode(),bound ? AmbiguousBindingError : null);
            if (imported.AttachmentPoints is { Length: > 0 })
                throw new InvalidDataException(T("Exporteer alleen de geometrie. Bewerk koppelpunten in Modelbouwer.",
                    "Export only the geometry. Edit mount points in Model Builder."));
            // A new Blender mesh must never take over an unrelated rig slot by ordinal.
            var mapped = imported.Parts.Select(p => p with { ImportSlot = Array.Find(before.Parts,b => b.Name == p.Name)?.ImportSlot }).ToArray();
            if (before.Parts.Any(p => p.ImportSlot != null && !mapped.Any(m => m.Name == p.Name)))
                throw new InvalidDataException(T("Behoud de namen van de gekoppelde onderdelen in Blender.",
                    "Keep all bound part names in Blender."));
            var next = before with { Parts = mapped };
            CheckBlenderResult(next);
            token.ThrowIfCancellationRequested();
            if (!confirm(before,next))
            {
                BlenderStatus(T("Geannuleerd. Het ontwerp is ongewijzigd.","Cancelled. The draft is unchanged."));
                return;
            }
            var selected = Array.FindIndex(mapped,p => p.Name == SelectedPart?.Name);
            ApplyBlenderResult(before,next,Math.Max(0,selected));
            if (blend) LinkBlenderFile(file);
            SetUvOpen(false);
            SetMeshTool(MeshEditTool.Select);
            FrameModelClick(this,new());
            BlenderStatus(T("Model geladen. Ctrl+Z om te herstellen.","Model loaded. Press Ctrl+Z to undo."));
        });

    private string AmbiguousBindingError => T(
        "Gebruik unieke namen en één meshdeel per object. Het model is ongewijzigd.",
        "Use unique names and one mesh primitive per object. Model unchanged.");

    private Task ApplyBlenderTool(string label,BlenderBackend.Tool tool,double amount) =>
        WithBlender(label,async (before,token) =>
        {
            var index = PartList.SelectedIndex;
            if ((uint)index >= before.Parts.Length || blenderExe == null) return;
            var part = before.Parts[index];
            var mesh = new ModelBuilderDocument(before.Name,[part],PreservePartPivots:true);
            var data = await BlenderBackend.TransformAsync(mesh.BuildGlb(),tool,amount,token,blenderExe);
            var geometry = StudioGeometry.Read(data,before.Name,mesh.Encode(),AmbiguousBindingError);
            if (geometry.Parts is not [var edited] || edited.Name != part.Name)
                throw new InvalidDataException(T("Blender heeft het onderdeel hernoemd of opgesplitst.",
                    "Blender renamed or split the part."));
            var updated = before.Parts.ToArray();
            updated[index] = edited with { ImportSlot = part.ImportSlot, Hex = part.Hex, Png = part.Png };
            var next = before with { Parts = updated };
            CheckBlenderResult(next);
            token.ThrowIfCancellationRequested();
            ApplyBlenderResult(before,next,index);
            if (tool is BlenderBackend.Tool.Cube or BlenderBackend.Tool.Pack or BlenderBackend.Tool.Unwrap)
                SetUvOpen(true);
            BlenderStatus(label + "   ·   Ctrl+Z");
        });

    private void CheckBlenderResult(ModelBuilderDocument document)
    {
        document.Encode();
        var glb = document.BuildGlb();
        foreach (var part in document.Parts)
            if (part.Png != null) ReadTexture(part.Png);
        ValidateProjectModel?.Invoke(glb);
    }

    private void ApplyBlenderResult(ModelBuilderDocument before,ModelBuilderDocument next,int selected)
    {
        // Preserve valid inspector values that were typed but not individually
        // applied. Both undo and recovery must refer to a complete document.
        Commit(next.Parts,selected,nextAttachments:next.AttachmentPoints ?? [],nextMotions:next.DoorMotions ?? []);
        undo[^1] = undo[^1] with { Parts = before.Parts, AttachmentPoints = before.AttachmentPoints ?? [],
            DoorMotions = before.DoorMotions ?? [] };
        RefreshTexturePalette();
    }

    private void BlenderStatus(string message,bool warning = false)
    {
        BuilderStatus.Text = message.Length > 150 ? T("Blender kon het model niet verwerken. Wijs hier voor de details.",
            "Blender could not process the model. Hover here for details.") : message;
        BuilderStatus.ToolTip = warning || message.Length > 150 ? message : null;
        BuilderStatus.Foreground = (Brush)FindResource(warning ? "Warning" : "Muted");
    }

    private void CancelBlenderWork(object sender,RoutedEventArgs e) => blenderWork?.Cancel();

    private async Task WithBlender(string label,Func<ModelBuilderDocument,CancellationToken,Task> run)
    {
        if (localPreview || blenderWork != null || meshDrag != null || uvDrag != null || boxStart.HasValue) return;
        using var cancel = new CancellationTokenSource();
        blenderWork = cancel;
        try
        {
            var before = CollectDocument();
            before.Validate();
            BlenderProgress.Text = "Blender   ·   " + label;
            BlenderBusy.Visibility = Visibility.Visible;
            BuilderHeader.IsEnabled = BuilderPanels.IsEnabled = BuilderFooter.IsEnabled = false;
            CancelBlender.Focus();
            await run(before,cancel.Token);
        }
        catch (OperationCanceledException) { BlenderStatus(T("Geannuleerd. Het ontwerp is ongewijzigd.","Cancelled. The draft is unchanged.")); }
        catch (Exception problem) { BlenderStatus(problem.Message,true); }
        finally
        {
            blenderWork = null;
            BlenderBusy.Visibility = Visibility.Collapsed;
            BuilderHeader.IsEnabled = BuilderPanels.IsEnabled = BuilderFooter.IsEnabled = true;
        }
    }
}
