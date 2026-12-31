using Microsoft.Win32;
using System.IO;
using System.Windows;
using System.Windows.Automation;
using System.Windows.Controls;
using System.Windows.Input;
using System.Windows.Media;

namespace SlySdk.Native;

internal partial class CampaignStudioWindow : Window
{
    internal delegate Task<string> RunCampaign(CampaignDocument doc, int? test, string? destination, Action<string> report);
    readonly bool nl;
    readonly string? region;
    readonly RunCampaign execute;
    readonly Action<string> checkWrite;
    internal Action<string>? Saved { get; set; }
    internal CampaignDocument Document { get; private set; }
    internal CampaignProject? CurrentFile { get; private set; }
    readonly List<Snapshot> undo = [], redo = [];
    byte[] clean;
    bool updating, busy;
    int c, m, g;
    TextBox? grouping;
    CampaignDocument.Chapter? Chapter => Document.Chapters.ElementAtOrDefault(c);
    CampaignDocument.Mission? Mission => Chapter?.Missions.ElementAtOrDefault(m);
    CampaignDocument.Goal? Goal => Mission?.Goals.ElementAtOrDefault(g);
    string T(string n, string e) => nl ? n : e;
    bool Dirty => !clean.AsSpan().SequenceEqual(Document.Encode());

    internal CampaignStudioWindow(MainWindow owner, bool dutch, string? edition, RunCampaign execute,
        Action<string> checkWrite)
    {
        nl = dutch;
        region = edition;
        this.execute = execute;
        this.checkWrite = checkWrite;
        Document = CampaignDocument.Blank(nl);
        clean = Document.Encode();
        InitializeComponent();
        Owner = owner;
        var area = MainWindow.ComponentWorkArea(owner);
        MinWidth = Math.Min(MinWidth, area.Width * .96);
        MinHeight = Math.Min(MinHeight, area.Height * .95);
        Width = Math.Min(Width, area.Width * .96);
        Height = Math.Min(Height, area.Height * .95);
        EditorScroll.ScrollChanged += (_, e) =>
        {
            if (e.ViewportWidthChange != 0 && EditorScroll.ViewportWidth > 0)
                Workspace.Width = Math.Max(Workspace.MinWidth, EditorScroll.ViewportWidth);
        };
        Localize();
        PrepareMap();
        PrepareActions();
        ConfigureInputs();
        CommandBindings.Add(new CommandBinding(ApplicationCommands.Save, (_, e) =>
        {
            if (!busy) Save(false);
            e.Handled = true;
        }, (_, e) => { e.CanExecute = !busy; e.Handled = true; }));
        InputBindings.Add(new KeyBinding(ApplicationCommands.Save, Key.S, ModifierKeys.Control));
        Closing += (_, e) =>
        {
            if (busy) ShowMessage(T("Sluit eerst de speltest of wacht tot de export klaar is.",
                "Close the test game or wait for the export to finish."), true);
            e.Cancel = busy || !AllowDiscard();
        };
        PreviewKeyDown += (_, e) =>
        {
            if (busy) return;
            if (Keyboard.Modifiers == ModifierKeys.Control)
            {
                if (e.Key == Key.Z) Undo(false);
                else if (e.Key == Key.Y) Undo(true);
                else if (e.Key == Key.S) ApplicationCommands.Save.Execute(null, this);
                else if (e.Key == Key.O) OpenDialog();
                else return;
                e.Handled = true;
            }
            else if (e.Key == Key.F5 && Keyboard.Modifiers == ModifierKeys.None)
            {
                e.Handled = true;
                if (TestChapter.IsEnabled) _ = Run(true);
                else if (CheckRoute() && region == null)
                    ShowMessage(T("Geen speltest gestart. Er is geen spel gekoppeld.",
                        "Playtest skipped. No game is connected."), true);
            }
        };
        UpdateView();
    }

    void Localize()
    {
        Title = Headline.Text = T("Campagnestudio", "Campaign Studio");
        NewProject.Content = T("Nieuw", "New");
        Sample.Content = T("Voorbeeld", "Example");
        OpenFile.Content = T("Openen", "Open");
        SaveFile.Content = T("Opslaan", "Save");
        SaveCopy.Content = T("Kopie", "Save copy");
        UndoEdit.Content = T("Ongedaan maken", "Undo");
        RedoEdit.Content = T("Opnieuw", "Redo");
        UndoEdit.ToolTip = "Ctrl+Z";
        RedoEdit.ToolTip = "Ctrl+Y";
        SaveFile.ToolTip = "Ctrl+S";
        OpenFile.ToolTip = "Ctrl+O";
        InfoLabel.Text = T("Campagne", "Campaign");
        NameLabel.Text = T("Pakketnaam", "Package name");
        AuthorLabel.Text = T("Auteur", "Author");
        VersionLabel.Text = T("Versie", "Version");
        EndingLabel.Text = T("Na de laatste uitgang", "After the last exit");
        ChapterLabel.Text = T("Hoofdstukken", "Chapters");
        SequenceHint.Text = T("Elk hoofdstuk is een level. De volgorde bepaalt de route.",
            "Each chapter is a level. The list sets the route.");
        ChapterNameLabel.Text = T("Naam in het spel", "In-game chapter name");
        MapTitle.Text = T("Levelkaart", "Level map");
        ColorLabel.Text = T("Kleur van het terrein", "Terrain color");
        MissionNameLabel.Text = T("Missietitel", "Mission title");
        GoalNameLabel.Text = T("Opdracht in het spel", "In-game instruction");
        WaitLabel.Text = T("Wanneer is het doel bereikt?", "When is the objective complete?");
        EmptyTitle.Text = T("Begin met een eigen level", "Create your first level");
        EmptyHelp.Text = T("Plaats de start, voeg missies toe en verbind de uitgang met het volgende hoofdstuk.",
            "Place the start, add missions and link the exit to the next chapter.");
        FirstChapter.Content = T("Eerste hoofdstuk maken", "Create first chapter");
        ValidateRoute.Content = T("Controleer", "Check");
        Export.Content = T("Exporteer .sly3mod", "Export .sly3mod");
        TestChapter.Content = T("Test hoofdstuk", "Test chapter") + (region == null ? "" : $" · {region}");
        TestChapter.ToolTip = T("F5 · Start hier in een tijdelijk profiel. Sluit het spel om terug te keren.",
            "F5 · Start here in a temporary profile. Close the game to return.");
        ToolTipService.SetShowOnDisabled(TestChapter, true);
        TestHint.Text = region == null
            ? T("Koppel PAL of USA op Start voor een speltest. Export werkt zonder speldata.",
                "Connect PAL or USA on Start to test. Export works without game data.")
            : T("Houd te voet R1 + D-pad omlaag vast om te starten of te stoppen. De test begint in dit hoofdstuk.",
                "On foot, hold R1 + D-pad Down to enter or leave. Testing starts at this chapter.");
        if (region == null) TestChapter.ToolTip = TestHint.Text;
        WaitTime.Items.Add(T("Bij aankomst", "On arrival"));
        for (int i = 1; i <= 10; ++i)
            WaitTime.Items.Add(T($"Blijf {i} s op het vak", $"Stay on the tile for {i} s"));
        foreach (var (field, label) in new (FrameworkElement, TextBlock)[]
        {
            (CampaignName, NameLabel), (Author, AuthorLabel), (ReleaseVersion, VersionLabel), (Ending, EndingLabel),
            (Chapters, ChapterLabel), (ChapterName, ChapterNameLabel), (Missions, MissionLabel),
            (MissionName, MissionNameLabel), (Goals, GoalsLabel), (GoalName, GoalNameLabel), (WaitTime, WaitLabel)
        }) AutomationProperties.SetLabeledBy(field, label);
    }

    void ConfigureInputs()
    {
        NewProject.Click += (_, _) => { if (AllowDiscard()) Reset(CampaignDocument.Blank(nl), null); };
        Sample.Click += (_, _) => { if (AllowDiscard()) Reset(CampaignDocument.Example(nl), null); };
        SaveFile.Click += (_, _) => Save(false);
        SaveCopy.Click += (_, _) => Save(true);
        OpenFile.Click += (_, _) => OpenDialog();
        UndoEdit.Click += (_, _) => Undo(false);
        RedoEdit.Click += (_, _) => Undo(true);
        ValidateRoute.Click += (_, _) => CheckRoute();
        TestChapter.Click += async (_, _) => await Run(true);
        Export.Click += async (_, _) => await Run(false);
        FirstChapter.Click += (_, _) => Add(0);
        Bind(CampaignName, text => Document.Name = text);
        Bind(Author, text => Document.Author = text);
        Bind(ReleaseVersion, text => Document.Version = text);
        Bind(Ending, text => Document.Ending = text);
        Bind(ChapterName, text => Chapter!.Name = text);
        Bind(MissionName, text => Mission!.Name = text);
        Bind(GoalName, text => Goal!.Label = text);
        Chapters.SelectionChanged += (_, _) => Select(Chapters, 0);
        Missions.SelectionChanged += (_, _) => Select(Missions, 1);
        Goals.SelectionChanged += (_, _) => Select(Goals, 2);
        WaitTime.SelectionChanged += (_, _) =>
        {
            if (!updating && WaitTime.SelectedIndex >= 0 && Goal != null)
                Change(() => Goal!.Seconds = WaitTime.SelectedIndex);
        };

        void Bind(TextBox box, Action<string> set)
        {
            box.IsUndoEnabled = false;
            bool Fits(string content)
            {
                if (content.Length <= box.MaxLength - box.Text.Length + box.SelectionLength &&
                    !content.Any(char.IsControl)) return true;
                ShowMessage(T($"Gebruik één regel van maximaal {box.MaxLength} tekens.",
                    $"Use one line of up to {box.MaxLength} characters."), true);
                return false;
            }
            // WPF's MaxLength normally truncates pasted text silently.
            box.PreviewTextInput += (_, e) => { if (!Fits(e.Text)) e.Handled = true; };
            DataObject.AddPastingHandler(box, (_, e) =>
            {
                if (e.DataObject.GetData(DataFormats.UnicodeText) is string s && !Fits(s)) e.CancelCommand();
            });
            box.TextChanged += (_, _) =>
            {
                if (updating || !box.IsEnabled) return;
                Change(() => set(box.Text), box);
            };
            box.LostKeyboardFocus += (_, _) => grouping = null;
        }
    }

    void Select(ListBox list, int depth)
    {
        if (updating || list.SelectedIndex < 0) return;
        grouping = null;
        if (depth == 0) { c = list.SelectedIndex; m = g = 0; }
        else if (depth == 1) { m = list.SelectedIndex; g = 0; }
        else { g = list.SelectedIndex; tool = BrushTool.Goal; }
        UpdateView();
    }

    sealed record Snapshot(byte[] Data, int Chapter, int Mission, int Goal);
    Snapshot Capture() => new(Document.Encode(), c, m, g);

    void Change(Action change, TextBox? box = null)
    {
        var before = Capture();
        change();
        if (before.Data.AsSpan().SequenceEqual(Document.Encode())) return;
        if (box == null || grouping != box)
        {
            if (undo.Count >= 100) undo.RemoveAt(0);
            undo.Add(before);
        }
        grouping = box;
        redo.Clear();
        UpdateView(box);
    }

    void Undo(bool forward)
    {
        var from = forward ? redo : undo;
        if (from.Count == 0) return;
        var state = from[^1];
        from.RemoveAt(from.Count - 1);
        (forward ? undo : redo).Add(Capture());
        Document = CampaignDocument.Read(state.Data, nl);
        (c, m, g) = (state.Chapter, state.Mission, state.Goal);
        grouping = null;
        UpdateView();
    }

    void UpdateView(TextBox? editing = null, bool opening = false)
    {
        updating = true;
        try
        {
            Set(CampaignName, Document.Name);
            Set(Author, Document.Author);
            Set(ReleaseVersion, Document.Version);
            Set(Ending, Document.Ending);
            ChapterName.IsEnabled = StepsPanel.IsEnabled = Chapter != null;
            MissionName.IsEnabled = Mission != null;
            GoalName.IsEnabled = WaitTime.IsEnabled = Goal != null;
            Set(ChapterName, Chapter?.Name ?? "");
            Set(MissionName, Mission?.Name ?? "");
            Set(GoalName, Goal?.Label ?? "");
            WaitTime.SelectedIndex = Goal?.Seconds ?? -1;
            Fill(Chapters, Document.Chapters.Select(a => a.Name), c);
            Fill(Missions, Chapter?.Missions.Select(a => a.Name) ?? [], m);
            Fill(Goals, Mission?.Goals.Select(a => $"{CampaignDocument.Tile(a.Cell)} · {a.Label}") ?? [], g);
            MissionLabel.Text = T("Missies", "Missions") + $"   {Chapter?.Missions.Count ?? 0}/8";
            GoalsLabel.Text = T("Doelen", "Objectives") + $"   {Mission?.Goals.Count ?? 0}/8";
            int jobs = Document.Chapters.Sum(a => a.Missions.Count);
            int tasks = Document.Chapters.Sum(a => a.Missions.Sum(b => b.Goals.Count));
            CountHint.Text = $"{Document.Chapters.Count}/4 levels  ·  {jobs} {T("missies", "missions")}  ·  {tasks} {T("doelen", "objectives")}";
            Empty.Visibility = Chapter == null ? Visibility.Visible : Visibility.Collapsed;
            MapPanel.Visibility = Chapter != null ? Visibility.Visible : Visibility.Collapsed;
            TriggerHint.Text = Goal != null ? T($"Doel op {CampaignDocument.Tile(Goal.Cell)}. Kies Doel en klik op de kaart om het te verplaatsen.",
                $"Objective at {CampaignDocument.Tile(Goal.Cell)}. Choose Objective and click the map to move it.") :
                T("Voeg een missie met minstens één doel toe.", "Add a mission with at least one objective.");
            UndoEdit.IsEnabled = undo.Count > 0;
            RedoEdit.IsEnabled = redo.Count > 0;
            UpdateActions();
            DrawMap();
            FileHint.Text = (Dirty ? "●  " : "") + (CurrentFile?.PathName ?? T("Nog niet opgeslagen", "Not saved yet"));
            FileHint.ToolTip = FileHint.Text;
            CheckRoute();
        }
        finally { updating = false; }

        void Set(TextBox box, string text) { if (box != editing && box.Text != text) box.Text = text; }
        void Fill(ListBox list, IEnumerable<string> values, int index)
        {
            var lines = values.Select((s, i) => $"{i + 1}.  {s}").ToArray();
            int target = lines.Length == 0 ? -1 : index;
            bool moved = target != list.SelectedIndex;
            if (!list.Items.Cast<string>().SequenceEqual(lines)) list.ItemsSource = lines;
            list.SelectedIndex = target;
            // Revealing all three selections also scrolls the outer editor to its last column.
            if (moved && !opening && list.SelectedItem != null) list.ScrollIntoView(list.SelectedItem);
        }
    }

    bool CheckRoute()
    {
        try
        {
            Document.Validate(nl, true);
            TestChapter.IsEnabled = region != null;
            Export.IsEnabled = true;
            ShowMessage(T("Route geldig · PAL en USA · Voortgang per pakket. Controleer het spelen in de testwereld.",
                "Route valid · PAL and USA · Progress is per package. Verify gameplay in Test World."));
            return true;
        }
        catch (InvalidDataException ex)
        {
            TestChapter.IsEnabled = Export.IsEnabled = false;
            ShowMessage(ex.Message, true);
            return false;
        }
    }

    void ShowMessage(string text, bool warning = false)
    {
        StatusLine.Text = text;
        StatusLine.ToolTip = text;
        StatusLine.Foreground = (Brush)FindResource(warning ? "Warning" : "Good");
    }

    bool AllowDiscard()
    {
        if (!Dirty) return true;
        var answer = MessageBox.Show(this, T("Je wijzigingen eerst opslaan?", "Save your changes first?"),
            Title, MessageBoxButton.YesNoCancel, MessageBoxImage.Question, MessageBoxResult.Yes);
        return answer == MessageBoxResult.No || (answer == MessageBoxResult.Yes && Save(false));
    }

    void Reset(CampaignDocument doc, CampaignProject? file)
    {
        CurrentFile = file;
        Document = doc;
        clean = doc.Encode();
        c = m = g = 0;
        grouping = null;
        tool = BrushTool.Goal;
        undo.Clear();
        redo.Clear();
        UpdateView(opening: true);
        EditorScroll.ScrollToHome();
    }

    internal void LoadFile(string file)
    {
        var project = CampaignProject.Read(file, nl);
        Reset(project.Document, project);
        if (!project.CanReplace)
            ShowMessage(T("Dit project bevat extra wijzigingen. Een kopie of export bevat alleen de campagne.",
                "This project contains additional edits. A copy or export includes only the campaign."), true);
    }

    void OpenDialog()
    {
        var picker = new OpenFileDialog { Filter = "SlyForge|*.slyn", CheckFileExists = true };
        if (picker.ShowDialog(this) != true || !AllowDiscard()) return;
        try { LoadFile(picker.FileName); }
        catch (Exception ex) { ShowMessage(ex.Message, true); }
    }

    bool Save(bool copy)
    {
        try
        {
            string? path = copy || CurrentFile is { CanReplace: false } ? null : CurrentFile?.PathName;
            if (path == null)
            {
                var dialog = new SaveFileDialog { Filter = "SlyForge|*.slyn", DefaultExt = ".slyn", AddExtension = true,
                    FileName = "Campaign.slyn", CreateTestFile = false, OverwritePrompt = false };
                if (dialog.ShowDialog(this) != true) return false;
                path = dialog.FileName;
                if (File.Exists(path)) throw new IOException(T("Kies een nieuwe naam om het bestaande project te behouden.",
                    "Choose a new name to preserve the existing project."));
            }
            checkWrite(path);
            CurrentFile = CampaignProject.Save(path, Document, nl, CurrentFile);
            clean = Document.Encode();
            grouping = null;
            UpdateView();
            Saved?.Invoke(path);
            ShowMessage(T("Opgeslagen · ", "Saved · ") + path);
            return true;
        }
        catch (Exception ex) { ShowMessage(ex.Message, true); return false; }
    }

    async Task Run(bool test)
    {
        if (busy || !CheckRoute()) return;
        string? destination = null;
        if (!test)
        {
            var dialog = new SaveFileDialog
            {
                Filter = "SafeHouse|*.sly3mod", DefaultExt = ".sly3mod", AddExtension = true,
                CreateTestFile = false, OverwritePrompt = true, FileName = Document.PackageId + ".sly3mod"
            };
            if (dialog.ShowDialog(this) != true) return;
            destination = dialog.FileName;
        }
        busy = true;
        EditorScroll.IsEnabled = HeaderActions.IsEnabled = ValidateRoute.IsEnabled = TestChapter.IsEnabled = Export.IsEnabled = false;
        try
        {
            ShowMessage(T("Campagne bouwen…", "Building campaign…"));
            string result = await execute(CampaignDocument.Read(Document.Encode(), nl), test ? c : null, destination, s => ShowMessage(s));
            ShowMessage(result);
        }
        catch (Exception ex) { ShowMessage(ex.Message, true); }
        finally
        {
            busy = false;
            EditorScroll.IsEnabled = HeaderActions.IsEnabled = ValidateRoute.IsEnabled = Export.IsEnabled = true;
            TestChapter.IsEnabled = region != null;
        }
    }
}
