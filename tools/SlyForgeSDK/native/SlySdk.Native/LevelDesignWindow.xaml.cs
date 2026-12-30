using System.ComponentModel;
using System.IO;
using System.Windows;
using System.Windows.Automation;
using System.Windows.Controls;
using System.Windows.Input;
using System.Windows.Media;
using Microsoft.Win32;

namespace SlySdk.Native;

internal sealed partial class LevelDesignWindow : Window
{
    private enum Tool { Land, Erase, Spawn, Crate, Guard }
    private Tool tool;
    private readonly bool dutch;
    private readonly Action<byte[],byte[]?> save;
    private readonly string levelName;
    private LevelDesign design;
    private byte[] saved;
    private byte[]? environment, savedEnvironment;
    private readonly record struct Edit(byte[] Map, byte[]? Environment);
    private readonly List<Edit> undo = [], redo = [];
    private bool Changed => !saved.AsSpan().SequenceEqual(design.Encode()) || !LevelAtmosphere.Same(environment,savedEnvironment);
    private bool NpcMode => tool == Tool.Guard;
    internal bool TestRequested { get; private set; }
    internal Func<EditorPlayHost, Task>? PlayInside { get; set; }
    private bool startingTest;

    private string T(string nl, string en) => dutch ? nl : en;
    private void Status(string text) => Footnote.Text = text;
    private void SelectNpcMode() => SelectTool(Tool.Guard);
    partial void InitNpcEditor(StackPanel target);
    partial void ClickNpcCell(int x, int y, bool secondary);
    partial void DrawNpcs(Canvas canvas, double cell);
    partial void RefreshNpcs();

    internal LevelDesignWindow(Window owner, string name, bool nl, byte[] document, byte[]? profile, Action<byte[],byte[]?> persist)
    {
        dutch = nl;
        save = persist;
        savedEnvironment = environment = profile == null ? null : LevelAtmosphere.Validate(profile);
        levelName = name;
        design = LevelDesign.Read(document,dutch);
        saved = design.Encode();
        InitializeComponent();
        Owner = owner;
        FontSize = owner.FontSize;
        Width = Math.Max(MinWidth,Math.Min(Width,SystemParameters.WorkArea.Width-24));
        Height = Math.Max(MinHeight,Math.Min(Height,SystemParameters.WorkArea.Height-30));
        Title = T("Levelontwerp", "Level Design") + " · " + name;
        GenerateMap.Content = T("Genereren…","Generate…");
        GenerateMap.ToolTip = T("Probeer een nieuw ontwerp. Ctrl+Z herstelt de vorige kaart.",
            "Try a new layout. Ctrl+Z restores the previous map.");
        LandTool.Content = T("Land tekenen","Draw land");
        EraseTool.Content = T("Gummen","Erase");
        SpawnTool.Content = T("Startpunt","Spawn");
        CrateTool.Content = T("Kist plaatsen","Place crate");
        GuardTool.Content = T("NPC’s en routes","NPCs and routes");
        GridLines.Content = T("Raster","Grid");
        GuardHint.Text = T("Rechtsklik op land om een NPC of kist te plaatsen. Klik op een NPC om zijn route te tekenen.",
            "Right-click on land to place an NPC or crate. Select an NPC to draw its route.");
        UndoLevel.Content = T("Ongedaan maken","Undo");
        UndoLevel.ToolTip = "Ctrl+Z";
        RedoLevel.Content = T("Opnieuw","Redo");
        RedoLevel.ToolTip = "Ctrl+Y";
        SaveLevel.Content = T("Opslaan","Save");
        SaveLevel.ToolTip = "Ctrl+S";
        TestLevel.Content = T("Speel level (F5)","Play level (F5)");
        TestLevel.ToolTip = T("Bewaar de kaart en start dit level in een aparte Testwereld.",
            "Save the map and play this level in an isolated Test World.");
        CloseLevel.Content = T("Sluiten","Close");
        ImportLevel.Content = T("JSON inlezen…","Import JSON…");
        ExportLevel.Content = T("JSON bewaren…","Export JSON…");
        AutomationProperties.SetName(board,T("Kaart van het level","Level map"));
        AutomationProperties.SetName(BrushRadius,T("Penseelgrootte","Brush size"));
        LandTool.Click += (_,_) => SelectTool(Tool.Land);
        EraseTool.Click += (_,_) => SelectTool(Tool.Erase);
        SpawnTool.Click += (_,_) => SelectTool(Tool.Spawn);
        CrateTool.Click += (_,_) => SelectTool(Tool.Crate);
        GuardTool.Click += (_,_) => SelectNpcMode();
        UndoLevel.Click += (_,_) => History(undo,redo);
        RedoLevel.Click += (_,_) => History(redo,undo);
        SaveLevel.Click += (_,_) => Commit(false);
        TestLevel.Click += async (_,_) =>
        {
            if (startingTest || !Commit(true)) return;
            if (PlayInside == null) { TestRequested = true; Close(); return; }
            startingTest = true;
            DraftGrid.IsEnabled = false;
            try { await PlayInside(DraftGame); }
            catch (Exception issue) { Status(issue.Message); }
            finally
            {
                DraftGrid.IsEnabled = true;
                startingTest = false;
                TestLevel.Focus();
            }
        };
        CloseLevel.Click += (_,_) => Close();
        ImportLevel.Click += (_,_) => Transfer(false);
        ExportLevel.Click += (_,_) => Transfer(true);
        BrushRadius.ValueChanged += (_,_) => BrushSize();
        GridLines.Click += (_,_) => Redraw();
        board.MouseDown += BoardDown;
        board.MouseMove += BoardMove;
        board.MouseLeftButtonUp += (_,e) =>
        {
            var p = Hit(e);
            if (stroke != null && (uint)p.X < Size && (uint)p.Y < Size) ContinueStroke(p);
            EndStroke();
        };
        board.LostMouseCapture += (_,_) => EndStroke();
        board.MouseLeave += (_,_) => { CursorCell.Text = ""; brushPreview.Visibility = Visibility.Hidden; ClearRoutePreview(); };
        PreviewKeyDown += Shortcut;
        Closing += VerifyClose;
        InitNpcEditor(GuardPanel);
        InitMapTools();
        InitPreview3D();
        InitEnvironment();
        BrushSize();
        SelectTool(Tool.Land);
    }

    private void Shortcut(object sender, KeyEventArgs e)
    {
        if (DraftGame.HandleShortcut(e) || startingTest) return;
        if (PreviewKey3D(e)) return;
        if (e.IsRepeat) return;
        if (Keyboard.Modifiers == ModifierKeys.Control && e.Key == Key.S) Commit(false);
        else if (Keyboard.Modifiers == ModifierKeys.Control && Keyboard.FocusedElement is not TextBox && e.Key is Key.Z or Key.Y)
        {
            if (e.Key == Key.Z) History(undo,redo);
            else History(redo,undo);
        }
        else if (e.Key == Key.F5 && Keyboard.Modifiers == ModifierKeys.None)
            TestLevel.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
        else if (e.Key == Key.Escape && Keyboard.Modifiers == ModifierKeys.None)
        {
            if (stroke != null) CancelStroke();
            else if (NpcMode && npcTool != NpcTool.Route) NpcToggle(npcTool);
            else Close();
        }
        else return;
        e.Handled = true;
    }

    private void SelectTool(Tool next)
    {
        EndStroke();
        tool = next;
        foreach (var (button,mode) in new[] { (LandTool,Tool.Land), (EraseTool,Tool.Erase), (SpawnTool,Tool.Spawn),
            (CrateTool,Tool.Crate), (GuardTool,Tool.Guard) })
        {
            MarkTool(button,mode == tool);
            if (mode == tool) ToolName.Text = button.Content.ToString();
        }
        GuardPanel.Visibility = NpcMode ? Visibility.Visible : Visibility.Collapsed;
        TerrainPanel.Visibility = NpcMode ? Visibility.Collapsed : Visibility.Visible;
        BrushBox.Visibility = tool is Tool.Land or Tool.Erase ? Visibility.Visible : Visibility.Collapsed;
        InspectorScroll.ScrollToTop();
        ToolHint.Text = tool switch
        {
            Tool.Land => T("Sleep om land te tekenen. Je eerste streek plaatst het startpunt.",
                "Drag to draw land. Your first stroke places the spawn point."),
            Tool.Erase => T("Sleep om land te wissen. Een kist verdwijnt eerst. Startpunten en routes blijven beschermd.",
                "Drag to erase land. Crates are removed first. Spawn points and routes stay protected."),
            Tool.Spawn => T("Klik op vrij land om het startpunt te verplaatsen. De gele ruit markeert waar je begint.",
                "Click open ground to move your spawn. The yellow diamond marks where you start."),
            Tool.Crate => T("Klik op een vrij stuk land om een houten kist van 2 × 2 m te plaatsen. Met de gum haal je de kist weg.",
                "Click open ground to place a 2 × 2 m wooden crate. Use the eraser to remove it."),
            _ => T("Selecteer een NPC of rechtsklik om er een toe te voegen.", "Select an NPC or right-click to add one.")
        };
        Redraw();
        Status(NpcMode ? npcHint.Text : T("Eén vak is 2 × 2 m. Met Ctrl+Z maak je de laatste bewerking ongedaan.",
            "Each tile is 2 × 2 m. Press Ctrl+Z to undo the last change."));
    }

    private void BrushSize()
    {
        int diameter = (int)BrushRadius.Value*2+1;
        BrushLabel.Text = T($"Penseel · {diameter*2} m breed",$"Brush · {diameter*2} m wide");
    }

    private void Redraw()
    {
        var water = LevelAtmosphere.IsWater(design,environment);
        Heading.Text = levelName + (Changed ? " *" : "");
        Heading.ToolTip = levelName;
        Subtitle.Text = (water ? T("Waterlevel","Water level") : T("Landkaart","Land map")) + "  ·  128 × 128 m  ·  64 × 64";
        StartLabel.Text = design.Spawn is { } p ? T($"◆  Startpunt  ({p.X}, {p.Y})",$"◆  Spawn  ({p.X}, {p.Y})")
            : T("◆  Teken land voor een startpunt","◆  Draw land to add a spawn");
        int crates = design.Land.Sum(row => row.Count(c => c == 'X'));
        int area = (design.CountLand()+crates)*4;
        TerrainLabel.Text = T($"Land  {area:N0} m²   ·   Kisten  {crates}",$"Land  {area:N0} m²   ·   Crates  {crates}");
        GuardLabel.Text = $"NPC  {design.Npcs.Count} / {LevelDesign.MaxNpcs}";
        UpdateReachability();
        UndoLevel.IsEnabled = undo.Count > 0;
        RedoLevel.IsEnabled = redo.Count > 0;
        RefreshNpcs();
        DrawMap();
        if (InPreview) RefreshPreview3D();
    }

    private void Change(Action action)
    {
        var before = design.Encode();
        action();
        Remember(before);
    }

    private void Remember(byte[] before) => Remember(new Edit(before,environment));

    private void Remember(Edit before)
    {
        if (!before.Map.AsSpan().SequenceEqual(design.Encode()) || !LevelAtmosphere.Same(before.Environment,environment))
        {
            if (undo.Count >= 100) undo.RemoveAt(0);
            undo.Add(before);
            redo.Clear();
        }
        Redraw();
    }

    private void History(List<Edit> from,List<Edit> to)
    {
        EndStroke();
        if (from.Count == 0) return;
        var restored = LevelDesign.Read(from[^1].Map,dutch);
        to.Add(new(design.Encode(),environment));
        environment = from[^1].Environment;
        from.RemoveAt(from.Count-1);
        design = restored;
        Redraw();
        Status(from == undo ? T("Bewerking ongedaan gemaakt.","Change undone.") : T("Bewerking opnieuw toegepast.","Change reapplied."));
    }

    private bool Commit(bool play)
    {
        EndStroke();
        try
        {
            var bytes = design.Encode();
            LevelDesign.Read(bytes,dutch,play);
            save(bytes,environment);
            savedEnvironment = environment;
            saved = bytes;
            Redraw();
            Status(T("Level opgeslagen in het project.","Level saved in the project."));
            return true;
        }
        catch (Exception issue) { Status(issue.Message); return false; }
    }

    private void VerifyClose(object? sender, CancelEventArgs e)
    {
        if (startingTest) { e.Cancel = true; DraftGame.RequestStop(); return; }
        EndStroke();
        if (!Changed) return;
        var choice = MessageBox.Show(this,T("Wil je dit level opslaan voor je sluit?","Save your level before closing?"),
            Title,MessageBoxButton.YesNoCancel,MessageBoxImage.Question);
        e.Cancel = choice == MessageBoxResult.Cancel || (choice == MessageBoxResult.Yes && !Commit(false));
    }

    private void Transfer(bool export)
    {
        EndStroke();
        try
        {
            if (export)
            {
                var dialog = new SaveFileDialog { Filter = "JSON|*.json", DefaultExt = ".json",
                    AddExtension = true, FileName = "level.json", OverwritePrompt = false };
                if (dialog.ShowDialog(this) != true) return;
                var bytes = design.Encode();
                LevelDesign.Read(bytes,dutch);
                var path = dialog.FileName;
                if (!Path.GetExtension(path).Equals(".json",StringComparison.OrdinalIgnoreCase) || Path.Exists(path))
                    throw new IOException(T("Kies een nieuwe bestandsnaam met .json.","Choose a new .json filename."));
                ProjectDisk.CheckDestination(Path.ChangeExtension(path,".slyn"));
                using var output = new FileStream(path,FileMode.CreateNew,FileAccess.Write);
                output.Write(bytes);
                Status((environment == null ? T("Kopie opgeslagen als ","Copy saved as ")
                    : T("Alleen de kaart. Exporteer een .sly3mod voor water en licht. ","Map only. Export a .sly3mod for water and lighting. "))
                    + Path.GetFileName(path));
            }
            else
            {
                var dialog = new OpenFileDialog { Filter = "JSON|*.json", CheckFileExists = true };
                if (dialog.ShowDialog(this) != true) return;
                using var input = File.OpenRead(dialog.FileName);
                if (input.Length > LevelDesign.MaxBytes)
                    throw new InvalidDataException(T("Het levelbestand is te groot.","Level file is too large."));
                var bytes = new byte[input.Length];
                input.ReadExactly(bytes);
                var replacement = LevelDesign.Read(bytes,dutch);
                if (MessageBox.Show(this,T("De huidige tekening en NPC’s vervangen door dit level?",
                    "Replace the current map and NPCs with this level?"),Title,MessageBoxButton.OKCancel,
                    MessageBoxImage.Question) != MessageBoxResult.OK) return;
                Change(() => design = replacement);
                Status(T("Level ingelezen. Kies Opslaan om de wijzigingen te bewaren.",
                    "Level imported. Click Save to keep the changes."));
            }
        }
        catch (Exception issue) { Status(issue.Message); }
    }
}
