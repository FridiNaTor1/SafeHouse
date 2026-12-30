using System.Collections.Generic;
using System.IO;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Controls.Primitives;
using System.Windows.Input;
using System.Windows.Media;
using Microsoft.Win32;

namespace SlySdk.Native;

internal partial class LogicStudioWindow : Window
{
    internal delegate Task<string> Runner(LogicDocument document, string? export, Action<string> status, bool review);
    internal LogicDocument Document { get; private set; } = new();
    internal LogicProject? CurrentFile { get; private set; }
    internal Action<string>? Saved;
    private readonly Runner run;
    private readonly Action<string> checkWrite;
    private readonly Func<(ModelBuilderDocument Source, byte[] Glb)?> builder;
    private readonly bool nl;
    private readonly string? edition;
    private string? selected, node;
    private enum Page { Plan, Model, Network }
    private Page page;
    private bool advanced, busy, refreshing;
    private string clean = "";
    private readonly List<LogicDocument> history = [];
    private readonly List<LogicDocument> future = [];
    private TextBox? grouping;
    private LogicObject? Thing => Document.Objects.Find(o => o.Id == selected);
    private LogicNode? ActiveNode => Document.Nodes.Find(n => n.Id == node);
    private string T(string dutch, string english) => nl ? dutch : english;
    private Brush Ink(string key) => (Brush)FindResource(key);
    private static Visibility V(bool on) => on ? Visibility.Visible : Visibility.Collapsed;
    private static string NewId(string prefix) => prefix + Guid.NewGuid().ToString("N")[..12];
    private bool Dirty => clean != Revision(Document);
    private static string Revision(LogicDocument doc) => GuestWorkspace.Hash(doc.Encode());

    internal LogicStudioWindow(MainWindow owner, bool dutch, string? region, Runner execute,
        Func<(ModelBuilderDocument Source, byte[] Glb)?> createModel, Action<string> guard)
    {
        nl = dutch;
        edition = region;
        run = execute;
        checkWrite = guard;
        builder = createModel;
        InitializeComponent();
        Owner = owner;
        var area = MainWindow.ComponentWorkArea(owner);
        MinWidth = Math.Min(MinWidth, area.Width * .98);
        MinHeight = Math.Min(MinHeight, area.Height * .96);
        Width = Math.Min(Width, area.Width * .96);
        Height = Math.Min(Height, area.Height * .94);
        HostPanel.SizeChanged += (_, e) =>
        {
            if (!e.WidthChanged) return;
            if (e.NewSize.Width < 1000)
            {
                Body.ColumnDefinitions[0].Width = new GridLength(166);
                Body.ColumnDefinitions[4].Width = new GridLength(212);
            }
            else if (e.PreviousSize.Width < 1000)
            {
                Body.ColumnDefinitions[0].Width = new GridLength(218);
                Body.ColumnDefinitions[4].Width = new GridLength(286);
            }
        };
        Localize();
        PrepareBoard();
        PreviewKeyDown += Shortcuts;
        Closing += (_, e) =>
        {
            if (drag != null) { CancelDrag(); Refresh(); }
            if (busy || !ConfirmLeave()) e.Cancel = true;
        };
        Loaded += (_, _) => Refresh(true);
        Reset(NewDocument(), null);
    }

    private LogicDocument NewDocument() => new()
    {
        Name = T("Mijn mod", "My mod"), Author = T("Maker", "Creator"), Version = "1.0.0"
    };

    private void Localize()
    {
        Basic.Content = T("Eenvoudig", "Easy");
        Advanced.Content = T("Uitgebreid", "Advanced");
        NewProject.Content = T("Nieuw", "New");
        OpenProject.Content = T("Openen…", "Open…");
        SaveProject.Content = T("Opslaan", "Save");
        SaveAs.Content = T("Opslaan als…", "Save as…");
        Undo.Content = T("Ongedaan maken", "Undo");
        Redo.Content = T("Opnieuw", "Redo");
        HudTool.Content = "HUD…";
        HudTool.ToolTip = T("Ontwerp tekst en balken voor dit project. Toon de teller met {score}.",
            "Design labels and bars for this project. Display the counter with {score}.");
        VehicleTool.Content = T("Voertuig…","Vehicle…");
        VehicleTool.ToolTip = T("Maak een apart voertuigproject met je model.", "Create a separate vehicle project from your model.");
        Check.Content = T("Controleren", "Validate");
        Play.Content = edition is null ? T("Testwereld · F5", "Test World · F5") : T("Spelen", "Play") + " · " + edition + "  F5";
        Play.ToolTip = edition is null ?
            T("Koppel je spelgegevens in Start → Gamegegevens.", "Connect your files under Start → Game data.") :
            T("Probeer in een tijdelijke wereld. Je profiel blijft ongewijzigd.", "Use a temporary world. Your profile stays unchanged.");
        ToolTipService.SetShowOnDisabled(Play, true);
        Export.Content = T("Exporteer .sly3mod", "Export .sly3mod");
        ToLibrary.Content = T("Naar SafeHouse…", "To SafeHouse…");
        ToLibrary.ToolTip = T("Bouw dit pakket en controleer het in de modbibliotheek. Je kiest zelf of je het installeert en activeert.",
            "Build this package and review it in the mod library. You decide whether to install and enable it.");
        ProjectInfo.Content = T("Projectinstellingen", "Project settings");
        TopTab.Content = T("Van boven", "Top view");
        Preview.Content = "3D";
        Graph.Content = T("Logica", "Logic");
        Frame.Content = T("Overzicht", "Fit");
        Snap.Content = T("Raster", "Snap");
        OpenProject.ToolTip = "Ctrl+O";
        SaveProject.ToolTip = "Ctrl+S";
        SaveAs.ToolTip = "Ctrl+Shift+S";
        Undo.ToolTip = "Ctrl+Z";
        Redo.ToolTip = "Ctrl+Y";
        Export.ToolTip = "Ctrl+E";
        Smaller.ToolTip = T("Uitzoomen", "Zoom out");
        Bigger.ToolTip = T("Inzoomen", "Zoom in");
        System.Windows.Automation.AutomationProperties.SetName(Bigger, (string)Bigger.ToolTip);
        System.Windows.Automation.AutomationProperties.SetName(Smaller, (string)Smaller.ToolTip);
    }

    private void Reset(LogicDocument doc, LogicProject? file)
    {
        Document = doc;
        CurrentFile = file;
        clean = Revision(doc);
        history.Clear(); future.Clear(); cache.Clear();
        selected = doc.Objects.FirstOrDefault()?.Id;
        node = null; grouping = null;
        page = doc.Objects.Count == 0 && doc.Nodes.Count != 0 ? Page.Network : Page.Plan;
        SetNotice(T("Kies een vorm of importeer je eigen GLB.", "Choose a shape or import your own GLB."));
        Refresh(true);
    }

    private void Shortcuts(object sender, KeyEventArgs e) =>
        HandleShortcut(e, Keyboard.Modifiers, Keyboard.FocusedElement);

    private void HandleShortcut(KeyEventArgs e, ModifierKeys mods, IInputElement? focused)
    {
        if (busy || e.Handled) return;
        // Do not save, export or delete from a transient drag position.
        if (drag != null && e.Key != Key.Escape) { e.Handled = true; return; }
        if (mods == ModifierKeys.Control && e.Key == Key.S) Save(false);
        else if (mods == (ModifierKeys.Control | ModifierKeys.Shift) && e.Key == Key.S) Save(true);
        else if (mods == ModifierKeys.Control && e.Key == Key.O) OpenClick(this, e);
        else if (mods == ModifierKeys.Control && e.Key == Key.E) _ = Execute(false);
        else if (mods == ModifierKeys.None && e.Key == Key.F5) _ = Execute(true);
        else if (e.Key == Key.Escape && (port != null || drag != null))
        {
            CancelDrag();
            // The restored snapshot has new object and node instances.
            // Rebind the inspector as well as repainting the canvas.
            Refresh();
        }
        else if (e.OriginalSource is TextBox || focused is TextBox) return;
        else if (mods == ModifierKeys.Control && e.Key == Key.Z) Restore(false);
        else if (mods == ModifierKeys.Control && e.Key == Key.Y) Restore(true);
        else if (mods == ModifierKeys.Control && e.Key == Key.D) Duplicate();
        else if (mods == ModifierKeys.None && e.Key == Key.Delete && !e.IsRepeat) RemoveSelected();
        else if (mods == ModifierKeys.None && e.Key == Key.F) Fit();
        else if (mods == ModifierKeys.None && page != Page.Network && Thing is { } piece &&
            e.Key is Key.Left or Key.Up or Key.Down or Key.Right or Key.PageUp or Key.PageDown)
        {
            double move = Snap.IsChecked == true ? 25 : 1;
            Edit(() =>
            {
                piece.X = Math.Clamp(piece.X + ((e.Key == Key.Right ? 1 : e.Key == Key.Left ? -1 : 0) * move), -Limit, Limit);
                piece.Y = Math.Clamp(piece.Y + ((e.Key == Key.Up ? 1 : e.Key == Key.Down ? -1 : 0) * move), -Limit, Limit);
                piece.Z = Math.Clamp(piece.Z + ((e.Key == Key.PageUp ? 1 : e.Key == Key.PageDown ? -1 : 0) * move), -Limit, Limit);
            });
        }
        else return;
        e.Handled = true;
    }

    private void Remember(LogicDocument original)
    {
        history.Add(original);
        long total = history.Sum(d => d.Assets.Values.Sum(a => (long)a.Length) + d.ModelSourceBytes);
        while (history.Count > 1 && (history.Count > 90 || total > 48L * 1024 * 1024))
        {
            total -= history[0].Assets.Values.Sum(a => (long)a.Length) + history[0].ModelSourceBytes;
            history.RemoveAt(0);
        }
        future.Clear();
        grouping = null;
    }

    private void Edit(Action mutate, bool fit = false)
    {
        if (busy || refreshing) return;
        var before = Document.Clone();
        var focus = (selected, node, page);
        try
        {
            mutate();
            if (Revision(Document) != Revision(before)) Remember(before);
            Refresh(fit);
        }
        catch (Exception issue)
        {
            Document = before;
            (selected, node, page) = focus;
            Refresh();
            SetNotice(issue.Message, true);
        }
    }

    private void Restore(bool redo)
    {
        var stack = redo ? future : history;
        if (stack.Count == 0 || busy) return;
        CancelDrag();
        (redo ? history : future).Add(Document.Clone());
        Document = stack[^1];
        stack.RemoveAt(stack.Count - 1);
        grouping = null;
        Refresh();
        SetNotice(redo ? T("Wijziging hersteld.", "Change restored.") : T("Wijziging ongedaan gemaakt.", "Change undone."));
    }

    private void HistoryClick(object sender, RoutedEventArgs e) => Restore(sender == Redo);

    private void UpdateCommandState()
    {
        Undo.IsEnabled = history.Count != 0;
        Redo.IsEnabled = future.Count != 0;
        Play.IsEnabled = edition != null;
        Play.ToolTip = edition == null
            ? T("Koppel je installatie in Start → Gamegegevens.", "Connect your installation under Start → Game data.")
            : T("Test dit project in een apart profiel.", "Playtest this project in an isolated profile.");
        ToolTipService.SetShowOnDisabled(Play, true);
        ProjectTitle.Text = Document.Name + (Dirty ? "  •" : "");
        ProjectTitle.ToolTip = CurrentFile?.PathName ?? T("Nog niet opgeslagen", "Not saved yet");
        Title = ProjectTitle.Text + " · Logic Studio · SlyForge";
        var objects=Document.Objects.Count;
        var nodes=Document.Nodes.Count;
        Counts.Text = objects+" "+(objects==1 ? "object" : T("objecten","objects"))+
            " · "+nodes+" "+(nodes==1 ? T("knoop","node") : T("knopen","nodes"));
    }

    private void Refresh(bool fit = false)
    {
        if (refreshing) return;
        refreshing = true;
        try
        {
            if (ActiveNode == null) node = null;
            if (Thing == null) selected = null;
            port = null; grouping = null;
            Basic.Tag = advanced ? "" : "active";
            Advanced.Tag = advanced ? "active" : "";
            Graph.Tag = page == Page.Network ? "active" : "";
            TopTab.Tag = page == Page.Plan ? "active" : "";
            Preview.Tag = page == Page.Model ? "active" : "";
            Smaller.Visibility = Bigger.Visibility = Diagram.Visibility = V(page != Page.Model);
            Viewport.Visibility = ModelHandles.Visibility = V(page == Page.Model);
            Snap.ToolTip = page == Page.Network ? T("Raster voor knopen. Houd Shift vast voor vrije plaatsing.", "Snap nodes. Hold Shift to move freely.") :
                T("Stappen van 25 cm en 15°. Shift geeft vrije beweging. Page Up en Page Down wijzigen de hoogte.",
                  "25 cm and 15° steps. Hold Shift to move freely. Page Up and Page Down adjust height.");
            Empty.Visibility = V(page == Page.Network ? Document.Nodes.Count == 0 : Document.Objects.Count == 0);
            EmptyTitle.Text = page == Page.Network ? T("Kies een gebeurtenis", "Choose an event") : T("Plaats je eerste object", "Place your first object");
            EmptyHelp.Text = page == Page.Network
                ? T("Begin met een startmoment en verbind de uitgang met een actie.", "Start with an event. Connect its output to an action.")
                : T("Sleep een vorm naar het raster of open je eigen model. De speler begint in het midden.", "Drag a shape onto the grid or open your own model. The player starts at the centre.");
            AddFirst.Content = page == Page.Network ? T("+ Bij de start", "+ On start") : T("+ Blok", "+ Box");
            Sample.Content = T("Probeer voorbeeld", "Try example");
            Sample.Visibility = V(Document.Objects.Count == 0 && Document.Nodes.Count == 0 && Document.Assets.Count == 0);
            Hint.Text = page switch
            {
                Page.Network => T("Verbind twee poorten van dezelfde kleur. Klik op een lijn om die los te maken. Esc annuleert.",
                    "Connect matching ports. Click a wire to disconnect it. Esc cancels."),
                Page.Model => T("Sleep het model of een as. Sleep R om te draaien. Rechtermuisknop voor de camera.",
                    "Drag a model or axis. Drag R to rotate. Right-drag to orbit."),
                _ => T("Raster van 25 cm. Sleep een object of gebruik de pijltjes. Ctrl+D kopieert.", "25 cm grid. Drag an object or use the arrow keys. Ctrl+D duplicates.")
            };
            RenderShelf();
            RenderInspector();
            DrawBoard(fit);
            UpdateCommandState();
        }
        finally { refreshing = false; }
    }

    private void ChooseWorkspace(object sender, RoutedEventArgs e)
    {
        advanced = sender == Advanced;
        if (!advanced && page == Page.Network)
        {
            page = Page.Plan;
            node = null;
            selected ??= Document.Objects.FirstOrDefault()?.Id;
        }
        Refresh(true);
    }

    private void ChoosePage(object sender, RoutedEventArgs e)
    {
        page = sender == Graph ? Page.Network : sender == Preview ? Page.Model : Page.Plan;
        if (page == Page.Network)
        {
            advanced = true;
            node ??= (selected == null ? null : Document.Nodes.FirstOrDefault(n =>
                LogicGraph.IsEvent(n.Kind) && ResolveObject(n) == selected)?.Id)
                ?? Document.Nodes.FirstOrDefault(n => LogicGraph.IsEvent(n.Kind))?.Id
                ?? Document.Nodes.FirstOrDefault()?.Id;
        }
        else node = null;
        Refresh(true);
    }

    private void ShowProperties(object sender, RoutedEventArgs e)
    {
        selected = node = null;
        Refresh();
    }

    private void SetNotice(string text, bool problem = false)
    {
        Notice.Text = text;
        Notice.ToolTip = text;
        Notice.Foreground = Ink(problem ? "Warning" : "Text");
        if (Notice.Parent is ScrollViewer scroll) scroll.ScrollToTop();
    }

    private bool Valid()
    {
        if (!NumbersReady()) return false;
        grouping = null;
        var problems = Document.Problems(nl).Distinct().ToArray();
        if (problems.Length == 0)
        {
            SetNotice(edition == null
                ? T("Klaar voor export. Koppel je spelgegevens in Start → Gamegegevens om F5 te gebruiken.",
                    "Ready to export. Connect your installation under Start → Game data to use F5.")
                : T("Klaar voor F5 en export naar PAL / USA.", "Ready for F5 and PAL / USA export."));
            return true;
        }
        SetNotice("", true);
        Notice.Inlines.Clear();
        foreach (var problem in problems)
        {
            if (Notice.Inlines.Count != 0) Notice.Inlines.Add(new System.Windows.Documents.LineBreak());
            void Link(string name, Action reveal)
            {
                var link = new System.Windows.Documents.Hyperlink(new System.Windows.Documents.Run(name))
                    { Foreground = Ink("Warning") };
                link.Click += (_,_) => reveal();
                Notice.Inlines.Add(link);
                Notice.Inlines.Add(new System.Windows.Documents.Run(" · "));
            }
            var part = Document.Nodes.Find(n => n.Id == problem.Node) ??
                Document.Nodes.Find(n => n.Id == problem.Source);
            if (part != null)
                Link(KindName(part.Kind) + " " + (Document.Nodes.IndexOf(part)+1), () =>
                {
                    if (!Document.Nodes.Contains(part)) { Valid(); return; }
                    SelectNode(part.Id);
                    Reveal(new Point(part.X+NodeWidth/2,part.Y+NodeHeight/2));
                });
            else if (Document.Objects.Find(o => o.Id == problem.Object) is { } item)
                Link(string.IsNullOrWhiteSpace(item.Name) ? "Object " + (Document.Objects.IndexOf(item)+1) : item.Name,
                    () => { if (Document.Objects.Contains(item)) SelectObject(item.Id); else Valid(); });
            Notice.Inlines.Add(new System.Windows.Documents.Run(problem.Message));
        }
        Notice.ToolTip = Notice.Text;
        return false;
    }

    private void HudClick(object sender, RoutedEventArgs e)
    {
        if (!busy && NumbersReady()) DesignHud();
    }
    private void VehicleClick(object sender, RoutedEventArgs e)
    {
        if (!busy && NumbersReady()) DesignVehicle();
    }
    private void CheckClick(object sender, RoutedEventArgs e) => Valid();

    private bool ConfirmLeave()
    {
        if (!NumbersReady()) return false;
        if (!Dirty) return true;
        var answer = MessageBox.Show(this, T("Je wijzigingen eerst opslaan?", "Save your edits first?"),
            "Logic Studio", MessageBoxButton.YesNoCancel, MessageBoxImage.Question, MessageBoxResult.Yes);
        return answer == MessageBoxResult.No || (answer == MessageBoxResult.Yes && Save(false));
    }

    private void NewClick(object sender, RoutedEventArgs e)
    {
        if (ConfirmLeave()) Reset(NewDocument(), null);
    }

    private void OpenClick(object sender, RoutedEventArgs e)
    {
        var dialog = new OpenFileDialog { Filter = "SlyForge|*.slyn", CheckFileExists = true };
        PortableProjects.Configure(dialog);
        if (dialog.ShowDialog(this) != true) return;
        try { if (ConfirmLeave()) LoadFile(dialog.FileName); }
        catch (Exception ex) { SetNotice(ex.Message, true); }
    }

    internal void LoadFile(string file)
    {
        var loaded = LogicProject.Read(file, nl);
        Reset(loaded.Document.Clone(), loaded);
        Saved?.Invoke(file);
        SetNotice(loaded.CanReplace
            ? T("Bewerkbaar project geopend.", "Editable project opened.")
            : T("Dit project bevat aparte bestanden of wijzigingen. Bewaar het schema als kopie. F5 en export genereren de code opnieuw uit het schema.",
                "This project has separate files or edits. Save a copy. F5 and export regenerate the code from the graph."), !loaded.CanReplace);
    }

    private void SaveClick(object sender, RoutedEventArgs e) => Save(sender == SaveAs);
    private bool Save(bool copy)
    {
        if (!NumbersReady()) return false;
        string? path = copy || CurrentFile?.CanReplace != true ? null : CurrentFile.PathName;
        if (path == null)
        {
            var dialog = new SaveFileDialog { Filter = "SlyForge|*.slyn", DefaultExt = ".slyn",
                CreateTestFile = false, AddExtension = true, FileName = Document.PackageId + ".slyn", OverwritePrompt = false };
            PortableProjects.Configure(dialog);
            if (dialog.ShowDialog(this) != true) return false;
            path = dialog.FileName;
        }
        try { SaveTo(path); return true; }
        catch (Exception issue) { SetNotice(issue.Message, true); return false; }
    }

    internal void SaveTo(string path)
    {
        if (!NumbersReady()) throw new InvalidDataException(NumberWarning);
        if (File.Exists(path) && !string.Equals(Path.GetFullPath(path),CurrentFile?.PathName,StringComparison.OrdinalIgnoreCase))
            throw new IOException(T("Dit bestand bestaat al. Kies een nieuwe naam om beide projecten te bewaren.",
                "This file already exists. Choose a new name to keep both projects."));
        checkWrite(path);
        CurrentFile = LogicProject.Save(path, Document, nl, CurrentFile);
        clean = Revision(Document);
        grouping = null; // A subsequent invalid edit cannot roll back past this save.
        Saved?.Invoke(CurrentFile.PathName);
        UpdateCommandState();
        SetNotice(T("Project bewaard", "Project saved") + " · " + path);
    }

    internal Task ExecuteOutput(string file) => Execute(false, file);
    private async void ExecuteClick(object sender, RoutedEventArgs e) => await Execute(sender == Play, review: sender == ToLibrary);
    private async Task Execute(bool play, string? file = null, bool review = false)
    {
        if (busy || refreshing || drag != null || !Valid()) return;
        if (play && edition == null)
        {
            SetNotice(T("Koppel je spelgegevens in Start → Gamegegevens.", "Connect your files under Start → Game data."), true);
            return;
        }
        if (!play && Document.HasGameModels && MessageBox.Show(this,
            T("Deze mod bevat een lokale kopie van spelmodellen. Bewaar het pakket voor privégebruik. Doorgaan?",
              "This mod contains a local copy of game models. Keep the package private. Continue?"),
            T("Lokale spelmodellen", "Local game models"), MessageBoxButton.YesNo, MessageBoxImage.Warning,
            MessageBoxResult.No) != MessageBoxResult.Yes) return;
        if (!play && !review && file == null)
        {
            var dialog = new SaveFileDialog { Filter = "SafeHouse|*.sly3mod", DefaultExt = ".sly3mod",
                CreateTestFile = false, AddExtension = true, FileName = Document.PackageId + ".sly3mod", OverwritePrompt = true };
            PortableProjects.Configure(dialog);
            if (dialog.ShowDialog(this) != true) return;
            file = dialog.FileName;
        }
        try
        {
            busy = true;
            HostPanel.IsEnabled = false;
            SetNotice(T("Pakket samenstellen…", "Building package…"));
            SetNotice(await run(Document.Clone(), file, s => SetNotice(s), review));
        }
        catch (Exception ex) { SetNotice(ex.Message, true); }
        finally { HostPanel.IsEnabled = true; busy = false; }
    }
}
