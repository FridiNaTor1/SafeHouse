using System.Buffers.Binary;
using System.IO;
using System.Text.Json;
using System.Windows;
using System.Windows.Automation;
using System.Windows.Controls;
using System.Windows.Input;
using System.Windows.Media;
using Microsoft.Win32;
using Actor = SlySdk.Native.SafeHouseCharacterIndex.Actor;
using Game = SlySdk.Native.SafeHouseInstallations.Installation;

namespace SlySdk.Native;

public partial class RigSourcePicker : Window
{
    internal enum Group { Characters, Project, Objects, Sample }
    internal sealed record Item(Group Source, string Label, string Detail, string Key,
        Actor[]? Actors = null, ImageSource? Image = null, bool CopyOnly = false, byte[]? ProjectBytes = null)
    {
        public bool IsCharacter => Source == Group.Characters;
        public bool HasImage => Image != null;
        public string Help => IsCharacter || Key.StartsWith("sample:", StringComparison.Ordinal) ? Label + " · " + Detail : Key;
    }
    internal sealed record Choice(Item Model, Game? Edition = null, Actor? Actor = null, int? MotionOffset = null);
    internal Func<Window, Game, Choice?>? CatalogChoice { get; init; }
    private sealed record InstallationRow(Game Game, string Label);
    private sealed record LevelRow(Actor Actor, string Label);
    private sealed record OutfitRow(int? Id, string Label);

    private readonly bool english;
    private readonly Func<Group, Game?, Task<Item[]>> getItems;
    private readonly Func<Choice, CancellationToken, Task<RigWorkshop>> prepare;
    private readonly Func<int, string> outfitName;
    private readonly Choice? initial;
    private readonly List<Item> localFiles = [];
    private Group group;
    private Item[] rows = [];
    private string[] terms = [];
    private Game? outfitGame;
    private Actor? outfitActor;
    private long revision;
    private long infoRequest;
    private bool ready, indexing;
    private CancellationTokenSource? loading;
    internal RigWorkshop? Editor { get; private set; }
    internal Choice? Result { get; private set; }
    internal Actor? SelectedLevelActor => (Level.SelectedItem as LevelRow)?.Actor;
    internal Item[] OpenedFiles => localFiles.DistinctBy(x => x.Key, StringComparer.OrdinalIgnoreCase).ToArray();
    private Game? GameSource => (Edition.SelectedItem as InstallationRow)?.Game;
    private string T(string nl, string en) => english ? en : nl;

    internal RigSourcePicker(bool english, IReadOnlyList<Game> games, Game? current, Choice? initial,
        Func<Group, Game?, Task<Item[]>> getItems, Func<Choice, CancellationToken, Task<RigWorkshop>> prepare,
        Func<int, string> outfitName, bool hasProject, Item[]? files = null)
    {
        this.english = english;
        this.initial = initial;
        this.getItems = getItems;
        this.prepare = prepare;
        this.outfitName = outfitName;
        InitializeComponent();
        Width = Math.Min(Width, SystemParameters.WorkArea.Width);
        Height = Math.Min(Height, SystemParameters.WorkArea.Height);
        Title = T("SlyForge  ·  Model- en animatiestudio", "SlyForge  ·  Model & Animation Studio");
        Heading.Text = T("Kies een model", "Choose a model");
        Subtitle.Text = T("Kies Spelpersonages voor de levelanimaties of open je eigen model.",
            "Choose Game characters for level animations or open your own model.");
        Label(Browse, BrowseLabel, T("Open GLB of glTF…", "Open GLB or glTF…"), "Ctrl+O");
        Label(Characters, CharactersLabel, T("Spelpersonages", "Game characters"), "Ctrl+1");
        Label(Project, ProjectLabel, T("Projectmodellen", "Project models"), "Ctrl+2");
        Label(Objects, ObjectsLabel, T("Losse objecten", "Other objects"), "Ctrl+3");
        Label(Sample, SampleLabel, T("Voorbeeld · Lamp", "Sample · Lamp"), T("4 botten · 1 clip", "4 joints · 1 clip"));
        EditionLabel.Text = T("Spelversie", "Game edition");
        Catalog.Content = T("Alle animaties…", "All animations…");
        Catalog.ToolTip = T("Zoek animaties in alle geïndexeerde levels van deze spelversie.",
            "Search animations across indexed levels of this edition.");
        GameFolder.Content = T("Kies spelmap…", "Choose game folder…");
        GameFolder.ToolTip = T("Gebruik een uitgepakte Sly 3-map in dit venster. Je vaste spelkeuze blijft behouden.",
            "Use an extracted Sly 3 folder in this window. Your default game stays unchanged.");
        ModelFolder.Content = T("Kies modelmap…", "Choose model folder…");
        ModelFolder.ToolTip = T("Toon alle GLB- en glTF-bestanden in één map.", "List the GLB and glTF files in a folder.");
        SelectionLabel.Text = T("SELECTIE", "SELECTION");
        LevelLabel.Text = T("Level en groep", "Level and group");
        OutfitLabel.Text = T("Outfit", "Outfit");
        AutomationProperties.SetName(Edition, EditionLabel.Text);
        AutomationProperties.SetName(Level, LevelLabel.Text);
        AutomationProperties.SetName(Outfit, OutfitLabel.Text);
        AutomationProperties.SetName(Results, T("Modellen", "Models"));
        AutomationProperties.SetName(ResetSearch, T("Wis zoekopdracht", "Clear search"));
        ResetSearch.ToolTip = AutomationProperties.GetName(ResetSearch);
        Cancel.Content = T("Annuleren", "Cancel");
        var selectedGame = initial?.Edition ?? current;
        foreach (var game in games) Edition.Items.Add(EditionItem(game));
        if (selectedGame != null) SetGame(selectedGame);
        else if (Edition.Items.Count > 0) Edition.SelectedIndex = 0;
        if (files != null) localFiles.AddRange(files);
        if (initial?.Model.Source == Group.Objects) localFiles.Insert(0, initial.Model);
        var first = initial?.Model.Source ?? (hasProject ? Group.Project : GameSource != null ? Group.Characters : Group.Objects);
        group = first == Group.Sample ? Group.Objects : first;
        Loaded += (_, _) => { ready = true; LoadGroup(group); Search.Focus(); };
        Closed += (_, _) => { ready = false; revision++; if (Editor == null) loading?.Cancel(); };

        static void Label(Button button, TextBlock caption, string title, string tip)
        {
            caption.Text = title;
            AutomationProperties.SetName(button, title);
            button.ToolTip = title + "  ·  " + tip;
        }
    }

    private static InstallationRow EditionItem(Game game) => new(game, game.Region == "Europe" ? "Sly 3 PAL" : "Sly 3 USA");

    private void SetGame(Game game)
    {
        var match = Edition.Items.Cast<InstallationRow>().FirstOrDefault(row => row.Game.ManifestPath == game.ManifestPath);
        if (match == null) Edition.Items.Add(match = EditionItem(game));
        Edition.SelectedItem = match;
    }

    private void ChangeEdition(object sender, SelectionChangedEventArgs e)
    {
        if (ready && group == Group.Characters) LoadGroup(group);
    }

    private void SelectSource(object sender, RoutedEventArgs e) =>
        LoadGroup(sender == Project ? Group.Project : sender == Objects ? Group.Objects : Group.Characters);

    private async void LoadGroup(Group source)
    {
        if (!ready || loading != null) return;
        long id = ++revision;
        group = source;
        var characters = group == Group.Characters;
        Characters.Tag = characters ? "active" : null;
        Project.Tag = group == Group.Project ? "active" : null;
        Objects.Tag = group == Group.Objects ? "active" : null;
        GameOptions.Visibility = characters ? Visibility.Visible : Visibility.Collapsed;
        ModelFolder.Visibility = group == Group.Objects ? Visibility.Visible : Visibility.Collapsed;
        Edition.Visibility = EditionLabel.Visibility = GameSource != null ? Visibility.Visible : Visibility.Collapsed;
        Catalog.Visibility = characters && GameSource != null && CatalogChoice != null ? Visibility.Visible : Visibility.Collapsed;
        Edition.ToolTip = GameSource?.DataDirectory;
        SearchHint.Text = characters ? T("Naam, level of object-ID", "Name, level or object ID") : T("Zoek een model", "Search models");
        Search.ToolTip = SearchHint.Text + "  ·  Ctrl+F";
        AutomationProperties.SetName(Search, SearchHint.Text);
        rows = [];
        indexing = true;
        Search.Clear();
        RefreshResults();
        try
        {
            var models = await getItems(group, GameSource);
            if (id != revision) return;
            rows = source == Group.Objects
                ? localFiles.Concat(models).DistinctBy(x => x.Key, StringComparer.OrdinalIgnoreCase).ToArray() : models;
            indexing = false;
            RefreshResults();
        }
        catch (Exception issue) when (CanReport(issue))
        {
            if (id != revision) return;
            indexing = false;
            RefreshResults();
            ShowStatus(issue.Message, true);
        }
    }

    private void SearchChanged(object sender, TextChangedEventArgs e)
    {
        if (ready) RefreshResults();
    }

    private void ClearSearch(object sender, RoutedEventArgs e) { Search.Clear(); Search.Focus(); }

    private void RefreshResults()
    {
        terms = Search.Text.Split(' ', StringSplitOptions.RemoveEmptyEntries | StringSplitOptions.TrimEntries);
        SearchHint.Visibility = Search.Text.Length == 0 ? Visibility.Visible : Visibility.Collapsed;
        ResetSearch.Visibility = Search.Text.Length > 0 ? Visibility.Visible : Visibility.Collapsed;
        var matches = terms.Length == 0 ? rows : rows.Where(row => row.Actors != null
            ? row.Actors.Any(a => Matches(row, a)) : Matches(row, null)).ToArray();
        var previous = Results.SelectedItem as Item;
        var key = previous?.Key ?? initial?.Model.Key;
        Results.ItemsSource = matches;
        Results.SelectedItem = matches.FirstOrDefault(row => row.Key == key) ?? matches.FirstOrDefault();
        if (Results.SelectedItem != null) Results.ScrollIntoView(Results.SelectedItem);
        MatchCount.Text = indexing ? "" : T($"{matches.Length:N0} van {rows.Length:N0}", $"{matches.Length:N0} of {rows.Length:N0}");
        Empty.Visibility = matches.Length == 0 ? Visibility.Visible : Visibility.Collapsed;
        Empty.Text = indexing ? T("Modellen zoeken…", "Finding models…")
            : terms.Length > 0 ? T("Geen resultaat. Probeer een andere zoekterm.", "No results. Try a different search.")
            : group == Group.Project ? T("Geen losse projectmodellen. Open een GLB of glTF om er een toe te voegen.",
                "No standalone project models. Open a GLB or glTF to add one.")
            : group == Group.Characters ? T("Kies de uitgepakte Sly 3-map met spelpersonages.",
                "Choose the extracted Sly 3 folder containing your characters.")
            : T("Kies een map met GLB- of glTF-modellen.", "Choose a folder with GLB or glTF models.");
        if (matches.Length == 0) DescribeSelection();
        // Editing only the level often leaves the same character row selected.
        // WPF does not raise SelectionChanged in that case.
        else if (previous?.Actors is { } actors && ReferenceEquals(previous,Results.SelectedItem))
            RefreshLevels(previous,actors);
    }

    private bool Matches(Item row, Actor? actor)
    {
        var text = actor == null ? row.Label + " " + row.Key + " " + row.Detail :
            $"{row.Label} {actor.World} {actor.Group} {actor.ClassName} {actor.GroupIndex} {actor.Oid}";
        return terms.All(term => text.Contains(term, StringComparison.OrdinalIgnoreCase));
    }

    private void SelectRow(object sender, SelectionChangedEventArgs e)
    {
        if (ready) DescribeSelection();
    }

    private void DescribeSelection()
    {
        var item = Results.SelectedItem as Item;
        bool character = item?.IsCharacter == true;
        CharacterOptions.Visibility = character ? Visibility.Visible : Visibility.Collapsed;
        ModelName.Text = item?.Label ?? "—";
        Reference.Text = item?.Detail ?? "";
        DescribeModel(item);
        OpenModel.Content = character ? T("Bekijk animaties", "View animations") : T("Open model", "Open model");
        OpenModel.IsEnabled = item != null && loading == null;
        OpenModel.ToolTip = OpenModel.Content + "  ·  Enter";
        ActionTitle.Text = character ? T("Skelet en levelclips", "Skeleton and level clips")
            : group == Group.Project && item is { CopyOnly: false } ? T("Projectmodel", "Project model")
            : T("Eigen kopie", "Editable copy");
        ActionHint.Text = character ? T("Het spel blijft intact. Voor een exact gekoppelde clip kun je wijzigingen als .sly3mod bewaren.",
                "Game data stays intact. For an exactly matched clip you can save edits as a .sly3mod.")
            : group == Group.Project && item is { CopyOnly: false } ? T("Werk dit model bij in je project of bewaar een aparte GLB.",
                "Update this model in your project or save a separate GLB.")
            : T("Bewaar een nieuw model in je project of exporteer als GLB. Het origineel blijft intact.",
                "Add a new model to your project or export a GLB. The original stays intact.");
        if (item == null)
        {
            ActionTitle.Text = T("Eigen bestand", "Your own file");
            ActionHint.Text = T("Sleep een GLB of glTF hierheen of open een bestand met Ctrl+O.",
                "Drop a GLB or glTF here or press Ctrl+O to open a file.");
        }
        ShowStatus(T("Enter om te openen   ·   Ctrl+F om te zoeken", "Enter to open   ·   Ctrl+F to search"));
        if (item?.Actors is { } actors) RefreshLevels(item,actors);
    }

    private void RefreshLevels(Item item,Actor[] actors)
    {
        var selected = SelectedLevelActor;
        var levels = actors.Where(a => terms.Length == 0 || Matches(item, a))
            .Select(a => new LevelRow(a, $"{a.World}  ·  #{a.GroupIndex}")).ToArray();
        if (selected != null && Level.Items.Cast<LevelRow>().SequenceEqual(levels)) return;
        Level.ItemsSource = levels;
        Level.SelectedItem = levels.FirstOrDefault(a => ReferenceEquals(a.Actor,selected))
            ?? levels.FirstOrDefault(a => a.Actor.SourceIdentity == initial?.Actor?.SourceIdentity) ?? levels.FirstOrDefault();
    }

    // Read a selected file's JSON only. No geometry, sidecars, or game data is
    // loaded to display this hint. The full importer reports format errors.
    private async void DescribeModel(Item? item)
    {
        var id = ++infoRequest;
        ModelInfo.Visibility = Visibility.Collapsed;
        ModelInfo.Text = "";
        if (item == null || item.IsCharacter || !Supported(item.Key) ||
            item is { Source: Group.Project, ProjectBytes: null }) return;
        try
        {
            await Task.Delay(90);
            if (!ready || id != infoRequest) return;
            var hint = await Task.Run(() => DescribeFile(item));
            if (!ready || id != infoRequest || hint == null) return;
            var (joints, clips) = hint.Value;
            var skeleton = joints == 0 ? T("Geen skelet", "No skin")
                : joints == 1 ? T("1 bot", "1 joint") : T($"{joints} botten", $"{joints} joints");
            var animation = clips == 0 ? T("Nieuwe clip bij openen", "New clip on open")
                : clips == 1 ? "1 clip" : $"{clips} clips";
            ModelInfo.Text = skeleton + "  ·  " + animation;
            ModelInfo.Visibility = Visibility.Visible;
        }
        catch (Exception issue) when (CanReport(issue)) { /* Optional metadata. Keep Open available. */ }
    }

    private static (int Joints, int Clips)? DescribeFile(Item item)
    {
        const int maxJson = 8 * 1024 * 1024;
        using Stream source = item.ProjectBytes is { } data ? new MemoryStream(data, writable:false) : File.OpenRead(item.Key);
        Span<byte> header = stackalloc byte[20];
        source.ReadExactly(header);
        long length = source.Length;
        if (header[..4].SequenceEqual("glTF"u8) && header[16..].SequenceEqual("JSON"u8))
            length = BinaryPrimitives.ReadInt32LittleEndian(header[12..]);
        else source.Position = 0;
        if (length is < 2 or > maxJson || length > source.Length - source.Position) return null;
        var json = new byte[(int)length];
        source.ReadExactly(json);
        using var doc = JsonDocument.Parse(json);
        var root = doc.RootElement;
        var joints = root.TryGetProperty("skins", out var skins) ? skins.EnumerateArray()
            .SelectMany(skin => skin.GetProperty("joints").EnumerateArray())
            .Select(joint => joint.GetInt32()).Distinct().Count() : 0;
        return (joints, root.TryGetProperty("animations", out var clips) ? clips.GetArrayLength() : 0);
    }

    private void ChangeLevel(object sender, SelectionChangedEventArgs e)
    {
        if (Level.SelectedItem is not LevelRow row) return;
        var actor = row.Actor;
        var sameCharacter = outfitGame == GameSource && outfitActor is { } previous &&
            previous.Group == actor.Group && previous.ClassId == actor.ClassId;
        var preferred = sameCharacter && Outfit.SelectedItem is OutfitRow current ? current.Id
            : initial is { Actor: { } source } && actor.SourceIdentity == source.SourceIdentity && GameSource == initial.Edition
                ? source.OutfitId : null;
        outfitGame = GameSource;
        outfitActor = actor;
        Level.ToolTip = $"{actor.World} · {actor.Group} · OID {actor.Oid}";
        Reference.Text = $"{actor.Group}  ·  OID {actor.Oid}";
        var options = new List<OutfitRow> { new(null, T("Levelpose", "Level pose")) };
        options.AddRange(actor.Outfits.Where(id => id != 1884 || actor.ClassId == 0x34).Select(id => new OutfitRow(id, outfitName(id))));
        Outfit.ItemsSource = options;
        Outfit.SelectedItem = options.FirstOrDefault(x => x.Id == preferred) ?? options[0];
        OutfitOptions.Visibility = options.Count > 1 ? Visibility.Visible : Visibility.Collapsed;
    }

    private void ChangeOutfit(object sender, SelectionChangedEventArgs e)
    {
        if (Outfit.SelectedItem is OutfitRow look) Outfit.ToolTip = look.Label;
    }

    private void DoubleClickRow(object sender, MouseButtonEventArgs e)
    {
        if (e.ChangedButton == MouseButton.Left && e.OriginalSource is DependencyObject hit &&
            ItemsControl.ContainerFromElement(Results, hit) is ListBoxItem) OpenSelection(sender, e);
    }

    private void OpenSelection(object sender, RoutedEventArgs e)
    {
        if (Results.SelectedItem is not Item row || !OpenModel.IsEnabled) return;
        if (!row.IsCharacter) { OpenChoice(new(row)); return; }
        if (SelectedLevelActor is not { } actor || row.Actors?.Contains(actor) != true || !Matches(row,actor))
        {
            DescribeSelection();
            ShowStatus(T("Controleer het gekozen level en open opnieuw.","Check the selected level and open again."),true);
            return;
        }
        if (Outfit.SelectedItem is OutfitRow outfit && GameSource is { } game)
            OpenChoice(new(row, game, actor with { OutfitId = outfit.Id }));
    }

    private void OpenSample(object sender, RoutedEventArgs e) =>
        OpenChoice(new(new(Group.Sample, T("Voorbeeld · Lamp", "Sample · Lamp"), "Orbit", "sample:lamp")));

    private async void OpenChoice(Choice choice)
    {
        if (loading != null || !ready) return;
        using var request = new CancellationTokenSource();
        loading = request;
        Sources.IsEnabled = Browse.IsEnabled = OpenModel.IsEnabled = false;
        Cancel.Content = T("Stoppen", "Stop");
        ShowStatus(choice.Actor == null ? T("Model laden…", "Loading model…")
            : T("Personage, skelet en levelanimaties laden…", "Loading character, skeleton and level animations…"));
        try
        {
            var editor = await prepare(choice, request.Token);
            if (request.IsCancellationRequested || !ready) { editor.CloseWithoutCommit(); return; }
            Result = choice;
            Editor = editor;
            DialogResult = true;
        }
        catch (OperationCanceledException) when (request.IsCancellationRequested) { }
        catch (Exception issue) when (CanReport(issue))
        {
            if (ready) ShowStatus(issue.Message, true);
        }
        finally
        {
            loading = null;
            if (ready)
            {
                Sources.IsEnabled = Browse.IsEnabled = true;
                OpenModel.IsEnabled = Results.SelectedItem != null;
                Cancel.Content = T("Annuleren", "Cancel");
                if (request.IsCancellationRequested) ShowStatus(T("Laden gestopt.", "Loading cancelled."));
            }
        }
    }

    internal static bool CanReport(Exception issue) => issue is IOException or InvalidOperationException or UnauthorizedAccessException
        or System.ComponentModel.Win32Exception or InvalidDataException or System.Text.Json.JsonException or ArgumentException
        or IndexOutOfRangeException or OverflowException or KeyNotFoundException or NotSupportedException or TimeoutException
        or System.Runtime.InteropServices.COMException or FormatException or System.Security.Cryptography.CryptographicException;

    private void ShowStatus(string message, bool error = false)
    {
        Status.ToolTip = Status.Text = message;
        Status.Foreground = (Brush)FindResource(error ? "Failure" : "Muted");
    }

    private void CancelClick(object sender, RoutedEventArgs e)
    {
        if (loading != null) loading.Cancel();
        else Close();
    }

    private void BrowseGame(object sender, RoutedEventArgs e)
    {
        var picker = new OpenFolderDialog { Title = GameFolder.ToolTip.ToString() };
        if (picker.ShowDialog(this) != true) return;
        try { SetGame(SafeHouseInstallations.Parse(Path.Combine(picker.FolderName, "extraction_manifest.json"))); }
        catch (Exception issue) when (CanReport(issue))
        {
            ShowStatus(T("Kies de uitgepakte spelmap met extraction_manifest.json.", "Choose the extracted game folder with extraction_manifest.json."), true);
            Status.ToolTip = issue.Message;
        }
    }

    private void BrowseCatalog(object sender, RoutedEventArgs e)
    {
        try
        {
            if (GameSource != null && CatalogChoice?.Invoke(this, GameSource) is { } choice)
                OpenChoice(choice);
        }
        catch (Exception issue) when (CanReport(issue)) { ShowStatus(issue.Message, true); }
    }

    private void BrowseFolder(object sender, RoutedEventArgs e)
    {
        var picker = new OpenFolderDialog { Title = ModelFolder.Content.ToString() };
        if (picker.ShowDialog(this) != true) return;
        try
        {
            var files = Directory.EnumerateFiles(picker.FolderName).Where(Supported).Order(StringComparer.OrdinalIgnoreCase)
                .Select(FileItem).ToArray();
            if (files.Length == 0) { ShowStatus(T("Geen GLB of glTF in deze map.", "No GLB or glTF files in this folder."), true); return; }
            localFiles.InsertRange(0, files);
            LoadGroup(Group.Objects);
        }
        catch (Exception issue) when (CanReport(issue)) { ShowStatus(issue.Message, true); }
    }

    private static bool Supported(string path) => Path.GetExtension(path).ToLowerInvariant() is ".glb" or ".gltf";
    private static Item FileItem(string path) => new(Group.Objects, Path.GetFileNameWithoutExtension(path), Path.GetFileName(path), path);

    private void BrowseFile(object sender, RoutedEventArgs e)
    {
        var picker = new OpenFileDialog { Filter = "GLB / glTF|*.glb;*.gltf" };
        if (picker.ShowDialog(this) == true) OpenFile(picker.FileName);
    }

    internal void OpenFile(string file)
    {
        if (!Supported(file)) { ShowStatus(T("Kies een GLB of glTF.", "Choose a GLB or glTF."), true); return; }
        OpenChoice(new(FileItem(file)));
    }

    private static string? Dropped(IDataObject data) =>
        data.GetData(DataFormats.FileDrop) is string[] { Length: 1 } files && Supported(files[0]) ? files[0] : null;

    private void DragModel(object sender, DragEventArgs e)
    {
        e.Effects = loading == null && Dropped(e.Data) != null ? DragDropEffects.Copy : DragDropEffects.None;
        e.Handled = true;
    }

    private void DropModel(object sender, DragEventArgs e)
    {
        e.Handled = true;
        if (Dropped(e.Data) is { } file) OpenFile(file);
    }

    private void KeyCommand(object sender, KeyEventArgs e)
    {
        if (Edition.IsDropDownOpen || Level.IsDropDownOpen || Outfit.IsDropDownOpen) return;
        if (e.Key == Key.Escape) CancelClick(sender, e);
        else if (loading != null) return;
        else if (Keyboard.Modifiers == ModifierKeys.Control && e.Key == Key.F) { Search.Focus(); Search.SelectAll(); }
        else if (Keyboard.Modifiers == ModifierKeys.Control && e.Key == Key.O) BrowseFile(sender, e);
        else if (Keyboard.Modifiers == ModifierKeys.Control && e.Key is Key.D1 or Key.D2 or Key.D3)
            LoadGroup(e.Key == Key.D1 ? Group.Characters : e.Key == Key.D2 ? Group.Project : Group.Objects);
        else if (e.Key == Key.Enter && (Search.IsKeyboardFocused || Results.IsKeyboardFocusWithin)) OpenSelection(sender, e);
        else if (Search.IsKeyboardFocused && e.Key is Key.Up or Key.Down && Results.Items.Count > 0)
        {
            Results.SelectedIndex = Math.Clamp(Results.SelectedIndex + (e.Key == Key.Down ? 1 : -1), 0, Results.Items.Count - 1);
            Results.ScrollIntoView(Results.SelectedItem);
        }
        else return;
        e.Handled = true;
    }
}
