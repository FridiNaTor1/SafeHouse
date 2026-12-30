using System.Windows;
using System.Windows.Automation;
using System.Windows.Controls;
using System.Windows.Controls.Primitives;
using System.Windows.Input;
using System.Windows.Media;
using System.Windows.Shapes;

namespace SlySdk.Native;

internal sealed partial class LevelDesignWindow
{
    private enum NpcTool { Route, Place, Move, MovePoint, Insert }
    private NpcTool npcTool;
    private int npcId, npcPoint = -1;
    private double npcCellSize;
    private bool npcFilling;
    private static readonly string[] NpcKinds = ["guard", "endo", "ecto"];
    private string npcNext = "guard";
    private readonly ComboBox npcPicker = new(), npcPoints = new();
    private readonly CheckBox npcOverview = new() { IsChecked = true };
    private readonly StackPanel npcControls = new(), npcPointControls = new();
    private readonly TextBlock npcCount = new(), npcPointCount = new(), npcHint = new(), npcBehavior = new();
    private readonly Button npcAdd = new(), npcMove = new(), npcMovePoint = new(), npcClear = new();
    private LevelNpc? NpcSelected => design.Npcs.Find(n => n.Id == npcId);

    partial void InitNpcEditor(StackPanel target)
    {
        void Heading(StackPanel parent, string title, TextBlock count)
        {
            var row = new DockPanel { Margin = new(0, 0, 0, 7) };
            count.SetResourceReference(TextBlock.ForegroundProperty, "Muted");
            count.VerticalAlignment = VerticalAlignment.Center;
            DockPanel.SetDock(count, Dock.Right);
            row.Children.Add(count);
            row.Children.Add(new TextBlock { Text = title, FontSize = 15, FontWeight = FontWeights.SemiBold });
            parent.Children.Add(row);
        }
        static Button Command(Button button, string name, Action action)
        {
            button.Content = name;
            button.Padding = new(3, 4, 3, 4);
            button.MinHeight = 29;
            button.Click += (_, _) => action();
            return button;
        }
        static void Pair(StackPanel parent, Button left, Button right)
        {
            var row = new UniformGrid { Columns = 2, Margin = new(0, 5, 0, 0) };
            left.Margin = new(0, 0, 3, 0);
            right.Margin = new(3, 0, 0, 0);
            row.Children.Add(left);
            row.Children.Add(right);
            parent.Children.Add(row);
        }
        Heading(target, T("Bewakers", "Guards"), npcCount);
        var place = new Grid();
        place.ColumnDefinitions.Add(new ColumnDefinition());
        place.ColumnDefinitions.Add(new ColumnDefinition { Width = GridLength.Auto });
        npcAdd.MinWidth = 82;
        npcPicker.Margin = new(0, 0, 6, 0);
        place.Children.Add(npcPicker);
        place.Children.Add(Command(npcAdd, "", () =>
        {
            if (npcTool == NpcTool.Place) { NpcToggle(NpcTool.Place); return; }
            NpcChoiceMenu().IsOpen = true;
        }));
        target.Children.Add(place);
        target.Children.Add(npcControls);
        AutomationProperties.SetName(npcPicker, T("Geselecteerde bewaker", "Selected guard"));
        npcPicker.SelectionChanged += (_, _) =>
        {
            int index = npcPicker.SelectedIndex;
            if (!npcFilling && (uint)index < design.Npcs.Count)
                NpcSelect(design.Npcs[index]);
        };
        Pair(npcControls, Command(npcMove, T("Verplaatsen", "Move guard"), () => NpcToggle(NpcTool.Move)),
            Command(new(), T("Verwijderen", "Remove guard"), () =>
            {
                if (NpcSelected is { } guard) NpcRemove(guard);
            }));
        var line = new Border { Height = 1, Margin = new(0, 11, 0, 9) };
        line.SetResourceReference(Border.BackgroundProperty, "Line");
        npcControls.Children.Add(line);
        Heading(npcControls, T("Patrouille", "Patrol"), npcPointCount);
        npcBehavior.TextWrapping = TextWrapping.Wrap;
        npcBehavior.Margin = new(0, 0, 0, 6);
        npcControls.Children.Add(npcBehavior);
        npcDetours.Content = T("Automatisch om obstakels","Avoid obstacles automatically");
        npcDetours.ToolTip = T("Zoekt een wandelpad om kisten en water. Elke bocht telt als routepunt.",
            "Find a walking path around crates and water. Each bend uses a waypoint.");
        npcDetours.Margin = new(0,0,0,6);
        npcDetours.Click += (_,_) => { ClearRoutePreview(); Status(npcDetours.ToolTip.ToString()!); };
        npcControls.Children.Add(npcDetours);
        npcControls.Children.Add(Command(npcSuggest,T("Patrouille voorstellen","Suggest patrol"),SuggestPatrol));
        npcControls.Children.Add(npcPointControls);
        npcPointControls.Children.Add(npcPoints);
        AutomationProperties.SetName(npcPoints, T("Routepunt", "Waypoint"));
        npcPoints.SelectionChanged += (_, _) =>
        {
            if (!npcFilling && NpcSelected is { } guard && npcPoints.SelectedIndex >= 0)
                NpcSelect(guard, npcPoints.SelectedIndex);
        };
        Pair(npcPointControls, Command(npcMovePoint, T("Punt verplaatsen", "Move point"), () => NpcToggle(NpcTool.MovePoint)),
            Command(new(), T("Punt wissen", "Remove point"), NpcRemovePoint));
        npcPointControls.Children.Add(Command(npcInsert,T("Punt invoegen vóór selectie","Insert point before selection"), () => NpcToggle(NpcTool.Insert)));
        npcInsert.Margin = new(0,5,0,0);
        npcOverview.Content = T("Alle routes", "All routes");
        npcOverview.VerticalAlignment = VerticalAlignment.Center;
        npcOverview.Margin = new(0);
        npcOverview.Click += (_, _) => Redraw();
        var tail = new DockPanel { Margin = new(0, 7, 0, 0) };
        DockPanel.SetDock(npcClear, Dock.Right);
        tail.Children.Add(Command(npcClear, T("Route wissen", "Clear route"), () =>
        {
            if (NpcSelected is { Route.Count: > 0 } guard)
            {
                NpcChange(guard, -1, () => guard.Route.Clear());
                Status(T("Route gewist. De bewaker blijft op zijn plek.", "Route cleared. The guard stays in place."));
            }
        }));
        npcClear.Padding = new(7, 3, 7, 3);
        tail.Children.Add(npcOverview);
        npcControls.Children.Add(tail);
        npcHint.TextWrapping = TextWrapping.Wrap;
        npcHint.FontSize = 12;
        npcHint.Margin = new(0, 8, 0, 0);
        npcHint.SetResourceReference(TextBlock.ForegroundProperty, "Muted");
        target.Children.Add(npcHint);
        RefreshNpcs();
    }

    private static string NpcKindTitle(string kind) => kind switch
    {
        "guard" => "Dobermann", "endo" => "Endo", "ecto" => "Ecto", _ => kind
    };
    private static string NpcName(LevelNpc guard) => $"{NpcKindTitle(guard.Kind)} {guard.Id}";
    private static string NpcPosition(int x, int y) => $"X {x}   Y {y}";

    // Keep an ID instead of an object reference. Undo/redo replaces the design.
    partial void RefreshNpcs()
    {
        var guard = NpcSelected;
        if (guard is null)
        {
            guard = design.Npcs.FirstOrDefault();
            npcId = guard?.Id ?? 0;
            npcPoint = -1;
            npcTool = NpcTool.Route;
        }
        int count = guard?.Route.Count ?? 0;
        npcPoint = count == 0 ? -1 : npcPoint < 0 || npcPoint >= count ? count - 1 : npcPoint;
        if (!NpcMode || (npcTool is NpcTool.MovePoint or NpcTool.Insert && count == 0)) npcTool = NpcTool.Route;
        npcCount.Text = $"{design.Npcs.Count} / {LevelDesign.MaxNpcs}";
        npcPointCount.Text = $"{count} / {LevelDesign.MaxRoute}";
        npcAdd.IsEnabled = design.Npcs.Count < LevelDesign.MaxNpcs;
        Grid.SetColumn(npcAdd, guard is null ? 0 : 1);
        Grid.SetColumnSpan(npcAdd, guard is null ? 2 : 1);
        npcAdd.Content = guard is null ? T("+ Bewaker kiezen ▾", "+ Choose a guard ▾") :
            npcTool == NpcTool.Place ? T("Annuleren", "Cancel") : T("+ Nieuw ▾", "+ New ▾");
        npcPicker.Visibility = guard is null ? Visibility.Collapsed : Visibility.Visible;
        npcControls.Visibility = guard is null ? Visibility.Collapsed : Visibility.Visible;
        npcPointControls.Visibility = count == 0 ? Visibility.Collapsed : Visibility.Visible;
        npcClear.IsEnabled = count > 0;
        npcSuggest.Visibility = count == 0 ? Visibility.Visible : Visibility.Collapsed;
        npcBehavior.Text = count == 0 ? T("Houdt de wacht op de stip.", "Stands guard at the dot.")
            : T($"Heen en terug  ·  {PatrolDistance(guard!):N0} m", $"Round trip  ·  {PatrolDistance(guard!):N0} m");
        npcPointCount.ToolTip = npcBehavior.Text;
        npcFilling = true;
        try
        {
            npcPicker.ItemsSource = design.Npcs.Select(n => $"{NpcName(n)}  ({n.X}, {n.Y})").ToArray();
            npcPicker.SelectedIndex = guard is null ? -1 : design.Npcs.IndexOf(guard);
            npcPoints.ItemsSource = guard?.Route.Select((p, i) =>
                $"{T("Punt", "Point")} {i + 1}   ·   {NpcPosition(p.X, p.Y)}").ToArray();
            npcPoints.SelectedIndex = npcPoint;
        }
        finally { npcFilling = false; }

        MarkTool(npcAdd, guard is null || npcTool == NpcTool.Place);
        MarkTool(npcMove, npcTool == NpcTool.Move);
        MarkTool(npcMovePoint, npcTool == NpcTool.MovePoint);
        MarkTool(npcInsert, npcTool == NpcTool.Insert);
        npcHint.Text = guard is null && design.Spawn is null
            ? T("Teken eerst land. Rechtsklik daarna op een vrij vak om een bewaker te kiezen.",
                "Draw land first. Then right-click an open tile to choose a guard.")
            : (guard is null ? NpcTool.Place : npcTool) switch
        {
            NpcTool.Place => T($"Klik op vrij land voor een {NpcKindTitle(npcNext)}. Rechtsklik om een bewaker te kiezen.",
                               $"Click open land to place a {NpcKindTitle(npcNext)}. Right-click to choose a guard."),
            NpcTool.Move => T("Klik op de nieuwe plek voor deze bewaker. De routepunten blijven staan.",
                              "Click a new spot for this guard. Its waypoints stay in place."),
            NpcTool.Insert => T($"Klik op land om een punt vóór punt {npcPoint+1} in te voegen.",
                $"Click land to insert a waypoint before point {npcPoint+1}."),
            NpcTool.MovePoint => T($"Klik op de nieuwe plek voor punt {npcPoint + 1}.", $"Click a new spot for point {npcPoint + 1}."),
            _ => T("Klik op land voor een routepunt. Klik op een stip om te wisselen. Rechtsklik voor een nieuwe bewaker.",
                   "Click land to add a waypoint. Click a dot to switch guards. Right-click for a new guard.")
        };
    }

    private void NpcToggle(NpcTool tool)
    {
        ClearRoutePreview();
        npcTool = npcTool == tool ? NpcTool.Route : tool;
        RefreshNpcs();
        Status(npcHint.Text);
    }

    private void NpcSelect(LevelNpc guard, int point = -1)
    {
        npcId = guard.Id;
        npcPoint = point;
        npcTool = NpcTool.Route;
        if (!NpcMode) SelectNpcMode();
        else Redraw();
        Status(NpcName(guard) + "   ·   " + NpcPosition(guard.X, guard.Y));
    }

    private void NpcChange(LevelNpc guard, int point, Action edit)
    {
        if (!NpcMode) SelectNpcMode();
        npcId = guard.Id;
        npcPoint = point;
        npcTool = NpcTool.Route;
        Change(edit);
    }

    private string? NpcPlacementError(LevelCell cell, LevelNpc? moving = null)
    {
        if ((uint)cell.X < LevelDesign.Size && (uint)cell.Y < LevelDesign.Size && design.Land[cell.Y][cell.X] == 'X')
            return T("Hier staat een kist.", "A crate is already here.");
        if (!design.IsLand(cell.X, cell.Y)) return T("Teken hier eerst land.", "Draw land here first.");
        if (design.Spawn == cell) return T("Dit is het startpunt van de speler.", "This is the player spawn.");
        if (design.Npcs.Any(n => n != moving && n.X == cell.X && n.Y == cell.Y))
            return T("Hier staat al een bewaker.", "A guard is already here.");
        if (moving is null && design.Npcs.Count >= LevelDesign.MaxNpcs)
            return T($"Maximaal {LevelDesign.MaxNpcs} bewakers.", $"Up to {LevelDesign.MaxNpcs} guards.");
        return null;
    }

    private void NpcPlace(LevelCell cell, string kind)
    {
        if (NpcPlacementError(cell) is { } error) { Status(error); return; }
        int id = 1;
        while (design.Npcs.Any(n => n.Id == id)) id++;
        var guard = new LevelNpc { Id = id, Kind = kind, X = cell.X, Y = cell.Y };
        npcNext = kind;
        NpcChange(guard, -1, () => design.Npcs.Add(guard));
        Status(T("Bewaker geplaatst. Klik op land voor het eerste routepunt.",
                 "Guard placed. Click land for the first waypoint."));
    }

    private void NpcRemove(LevelNpc guard)
    {
        NpcChange(guard, -1, () => design.Npcs.Remove(guard));
        Status(T("Bewaker en route verwijderd.", "Guard and route removed."));
    }

    private void NpcRemovePoint()
    {
        if (NpcSelected is not { } guard || npcPoint < 0) return;
        int at = npcPoint;
        var before = at == 0 ? new LevelCell(guard.X, guard.Y) : guard.Route[at - 1];
        if (at + 1 < guard.Route.Count && (before == guard.Route[at+1] ||
            !LevelNpcPaths.Clear(design,before,guard.Route[at+1])))
        {
            Status(T("Deze bocht houdt de route begaanbaar. Verplaats het punt of verwijder eerst het volgende punt.",
                "This bend keeps the route walkable. Move it or remove the next point first."));
            return;
        }
        NpcChange(guard, Math.Min(at, guard.Route.Count - 2), () => guard.Route.RemoveAt(at));
        Status(T("Routepunt verwijderd.", "Waypoint removed."));
    }

    private void NpcChoices(ContextMenu menu, Action<string> select)
    {
        foreach (string kind in NpcKinds)
        {
            string size = kind == "guard" ? T("groot", "large") : T("klein", "small");
            var item = new MenuItem { Header = NpcKindTitle(kind) + "   ·   " + size };
            item.Click += (_, _) => select(kind);
            menu.Items.Add(item);
        }
    }

    private ContextMenu NpcChoiceMenu()
    {
        var menu = new ContextMenu { PlacementTarget = npcAdd, Placement = PlacementMode.Bottom };
        NpcChoices(menu, kind =>
        {
            npcNext = kind;
            npcTool = NpcTool.Place;
            RefreshNpcs();
            Status(npcHint.Text);
        });
        return menu;
    }

    private ContextMenu NpcMenu(LevelCell cell, LevelNpc? hit)
    {
        var menu = new ContextMenu { PlacementTarget = board, Placement = PlacementMode.MousePoint };
        void Item(string text, Action action, bool enabled = true)
        {
            var item = new MenuItem { Header = text, IsEnabled = enabled };
            item.Click += (_, _) => action();
            menu.Items.Add(item);
        }
        if (hit is not null)
        {
            Item(NpcName(hit) + "   ·   " + T("Route bewerken", "Edit route"), () => NpcSelect(hit));
            Item(T("Bewaker verplaatsen", "Move guard"), () => { NpcSelect(hit); NpcToggle(NpcTool.Move); });
            Item(T("Bewaker verwijderen", "Remove guard"), () => NpcRemove(hit));
        }
        else
        {
            string? error = NpcPlacementError(cell);
            Item(error ?? T("Bewaker plaatsen", "Place guard"), () => { }, false);
            if (error is null) NpcChoices(menu, kind => NpcPlace(cell, kind));
            if (design.IsLand(cell.X, cell.Y) && design.Spawn != cell)
            {
                menu.Items.Add(new Separator());
                Item(T("Kist plaatsen", "Place crate"), () => PlaceCrate(cell.X, cell.Y));
            }
            if (NpcMode && NpcSelected is { } guard && design.IsLand(cell.X, cell.Y))
                Item(T($"Routepunt voor {NpcName(guard)}", $"Waypoint for {NpcName(guard)}"),
                     () => ApplyNpcEdit(guard, cell, NpcTool.Route), guard.Route.Count < LevelDesign.MaxRoute);
        }
        return menu;
    }

    // Keep adjacent dots separate and leave the spawn and crate symbols clear.
    private double NpcRadius(LevelNpc guard)
    {
        bool Near(int x, int y) => Math.Abs(guard.X - x) <= 1 && Math.Abs(guard.Y - y) <= 1;
        if (design.Spawn is { } start && Near(start.X, start.Y) ||
            design.Npcs.Any(n => n != guard && Near(n.X, n.Y))) return .47;
        for (int y = guard.Y - 1; y <= guard.Y + 1; y++)
            for (int x = guard.X - 1; x <= guard.X + 1; x++)
                if ((uint)x >= LevelDesign.Size || (uint)y >= LevelDesign.Size || design.Land[y][x] == 'X')
                    return .47;
        return .78;
    }

    private LevelNpc? NpcHit(int x, int y)
    {
        var exact = design.Npcs.Find(n => n.X == x && n.Y == y);
        if (exact is not null || !board.IsMouseOver || npcCellSize <= 0) return exact;
        var mouse = Mouse.GetPosition(board);
        double gx = mouse.X / npcCellSize, gy = mouse.Y / npcCellSize;
        if (Math.Floor(gx) != x || Math.Floor(gy) != y) return null;
        return design.Npcs.Find(n => double.Hypot(gx - n.X - .5, gy - n.Y - .5) <= NpcRadius(n));
    }

    partial void DrawNpcs(Canvas canvas, double cell)
    {
        npcCellSize = cell;
        if (design.Npcs.Count == 0) return;
        Point Center(int x, int y) => new((x + .5) * cell, (y + .5) * cell);
        var ink = new SolidColorBrush(Color.FromRgb(25, 16, 40));
        var dot = new SolidColorBrush(Color.FromRgb(255, 108, 108));
        var route = new SolidColorBrush(Color.FromRgb(188, 185, 255));
        var focus = NpcMode ? NpcSelected : null;
        void Marker(Shape shape, Point center, double radius, Brush fill, Brush rim, double stroke)
        {
            shape.Width = shape.Height = radius * 2;
            shape.Stroke = rim;
            shape.StrokeThickness = stroke;
            shape.Fill = fill;
            shape.IsHitTestVisible = false;
            Canvas.SetLeft(shape, center.X - radius);
            Canvas.SetTop(shape, center.Y - radius);
            canvas.Children.Add(shape);
        }
        void DrawRoute(LevelNpc guard, bool active)
        {
            if (guard.Route.Count == 0) return;
            var points = new PointCollection { Center(guard.X, guard.Y) };
            foreach (var p in guard.Route) points.Add(Center(p.X, p.Y));
            points.Freeze();
            canvas.Children.Add(new Polyline { Points = points, Stroke = ink,
                StrokeThickness = active ? 6 : 4, StrokeLineJoin = PenLineJoin.Round,
                Opacity = active ? .96 : .66, IsHitTestVisible = false });
            canvas.Children.Add(new Polyline { Points = points, Stroke = active ? route : Brushes.White,
                StrokeThickness = active ? 3 : 2, StrokeLineJoin = PenLineJoin.Round, Opacity = active ? 1 : .75,
                StrokeDashArray = active ? null : new DoubleCollection { 3, 2 }, IsHitTestVisible = false });
            if (!active) return;
            for (int i = 0; i < guard.Route.Count; ++i)
            {
                bool selected = i == npcPoint;
                Marker(new Rectangle(), points[i + 1], cell * (selected ? .43 : .33),
                    selected ? Brushes.Gold : Brushes.White, ink, 2);
            }
        }
        if (npcOverview.IsChecked == true)
            foreach (var n in design.Npcs)
                if (n != focus) DrawRoute(n, false);
        if (focus is not null) DrawRoute(focus, true);
        foreach (var n in design.Npcs)
        {
            Point center = Center(n.X, n.Y);
            double radius = NpcRadius(n) * cell;
            Marker(new Ellipse(), center, radius, dot, n == focus ? Brushes.White : ink, n == focus ? 2.5 : 2);
        }
    }

    private bool TrySelectNpc(int x, int y)
    {
        if (NpcHit(x, y) is not { } hit) return false;
        NpcSelect(hit);
        return true;
    }

    partial void ClickNpcCell(int x, int y, bool secondary)
    {
        var cell = new LevelCell(x, y);
        var hit = NpcHit(x, y);
        if (secondary) { NpcMenu(cell, hit).IsOpen = true; return; }
        if (hit is not null) { NpcSelect(hit); return; }
        if (NpcSelected is not { } guard || npcTool == NpcTool.Place)
        {
            NpcPlace(cell, npcNext);
            return;
        }
        int existing = guard.Route.IndexOf(cell);
        if (existing >= 0 && npcTool == NpcTool.Route) { NpcSelect(guard, existing); return; }
        ApplyNpcEdit(guard,cell,npcTool);
    }
}
