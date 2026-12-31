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
    private bool CanEditMotionNode(int joint) => levelSource?.Mod is not { } source ||
        source.Available(NativeOrdinal(clipIndex)) && source.ContainsNode(joint);
    private bool ReadOnlyMotion => !CanEditMotionNode(node);

    private int NativeOrdinal(int index)
    {
        if (levelSource is not { Mod:not null } level || doc == null || index < 0) return -1;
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
        SaveMotionMod.Content = T("Mod exporteren…","Export mod…");
        MotionCatalogButton.Visibility = SaveMotionSet.Visibility = Visibility.Visible;
        MotionCatalogButton.Content = T("Alle levels…", "All levels…");
        MotionCatalogButton.ToolTip = T("Zoek personages en animaties in alle levels van deze editie.",
            "Search characters and animations across this edition’s levels.");
        MotionCatalogButton.Click += OpenMotionCatalog;
        SaveMotionSet.Click += ExportMotionSet;
        Closed += (_,_) => exportingMotion?.Cancel();
        RefreshMotionTarget();
        Note(SaveMotionMod.IsEnabled ? T("Ctrl+S  ·  Project opslaan (.slyn)     Ctrl+E  ·  Mod exporteren (.sly3mod)",
            "Ctrl+S  ·  Save project (.slyn)     Ctrl+E  ·  Export mod (.sly3mod)") :
            MotionTarget.Text);
    }

    private void RefreshMotionTarget()
    {
        if (levelSource?.Mod is not { } mod) return;
        var ready = mod.Available(NativeOrdinal(clipIndex));
        SaveMotionMod.IsEnabled = ready;
        var count = EditedMotions().Length;
        SaveMotionSet.Content = T($"Bundel ({count})…", $"Bundle ({count})…");
        SaveMotionSet.IsEnabled = count >= 2;
        SaveMotionSet.ToolTip = T("Kies 2–64 clips van dit personage. Vereist Motion Overlay v2 of v3 voor varianten.",
            "Choose 2–64 clips for this character. Requires Motion Overlay v2 or v3 for variants.") + "  ·  Ctrl+Shift+E";
        PageTitle.Text = ready ? T("Animatie als mod", "Animation mod") : T("Alleen bekijken", "Preview only");
        Title = $"SlyForge  ·  {(motionDisk == null ? PageTitle.Text : motionDisk.Archive.Name + ".slyn")}  ·  {ModelLabel}";
        Timeline.ToolTip = ready ? T("Dubbelklik voor een sleutel  ·  scrol om te zoomen",
            "Double-click to add a key  ·  scroll to zoom") : T("Klik om te zoeken  ·  scrol om te zoomen", "Click to seek  ·  scroll to zoom");
        RefreshNativeTrack();
        SaveMotionMod.ToolTip = ready ? T("Alleen de wijzigingen in deze clip exporteren als .sly3mod  ·  Ctrl+E",
            "Export only edits to this clip as a .sly3mod  ·  Ctrl+E") : MotionTarget.Text;
    }

    private void RefreshNativeTrack()
    {
        if (levelSource?.Mod is not { } mod) return;
        var ordinal = NativeOrdinal(clipIndex);
        var ready = mod.Available(ordinal);
        PosePanel.IsEnabled = ready && mod.ContainsNode(node);
        // A step change to a sampled source track cannot be represented by
        // offsets at its existing keys. New additive tracks have no such base.
        var existing = mod.Original(ordinal)?.Channels.Any(c => c.Node == node && c.Path == kind) == true;
        Mode.IsEnabled = !existing;
        Mode.ToolTip = existing ? T("Dit spoor behoudt de oorspronkelijke interpolatie.",
            "This track keeps its original interpolation.") : ModeLabel.Text;
        System.Windows.Controls.ToolTipService.SetShowOnDisabled(Mode, true);
        UpdateMoveTools();
        var source = mod.Source(ordinal);
        var origin = mod.World + (source == null ? "" : $" · ASEG {source.Id} · {source.Ticks} ticks");
        if (source != null && mod.NeedsVariant(ordinal))
            origin += $"\n@{source.Offset}" + (source.Graph > 0 ? $" · SM {source.Graph}" : "") + " · v3";
        var reason = !mod.CanBind ? T("Alleen skelet. Geen exacte koppeling met het model.", "Skeleton only. No exact mesh binding.") :
            !ready ? T("Geen unieke spelkoppeling of andere duur. Kies een andere clip met Ctrl+F.",
                "No unique binding or duration mismatch. Choose another clip with Ctrl+F.") :
            !mod.ContainsNode(node) ? T("Geen origineel bot. Kies een bot van dit personage.",
                "Not a native joint. Choose a joint on this character.") :
            kind switch
            {
                GltfAnimation.ChannelPath.Translation => T("Positie · ±50 m per as", "Position · ±50 m per axis"),
                GltfAnimation.ChannelPath.Scale => T("Schaal · 5–2000% per as", "Scale · 5–2000% per axis"),
                _ => T("Rotatie · lokaal per bot", "Rotation · local to each joint")
            };
        MotionTarget.Text = origin + "\n" + reason;
        MotionTarget.ToolTip = MotionTarget.Text + T(
            "\nPer clip maximaal 512 gewijzigde sporen en 16.384 sleutels. De duur en botstructuur blijven gelijk.",
            "\nEach clip allows 512 changed tracks and 16,384 keys. Duration and skeleton must stay unchanged.");
    }

    internal Task<ProjectArchive.MotionPackage> BuildMotionPackage(CancellationToken token)
    {
        Stop();
        ResolvePendingPose();
        var mod = levelSource?.Mod;
        if (mod == null || !mod.Available(NativeOrdinal(clipIndex)))
            throw new InvalidDataException(MotionTarget.Text);
        var revision = doc;
        var index = clipIndex;
        var ordinal = NativeOrdinal(index);
        return Task.Run(() => mod.CreateAsync(revision,index,ordinal,english,token),token);
    }

    private void ExportMotion(object sender,RoutedEventArgs args) => SaveNativeMotions(false);
    private void ExportMotionSet(object sender,RoutedEventArgs args) => SaveNativeMotions(true);

    private async void SaveNativeMotions(bool bundle)
    {
        if (exportingMotion != null || !nativeMod) return;
        if (!bundle && !SaveMotionMod.IsEnabled) { Note(MotionTarget.Text); return; }
        using var request = new CancellationTokenSource();
        exportingMotion = request;
        try
        {
            Stop();
            ResolvePendingPose();
            (int Index, int Ordinal)[] selection = bundle ? SelectMotionSet() : [(clipIndex, NativeOrdinal(clipIndex))];
            if (selection.Length == 0) return;
            var revision = doc;
            var task = levelSource!.Mod is { } source
                ? Task.Run(() => source.CreateSetAsync(revision, selection, english, request.Token), request.Token)
                : throw new InvalidDataException(MotionTarget.Text);
            Surface.IsEnabled = false;
            Note(T("Lokale animatie en edities controleren…  Esc annuleert.",
                "Checking the local clip and editions…  Esc cancels."));
            var package = await task;
            if (request.IsCancellationRequested || !IsVisible) return;
            var scope = package.OneEdition ? T("Alleen ", "Only ") + package.Regions : package.Regions;
            var version = $"Motion Overlay v{package.Version}";
            Note($"{scope} · {version}" + (package.OneEdition ?
                T(" · Geen bevestigde koppeling met de andere editie.", " · No verified match in the other edition.") : ""));
            var picker = new SaveFileDialog
            {
                Title = T("Animatiemod opslaan","Save animation mod") + "  ·  " + scope +
                    (bundle ? $"  ·  {package.ClipIds.Length} clips" : "") + " · " + version,
                Filter = T("Sly 3-animatiemod|*.sly3mod","Sly 3 animation mod|*.sly3mod"),
                DefaultExt = ".sly3mod", AddExtension = true, OverwritePrompt = true, FileName = package.Id+".sly3mod"
            };
            if (picker.ShowDialog(this) != true) { Note(T("Opslaan geannuleerd.","Save cancelled.")); return; }
            SaveMotionExport(package, picker.FileName, scope);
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

    private void SaveMotionExport(ProjectArchive.MotionPackage package, string file, string scope)
    {
        package.Save(file);
        var exported = package.ClipIds.Length > 1 ? $"{package.ClipIds.Length} clips" : $"ASEG {package.Aseg}";
        var version = $"Motion Overlay v{package.Version}";
        Note(T($"Mod opgeslagen · {scope} · {exported} · {package.TrackCount} sporen. Vereist {version} in SafeHouse.",
            $"Mod saved · {scope} · {exported} · {package.TrackCount} tracks. Requires {version} in SafeHouse."));
    }

    // Exporting a runtime overlay does not save the editable project.
    private (int Index, int Ordinal)[] EditedMotions() => MotionChanges(false).ToArray();
    private bool MotionChanged() => MotionChanges(true).Any() || EditedMotions().Length != savedMotionClips.Count;

    private IEnumerable<(int Index, int Ordinal)> MotionChanges(bool sinceSave)
    {
        if (levelSource?.Mod is not { } source) yield break;
        for (int i=0; i<doc.Animation.Clips.Length; ++i)
        {
            var ordinal = NativeOrdinal(i);
            if (ordinal < 0 || !source.Available(ordinal) || source.Original(ordinal) is not { } original) continue;
            var baseline = sinceSave ? savedMotionClips.GetValueOrDefault(ordinal) ?? original : original;
            var active = doc.Animation.Clips[i];
            bool changed = baseline.Channels.Length != active.Channels.Length;
            for (int j=0; !changed && j<active.Channels.Length; ++j)
            {
                var old = baseline.Channels[j]; var current = active.Channels[j];
                changed = old.Node != current.Node || old.Path != current.Path || old.Step != current.Step ||
                    !old.Times.AsSpan().SequenceEqual(current.Times) || !old.Values.AsSpan().SequenceEqual(current.Values);
            }
            if (changed) yield return (i, ordinal);
        }
    }
}
