using System.Windows.Media;
using System.Windows.Media.Media3D;

namespace SlySdk.Native;

public partial class BlenderStudioWindow
{
    // One immutable mesh per layer shared between both nozzles. Animation only
    // moves the instances. Nothing writes particles or a reference rig into GLB.
    private sealed record Jet(MatrixTransform3D Core, MatrixTransform3D Halo, MatrixTransform3D[] Sparks,
        AstraFlow? Flow = null);
    private sealed record AstraFlow(MatrixTransform3D Mount, MatrixTransform3D Tail,
        MatrixTransform3D Sheath, MatrixTransform3D OuterStreak, MatrixTransform3D InnerStreak);
    private Model3DGroup? exhaustGeometry;
    private Lip[] lips = [];
    private Jet[] jets = [];
    private int leftPort, rightPort;

    private (Point3D Left,Point3D Right) Nozzles()
    {
        // Align to the neutral spacing, even when paused mid-boost.
        if (lips.Length == 2) return (lips[0].Origin, lips[1].Origin);
        Point3D Port(int index, int sign)
        {
            if (index >= 0)
            {
                var box = geometry[index].Bounds;
                return new(box.X+box.SizeX*.5,box.Y,box.Z+box.SizeZ*.5);
            }
            return new(extents.X+extents.SizeX*(.5+.25*sign),extents.Y,extents.Z+extents.SizeZ*.5);
        }
        return (Port(leftPort,-1), Port(rightPort,1));
    }

    private void ResetExhaust()
    {
        Exhaust.Content = null;
        exhaustGeometry = null;
        jets = [];
        lips = [];
        leftPort = rightPort = -1;
        if (!IsJetpack) return;
        int Outlet(string side)
        {
            foreach (var name in new[] { "Exhaust lip", "Nozzle", "Thruster", "Engine" })
            {
                int n = Array.FindIndex(rows,r => r.Label.Equals(name + "_" + side,StringComparison.OrdinalIgnoreCase));
                if (n >= 0) return n;
            }
            return -1;
        }
        leftPort = Outlet("L");
        rightPort = Outlet("R");
        if (rows.Any(r => r.Label == "Astra Pro chassis") &&
            BindLip(leftPort, "_L", -1) is { } left && BindLip(rightPort, "_R", 1) is { } right)
            lips = [left,right];
        if (!current.Recipe.Flames) return;
        var color = ParseColor(current.Recipe.Color);
        var glow = new Model3DGroup();
        exhaustGeometry = glow;
        if (lips.Length == 2)
        {
            jets = BuildProExhaust(glow,color);
            return;
        }
        var flame = Plume([(0,.60),(.14,.72),(.33,.51),(.50,.37),(1,.006)]);
        var haze = Plume([(0,.92),(.12,1),(.38,.60),(.65,.24),(1,.006)]);
        var particle = Plume([(0,.15),(.18,1),(.49,.65),(1,.01)],5);
        var light = Color.FromRgb((byte)(185+color.R*.274),(byte)(185+color.G*.274),(byte)(185+color.B*.274));
        Material Emission(Color tint, byte alpha)
        {
            var mat = new EmissiveMaterial(new SolidColorBrush(Color.FromArgb(alpha,tint.R,tint.G,tint.B)));
            mat.Freeze();
            return mat;
        }
        var coreTint = Emission(light,250);
        var flameTint = Emission(color,165);
        var rimTint = Emission(color,45);
        var emberTint = Emission(color,215);
        MatrixTransform3D Part(MeshGeometry3D mesh, Material tint, MatrixTransform3D? movement = null)
        {
            movement ??= new MatrixTransform3D();
            var model = new GeometryModel3D(mesh,tint) { BackMaterial = tint, Transform = movement };
            glow.Children.Add(model);
            return movement;
        }
        jets = new Jet[2];
        for (int i = 0; i < jets.Length; i++)
        {
            var center = Part(flame,coreTint);
            var inner = Part(haze,flameTint);
            var skin = new MeshGeometry3D { Positions = new Point3DCollection(haze.Positions.Select(p =>
                new Point3D(p.X*1.35,p.Y*1.09,p.Z*1.35))), TriangleIndices = haze.TriangleIndices };
            skin.Freeze();
            Part(skin,rimTint,inner);
            jets[i] = new(center,inner,Enumerable.Range(0,14).Select(k =>
                Part(particle,k%4 == 0 ? coreTint : emberTint)).ToArray());
        }
    }

    private static MeshGeometry3D Plume((double Y, double R)[] rings,int count = 14, double ripple = 0)
    {
        var mesh = new MeshGeometry3D();
        for (int j = 0; j < rings.Length; j++)
        for (int k = 0; k < count; k++)
        {
            double theta = 2*Math.PI*k/count;
            var (h,r) = rings[j];
            if (ripple != 0)
            {
                r *= 1 + h * ripple * (Math.Sin(3*theta + 6*h) + .43*Math.Cos(5*theta - 7*h));
                mesh.TextureCoordinates.Add(new((double)k/(count-1),h));
            }
            mesh.Positions.Add(new(Math.Cos(theta)*r,-h,Math.Sin(theta)*r));
            if (j == 0) continue;
            int a = (j-1)*count+k, b = (j-1)*count+(k+1)%count;
            foreach (var n in new[] { a,b,a+count, b,b+count,a+count }) mesh.TriangleIndices.Add(n);
        }
        mesh.Freeze();
        return mesh;
    }

    // Three non-collinear vertices on the rigid lip give its exact pose. Use
    // positions already sampled by RenderFrame, including parent transforms.
    private sealed record Lip(int Part, int A, int B, int C, Matrix3D Inverse, Point3D Origin);

    private static Matrix3D LipBasis(Point3D a, Point3D b, Point3D c)
    {
        var x = b-a;
        var z = c-a;
        var y = Vector3D.CrossProduct(z,x);
        return new(x.X,x.Y,x.Z,0, y.X,y.Y,y.Z,0, z.X,z.Y,z.Z,0, a.X,a.Y,a.Z,1);
    }

    private Lip? BindLip(int index,string side,int sign)
    {
        if (index < 0 || rows[index].Label != "Exhaust lip"+side ||
            !rows.Any(r => r.Label == "Tank"+side) || !rows.Any(r => r.Label == "Nozzle"+side)) return null;
        var mesh = parts[index].Geometry;
        var box = mesh.Bounds;
        if (box.IsEmpty) return null;
        var origin = new Point3D(box.X+box.SizeX*.5, box.Y, box.Z+box.SizeZ*.5);
        if (Math.Abs(origin.X-sign*.164) > .005 || Math.Abs(origin.Y) > .005 ||
            Math.Abs(origin.Z+.02) > .005 || box.SizeX is < .145 or > .26 || box.SizeZ is < .145 or > .26)
            return null;
        var p = mesh.Positions;
        int a = -1, b = -1, c = -1;
        for (int i = 0; i < p.Count; i++)
        {
            if (p[i].Y-box.Y > .0001) continue;
            if (a < 0 || p[i].X < p[a].X) a = i;
            if (b < 0 || p[i].X > p[b].X) b = i;
            if (c < 0 || p[i].Z > p[c].Z) c = i;
        }
        if (a < 0 || b < 0 || c < 0) return null;
        var basis = LipBasis(p[a],p[b],p[c]);
        if (!basis.HasInverse) return null;
        basis.Invert();
        return new(index,a,b,c,basis,origin);
    }

    private static Jet[] BuildProExhaust(Model3DGroup glow,Color color)
    {
        // Gradient UVs run from the throat to the tip. Retain the selected
        // hue through the cooling gas and fade the individual shock cells.
        Color Tint(double white,byte alpha) => Color.FromArgb(alpha,
            (byte)(color.R+(255-color.R)*white), (byte)(color.G+(255-color.G)*white),
            (byte)(color.B+(255-color.B)*white));
        static Material Light(Brush brush)
        {
            var material = new EmissiveMaterial(brush);
            material.Freeze();
            return material;
        }
        Material Heat(params (double Depth,double White,byte Alpha)[] stops)
        {
            var brush = new LinearGradientBrush { StartPoint = new(0,0), EndPoint = new(0,1) };
            foreach (var (depth,white,alpha) in stops) brush.GradientStops.Add(new(Tint(white,alpha),depth));
            return Light(brush);
        }
        var hot = Heat((0,.93,255),(.19,1,255),(.36,.79,252),(.49,.99,255),(.75,.53,217),(1,.1,0));
        var cool = Heat((0,.7,0),(.18,.61,246),(.30,.29,230),(.43,.76,228),(.63,.12,190),
            (.72,.51,164),(.91,.03,116),(1,0,0));
        var shell = Heat((0,.5,96),(.17,.18,128),(.52,0,79),(1,0,0));
        var streak = Heat((0,.92,0),(.19,.62,168),(.39,.24,134),(.8,0,71),(1,0,0));
        var spark = Heat((0,.8,0),(.19,.91,192),(.57,.4,164),(1,0,0));
        var aura = new RadialGradientBrush { GradientOrigin = new(.5,.28) };
        aura.GradientStops.Add(new(Tint(.68,114),0));
        aura.GradientStops.Add(new(Tint(.29,74),.30));
        aura.GradientStops.Add(new(Tint(.04,30),.61));
        aura.GradientStops.Add(new(Tint(0,0),1));
        var shimmer = Light(aura);

        var root = Plume([(0,.85),(.13,.96),(.28,.77),(.47,.59),(.61,.63),(.82,.43),(1,.01)],20,.045);
        var tail = Plume([(0,.38),(.21,.56),(.31,.38),(.43,.48),(.60,.23),(.72,.30),(.85,.14),(1,.008)],16,.13);
        var veil = Plume([(0,.97),(.12,1.02),(.31,.75),(.54,.65),(.75,.36),(1,.01)],20,.075);
        var mote = Plume([(0,.02),(.21,1),(.41,.78),(1,.01)],6,.05);

        // Three soft crossed planes keep the halo visible when orbiting.
        // Fine tapered strips trace the outer turbulent boundary.
        var haze = new MeshGeometry3D();
        var ribbons = new MeshGeometry3D();
        for (int n = 0; n < 3; n++)
        {
            double theta = Math.PI*n/3;
            double x = Math.Cos(theta), z = Math.Sin(theta);
            haze.Positions.Add(new(-x,.16,-z)); haze.TextureCoordinates.Add(new(0,0));
            haze.Positions.Add(new(x,.16,z)); haze.TextureCoordinates.Add(new(1,0));
            haze.Positions.Add(new(-x,-.84,-z)); haze.TextureCoordinates.Add(new(0,1));
            haze.Positions.Add(new(x,-.84,z)); haze.TextureCoordinates.Add(new(1,1));
            Quad(haze,n*4);
            for (int j = 0; j <= 10; j++)
            {
                double h = j*.1;
                double r = .88 - .58*h*h + .075*Math.Sin(8*h);
                for (int edge = 0; edge <= 1; edge++)
                {
                    double a = 2*theta + .9*h + (edge-.5)*.37*(1-.98*h*h);
                    ribbons.Positions.Add(new(r*Math.Cos(a),-h*(1-.073*n),r*Math.Sin(a)));
                    ribbons.TextureCoordinates.Add(new(edge,h));
                }
                if (j > 0) Quad(ribbons,ribbons.Positions.Count-4);
            }
        }
        static void Quad(MeshGeometry3D mesh,int first)
        {
            foreach (int i in new[] {0,1,2,1,3,2}) mesh.TriangleIndices.Add(first+i);
        }
        haze.Freeze();
        ribbons.Freeze();
        var result = new Jet[2];
        for (int i = 0; i < 2; i++)
        {
            var mount = new MatrixTransform3D();
            var group = new Model3DGroup { Transform = mount };
            glow.Children.Add(group);
            MatrixTransform3D Draw(MeshGeometry3D mesh,Material mat,bool both = false)
            {
                var transform = new MatrixTransform3D();
                group.Children.Add(new GeometryModel3D(mesh,mat) { Transform = transform, BackMaterial = both ? mat : null });
                return transform;
            }
            // Opaque centre first, then translucent layers from inside out.
            var core = Draw(root,hot);
            var tip = Draw(tail,cool);
            var mantle = Draw(veil,shell);
            var first = Draw(ribbons,streak,true);
            var second = Draw(ribbons,streak,true);
            var sparks = new MatrixTransform3D[7];
            for (int n = 0; n < sparks.Length; n++) sparks[n] = Draw(mote,spark);
            result[i] = new(core,Draw(haze,shimmer,true),sparks,new(mount,tip,mantle,first,second));
        }
        return result;
    }

    private void DisplayProExhaust(JetpackRecipe recipe)
    {
        // Independent of clip playback rate. Keep a fixed root and let the
        // two tails and the outer ribbons respond at different phases.
        double t = effectTime;
        double cm = Math.Max(.05,recipe.Attachment.Scale)*100;
        double radius = .068*Math.Min(1,recipe.Strength*2);
        double length = .445*Math.Sqrt(recipe.Strength);
        static double Wave(double phase)
        {
            double x = 1 - 4*Math.Abs(phase-Math.Floor(phase+.5));
            return x*(1.5-.5*x*x);
        }
        static Matrix3D Place(double width,double height,double x=0,double y=0,double z=0,double spin=0)
        {
            double c = width*Math.Cos(spin), s = width*Math.Sin(spin);
            return new(c,0,-s,0, 0,height,0,0, s,0,c,0, x,y,z,1);
        }

        for (int i = 0; i < 2; i++)
        {
            var jet = jets[i];
            var flow = jet.Flow!;
            var lip = lips[i];
            var mount = Matrix3D.Identity;
            mount.Translate(new((i == 0 ? -1 : 1)*recipe.HalfSpanCm/cm,lip.Origin.Y+.0055,
                lip.Origin.Z+(recipe.BackCm-29)/cm));
            if (motion != null)
            {
                var p = geometry[lip.Part].Positions;
                var pose = LipBasis(p[lip.A],p[lip.B],p[lip.C]);
                if (pose.HasInverse) { mount.Append(lip.Inverse); mount.Append(pose); }
            }
            flow.Mount.Matrix = mount;
            double phase = (1+i*4)*.319;
            double pressure = .55*Wave(t*4.875+i*.267) + .31*Wave(t*9.625+phase) + .14*Wave(t*12.25-phase);
            double beat = 1+.067*pressure;
            double drift = .072*radius*Wave(t*6.875+phase);
            double sway = .064*radius*Wave(t*8.25-phase);
            jet.Core.Matrix = Place(radius,length*.57*beat);
            flow.Tail.Matrix = Place(radius,length*.76,drift,-length*(.205+.083*pressure),sway);
            flow.Sheath.Matrix = Place(radius*(1+.024*pressure),length*.89*beat);
            flow.OuterStreak.Matrix = Place(radius,length*.69*beat,0,-length*.107,0,.7*t+i);
            flow.InnerStreak.Matrix = Place(.94*radius,length*(.59+.052*Wave(7.5*t+phase)),0,-length*.13,0,1.04-.62*t+i);
            jet.Halo.Matrix = Place(radius*2.35*beat,length*1.03*beat);
            for (int n = 0; n < jet.Sparks.Length; n++)
            {
                double age = (t*(1.54+.19*(n%4))+.61803*n+.33*i)%1;
                double angle = 2.4*n+.51*t;
                double spread = radius*(.9+.08*(n%4)+.48*age*age);
                double fade = Math.Max(.001,4*age*(1-age));
                jet.Sparks[n].Matrix = Place(radius*.039*fade,length*.094*fade,
                    Math.Cos(angle)*spread,-length*(.14+.50*age+.39*age*age),Math.Sin(angle)*spread);
            }
        }
    }

    private void DisplayExhaust()
    {
        if (jets.Length == 0) return;
        var r = current.Recipe;
        if (r.Strength <= 0) { Exhaust.Content = null; return; }
        Exhaust.Content ??= exhaustGeometry;
        if (lips.Length == 2)
        {
            DisplayProExhaust(r);
            return;
        }
        var (left,right) = Nozzles();
        double scale = Math.Max(.05, r.Attachment.Scale);
        double mid = (left.X + right.X)*.5;
        double depth = (r.BackCm - 29) / (100*scale);
        double size = Math.Clamp(extents.SizeY,.08,4);
        double radius = Math.Min(.082,Math.Max(.012,.077*size));
        double length = Math.Min(.62,size * .34) * Math.Sqrt(r.Strength);
        for (int i = 0; i < jets.Length; i++)
        {
            var jet = jets[i];
            var outlet = i == 0 ? left : right;
            var origin = new Point3D(mid+(i == 0 ? -1 : 1)*r.HalfSpanCm/(100*scale),
                outlet.Y + .005*size, outlet.Z + depth);
            double beat = 1+.08*Math.Sin(29*effectTime+i*2) + .04*Math.Sin(51*effectTime-i);
            double width = radius*Math.Min(1,r.Strength*2);
            static Matrix3D Move(double w,double l,Point3D p) =>
                new(w,0,0,0,0,l,0,0,0,0,w,0,p.X,p.Y,p.Z,1);
            jet.Core.Matrix = Move(width*.85,length*.79*beat,origin);
            jet.Halo.Matrix = Move(width*1.02,length*beat,origin);
            for (int n = 0; n < jet.Sparks.Length; n++)
            {
                double phase = (effectTime * (1.3 + .28*(n%5)) + .61803*n + .33*i) % 1;
                double theta = n*2.39 + effectTime*.45;
                double spread = width*(.33 + .14*(n%4) + phase*phase*.78);
                var center = new Point3D(origin.X+Math.Cos(theta)*spread,
                    origin.Y-length*(.12+phase*.85+phase*phase*.74),origin.Z+Math.Sin(theta)*spread);
                jet.Sparks[n].Matrix = Move(width*.056*(1-phase),length*.098*(1-phase),center);
            }
        }
    }
}
