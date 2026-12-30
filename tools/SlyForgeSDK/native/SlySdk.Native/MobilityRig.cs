using System.IO;

namespace SlySdk.Native;

// Keep the SDK's named mechanical parts and mounts together. The working body is
// assembled from independent, editable primitives without changing the examples.
internal static class MobilityRig
{
    internal static ModelBuilderDocument Design(string kind, string name)
    {
        var rig = SampleObjectModels.Create(kind, name);
        const string frame = "#344860", shell = "#BCD3E4", trim = "#ED923F", glass = "#265A78";
        var parts = new List<ModelBuilderPart>();
        switch (kind)
        {
            case "rc-car":
                Box("chassis", frame, 0, .42, 0, 1.42, .27, 3.2);
                Box("nose", shell, 0, .62, 1.05, 1.38, .23, 1.24, 6);
                Box("rear_deck", shell, 0, .65, -1.12, 1.39, .29, .98);
                Box("windscreen", glass, 0, .87, .46, 1.24, .33, .05, -20);
                foreach (var side in new[] { -1, 1 })
                {
                    Box("sill_" + Side(side), shell, .65 * side, .58, -.1, .16, .29, 1.21);
                    Box("pylon_" + Side(side), frame, .46 * side, .94, -1.45, .09, .3, .11);
                }
                break;
            case "dump-truck":
                Box("chassis", frame, 0, .59, 0, 1.5, .32, 4.14);
                Box("tipper_frame", frame, 0, .81, -.72, 1.46, .21, 2.4);
                Box("cab", shell, 0, .96, 1.38, 1.68, .5, 1.42);
                Box("cab_back", shell, 0, 1.63, .73, 1.68, .97, .12);
                Box("front_glass", glass, 0, 1.63, 2, 1.58, .91, .08, -8);
                Box("roof", frame, 0, 2.13, 1.38, 1.76, .12, 1.55);
                break;
            case "ship":
                Box("cabin", shell, 0, 1.09, .31, .87, .41, 1.09);
                Box("windows", glass, 0, 1.47, .31, .85, .35, 1.07);
                Box("roof", trim, 0, 1.68, .31, 1, .09, 1.19);
                Box("mast", frame, 0, 2.18, .417, .06, 1, .06);
                break;
            case "biplane":
                Box("wing", shell, 0, .88, .43, 4.57, .13, .86);
                Box("tail_plane", shell, 0, 1.09, -1.69, 1.51, .08, .46);
                Box("tail_fin", trim, 0, 1.34, -1.77, .09, .6, .33);
                break;
            case "rc-helicopter":
                Box("tail_boom", frame, 0, 1, -1.39, .14, .14, 1.75, 5);
                Box("tail_fin", trim, 0, 1.15, -2.13, .08, .62, .28);
                Box("stabilizer", shell, 0, 1.03, -1.8, .91, .06, .23);
                break;
            default: throw new ArgumentOutOfRangeException(nameof(kind));
        }

        foreach (var part in rig.Parts)
        {
            var key = part.Name;
            var use = key == "actuator" || (kind switch
            {
                "rc-car" or "dump-truck" => key is "door_latch" or "tipper_axle"
                    || Prefix(key, "wheel_", "hub_", "seat_", "steering_", "headlamp_"),
                "ship" => key is "keel" or "hull" or "gunwale" or "teak_deck" or "rudder_stock" or
                    "stern_bracket" or "mast_light" or "towing_bollard",
                "biplane" => key is "fuselage" or "cockpit" or "tail_skid" or "spinner" or "prop_shaft" or
                    "wind_deflector" || Prefix(key, "engine_", "landing_", "gear_strut_"),
                _ => key is "airframe" or "bubble_canopy" or "transmission" or "nose_searchlight" or "mast"
                    or "mast_bearing" or "tail_shaft" or "tail_rotor" or "rotor_cap"
                    || Prefix(key, "skid_", "rear_support_", "front_support_")
            });
            if (use) parts.Add(key is "airframe" or "fuselage" or "hull" or "engine_cowl" or "transmission"
                ? part with { Hex = shell } : part);
        }
        // The base plane is a monoplane. Its light mounts belong on its single wing.
        var points = kind != "biplane" ? rig.AttachmentPoints :
            rig.AttachmentPoints?.Select(point => point.Name.StartsWith("wingtip_", StringComparison.Ordinal)
                ? point with { Position = point.Position with { X = Math.Sign(point.Position.X) * 2.26, Y = .88 } }
                : point).ToArray();
        return rig with { Parts = [.. parts], AttachmentPoints = points };

        static string Side(int side) => side < 0 ? "left" : "right";
        static bool Prefix(string key, params string[] prefixes) => prefixes.Any(s => key.StartsWith(s, StringComparison.Ordinal));
        void Box(string id, string color, double x, double y, double z, double w, double h, double d, double pitch = 0)
        {
            var box = ModelBuilderDocument.Primitive(ModelBuilderShape.Box, id, 0);
            parts.Add(box with
            {
                Vertices = box.Vertices.Select(v => v with { Y = v.Y - .5 }).ToArray(),
                Translation = new(x, y, z), Scale = new(w, h, d), Rotation = new(pitch, 0, 0), Hex = color
            });
        }
    }

    internal static ProjectArchive Create(ObjectSamples.Spec spec, string name, string author)
    {
        // Use the ordinary SDK controllers and exporter so model changes keep regenerating
        // the node map and, for road vehicles, the mount declarations in vehicles.json.
        var archive = ObjectSamples.Create(spec with { Title = "Vehicle" }, name, author);
        var document = Design(spec.Kind, name);
        var glb = document.BuildGlb();
        var path = ObjectSamples.Model(archive);
        ObjectSamples.Refresh(archive, path, glb);
        archive.Entries[path] = glb;
        archive.Entries["data/ModelBuilder/" + Path.GetFileNameWithoutExtension(path) + ".json"] =
            (document with { ArtifactSha256 = GuestWorkspace.Hash(glb) }).Encode();
        return archive;
    }
}
