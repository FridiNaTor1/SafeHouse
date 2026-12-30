using System.Windows;
using System.Windows.Automation;
using System.Windows.Controls;
using System.Windows.Input;
using System.Windows.Media;

namespace SlySdk.Native;

internal sealed partial class StudioAssistant
{
    private Rect chatRect;
    private WindowState chatState;
    private bool compact;
    private bool followAutomatically;
    private void InitCompact()
    {
        CollapseChat.ToolTip=T("Compacte weergave","Compact view");
        AutomationProperties.SetName(CollapseChat,CollapseChat.ToolTip.ToString());
        ExpandChat.Content=T("Chat openen","Open chat");
        MiniStop.Content=T("Stoppen","Stop");
        MiniPause.Content=T("Pauzeren","Pause");
        AutoCompact.Content=T("Compact volgen","Follow in mini view");
        AutoCompact.ToolTip=T("Volg actieve stappen boven de editor.",
            "Keep the active step visible over the editor.");
        PreviousChat.Header=T("Eerdere berichten","Earlier messages");
    }
    private void RememberChat()
    {
        ChatHistory.Children.Clear();
        var exchanges=conversation.Take(displayed==null ? conversation.Count : Math.Max(0,conversation.Count-1));
        foreach (var pair in exchanges)
        {
            ChatHistory.Children.Add(new TextBlock{Text=pair.Request,TextWrapping=TextWrapping.Wrap,
                Margin=new Thickness(0,7,0,2),FontWeight=FontWeights.SemiBold});
            ChatHistory.Children.Add(new TextBlock{Text=pair.Reply,TextWrapping=TextWrapping.Wrap,
                Margin=new Thickness(0,2,0,6),Foreground=(Brush)FindResource("Muted")});
        }
        PreviousChat.Visibility=V(ChatTab.IsChecked==true && ChatHistory.Children.Count>0);
    }
    private void MoveOverlay(object sender,MouseButtonEventArgs e)
    {
        if(e.ButtonState==MouseButtonState.Pressed && !e.Handled && e.ChangedButton==MouseButton.Left)
            DragMove();
    }
    private void ToggleCompact(object sender,RoutedEventArgs args)
    {
        followAutomatically=false;
        SetCompact(!compact);
    }
    private void SetCompact(bool next)
    {
        if(next==compact || closed) return;
        compact=next;
        if(next)
        {
            chatState=WindowState;
            WindowState=WindowState.Normal;
            chatRect=new Rect(Left,Top,Width,Height);
            FullPanel.Visibility=Visibility.Collapsed;
            CompactPanel.Visibility=Visibility.Visible;
            MinHeight=82;
            SizeToContent=SizeToContent.Height;
            Width=Math.Min(MaxWidth,374);
            MiniState();
            UpdateLayout();
            PlaceMini(null,true);
        }
        else
        {
            SizeToContent=SizeToContent.Manual;
            CompactPanel.Visibility=Visibility.Collapsed;
            FullPanel.Visibility=Visibility.Visible;
            MinHeight=414;
            Left=chatRect.Left;
            Top=chatRect.Top;
            Width=chatRect.Width;
            Height=chatRect.Height;
            WindowState=chatState==WindowState.Maximized?chatState:WindowState.Normal;
        }
    }

    private static Rect WorkBounds(Window w)
    {
        var handle=new System.Windows.Interop.WindowInteropHelper(w).Handle;
        return MainWindow.AssistantWorkArea(w,handle);
    }
    private void PlaceMini(FrameworkElement? target,bool first=false)
    {
        if(!compact || !IsVisible || !host.AssistantScope.IsVisible) return;
        Window view=host.AssistantScope;
        var area=WorkBounds(view);
        var dpi=VisualTreeHelper.GetDpi(view);
        Rect Bounds(FrameworkElement box)
        {
            var p=box.PointToScreen(new Point(0,0));
            return new Rect(p.X/dpi.DpiScaleX,p.Y/dpi.DpiScaleY,box.ActualWidth,box.ActualHeight);
        }
        var viewport=Rect.Intersect(Bounds(view),area);
        if(viewport.IsEmpty || viewport.Width<Width+24 || viewport.Height<ActualHeight+24) viewport=area;
        var card=Bounds(this);
        if(first)
        {
            Left=viewport.Right-Width-12;
            Top=Math.Max(viewport.Top+10,viewport.Bottom-ActualHeight-16);
        }
        if(target is not {IsVisible:true} || PresentationSource.FromVisual(target)==null) return;
        var control=Bounds(target);
        control.Inflate(14,14);
        if(!card.IntersectsWith(control)) return;
        foreach(double y in new[]{viewport.Bottom-ActualHeight-16,viewport.Top+12})
            foreach(double x in new[]{viewport.Right-Width-12,viewport.Left+12})
            {
                var place=new Rect(x,y,Width,ActualHeight);
                if(place.IntersectsWith(control) || !area.Contains(place)) continue;
                Left=x; Top=y;
                return;
            }
    }
    private void MiniState()
    {
        MiniStop.Visibility=V(Busy);
        MiniPause.Visibility=V(walking);
        MiniPause.Content=PauseSteps.Content;
        int n=displayed?.Steps.Count ?? 0;
        MiniTitle.Text=walking ? (paused ? T("Gepauzeerd","Paused") : host.AssistantScope.GetType().Name.Replace("Window","").Replace("Studio"," Studio").Trim() switch {
            "Main" or ""=>"SlyForge Studio", var name=>name }) : T("AI-assistent","AI assistant");
        MiniCount.Text=walking ? $"{Math.Min(completed+1,n)} / {n}" : "";
        ProgressScale.ScaleX=walking && n>0 ? (double)completed/n : 0;
        string text=walking && displayed!=null && completed<n ? displayed.Steps[completed].Review :
            Reviewing ? T("Bekijk het voorstel in de chat.","Review the proposal in chat.") :
            Notice.Text.Length>0 ? Notice.Text : ProjectLabel.Text;
        MiniStep.ToolTip=text;
        text=text.Replace('\r',' ').Replace('\n',' ').Trim();
        MiniStep.Text=text.Length>100 ? text[..97]+"…" : text;
        Title=compact?"SlyForge Studio":T("AI-assistent • SlyForge Studio","AI assistant • SlyForge Studio");
    }
}
public partial class MainWindow
{
    internal static Rect AssistantWorkArea(Window view,IntPtr handle)
    {
        var monitor=new MonitorInfo { Size=System.Runtime.InteropServices.Marshal.SizeOf<MonitorInfo>() };
        if(handle==IntPtr.Zero || !GetMonitorInfo(MonitorFromWindow(handle,2),ref monitor)) return SystemParameters.WorkArea;
        var dpi=VisualTreeHelper.GetDpi(view);
        return new Rect(monitor.WorkLeft/dpi.DpiScaleX,monitor.WorkTop/dpi.DpiScaleY,
            (monitor.WorkRight-monitor.WorkLeft)/dpi.DpiScaleX,(monitor.WorkBottom-monitor.WorkTop)/dpi.DpiScaleY);
    }
}
