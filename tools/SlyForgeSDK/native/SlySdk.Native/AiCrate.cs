#if !SLY_REVIEW
using V = System.Windows.Media.Media3D.Vector3D;
using P = SlySdk.Native.ModelBuilderPoint;

namespace SlySdk.Native;

internal static class AiCrate
{
    private static readonly V X = new(1, 0, 0), Y = new(0, 1, 0), Z = new(0, 0, 1);
    private const string Iron = "#344353", Steel = "#728693", Brass = "#F0B759", Shadow = "#251C1B";

    // Metres, Y up. The lid, bands and fasteners are separate, editable solids.
    internal static ModelBuilderPart[] Build(bool textured)
    {
        var parts = new List<ModelBuilderPart>();
        void Add(ModelBuilderPart part, string material) =>
            parts.Add(textured ? AiPartMaterials.Apply(part, material, parts.Count + 1) : part);

        void Board(string name, string color, V center, V size, double bevel = .009, string material = "wood")
        {
            // Run the long axis along U, including the end boards and upright battens.
            var (axis, across, length, width, height) =
                size.X >= size.Y && size.X >= size.Z ? (X, Y, size.X, size.Y, size.Z) :
                size.Z >= size.Y ? (Z, X, size.Z, size.X, size.Y) : (Y, Z, size.Y, size.Z, size.X);
            var up = V.CrossProduct(axis, across);
            V[] End(double sign, double cut) => Rect(axis * (sign * (length / 2 - bevel + cut)),
                across, up, width - 2 * cut, height - 2 * cut, bevel - cut * .7);
            Add(Loft(name, color, center, End(-1, bevel), End(-1, 0), End(1, 0), End(1, bevel)), material);
        }

        void Stud(string name, V center, V normal, double radius = .023)
        {
            var a = normal.X == 0 ? X : Y;
            var b = V.CrossProduct(normal, a);
            Add(Loft(name, Brass, center, Round(default, a, b, radius, 8),
                Round(normal * (radius * .32), a, b, radius, 8),
                Round(normal * (radius * .69), a, b, radius * .57, 8)), "brass");
        }

        // Recessed liner keeps narrow expansion joints dark, even against a bright sky.
        Board("Cedar lining", "#4B2B1D", new(0, .455, 0), new(1.25, .537, .739));
        Board("Lower sill", "#A45D31", new(0, .138, 0), new(1.4, .124, .88), .024);
        Board("Lid seam", Shadow, new(0, .722, 0), new(1.366, .021, .848), .004);
        Board("Lid rail", "#BC7137", new(0, .781, 0), new(1.4, .104, .88));
        string[] oak = ["#CC8142", "#E0A057", "#D48B43", "#E9AD63"];
        for (int i = 0; i < 4; i++)
            Board($"Lid plank {i + 1}", oak[i], new(0, .879, (i - 1.5) * .22), new(1.174, .09, .216), .024);

        foreach (int side in new[] { -1, 1 })
        {
            string face = side == 1 ? "Front" : "Back", end = side == 1 ? "Right" : "Left";
            double x = side * .465;
            Board($"{end} runner", "#804224", new(side * .613, .038, 0), new(.126, .076, .805), .014);
            Board($"{end} lid batten", "#B77138", new(side * .645, .879, 0), new(.11, .09, .88), .019);
            for (int row = 0; row < 3; row++)
            {
                double y = .287 + row * .171;
                Board($"{face} plank {row + 1}", oak[(row + (side == 1 ? 0 : 1)) % 4],
                    new(0, y, side * .401), new(1.224, .165, .078));
                if (row != 1)
                    Board($"{end} plank {row + 1}", oak[row + 1],
                        new(side * .66, y, 0), new(.08, .165, .704));
            }
            foreach (int sign in new[] { -1, 1 })
            {
                string corner = end + (sign > 0 ? " front" : " back");
                Board($"{corner} post", "#AF652E", new(side * .657, .457, sign * .398), new(.086, .51, .084));
                Board($"{corner} grip cheek", oak[0], new(side * .66, .458, sign * .267), new(.08, .165, .17));
                Stud($"{corner} pin", new(side * .657, .458, sign * .439), sign * Z, .017);
            }

            // Each strap bends around the top (or underside) in one piece. A raised
            // centre leaves two dark rolled edges visible in the small preview.
            foreach (int turn in new[] { 1, -1 })
            {
                bool lid = turn == 1;
                string band = end + (lid ? " lid strap" : " body strap");
                double start = lid ? .732 : .713;
                double stop = lid ? .924 : .076;
                foreach (bool raised in new[] { false, true })
                {
                    double offset = raised ? .022 : .008;
                    var rings = Bend(.44 + offset, .039 + offset, turn,
                        Math.Abs(stop - start) + offset,
                        (at, inward) => Rect(at, X, inward, raised ? .108 : .144, raised ? .011 : .02, .004));
                    Add(Loft(band + (raised ? " rib" : ""), raised ? Steel : Iron, new(x, start, 0), rings), "steel");
                }
            }
            for (int i = 0; i < 4; i++)
            {
                double y = i switch { 0 => .158, 1 => .458, 2 => .647, _ => .807 };
                Stud($"{end} front rivet {i + 1}", new(x, y, .466), Z);
                Stud($"{end} rear rivet {i + 1}", new(x, y, -.466), -Z);
            }
            Stud($"{end} lid rivet 1", new(x, .95, .276), Y);
            Stud($"{end} lid rivet 2", new(x, .95, -.276), Y);
            Add(Barrel($"{end} hinge", Steel, new(x, .722, -.467), .166, .028), "steel");

            // A pressed cup folds back inside the cut-out. The bail hangs below
            // its two pivot pins, inside the rolled lip rather than on the wall.
            V Cup(double depth) => side * X * depth;
            V[] Lip(double depth, double w, double h, double r) =>
                Rect(Cup(depth), -side * Z, Y, w, h, r);
            Add(Loft($"{end} handhold", Iron, new(side * .625, .458, 0),
                Lip(0, .408, .204, .036), Lip(.078, .424, .22, .04), Lip(.088, .402, .198, .035),
                Lip(.088, .348, .154, .026), Lip(.069, .33, .139, .021), Lip(.014, .33, .139, .021)), "steel");
            Board($"{end} cup liner", "#141C26", new(side * .644, .458, 0), new(.012, .133, .318), .003, "steel");
            Add(Loft($"{end} folding handle", "#A4B5BB", new(side * .688, .492, 0),
                Bend(.119, .038, -1, .081, (at, inward) => Round(at, X, inward, .017, 8))), "steel");
            foreach (int sign in new[] { -1, 1 })
            {
                var joint = new V(side * .68, .492, sign * .119);
                string name = end + (sign > 0 ? " front" : " back");
                Add(Barrel($"{name} pivot", Steel, joint, .067, .031), "steel");
                Stud($"{name} cap", joint + Cup(.032), side * X, .02);
            }
        }

        Board("Hasp mount", Iron, new(0, .785, .45), new(.232, .097, .027), .007, "steel");
        Board("Lock backplate", Iron, new(0, .601, .449), new(.199, .232, .028), .01, "steel");
        foreach (int sign in new[] { -1, 1 })
        {
            string end = sign == 1 ? "Right" : "Left";
            Stud($"{end} hasp bolt", new(sign * .079, .798, .462), Z, .016);
            Add(Barrel($"{end} hasp knuckle", Brass, new(sign * .084, .724, .478), .052, .031), "brass");
        }
        Add(Barrel("Hasp pin", "#A8B6BB", new(0, .724, .478), .111, .028), "steel");
        Add(Loft("Brass hasp", Brass, new(0, .61, .47),
            Rect(-Z * .009, X, Y, .161, .223, .036), Rect(Z * .009, X, Y, .161, .223, .036),
            Rect(Z * .018, X, Y, .143, .205, .031)), "brass");
        Add(Loft("Keyway bow", Shadow, new(0, .616, .487),
            Round(default, X, Y, .028, 12), Round(Z * .005, X, Y, .028, 12)), "steel");
        Add(Loft("Keyway slot", Shadow, new(0, .578, .487),
            Rect(-Y * .029, Z, X, .008, .041, .002), Rect(Y * .029, Z, X, .008, .018, .002)), "steel");
        return parts.ToArray();
    }

    private static ModelBuilderPart Barrel(string name, string color, V center, double length, double radius)
    {
        V[] Rim(double side, double trim) => Round(X * (side * (length / 2 - trim)), Y, Z,
            radius - (.005 - trim), 12);
        return Loft(name, color, center, Rim(-1, 0), Rim(-1, .005), Rim(1, .005), Rim(1, 0));
    }

    private static V[] Rect(V center, V a, V b, double width, double height, double clip)
    {
        double w = width / 2, h = height / 2;
        V At(double u, double v) => center + a * u + b * v;
        return [At(-w + clip, -h), At(w - clip, -h), At(w, -h + clip), At(w, h - clip),
            At(w - clip, h), At(-w + clip, h), At(-w, h - clip), At(-w, -h + clip)];
    }

    private static V[] Round(V center, V a, V b, double radius, int count) =>
        Enumerable.Range(0, count).Select(i =>
        {
            double t = Math.Tau * i / count;
            return center + radius * (Math.Cos(t) * a + Math.Sin(t) * b);
        }).ToArray();

    // Sweep from +Z to -Z with two quarter-circle bends. Each section is
    // perpendicular to the local tangent so the metal keeps its thickness.
    private static V[][] Bend(double half, double radius, int turn, double rise, Func<V, V, V[]> section)
    {
        var rings = new List<V[]> { section(Z * half, -turn * Z) };
        foreach (int side in new[] { 1, -1 })
            for (int i = 0; i <= 4; i++)
            {
                double angle = (side == 1 ? i : 4 - i) * Math.PI / 8;
                double s = Math.Sin(angle), c = Math.Cos(angle);
                var center = Y * (turn * (rise - radius + radius * s)) + Z * (side * (half - radius + radius * c));
                rings.Add(section(center, -Y * s - Z * (turn * side * c)));
            }
        rings.Add(section(-Z * half, turn * Z));
        return rings.ToArray();
    }

    // The seams share position indices and have independent UVs. This keeps
    // the model editable with the same closed topology as a Builder box.
    private static ModelBuilderPart Loft(string name, string color, V origin, params V[][] rings)
    {
        static double R(double value) => Math.Round(value, 6);
        static P Point(V v) => new(R(v.X), R(v.Y), R(v.Z));
        int count = rings[0].Length;
        var vertices = rings.SelectMany(row => row).Select(Point).ToArray();
        var faces = new List<ModelBuilderTriangle>();
        var u = new double[rings.Length];
        var v = new double[count + 1];
        for (int i = 1; i < rings.Length; i++)
            u[i] = u[i - 1] + rings[i].Zip(rings[i - 1], (a, b) => (a - b).Length).Average();
        var rim = rings[1];
        for (int j = 0; j < count; j++)
            v[j + 1] = v[j] + (rim[(j + 1) % count] - rim[j]).Length;
        ModelBuilderCorner Corner(int i, int j) => new(i * count + j % count, new(R(u[i] / u[^1]), R(v[j] / v[^1])));
        int face = 0;
        for (int i = 1; i < rings.Length; i++)
            for (int j = 0; j < count; j++)
            {
                var a = Corner(i - 1, j);
                var b = Corner(i - 1, j + 1);
                var c = Corner(i, j + 1);
                var d = Corner(i, j);
                faces.Add(new(face, a, b, c));
                faces.Add(new(face++, a, c, d));
            }

        void Cap(int index, bool reverse)
        {
            var ring = rings[index];
            var a = ring[1] - ring[0];
            var b = V.CrossProduct(V.CrossProduct(a, ring[2] - ring[1]), a);
            a.Normalize();
            b.Normalize();
            var x = ring.Select(p => V.DotProduct(p, a)).ToArray();
            var y = ring.Select(p => V.DotProduct(p, b)).ToArray();
            double minX = x.Min(), minY = y.Min(), dx = x.Max() - minX, dy = y.Max() - minY;
            ModelBuilderCorner C(int i) => new(index * count + i, new(R((x[i] - minX) / dx), R((y[i] - minY) / dy)));
            for (int j = 1; j < count - 1; j++)
                faces.Add(new(face, C(0), C(reverse ? j + 1 : j), C(reverse ? j : j + 1)));
            face++;
        }
        Cap(0, true);
        Cap(rings.Length - 1, false);
        return new(name, ModelBuilderShape.Box, vertices, Point(origin), default, new(1, 1, 1),
            color, new(R(Math.Max(.12, u[^1])), R(Math.Max(.12, v[^1] / .32))), default, Topology: faces.ToArray());
    }
}
#endif
