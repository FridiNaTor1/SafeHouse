using System.Windows;
using System.Windows.Controls;
using System.Windows.Input;
using System.Windows.Media;
using System.Windows.Shapes;
using WirePath = System.Windows.Shapes.Path;

namespace SlySdk.Native;

internal partial class LogicStudioWindow
{
    private void SelectNode(string id)
    {
        if (Document.Nodes.Find(n => n.Id == id) is not { } target) return;
        node = id;
        page = Page.Network;
        advanced = true;
        Refresh();
        FocusCard(target);
    }

    private void FocusCard(LogicNode target)
    {
        Diagram.UpdateLayout();
        var height = CardHeight(target.Kind);
        if (Diagram.ViewportWidth <= 0 || Diagram.ViewportHeight <= 0) return;
        var scale = Math.Clamp(Math.Min((Diagram.ViewportWidth - 36) / NodeWidth,
            (Diagram.ViewportHeight - 32) / height), .2, 1.35);
        SetZoom(scale, (target.X + NodeWidth / 2) * scale - Diagram.ViewportWidth / 2,
            (target.Y + height / 2) * scale - Diagram.ViewportHeight / 2);
    }

    private void CheckRoom(int nodes, int links)
    {
        if (Document.Nodes.Count + nodes > LogicDocument.MaxNodes ||
            Document.Wires.Count + links > LogicDocument.MaxWires)
            throw new InvalidOperationException(T(
                $"Gebruik maximaal {LogicDocument.MaxNodes} knopen en {LogicDocument.MaxWires} verbindingen.",
                $"Use up to {LogicDocument.MaxNodes} nodes and {LogicDocument.MaxWires} connections."));
    }

    private static double CardHeight(LogicKind kind)
    {
        int rows = Math.Max(1, Math.Max(LogicGraph.Inputs(kind).Length, LogicGraph.Outputs(kind).Length));
        return NodeHeight + (rows - 4) * DotGap;
    }

    private double NextRow() => Document.Nodes.Count == 0 ? 48 :
        Document.Nodes.Max(n => n.Y + CardHeight(n.Kind)) + 48;

    private Point FreeNodePosition(LogicKind kind, Point preferred)
    {
        // Keep a deliberate drop when possible. Otherwise search nearby grid cells,
        // starting to the right, with a gutter for the sockets and wires.
        var existing = Document.Nodes.Select(n => new Rect(n.X, n.Y, NodeWidth, CardHeight(n.Kind))).ToArray();
        var height = CardHeight(kind);
        for (int ring = 0; ring <= existing.Length + 1; ring++)
            for (int dy = 0; dy <= ring; dy++)
                foreach (var direction in new[] { (1,1), (1,-1), (-1,1), (-1,-1) })
                {
                    var x = Math.Clamp(SnapValue(preferred.X + direction.Item1 * (ring-dy) * 300, true), 16, 18000);
                    var y = Math.Clamp(SnapValue(preferred.Y + direction.Item2 * dy * 216, true), 16, 18000);
                    var candidate = new Rect(x - 34, y - 22, NodeWidth + 68, height + 44);
                    if (!existing.Any(candidate.IntersectsWith)) return new Point(x,y);
                }
        throw new InvalidOperationException(T("Maak ruimte op het raster.", "Make room on the grid."));
    }

    private void AddNode(LogicKind kind, Point? at = null, Port? connect = null, string? socket = null, string? signal = null)
    {
        if (!NumbersReady()) return;
        LogicNode? added = null;
        bool fit = at == null && Document.Nodes.Count < 4;
        Edit(() =>
        {
            CheckRoom(1, connect == null ? 0 : 1);
            int columns = Center.ActualWidth is > 0 and < 780 ? 2 : 3;
            var count = Document.Nodes.Count;
            var desired = at ?? new Point(48 + count % columns * 300, 48 + count / columns * 216);
            var position = FreeNodePosition(kind, desired);
            var part = new LogicNode { Id = NewId("n"), Kind = kind, X = position.X, Y = position.Y };
            LogicGraph.Defaults(part);
            if (LogicGraph.IsSignal(kind))
            {
                var compatible = Document.Nodes.Where(n => LogicGraph.IsSignal(n.Kind) && n.Kind != kind &&
                    LogicGraph.ValidSignal(n.Text)).ToArray();
                var unpaired = compatible.FirstOrDefault(n => !Document.Nodes.Any(o => o.Kind == kind && o.Text == n.Text));
                part.Text = signal ?? unpaired?.Text ?? (compatible.Length == 1 ? compatible[0].Text : part.Text);
            }
            if (kind == LogicKind.Object) part.Target = Thing?.Id ?? "";
            Document.Nodes.Add(part);
            if (connect != null && socket != null)
            {
                var other = new Port(part.Id, socket, connect.Type, !connect.Output);
                var (from, to) = connect.Output ? (connect, other) : (other, connect);
                if (ConnectionError(from, to) is { } problem) throw new InvalidOperationException(problem);
                Document.Wires.Add(new(from.Node,from.Name,to.Node,to.Name));
            }
            added = part;
            node = part.Id;
            page = Page.Network;
            advanced = true;
            SetNotice(KindName(kind) + "  ·  " + T("Toegevoegd", "Added"));
        }, fit);
        if (added != null && !fit)
        {
            Diagram.UpdateLayout();
            double zoom = Magnification.ScaleX;
            if (zoom < .75) FocusCard(added);
            else if ((added.X - 14) * zoom < Diagram.HorizontalOffset ||
                (added.Y - 6) * zoom < Diagram.VerticalOffset ||
                (added.X + NodeWidth + 14) * zoom > Diagram.HorizontalOffset + Diagram.ViewportWidth ||
                (added.Y + CardHeight(kind) + 6) * zoom > Diagram.VerticalOffset + Diagram.ViewportHeight)
                Reveal(new Point(added.X + NodeWidth / 2, added.Y + CardHeight(kind) / 2));
        }
    }

    private void AddRule(LogicObject item, bool spin)
    {
        CheckRoom(2, 1);
        double y = NextRow();
        var entered = new LogicNode { Id=NewId("enter"), Kind=LogicKind.EnterRadius,
            Target=item.Id, Value=375, X=48, Y=y };
        var action = new LogicNode { Id=NewId("act"), Kind=spin ? LogicKind.Rotate : LogicKind.Message,
            Target=spin ? item.Id : "", Value=spin ? 45 : 0, X=348, Y=y };
        Document.Nodes.Add(entered);
        Document.Nodes.Add(action);
        Document.Wires.Add(new(entered.Id,"next",action.Id,"in"));
        SetNotice(spin
            ? T("Bij het betreden van de cirkel start de actie. Open Logica om verder te bouwen.",
                "Entering the circle triggers this action. Open Logic to add more steps.")
            : T("Vul je eigen bericht in. Gebruik 1 tot 48 tekens zonder accenten of emoji.",
                "Enter your own message. Use 1 to 48 printable ASCII characters."));
    }

    // One edit creates a complete sequence. Anchor the trigger so the moving
    // platform cannot activate its own proximity event as it returns.
    private void AddLift(LogicObject item)
    {
        CheckRoom(4, 3);
        double y = NextRow();
        var trigger = new LogicNode { Id=NewId("enter"), Kind=LogicKind.EnterRadius,
            Target=item.Id, FixedArea=true, Value=375, X=48, Y=y };
        var rise = new LogicNode { Id=NewId("rise"), Kind=LogicKind.MoveUp,
            Target=item.Id, Value=125, Duration=.8, X=348, Y=y };
        // Four cards in a single row are unreadable on a compact canvas.
        bool wrap = Center.ActualWidth is > 0 and < 1080;
        double lower = wrap ? y + 216 : y;
        var wait = new LogicNode { Id=NewId("wait"), Kind=LogicKind.Delay,
            Value=1, X=wrap ? 48 : 648, Y=lower };
        var home = new LogicNode { Id=NewId("home"), Kind=LogicKind.ResetPose,
            Target=item.Id, Duration=.8, X=wrap ? 348 : 948, Y=lower };
        Document.Nodes.AddRange([trigger,rise,wait,home]);
        Document.Wires.AddRange([new(trigger.Id,"next",rise.Id,"in"),new(rise.Id,"next",wait.Id,"in"),
            new(wait.Id,"next",home.Id,"in")]);
        SetNotice(T("Het model gaat omhoog, wacht en komt terug. Open Logica om de tijden en het traject te wijzigen.",
            "The model rises, waits and returns. Open Logic to edit the timing and path."));
    }

    private void SampleClick(object sender, RoutedEventArgs e)
    {
        if (Document.Objects.Count != 0 || Document.Nodes.Count != 0 || Document.Assets.Count != 0 ||
            Document.Wires.Count != 0) return;
        Edit(() =>
        {
            const string asset = LogicDocument.AssetRoot + "beacon.glb";
            Document.Assets.Add(asset, Shape("beacon"));
            Document.Objects.Add(new() { Id="beacon", Name=ShapeName("beacon"), Asset=asset, X=150, Y=250 });
            bool wrap = Center.ActualWidth is > 0 and < 780;
            Document.Nodes.AddRange([
                new() { Id="entered", Kind=LogicKind.EnterRadius, Target="beacon", Value=375, X=48, Y=60 },
                new() { Id="hello", Kind=LogicKind.Message, Text=DefaultText, X=348, Y=60 },
                new() { Id="turn", Kind=LogicKind.Rotate, Target="beacon", Value=45, X=wrap ? 204 : 648, Y=wrap ? 228 : 60 }
            ]);
            Document.Wires.AddRange([new("entered","next","hello","in"), new("hello","next","turn","in")]);
            selected = "beacon";
            node = page == Page.Network ? "entered" : null;
            SetNotice(T("Je begint binnen de cirkel. Loop eruit en weer naar binnen om het bericht en de draai opnieuw te zien.",
                "You start inside the circle. Leave and re-enter to see the message and rotation again."));
        }, true);
    }

    private string? ResolveObject(LogicNode n)
    {
        if (n.Target.Length != 0) return n.Target;
        var edge = Document.Wires.FirstOrDefault(e => e.To == n.Id && e.Input == "object");
        return edge == null ? null : Document.Nodes.Find(x=> x.Id == edge.From && x.Kind==LogicKind.Object)?.Target;
    }

    private string PortName(string name) => name switch
    {
        "in" => "In", "next" => T("Daarna", "Next"), "object" => "Object",
        "value" => T("Waarde","Value"), "duration" => T("Duur","Duration"),
        "condition" => T("Voorwaarde","Condition"), "a" => "A", "b" => "B", "c" => "C",
        "true" => T("Ja","True"), "false" => T("Nee","False"), _ => name
    };

    private string Summary(LogicNode n)
    {
        if (LogicGraph.IsSignal(n.Kind)) return n.Text.Length == 0 ? T("Geef de trigger een naam","Name the trigger") : n.Text;
        if (LogicGraph.IsVariable(n.Kind)) return n.Text.Length == 0 ? T("Kies een naam","Name the variable") : n.Text;
        if (n.Kind == LogicKind.Object || LogicGraph.Inputs(n.Kind).Any(x => x.Type == LogicType.Object))
        {
            var target = Document.Objects.Find(o => o.Id == ResolveObject(n))?.Name;
            if (string.IsNullOrWhiteSpace(target)) return T("Kies een object", "Choose an object");
            return n.FixedArea ? T("Vast", "Fixed") + " · " + target : target;
        }
        return n.Kind switch
        {
            LogicKind.Message => n.Text.Length > 0 ? n.Text : T("Vul je bericht in", "Enter a message"),
            LogicKind.Start => T("Eenmalig per wereld", "Once per world"),
            LogicKind.AfterTime => T("Eenmalig na de start", "Once after start"),
            LogicKind.Every => T("Herhaald interval", "Repeating interval"),
            LogicKind.Delay => T("Pauzeer deze reeks", "Pause this sequence"),
            LogicKind.Branch => T("Volg ja of nee", "Follow true or false"),
            LogicKind.ClearMessage => T("Wis het schermbericht", "Clear the on-screen message"),
            LogicKind.Elapsed => T("Seconden sinds de start", "Seconds since start"),
            LogicKind.PlayerX or LogicKind.PlayerY or LogicKind.PlayerZ => T("Vanaf start · cm", "Relative to spawn · cm"),
            LogicKind.LeftX or LogicKind.LeftY or LogicKind.RightX or LogicKind.RightY => T("Stick · −1 tot 1", "Stick · −1 to 1"),
            LogicKind.True or LogicKind.False => T("Vaste voorwaarde", "Constant condition"),
            LogicKind.Number => T("Vast getal", "Constant value"),
            LogicKind.Less => "A < B", LogicKind.LessEqual => "A ≤ B",
            LogicKind.Greater => "A > B", LogicKind.GreaterEqual => "A ≥ B",
            LogicKind.Equal => "A = B", LogicKind.NotEqual => "A ≠ B",
            LogicKind.NearlyEqual => "|A − B| ≤ C",
            LogicKind.Add => "A + B", LogicKind.Subtract => "A − B", LogicKind.Multiply => "A × B",
            LogicKind.Divide => "A ÷ B", LogicKind.Min => "min(A, B)", LogicKind.Max => "max(A, B)",
            LogicKind.Absolute => "|A|", LogicKind.Negate => "−A", LogicKind.Power2 => "A²",
            LogicKind.SquareRoot => "√A",
            LogicKind.Floor => "⌊A⌋", LogicKind.Ceil => "⌈A⌉", LogicKind.Round => T("Rond A af", "Round A"),
            LogicKind.Sine => "sin(A°)", LogicKind.Cosine => "cos(A°)", LogicKind.Atan2 => "atan2(Y, X) · °",
            LogicKind.Clamp => T("A tussen B en C", "A between B and C"), LogicKind.Lerp => "A + (B − A) × C",
            LogicKind.Select => T("Ja → A   ·   Nee → B", "True → A   ·   False → B"),
            LogicKind.Not => T("Niet A", "Not A"), LogicKind.And => T("A en B", "A and B"),
            LogicKind.Or => T("A of B", "A or B"), LogicKind.Xor => T("A of B, exclusief", "Either A or B"),
            LogicKind.IsDriving => T("Modvoertuig · ja of nee", "Mod vehicle · yes or no"),
            LogicKind.SupportsEvents => T("Actieve speler · ja of nee", "Active player · yes or no"),
            LogicKind.PlayerSpeed or LogicKind.VerticalSpeed => T("Snelheid · cm/s", "Velocity · cm/s"),
            LogicKind.OnTrue or LogicKind.OnFalse or LogicKind.OnChange => T("Bij omslag", "On transition"),
            LogicKind.NumberChanged => T("Na de eerste meting", "After first sample"),
            _ when LogicGraph.Group(n.Kind) == "Player" => T("Speler · eenmaal per gebeurtenis", "Player · once per event"),
            _ when n.Kind.ToString().StartsWith("Release", StringComparison.Ordinal) => T("Bij loslaten", "Once per release"),
            _ when LogicGraph.IsEvent(n.Kind) => T("Per druk op de knop", "Once per press"),
            _ => T("Zolang ingedrukt", "While held")
        };
    }

    private Point? Socket(Port p)
    {
        LogicNode? part = Document.Nodes.Find(n => n.Id == p.Node);
        if (part == null) return null;
        LogicPort[] sockets = p.Output ? LogicGraph.Outputs(part.Kind) : LogicGraph.Inputs(part.Kind);
        int i = Array.FindIndex(sockets, x => x.Name == p.Name && x.Type == p.Type);
        return i < 0 ? null : new Point(part.X + (p.Output ? NodeWidth : 0), part.Y + DotY + i * DotGap);
    }

    private static Geometry Curve(Point a, Point b, double? channel = null)
    {
        double bend = Math.Clamp(Math.Abs(a.X-b.X)*.48,28,190);
        var shape = new StreamGeometry();
        using (var context = shape.Open())
        {
            context.BeginFigure(a, false, false);
            if (channel is double mid)
            {
                // Both turns stay outside the card. Route back across the free gutter,
                // including when the two endpoints have different socket row indices.
                double outX = a.X+22, inX = Math.Max(2,b.X-22);
                double corner = Math.Max(0, Math.Min(14, Math.Min((outX-inX)/3,
                    Math.Min(Math.Abs(mid-a.Y),Math.Abs(mid-b.Y))/2)));
                double depart = Math.Sign(mid-a.Y), arrive = Math.Sign(b.Y-mid);
                context.QuadraticBezierTo(new Point(outX,a.Y),new Point(outX,a.Y+depart*corner),true,false);
                context.LineTo(new Point(outX,mid-depart*corner),true,false);
                context.QuadraticBezierTo(new Point(outX,mid),new Point(outX-corner,mid),true,false);
                context.LineTo(new Point(inX+corner,mid),true,false);
                context.QuadraticBezierTo(new Point(inX,mid),new Point(inX,mid+arrive*corner),true,false);
                context.LineTo(new Point(inX,b.Y-arrive*corner),true,false);
                context.QuadraticBezierTo(new Point(inX,b.Y),b,true,false);
            }
            else context.BezierTo(new Point(a.X+bend,a.Y),new Point(b.X-bend,b.Y),b,true,false);
        }
        shape.Freeze();
        return shape;
    }

    private string? ConnectionError(Port from, Port to)
    {
        if (!from.Output || to.Output || from.Type != to.Type || Socket(from)==null || Socket(to)==null)
            return T("Verbind een uitgang met een ingang van dezelfde kleur.", "Connect an output to an input of the same colour.");
        if (Document.Wires.Any(x=>x.To==to.Node && x.Input==to.Name))
            return T("Deze ingang heeft al een verbinding. Klik eerst op de lijn om deze los te maken.",
                "This input is connected. Click its wire to disconnect it first.");
        if (to.Type==LogicType.Object && Document.Nodes.Any(n=>n.Id==to.Node && n.Target.Length>0))
            return T("Wis eerst het gekozen doelobject in de eigenschappen.", "Clear the selected target in Properties first.");
        if (from.Type==LogicType.Flow && Document.Wires.Any(x=>x.From==from.Node && x.Output==from.Name))
            return T("Verbind de volgende actie na de vorige of gebruik een voorwaarde.",
                "Chain another action after the previous one or use a branch.");
        var pending = new Stack<string>();
        var seen = new HashSet<string>();
        pending.Push(to.Node);
        while (pending.TryPop(out var id))
        {
            if (id==from.Node)
                return T("Deze verbinding zou een lus maken.", "This connection would create a cycle.");
            if (!seen.Add(id)) continue;
            foreach (var w in Document.Wires.Where(w=>w.From==id)) pending.Push(w.To);
            if (Document.Nodes.Find(n => n.Id == id && n.Kind == LogicKind.SendSignal) is { } send)
                foreach (var listener in Document.Nodes.Where(n => n.Kind == LogicKind.OnSignal && n.Text == send.Text))
                    pending.Push(listener.Id);
        }
        return null;
    }

    private void ArmPort(Port? next)
    {
        port = next;
        foreach (var (socket, visual) in sockets)
        {
            visual.Dot.StrokeThickness = socket == port ? 2.8 : 1.6;
            visual.Dot.Stroke = socket == port || visual.Target.IsKeyboardFocused ? Brushes.White : PortBrush(socket.Type);
            visual.Dot.Fill = socket == port || visual.Wired ? PortBrush(socket.Type) : Ink("Input");
            visual.Target.Opacity = port == null || socket == port ||
                (socket.Output != port.Output && socket.Type == port.Type) ? 1 : .48;
        }
        if (guide != null) Board.Children.Remove(guide);
        guide = null;
        if (next != null)
        {
            guide = new WirePath { IsHitTestVisible=false, Stroke=PortBrush(next.Type),StrokeThickness=2.5,
                StrokeDashArray=new DoubleCollection { 3, 2 } };
            AtPosition(guide,0,0,9);
        }
    }

    private void ChoosePort(Port p)
    {
        if (busy || !NumbersReady()) return;
        if (port == null || port == p)
        {
            ArmPort(port == p ? null : p);
            SetNotice(port == null ? Hint.Text : p.Output
                ? T("Kies een ingang of sleep naar het raster om een knoop toe te voegen.",
                    "Choose an input or drag onto the grid to create a node.")
                : T("Kies een uitgang of sleep naar het raster om een bron toe te voegen.",
                    "Choose an output or drag onto the grid to create a source."));
            return;
        }
        var (from,to) = port.Output ? (port,p) : (p,port);
        ArmPort(null);
        if (ConnectionError(from,to) is { } problem)
        {
            SetNotice(problem,true);
            return;
        }
        Edit(() =>
        {
            CheckRoom(0,1);
            Document.Wires.Add(new(from.Node,from.Name,to.Node,to.Name));
            SetNotice(T("Verbonden.", "Connected."));
        });
    }

    private void ShowNodeMenu(Point at, Port? connect)
    {
        if (CreateNodeMenu(at, connect) is { } menu) menu.IsOpen = true;
    }

    private ContextMenu? CreateNodeMenu(Point at, Port? connect)
    {
        if (busy || !NumbersReady()) return null;
        if (connect != null &&
            (!connect.Output && Document.Wires.Any(w => w.To == connect.Node && w.Input == connect.Name) ||
             connect.Output && connect.Type == LogicType.Flow && Document.Wires.Any(w => w.From == connect.Node && w.Output == connect.Name)))
        {
            ArmPort(null);
            SetNotice(T("Maak de bestaande verbinding eerst los.", "Disconnect the existing wire first."), true);
            return null;
        }
        var menu = new ContextMenu { PlacementTarget = Board };
        menu.Items.Add(new MenuItem { IsEnabled = false, Header = connect == null
            ? T("Knoop toevoegen", "Add node") : T("Verbind met", "Connect to") + " · " + SocketType(connect.Type) });
        foreach (var category in Enum.GetValues<LogicKind>().GroupBy(LogicGraph.Group))
        {
            var group = new MenuItem { Header = GroupName(category.Key), Icon = GroupGlyph(category.First(), false) };
            foreach (var kind in category)
            {
                if (connect == null) Add(null, false);
                else
                {
                    var choices = (connect.Output ? LogicGraph.Inputs(kind) : LogicGraph.Outputs(kind))
                        .Where(pin => pin.Type == connect.Type).ToArray();
                    foreach (var pin in choices) Add(pin, choices.Length > 1);
                }
                void Add(LogicPort? pin, bool distinguish)
                {
                    var name = KindName(kind);
                    if (distinguish && pin != null)
                        name += "  ·  " + (pin.Type == LogicType.Number ? ParameterName(kind,pin.Name) : PortName(pin.Name));
                    var entry = new MenuItem { Header = name, ToolTip = NodeHint(kind) };
                    entry.Click += (_,_) => AddNode(kind, connect is { Output:false } ?
                        new Point(at.X - NodeWidth, at.Y - DotY) : new Point(at.X, at.Y - DotY), connect, pin?.Name);
                    group.Items.Add(entry);
                }
            }
            if (group.HasItems) menu.Items.Add(group);
        }
        menu.Items.Add(new Separator());
        var fit = new MenuItem { Header = T("Alles in beeld", "Fit all"), InputGestureText = "F" };
        fit.Click += (_,_) => Fit();
        menu.Items.Add(fit);
        menu.Closed += (_,_) =>
        {
            if (connect != null && port == connect)
            {
                ArmPort(null);
                SetNotice(Hint.Text);
            }
        };
        return menu;
    }

    private sealed record CardVisual(Border Body, List<FrameworkElement> Parts);
    private sealed record LinkVisual(LogicNode From, LogicNode To, Vector Out, Vector In, WirePath Line, WirePath Hit);
    private readonly Dictionary<string, CardVisual> cards = [];
    private readonly List<LinkVisual> links = [];
    private readonly Dictionary<Port, (DockPanel Target, Shape Dot, bool Wired)> sockets = [];

    private void ResetNetworkVisuals()
    {
        cards.Clear();
        sockets.Clear();
        links.Clear();
        inlineEdits.Clear();
    }

    private void MoveCard(LogicNode n, double x, double y)
    {
        if ((x == n.X && y == n.Y) || !cards.TryGetValue(n.Id, out var visual)) return;
        foreach (var element in visual.Parts)
        {
            Canvas.SetLeft(element, Canvas.GetLeft(element) + x - n.X);
            Canvas.SetTop(element, Canvas.GetTop(element) + y - n.Y);
        }
        n.X = x;
        n.Y = y;
        foreach (var link in links)
            if (link.From == n || link.To == n) RouteLink(link);
        Board.Width = Math.Max(Board.Width, x + NodeWidth + 32);
        Board.Height = Math.Max(Board.Height, y + NodeHeight + 32);
    }

    private static void RouteLink(LinkVisual link)
    {
        var source = link.From;
        var target = link.To;
        Point start = new Point(source.X,source.Y) + link.Out, end = new Point(target.X,target.Y) + link.In;
        double? channel = null;
        if (end.X < start.X + 8)
        {
            var top = source.Y < target.Y ? source : target;
            var bottom = top == source ? target : source;
            var edge = top.Y + CardHeight(top.Kind);
            channel = bottom.Y - edge >= 18 ? (edge + bottom.Y)/2 : Math.Max(2, top.Y - 16);
        }
        link.Line.Data = link.Hit.Data = Curve(start,end,channel);
    }

    private void DrawNetwork()
    {
        Hint.Text = T("Sleep tussen poorten. Rechtsklik voor knopen. Klik op een lijn om die los te maken. Esc annuleert.",
            "Drag between matching ports. Right-click for nodes. Click a wire to disconnect it. Esc cancels.");
        focusArea = Rect.Empty;
        foreach (var n in Document.Nodes) focusArea.Union(new Rect(n.X,n.Y,NodeWidth,CardHeight(n.Kind)));
        if (focusArea.IsEmpty) focusArea = new Rect(0,0,620,340);
        focusArea.Inflate(26,18);
        Board.Width = Math.Max(1200,focusArea.Right + 440);
        Board.Height = Math.Max(760,focusArea.Bottom + 300);
        foreach (var edge in Document.Wires)
        {
            var a = Document.Nodes.Find(n => n.Id == edge.From);
            var b = Document.Nodes.Find(n => n.Id == edge.To);
            if (a == null || b == null || LogicGraph.Outputs(a.Kind).FirstOrDefault(p=>p.Name==edge.Output) is not { } source ||
                Socket(new(edge.From,edge.Output,source.Type,true)) is not { } start ||
                Socket(new(edge.To,edge.Input,source.Type,false)) is not { } end) continue;
            var weight = source.Type == LogicType.Flow ? 3 : 2.4;
            var line = new WirePath { Stroke = PortBrush(source.Type), StrokeThickness = weight, IsHitTestVisible = false };
            var hit = new WirePath { Stroke=Brushes.Transparent,StrokeThickness=13,Cursor=Cursors.Hand,
                ToolTip=KindName(a.Kind) + " → " + KindName(b.Kind) + "\n" + T("Klik om los te maken", "Click to disconnect") };
            var link = new LinkVisual(a,b,start-new Point(a.X,a.Y),end-new Point(b.X,b.Y),line,hit);
            links.Add(link);
            RouteLink(link);
            hit.MouseEnter += (_,_) => line.StrokeThickness = weight + 1.8;
            hit.MouseLeave += (_,_) => line.StrokeThickness = weight;
            hit.MouseLeftButtonDown += (_,e) =>
            {
                e.Handled = true;
                Board.Focus();
                if (NumbersReady()) Edit(() => Document.Wires.Remove(edge));
            };
            AtPosition(line,0,0);
            AtPosition(hit,0,0,1);
        }
        foreach (var n in Document.Nodes)
        {
            int first = Board.Children.Count;
            var body = DrawCard(n);
            var parts = new List<FrameworkElement>();
            for (int i = first; i < Board.Children.Count; i++) parts.Add((FrameworkElement)Board.Children[i]);
            cards[n.Id] = new CardVisual(body,parts);
        }
        if (port != null) ArmPort(port);
    }
}
