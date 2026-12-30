using System.Windows;
using System.Windows.Controls;
using System.Windows.Media;
using System.Windows.Shapes;

namespace SlySdk.Native;

internal sealed partial class LevelDesignWindow
{
    private readonly CheckBox npcDetours = new() { IsChecked=true };
    private readonly Button npcInsert = new(), npcSuggest = new();
    private readonly Polyline previewSegment = new() { IsHitTestVisible=false, StrokeThickness=4,
        StrokeDashArray=new DoubleCollection { 2,1 }, StrokeLineJoin=PenLineJoin.Round, Stroke=Brushes.MidnightBlue };
    private readonly Rectangle previewCell = new() { IsHitTestVisible=false, Width=CellWidth, Height=CellWidth,
        Stroke=Brushes.White, StrokeThickness=2 };
    private LevelCell? previewTarget;

    private static double PatrolDistance(LevelNpc guard)
    {
        double cells = 0;
        var here = new LevelCell(guard.X,guard.Y);
        foreach (var p in guard.Route)
        {
            cells += double.Hypot(p.X-here.X,p.Y-here.Y);
            here = p;
        }
        return cells*4; // Two metres per tile, out and back.
    }

    private sealed record RouteChange(List<LevelCell> Route, List<LevelCell> Preview, int Selected, int Bends);

    // Rebuild only the affected legs. Both the hover preview and the click
    // use this same plan. Nothing changes when the new path exceeds v1 limits.
    private RouteChange? PlanNpcEdit(LevelNpc guard, LevelCell cell, NpcTool mode, out string error)
    {
        bool moveGuard = mode == NpcTool.Move, movePoint = mode == NpcTool.MovePoint;
        int at = moveGuard ? 0 : mode == NpcTool.Route ? guard.Route.Count : npcPoint;
        error = T("Kies een ander vak.","Choose another tile.");
        if (at < 0 || !design.IsLand(cell.X,cell.Y))
        {
            error = T("Kies land zonder kist.","Choose land without a crate.");
            return null;
        }
        if (moveGuard && NpcPlacementError(cell,guard) is { } problem) { error=problem; return null; }

        var path = guard.Route.GetRange(0,at);
        var start = moveGuard ? cell : at == 0 ? new LevelCell(guard.X,guard.Y) : path[^1];
        var preview = new List<LevelCell> { start };
        bool detours = npcDetours.IsChecked == true;
        string obstruction = detours
            ? T("Geen wandelpad. Verbind de stukken land of verwijder een kist.",
                "No walking path. Connect the terrain or remove a crate.")
            : T("Geen rechte verbinding. Zet ‘Automatisch om obstakels’ aan of voeg een tussenpunt toe.",
                "No direct path. Enable ‘Avoid obstacles automatically’ or add a waypoint.");
        int bends = 0;
        bool Append(LevelCell destination)
        {
            if (LevelNpcPaths.Plan(design,preview[^1],destination,detours) is not { } leg) return false;
            path.AddRange(leg);
            preview.AddRange(leg);
            bends += leg.Count-1;
            return true;
        }
        if (!moveGuard)
        {
            if (start == cell) return null;
            if (!Append(cell)) { error=obstruction; return null; }
        }
        int selected = path.Count-1;
        int next = at + (movePoint ? 1 : 0);
        if (next < guard.Route.Count)
        {
            if (guard.Route[next] == cell) return null;
            if (!Append(guard.Route[next])) { error=obstruction; return null; }
            path.AddRange(guard.Route.Skip(next+1));
        }
        if (path.Count > LevelDesign.MaxRoute)
        {
            error = T($"Deze route vergt meer dan {LevelDesign.MaxRoute} punten. Kies een korter traject.",
                $"This route needs more than {LevelDesign.MaxRoute} points. Choose a shorter path.");
            return null;
        }
        if (moveGuard) selected = npcPoint+bends;
        error = "";
        return new(path,preview,selected,bends);
    }

    private void ApplyNpcEdit(LevelNpc guard, LevelCell cell, NpcTool mode)
    {
        if (PlanNpcEdit(guard,cell,mode,out var error) is not { } plan) { Status(error); return; }
        NpcChange(guard,plan.Selected,() =>
        {
            if (mode == NpcTool.Move) { guard.X=cell.X; guard.Y=cell.Y; }
            guard.Route = plan.Route;
        });
        var label = mode == NpcTool.Move ? NpcName(guard) :
            T($"Punt {plan.Selected+1} van {guard.Route.Count}",$"Point {plan.Selected+1} of {guard.Route.Count}");
        if (plan.Bends > 0) label += T($"  ·  Extra bochten  {plan.Bends}",$"  ·  Extra bends  {plan.Bends}");
        Status(label+"  ·  "+NpcPosition(cell.X,cell.Y));
    }

    private void SuggestPatrol()
    {
        if (NpcSelected is not { Route.Count:0 } guard) return;
        var origin = new LevelCell(guard.X,guard.Y);
        int[] connected = LevelNpcPaths.Flood(design,origin);
        // Prefer a nearby, clear destination. Small islands still get a short
        // patrol, and a one-cell island reports why no suggestion is possible.
        var candidates = Enumerable.Range(0,connected.Length).Where(i => connected[i] >= 0)
            .Select(i => new LevelCell(i%Size,i/Size))
            .Where(p => p != origin && p != design.Spawn && !design.Npcs.Any(n => n.X == p.X && n.Y == p.Y))
            .OrderBy(p => Math.Abs(9-double.Hypot(p.X-origin.X,p.Y-origin.Y)));
        foreach (var p in candidates)
        {
            if (PlanNpcEdit(guard,p,NpcTool.Route,out _) == null) continue;
            ApplyNpcEdit(guard,p,NpcTool.Route);
            return;
        }
        Status(T("Geen vrij routepunt bereikbaar. Teken meer land.","No open waypoint is reachable. Draw more land."));
    }

    private void ClearRoutePreview()
    {
        previewTarget = null;
        board.Children.Remove(previewCell);
        board.Children.Remove(previewSegment);
    }

    private void PreviewNpcCell(LevelCell cell)
    {
        if (previewTarget == cell) return;
        ClearRoutePreview();
        previewTarget = cell;
        if (NpcHit(cell.X,cell.Y) != null) return;
        bool valid;
        if (NpcSelected is not { } guard || npcTool == NpcTool.Place)
            valid = NpcPlacementError(cell) == null;
        else
        {
            if (npcTool == NpcTool.Route && guard.Route.Contains(cell)) return;
            var change = PlanNpcEdit(guard,cell,npcTool,out _);
            valid = change != null;
            if (change is { Preview.Count: > 1 })
            {
                previewSegment.Points = new PointCollection(change.Preview.Select(p =>
                    new Point((p.X+.5)*CellWidth,(p.Y+.5)*CellWidth)));
                board.Children.Add(previewSegment);
            }
        }
        previewCell.Fill = valid ? Brushes.Gold : Brushes.Crimson;
        Canvas.SetLeft(previewCell,cell.X*CellWidth);
        Canvas.SetTop(previewCell,cell.Y*CellWidth);
        board.Children.Add(previewCell);
    }
}
