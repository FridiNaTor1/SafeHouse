using System.Collections.ObjectModel;
using System.IO;
using System.Windows;
using System.Windows.Automation;
using System.Windows.Controls;
using System.Windows.Input;
using Actor = SlySdk.Native.SafeHouseCharacterIndex.Actor;
using Game = SlySdk.Native.SafeHouseInstallations.Installation;

namespace SlySdk.Native;

internal partial class AnimationCatalogWindow : Window
{
    private sealed record Scope(string Label, int? Record = null, string? Group = null, int? Class = null);
    private sealed record Outfit(string Label, int? Id);
    internal sealed record Entry(Actor Owner, LevelMotions.Motion? Clip, string ActorLabel, string Number,
        string Timing, string State, string Detail, bool Unique, int? UnavailableOffset = null)
    {
        public string Origin => $"{Owner.World}  ·  #{Owner.Oid}  ·  G{Owner.GroupIndex}";
        internal bool Matches(string[] terms)
        {
            if (terms.Length == 0) return true;
            var searchable = $"{Number} {ActorLabel} {Origin} {Owner.Group} {Owner.ClassName} @{Clip?.Offset ?? UnavailableOffset} {State}";
            for (int i = 0; i < terms.Length; ++i)
            {
                // An explicit ASEG number must not match an unrelated byte offset or a longer ID.
                if (terms[i].Equals("ASEG",StringComparison.OrdinalIgnoreCase) && i+1 < terms.Length &&
                    terms[i+1].All(char.IsAsciiDigit))
                {
                    var exact = "ASEG " + terms[++i];
                    if (Number != exact && !Number.StartsWith(exact + " ",StringComparison.Ordinal)) return false;
                }
                else if (!searchable.Contains(terms[i],StringComparison.OrdinalIgnoreCase)) return false;
            }
            return true;
        }
    }

    private readonly bool english;
    private readonly Game game;
    private readonly string cache;
    private readonly Actor? initial;
    private readonly Func<Actor, string> actorName;
    private readonly CancellationTokenSource lifetime = new();
    private readonly SemaphoreSlim reader = new(1, 1);
    private CancellationTokenSource? scan;
    private readonly Dictionary<Actor, Entry[]> indexed = [];
    private readonly ObservableCollection<Entry> visible = [];
    private Actor[] actors = [], scope = [];
    private int unavailableLevels, completed, supported, skipped;
    private bool ready;
    private string? outfitOwner;
    internal (Actor Actor, int Offset)? Result { get; private set; }
    internal Task Loading { get; private set; } = Task.CompletedTask;
    private string T(string nl, string en) => english ? en : nl;
    private string Edition => game.Region == "Europe" ? "PAL" : game.Region;

    internal AnimationCatalogWindow(Window owner, Game source, bool inEnglish, string cacheRoot,
        Func<Actor, string> label, Actor? current)
    {
        english = inEnglish;
        game = source;
        cache = cacheRoot;
        initial = current;
        actorName = label;
        InitializeComponent();
        Owner = owner;
        Icon = owner.Icon;
        ShowActivated = owner.ShowActivated;
        FontFamily = owner.FontFamily;
        FontSize = Math.Clamp(owner.FontSize, 13, 16);
        Width = Math.Min(924, Math.Max(410, SystemParameters.WorkArea.Width - 24));
        Height = Math.Min(650, Math.Max(415, SystemParameters.WorkArea.Height - 24));
        MinWidth = Math.Min(556, Width);
        MinHeight = Math.Min(460, Height);
        Header.Text = T("Originele animaties", "Original animations") + "  ·  " + Edition;
        Title = Header.Text + "  ·  SlyForge Studio";
        LevelTitle.Text = T("Bronlevel", "Source level");
        ActorTitle.Text = T("Personage", "Character");
        FindTitle.Text = T("Naam, object of ASEG", "Name, object or ASEG");
        OpenClip.Content = T("Clip openen", "Open clip");
        Cancel.Content = T("Annuleren", "Cancel");
        Other.Content = T("Andere bronnen…", "Other sources…");
        Other.Click += async (_, _) => await BrowseOther();
        AutomationProperties.SetName(Search, FindTitle.Text);
        AutomationProperties.SetName(Levels, LevelTitle.Text);
        AutomationProperties.SetName(Actors, ActorTitle.Text);
        AutomationProperties.SetName(Outfits, T("Kostuum", "Outfit"));
        AutomationProperties.SetName(Results, Header.Text);
        Levels.IsEnabled = Actors.IsEnabled = Pause.IsEnabled = false;
        Results.ItemsSource = visible;
        Results.SelectionChanged += (_, _) => DetailsForSelection();
        Results.MouseDoubleClick += (_, e) =>
        {
            if (e.ChangedButton == MouseButton.Left && e.OriginalSource is DependencyObject child &&
                ItemsControl.ContainerFromElement(Results, child) is ListBoxItem) Choose();
        };
        OpenClip.Click += (_, _) => Choose();
        Levels.SelectionChanged += (_, _) => Rescan();
        Actors.SelectionChanged += (_, _) => Rescan();
        Search.TextChanged += (_, _) =>
        {
            var query = Search.Text.Split((char[]?)null, StringSplitOptions.RemoveEmptyEntries);
            Results.Items.Filter = item => item is Entry entry && entry.Matches(query);
            if (Results.SelectedIndex < 0 && Results.Items.Count > 0) Results.SelectedIndex = 0;
            Empty.Visibility = Results.Items.IsEmpty ? Visibility.Visible : Visibility.Collapsed;
            DetailsForSelection();
        };
        Pause.Click += (_, _) => { if (scan != null) PauseReading(); else Rescan(); };
        Loaded += (_, _) => Loading = Start();
        Closed += (_, _) => { lifetime.Cancel(); scan?.Cancel(); lifetime.Dispose(); };
    }

    private async Task BrowseOther()
    {
        bool resume = scan != null;
        if (resume) PauseReading();
        try { await AnimationOther.Browse(this, game, english); }
        catch (Exception issue) { if (IsVisible) Details.Text = issue.Message; }
        finally { if (resume && IsVisible) Rescan(); }
    }

    private async Task Start()
    {
        var token = lifetime.Token;
        Progress.Text = T("Levels en personages lezen…", "Reading levels and characters…");
        DetailsForSelection();
        try
        {
            if (!LevelMotions.Available)
                throw new InvalidDataException(T("SlyMotionReader.exe ontbreekt. Herstel de Studio-installatie.",
                    "SlyMotionReader.exe is missing. Repair the Studio installation."));
            var result = await Task.Run(() => Inventory(game, token), token);
            token.ThrowIfCancellationRequested();
            actors = result.Actors;
            unavailableLevels = result.Missing;
            Scope[] worlds = [new(T("Alle levels", "All levels")), ..game.Worlds.OrderBy(w => w.Code)
                .Select(w => new Scope($"{w.Code} · {w.Record}", w.Record))];
            Scope[] cast = [new(T("Alle personages", "All characters")), ..actors
                .DistinctBy(a => (a.Group, a.ClassId)).OrderBy(actorName).ThenBy(a => a.ClassId)
                .Select(a => new Scope($"{actorName(a)} · {a.ClassName}", Group:a.Group, Class:a.ClassId))];
            Levels.ItemsSource = worlds;
            Actors.ItemsSource = cast;
            Levels.SelectedItem = worlds.FirstOrDefault(w => w.Record == initial?.WorldRecord) ?? worlds[0];
            Actors.SelectedItem = cast.FirstOrDefault(a => a.Group == initial?.Group && a.Class == initial?.ClassId) ?? cast[0];
            Levels.IsEnabled = Actors.IsEnabled = ready = true;
            Search.Focus();
            await Scan();
        }
        catch (OperationCanceledException) when (token.IsCancellationRequested) { }
        catch (Exception issue) { if (!token.IsCancellationRequested) Progress.Text = issue.Message; }
    }

    private static (Actor[] Actors, int Missing) Inventory(Game game, CancellationToken token)
    {
        var actors = new List<Actor>();
        int missing = 0;
        foreach (var world in game.Worlds)
        {
            token.ThrowIfCancellationRequested();
            try
            {
                if (world.Code is "" or "." or ".." || world.Code.IndexOfAny(Path.GetInvalidFileNameChars()) >= 0 ||
                    !File.Exists(Path.Combine(game.DataDirectory, "Worlds", world.Code, world.Code + ".world.json")))
                { ++missing; continue; }
                actors.AddRange(SafeHouseCharacterIndex.Read(game with { Worlds = [world] }));
            }
            catch (Exception issue) when (issue is IOException or UnauthorizedAccessException or InvalidDataException
                or System.Text.Json.JsonException or InvalidOperationException or ArgumentException or FormatException
                or KeyNotFoundException or OverflowException) { ++missing; }
        }
        return (actors.ToArray(), missing);
    }

    private void Rescan()
    {
        if (ready && !lifetime.IsCancellationRequested) Loading = Scan();
    }

    private void PauseReading()
    {
        scan?.Cancel();
        scan = null;
        ProgressText();
    }

    private async Task Scan()
    {
        if (Levels.SelectedItem is not Scope world || Actors.SelectedItem is not Scope actor) return;
        scan?.Cancel();
        using var request = CancellationTokenSource.CreateLinkedTokenSource(lifetime.Token);
        scan = request;
        var token = request.Token;
        scope = actors.Where(a => (!world.Record.HasValue || a.WorldRecord == world.Record) &&
            (actor.Group == null || a.Group == actor.Group && a.ClassId == actor.Class))
            .OrderBy(a => a.SourceIdentity == initial?.SourceIdentity ? 0 : 1)
            .ThenBy(a => a.WorldRecord).ThenBy(a => a.GroupIndex).ThenBy(a => a.Oid).ToArray();
        Levels.ToolTip = world.Label;
        Actors.ToolTip = actor.Label;
        visible.Clear();
        completed = supported = skipped = 0;
        ProgressText();
        try
        {
            // One reader at a time. Narrowing the filters cancels the previous child
            // process, and results from an old selection never enter the current view.
            foreach (var owner in scope)
            {
                token.ThrowIfCancellationRequested();
                if (!indexed.TryGetValue(owner, out var rows))
                {
                    await reader.WaitAsync(token);
                    try { rows = await Task.Run(() => ReadOwner(owner, token), token); }
                    finally { reader.Release(); }
                    token.ThrowIfCancellationRequested();
                    indexed[owner] = rows;
                }
                foreach (var row in rows)
                {
                    if (row.Clip != null) ++supported;
                    else ++skipped;
                    visible.Add(row);
                }
                ++completed;
                ProgressText();
                if (Results.SelectedIndex < 0 && Results.Items.Count > 0) Results.SelectedIndex = 0;
                if (completed % 10 == 0) await System.Windows.Threading.Dispatcher.Yield();
            }
        }
        catch (OperationCanceledException) when (token.IsCancellationRequested) { }
        catch (Exception issue) { if (!token.IsCancellationRequested) Details.Text = issue.Message; }
        finally
        {
            if (ReferenceEquals(scan, request)) { scan = null; ProgressText(); }
        }
    }

    private async Task<Entry[]> ReadOwner(Actor owner, CancellationToken token)
    {
        var label = actorName(owner);
        Entry Problem(string status, string message) => new(owner, null, label, "—", "", status, message, false);
        try
        {
            var (clips, omitted, slots, notices) = await LevelMotions.Catalog(game, owner, cache, token);
            var repeated = clips.Select(clip => clip.Id).Concat(notices.Select(row => unchecked((int)row.Id)))
                .GroupBy(id => id).Where(g => g.Count() > 1).Select(g => g.Key).ToHashSet();
            var rows = new List<Entry>();
            foreach (var clip in clips.OrderBy(c => c.Id).ThenBy(c => c.Offset))
            {
                bool unique = clip.Id > 0 && !repeated.Contains(clip.Id);
                var timing = $"{clip.Ticks / (60d * clip.Rate):0.###} s  ·  {clip.Ticks} ticks";
                var status = unique ? T("Unieke bron", "Unique record") : clip.Id <= 0 ?
                    T("Alleen bekijken", "Preview only") : T("Variant · v3", "Variant · v3");
                if (!unique) status += $" · @{clip.Offset}" + (clip.Graph > 0 ? $" · SM {clip.Graph}" : "");
                var note = unique ? T("Studio controleert de botten en tijdsduur bij het openen. Export vereist een exacte koppeling.",
                    "Studio checks the skeleton and duration on opening. Export requires an exact match.") :
                    clip.Id <= 0 ? T("Deze bron heeft geen bruikbaar nummer.", "The record has no usable identifier.") :
                    T("Dit nummer komt vaker voor. Alleen deze opname wordt gewijzigd. Vereist Motion Overlay v3.",
                      "This ID occurs more than once. Only this record will change. Requires Motion Overlay v3.");
                if (clip.Pose)
                    note = T("Aangehouden houding met de oorspronkelijke duur en snelheid. ",
                             "Held pose with its original duration and playback rate. ") + note;
                rows.Add(new(owner, clip, label, $"ASEG {clip.Id}" + (clip.Pose ? " · Pose" : ""), timing, status,
                    $"{owner.Group} · CID {owner.ClassId:X} · @{clip.Offset} · {slots} " +
                    T("botten", "joints") + " · " + note, unique));
            }
            foreach (var unavailable in notices.OrderBy(n => n.Id).ThenBy(n => n.Offset))
            {
                var reason = unavailable.Reason switch
                {
                    1 => T("Geen actief lichaamsspoor", "No enabled body track"),
                    2 => T("Geen meetbare verandering op de ticks", "No measurable change on the ticks"),
                    3 => T("Duur, snelheid of omvang buiten bereik", "Duration, speed or size outside limits"),
                    4 => T("Leeslimiet bereikt", "Reader workload limit"),
                    6 => T("Geen afspeelduur", "Zero playback duration"),
                    7 => T("Sporen van andere objecten", "Other object tracks"),
                    8 => T("Geen sporen", "No tracks"),
                    9 => T("Alleen gebeurtenissen", "Events only"),
                    10 => T("Geen ingebedde opname", "No embedded motion data"),
                    11 => T("Exacte basispose", "Exact bind pose"),
                    12 => T("Onder de meetgrens", "Below precision limit"),
                    13 => T("Alleen parameters", "Parameter tracks only"),
                    _ => T("Niet ondersteunde opname", "Unsupported record")
                };
                rows.Add(new(owner, null, label, $"ASEG {unavailable.Id}", $"@{unavailable.Offset}", reason,
                    $"{owner.Group} · CID {owner.ClassId:X} · @{unavailable.Offset} · {reason}. " +
                    T("Geen bewerkbare lichaamsanimatie uit deze bron.", "No editable body animation from this source."),
                    false, unavailable.Offset));
            }
            if (notices.Length == 0 && (omitted > 0 || clips.Length == 0))
                rows.Add(Problem(omitted > 0 ? T($"{omitted} niet ondersteund", $"{omitted} unsupported") :
                    T("Geen lichaamsclips", "No body clips"),
                    T("De reader vond hier geen extra veilige lichaamssporen.", "No additional supported body tracks were found.")));
            return rows.ToArray();
        }
        catch (Exception issue) when (issue is not OperationCanceledException and not OutOfMemoryException)
        {
            return [Problem(T("Bron niet leesbaar", "Unreadable source"), issue.Message)];
        }
    }

    private void ProgressText()
    {
        Progress.Text = T($"{supported:N0} clips  ·  {completed}/{scope.Length} bronnen  ·  {skipped} meldingen",
            $"{supported:N0} clips  ·  {completed}/{scope.Length} sources  ·  {skipped} notices");
        if (unavailableLevels != 0) Progress.Text += T($"  ·  {unavailableLevels} levels onleesbaar", $"  ·  {unavailableLevels} levels unavailable");
        Pause.Content = scan != null ? T("Pauzeren", "Pause") : T("Hervatten", "Resume");
        Pause.IsEnabled = completed < scope.Length;
        Empty.Text = scan != null ? T("Clips zoeken…", "Finding clips…") : T("Geen resultaten", "No matches");
        Empty.Visibility = Results.Items.Count == 0 ? Visibility.Visible : Visibility.Collapsed;
    }

    private void DetailsForSelection()
    {
        var row = Results.SelectedItem as Entry;
        OpenClip.IsEnabled = row?.Clip != null;
        Details.Text = row?.Detail ?? T("Kies een personage of zoek naar een animatienummer.",
            "Choose a character or search for an animation number.");
        Outfits.Visibility = row?.Clip != null && row.Owner.Outfits.Length > 0 ? Visibility.Visible : Visibility.Collapsed;
        if (row == null) return;
        Outfit[] options = [new(T("Standaardmodel", "Default model"), null),
            ..row.Owner.Outfits.Select(o => new Outfit(T("Kostuum ", "Outfit ") + o, o))];
        var id = outfitOwner == row.Owner.SourceIdentity && Outfits.SelectedItem is Outfit previous
            ? previous.Id : row.Owner.SourceIdentity == initial?.SourceIdentity ? initial?.OutfitId : null;
        outfitOwner = row.Owner.SourceIdentity;
        Outfits.ItemsSource = options;
        Outfits.SelectedItem = options.FirstOrDefault(o => o.Id == id) ?? options[0];
    }

    private void Choose()
    {
        if (Results.SelectedItem is not Entry { Clip:not null } row) return;
        Result = (row.Owner with { OutfitId = (Outfits.SelectedItem as Outfit)?.Id }, row.Clip.Offset);
        DialogResult = true;
    }
}
