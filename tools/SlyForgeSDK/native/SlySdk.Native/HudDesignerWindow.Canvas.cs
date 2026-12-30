using System.Windows;
using System.Windows.Controls;
using System.Windows.Input;
using System.Windows.Media;
using System.Windows.Shapes;

namespace SlySdk.Native;

public partial class HudDesignerWindow
{
    private double scale = 1, zoom;
    private readonly record struct Edge(int X,int Y);
    private sealed record Drag(HudItem Original,Point Start,Edge Edge);
    private Drag? gesture;
    private static readonly Edge[] Handles=[new(-1,-1),new(1,-1),new(1,1),new(-1,1),new(0,-1),new(1,0),new(0,1),new(-1,0)];
    private static Brush Paint(uint rgba)
    {
        var ink=new SolidColorBrush(Color.FromArgb((byte)rgba,(byte)(rgba>>24),(byte)(rgba>>16),(byte)(rgba>>8)));
        ink.Freeze();
        return ink;
    }

    private void WindowSizeChanged(object sender, SizeChangedEventArgs e)
    {
        if(PaletteColumn==null) return;
        bool compact=ActualWidth<990;
        PaletteColumn.Width=new GridLength(compact?154:188);
        DetailsColumn.Width=new GridLength(compact?215:244);
        CanvasSize.Visibility=VisibleIf(!compact);
        PreviewPad.Visibility=VisibleIf(ActualWidth>=990);
        if(compact) CursorReadout.Text="";
    }
    private void WorkspaceChanged(object sender, SizeChangedEventArgs e) => UpdateZoom();
    private void UpdateZoom()
    {
        if(Workspace.ActualWidth<32 || Workspace.ActualHeight<32) return;
        var fit=Math.Min((Workspace.ActualWidth-26)/640,(Workspace.ActualHeight-26)/448);
        scale=zoom==0?fit:zoom;
        Frame.Width=640*scale+2;
        Frame.Height=448*scale+2;
        Fit.Content=zoom==0?T("Fit","Pas in"):scale.ToString("P0");
        ZoomIn.IsEnabled=scale<3;
        ZoomOut.IsEnabled=scale>.35;
        PaintStage();
    }

    private void SetZoom(double target)
    {
        zoom=target==0 ? 0 : Math.Clamp(target,.35,3);
        UpdateZoom();
    }
    private void ZoomOutClick(object sender,RoutedEventArgs e) => SetZoom(scale/1.2);
    private void ZoomInClick(object sender,RoutedEventArgs e) => SetZoom(scale*1.2);
    private void FitClick(object sender,RoutedEventArgs e) => SetZoom(0);
    private void CanvasZoom(object sender,MouseWheelEventArgs e)
    {
        if(!Keyboard.Modifiers.HasFlag(ModifierKeys.Control)) return;
        e.Handled=true;
        var p=e.GetPosition(Stage);
        var origin=e.GetPosition(Workspace);
        SetZoom(e.Delta>0?scale*1.2:scale/1.2);
        Workspace.UpdateLayout();
        Workspace.ScrollToHorizontalOffset(11+p.X*scale-origin.X);
        Workspace.ScrollToVerticalOffset(11+p.Y*scale-origin.Y);
    }
    private void PadChanged(object sender,SelectionChangedEventArgs e)
    {
        if(IsLoaded) PaintStage();
    }

    private void RefreshGrid(object sender,RoutedEventArgs e) => PaintStage();

    private void PaintStage()
    {
        Stage.Children.Clear();
        void Place(FrameworkElement element,double x,double y,double w,double h)
        {
            Canvas.SetLeft(element,x);
            Canvas.SetTop(element,y);
            element.Width=w;
            element.Height=h;
            element.IsHitTestVisible=false;
            Stage.Children.Add(element);
        }
        var pixel=1/Math.Max(.35,scale);
        if(GridLines.IsChecked==true)
        {
            var minor=Paint(0xc5caec13);
            var centre=Paint(0xb7b8fa36);
            for(int x=32;x<640;x+=32) Place(new Rectangle{Fill=x==320?centre:minor},x,0,pixel,448);
            for(int y=32;y<448;y+=32) Place(new Rectangle{Fill=y==224?centre:minor},0,y,640,pixel);
        }
        foreach(var item in Layout.Items)
        {
            var ink=Paint(item.Color);
            switch(item.Kind)
            {
                case HudKind.Rectangle:
                case HudKind.Bar:
                    var width=item.Kind==HudKind.Bar?item.Width*item.Value/100d:item.Width;
                    Place(new Rectangle{ Fill=ink },item.X,item.Y,width,item.Height);
                    break;
                case HudKind.Label:
                    var text=new TextBlock{Text=HudLayout.PreviewLabel(item.Text),Foreground=ink,FontSize=item.Height*.9,FontWeight=FontWeights.SemiBold};
                    var line=new Viewbox {Child=text,Stretch=Stretch.Uniform,StretchDirection=StretchDirection.DownOnly,
                        HorizontalAlignment=HorizontalAlignment.Left, VerticalAlignment=VerticalAlignment.Center};
                    Place(new Border{Child=line},item.X,item.Y,item.Width,item.Height);
                    break;
                case HudKind.Button:
                    string[] family=PreviewPad.SelectedIndex switch
                    {
                        1=>["×","○","L1","R1","L3"],
                        2=>["B","A","L","R","LS"],
                        _=>["A","B","LB","RB","LS"]
                    };
                    var label=family[(int)item.Action];
                    var key=new TextBlock{Text=label,Foreground=ink,FontSize=11,FontWeight=FontWeights.Bold,
                        VerticalAlignment=VerticalAlignment.Center,HorizontalAlignment=HorizontalAlignment.Center};
                    Place(new Border{Child=key,BorderBrush=ink,BorderThickness=new Thickness(1),CornerRadius=new CornerRadius(4),
                        Background=Paint(0x181531ff)},item.X+5,item.Y+1,26,18);
                    break;
            }
        }
        if(selected is not {} active)
        {
            SelectionInfo.Text=T("Select an element","Selecteer een element");
            return;
        }
        SelectionInfo.Text=$"{active.Id}   ·   {active.X}, {active.Y}   ·   {active.Width} × {active.Height} px";
        SelectionInfo.ToolTip=SelectionInfo.Text;
        var stroke=Paint(0xbca3ffff);
        Place(new Rectangle{Stroke=stroke,StrokeThickness=1.4*pixel},active.X-pixel,active.Y-pixel,active.Width+2*pixel,active.Height+2*pixel);
        if(active.Kind==HudKind.Button) return;
        var side=7*pixel;
        foreach(var edge in Handles)
        {
            if(!HasHandle(active,edge)) continue;
            Point point=HandlePoint(active,edge);
            Place(new Rectangle{Stroke=Ink("Selected"),Fill=Brushes.White,StrokeThickness=pixel},
                point.X-side/2,point.Y-side/2,side,side);
        }
    }

    private static Rect Bounds(HudItem item) => new(item.X,item.Y,item.Width,item.Height);
    private HudItem? At(Point point) => Layout.Items.LastOrDefault(item=>Bounds(item).Contains(point));
    private static Point HandlePoint(HudItem item,Edge edge) =>
        new(item.X+item.Width*(edge.X+1)*.5,item.Y+item.Height*(edge.Y+1)*.5);
    private bool HasHandle(HudItem item,Edge edge) =>
        (edge.X!=0 || item.Width*scale>=30) && (edge.Y!=0 || item.Height*scale>=30);
    private Edge FindEdge(Point point)
    {
        if(selected is not {Kind:not HudKind.Button} item) return default;
        double closest=6;
        Edge result=default;
        foreach(var edge in Handles)
        {
            var distance=(point-HandlePoint(item,edge)).Length*scale;
            if(HasHandle(item,edge) && distance<closest) { closest=distance; result=edge; }
        }
        return result;
    }

    private void PointerDown(object sender,MouseButtonEventArgs e)
    {
        Stage.Focus();
        var point=e.GetPosition(Stage);
        var edge=FindEdge(point);
        if(edge==default) Select(At(point));
        if(selected==null) return;
        gesture=new(selected.Clone(),point,edge);
        Stage.CaptureMouse();
        e.Handled=true;
    }

    private int Snapped(double n)
    {
        int step=Snap.IsChecked==true && !Keyboard.Modifiers.HasFlag(ModifierKeys.Alt)?4:1;
        return (int)Math.Round(n/step)*step;
    }

    private void PointerMove(object sender,MouseEventArgs e)
    {
        var point=e.GetPosition(Stage);
        if(ActualWidth>=990) CursorReadout.Text=$"X {point.X:F0}   Y {point.Y:F0}";
        if(gesture==null)
        {
            Stage.Cursor=FindEdge(point) switch {
                (0,0)=>At(point)!=null?Cursors.SizeAll:Cursors.Arrow, (0,_)=>Cursors.SizeNS, (_,0)=>Cursors.SizeWE,
                (1,1) or (-1,-1)=>Cursors.SizeNWSE,_=>Cursors.SizeNESW};
            return;
        }
        Resize(point);
    }

    private void Resize(Point point)
    {
        if(gesture is not {} drag || selected is not {} item) return;
        var o=drag.Original;
        var delta=point-drag.Start;
        if(drag.Edge==default)
        {
            item.X=Math.Clamp(o.X+Snapped(delta.X),0,640-o.Width);
            item.Y=Math.Clamp(o.Y+Snapped(delta.Y),0,448-o.Height);
        }
        else
        {
            int minH=o.Kind==HudKind.Label?8:1, maxH=o.Kind==HudKind.Label?32:448;
            if(drag.Edge.X>0) item.Width=Math.Clamp(o.Width+Snapped(delta.X),1,640-o.X);
            if(drag.Edge.X<0)
            {
                item.X=Math.Clamp(o.X+Snapped(delta.X),0,o.X+o.Width-1);
                item.Width=o.Width+o.X-item.X;
            }
            if(drag.Edge.Y>0) item.Height=Math.Clamp(o.Height+Snapped(delta.Y),minH,Math.Min(448-o.Y,maxH));
            if(drag.Edge.Y<0)
            {
                item.Y=Math.Clamp(o.Y+Snapped(delta.Y),Math.Max(0,o.Y+o.Height-maxH),o.Y+o.Height-minH);
                item.Height=o.Height+o.Y-item.Y;
            }
        }
        RefreshValues();
        PaintStage();
    }
    private void PointerUp(object sender,MouseButtonEventArgs e)
    {
        if(gesture==null) return;
        Resize(e.GetPosition(Stage));
        EndGesture(false);
    }
    private void EndGesture(bool cancel)
    {
        if(gesture==null) return;
        gesture=null;
        if(Stage.IsMouseCaptured) Stage.ReleaseMouseCapture();
        if(cancel) Restore(revision); else Record();
    }
    private void LostCapture(object sender,MouseEventArgs e) => EndGesture(true);
    private void LeaveCanvas(object sender,MouseEventArgs e) => CursorReadout.Text="";
    private void OpenCommands(object sender,MouseButtonEventArgs e)
    {
        if(gesture!=null) {EndGesture(true); return;}
        Stage.Focus();
        var item=At(e.GetPosition(Stage));
        Select(item);
        if(item!=null) ShowMenu(item);
        e.Handled=true;
    }

    private void DraggingTool(object sender,DragEventArgs e)
    {
        e.Effects=Palette.IsEnabled && e.Data.GetDataPresent(PaletteFormat,false) ? DragDropEffects.Copy : DragDropEffects.None;
        e.Handled=true;
    }
    private void DropTool(object sender,DragEventArgs e)
    {
        if(e.Data.GetData(PaletteFormat,false) is string name && Enum.TryParse<HudKind>(name,out var kind) && Enum.IsDefined(kind))
            Add(kind,e.GetPosition(Stage));
        e.Handled=true;
    }
}
