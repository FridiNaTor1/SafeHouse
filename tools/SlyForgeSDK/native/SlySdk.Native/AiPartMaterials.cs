using System.IO;
using System.Windows.Media;
using System.Windows.Media.Imaging;
using System.Windows.Media.Media3D;

namespace SlySdk.Native;

// The GLB and the editor multiply baseColorFactor (part.Hex) by this albedo.
// Keep the requested tint editable. The grain runs along +U in authored UVs.
internal static class AiPartMaterials
{
    private const int Size = 128;
    private static readonly Dictionary<string, Lazy<byte[]>> Tiles = new(StringComparer.Ordinal)
    {
        ["wood"] = new(() => Bake(Wood, 0.81, 1.05, 1.36)),
        ["steel"] = new(() => Bake((u,v) => Brushed(u,v,0.22), 1.09, 1, 0.88)),
        ["leather"] = new(() => Bake(Leather, 0.92, 1, 1.12)),
        ["brass"] = new(() => Bake((u,v) => Brushed(u+0.29,v+0.37,0.34), 0.77, 1.04, 1.49)),
        ["rubber"] = new(() => Bake(Rubber, 1, 1, 0.96)),
        ["painted-metal"] = new(() => Bake(Paint, 1, 1, 1)),
        ["stone"] = new(() => Bake(Stone, 1.04, 1, 0.94)),
        ["fabric"] = new(() => Bake(Fabric, 1, 1, 1))
    };

    internal static bool Supports(string material) => material != null && Tiles.ContainsKey(material);

    internal static ModelBuilderPart Apply(ModelBuilderPart part, string material, int seed)
    {
        if (!Supports(material)) throw new ArgumentException("Unsupported model material.", nameof(material));
        // A shared tile per finish also gives GltfMaterialEdit a single texture binding
        // across hundreds of independent colours. Vary the cut, not the image bytes.
        var offset = part.UvOffset == default ? new ModelBuilderUv(Random01(seed, 1), Random01(seed, 2)) : part.UvOffset;
        if (part.Topology == null && !part.TiledUv && part.UvScale == new ModelBuilderUv(1,1))
            part = FitPrimitive(part, material);
        return part with { Png = Tiles[material].Value, UvOffset = offset };
    }

    private static ModelBuilderPart FitPrimitive(ModelBuilderPart part, string material)
    {
        // Use the stock triangles and keep vertex indices, face IDs and winding.
        // Never replace a complete mesh with a subset culled by the preview.
        var faces = ModelBuilderDocument.UvTriangles(part);
        int expected = part.Shape == ModelBuilderShape.Plane ? 2 : 2 * part.Vertices.Length - 4;
        if (faces.Length != expected) return part;
        double density = material switch { "wood" => 1.2, "stone" => 1.6, "fabric" => 5, _ => 3 };
        static double Repeat(double value) => Math.Clamp(value, 1, 64);
        var s = part.Scale;
        if (part.Shape == ModelBuilderShape.Cylinder)
        {
            // The primitive's side quads each use the entire square. Join them
            // into one strip with an integer number of turns across the seam.
            int sides = part.Vertices.Length / 2;
            for (int i = 0; i < faces.Length; i++)
            {
                var t = faces[i];
                if (t.Face < 2) continue;
                ModelBuilderCorner Band(ModelBuilderCorner c) =>
                    new(c.Vertex, new(c.Uv.U, (t.Face - 1 - c.Uv.V) / sides));
                faces[i] = new(t.Face, Band(t.A), Band(t.B), Band(t.C));
            }
            return part with { Topology = faces, UvScale = new(Repeat(s.Y * density),
                Repeat(Math.Round(Math.PI * (s.X + s.Z) * 0.5 * density))) };
        }

        // A board cut along X, Y or Z should have continuous longitudinal
        // fibres on both broad faces, even when rotated afterwards.
        var points = part.Vertices.Select(p => new Vector3D(p.X*s.X, (p.Y-0.5)*s.Y, p.Z*s.Z)).ToArray();
        double span = 2 * points.Max(p => p.Length);
        if (span <= 0) return part;
        foreach (var group in Enumerable.Range(0, faces.Length).GroupBy(i => faces[i].Face))
        {
            var first = faces[group.First()];
            var u = points[first.B.Vertex] - points[first.A.Vertex];
            var edge = points[first.C.Vertex] - points[first.B.Vertex];
            var normal = Vector3D.CrossProduct(u, edge);
            if (edge.LengthSquared > u.LengthSquared) u = edge;
            u.Normalize();
            var v = Vector3D.CrossProduct(normal, u);
            v.Normalize();
            ModelBuilderCorner Project(ModelBuilderCorner c)
            {
                var p = points[c.Vertex];
                return new(c.Vertex, new(Math.Clamp(0.5 + Vector3D.DotProduct(p,u)/span, 0, 1),
                                         Math.Clamp(0.5 + Vector3D.DotProduct(p,v)/span, 0, 1)));
            }
            foreach (int i in group)
            {
                var t = faces[i];
                faces[i] = new(t.Face, Project(t.A), Project(t.B), Project(t.C));
            }
        }
        double across = material == "wood" ? 2.4 : density;
        return part with { Topology = faces, UvScale = new(Repeat(span*density), Repeat(span*across)) };
    }

    // Indexed PNGs keep the repeated base64 copies in the editable source small.
    // Allocate extra palette precision near the highlights, with room for dark pores.
    private static byte[] Bake(Func<double,double,double> pattern, double red, double green, double blue)
    {
        var colours = new List<Color>(16);
        for (int i = 0; i < 16; ++i)
        {
            byte Channel(double weight) => (byte)Math.Clamp(Math.Round(255 - weight * (3*i + 0.42*i*i)), 0, 255);
            colours.Add(Color.FromRgb(Channel(red), Channel(green), Channel(blue)));
        }
        const int stride = Size/2;
        var pixels = new byte[Size*stride];
        for (int y = 0; y < Size; ++y)
        for (int x = 0; x < Size; ++x)
        {
            double shade = pattern((x+0.5)/Size, (y+0.5)/Size);
            int index = (int)Math.Clamp(Math.Round(shade), 0, 15);
            pixels[y*stride + x/2] |= (byte)(index << ((x & 1) == 0 ? 4 : 0));
        }
        var image = BitmapSource.Create(Size, Size, 96, 96, PixelFormats.Indexed4, new BitmapPalette(colours), pixels, stride);
        var encoder = new PngBitmapEncoder();
        encoder.Frames.Add(BitmapFrame.Create(image));
        using var output = new MemoryStream();
        encoder.Save(output);
        return output.ToArray();
    }

    private static double Random01(int x, int y)
    {
        unchecked
        {
            uint h = (uint)x * 0x9E3779B1u + (uint)y * 0x85EBCA77u + 0xA341316Cu;
            h = (h ^ (h >> 16)) * 0x7FEB352Du;
            h = (h ^ (h >> 15)) * 0x846CA68Bu;
            return ((h ^ (h >> 16)) >> 8) / 16777216.0;
        }
    }

    // Wrap the lattice, including negative samples from domain warping.
    private static double Noise(double u, double v, int width, int height)
    {
        double x = u*width, y = v*height;
        int i = (int)Math.Floor(x), j = (int)Math.Floor(y);
        double a = x-i, b = y-j;
        a *= a*(3-2*a);
        b *= b*(3-2*b);
        i = (i%width + width)%width;
        j = (j%height + height)%height;
        double Row(int r) => (1-a)*Random01(i,r) + a*Random01((i+1)%width,r);
        return (1-b)*Row(j) + b*Row((j+1)%height) - 0.5;
    }

    private static double Wood(double u, double v)
    {
        double x = u-0.37, y = v-0.69;
        x -= Math.Round(x);
        y -= Math.Round(y);
        double radius = 73*x*x + 159*y*y;
        double knot = Math.Exp(-radius);
        double grain = v + 0.07*Noise(u,v,3,4) + 0.013*Noise(u,v,6,9) + 0.12*knot;
        double ring = 0.5 + 0.5*Math.Cos(Math.Tau * (12*grain + 0.56*Noise(u,grain,3,11)));
        double fibre = Noise(u,grain,11,101);
        return 3.8 + 4*Noise(u,grain,4,22) + 5.7*ring*ring*ring + 6.4*fibre
            + 7*Math.Exp(-6*radius) + 2.5*knot*Math.Cos(17*radius) + 1.6*Noise(u,v,128,128);
    }

    private static double Brushed(double u, double v, double tarnish)
    {
        double scratches = Noise(u,v,7,119);
        double oxide = Math.Max(0, Noise(u,v,6,7) + 0.42*Noise(u,v,23,29) - 0.12);
        return 3.1 + 6.5*scratches + 3*Noise(u,v,25,107) + 38*tarnish*oxide + 1.3*Noise(u,v,4,13);
    }

    private static double Leather(double u, double v)
    {
        double wrinkle = Math.Abs(Noise(u,v,14,16) + 0.32*Noise(u,v,37,35));
        return 4.0 + 5.6*Math.Exp(-310*wrinkle*wrinkle) + 4.3*Noise(u,v,8,7) + 6.5*Noise(u,v,86,83);
    }

    private static double Rubber(double u, double v) =>
        4.1 + 5.2*Noise(u,v,119,122) + 2.8*Noise(u,v,19,18) + 1.4*Noise(u,v,4,4);

    private static double Paint(double u, double v)
    {
        double chips = Noise(u,v,18,21) + 0.44*Noise(u,v,71,79);
        return 2.1 + 1.6*Noise(u,v,5,4) + 3*Noise(u,v,88,94) + 12*Math.Clamp((chips-0.38)*9, 0, 1);
    }

    private static double Stone(double u, double v)
    {
        double grain = Noise(u,v,56,61);
        double vein = Noise(u,v,4,5) + 0.4*Noise(u,v,13,16) + 0.21*grain;
        return 5.1 + 7.5*vein + 3.4*Math.Exp(-510*vein*vein) + 4.5*grain + 3.8*Noise(u,v,119,109);
    }

    private static double Fabric(double u, double v)
    {
        double x = 16*Math.Tau*u, y = 16*Math.Tau*v;
        double warp = Math.Cos(x), weft = Math.Cos(y);
        double cross = warp*weft;
        return 7 - 3.5*(warp*warp*(1+cross) + weft*weft*(1-cross))
            + 2.7*Noise(u,v,128,128) + 1.3*Noise(u,v,13,9);
    }
}
