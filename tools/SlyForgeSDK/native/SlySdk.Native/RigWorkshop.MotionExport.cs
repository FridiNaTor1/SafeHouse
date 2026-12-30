using System.IO;
using System.Text.Json;
using System.Windows;
using Microsoft.Win32;

namespace SlySdk.Native;

public partial class RigWorkshop
{
    private CancellationTokenSource? exportingMotion;
    private readonly Dictionary<int,GltfAnimation.Clip> savedMotionClips = [];
    private bool nativeMod => levelSource?.Mod != null;

    private int NativeOrdinal(int index)
    {
        if (levelSource is not { Mod:not null } level) return -1;
        if (index < level.Embedded) return index;
        if (index == level.Embedded && level.InitiallyLoaded >= level.Embedded) return level.InitiallyLoaded;
        return doc.LevelOrdinal(index) ?? -1;
    }

    internal void StageNativeEdit(byte[] data,int index,int joint,double at,GltfAnimation.ChannelPath path)
    {
        if (!nativeMod || index != clipIndex || !SaveMotionMod.IsEnabled)
            throw new InvalidDataException(MotionTarget.Text);
        Change(data,joint:joint,at:at,path:path);
    }

    private void InitMotionExport()
    {
        if (levelSource is not { Mod: { } mod } level) return;
        for (int i=0; i<doc.Animation.Clips.Length; i++)
            mod.Remember(NativeOrdinal(i),doc.Animation.Clips[i]);
        OpenButton.Visibility = SaveProject.Visibility = Save.Visibility = Export.Visibility = Visibility.Collapsed;
        MoreClip.Visibility = ClipDetails.Visibility = MotionLabel.Visibility = Presets.Visibility = Visibility.Collapsed;
        PivotTools.Visibility = GroupParts.Visibility = TintPanel.Visibility = MaterialTitle.Visibility = Visibility.Collapsed;
        SaveMotionMod.Visibility = MotionTarget.Visibility = Visibility.Visible;
        SaveMotionMod.Content = T("Mod opslaan…","Save mod…");
        PageTitle.Text = T("Animatie bewerken","Edit animation");
        Title = "SlyForge  ·  " + PageTitle.Text;
        Closed += (_,_) => exportingMotion?.Cancel();
        if (mod.CanBind && !mod.Available(NativeOrdinal(clipIndex)) && level.Names.Length > level.Embedded)
            Loaded += (_,e) => ShowLibrary(Library,e);
        RefreshMotionTarget();
        Note(SaveMotionMod.IsEnabled ? T("Wijzig een sleutel en sla de gekozen clip als .sly3mod op. Het spelbestand blijft intact.",
            "Edit a key and save the selected clip as a .sly3mod. The original game data stays intact.") :
            MotionTarget.Text);
    }

    private void RefreshMotionTarget()
    {
        if (levelSource?.Mod is not { } mod) return;
        var ready = mod.Available(NativeOrdinal(clipIndex));
        SaveMotionMod.IsEnabled = ready;
        MotionTarget.Text = !mod.CanBind ? T("Alleen skelet. Geen exacte koppeling met het model.",
                "Skeleton only. No exact mesh binding.")
            : ready ? mod.World + "  ·  " + T("Huidige clip als mod","Current clip as a mod")
            : T("Geen unieke spelkoppeling. Kies een clip via Zoeken.","No unique game binding. Choose a clip with Find.");
        SaveMotionMod.ToolTip = ready ? T("Alleen de wijzigingen in deze clip bewaren als .sly3mod  ·  Ctrl+S",
            "Save only edits to this clip as a .sly3mod  ·  Ctrl+S") : MotionTarget.Text;
    }

    internal Task<ProjectArchive.MotionPackage> BuildMotionPackage(CancellationToken token)
    {
        Stop();
        if (pending) SetKey();
        var mod = levelSource?.Mod;
        if (mod == null || !mod.Available(NativeOrdinal(clipIndex)))
            throw new InvalidDataException(MotionTarget.Text);
        var revision = doc;
        var index = clipIndex;
        var ordinal = NativeOrdinal(index);
        return Task.Run(() => mod.CreateAsync(revision,index,ordinal,english,token),token);
    }

    private async void ExportMotion(object sender,RoutedEventArgs args)
    {
        if (exportingMotion != null || !nativeMod) return;
        using var request = new CancellationTokenSource();
        exportingMotion = request;
        try
        {
            var task = BuildMotionPackage(request.Token);
            Surface.IsEnabled = false;
            Note(T("Lokale animatie en edities controleren…  Esc annuleert.",
                "Checking the local clip and editions…  Esc cancels."));
            var package = await task;
            if (request.IsCancellationRequested || !IsVisible) return;
            var picker = new SaveFileDialog
            {
                Title = T("Animatiemod opslaan","Save animation mod") + "  ·  " + package.Regions,
                Filter = T("Sly 3-animatiemod|*.sly3mod","Sly 3 animation mod|*.sly3mod"),
                DefaultExt = ".sly3mod", AddExtension = true, OverwritePrompt = true, FileName = package.Id+".sly3mod"
            };
            if (picker.ShowDialog(this) != true) { Note(T("Opslaan geannuleerd.","Save cancelled.")); return; }
            package.Save(picker.FileName);
            savedMotionClips[NativeOrdinal(clipIndex)] = ActiveMotion;
            Note(T($"Mod opgeslagen · {package.Regions} · ASEG {package.Aseg} · {package.TrackCount} sporen. Activeer hem in SafeHouse bij Mods.",
                $"Mod saved · {package.Regions} · ASEG {package.Aseg} · {package.TrackCount} tracks. Enable it under Mods in SafeHouse."));
        }
        catch (OperationCanceledException) when (request.IsCancellationRequested)
        {
            Note(T("Opslaan geannuleerd.","Save cancelled."));
        }
        catch (Exception issue) when (issue is IOException or InvalidOperationException or UnauthorizedAccessException
            or System.ComponentModel.Win32Exception or InvalidDataException or JsonException or ArgumentException
            or IndexOutOfRangeException or OverflowException or KeyNotFoundException or NotSupportedException)
        {
            Note(issue.Message,true);
        }
        finally
        {
            exportingMotion = null;
            Surface.IsEnabled = true;
        }
    }

    // Merely opening another level clip does not count as an edit. Compare each
    // in-memory revision separately so undo and multi-clip saves remain accurate.
    private bool MotionChanged()
    {
        if (levelSource?.Mod is not { } source) return false;
        for (int i=0; i<doc.Animation.Clips.Length; ++i)
        {
            var ordinal = NativeOrdinal(i);
            if (ordinal < 0) continue;
            var baseline = savedMotionClips.GetValueOrDefault(ordinal) ?? source.Original(ordinal);
            var active = doc.Animation.Clips[i];
            if (baseline == null || baseline.Channels.Length != active.Channels.Length) return true;
            for (int j=0; j<active.Channels.Length; ++j)
            {
                var old = baseline.Channels[j]; var current = active.Channels[j];
                if (old.Node != current.Node || old.Path != current.Path || old.Step != current.Step ||
                    !old.Times.AsSpan().SequenceEqual(current.Times) || !old.Values.AsSpan().SequenceEqual(current.Values))
                    return true;
            }
        }
        return false;
    }
}
