namespace SlySdk.Native;

internal enum LevelLayout { Islands, Canals, Courtyard }

// Parameters belong to the authoring session. Only regular, editable v1 tiles,
// guard positions and waypoints are stored in the .slyn and passed to F5.
internal static class LevelDesignGenerator
{
    internal const int MaxGuards = 8, MaxCrates = 24;
    internal static LevelDesign Create(LevelLayout layout, int seed, int guards, int crates)
    {
        if ((uint)guards > MaxGuards || (uint)crates > MaxCrates || !Enum.IsDefined(layout))
            throw new ArgumentOutOfRangeException();
        var random = new Random(seed);
        const int size = LevelDesign.Size;
        var grid = Enumerable.Range(0,size).Select(_ => new string('.',size).ToCharArray()).ToArray();
        void Fill(int x, int y, int rx, int ry)
        {
            for (int j = Math.Max(1,y-ry); j <= Math.Min(size-2,y+ry); ++j)
                Array.Fill(grid[j],'#',Math.Max(1,x-rx),Math.Min(size-2,x+rx)-Math.Max(1,x-rx)+1);
        }
        void Connect(LevelCell a, LevelCell b, int width)
        {
            int length = Math.Max(Math.Abs(a.X-b.X), Math.Abs(a.Y-b.Y));
            for (int i=0; i<=length; i++)
                Fill(a.X+(b.X-a.X)*i/length, a.Y+(b.Y-a.Y)*i/length, width,width);
        }

        // Every room includes a protected 9 x 9 core. Island lobes, lanes and
        // access ramps all overlap a core or an existing continuous corridor.
        var rooms = new LevelCell[9];
        for (int i=0; i<rooms.Length; i++)
        {
            int x = 12 + 20*(i%3), y = 12 + 20*(i/3);
            int spread = layout switch { LevelLayout.Islands => 3, LevelLayout.Canals => 1, _ => 0 };
            x += random.Next(-spread,spread+1);
            y += random.Next(-spread,spread+1);
            rooms[i] = new(x,y);
            if (layout == LevelLayout.Islands)
            {
                Fill(x,y,4,4);
                for (int k=0; k<5; k++)
                {
                    int cx = x+random.Next(-4,5), cy = y+random.Next(-4,5);
                    int r = random.Next(4,7);
                    for (int j=-r; j<=r; j++) Fill(cx,cy+j,(int)Math.Sqrt(r*r-j*j),0);
                }
            }
            else if (layout == LevelLayout.Canals)
            {
                Fill(x,y,random.Next(6,9),random.Next(6,9));
                Fill(x+random.Next(-3,4),y,2,9);
            }
            else
            {
                int radius = i == 4 ? 9 : random.Next(5,9);
                Fill(x,y,radius,4);
                Fill(x,y,4,radius);
                if (i%2 == 0) Fill(x,y,radius-1,radius-1);
            }
        }

        // A connected perimeter, with a different approach to the centre.
        int[] ring = [0,1,2,5,8,7,6,3,0];
        for (int i=0; i<ring.Length-1; i++)
            Connect(rooms[ring[i]],rooms[ring[i+1]],layout == LevelLayout.Courtyard ? 2 : 1);
        int[] spokes = layout == LevelLayout.Islands ? [0,2,6,8] : [1,3,5,7];
        int skip = layout == LevelLayout.Courtyard ? -1 : random.Next(spokes.Length);
        for (int i=0; i<spokes.Length; i++)
            if (i != skip) Connect(rooms[4],rooms[spokes[i]],layout == LevelLayout.Courtyard ? 3 : 1);

        var design = new LevelDesign {
            Base = layout == LevelLayout.Courtyard ? "empty" : "water",
            Land = grid.Select(r => new string(r)).ToArray(), Spawn = rooms[7]
        };
        // One guard per room. Reserve the entire southern starting area.
        int[] posts = [0,1,2,3,4,5,6,8];
        random.Shuffle(posts);
        for (int i=0; i<guards; i++)
        {
            var c = rooms[posts[i]];
            int a = random.Next(2) == 1 ? 3 : -3, b = random.Next(2) == 1 ? 3 : -3;
            design.Npcs.Add(new LevelNpc {
                Id = i+1, Kind = (i%3) switch { 0 => "guard", 1 => "endo", _ => "ecto" },
                X = c.X-a, Y = c.Y+b, Route = [new(c.X-a,c.Y-b),new(c.X+a,c.Y-b),new(c.X+a,c.Y+b)]
            });
        }
        if (crates == 0) return design;
        var candidates = new List<LevelCell>();
        foreach (var room in rooms)
            for (int y=-5; y<=5; y++)
            for (int x=-5; x<=5; x++)
                if (room != design.Spawn || Math.Abs(x)>3 || Math.Abs(y)>3) candidates.Add(new(room.X+x,room.Y+y));
        // A full ring of walkable neighbours guarantees that a new crate can
        // never close a passage. Paint also checks the entire patrol geometry.
        var spots = candidates.ToArray();
        random.Shuffle(spots);
        foreach (var p in spots)
        {
            bool open = true;
            for (int y=p.Y-1; y<=p.Y+1 && open; y++)
            for (int x=p.X-1; x<=p.X+1; x++)
                if (!design.IsLand(x,y)) { open = false; break; }
            if (open && design.Paint(p,'X') && --crates == 0) break;
        }
        return design;
    }
}
