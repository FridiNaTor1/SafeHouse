using System.Windows;
using System.Windows.Automation;
using System.Windows.Controls;
using System.Windows.Input;
using System.Windows.Media;
using System.Windows.Shapes;

namespace SlySdk.Native;

internal sealed partial class LevelDesignWindow
{
    private enum StrokeKind { Free, Line, Rectangle }
    private StrokeKind shape;
    private LevelCell shapeEnd;
    private Shape? shapePreview;
    private int zoom = 1;

    private void MarkTool(Button button,bool selected)
    {
        button.ContentTemplate = (DataTemplate)FindResource("ToolCaption");
        button.SetResourceReference(BackgroundProperty,selected ? "Warning" : "Raised");
        button.SetResourceReference(BorderBrushProperty,selected ? "Warning" : "Line");
        button.SetResourceReference(ForegroundProperty,selected ? "WindowBackground" : "Text");
        button.FontWeight = selected ? FontWeights.SemiBold : FontWeights.Normal;
    }

    private void InitMapTools()
    {
        GenerateMap.Click += (_,_) =>
        {
            EndStroke();
            var dialog = new LevelDesignPicker(this,dutch,replace:true);
            if (dialog.ShowDialog() != true) return;
            Change(() => design = dialog.ChosenDesign);
            SelectTool(Tool.Land);
            SetZoom(1);
            Status(T("Kaart vervangen. Ctrl+Z herstelt het vorige ontwerp.",
                "Map replaced. Ctrl+Z restores the previous design."));
        };
        BrushShape.ItemsSource = new[] { T("Vrij tekenen","Freehand"), T("Rechte lijn","Straight line"),
            T("Gevulde rechthoek","Filled rectangle") };
        BrushShape.SelectedIndex = 0;
        AutomationProperties.SetName(BrushShape,T("Penseelvorm","Brush shape"));
        BrushShape.SelectionChanged += (_,_) =>
        {
            EndStroke();
            bool box = BrushShape.SelectedIndex == (int)StrokeKind.Rectangle;
            BrushRadius.Visibility = BrushLabel.Visibility = box ? Visibility.Collapsed : Visibility.Visible;
            Status(box ? T("Sleep van de ene hoek naar de andere. Esc annuleert.",
                "Drag between opposite corners. Esc cancels.") :
                T("Sleep om te tekenen. Esc annuleert de streek.","Drag to draw. Esc cancels the stroke."));
        };
        ShowAccess.Content = T("Bereik","Access");
        ShowAccess.ToolTip = T("Oranje vakken hebben geen wandelpad vanaf het startpunt. Verbind ze met land.",
            "Orange tiles have no walking path from the spawn point. Connect them with land.");
        ShowAccess.Click += (_,_) => { DrawMap(); Status(ShowAccess.IsChecked == true ? ReachLabel.Text : ToolHint.Text); };
        ZoomIn.ToolTip = T("Inzoomen (Ctrl + muiswiel)","Zoom in (Ctrl + wheel)");
        ZoomOut.ToolTip = T("Uitzoomen (Ctrl + muiswiel)","Zoom out (Ctrl + wheel)");
        ZoomFit.ToolTip = T("Hele kaart tonen","Fit entire map");
        ZoomIn.Click += (_,_) => SetZoom(zoom+1);
        ZoomOut.Click += (_,_) => SetZoom(zoom-1);
        ZoomFit.Click += (_,_) => SetZoom(1);
        InspectorScroll.SizeChanged += (_,_) =>
        {
            bool compact = InspectorScroll.ActualHeight < 405;
            GuardHint.Visibility = npcHint.Visibility = compact ? Visibility.Collapsed : Visibility.Visible;
            npcBehavior.Visibility = compact ? Visibility.Collapsed : Visibility.Visible;
        };
        MapScroll.SizeChanged += (_,_) => SetZoom(zoom);
        MapScroll.PreviewMouseWheel += (_,e) =>
        {
            if (Keyboard.Modifiers != ModifierKeys.Control) return;
            e.Handled = true;
            SetZoom(zoom+Math.Sign(e.Delta),e.GetPosition(MapScroll));
        };
    }

    private void SetZoom(int value,Point? pointer = null)
    {
        if (MapScroll.ActualWidth <= 0 || MapScroll.ActualHeight <= 0 || stroke != null) return;
        var anchor = pointer ?? new Point(MapScroll.ViewportWidth/2,MapScroll.ViewportHeight/2);
        var relative = MapScroll.TranslatePoint(anchor,board);
        zoom = Math.Clamp(value,1,6);
        MapScale.Width = MapScale.Height = Math.Max(1,Math.Floor(Math.Min(MapScroll.ActualWidth,MapScroll.ActualHeight))-2)*zoom;
        ZoomFit.Content = zoom == 1 ? T("Passend","Fit") : $"{zoom}×";
        ZoomIn.IsEnabled = zoom < 6;
        ZoomOut.IsEnabled = zoom > 1;
        if (zoom == 1) return;
        // Settle the two scroll bars before mapping the cursor back to the board.
        MapScroll.UpdateLayout();
        MapScroll.ScrollToHorizontalOffset(relative.X/board.Width*MapScale.Width-anchor.X);
        MapScroll.ScrollToVerticalOffset(relative.Y/board.Height*MapScale.Height-anchor.Y);
    }

    private void UpdateReachability()
    {
        ShowAccess.IsEnabled = design.Spawn != null;
        ReachLabel.Visibility = design.Spawn == null ? Visibility.Collapsed : Visibility.Visible;
        if (design.Spawn is not { } start) return;
        int[] connected = LevelNpcPaths.Flood(design,start);
        int hidden = design.CountLand()-connected.Count(i => i>=0);
        int guards = design.Npcs.Count(n => connected[n.Y*Size+n.X] < 0);
        ReachLabel.SetResourceReference(TextBlock.ForegroundProperty,hidden == 0 ? "Good" : "Warning");
        ReachLabel.Text = hidden == 0 ? T("Alle paden zijn bereikbaar.","All paths are connected.") :
            T($"Geen wandelpad naar {hidden} vakken en {guards} bewakers. Zet Bereik aan om ze te zien.",
                $"No walking path to {hidden} tiles and {guards} guards. Turn on Access to locate them.");
    }

    private void CancelStroke()
    {
        if (stroke == null) return;
        design = LevelDesign.Read(stroke,dutch);
        stroke = null;
        shapePreview = null;
        if (board.IsMouseCaptured) board.ReleaseMouseCapture();
        Redraw();
        Status(T("Streek geannuleerd.","Stroke cancelled."));
    }

    private void PreviewStroke(LevelCell to)
    {
        shapeEnd = to;
        var from = previous;
        bool rectangle = shape == StrokeKind.Rectangle;
        if (shapePreview == null)
        {
            var color = tool == Tool.Land ? Brushes.LightGreen : Brushes.Salmon;
            shapePreview = rectangle ? new Rectangle { Fill=color, Stroke=Brushes.White, StrokeThickness=1 } :
                new Line { Stroke=color, StrokeThickness=CellWidth*(2*(int)BrushRadius.Value+1),
                    StrokeStartLineCap=PenLineCap.Round, StrokeEndLineCap=PenLineCap.Round };
            shapePreview.Opacity = .62;
            shapePreview.IsHitTestVisible = false;
            board.Children.Add(shapePreview);
        }
        int width = Math.Abs(to.X-from.X)+1, height = Math.Abs(to.Y-from.Y)+1;
        if (shapePreview is Line line)
        {
            line.X1 = CellWidth*(from.X+.5);
            line.Y1 = CellWidth*(from.Y+.5);
            line.X2 = CellWidth*(to.X+.5);
            line.Y2 = CellWidth*(to.Y+.5);
            double distance = double.Hypot(to.X-from.X,to.Y-from.Y)*2;
            Status(T($"Lijn  {distance:F1} m   ·   Esc annuleert",$"Line  {distance:F1} m   ·   Esc cancels"));
        }
        else
        {
            Canvas.SetLeft(shapePreview,CellWidth*Math.Min(from.X,to.X));
            Canvas.SetTop(shapePreview,CellWidth*Math.Min(from.Y,to.Y));
            shapePreview.Width = CellWidth*width;
            shapePreview.Height = CellWidth*height;
            Status(T($"Rechthoek  {width*2} × {height*2} m   ·   Esc annuleert",
                $"Rectangle  {width*2} × {height*2} m   ·   Esc cancels"));
        }
    }
}
