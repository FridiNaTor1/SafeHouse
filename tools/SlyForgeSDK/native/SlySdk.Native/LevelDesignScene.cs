using System.IO;
using System.Windows;
using System.Windows.Media;
using System.Windows.Media.Imaging;
using System.Windows.Media.Media3D;

namespace SlySdk.Native;

// v1 mirrors Sly3-Release/level_floor.h. The renderer uses +Y up, the
// native world +Z up. Its centimetres map to metres here, Z = -world Y.
internal sealed partial record LevelDesignScene(Model3DGroup Ground,Model3DGroup Paths,
    Model3DGroup Markers,Rect3D PlayArea,bool UsesKitCrate)
{
    internal const double Bottom = -4, Floor = 0, CrateTop = 2, Water = -.95;
    private static readonly Vector3D East = new(2,0,0), North = new(0,0,-2), Up = new(0,1,0);
    private static readonly Vector3D[] Edges = [East,North,-East,-North];
    private static readonly LevelCell[] Adjacent = [new(0,1),new(1,0),new(0,-1),new(-1,0)];
    private static readonly int[] VertexLight = [117,96,104,128];
    private enum Surface { Paving, Wall, Timber }
    private static readonly Lazy<Model3DGroup?> KitCrate = new(ReadKitCrate);

    internal static Point3D Centre(LevelCell tile) => new((tile.X-32)*2,Floor,(tile.Y-32)*2);

    internal static LevelDesignScene Build(LevelDesign data,byte[]? profile = null)
    {
        var env=profile==null ? null : System.Text.Json.Nodes.JsonNode.Parse(profile)!.AsObject();
        bool sea = env==null ? data.Base=="water" : LevelAtmosphere.Flag(env,"water");
        var grade = env==null ? new AtmosphereSample.Grade(1,1,1,0) : AtmosphereSample.Grade.From(env);
        var ground = new Model3DGroup();
        var paths = new Model3DGroup();
        var pins = new Model3DGroup();
        var bounds = Rect3D.Empty;
        var batches = new Dictionary<(Surface Kind,int Face),MeshGeometry3D>();
        int count = data.Land.Sum(r => r.Count(c => c=='X'));
        // Normal projects share one frozen Design Kit model. The same native
        // timber quads handle compact distributions and extreme crate counts.
        var crate = count is > 0 and <= 128 ? KitCrate.Value : null;
        // The native wall and paving textures already carry their shading.
        // Opaque diffuse faces also write depth in WPF's software renderer.
        ground.Children.Add(new AmbientLight(Colors.White));
        if (sea)
        {
            var water = new MeshGeometry3D();
            if (env == null) Quad(water,new(-240,Water,240),East*240,North*240,0,0,1,1);
            else if (env["waterAreas"] is System.Text.Json.Nodes.JsonArray { Count:>0 } areas)
            {
                for (int i=0;i<areas.Count;i+=5)
                {
                    double At(int offset) => areas[i+offset]!.GetValue<double>()/100;
                    Plane(At(0),At(1),At(2),At(3),At(4));
                }
            }
            else
            {
                var c=env["waterCenter"]?.AsArray();
                var s=env["waterHalfSize"]?.AsArray();
                Plane(c?[0]!.GetValue<double>()/100 ?? 0,c?[1]!.GetValue<double>()/100 ?? 0,
                    c?[2]!.GetValue<double>()/100 ?? 0,s?[0]!.GetValue<double>()/100 ?? 24,s?[1]!.GetValue<double>()/100 ?? 24);
            }
            ground.Children.Add(new GeometryModel3D(water,env==null ? WaterMaterial.Value :
                new DiffuseMaterial(AtmosphereSample.Sea(env))));
            void Plane(double x,double y,double z,double rx,double ry) =>
                Quad(water,new(x-rx,z,-y+ry),East*rx,North*ry,0,0,1,1);
        }
        for (int y=0; y<LevelDesign.Size; y++)
        for (int x=0; x<LevelDesign.Size; x++)
        {
            char cell = data.Land[y][x];
            if (cell == '.') continue;
            Point3D centre = Centre(new(x,y));
            Point3D p = centre - (East+North)*.5;
            bounds.Union(new Rect3D(p.X,Bottom,p.Z-2,2,8,2));
            double u = (x%2)*.5, v = (y%2)*.5;
            if (cell == 'X' && crate != null)
            {
                var item = new Model3DGroup { Transform = new TranslateTransform3D(centre.X,0,centre.Z) };
                item.Children.Add(crate);
                ground.Children.Add(item);
            }
            else if (cell == 'X')
                Quad(Batch(Surface.Timber),p+Up*CrateTop,East,North,0,0,1,1);
            else Quad(Batch(Surface.Paving),p,East,North,u,v,.5,.5);
            Quad(Batch(Surface.Wall),p+North+Up*Bottom,East,-North,u,v,.5,.5);
            for (int i=0; i<4; i++)
            {
                int nx = x+Adjacent[i].X, ny = y+Adjacent[i].Y;
                char next = (uint)nx<LevelDesign.Size && (uint)ny<LevelDesign.Size ? data.Land[ny][nx] : '.';
                if (cell == 'X' && crate == null && next != 'X')
                    Quad(Batch(Surface.Timber,i),p,Edges[i],Up*CrateTop,0,0,1,1);
                if (next == '.') Quad(Batch(Surface.Wall,i),p+Up*Bottom,Edges[i],Up*-Bottom,0,0,.5,1);
                p += Edges[i];
            }
        }
        // Wall tint follows the terrain base, independently of visible water.
        foreach (var (key,mesh) in batches)
            ground.Children.Add(new GeometryModel3D(mesh,Texture(key.Kind,key.Face,data.Base=="water",grade)));
        if (bounds.IsEmpty) bounds = new(-65,Bottom,-65,128,8,128);
        AddMarkers(data,pins,paths);
        ground.Freeze();
        paths.Freeze();
        pins.Freeze();
        return new(ground,paths,pins,bounds,crate != null);

        MeshGeometry3D Batch(Surface kind,int face = -1)
        {
            var key = (kind,face);
            if (!batches.TryGetValue(key,out var batch)) batches[key] = batch = new MeshGeometry3D();
            return batch;
        }
    }

    private static void Quad(MeshGeometry3D mesh,Point3D p,Vector3D right,Vector3D up,
        double u,double v,double width,double height)
    {
        int i = mesh.Positions.Count;
        mesh.Positions.Add(p);
        mesh.Positions.Add(p+right);
        mesh.Positions.Add(p+right+up);
        mesh.Positions.Add(p+up);
        mesh.TextureCoordinates.Add(new(u,v+height));
        mesh.TextureCoordinates.Add(new(u+width,v+height));
        mesh.TextureCoordinates.Add(new(u+width,v));
        mesh.TextureCoordinates.Add(new(u,v));
        mesh.TriangleIndices.Add(i); mesh.TriangleIndices.Add(i+1); mesh.TriangleIndices.Add(i+2);
        mesh.TriangleIndices.Add(i); mesh.TriangleIndices.Add(i+2); mesh.TriangleIndices.Add(i+3);
    }

    private static Model3DGroup? ReadKitCrate()
    {
        try
        {
            string path = Path.Combine(AppContext.BaseDirectory,"Assets","Models","wooden-crate.glb");
            if (!File.Exists(path)) return null;
            var model = new Model3DGroup();
            foreach (var part in GltfModels.Read(File.ReadAllBytes(path)))
            {
                Brush paint = part.BaseColor is { } texture
                    ? new ImageBrush(texture.Pixels) { TileMode=texture.Tiling } : new SolidColorBrush(part.Color);
                model.Children.Add(new GeometryModel3D(part.Geometry,new DiffuseMaterial(paint)));
            }
            var b = model.Bounds;
            if (b.IsEmpty || Math.Min(b.SizeX,Math.Min(b.SizeY,b.SizeZ)) < .0001) return null;
            var m = Matrix3D.Identity;
            m.Translate(new(-b.X-b.SizeX/2,-b.Y,-b.Z-b.SizeZ/2));
            m.Scale(new(2/b.SizeX,CrateTop/b.SizeY,2/b.SizeZ));
            model.Transform = new MatrixTransform3D(m);
            model.Freeze();
            return model;
        }
        catch (Exception ex) when (ex is IOException or InvalidOperationException or UnauthorizedAccessException
            or ArgumentException or System.Text.Json.JsonException or NotSupportedException or InvalidDataException)
        {
            return null;
        }
    }

    // Match the native 128 px paving, cut-stone courses and cross bracing.
    // WPF has no vertex colour channel, so each wall orientation bakes the
    // interpolation from the native low/high packed RGB multipliers.
    private static Material Texture(Surface kind,int face,bool sea,AtmosphereSample.Grade grade)
    {
        const int size = 128;
        var pixels = new byte[size*size*4];
        int top = face >= 0 ? VertexLight[face] : kind == Surface.Wall ? 64 : 128;
        int bottom = kind == Surface.Timber ? 0x4B4B4B : sea ? 0x50392D : 0x434242;
        for (int y=0; y<size; y++)
        {
            double t = face < 0 ? 0 : y/127.0;
            byte Apply(int input,int shift) => (byte)Math.Clamp((int)Math.Round(input*
                (top + (((bottom >> shift)&255)-top)*t)/128),0,255);
            for (int x=0; x<size; x++)
            {
                int i = 4*(y*size+x);
                var (r,g,b) = Pixel(kind,x,y);
                var colour=grade.Apply(Color.FromRgb(Apply(r,0),Apply(g,8),Apply(b,16)));
                pixels[i] = colour.B;
                pixels[i+1] = colour.G;
                pixels[i+2] = colour.R;
                pixels[i+3] = 255;
            }
        }
        var image = BitmapSource.Create(size,size,96,96,PixelFormats.Bgra32,null,pixels,size*4);
        image.Freeze();
        var result = new DiffuseMaterial(new ImageBrush(image) { Stretch=Stretch.Fill });
        result.Freeze();
        return result;
    }

    private static (int R,int G,int B) Pixel(Surface kind,int x,int y)
    {
        static int Noise(int x,int y)
        {
            unchecked
            {
                uint h = (uint)x*15731u+(uint)y*789221u;
                h = (h^(h>>11))*0x7feb352du;
                return (int)((h^(h>>16))&15u)-8;
            }
        }
        if (kind == Surface.Timber)
        {
            int a = Math.Min(x,127-x), b = Math.Min(y,127-y), rim = Math.Min(a,b), brace = Math.Abs(a-b);
            int bolt = (a-7)*(a-7)+(b-7)*(b-7);
            if (bolt < 16) return bolt > 8 ? (43,34,32) : b < 7 ? (242,200,112) : (137,90,43);
            if (rim <= 1 || rim == 14 || brace == 10 && rim > 14) return (48,29,25);
            bool beam = rim<14 || brace<10;
            int grain = rim<14 ? a<b ? x : y : beam ? a-b : x;
            int shine = Noise(grain,(x+y)/29)+Noise(grain,0);
            if (rim is 2 or 12 || rim>14 && brace==8) shine+=40;
            if (!beam && (x%16<2 || rim<18 || brace<14)) shine-=34;
            return beam ? (191+shine,122+shine,57+shine) : (139+shine,77+shine,39+shine);
        }
        int row = y/32, width = kind==Surface.Paving ? 32 : 64;
        int col = (x+(row&1)*width/2)%128, u = col%width, v = y%32;
        int edge = Math.Min(Math.Min(u,width-1-u),Math.Min(v,31-v));
        int light = Noise(col/width,row)*2+Noise(x/6,y/5)+Noise(x,y)/2;
        if (edge==0) light-=40;
        else if (u==1 || v==1) light+=28;
        else if (edge==1) light-=19;
        return kind==Surface.Paving ? (153+light,144+light,122+light) : (96+light,102+light,105+light);
    }

    // Static editor approximation of the native water tint (.02, .35, .48).
    // Only the playtest has the moving water shader and the sky reflection.
    private static readonly Lazy<Material> WaterMaterial = new(() =>
    {
        var water = new LinearGradientBrush();
        water.StartPoint = new Point(.15,0);
        water.EndPoint = new Point(.85,1);
        water.GradientStops.Add(new(Color.FromRgb(59,154,176),0));
        water.GradientStops.Add(new(Color.FromRgb(5,89,122),.5));
        water.GradientStops.Add(new(Color.FromRgb(5,43,78),1));
        Material material = new DiffuseMaterial(water);
        material.Freeze();
        return material;
    });
}
