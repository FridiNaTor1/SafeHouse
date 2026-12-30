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

    private sealed record MotionRow(int Index,string Number,string Name,string Info,string Help,bool External,string? Error);
    private LevelSource? levelSource;
    private MotionRow[] rows = [];
    private CancellationTokenSource? loadingClip;

    private void InitLibrary()
    {
        Library.Content = T("Zoeken","Find");
        Library.ToolTip = T("Zoek en bewerk een animatie  ·  Ctrl+F","Find and edit an animation  ·  Ctrl+F");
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
        AutoCommit();
        var result = new List<MotionRow>();
        var loaded = new HashSet<int>();
        if (levelSource is { InitiallyLoaded: >= 0 } source) loaded.Add(source.InitiallyLoaded);
        for (int i=0; i<doc.Animation.Clips.Length; i++)
        {
            var clip = doc.Animation.Clips[i];
            if (doc.LevelOrdinal(i) is int ordinal) loaded.Add(ordinal);
            var count = clip.Channels.Length;
            var tracks = count == 1 ? T("1 spoor","1 track") : T($"{count} sporen",$"{count} tracks");
            var info = clip.Error == null ? $"{clip.Duration:0.###} s  ·  {tracks}" : T("Niet beschikbaar","Unavailable");
            result.Add(new(i,$"{i+1:00}",clip.Name,info,clip.Error ?? clip.Name,false,clip.Error));
        }
        if (levelSource is { } level)
        {
            var origin = level.Bound ? T("Uit het level","From level") : T("Level · alleen skelet","Level · skeleton only");
            for (int i=level.Embedded; i<level.Names.Length; i++)
                if (!loaded.Contains(i))
                    result.Add(new(i,$"{result.Count+1:00}",level.Names[i],origin,level.Names[i],true,null));
        }
        rows = result.ToArray();
        LibrarySearch.Clear();
        var hasExternal = rows.Any(r => r.External);
        LibraryScope.ItemsSource = new[] { T("Alle animaties","All animations"),T("In dit model","In this model"),T("Uit het level","From level") };
        LibraryScope.SelectedIndex = 0;
        LibraryScope.Visibility = hasExternal ? Visibility.Visible : Visibility.Collapsed;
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
        var matches = rows.Where(r => (LibraryScope.SelectedIndex switch
            { 1 => !r.External, 2 => r.External, _ => true }) &&
            (r.Name.Contains(query,StringComparison.OrdinalIgnoreCase) || r.Number.Equals(query,StringComparison.Ordinal))).ToArray();
        LibraryHint.Visibility = LibrarySearch.Text.Length == 0 ? Visibility.Visible : Visibility.Collapsed;
        LibraryCount.Text = $"{matches.Length} / {rows.Length}";
        LibraryEmpty.Visibility = matches.Length == 0 ? Visibility.Visible : Visibility.Collapsed;
        LibraryItems.ItemsSource = matches;
        LibraryItems.SelectedItem = matches.FirstOrDefault(r => !r.External && r.Index == clipIndex)
            ?? matches.FirstOrDefault(r => r.Error == null) ?? matches.FirstOrDefault();
        if (LibraryItems.SelectedItem != null) LibraryItems.ScrollIntoView(LibraryItems.SelectedItem);
        UpdateLibraryDetails();
    }

    private void LibrarySelection(object sender,SelectionChangedEventArgs e) => UpdateLibraryDetails();

    private void UpdateLibraryDetails()
    {
        var row = LibraryItems.SelectedItem as MotionRow;
        LibraryOpen.IsEnabled = loadingClip == null && row is { Error:null };
        LibraryOpen.Content = row?.External == true ? T("Toevoegen en bewerken","Add and edit") : T("Bewerken","Edit");
        var message = row?.Error ?? (row == null ? "" : row.External
            ? T("Alleen deze clip wordt aan je model toegevoegd. Bestaande animaties blijven behouden.",
                "Only this clip will be added to your model. Your existing animations are kept.")
            : T("Kies een animatie om de sporen en sleutels ervan te bewerken.",
                "Select an animation to edit its tracks and keys."));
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
            var (data,native) = await Task.Run(async () =>
            {
                var bytes = await level.Decode(row.Index,token);
                token.ThrowIfCancellationRequested();
                var source = GltfModels.ReadAnimation(bytes);
                if (source.Clips.Length != level.Embedded+1 || source.Clips[^1].Name != row.Name)
                    throw new InvalidDataException(T("De animatie hoort niet bij deze selectie.","The animation does not match your selection."));
                var clip = source.Clips[^1];
                var combined = current.AddLevelClip(clip,row.Index);
                return (combined,clip);
            },token);
            if (token.IsCancellationRequested || !IsVisible || doc != current || !LibraryPanel.IsVisible) return;
            level.Mod?.Remember(row.Index,native);
            var first = native.Channels[0];
            Change(data,current.Animation.Clips.Length,first.Node,0,first.Path);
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
