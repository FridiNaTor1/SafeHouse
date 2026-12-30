using System.IO;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Input;
using System.Windows.Media;

namespace SlySdk.Native;

public partial class RigWorkshop
{
    // One source is permanently tied to the actor used to open this workshop.
    // Opening another GLB discards the source, so indices can never cross characters.
    internal sealed record LevelSource(string[] Names,int Embedded,int InitiallyLoaded,bool Bound,
        Func<int,CancellationToken,Task<byte[]>> Decode,LevelMotions.WorkshopSource? Mod = null);

    private sealed record MotionRow(int Index,string Number,string Name,string Info,string Help,bool External,string? Error,
        LevelMotions.Motion? Source,bool Edited = false);
    private LevelSource? levelSource;
    private MotionRow[] rows = [];
    private CancellationTokenSource? loadingClip;

    private void OpenMotionCatalog(object sender, RoutedEventArgs e) => Guard(() =>
    {
        if (Owner is not MainWindow host || levelSource?.Mod is not { } source ||
            loadingClip != null || exportingMotion != null) return;
        Stop();
        ResolvePendingPose();
        if (host.OpenAnimationCatalog(this, source.Game, source.Actor) is not { } next) return;
        if (next.Actor.Identity != source.Actor.Identity || next.Actor.WorldRecord != source.Actor.WorldRecord ||
            next.Actor.ClassId != source.Actor.ClassId || next.Actor.Part != source.Actor.Part)
        {
            OpenCatalogClip?.Invoke(source.Game, next.Actor, next.Offset);
            return;
        }
        // Keep all unsaved edits when the user picks a different clip on this rig.
        var ordinal = source.OrdinalForOffset(next.Offset);
        if (ordinal < 0) throw new InvalidDataException(T("De bron is gewijzigd. Open dit personage opnieuw.",
            "The source changed. Reopen this character."));
        for (int i = 0; i < doc.Animation.Clips.Length; ++i)
            if (NativeOrdinal(i) == ordinal) { Clips.SelectedIndex = i; return; }
        ShowLibrary(sender, e);
        if (rows.FirstOrDefault(row => row.External && row.Index == ordinal) is not { } match) return;
        LibraryItems.SelectedItem = match;
        OpenLibrarySelection(sender, e);
    });

    private void InitLibrary()
    {
        Library.Content = T("Zoeken","Find");
        Library.ToolTip = T("Zoek een animatie  ·  Ctrl+F","Find an animation  ·  Ctrl+F");
        LibraryTitle.Text = T("Animaties van dit model","Animations for this model");
        LibraryHint.Text = T("Zoek op naam of nummer…","Search by name or number…");
        LibrarySearch.ToolTip = LibraryHint.Text;
        LibraryEmpty.Text = T("Geen animaties gevonden. Probeer een andere zoekterm.","No animations found. Try a different search.");
        LibraryCancel.Content = T("Annuleren","Cancel");
        AnimatedOnly.Content = T("Met sleutels","Keyed");
        AnimatedOnly.ToolTip = T("Toon alleen botten en onderdelen die in deze clip bewegen. P = positie, R = rotatie, S = schaal.",
            "Only show joints and parts with keys in this clip. P = position, R = rotation, S = scale.");
        SaveProject.Content = T("Project opslaan","Save project");
        SaveProject.ToolTip = T("Pas de wijzigingen toe en sla het hele project op  ·  Ctrl+S",
            "Apply the edits and save the entire project  ·  Ctrl+S");
        Closed += (_,_) => loadingClip?.Cancel();
    }

    private void ShowLibrary(object sender,RoutedEventArgs e) => Guard(() =>
    {
        if (LibraryPanel.IsVisible) return;
        Stop();
        ResolvePendingPose();
        var result = new List<MotionRow>();
        var loaded = new HashSet<int>();
        var edits = EditedMotions().Select(c => c.Index).ToHashSet();
        LibraryHint.Text = nativeMod ? T("Naam, ASEG 173 of @positie","Name, ASEG 173 or @offset")
            : T("Zoek op naam of nummer…","Search by name or number…");
        LibrarySearch.ToolTip = LibraryHint.Text;
        if (levelSource is { InitiallyLoaded: >= 0 } source) loaded.Add(source.InitiallyLoaded);
        for (int i=0; i<doc.Animation.Clips.Length; i++)
        {
            var clip = doc.Animation.Clips[i];
            if (doc.LevelOrdinal(i) is int ordinal) loaded.Add(ordinal);
            var count = clip.Channels.Length;
            var tracks = count == 1 ? T("1 spoor","1 track") : T($"{count} sporen",$"{count} tracks");
            var info = clip.Error == null ? $"{clip.Duration:0.###} s  ·  {tracks}" : T("Niet beschikbaar","Unavailable");
            var record = levelSource?.Mod?.CatalogMotion(NativeOrdinal(i));
            bool edited = edits.Contains(i);
            if (edited) info = T("Gewijzigd","Edited") + $"  ·  {clip.Duration:0.###} s";
            result.Add(new(i,$"{i+1:00}",clip.Name,info,clip.Error ?? clip.Name,false,clip.Error,record,edited));
        }
        if (levelSource is { } level)
        {
            var origin = level.Bound ? T("Uit het level","From level") : T("Level · alleen skelet","Level · skeleton only");
            for (int i=level.Embedded; i<level.Names.Length; i++)
                if (!loaded.Contains(i))
                    result.Add(new(i,$"{result.Count+1:00}",level.Names[i],origin,level.Names[i],true,null,
                        level.Mod?.CatalogMotion(i)));
        }
        var variants = result.Where(r => r.Source != null).GroupBy(r => r.Source!.Id)
            .Where(g => g.Count() > 1).Select(g => g.Key).ToHashSet();
        // Keep the address visible even when the middle column ellipsizes long names.
        rows = result.Select(r => r.Source is { } clip && variants.Contains(clip.Id)
            ? r with { Info = $"@{clip.Offset}  ·  " + r.Info } : r).ToArray();
        LibrarySearch.Clear();
        var hasExternal = rows.Any(r => r.External);
        LibraryScope.ItemsSource = nativeMod
            ? new[] { T("Alle animaties","All animations"),T("Geladen","Loaded"),T("Nog te laden","Not yet loaded"),
                T($"Gewijzigd ({edits.Count})",$"Edited ({edits.Count})") }
            : new[] { T("Alle animaties","All animations"),T("In dit model","In this model"),T("Uit het level","From level") };
        LibraryScope.SelectedIndex = 0;
        LibraryScope.Visibility = hasExternal || nativeMod ? Visibility.Visible : Visibility.Collapsed;
        LibraryPanel.Visibility = Visibility.Visible;
        Surface.IsEnabled = false;
        RefreshLibrary();
        LibrarySearch.Focus();
    });

    private void SearchLibrary(object sender,RoutedEventArgs e)
    {
        if (LibraryPanel?.Visibility == Visibility.Visible) RefreshLibrary();
    }

    private void RefreshLibrary()
    {
        var query = LibrarySearch.Text.Trim();
        var terms = query.Split(new[] { ' ', '·', '\t' },StringSplitOptions.RemoveEmptyEntries);
        int? id = null, offset = null;
        if (nativeMod)
        {
            // Pin explicit identifiers to their actual records. A loaded ASEG 1731
            // must never outrank requested 173 or match the tail of an offset.
            int cursor = 0;
            if (terms.Length > 1 && terms[0].Equals("ASEG",StringComparison.OrdinalIgnoreCase)) cursor++;
            if (terms.Length > cursor && terms[cursor].All(char.IsAsciiDigit))
                id = int.TryParse(terms[cursor++],out var code) ? code : -1;
            if (terms.Length > cursor && terms[cursor] is { Length: >1 } tail &&
                tail[0] == '@' && tail.Skip(1).All(char.IsAsciiDigit))
            {
                offset = int.TryParse(tail.AsSpan(1),out var address) ? address : -1;
                cursor++;
            }
            if (id != null && terms.Length > cursor) id = -1;
            if (offset != null && terms.Length > cursor) offset = -1;
        }
        var matches = rows.Where(r => (LibraryScope.SelectedIndex switch
            { 1 => !r.External, 2 => r.External, 3 => r.Edited, _ => true }) &&
            (id != null || offset != null
                ? (id == null || r.Source?.Id == id) && (offset == null || r.Source?.Offset == offset)
                : r.Name.Contains(query,StringComparison.OrdinalIgnoreCase) || r.Number.Equals(query,StringComparison.Ordinal))).ToArray();
        LibraryHint.Visibility = LibrarySearch.Text.Length == 0 ? Visibility.Visible : Visibility.Collapsed;
        LibraryCount.Text = $"{matches.Length} / {rows.Length}";
        LibraryEmpty.Visibility = matches.Length == 0 ? Visibility.Visible : Visibility.Collapsed;
        LibraryItems.ItemsSource = matches;
        bool chooseVariant = id != null && offset == null && matches.Length > 1;
        LibraryItems.SelectedItem = chooseVariant ? null : matches.FirstOrDefault(r => !r.External && r.Index == clipIndex)
            ?? matches.FirstOrDefault(r => r.Error == null) ?? matches.FirstOrDefault();
        if (LibraryItems.SelectedItem != null) LibraryItems.ScrollIntoView(LibraryItems.SelectedItem);
        UpdateLibraryDetails();
        if (chooseVariant)
            LibraryNote(T("Kies een variant op de bronpositie @… of voeg @positie aan je zoekopdracht toe.",
                "Choose a variant by its @offset or add @offset to your search."));
    }

    private void LibrarySelection(object sender,SelectionChangedEventArgs e) => UpdateLibraryDetails();

    private void UpdateLibraryDetails()
    {
        var row = LibraryItems.SelectedItem as MotionRow;
        LibraryOpen.IsEnabled = loadingClip == null && row is { Error:null };
        LibraryOpen.Content = nativeMod ? T("Clip openen","Open clip")
            : row?.External == true ? T("Toevoegen en bewerken","Add and edit") : T("Bewerken","Edit");
        var message = row?.Error ?? (row == null ? "" : nativeMod
            ? T("Open de clip om het skelet en de beweging te bekijken. Het spelbestand blijft intact.",
                "Open the clip to view the skeleton and motion. The original game data stays intact.") : row.External
            ? T("Alleen deze clip wordt aan je model toegevoegd. Bestaande animaties blijven behouden.",
                "Only this clip will be added to your model. Your existing animations are kept.")
            : T("Kies een animatie om de sporen en sleutels ervan te bewerken.",
                "Select an animation to edit its tracks and keys."));
        if (row is { Error:null, Source:{ } record })
            message = $"ASEG {record.Id}  ·  @{record.Offset}  ·  " + message;
        if (row?.Error == null && levelSource is { Bound:false })
            message += T(" Alleen het skelet beweegt. Er is geen exacte koppeling met het model.",
                " Only the skeleton moves. There is no exact mesh binding.");
        LibraryNote(message,row?.Error != null);
    }

    private void LibraryNote(string message,bool error = false)
    {
        LibraryStatus.ToolTip = LibraryStatus.Text = message;
        LibraryStatus.Foreground = (Brush)FindResource(error ? "Failure" : "Muted");
    }

    private void OpenLibraryRow(object sender,MouseButtonEventArgs e)
    {
        if (e.ChangedButton == MouseButton.Left && e.OriginalSource is DependencyObject source &&
            ItemsControl.ContainerFromElement(LibraryItems,source) is ListBoxItem) OpenLibrarySelection(sender,e);
    }

    private void DismissLibrary(object sender,RoutedEventArgs e)
    {
        loadingClip?.Cancel();
        LibraryPanel.Visibility = Visibility.Collapsed;
        LibraryItems.ItemsSource = null;
        rows = [];
        Surface.IsEnabled = true;
        Timeline.Focus();
    }

    private void SetLoading(bool active)
    {
        LibrarySearch.IsEnabled = LibraryScope.IsEnabled = LibraryItems.IsEnabled = !active;
        LibraryOpen.IsEnabled = !active && LibraryItems.SelectedItem is MotionRow { Error:null };
    }

    private async void OpenLibrarySelection(object sender,RoutedEventArgs e)
    {
        if (LibraryItems.SelectedItem is not MotionRow { Error:null } row || loadingClip != null) return;
        if (!row.External)
        {
            DismissLibrary(sender,e);
            Clips.SelectedIndex = row.Index;
            return;
        }
        if (levelSource is not { } level) return;
        using var request = new CancellationTokenSource();
        loadingClip = request;
        var token = request.Token;
        SetLoading(true);
        LibraryNote(T("Animatie uit je installatie laden…","Loading the animation from your installation…"));
        try
        {
            var current = doc;
            var (data,native,first) = await Task.Run(async () =>
            {
                var bytes = await level.Decode(row.Index,token);
                token.ThrowIfCancellationRequested();
                var source = GltfModels.ReadAnimation(bytes);
                if (source.Clips.Length != level.Embedded+1 || source.Clips[^1].Name != row.Name)
                    throw new InvalidDataException(T("De animatie hoort niet bij deze selectie.","The animation does not match your selection."));
                var clip = source.Clips[^1];
                var combined = current.AddLevelClip(clip,row.Index);
                token.ThrowIfCancellationRequested();
                return (combined,clip,level.Bound ? source.FirstSkinChannel(clip) : clip.Channels[0]);
            },token);
            if (token.IsCancellationRequested || !IsVisible || doc != current || !LibraryPanel.IsVisible) return;
            level.Mod?.Remember(row.Index,native);
            Change(data,current.Animation.Clips.Length,first.Node,0,first.Path,loadingLevel:true);
            DismissLibrary(sender,e);
            if (!level.Bound) Note(T("Alleen het skelet beweegt. Er is geen exacte koppeling met het model.",
                "Only the skeleton moves. There is no exact mesh binding."));
        }
        catch (OperationCanceledException) when (token.IsCancellationRequested) { }
        catch (Exception issue) when (issue is IOException or InvalidOperationException or UnauthorizedAccessException
            or System.ComponentModel.Win32Exception or InvalidDataException or System.Text.Json.JsonException
            or ArgumentException or IndexOutOfRangeException or OverflowException or KeyNotFoundException or NotSupportedException)
        {
            if (!token.IsCancellationRequested) LibraryNote(T("Clip niet toegevoegd. ","Clip not added. ") + issue.Message,true);
        }
        finally
        {
            loadingClip = null;
            SetLoading(false);
        }
    }
}
