using System.Windows.Media;
using System.Windows.Media.Media3D;

namespace SlySdk.Native;

internal sealed partial record LevelDesignScene
{
    // These are editor glyphs, independent of the installed game's character
    // models. Colour, silhouette and count match the legend below the view.
    private static void AddMarkers(LevelDesign data,Model3DGroup pins,Model3DGroup paths)
    {
        var ink = Color.FromRgb(22,25,48);
        var pinsByColor = new Dictionary<Color,MeshGeometry3D>();
        var pathsByColor = new Dictionary<Color,MeshGeometry3D>();
        static MeshGeometry3D Mesh(Dictionary<Color,MeshGeometry3D> batches,Color c)
        {
            if (!batches.TryGetValue(c,out var mesh)) batches[c] = mesh = new MeshGeometry3D();
            return mesh;
        }
        static void Emit(Model3DGroup group,Dictionary<Color,MeshGeometry3D> batches)
        {
            foreach (var (color,mesh) in batches)
            {
                var material = new DiffuseMaterial(new SolidColorBrush(color));
                group.Children.Add(new GeometryModel3D(mesh,material) { BackMaterial=material });
            }
        }
        static Vector3D Direction(double angle) => new(Math.Cos(angle),0,Math.Sin(angle));
        static void Fan(MeshGeometry3D mesh,Point3D centre,int sides,double radius,double peak = 0,double rotate = 0)
        {
            int index = mesh.Positions.Count;
            mesh.Positions.Add(centre+Up*peak);
            for (int i=0; i<sides; i++)
            {
                mesh.Positions.Add(centre+Direction(rotate+Math.Tau*i/sides)*radius);
                mesh.TriangleIndices.Add(index);
                mesh.TriangleIndices.Add(index+1+(i+1)%sides);
                mesh.TriangleIndices.Add(index+1+i);
            }
        }
        static void Stripe(MeshGeometry3D mesh,Point3D p,Point3D end,double width,double y)
        {
            Vector3D leg = end-p;
            if (leg.LengthSquared < .0001) return;
            Vector3D side = Vector3D.CrossProduct(Up,leg);
            side.Normalize();
            Quad(mesh,p+Up*y-side*(width/2),leg,side*width,0,0,1,1);
        }
        void Marker(Point3D p,Color color,int sides,bool spawn)
        {
            var accent = Mesh(pinsByColor,color);
            var border = Mesh(pinsByColor,ink);
            var shade = Mesh(pinsByColor,Color.FromRgb((byte)(color.R*.68),(byte)(color.G*.68),(byte)(color.B*.68)));
            Fan(border,p+Up*.11,24,.98);
            Fan(accent,p+Up*.13,24,.85);
            Fan(border,p+Up*.15,24,.58);
            double radius = spawn ? 1.8 : 1.50;
            double height = spawn ? 2.45 : 1.95;
            double angle = sides==3 ? -Math.PI/2 : spawn ? 0 : Math.PI/4;
            Point3D centre = p+Up*height;
            Fan(shade,centre,sides,radius,.14-height,angle);

            Fan(border,centre+Up*.03,sides,radius*1.10,0,angle);
            // The dark rim sits around the widest part of the marker.
            Fan(accent,centre+Up*.07,sides,radius,spawn ? 1.35 : .65,angle);
        }
        if (data.Spawn is { } start) Marker(Centre(start),Color.FromRgb(255,215,108),4,true);
        foreach (var npc in data.Npcs)
        {
            var (color,sides) = npc.Kind switch
            {
                "guard" => (Color.FromRgb(255,117,99),4),
                "endo" => (Color.FromRgb(67,240,209),3),
                _ => (Color.FromRgb(187,151,255),16)
            };
            var p = Centre(new(npc.X,npc.Y));
            Marker(p,color,sides,false);
            var dark = Mesh(pathsByColor,ink);
            var path = Mesh(pathsByColor,color);
            foreach (var waypoint in npc.Route)
            {
                var next = Centre(waypoint);
                Stripe(dark,p,next,.72,.035);
                Stripe(path,p,next,.41,.055);
                Fan(dark,next+Up*.073,12,.57);
                Fan(path,next+Up*.09,12,.37);
                p=next;
            }
        }
        Emit(pins,pinsByColor);
        Emit(paths,pathsByColor);
    }
}
