using System.IO;
using System.Text.Json;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Controls.Primitives;
using System.Windows.Input;

namespace SlySdk.Native;

public partial class HudDesignerWindow
{
    // One entry per completed gesture. The input layout and hand-written source
    // are never touched here, including when a drag or the dialog is cancelled.
    private void Record()
    {
        rejectedField=null;
        if(Layout.Items.Count>0)
        {
            try { ValidateLayout(); }
            catch(InvalidDataException ex) { Restore(revision); Help(ex.Message); return; }
        }
        if(JsonSerializer.Serialize(Layout)==JsonSerializer.Serialize(history[revision].Layout))
        {
            RefreshValues();
            return;
        }
        history.RemoveRange(revision+1,history.Count-revision-1);
        history.Add(new(Layout.Clone(),selected?.Id));
        revision++;
        if(history.Count>128) { history.RemoveAt(0); revision--; trimmed=true; }
        dirty=true;
        RefreshAll();
    }

    private void Restore(int target)
    {
        if(target<0 || target>=history.Count) return;
        var snapshot=history[revision=target];
        Layout=snapshot.Layout.Clone();
        dirty=trimmed || target!=0;
        selected=Layout.Items.FirstOrDefault(e=>e.Id==snapshot.Selected) ?? Layout.Items.LastOrDefault();
        RefreshAll();
    }

    private string NextId(HudKind kind)
    {
        var prefix=kind.ToString().ToLowerInvariant();
        for(int i=1;;i++)
        {
            var id=prefix+i;
            if(!history.Any(s=>s.Layout.Items.Any(item=>item.Id.Equals(id,StringComparison.OrdinalIgnoreCase)))) return id;
        }
    }

    private void Add(HudKind kind, Point? at=null)
    {
        if(Layout.Items.Count>=32) { Help(T("The canvas already has 32 elements.","Het canvas bevat al 32 elementen.")); return; }
        var (w,h,color)=kind switch {
            HudKind.Label=>(160,20,0xffffffffu), HudKind.Button=>(36,20,0xffffffffu),
            HudKind.Bar=>(200,12,0x55dfcaffu), _=>(192,72,0x233656ffu)
        };
        var item=new HudItem {Id=NextId(kind), Kind=kind,Width=w, Height=h, Color=color,
            Text=kind==HudKind.Label ? "Label" : "", Value=kind==HudKind.Bar?65:0, Action=HudAction.Confirm};
        var center=at ?? new Point(320,224);
        item.X=Math.Clamp(Snapped(center.X-w*.5),0,640-w);
        item.Y=Math.Clamp(Snapped(center.Y-h*.5),0,448-h);
        if(at==null)
            while(item.Y+item.Height+16<=448 && Layout.Items.Any(o=>o.X==item.X && o.Y==item.Y)) item.Y+=16;
        Layout.Items.Add(item);
        selected=item;
        Record();
        Stage.Focus();
    }

    private void Duplicate()
    {
        if(selected==null || Layout.Items.Count>=32) return;
        var copy=selected.Clone();
        copy.Id=NextId(selected.Kind);
        copy.HasScript=false;
        copy.X=Math.Min(copy.X+12,640-copy.Width);
        copy.Y=Math.Min(copy.Y+12,448-copy.Height);
        Layout.Items.Add(copy);
        selected=copy;
        Record();
    }

    private void Remove()
    {
        if(selected==null) return;
        var index=Layout.Items.IndexOf(selected);
        Layout.Items.RemoveAt(index);
        selected=Layout.Items.Count>0?Layout.Items[Math.Min(index,Layout.Items.Count-1)]:null;
        Record();
    }

    private void Reorder(int delta)
    {
        if(selected==null) return;
        int i=Layout.Items.IndexOf(selected);
        if(i+delta<0 || i+delta>=Layout.Items.Count) return;
        Layout.Items.RemoveAt(i);
        Layout.Items.Insert(i+delta,selected);
        Record();
    }

    private void Accept(HudItem? item)
    {
        CommitPendingLabel();
        if(rejectedField is {} rejected)
        {
            rejectedField=null;
            rejected.Focus();
            rejected.SelectAll();
            return;
        }
        if(item is {Action:HudAction.LeftStick} || LogicMode && item != null) return;
        if(item!=null)
        {
            item.HasScript=true;
            Layout.Interactive=true;
        }
        try { ValidateLayout(); }
        catch(InvalidDataException ex) { Help(ex.Message); return; }
        saved=true;
        ScriptItemId=item?.Id;
        DialogResult=true;
        if(IsVisible)
        {
            saved=false;
            if(item!=null) Record();
        }
    }

    // Exercised by the integrated project creation smoke.
    internal void SmokeAddAndEdit()
    {
        int count=Layout.Items.Count;
        Add(HudKind.Button,new Point(440,202));
        var id=selected?.Id;
        if(!Undo.IsEnabled || Layout.Items.Count!=count+1)
            throw new InvalidOperationException("The new button did not enter the undo history.");
        Undo.RaiseEvent(new RoutedEventArgs(ButtonBase.ClickEvent));
        if(Layout.Items.Count!=count || !Redo.IsEnabled)
            throw new InvalidOperationException("Undo did not remove the new button.");
        Redo.RaiseEvent(new RoutedEventArgs(ButtonBase.ClickEvent));
        ActionList.SelectedIndex=Array.IndexOf(Enum.GetValues<HudAction>(),HudAction.Next);
        if(selected is not {Kind:HudKind.Button,Action:HudAction.Next,HasScript:false} item || item.Id!=id)
            throw new InvalidOperationException("The new button lost its selection or action.");
        var menu=BuildMenu(item);
        if(menu.Items[0] is not MenuItem {IsEnabled:true} add ||
            !Equals(add.Header,T("Add C++ handler","C++-functie toevoegen")+" · "+ActionName(item.Action)))
            throw new InvalidOperationException("The context menu did not offer the selected action.");
        add.RaiseEvent(new RoutedEventArgs(MenuItem.ClickEvent));
    }

    private void ShowMenu(HudItem item) => BuildMenu(item).IsOpen=true;

    private ContextMenu BuildMenu(HudItem item)
    {
        var menu=new ContextMenu { Placement=PlacementMode.MousePoint,PlacementTarget=Stage };
        void Option(string title, string glyph, Action perform, bool enabled=true, string shortcut="")
        {
            var command=new MenuItem{Header=title,Icon=ToolGlyph(glyph),IsEnabled=enabled,InputGestureText=shortcut,
                Style=(Style)FindResource("ContextMenuItem")};
            command.Click+=(_,_)=>perform();
            menu.Items.Add(command);
        }
        if(!LogicMode)
        {
            Option((item.HasScript?T("Edit C++ handler","C++-functie bewerken"):T("Add C++ handler","C++-functie toevoegen"))
                +" · "+ActionName(item.Action),"CodeIcon",()=>Accept(item),item.Action!=HudAction.LeftStick);
            if(item.HasScript) Option(T("Detach event","Actie loskoppelen"),"EventTool",()=>{item.HasScript=false; Record();});
            menu.Items.Add(new Separator());
        }
        Option(T("Duplicate","Dupliceren"),"CopyIcon",Duplicate,Copy.IsEnabled,"Ctrl+D");
        Option(T("Move forward","Naar voren"),"UpLayer",()=>Reorder(1),Up.IsEnabled);
        Option(T("Move backward","Naar achteren"),"DownLayer",()=>Reorder(-1),Down.IsEnabled);
        menu.Items.Add(new Separator());
        Option(T("Delete","Verwijderen"),"TrashTool",Remove,true,"Del");
        return menu;
    }

    private void KeyPressed(object sender,KeyEventArgs e)
    {
        if(e.Handled || Keyboard.FocusedElement is ComboBox {IsDropDownOpen:true}) return;
        var ctrl=Keyboard.Modifiers.HasFlag(ModifierKeys.Control);
        if(Keyboard.FocusedElement is TextBox field)
        {
            if (field == LabelText && ctrl && e.Key is Key.Z or Key.Y && LabelText.Text == selected?.Text &&
                !(e.Key == Key.Z ? field.CanUndo : field.CanRedo))
            {
                Restore(revision + (e.Key == Key.Z ? -1 : 1));
                e.Handled = true;
                return;
            }
            if(e.Key==Key.Escape)
            {
                RefreshAll();
                Stage.Focus();
                e.Handled=true;
            }
            else if(e.Key==Key.Enter || ctrl && e.Key==Key.S) { Stage.Focus(); e.Handled=true; }
            if(!(ctrl && e.Key==Key.S)) return;
        }
        if(gesture!=null)
        {
            if(e.Key==Key.Escape) { EndGesture(true); e.Handled=true; }
            return;
        }
        if(ctrl && e.Key==Key.Z) Restore(revision-1);
        else if(ctrl && e.Key==Key.Y) Restore(revision+1);
        else if(ctrl && e.Key==Key.D) Duplicate();
        else if(ctrl && e.Key==Key.S) Accept(null);
        else if(ctrl && e.Key==Key.D0) SetZoom(0);
        else if(e.Key==Key.Delete) Remove();
        else if(e.Key==Key.Escape) Select(null);
        else if(Keyboard.FocusedElement==Stage && selected!=null && e.Key is Key.Left or Key.Up or Key.Down or Key.Right)
        {
            var step=Keyboard.Modifiers.HasFlag(ModifierKeys.Shift)?8:1;
            var dx=e.Key==Key.Left?-step:e.Key==Key.Right?step:0;
            var dy=e.Key==Key.Up?-step:e.Key==Key.Down?step:0;
            selected.X=Math.Clamp(selected.X+dx,0,640-selected.Width);
            selected.Y=Math.Clamp(selected.Y+dy,0,448-selected.Height);
            Record();
        }
        else return;
        e.Handled=true;
    }
}
