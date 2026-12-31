using System.ComponentModel;
using System.Globalization;
using System.IO;
using System.Windows;
using System.Windows.Automation;
using System.Windows.Controls;
using System.Windows.Controls.Primitives;
using System.Windows.Input;
using System.Windows.Media;
using Glyph = System.Windows.Shapes.Path;

namespace SlySdk.Native;

public partial class HudDesignerWindow : Window
{
    internal HudLayout Layout { get; private set; }
    internal string? ScriptItemId { get; private set; }
    private readonly bool dutch;
    private readonly List<Snapshot> history = [];
    private sealed record Snapshot(HudLayout Layout, string? Selected);
    private int revision;
    private bool syncing, saved, dirty, inSlider, trimmed;
    private const string PaletteFormat="SlyForge.HudTool";
    private TextBox? rejectedField;
    private HudItem? selected;
    private Point paletteStart;
    private string T(string en, string nl) => dutch ? nl : en;
    private Brush Ink(string key) => (Brush)FindResource(key);
    private static Visibility VisibleIf(bool yes) => yes ? Visibility.Visible : Visibility.Collapsed;

    internal HudDesignerWindow(HudLayout layout, bool dutch)
    {
        Layout = layout.Clone();
        this.dutch = dutch;
        InitializeComponent();
        Title = TitleText.Text = T("HUD Designer", "HUD-ontwerper");
        FileName.Text = Layout.Name;
        FileName.ToolTip = FileName.Text;
        AddTitle.Text = T("Add element", "Element toevoegen");
        LayerTitle.Text = T("Layers", "Lagen");
        DetailsTitle.Text = T("Details", "Eigenschappen");
        Cancel.Content = T("Cancel", "Annuleren");
        SaveLabel.Text = T("Save layout", "Ontwerp opslaan");
        Snap.Content = T("Snap", "Uitlijnen");
        Snap.ToolTip = T("Snap to 4 pixels. Hold Alt for fine control.", "Lijn uit op 4 pixels. Houd Alt ingedrukt voor precisie.");
        GridLines.Content = T("Grid", "Raster");
        Interactive.Content = T("Interactive menu", "Interactief menu");
        Interactive.ToolTip = T("Open with L3 + L1 in game. Turn off to draw a passive HUD.",
            "Open in het spel met L3 + L1. Schakel uit voor een passieve HUD.");
        EmptyDetails.Text = T("Select an element in the preview or layer list.", "Selecteer een element op het canvas of in de lagenlijst.");
        IdTitle.Text = T("Element ID", "Element-ID");
        LabelTitle.Text = T("Text", "Tekst");
        ConfigureInputPicker();
        LabelText.ToolTip = T("1–47 printable ASCII characters, except &.", "1–47 afdrukbare ASCII-tekens, behalve &.");
        TransformTitle.Text = T("Position and size · px", "Positie en afmetingen · px");
        WidthText.Text = dutch ? "B" : "W";
        HeightText.Text = "H";
        ValueTitle.Text = T("Fill", "Vulling");
        ColorTitle.Text = T("Colour · RRGGBBAA", "Kleur · RRGGBBAA");
        OpacityTitle.Text = T("Opacity", "Dekking");
        PreviewPad.ItemsSource = new[] { "Xbox", "PlayStation", "Nintendo" };
        PreviewPad.SelectedIndex = 0;
        Describe(PreviewPad, T("Preview prompts only. The game uses your control mapping.",
            "Voorbeeldweergave. Het spel volgt je knopinstellingen."));
        ActionList.ItemsSource = Enum.GetValues<HudAction>().Select(ActionName).ToArray();
        foreach (var (b, label) in new (Button, string)[] {
            (Undo,T("Undo", "Ongedaan maken")+"  Ctrl+Z"), (Redo,T("Redo", "Opnieuw")+"  Ctrl+Y"),
            (Up,T("Move forward", "Naar voren")), (Down,T("Move backward", "Naar achteren")),
            (Copy,T("Duplicate", "Dupliceren")+"  Ctrl+D"), (Delete,T("Delete", "Verwijderen")+"  Del"),
            (ZoomIn,T("Zoom in", "Inzoomen")), (ZoomOut,T("Zoom out", "Uitzoomen")),
            (Fit,T("Fit to window", "Passend maken")+"  Ctrl+0") })
            Describe(b, label);
        AutomationProperties.SetName(Progress,ValueTitle.Text);
        AutomationProperties.SetName(Alpha,OpacityTitle.Text);
        BuildTools();
        foreach (var slider in new[]{Alpha,Progress})
        {
            slider.ValueChanged += SliderChanged;
            slider.AddHandler(Thumb.DragStartedEvent, new DragStartedEventHandler((_, _) => inSlider = true),true);
            slider.AddHandler(Thumb.DragCompletedEvent, new DragCompletedEventHandler((_, _) => {
                if (inSlider) { inSlider=false; Record(); }
            }),true);
        }
        selected = Layout.Items.FirstOrDefault(e=>e.Kind==HudKind.Bar) ?? Layout.Items.LastOrDefault();
        history.Add(new(Layout.Clone(), selected?.Id));
        RefreshAll();
        Loaded += (_,_) => { Stage.Focus(); UpdateZoom(); };
        Width = Math.Min(Width, SystemParameters.WorkArea.Width);
        Height = Math.Min(Height, SystemParameters.WorkArea.Height);
    }

    private static void Describe(FrameworkElement element, string label)
    {
        element.ToolTip = label;
        AutomationProperties.SetName(element, label);
    }

    private string KindName(HudKind kind) => kind switch
    {
        HudKind.Rectangle => T("Panel","Paneel"), HudKind.Bar => T("Bar","Balk"),
        HudKind.Label => T("Text","Tekst"), _ => T("Prompt","Knop")
    };
    private string ActionName(HudAction action) => action switch
    {
        HudAction.Confirm => T("Confirm","Bevestigen"), HudAction.Back => T("Back","Terug"),
        HudAction.Previous => T("Previous","Vorige"), HudAction.Next => T("Next","Volgende"),
        _ => T("Left stick · display only","Linkerstick · weergave")
    };
    private Glyph ToolGlyph(string key, string colour = "AccentHover") => new()
    {
        Style = (Style)FindResource("Glyph"), Data = (Geometry)FindResource(key),
        Stroke = Ink(colour), IsHitTestVisible = false, VerticalAlignment = VerticalAlignment.Center
    };

    private void BuildTools()
    {
        foreach (var kind in new[]{HudKind.Rectangle,HudKind.Label,HudKind.Bar,HudKind.Button})
        {
            var stack = new StackPanel();
            stack.Children.Add(ToolGlyph(kind+"Tool"));
            stack.Children.Add(new TextBlock{ Text=KindName(kind), HorizontalAlignment=HorizontalAlignment.Center,
                Margin = new Thickness(0,4,0,0), FontSize=12 });
            var add = new Button { Content=stack, Margin=new Thickness(2), Padding=new Thickness(2,7,2,6) };
            Describe(add,T("Click or drag to the canvas","Klik of sleep naar het canvas")+" · "+KindName(kind));
            add.Click += (_,_) => Add(kind);
            add.PreviewMouseLeftButtonDown += (_,e) => paletteStart=e.GetPosition(this);
            add.PreviewMouseMove += (_,e) => {
                if (!add.IsMouseCaptured || e.LeftButton != MouseButtonState.Pressed ||
                    (e.GetPosition(this)-paletteStart).Length < SystemParameters.MinimumHorizontalDragDistance) return;
                add.ReleaseMouseCapture();
                DragDrop.DoDragDrop(add, new DataObject(PaletteFormat,kind.ToString()), DragDropEffects.Copy);
            };
            Palette.Children.Add(add);
        }
        var alignments = new[] {
            (T("Align left","Links uitlijnen"),"M3 2 V22 M6 6 H20 V9 H6 Z M6 15 H15 V18 H6 Z"),
            (T("Centre horizontally","Horizontaal centreren"),"M12 2 V5 M4 5 H20 V9 H4 Z M12 9 V15 M7 15 H17 V19 H7 Z M12 19 V22"),
            (T("Align right","Rechts uitlijnen"),"M21 2 V22 M4 6 H18 V9 H4 Z M9 15 H18 V18 H9 Z"),
            (T("Align top","Boven uitlijnen"),"M2 3 H22 M6 6 H9 V20 H6 Z M15 6 H18 V15 H15 Z"),
            (T("Centre vertically","Verticaal centreren"),"M2 12 H5 M5 4 H9 V20 H5 Z M9 12 H15 M15 7 H19 V17 H15 Z M19 12 H22"),
            (T("Align bottom","Onder uitlijnen"),"M2 21 H22 M6 4 H9 V18 H6 Z M15 9 H18 V18 H15 Z")
        };
        foreach (var (index, (title, path)) in alignments.Index())
        {
            var glyph=ToolGlyph("MoveIcon","Text");
            glyph.Data=Geometry.Parse(path);
            var button=new Button{Content=glyph,Style=(Style)FindResource("ToolButton"),Width=double.NaN,MinWidth=20};
            Describe(button,title);
            button.Click += (_,_) => {
                if (selected is not {} item) return;
                if (index < 3) item.X = index * (640-item.Width)/2;
                else item.Y = (index-3) * (448-item.Height)/2;
                Record();
            };
            AlignmentTools.Children.Add(button);
        }
        foreach (var rgb in new uint[]{0xFFFFFF,0xA78BFA,0x59DBC8,0x5FA8FE,0xFFCA67,0xF57C82,0x202C48,0x0F1220})
        {
            var swatch=new Button{ Background=Paint(rgb<<8|255), MinWidth=12, MinHeight=21, Padding=new Thickness(0),
                Margin=new Thickness(2), BorderBrush=Ink("Line") };
            swatch.Click+=(_,_)=>{ if(selected!=null) {selected.Color=rgb<<8|(selected.Color&255); Record();} };
            Describe(swatch,"#"+rgb.ToString("X6"));
            Swatches.Children.Add(swatch);
        }
    }

    private void RefreshAll()
    {
        syncing=true;
        Layers.Items.Clear();
        foreach (var item in Layout.Items.AsEnumerable().Reverse())
        {
            var row = new DockPanel();
            var icon=ToolGlyph(item.Kind+"Tool",item == selected ? "AccentHover":"Muted");
            icon.Margin=new Thickness(0,0,7,0);
            row.Children.Add(icon);
            if (item.HasScript)
            {
                var linked=ToolGlyph("EventTool","Warning");
                DockPanel.SetDock(linked,Dock.Right);
                row.Children.Add(linked);
            }
            row.Children.Add(new TextBlock{Text=item.Id, TextTrimming=TextTrimming.CharacterEllipsis});
            var entry = new ListBoxItem { Content=row, Tag=item, HorizontalContentAlignment=HorizontalAlignment.Stretch };
            Describe(entry,item.Id+" · "+KindName(item.Kind));
            entry.PreviewMouseRightButtonUp+=(_,e)=>{ e.Handled=true; Select(item); ShowMenu(item); };
            Layers.Items.Add(entry);
            if(item==selected) Layers.SelectedItem=entry;
        }
        if(Layers.SelectedItem!=null) Layers.ScrollIntoView(Layers.SelectedItem);
        Count.Text=Layout.Items.Count+" / 32";
        Palette.IsEnabled=Layout.Items.Count<32;
        Interactive.IsChecked=Layout.Interactive;
        var index=selected==null ? -1 : Layout.Items.IndexOf(selected);
        Up.IsEnabled=index>=0 && index<Layout.Items.Count-1;
        Down.IsEnabled=index>0;
        Copy.IsEnabled=index>=0 && Palette.IsEnabled;
        Delete.IsEnabled=index>=0;
        Undo.IsEnabled=revision>0;
        Redo.IsEnabled=revision+1<history.Count;
        Properties.Visibility=VisibleIf(selected!=null);
        EmptyDetails.Visibility=VisibleIf(selected==null);
        KindText.Text=selected is {} sel ? KindName(sel.Kind) : "";
        if(selected is {} item2)
        {
            ItemId.Text=item2.Id;
            ItemId.IsReadOnly=item2.HasScript;
            ItemId.ToolTip=item2.HasScript ? T("This ID names a C++ handler.","Deze ID hoort bij een C++-functie.") : null;
            LabelRow.Visibility=VisibleIf(item2.Kind==HudKind.Label);
            LabelText.Text=item2.Text;
            UpdateInputPicker();
            SpanX.IsEnabled=SpanY.IsEnabled=item2.Kind!=HudKind.Button;
            ProgressRow.Visibility=VisibleIf(item2.Kind==HudKind.Bar);
            Progress.Value=DisplayValue(item2);
            Alpha.Value=item2.Color&255;
            ActionTitle.Text=item2.Kind==HudKind.Button? T("Mapped button","Toegewezen knop"):T("Event action","Gebeurtenis");
            ActionList.SelectedIndex=Array.IndexOf(Enum.GetValues<HudAction>(),item2.Action);
            ScriptLabel.Text=item2.HasScript ? T("Open C++ handler","Open C++-functie") : T("Add C++ handler","C++-functie toevoegen");
            Script.IsEnabled=item2.Action!=HudAction.LeftStick;
            ScriptNote.Text=!Script.IsEnabled ? T("Left stick is a prompt only.","Linkerstick is alleen een aanduiding.") :
                item2.HasScript ? "hud::"+HudLayout.ScriptName(item2.Id)+"() · "+ActionName(item2.Action) :
                T("Saves the layout and opens the handler for ","Slaat het ontwerp op en opent de functie voor ")+ActionName(item2.Action)+".";
        }
        if (LogicMode) RefreshLogicMode();
        RefreshValues();
        syncing=false;
        Help();
        PaintStage();
    }

    private void RefreshValues()
    {
        if(selected is not {} item) return;
        PosX.Text=item.X.ToString();
        PosY.Text=item.Y.ToString();
        SpanX.Text=item.Width.ToString();
        SpanY.Text=item.Height.ToString();
        Percent.Text=DisplayValue(item)+"%";
        Hex.Text="#"+item.Color.ToString("X8");
        OpacityReadout.Text=Math.Max(1, (int)Math.Round((item.Color&255)*100d/255))+"%";
        Sample.Background=Paint(item.Color);
    }

    private void Help(string? problem=null)
    {
        Hint.Foreground=Ink(problem==null?"Muted":"Warning");
        Hint.Text=problem ?? (LogicMode
            ? T("Drag to move or resize. The graph variable score starts at 0. Delete all layers to remove the HUD.",
                "Sleep om te verplaatsen of te schalen. De variabele score start op 0. Wis alle lagen om de HUD te verwijderen.")
            : T("Drag to move or resize. Right-click for C++ events. Use arrows to nudge. Hold Shift for 8 px.",
                "Sleep om te verplaatsen of te schalen. Rechtsklik voor C++-acties. Verplaats met de pijltjes of Shift voor 8 px."));
    }

    private void LayerSelected(object sender, SelectionChangedEventArgs e)
    {
        if(syncing || Layers.SelectedItem is not ListBoxItem {Tag: HudItem item}) return;
        Select(item);
    }
    private void Select(HudItem? item)
    {
        if(selected==item) return;
        rejectedField=null;
        selected=item;
        history[revision]=history[revision] with { Selected=item?.Id };
        RefreshAll();
    }
    private void SliderChanged(object sender, RoutedPropertyChangedEventArgs<double> e)
    {
        if(syncing || selected is not {} item) return;
        if(sender==Progress && FollowsScore(item))
        {
            previewScore=(int)Progress.Value;
            RefreshValues();
            PaintStage();
            return;
        }
        if(sender==Alpha) item.Color=(item.Color&0xFFFFFF00)|(uint)Alpha.Value;
        else item.Value=(int)Progress.Value;
        if(inSlider) { RefreshValues(); PaintStage(); } else Record();
    }

    private void FieldLostFocus(object sender, KeyboardFocusChangedEventArgs e)
    {
        if (syncing) return;
        rejectedField=null;
        Commit((TextBox)sender);
    }
    private void Commit(TextBox box)
    {
        if(syncing || selected is not {} item || box.IsReadOnly) return;
        rejectedField=null;
        var raw=box.Text.Trim();
        if(box==ItemId) item.Id=raw;
        else if(box==LabelText) item.Text=box.Text;
        else if(box==Hex)
        {
            var digits=raw.TrimStart('#');
            if(digits.Length is not (6 or 8) || !uint.TryParse(digits, NumberStyles.HexNumber,CultureInfo.InvariantCulture,out var color))
            {
                rejectedField=box;
                RefreshValues();
                Help(T("Use #RRGGBB or #RRGGBBAA.","Gebruik #RRGGBB of #RRGGBBAA."));
                return;
            }
            item.Color=digits.Length==6 ? color<<8|(item.Color&255) : color;
        }
        else if(int.TryParse(raw,out int value))
        {
            if(box==PosX) item.X=Math.Clamp(value,0,640-item.Width);
            if(box==PosY) item.Y=Math.Clamp(value,0,448-item.Height);
            if(box==SpanX) item.Width=Math.Clamp(value,1,640-item.X);
            if(box==SpanY) item.Height=item.Kind==HudKind.Label ? Math.Clamp(value,8,Math.Min(32,448-item.Y)) : Math.Clamp(value,1,448-item.Y);
        }
        else
        {
            rejectedField=box;
            RefreshValues();
            Help(T("Use a whole number of pixels.","Voer een geheel aantal pixels in."));
            return;
        }
        try { ValidateLayout(); }
        catch (InvalidDataException ex)
        {
            rejectedField=box;
            Restore(revision);
            Help(ex.Message);
            return;
        }
        Record();
    }

    private void ActionChanged(object sender,SelectionChangedEventArgs e)
    {
        if(syncing || selected is not {} item || ActionList.SelectedIndex<0) return;
        var action=Enum.GetValues<HudAction>()[ActionList.SelectedIndex];
        if(action==HudAction.LeftStick && (item.HasScript || item.Kind!=HudKind.Button))
        {
            RefreshAll();
            Help(T("The left stick is only available as a button prompt.","De linkerstick is alleen beschikbaar als knopaanduiding."));
            return;
        }
        item.Action=action;
        Record();
    }

    private void InteractiveClick(object sender,RoutedEventArgs e)
    {
        if(Layout.Items.Any(item=>item.HasScript) && !Interactive.IsChecked.GetValueOrDefault())
        {
            Interactive.IsChecked=true;
            Help(T("Detach C++ actions before switching to a passive HUD.","Koppel de C++-acties los voor een passieve HUD."));
            return;
        }
        Layout.Interactive=Interactive.IsChecked==true;
        Record();
    }

    private void SaveClick(object sender,RoutedEventArgs e) => Accept(null);
    private void CancelClick(object sender,RoutedEventArgs e) => Close();
    private void ScriptClick(object sender,RoutedEventArgs e) => Accept(selected);
    private void UndoClick(object sender,RoutedEventArgs e) => Restore(revision-1);
    private void RedoClick(object sender,RoutedEventArgs e) => Restore(revision+1);
    private void RaiseClick(object sender,RoutedEventArgs e) => Reorder(1);
    private void LowerClick(object sender,RoutedEventArgs e) => Reorder(-1);
    private void DuplicateClick(object sender,RoutedEventArgs e) => Duplicate();
    private void DeleteClick(object sender,RoutedEventArgs e) => Remove();
    private void WindowClosing(object? sender,CancelEventArgs e)
    {
        if(!saved && dirty && MessageBox.Show(this,T("Discard changes to this layout?","Wijzigingen aan dit ontwerp verwerpen?"),
            Title,MessageBoxButton.YesNo,MessageBoxImage.Question,MessageBoxResult.No)!=MessageBoxResult.Yes) e.Cancel=true;
    }
}
