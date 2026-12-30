using System.Globalization;
using System.Windows;
using System.Windows.Automation;
using System.Windows.Controls;
using System.Windows.Input;
using System.Windows.Media;
using System.Windows.Shapes;
using GlyphPath = System.Windows.Shapes.Path;

namespace SlySdk.Native;

internal partial class LogicStudioWindow
{
    // Accent is for text on navy. The darker ramp keeps the white title legible.
    private sealed record CardStyle(Brush Accent, Brush Ramp, Geometry Glyph);

    private static CardStyle MakeCardStyle(string accent, string shade, string glyph)
    {
        var shape = Geometry.Parse(glyph);
        shape.Freeze();
        var ramp = new LinearGradientBrush(((SolidColorBrush)Colour(shade)).Color,
            Color.FromRgb(28, 40, 64), new Point(0,0), new Point(1,0));
        ramp.Freeze();
        return new CardStyle(Colour(accent), ramp, shape);
    }

    private static readonly Dictionary<string,CardStyle> CardStyles = new()
    {
        ["Events"]  = MakeCardStyle("#FF879D", "#9A2848", "M13 2 L4 13 H10 L8 22 L20 9 H13 Z"),
        ["Player"]  = MakeCardStyle("#FFAB81", "#934324", "M12 2 A4 4 0 1 1 12 10 A4 4 0 1 1 12 2 Z M4 22 V19 C4 11 20 11 20 19 V22 Z"),
        ["Triggers"] = MakeCardStyle("#FF9EE4", "#8B3376", "M12 9 A3 3 0 1 1 12 15 A3 3 0 1 1 12 9 M12 15 V23 M7 7 Q2 12 7 17 M17 7 Q22 12 17 17 M4 4 Q-4 12 4 20 M20 4 Q28 12 20 20"),
        ["Flow"]    = MakeCardStyle("#C7ACFF", "#6444A5", "M3 12 H7 C11 12 10 5 15 5 H21 M17 1 L21 5 17 9 M7 12 C11 12 10 19 15 19 H21 M17 15 L21 19 17 23"),
        ["Motion"]  = MakeCardStyle("#8CC5FF", "#225EAB", "M12 2 V22 M2 12 H22 M8 6 L12 2 16 6 M8 18 L12 22 16 18 M6 8 L2 12 6 16 M18 8 L22 12 18 16"),
        ["Scene"]   = MakeCardStyle("#75D9FF", "#185D89", "M12 2 L22 7 V17 L12 22 2 17 V7 Z M2 7 L12 12 22 7 M12 12 V22"),
        ["Input"]   = MakeCardStyle("#FFCA72", "#895314", "M7 6 H17 Q20 6 21 11 L22 17 Q22 22 17 17 L15 15 H9 L7 17 Q2 22 2 17 L3 11 Q4 6 7 6 Z M6 11 H10 M8 9 V13 M15 12 H16 M17 10 H18"),
        ["Logic"]   = MakeCardStyle("#71E1C5", "#14665C", "M3 4 H12 A8 8 0 0 1 12 20 H3 Z M0 8 H3 M0 16 H3 M20 12 H24"),
        ["Compare"] = MakeCardStyle("#76DFDF", "#096772", "M9 5 L2 12 9 19 M15 5 L22 12 15 19"),
        ["Math"]    = MakeCardStyle("#B0E887", "#3B6A32", "M3 6 H11 M7 2 V10 M15 6 H23 M4 15 L10 21 M10 15 L4 21 M15 16 H23 M15 20 H23"),
        ["Memory"]  = MakeCardStyle("#E0A7FF", "#794092", "M3 6 C3 1 21 1 21 6 V18 C21 23 3 23 3 18 Z M3 6 C3 11 21 11 21 6 M3 12 C3 17 21 17 21 12"),
    };

    private Brush GroupBrush(LogicKind kind) => CardStyles[LogicGraph.Group(kind)].Accent;

    private GlyphPath GroupGlyph(LogicKind kind, bool onHeader) => new()
    {
        Data = CardStyles[LogicGraph.Group(kind)].Glyph, Width = 16, Height = 16,
        Stretch = Stretch.Uniform, Stroke = onHeader ? Brushes.White : GroupBrush(kind),
        StrokeThickness = 1.6, StrokeStartLineCap = PenLineCap.Round, StrokeEndLineCap = PenLineCap.Round, StrokeLineJoin = PenLineJoin.Round
    };

    private void PaintSelection(Border body, bool active)
    {
        body.BorderBrush = active ? Ink("Warning") : Ink("Line");
        body.Background = active ? Ink("Raised") : Ink("Panel");
        AutomationProperties.SetItemStatus(body, active ? T("Geselecteerd", "Selected") : "");
    }

    private void SelectCard(LogicNode target)
    {
        if (port != null)
        {
            ArmPort(null);
            SetNotice(Hint.Text);
        }
        if (node == target.Id) return;
        foreach (var id in new[] { node, target.Id })
            if (id != null && cards.TryGetValue(id, out var card))
            {
                bool active = id == target.Id;
                PaintSelection(card.Body,active);
                foreach (var part in card.Parts)
                    Panel.SetZIndex(part, (active ? 5 : 2) + (part == card.Body ? 0 : 1));
            }
        node = target.Id;
        RenderInspector();
    }

    private Border DrawCard(LogicNode n)
    {
        bool active = n.Id == node;
        int layer = active ? 5 : 2;
        var title = KindName(n.Kind);
        var header = new DockPanel { Margin = new Thickness(10,0,9,0) };
        var order = new TextBlock { Text = "#" + (Document.Nodes.IndexOf(n)+1), FontSize = 11,
            Foreground = Ink("Muted"), VerticalAlignment = VerticalAlignment.Center, Margin = new Thickness(5,0,0,0) };
        DockPanel.SetDock(order,Dock.Right);
        header.Children.Add(order);
        var glyph = GroupGlyph(n.Kind,true);
        glyph.Margin = new Thickness(0,0,8,0);
        header.Children.Add(glyph);
        header.Children.Add(new Viewbox
        {
            HorizontalAlignment = HorizontalAlignment.Left, VerticalAlignment = VerticalAlignment.Center,
            StretchDirection = StretchDirection.DownOnly,
            Child = new TextBlock { Text = title, FontSize = 14, FontWeight = FontWeights.SemiBold, Foreground = Brushes.White }
        });
        var strip = new Border
        {
            Background = CardStyles[LogicGraph.Group(n.Kind)].Ramp, Height = 32,
            CornerRadius = new CornerRadius(5,5,0,0), Child = header,
            ToolTip = GroupName(n.Kind) + " · " + title + "\n" + NodeHint(n.Kind) + "\n" +
                T("Dubbelklik om in te zoomen.", "Double-click to zoom in.")
        };
        var summary = Summary(n);
        var note = new TextBlock
        {
            Text = summary, ToolTip = summary, FontSize = 12, Margin = new Thickness(12,4,10,0),
            TextTrimming = TextTrimming.CharacterEllipsis, Foreground = Ink("Muted")
        };
        var body = new Border
        {
            Width = NodeWidth, Height = CardHeight(n.Kind), CornerRadius = new CornerRadius(7),
            BorderThickness = new Thickness(2), Child = new StackPanel { Children = { strip, note } },
            Cursor = Cursors.SizeAll
        };
        PaintSelection(body,active);
        AutomationProperties.SetName(body,title + " · " + summary);
        AutomationProperties.SetAutomationId(body,"node."+n.Id);
        body.MouseLeftButtonDown += (_,e) =>
        {
            if (e.ClickCount == 2)
            {
                e.Handled = true;
                Board.Focus();
                if (busy || !NumbersReady()) return;
                SelectCard(n);
                FocusCard(n);
            }
            else StartDrag(e,n.Id,true,n.X,n.Y);
        };
        body.MouseRightButtonUp += (_,e) => ShowCardMenu(n,e);
        AtPosition(body,n.X,n.Y,layer);
        var inputs = LogicGraph.Inputs(n.Kind);
        var outputs = LogicGraph.Outputs(n.Kind);
        if (n.Kind == LogicKind.Number)
        {
            var label = new TextBlock { Text = ParameterName(n.Kind,"value"), FontSize = 12,
                Foreground = NumberInk, IsHitTestVisible = false, Height = 18 };
            AtPosition(label,n.X+14,n.Y+DotY-9,layer+1);
            NumberBox(n, "value", n.Y+DotY, true, layer+1);
        }
        for (int i=0; i<inputs.Length; i++) DrawSocket(n,inputs[i],false,i,i<outputs.Length,layer+1);
        for (int i=0; i<outputs.Length; i++) DrawSocket(n,outputs[i],true,i,i<inputs.Length,layer+1);
        return body;
    }

    private void ShowCardMenu(LogicNode n, MouseButtonEventArgs e)
    {
        e.Handled = true;
        Board.Focus();
        if (busy || !NumbersReady() || !cards.TryGetValue(n.Id,out var card)) return;
        SelectCard(n);
        CardMenu(n,card.Body).IsOpen = true;
    }

    private ContextMenu CardMenu(LogicNode n, Border body)
    {
        var menu = new ContextMenu { PlacementTarget = body };
        MenuItem Add(string text, Action action, string key = "")
        {
            var item = new MenuItem { Header = text, InputGestureText = key };
            item.Click += (_,_) => action();
            menu.Items.Add(item);
            return item;
        }
        var code = Add(T("C++ van deze knoop…", "View node C++…"), () => OpenNodeCode(n), "F7");
        AutomationProperties.SetAutomationId(code,"logic-code."+n.Id);
        menu.Items.Add(new Separator());
        Add(T("Knoop in beeld","Focus node"), () => FocusCard(n));
        Add(T("Alles in beeld","Fit all"), Fit, "F");
        menu.Items.Add(new Separator());
        Add(T("Dupliceren","Duplicate"), Duplicate, "Ctrl+D");
        Add(T("Verwijderen","Delete"), RemoveSelected, "Delete");
        return menu;
    }

    private string SocketType(LogicType type) => type switch
    {
        LogicType.Bool => T("Ja / nee", "True / false"),
        LogicType.Number => T("Getal", "Number"),
        LogicType.Object => "Object",
        _ => T("Volgorde", "Flow")
    };

    private static Shape PinShape(LogicType type) => type switch
    {
        LogicType.Flow => new GlyphPath { Data = Geometry.Parse("M1 1 H7 L13 7 7 13 H1 Z"),
            Stretch = Stretch.Fill, StrokeLineJoin = PenLineJoin.Round },
        LogicType.Bool => new GlyphPath { Data = Geometry.Parse("M7 1 L13 7 7 13 1 7 Z"),
            Stretch = Stretch.Fill, StrokeLineJoin = PenLineJoin.Round },
        LogicType.Object => new Rectangle { RadiusX = 3, RadiusY = 3 },
        _ => new Ellipse()
    };

    private void DrawSocket(LogicNode n, LogicPort plug, bool output, int row, bool opposite, int z)
    {
        var p = new Port(n.Id,plug.Name,plug.Type,output);
        double y = n.Y + DotY + row * DotGap;
        string label = !output && p.Type == LogicType.Number ? ParameterName(n.Kind,p.Name)
            : output && n.Kind == LogicKind.Number ? T("Uit","Out")
            : output && p.Type == LogicType.Bool ? T("Ja/nee","Boolean") : PortName(p.Name);
        var incoming = output ? null : Document.Wires.FirstOrDefault(w => w.To == p.Node && w.Input == p.Name);
        bool wired = output ? Document.Wires.Any(w => w.From == p.Node && w.Output == p.Name) : incoming != null;
        bool editable = !output && p.Type == LogicType.Number && !wired;
        // The socket always has a 28 DIP hit area. Leave a separate lane for a field,
        // its unit, and the output opposite it. Connected inputs display their source.
        double width = output ? 82 : editable ? (opposite ? 101 : 127) : (opposite ? 186 : 240);
        var ink = PortBrush(p.Type);
        var description = KindName(n.Kind) + " · " + label + " · " + SocketType(p.Type);
        var target = new DockPanel
        {
            Width = width, Height = 27, Background = Brushes.Transparent, Cursor = Cursors.Hand,
            Focusable = true, ToolTip = description
        };
        AutomationProperties.SetName(target, description);
        // IsNear accepts a radius named "value" and also returns a bool named "value".
        var pinId = !output && n.Kind == LogicKind.IsNear && plug.Name == "value" ? "input.value" : plug.Name;
        AutomationProperties.SetAutomationId(target,n.Id+"."+pinId);
        var dot = PinShape(p.Type);
        dot.Width = dot.Height = 14;
        dot.Margin = new Thickness(7,0,7,0);
        dot.Stroke = ink;
        dot.StrokeThickness = 1.6;
        dot.Fill = wired ? ink : Ink("Input");
        DockPanel.SetDock(dot,output ? Dock.Right : Dock.Left);
        target.Children.Add(dot);
        if (incoming != null && Document.Nodes.Find(x => x.Id == incoming.From) is { } source)
        {
            var sourceKey = "#" + (Document.Nodes.IndexOf(source)+1);
            var origin = new TextBlock
            {
                Text = "← " + sourceKey, Foreground = ink,
                FontSize = 12, Margin = new Thickness(4,0,5,0), VerticalAlignment = VerticalAlignment.Center
            };
            DockPanel.SetDock(origin,Dock.Right);
            target.Children.Add(origin);
            var connection = description + "\n" + T("Verbonden met ", "Connected to ") + KindName(source.Kind) + " " + sourceKey;
            target.ToolTip = connection;
            AutomationProperties.SetHelpText(target, connection);
        }
        target.Children.Add(new TextBlock
        {
            Text = label, FontSize = 12.5, Foreground = ink, TextTrimming = TextTrimming.CharacterEllipsis,
            VerticalAlignment = VerticalAlignment.Center, TextAlignment = output ? TextAlignment.Right : TextAlignment.Left
        });
        sockets[p] = (target,dot,wired);
        target.MouseRightButtonUp += (_,e) => ShowCardMenu(n,e);
        target.MouseLeftButtonDown += (_,e) =>
        {
            e.Handled = true;
            Board.Focus();
            ChoosePort(p);
        };
        target.MouseLeftButtonUp += (_,e) =>
        {
            if (port == null || port == p) return;
            e.Handled = true;
            ChoosePort(p);
        };
        target.KeyDown += (_,e) =>
        {
            if (e.Key is not (Key.Return or Key.Space)) return;
            e.Handled = true;
            if (e.IsRepeat) return;
            bool focused = target.IsKeyboardFocused;
            ChoosePort(p);
            if (focused && sockets.TryGetValue(p, out var updated)) updated.Target.Focus();
        };
        void PaintPin() => dot.Stroke = target.IsKeyboardFocused || target.IsMouseOver || port == p ? Brushes.White : ink;
        target.GotKeyboardFocus += (_,_) => PaintPin();
        target.LostKeyboardFocus += (_,_) => PaintPin();
        target.MouseEnter += (_,_) => PaintPin();
        target.MouseLeave += (_,_) => PaintPin();
        AtPosition(target, n.X + (output ? NodeWidth + 14 - width : -14), y - 13.5, z);
        if (editable) NumberBox(n, p.Name, y, opposite, z);
    }

    // Keep an incomplete edit out of the document. Enter, Tab, leaving the field
    // and Ctrl+S commit one complete value as one graph undo step.
    private readonly Dictionary<TextBox,(LogicNode Node,string Input)> inlineEdits = [];

    private static bool ReadInline(TextBox field, LogicNode n, string input, out double value)
    {
        var limits = LogicGraph.Limits(n.Kind,input);
        return double.TryParse(field.Text.Trim().Replace(',', '.'), NumberStyles.Float,
            CultureInfo.InvariantCulture, out value) && double.IsFinite(value) &&
            value >= limits.Min && value <= limits.Max;
    }

    private bool CommitInline(TextBox field)
    {
        if (!inlineEdits.TryGetValue(field,out var edit)) return true;
        var (n, input) = edit;
        if (!ReadInline(field,n,input,out double value))
        {
            SetNotice(NumberWarning,true);
            return false;
        }
        inlineEdits.Remove(field);
        if (value != LogicGraph.Number(n,input))
        {
            Remember(Document.Clone());
            LogicGraph.SetNumber(n,input,value);
            SyncInspectorNumber(n,input);
            UpdateCommandState();
        }
        field.Text = N(value);
        return true;
    }

    private bool InlineNumbersReady()
    {
        foreach (var field in inlineEdits.Keys.ToArray())
        {
            if (CommitInline(field)) continue;
            field.BringIntoView();
            field.Focus();
            return false;
        }
        return true;
    }

    private void NumberBox(LogicNode n, string input, double y, bool opposite, int z)
    {
        var (min,max,unit) = LogicGraph.Limits(n.Kind,input);
        var label = KindName(n.Kind) + " · " + ParameterName(n.Kind,input);
        var range = N(min) + " … " + N(max) + (unit.Length == 0 ? "" : " " + unit);
        double x = n.X + (opposite ? 90 : 116);
        var field = new TextBox
        {
            Width = (opposite ? 85 : 115) - (unit.Length == 0 ? 0 : 25), Height = 23,
            MinHeight = 0, Margin = new Thickness(0), Padding = new Thickness(3,0,3,0),
            VerticalContentAlignment = VerticalAlignment.Center, TextAlignment = TextAlignment.Right,
            FontSize = 12, MaxLength = 24, Cursor = Cursors.IBeam, Text = N(LogicGraph.Number(n,input))
        };
        field.Tag = input;
        AutomationProperties.SetAutomationId(field,n.Id+".number."+input);
        AutomationProperties.SetName(field,label);
        AutomationProperties.SetHelpText(field,range);
        void Tooltip() => field.ToolTip = label + " · " + field.Text + "\n" + range;
        Tooltip();
        field.PreviewGotKeyboardFocus += (_,e) =>
        {
            if (node == n.Id || invalidNumbers.Count == 0) return;
            e.Handled = true;
            SetNotice(NumberWarning,true);
        };
        field.GotKeyboardFocus += (_,_) =>
        {
            SelectCard(n);
            field.SelectAll();
        };
        field.PreviewMouseLeftButtonDown += (_,e) =>
        {
            if (field.IsKeyboardFocusWithin) return;
            field.Focus();
            e.Handled = true;
        };
        field.TextChanged += (_,_) =>
        {
            if (refreshing) return;
            if (field.Text == N(LogicGraph.Number(n,input))) inlineEdits.Remove(field);
            else inlineEdits[field] = (n,input);
            if (!ReadInline(field,n,input,out _)) field.BorderBrush = Ink("Warning");
            else
            {
                field.ClearValue(Control.BorderBrushProperty);
                if (Notice.Text == NumberWarning && invalidNumbers.Count == 0) SetNotice(Hint.Text);
            }
            Tooltip();
        };
        field.LostKeyboardFocus += (_,_) => CommitInline(field);
        field.PreviewKeyDown += (_,e) =>
        {
            if (e.Key is not (Key.Escape or Key.Enter)) return;
            e.Handled = true;
            if (e.Key == Key.Escape) field.Text = N(LogicGraph.Number(n,input));
            else if (!CommitInline(field)) return;
            Board.Focus();
        };
        AtPosition(field,x,y-11.5,z);
        if (unit.Length != 0)
        {
            var suffix = new TextBlock { Text = unit, Width = 22, Height = 18, FontSize = 12,
                Foreground = Ink("Muted"), IsHitTestVisible = false };
            AtPosition(suffix,x+field.Width+3,y-9,z);
        }
    }

    // The inspector owns this edit. Updating a single matching field preserves
    // keyboard focus and leaves the other cards' incomplete entries alone.
    private bool SyncCardNumber(string id, string input)
    {
        if (!cards.TryGetValue(id,out var card) ||
            card.Parts.OfType<TextBox>().FirstOrDefault(f => Equals(f.Tag,input)) is not { } field ||
            Document.Nodes.Find(n => n.Id == id) is not { } nodeValue) return false;
        inlineEdits.Remove(field);
        var value = N(LogicGraph.Number(nodeValue,input));
        if (field.Text != value) field.Text = value;
        return true;
    }
}
