using System.Globalization;
using System.IO;
using System.Windows;
using System.Windows.Automation;
using System.Windows.Controls;
using System.Windows.Input;
using System.Windows.Media;
using System.Windows.Threading;

namespace SlySdk.Native;

internal partial class LevelWorkshop : Window
{
    internal LevelWorkshop() => InitializeComponent();
}

public partial class MainWindow
{
    [Flags]
    private enum LevelAbility
    {
        Workshop=1, Movable=2, Proxy=4, Guard=8, Use=16, Collision=32, Task=64, Trigger=128, Ai=256, Light=512, Water=1024,
        EditableCollision=2048
    }

    private sealed record LevelDetails(ulong Revision, bool Undo, bool Redo, float[]? Position,
        bool Independent, bool? Solid, int? Health, int? Hostile, int? Recover);
    private sealed record LevelResult(int Nonce, string Error, ulong Revision);
    private sealed record LevelFilter(string Name, LevelAbility Mask, bool Models = false)
    {
        public override string ToString() => Name;
        public bool Accepts(LiveSceneObject row) => Models ? row.MeshEditable : Mask == 0 || (row.Workshop & Mask) != 0;
    }

    private LevelWorkshop? workshop;
    private LiveSceneSnapshot? workshopGraph;
    private LiveSceneSelection? workshopSelection;
    private NativeWorldSession? workshopSession;
    private bool workshopUpdating, workshopBusy;
    private (int Id, long Since)? workshopRequest;
    private string? workshopLanguage;

    private void OpenLevelWorkshop()
    {
        if (current != "worlds") Show("worlds");
        if (activeInstallation == null || !SafeHouseWorldEditorModule.IsInstalled)
        {
            RefreshLevelChooser();
            LogBuild(T("Koppel speldata en controleer de installatie van de 3D-editor.",
                "Connect game data and verify the 3D editor installation."), OutputLevel.Warning);
            return;
        }
        // Opening the workshop is not a request to change the current camera.
        if (activeWorld != null && WorldLiveTab.IsEnabled && (!LiveWorldVisible || nativeWorldSession == null))
            ShowNativeWorldTab();
        if (workshop != null) { workshop.Activate(); return; }
        var w = workshop = new LevelWorkshop { Owner = this, FontSize = FontSize };
        w.Height = Math.Clamp(SystemParameters.WorkArea.Height - 40, w.MinHeight, w.Height);
        w.ContentRendered += (_, _) =>
        {
            w.Left = Math.Max(SystemParameters.VirtualScreenLeft, Math.Min(w.Left, Left + 14));
            if (SystemParameters.WorkArea.Contains(new Point(w.Left + w.ActualWidth / 2, w.Top + w.ActualHeight / 2)))
                w.Top = Math.Clamp(w.Top, SystemParameters.WorkArea.Top,
                    Math.Max(SystemParameters.WorkArea.Top, SystemParameters.WorkArea.Bottom - w.ActualHeight));
        };
        w.Load.Click += (_, _) =>
        {
            if (w.Levels.SelectedItem is not WorldChoice row) return;
            if (current != "worlds") Show("worlds");
            if (row.World != activeWorld) OpenWorldSelection(row.World, preferEditor:true);
            else ShowNativeWorldTab();
            w.Levels.SelectedItem = activeWorld == null ? null : new WorldChoice(activeWorld);
            RefreshWorkshop();
        };
        w.Category.SelectionChanged += (_, _) => FilterWorkshop();
        w.Query.TextChanged += (_, _) => FilterWorkshop();
        w.Reveal.Click += (_, _) => { w.Query.Clear(); w.Category.SelectedIndex = 0; FilterWorkshop(); };
        w.Rows.SelectionChanged += (_, _) =>
        {
            if (!workshopUpdating && w.Rows.SelectedItem is LiveSceneObject row && CurrentWorkshop() is { } session)
            {
                // A native selection crosses a file boundary. Retire the old
                // controls now, before the next 3D selection arrives.
                workshopRequest = (row.Id, Environment.TickCount64);
                w.Count.Text = T($"Selectie #{row.Id} laden…", $"Selecting #{row.Id}…");
                DrawWorkshopProperties(w);
                QueueSceneCommand(session, row.Id, "select");
            }
        };
        w.Rows.MouseDoubleClick += (_, e) =>
        {
            if (e.OriginalSource is DependencyObject source &&
                ItemsControl.ContainerFromElement(w.Rows,source) is ListBoxItem { DataContext:LiveSceneObject row } &&
                CurrentWorkshop() is { } session) QueueSceneCommand(session,row.Id,"frame");
        };
        w.PreviewKeyDown += (_, e) =>
        {
            if (ShortcutAction(e) == "playtest")
            {
                if (!e.IsRepeat) PlayWorkshop(w);
            }
            else if (e.Key == Key.Escape && !workshopBusy) w.Close();
            else if (Keyboard.Modifiers == ModifierKeys.Control && e.Key == Key.F) { w.Query.Focus(); w.Query.SelectAll(); }
            else if (Keyboard.Modifiers == ModifierKeys.Control && e.Key == Key.S && !workshopBusy) Run("save");
            else if (Keyboard.Modifiers == ModifierKeys.Control && e.Key is Key.Z or Key.Y &&
                Keyboard.FocusedElement is not TextBox && !workshopBusy) TryNativeHistory(e.Key==Key.Z?"undo":"redo");
            else if (e.Key == Key.Enter && w.Rows.IsKeyboardFocusWithin && w.Rows.SelectedItem is LiveSceneObject row &&
                     CurrentWorkshop() is { } session) QueueSceneCommand(session,row.Id,"frame");
            else return;
            e.Handled = true;
        };
        var timer = new DispatcherTimer { Interval = TimeSpan.FromMilliseconds(160) };
        timer.Tick += (_, _) => RefreshWorkshop();
        w.Closed += (_, _) =>
        {
            timer.Stop();
            workshopRequest = null;
            workshop = null; workshopSession = null; workshopGraph = null; workshopSelection = null; workshopLanguage = null;
        };
        RefreshWorkshop();
        w.Show();
        timer.Start();
    }

    private NativeWorldSession? CurrentWorkshop() => workshopSession is { Ready:true } session &&
        session == nativeWorldSession && session.Scene.Snapshot == workshopGraph && !session.Stop.IsCancellationRequested ? session : null;

    private string? WorkshopPlayBlocker(LevelWorkshop w)
    {
        if (workshopBusy || savingNativeWorld || preparingEditorPlay || playtestRunning)
            return T("Wacht tot de huidige bewerking klaar is.", "Wait for the current operation to finish.");
        if (w.Levels.SelectedItem is not WorldChoice row || row.World != activeWorld || CurrentWorkshop() is not { } currentView ||
            currentView.World != row.World || !LiveWorldVisible || current != "worlds")
            return T("Open het gekozen level eerst in 3D.", "Open the selected level in 3D first.");
        if (PlayableEditor != currentView)
            return T("Dit project gebruikt een eigen testwereld. Start de test in Studio.",
                "This project has its own test world. Start it from Studio.");
        return GameToolbarButton.IsEnabled ? null : GameToolbarButton.ToolTip as string ?? MissingPlaytestRuntime;
    }

    private void PlayWorkshop(LevelWorkshop w)
    {
        if (w != workshop || !w.IsVisible) return;
        if (WorkshopPlayBlocker(w) is { } problem)
        {
            w.Status.Foreground = (Brush)FindResource("Warning");
            w.Status.Text = problem;
            return;
        }
        Run("playtest");
    }

    private void RefreshWorkshop()
    {
        if (workshop is not { } w || workshopBusy || (preparingEditorPlay && !w.IsVisible)) return;
        var session = nativeWorldSession;
        var graph = session?.Scene.Snapshot;
        var selection = graph != null && session!.Scene.Selection?.Epoch == graph.Epoch ? session.Scene.Selection : null;
        var changed = workshopLanguage != settings.Language || workshopSession != session || !Equals(w.Levels.Tag,activeInstallation);
        var rowsChanged = changed || graph != workshopGraph;
        var selectionChanged = rowsChanged || workshopSelection != selection;
        if (workshopRequest is { } request)
        {
            if (!rowsChanged && selection?.Primary != request.Id && Environment.TickCount64 - request.Since < 5000)
                return;
            workshopRequest = null;
            selectionChanged = true;
        }
        if (changed)
        {
            workshopUpdating = true;
            try
            {
                workshopSession = session;
                workshopLanguage = settings.Language;
                w.Title = T("Levelwerkplaats", "Level workshop");
                w.Levels.Tag = activeInstallation;
                w.Levels.ItemsSource = GetWorlds().Where(r => r.Code is not ("dvd_menu" or "sampler_menu")).Select(r=>new WorldChoice(r)).ToArray();
                w.Levels.SelectedItem = activeWorld == null ? w.Levels.Items.Cast<WorldChoice>().FirstOrDefault() : new WorldChoice(activeWorld);
                w.Load.Content = T("Open in 3D","Open in 3D");
                w.Reveal.Content = T("Wis filters","Clear filters");
                w.Placeholder.Text = T("Naam, OID of #", "Name, OID or #");
                AutomationProperties.SetName(w.Levels,T("Level kiezen","Choose a level"));
                AutomationProperties.SetName(w.Category,T("Objecttype","Object type"));
                AutomationProperties.SetName(w.Rows,T("Objecten","Objects"));
                AutomationProperties.SetName(w.Query,w.Placeholder.Text);
                var filter = Math.Max(0,w.Category.SelectedIndex);
                w.Category.ItemsSource = new LevelFilter[]
                {
                    new(T("Alle objecten","All objects"),0),
                    new(T("Bewakers en AI","Guards and AI"), LevelAbility.Ai),
                    new(T("Knoppen en acties","Buttons and actions"), LevelAbility.Use),
                    new(T("Triggers en zones","Triggers and volumes"), LevelAbility.Trigger),
                    new(T("Met botsingsvorm","With collision"), LevelAbility.Collision),
                    new(T("Licht en water","Lights and water"), LevelAbility.Light | LevelAbility.Water),
                    new(T("Bewerkbare modellen","Editable models"),0,true),
                    new(T("Taken","Tasks"),LevelAbility.Task),
                    new(T("Bewerkbare botsing","Editable collision"),LevelAbility.EditableCollision)
                };
                w.Category.SelectedIndex = filter;
                w.FileTools.Children.Clear();
                Tool(w.FileTools,"undo",T("Ongedaan maken","Undo"),()=>TryNativeHistory("undo")).ToolTip=T("Ongedaan maken · Ctrl+Z","Undo · Ctrl+Z");
                Tool(w.FileTools,"redo",T("Opnieuw","Redo"),()=>TryNativeHistory("redo"));
                Tool(w.FileTools,"environment",T("Water en licht…","Water and lighting…"),()=>EditEnvironment(w));
                Tool(w.FileTools,"save",T("Opslaan","Save"),()=>Run("save"),true);
                Tool(w.FileTools,"export",T("Exporteer…","Export…"),()=>Run("world-edit-export"));
                var play = Tool(w.FileTools,"play",T("Spelen","Play"),()=>PlayWorkshop(w));
                play.Style = (Style)FindResource("PlaytestAction");
                ToolTipService.SetShowOnDisabled(play,true);
                w.Status.Foreground=(Brush)FindResource("Muted");
                w.Status.Text=T("Dubbelklik om een object in 3D te centreren.","Double-click to frame an object in 3D.");
            }
            finally { workshopUpdating=false; }
        }
        workshopGraph = graph;
        workshopSelection = selection;
        w.Load.IsEnabled = w.Levels.HasItems && !savingNativeWorld;
        w.Category.IsEnabled = w.Query.IsEnabled = graph != null;
        if (rowsChanged) FilterWorkshop();
        else if (selectionChanged) SyncWorkshopSelection();
        if (selectionChanged) DrawWorkshopProperties(w);
        foreach (var b in w.FileTools.Children.OfType<Button>())
        {
            if (b.Tag is "play")
            {
                var key = ShortcutKey("playtest");
                var blocker = WorkshopPlayBlocker(w);
                b.Content = T($"Spelen ({key})", $"Play ({key})");
                AutomationProperties.SetAcceleratorKey(b,key);
                b.ToolTip = blocker ?? T("Test dit level met je SafeHouse-besturing. Shift+F5 brengt je terug.",
                    "Play this level with your SafeHouse controls. Shift+F5 takes you back.");
                b.IsEnabled = graph != null && blocker == null;
                continue;
            }
            b.IsEnabled = graph!=null && !savingNativeWorld && b.Tag switch
            {
                "undo"=>selection?.Details?.Undo==true, "redo"=>selection?.Details?.Redo==true,
                "environment"=>CanEditEnvironment, "export"=>WorldEditBuild.IsEnabled, _=>true
            };
        }
    }

    private void FilterWorkshop()
    {
        if (workshopUpdating || workshop is not { } w) return;
        var hadRow=w.Rows.SelectedItem!=null;
        var tokens=w.Query.Text.Split(' ',StringSplitOptions.RemoveEmptyEntries|StringSplitOptions.TrimEntries);
        w.Placeholder.Visibility=w.Query.Text.Length==0?Visibility.Visible:Visibility.Collapsed;
        var filter=w.Category.SelectedItem as LevelFilter;
        workshopUpdating=true;
        try { w.Rows.ItemsSource=workshopGraph?.VisibleObjects.Where(o=>filter?.Accepts(o)!=false && o.Matches(tokens)).ToArray(); }
        finally { workshopUpdating=false; }
        w.Empty.Visibility=w.Rows.HasItems?Visibility.Collapsed:Visibility.Visible;
        w.Empty.Text=workshopSession==null?T("Kies een level en klik op Open in 3D.","Choose a level and click Open in 3D.")
            : workshopGraph==null?T("Level wordt geladen…","Loading level…"):T("Geen resultaten voor deze filters.","No matching objects.");
        SyncWorkshopSelection();
        if (hadRow != (w.Rows.SelectedItem!=null)) DrawWorkshopProperties(w);
    }

    private void SyncWorkshopSelection()
    {
        if (workshop is not { } w) return;
        workshopUpdating=true;
        try
        {
            var id=workshopRequest?.Id??workshopSelection?.Primary??0;
            var target=id>0?workshopSession?.Scene.Objects.GetValueOrDefault(id):null;
            // WPF can retain a previous selection if assigned a filtered-out item.
            w.Rows.SelectedItem=target!=null && w.Rows.Items.Contains(target)?target:null;
            if (w.Rows.SelectedItem!=null) w.Rows.ScrollIntoView(w.Rows.SelectedItem);
            int n=workshopSelection?.Ids.Length??0, total=w.Rows.Items.Count;
            var results=total==1 ? T("1 resultaat","1 result") : T($"{total:N0} resultaten",$"{total:N0} results");
            w.Count.Text=workshopRequest!=null ? T($"Selectie #{id} laden…", $"Selecting #{id}…") :
                n==1 && w.Rows.SelectedItem==null ? results+"  ·  "+T("Selectie buiten filter","Selection filtered out") :
                results+"  ·  "+T($"{n} geselecteerd",$"{n} selected");
        }
        finally { workshopUpdating=false; }
    }

    private Button Tool(WrapPanel group,string action,string label,Action click,bool primary=false)
    {
        var b=new Button { Tag=action, Content=label, Padding=new Thickness(8,3,8,3), Margin=new Thickness(0,0,6,5) };
        if (primary) b.Style=(Style)FindResource("Primary");
        b.Click+=(_,_)=>Try(click);
        AutomationProperties.SetName(b,label);
        group.Children.Add(b);
        return b;
    }
}
