using System.Windows;
using System.Windows.Automation;
using System.Windows.Controls;
using System.Windows.Media;

namespace SlySdk.Native;

public partial class ModelBuilderWindow
{
    private void DrawToolIcons()
    {
        // Use the same geometry at every DPI. Keep full tool names for screen readers even when folded.
        var captions = new List<TextBlock>();
        var shapes = new List<TextBlock>();
        void Icon(Button button, string data, bool compact = false, bool iconOnly = false)
        {
            var name = (string)button.Content;
            if (string.IsNullOrEmpty(AutomationProperties.GetName(button))) AutomationProperties.SetName(button, name);
            var row = new StackPanel { Orientation = Orientation.Horizontal };
            row.Children.Add(new System.Windows.Shapes.Path
            {
                Data = Geometry.Parse(data), Stroke = button.Foreground, StrokeThickness = 1.5,
                StrokeLineJoin = PenLineJoin.Round, StrokeStartLineCap = PenLineCap.Round, StrokeEndLineCap = PenLineCap.Round,
                Width = 16, Height = 16, Stretch = Stretch.Uniform, VerticalAlignment = VerticalAlignment.Center
            });
            if (!iconOnly)
            {
                var label = new TextBlock { Text = name.TrimStart('＋',' '), Margin = new Thickness(5,0,0,0), VerticalAlignment = VerticalAlignment.Center };
                row.Children.Add(label);
                if (compact) captions.Add(label);
                else if (button != PartLibrary && button != AddJetpack) shapes.Add(label);
            }
            button.Content = row;
        }
        Icon(MeshPickMode, "M3 2 L18 9 11 11 8 18Z M11 11 L17 17", true);
        Icon(MeshMoveMode, "M10 1 V19 M1 10 H19 M7 4 L10 1 13 4 M7 16 L10 19 13 16 M4 7 L1 10 4 13 M16 7 L19 10 16 13", true);
        Icon(MeshRotateMode, "M17 7 A8 8 0 1 0 17 14 M17 2 V7 H12", true);
        Icon(MeshScaleMode, "M2 12 H8 V18 H2Z M11 2 H18 V9 H11Z M8 12 L11 9 M2 8 V2 H7 M12 18 H18 V13", true);
        Icon(MeshPivotMode, "M16 10 A6 6 0 1 1 4 10 A6 6 0 1 1 16 10 M1 10 H7 M13 10 H19 M10 1 V7 M10 13 V19", true);
        Icon(MeshVertexMode, "M2 6 H8 V12 H2Z M5 6 L14 1 19 4 M8 10 L17 14 M5 12 V19", true);
        Icon(MeshEdgeMode, "M1 14 H6 V19 H1Z M14 1 H19 V6 H14Z M6 14 L14 6", true);
        Icon(MeshFaceMode, "M2 4 L18 1 16 16 4 19Z M5 10 L10 5 M6 15 L15 5 M11 15 L14 12", true);
        void Shape(Button add, Button first, string data)
        {
            first.Content = Geometry.Parse(data);
            first.Tag = add.Tag;
            first.ToolTip = add.ToolTip;
            AutomationProperties.SetName(first, ((string)add.Content).TrimStart('＋', ' '));
            Icon(add, data);
        }
        Shape(AddBox, SelectOrCreatePart, "M10 1 L18 5 18 15 10 19 2 15 2 5Z M2 5 L10 9 18 5 M10 9 V19");
        Shape(AddCylinder, FirstCylinder, "M2 5 A8 3 0 1 1 18 5 A8 3 0 1 1 2 5 V15 A8 3 0 0 0 18 15 V5");
        Shape(AddPlane, FirstPlane, "M1 13 L8 5 19 7 12 15Z");
        Shape(AddWedge, FirstWedge, "M1 14 L12 18 12 5Z M12 5 L18 2 18 14 12 18");
        Icon(AddJetpack, "M1 6 L4 2 7 6 V15 H1Z M13 6 L16 2 19 6 V15 H13Z M7 7 H13 M7 13 H13 M4 17 V20 M16 17 V20");
        Icon(PartLibrary, "M2 2 H8 V8 H2Z M12 2 H18 V8 H12Z M2 12 H8 V18 H2Z M12 12 H18 V18 H12Z");
        Icon(UndoEdit, "M7 2 L1 8 7 14 M1 8 H12 A6 6 0 0 1 18 14 V18", iconOnly:true);
        Icon(RedoEdit, "M13 2 L19 8 13 14 M19 8 H8 A6 6 0 0 0 2 14 V18", iconOnly:true);
        void Adapt()
        {
            // Keep tool names available through tooltips at smaller widths. Do not measure hidden labels to decide visibility.
            var full = MeshTools.ActualWidth >= (english ? 785 : 810) * Math.Max(1, FontSize / 12);
            foreach (var label in captions)
                label.Visibility = full ? Visibility.Visible : Visibility.Collapsed;
        }
        MeshTools.SizeChanged += (_,_) => Adapt();
        SizeChanged += (_,_) =>
        {
            foreach (var label in shapes)
                label.Visibility = ActualWidth >= 1070 * Math.Max(1, FontSize / 12) ? Visibility.Visible : Visibility.Collapsed;
        };
    }
}
