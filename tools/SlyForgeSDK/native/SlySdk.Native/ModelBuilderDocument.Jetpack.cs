namespace SlySdk.Native;

internal sealed partial record ModelBuilderDocument
{
    // Same local axes and metre scale as Studio's wearable sample. The nozzle
    // names are stable attachment targets, independent of the UI language.
    internal static ModelBuilderDocument Jetpack(string name = "Astra Jetpack")
    {
        const string ink = "#162342", blue = "#2959AC", sky = "#51E0F5", gold = "#FEB749",
            alloy = "#A6BCD4", trim = "#324A70", dark = "#10162E", ivory = "#F2F1DF";
        var parts = new List<ModelBuilderPart>();
        const ModelBuilderShape box = ModelBuilderShape.Box, tube = ModelBuilderShape.Cylinder;
        void Add(string id, ModelBuilderShape shape, string hex, double x, double y, double z,
            double width, double height, double depth, double taper = 1, double pitch = 0, double roll = 0)
        {
            var part = Primitive(shape, id, 0);
            // Centre the editable geometry on its pivot. Taper top and bottom
            // rims directly so a bell can still be inset or extruded later.
            var vertices = part.Vertices.Select(p =>
            {
                double rim = p.Y == 1 ? taper : 1;
                return new ModelBuilderPoint(p.X * rim, p.Y - .5, p.Z * rim);
            }).ToArray();
            parts.Add(part with { Vertices = vertices, Translation = new(x, y, z), Scale = new(width, height, depth),
                Rotation = new(pitch, 0, roll), Hex = hex });
        }

        Add("Backplate", box, ink, 0, .57, -.135, .405, .665, .094, .94);
        Add("Upper brace", box, alloy, 0, .775, -.097, .49, .070, .091);
        Add("Lower brace", box, trim, 0, .31, -.093, .46, .090, .10);
        Add("Power core", box, blue, 0, .574, .001, .155, .566, .150, .88);
        Add("Core guard", box, ink, 0, .557, .083, .115, .384, .034, .84);
        Add("Dial bezel", tube, gold, 0, .667, .099, .14, .032, .14, .92, 90);
        Add("Dial inset", tube, dark, 0, .667, .120, .106, .012, .106, 1, 90);
        Add("Pulse", tube, sky, 0, .667, .131, .071, .016, .071, .84, 90);
        for (int i = 0; i < 3; i++)
            Add($"Charge {i + 1}", box, i < 2 ? sky : trim, 0, .533 - .045 * i, .105, .066, .016, .012);
        foreach (int side in new[] { -1, 1 })
        {
            string suffix = side < 0 ? "_L" : "_R";
            double x = side * .164;
            void Ring(string label, string color, double y, double diameter, double height, double taper = 1) =>
                Add(label + suffix, tube, color, x, y, -.020, diameter, height, diameter, taper);
            Ring("Tank", blue, .682, .221, .57);
            Ring("Shoulder", alloy, .988, .224, .104, .72);
            Ring("Cap", gold, 1.058, .151, .048, .82);
            Ring("Valve", ink, 1.09, .084, .020);
            Ring("Collar", ink, .924, .246, .064);
            Ring("Indicator", sky, .924, .250, .023);
            Ring("Band", gold, .487, .246, .059);
            Ring("Coupler", trim, .367, .189, .152, 1.25);
            Ring("Heat shield", ink, .262, .217, .10, 1.04);
            Ring("Ignition", sky, .190, .163, .054);
            Ring("Flange", gold, .139, .190, .048);
            Ring("Nozzle", trim, .060, .236, .120, .70);
            Ring("Exhaust lip", dark, .015, .246, .030);
            Add("Tank stripe" + suffix, box, ivory, x, .692, .09, .041, .315, .012);
            Add("Shoulder strap" + suffix, box, dark, side * .089, .680, -.210, .059, .562, .067, 1, 0, side * 4);
            Add("Buckle" + suffix, box, gold, side * .103, .512, -.213, .077, .081, .073);
        }
        return new ModelBuilderDocument(name, parts.ToArray(), PreservePartPivots: true);
    }
}
