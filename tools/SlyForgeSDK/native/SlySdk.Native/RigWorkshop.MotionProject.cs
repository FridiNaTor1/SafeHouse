using Microsoft.Win32;
using System.IO;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Input;

namespace SlySdk.Native;

public partial class RigWorkshop
{
    private ProjectDisk? motionDisk;
    internal bool UnsavedMotionProject => Changed;

    private void InitMotionProject()
    {
        if (!nativeMod) return;
        MotionProjectButton.Visibility = Visibility.Visible;
        MotionProjectButton.Content = T("Project opslaan", "Save project");
        MotionProjectButton.ToolTip = T(
            "Alle bewerkingen bewaren in een hervatbaar .slyn-project  ·  Ctrl+S\nNieuwe kopie  ·  Ctrl+Shift+S",
            "Save all edits as a resumable .slyn project  ·  Ctrl+S\nSave a new copy  ·  Ctrl+Shift+S");
        var save = new MenuItem { Header = MotionProjectButton.Content, InputGestureText = "Ctrl+S" };
        var copy = new MenuItem { Header = T("Nieuwe kopie opslaan…","Save a new copy…"), InputGestureText = "Ctrl+Shift+S" };
        save.Click += (_,_) => SaveMotionProject(false);
        copy.Click += (_,_) => SaveMotionProject(true);
        MotionProjectButton.ContextMenu = new ContextMenu { Items = { save,copy } };
        SizeChanged += (_,_) =>
        {
            var narrow = ActualWidth < 1030;
            MotionProjectButton.Content = narrow ? T("Opslaan", "Save") : T("Project opslaan", "Save project");
            SaveMotionMod.Content = narrow ? "Mod…" : T("Mod exporteren…", "Export mod…");
            MotionCatalogButton.Content = narrow ? T("Levels…","Levels…") : T("Alle levels…","All levels…");
            if (chooseSource != null)
                OpenButton.Content = narrow ? "Model…" : T("Model kiezen…","Change model…");
        };
    }

    private void SaveAnimationProject(object sender, RoutedEventArgs e) => SaveMotionProject(false);

    internal bool HandleMotionProjectKey(Key key, ModifierKeys modifiers)
    {
        if (!nativeMod || (modifiers != ModifierKeys.Control &&
            modifiers != (ModifierKeys.Control | ModifierKeys.Shift))) return false;
        bool alternate = modifiers.HasFlag(ModifierKeys.Shift);
        if (key == Key.S) SaveMotionProject(alternate);
        else if (key == Key.E) SaveNativeMotions(alternate);
        else return false;
        return true;
    }

    private bool ConfirmMotionClose() => MessageBox.Show(this,T(
        "Alle animatiewijzigingen opslaan als bewerkbaar .slyn-project?\nEen geëxporteerde mod bevat geen bewerkbaar project.",
        "Save all animation edits as an editable .slyn project?\nAn exported mod does not include an editable project."),
        Title, MessageBoxButton.YesNoCancel, MessageBoxImage.Question, MessageBoxResult.Yes) switch
    {
        MessageBoxResult.Yes => SaveMotionProject(false),
        MessageBoxResult.No => true,
        _ => false
    };

    private bool SaveMotionProject(bool saveAs)
    {
        if (!nativeMod || exportingMotion != null || loadingClip != null) return false;
        try
        {
            Stop();
            ResolvePendingPose();
            var file = motionDisk?.PathName;
            if (file == null || saveAs)
            {
                var source = levelSource!.Mod!;
                var picker = new SaveFileDialog
                {
                    Title = T("Animatieproject opslaan als nieuw bestand","Save animation project as a new file"),
                    Filter = T("Bewerkbaar animatieproject|*.slyn","Editable animation project|*.slyn"),
                    FileName = $"{source.World}-{source.Actor.Oid}-{source.Source(NativeOrdinal(clipIndex))?.Id}.slyn",
                    DefaultExt = ".slyn", AddExtension = true, OverwritePrompt = false
                };
                if (picker.ShowDialog(this) != true) return false;
                file = picker.FileName;
            }
            StoreMotionProject(file,saveAs);
            FileNote(T("Project opgeslagen","Project saved"),file);
            return true;
        }
        catch (Exception issue) when (issue is not OutOfMemoryException)
        {
            Note(issue.Message,true);
            MessageBox.Show(this,issue.Message,T("Project niet opgeslagen","Project not saved"),
                MessageBoxButton.OK,MessageBoxImage.Warning);
            return false;
        }
    }

    internal ProjectDisk StoreMotionProject(string file, bool saveAs = false)
    {
        Stop();
        ResolvePendingPose();
        if (levelSource?.Mod is not { } source || !source.Available(NativeOrdinal(clipIndex)))
            throw new InvalidDataException(T("Kies eerst een originele, bewerkbare clip met Ctrl+F.",
                "Select an editable original clip with Ctrl+F first."));
        var level = source.ProjectSource;
        var binding = level.ProjectIdentity();
        var verified = level.ProjectRecords;
        var active = NativeOrdinal(clipIndex);
        var selected = EditedMotions().Append((Index:clipIndex,Ordinal:active))
            .DistinctBy(item => item.Ordinal).OrderBy(item => item.Index).ToArray();
        var clips = selected.Select(item =>
        {
            var record = source.Source(item.Ordinal) ?? throw MotionProject.Invalid();
            var local = verified[record.Offset];
            var current = doc.Animation.Clips[item.Index];
            var diff = MotionProject.Diff(source.Original(item.Ordinal)!,current,binding.First);
            return new MotionProject.Animation(record.Offset,record.Id,local.PayloadHash,local.RecordHash,
                MotionProject.Revision(current),diff);
        }).ToArray();
        var project = new MotionProject(1,binding,source.Source(active)!.Offset,node,kind,(float)time,
            AutoKey.IsChecked == true,Snap.IsChecked == true,frameRates[Fps.SelectedIndex],clips);
        var written = project.Save(Path.GetFullPath(file), saveAs ? null : motionDisk, english);
        AdoptMotionProject(written);
        (Owner as MainWindow)?.RememberMotionProject(written);
        return written;
    }

    private void AdoptMotionProject(ProjectDisk disk)
    {
        motionDisk = disk;
        savedMotionClips.Clear();
        foreach (var (index,ordinal) in EditedMotions()) savedMotionClips.Add(ordinal,doc.Animation.Clips[index]);
        Title = $"SlyForge  ·  {disk.Archive.Name}.slyn  ·  {ModelLabel}";
    }

    internal async Task RestoreMotionProject(ProjectDisk disk, MotionProject project, CancellationToken token)
    {
        var source = levelSource?.Mod ?? throw MotionProject.Invalid();
        var level = source.ProjectSource;
        var fps = Array.IndexOf(frameRates,project.Fps);
        if (fps < 0 || !doc.Bones.Any(b => b.Id == project.Joint)) throw MotionProject.Invalid();
        var loaded = Enumerable.Range(0,doc.Animation.Clips.Length).Where(i => NativeOrdinal(i) >= 0)
            .ToDictionary(i => NativeOrdinal(i),i => i);
        var initial = doc;
        var bytes = await Task.Run(async () =>
        {
            var verified = level.VerifyProjectSource();
            foreach (var clip in project.Clips)
            {
                token.ThrowIfCancellationRequested();
                int ordinal = source.OrdinalForOffset(clip.Offset);
                if (ordinal < 0 || !verified.TryGetValue(clip.Offset,out var local) ||
                    local.PayloadHash != clip.PayloadHash || local.RecordHash != clip.RecordHash || local.Id != clip.Aseg)
                    throw new InvalidDataException(T($"ASEG {clip.Aseg} ontbreekt of de bron is gewijzigd.",
                        $"ASEG {clip.Aseg} is missing or its source changed."));
                if (source.Original(ordinal) == null)
                {
                    var data = await level.Decode(ordinal,token);
                    var animation = GltfModels.ReadAnimation(data);
                    if (animation.Clips.Length != level.Embedded+1) throw MotionProject.Invalid();
                    source.Remember(ordinal,animation.Clips[^1]);
                }
                if (!source.Available(ordinal) || source.Source(ordinal)?.Offset != clip.Offset)
                    throw MotionProject.Invalid();
            }
            var restored = initial.ApplyMotionProject(project,source,loaded,token);
            level.CheckProjectSource();
            return restored;
        },token);
        token.ThrowIfCancellationRequested();
        var next = new RigWorkshopDocument(bytes);
        foreach (var clip in project.Clips)
        {
            var rebuilt = next.Animation.Clips[loaded[source.OrdinalForOffset(clip.Offset)]];
            if (rebuilt.Error != null || MotionProject.Revision(rebuilt) != clip.RevisionHash)
                throw new InvalidDataException(T($"ASEG {clip.Aseg} kon niet exact worden hersteld.",
                    $"ASEG {clip.Aseg} could not be restored exactly."));
        }
        var active = loaded[source.OrdinalForOffset(project.ActiveOffset)];
        if (project.Time > next.Animation.Clips[active].Duration) throw MotionProject.Invalid();
        Fps.SelectedIndex = fps;
        Snap.IsChecked = Timeline.Snap = project.Snap;
        AutoKey.IsChecked = project.AutoKey;
        Refresh(new(bytes,active,project.Joint,project.Path,project.Time),next);
        AdoptMotionProject(disk);
        FileNote(T("Project hervat","Project resumed"),disk.PathName);
    }
}
