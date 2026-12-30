namespace SlySdk.Native;

internal static class LevelNpcPaths
{
    private const int Size = LevelDesign.Size;
    private static readonly LevelCell[] Directions = [new(1,0), new(0,1), new(-1,0), new(0,-1)];

    // Breadth-first search. Four neighbours rule out shortcuts between touching
    // corners. The predecessor array doubles as a cheap reachability map.
    internal static int[] Flood(LevelDesign level, LevelCell start, LevelCell? goal = null)
    {
        int[] previous = new int[Size*Size];
        Array.Fill(previous,-1);
        if (!level.IsLand(start.X,start.Y)) return previous;
        var queue = new Queue<LevelCell>();
        previous[Index(start)] = Index(start);
        queue.Enqueue(start);
        while (queue.TryDequeue(out var here))
        {
            if (here == goal) break;
            foreach (var step in Directions)
            {
                var next = new LevelCell(here.X + step.X, here.Y + step.Y);
                if (!level.IsLand(next.X,next.Y) || previous[Index(next)] >= 0) continue;
                previous[Index(next)] = Index(here);
                queue.Enqueue(next);
            }
        }
        return previous;
    }

    internal static int Index(LevelCell cell) => cell.Y*Size+cell.X;

    // Store ordinary v1 waypoints only. Greedily skip visible points using the
    // same bidirectional collision test as the reader and the terrain tools.
    internal static List<LevelCell>? Plan(LevelDesign level, LevelCell start, LevelCell end, bool detours = true)
    {
        if (start == end || !level.IsLand(end.X,end.Y)) return null;
        if (Clear(level,start,end)) return [end];
        if (!detours) return null;
        var previous = Flood(level,start,end);
        if (previous[Index(end)] < 0) return null;
        var reverse = new List<LevelCell>();
        for (int i = Index(end); i != Index(start); i = previous[i])
            reverse.Add(new(i%Size,i/Size));
        var result = new List<LevelCell>();
        for (int i = reverse.Count - 1; i >= 0;)
        {
            int next = 0;
            while (next < i && !Clear(level,start,reverse[next])) next++;
            result.Add(start = reverse[next]);
            if (result.Count > LevelDesign.MaxRoute) break;
            i = next-1;
        }
        return result;
    }

    // The guard walks each segment both ways. Removing a tile must be checked
    // against the whole segment, including the space between its end points.
    internal static bool CanWalk(LevelDesign design, LevelNpc npc, LevelCell? blocked = null)
    {
        var from = new LevelCell(npc.X, npc.Y);
        if (!Clear(design, from, from, blocked)) return false;
        foreach (var to in npc.Route)
        {
            if (from == to || !Clear(design, from, to, blocked)) return false;
            from = to;
        }
        return true;
    }

    // Traverse the grid from centre to centre. Compare crossing times as
    // integers so an exact corner checks both adjacent tiles in either direction.
    internal static bool Clear(LevelDesign design, LevelCell from, LevelCell to, LevelCell? blocked = null)
    {
        bool Land(int x, int y) => (uint)x < LevelDesign.Size && (uint)y < LevelDesign.Size &&
            blocked != new LevelCell(x, y) && design.IsLand(x, y);
        int x = from.X, y = from.Y;
        if (!Land(x, y) || !Land(to.X, to.Y)) return false;
        int dx = Math.Abs(to.X - x), dy = Math.Abs(to.Y - y);
        int sx = Math.Sign(to.X - x), sy = Math.Sign(to.Y - y);
        int nextX = dy, nextY = dx;
        while (x != to.X || y != to.Y)
        {
            bool stepX = nextX <= nextY, stepY = nextY <= nextX;
            if (stepX && stepY && (!Land(x + sx, y) || !Land(x, y + sy))) return false;
            if (stepX) { x += sx; nextX += 2 * dy; }
            if (stepY) { y += sy; nextY += 2 * dx; }
            if (!Land(x, y)) return false;
        }
        return true;
    }
}
