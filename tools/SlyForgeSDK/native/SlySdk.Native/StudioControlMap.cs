using System.Globalization;
using System.Text.Json;
using System.Windows;
using System.Windows.Automation;
using System.Windows.Controls;
using System.Windows.Controls.Primitives;
using System.Windows.Documents;
using System.Windows.Input;
using System.Windows.Media;

namespace SlySdk.Native;

// Only materialized controls in the current Studio workspace participate.
// A token is a capability for one specific control in a single review, never a selector.
internal sealed class StudioControlMap
{
    internal sealed record Entry(string Id, string Kind, string Label, Control View, object? Binding,
        object? State, int Count, bool Enabled);
    private readonly Window scope;
    private readonly List<Entry> items = [];
    internal StudioControlMap(Window scope)
    {
        this.scope=scope;
        Visit(scope);
    }
    private static bool Private(string name) =>
        new[]{"password","secret","apikey","token","path","folder","credential","location","directory",
            "sourcecode","codeeditor","filename","permission","grant","account","assistant","browser"}
            .Any(s=>name.Contains(s,StringComparison.OrdinalIgnoreCase));
    private void Visit(DependencyObject current)
    {
        if (items.Count>=4096 || current is UIElement { IsVisible:false } or PasswordBox or WebBrowser or ScrollBar
            or System.Windows.Interop.HwndHost or System.Windows.Controls.RichTextBox) return;
        if (current is Control c && c.TemplatedParent is not (ButtonBase or ComboBox or TextBox or Slider or ScrollViewer))
        {
            string? kind=c switch {
                ToggleButton => "toggle", Button => "press",
                TextBox {IsReadOnly:false} box when !box.AcceptsReturn && !string.IsNullOrEmpty(c.Name) => "text",
                Slider => "slider", ComboBox or ListBox or TabControl => "select", _ => null
            };
            if (kind!=null)
            {
                string key=c.Name;
                if (key.Length==0) key=AutomationProperties.GetAutomationId(c) ?? "";
                if (key.Length==0 && c.Tag is string tag) key=tag;
                if (key.Length==0 && c is ButtonBase { Content:string caption }) key=caption;
                if (key.Length==0 && c is ButtonBase) key=AutomationProperties.GetName(c) ?? "";
                // Do not export arbitrary text, data-bound names, project paths or textbox values.
                if (key.Length is >0 and <=72 && !Private(key) && !key.Any(ch=>char.IsControl(ch) ||
                    ch is '\\' or '/' or ':' or '@' || CharUnicodeInfo.GetUnicodeCategory(ch)==UnicodeCategory.Format)
                    && (c.Name.Length!=0 || c.DataContext==null || c.DataContext is Window || c.Tag is string))
                {
                    int count=c is Selector pick ? pick.Items.Count : 0;
                    items.Add(new("c"+(items.Count+1),kind,key,c,c.DataContext,Read(c),count,c.IsEnabled));
                }
                if (c is not TabControl and not ListBox) return;
            }
        }
        if (current is not (Visual or System.Windows.Media.Media3D.Visual3D)) return;
        for(int i=0;i<VisualTreeHelper.GetChildrenCount(current);i++)
            Visit(VisualTreeHelper.GetChild(current,i));
    }
    private static object? Read(Control c) => c switch {
        ToggleButton toggle=>toggle.IsChecked, TextBox field=>field.Text,
        Slider meter=>meter.Value, Selector selector=>selector.SelectedIndex, _=>null
    };

    internal object List(string query="",int offset=0,int limit=80)
    {
        var found=items.Where(e=>e.Label.Contains(query,StringComparison.OrdinalIgnoreCase)).ToArray();
        return new { editor=scope.GetType().Name, total=found.Length,offset,
            next=offset+limit<found.Length ? offset+limit : (int?)null,
            controls=found.Skip(offset).Take(limit).Select(e=>new {id=e.Id,kind=e.Kind,name=e.Label,
                enabled=e.Enabled, value=e.Kind is "text" ? null : e.State,
                count=e.Kind=="select" ? e.Count : (int?)null,
                range=e.View is Slider s ? new[]{s.Minimum,s.Maximum} : null}) };
    }

    internal (Control View,string Label,Action Apply) Prepare(JsonElement step)
    {
        string? id=step.GetProperty("id").GetString();
        var e=items.FirstOrDefault(x=>x.Id==id && x.Enabled) ?? throw new JsonException();
        var c=e.View;
        var op=step.GetProperty("op").GetString();
        bool press=op=="ui.press";
        if (!StudioMcpWire.Only(step,press ? ["op","id"] : ["op","id","value"])) throw new JsonException();
        var v=press ? default : step.GetProperty("value");
        var selected=c is Selector selector && op=="ui.select" && v.TryGetInt32(out int n) &&
            n>=0 && n<e.Count ? selector.Items[n] : null;
        Action apply=(op,c) switch {
            ("ui.press", Button button)=>()=>Invoke(button),
            ("ui.set",ToggleButton toggle) when v.ValueKind is JsonValueKind.True or JsonValueKind.False =>
                ()=> { if (toggle.IsChecked!=v.GetBoolean()) { toggle.SetCurrentValue(ToggleButton.IsCheckedProperty,(bool?)v.GetBoolean()); Invoke(toggle); } },
            ("ui.set",Slider s) when v.TryGetDouble(out var x) && x>=s.Minimum && x<=s.Maximum =>
                ()=>s.SetCurrentValue(RangeBase.ValueProperty,x),
            ("ui.set",TextBox box) when v.GetString() is {Length:<=180} text && !text.Any(char.IsControl) &&
                !text.Contains('\\') && !text.Contains("://") && (box.MaxLength==0 || text.Length<=box.MaxLength) =>
                ()=> { box.SetCurrentValue(TextBox.TextProperty,text);
                    box.GetBindingExpression(TextBox.TextProperty)?.UpdateSource();
                    if (Validation.GetHasError(box)) throw new InvalidOperationException();
                    Keyboard.ClearFocus(); box.MoveFocus(new TraversalRequest(FocusNavigationDirection.Next)); },
            ("ui.select",Selector list) when selected!=null => ()=> {
                var index=v.GetInt32();
                if (list.Items.Count!=e.Count || !Equals(list.Items[index],selected) ||
                    list.ItemContainerGenerator.ContainerFromIndex(index) is UIElement {IsEnabled:false})
                    throw new InvalidOperationException();
                list.SetCurrentValue(Selector.SelectedIndexProperty,index);
                if (list is ListBox lb) lb.ScrollIntoView(selected);
            },
            _=>throw new JsonException()
        };
        return (c,e.Label+(press?"":" → "+v.ToString()),()=>{
            if (Window.GetWindow(c)!=scope || !c.IsVisible || !c.IsEnabled ||
                !ReferenceEquals(e.Binding,c.DataContext) || !Equals(e.State,Read(c))) throw new InvalidOperationException();
            apply();
        });
    }

    private static void Invoke(ButtonBase button)
    {
        var command=button.Command;
        var parameter=button.CommandParameter;
        var target=button.CommandTarget ?? button;
        button.RaiseEvent(new RoutedEventArgs(ButtonBase.ClickEvent,button));
        if (command is RoutedCommand routed && routed.CanExecute(parameter,target)) routed.Execute(parameter,target);
        else if (command!=null && command is not RoutedCommand && command.CanExecute(parameter)) command.Execute(parameter);
    }
}

internal sealed class StudioFocusRing(UIElement view) : Adorner(view),IDisposable
{
    private readonly AdornerLayer? layer=AdornerLayer.GetAdornerLayer(view);
    internal void Highlight()
    {
        IsHitTestVisible=false;
        layer?.Add(this);
    }
    protected override void OnRender(DrawingContext dc)
    {
        var pen=new Pen(new SolidColorBrush(Color.FromRgb(255,200,94)),2);
        dc.DrawRoundedRectangle(null,pen,new Rect(0,0,AdornedElement.RenderSize.Width,AdornedElement.RenderSize.Height),4,4);
    }
    public void Dispose()=>layer?.Remove(this);
}
