using System.IO;
using System.Text.Json.Nodes;
using System.Windows.Media.Media3D;

namespace SlySdk.Native;

internal sealed record LogicVehicleRequest(string Chassis, bool Body, int Turns,
    IReadOnlyDictionary<string,decimal> Values, string ModelHash);

// A conversion is a new road project. The graph, model on disk and bundled
// controller stay independent. The preview and the checked-out body share a GLB.
internal static class LogicVehicle
{
    internal const int Limit = 1024 * 1024;
    internal const string Config = "files/vehicles.json";
    internal const string Draft = "data/ModelBuilder/body.json";
    internal sealed record Assembly(ModelBuilderDocument Model, byte[] Glb);
    internal static ObjectSamples.Spec Road(bool truck) =>
        ObjectSamples.All.Single(s => s.Kind == (truck ? "dump-truck" : "rc-car"));

    internal static ModelBuilderDocument ReadModel(byte[] glb, bool nl)
    {
        // The private asset validator reserves body.glb for the assembled vehicle.
        // Validate the input as a standalone prop under a neutral scratch name.
        var doc = new LogicDocument();
        doc.Assets.Add(LogicDocument.AssetRoot + "vehicle-source.glb", glb);
        LogicAssets.Check(doc, nl);
        var root = GltfMaterialEdit.ReadDocument(glb, out _);
        if (root["animations"]?.AsArray().Count > 0 ||
            root["extras"] is JsonObject extras && extras.ContainsKey("slyforgeVehicle"))
            throw new InvalidDataException(nl ? "Gebruik een zelfstandig, statisch model zonder spelkoppeling."
                : "Use a standalone static model without a game link.");
        var model = StudioGeometry.Read(glb, "Body", null);
        if (model.Parts.Length == 0) throw new InvalidDataException(nl ? "Het model is leeg." : "The model is empty.");
        return model;
    }

    internal static Assembly Assemble(bool truck, ModelBuilderDocument? source, bool body, int turns, bool nl, bool flight = false)
    {
        var rig = flight ? SampleObjectModels.Create("ability", "Jetpack") :
            MobilityRig.Design(Road(truck).Kind, truck ? "Truck" : "Car");
        if (flight) body = true;
        if (source != null)
        {
            // Fit the whole model once, keeping the relative positions and proportions
            // of all its primitives. The supplied wheels and driver mounts stay put.
            var bounds = Rect3D.Empty;
            var parts = source.Parts.Select((part, i) =>
            {
                var matrix = ModelBuilderDocument.PartTransform(part);
                matrix.Rotate(new Quaternion(new Vector3D(0, 1, 0), 90 * turns));
                var points = part.Vertices.Select(v => matrix.Transform(v.ToPoint())).ToArray();
                foreach (var point in points) bounds.Union(point);
                return (part, points, i);
            }).ToArray();
            // The bonnet/roof option keeps the open seat usable even for solid props.
            var (width, height, length) = flight ? (.79,.86,.24) : (truck, body) switch
            {
                (false, true)  => (1.42, 1.02, 3.26),
                (false, false) => (1.12, .61, .85),
                (true, true)   => (1.70, 1.44, 1.51),
                (true, false)  => (1.48, .85, 1.26)
            };
            // Mount a prop on the actual upper face, including the bonnet's slope.
            var anchor = flight ? new Point3D(0,.1,-.068) :
                truck ? new Point3D(0, .73, 1.37) : new Point3D(0, .38, 0);
            ModelBuilderPoint rotation = default;
            if (!body)
            {
                var platform = rig.Parts.Single(p => p.Name == (truck ? "roof" : "nose"));
                anchor = ModelBuilderDocument.Transform(platform, new(0, platform.Vertices.Max(v => v.Y), 0));
                rotation = platform.Rotation;
            }
            var basis = Matrix3D.Identity;
            basis.Rotate(ModelBuilderDocument.Orientation(rotation));
            var factor = 1 / Math.Max(bounds.SizeX / width, Math.Max(bounds.SizeY / height, bounds.SizeZ / length));
            if (!double.IsFinite(factor) || factor <= 0)
                throw new InvalidDataException(nl ? "Het model heeft geen meetbare omvang." : "The model has no measurable extent.");
            var centre = new Point3D(bounds.X + bounds.SizeX / 2, bounds.Y, bounds.Z + bounds.SizeZ / 2);
            var custom = new List<ModelBuilderPart>();
            foreach (var (part, points, i) in parts)
            {
                var local = Rect3D.Empty;
                foreach (var point in points) local.Union(point);
                var pivot = local.Location + (Vector3D)local.Size * .5;
                var origin = anchor + basis.Transform((pivot - centre) * factor);
                // Names from an arbitrary model can never claim a wheel or actuator.
                var label = new string(part.Name.Where(c => !char.IsControl(c)).Take(65).ToArray());
                custom.Add(part with
                {
                    Name = $"custom_{i + 1}_{label}", Translation = new(origin.X, origin.Y, origin.Z),
                    Rotation = rotation, Scale = new(1, 1, 1), Pivot = default(ModelBuilderPoint), ImportSlot = null,
                    Vertices = points.Select(p =>
                    {
                        var v = (p - pivot) * factor;
                        return new ModelBuilderPoint(v.X, v.Y, v.Z);
                    }).ToArray()
                });
            }
            bool Keep(ModelBuilderPart p) => flight
                ? p.Name is "backplate" or "harness" or "actuator" or "fan_spindle" or "fan_cap"
                : !body || (truck
                ? p.Name is not ("cab" or "cab_back" or "front_glass" or "roof")
                : p.Name is not ("nose" or "rear_deck" or "windscreen" or "sill_left" or "sill_right"));
            rig = rig with { Parts = [.. rig.Parts.Where(Keep), .. custom] };
        }
        var result = rig.BuildGlb();
        if (result.Length > Limit)
            throw new InvalidDataException(nl
                ? "Het volledige voertuig overschrijdt 1 MiB. Verklein de texturen of vereenvoudig het model."
                : "The assembled vehicle exceeds 1 MiB. Reduce textures or simplify the model.");
        return new(rig, result);
    }

    private const string Drive = "/vehicles/0/drive/";
    internal static readonly ModValueForm.Layout Flight = new(1, "ability.json", "Flight",
    [
        new("/fuelCapacity","Fuel capacity","Brandstofcapaciteit",Widget:"slider",Min:1,Max:1000,Step:1),
        new("/fuelPerSecond","Fuel use / sec","Brandstofverbruik / sec",Widget:"slider",Min:.1m,Max:1000,Step:.1m),
        new("/fuelRecoveryPerSecond","Fuel recovery / sec","Brandstofherstel / sec",Widget:"slider",Min:0,Max:1000,Step:.1m),
        new("/liftAcceleration","Lift acceleration","Stijgversnelling",Widget:"slider",Min:100,Max:10000,Step:1),
        new("/maxRiseSpeed","Maximum rise speed","Maximale stijgsnelheid",Widget:"slider",Min:50,Max:3000,Step:1)
    ], "Vlucht");
    internal static readonly ModValueForm.Layout Tuning = new(1, Config, "Handling",
    [
        Setting("speedKmh", "Top speed (km/h)", "Topsnelheid (km/u)", 1, 180),
        Setting("reverseKmh", "Reverse (km/h)", "Achteruit (km/u)", 1, 60),
        Setting("steerDegrees", "Steering angle (°)", "Stuurhoek (°)", 1, 60),
        Setting("accelerationMps2", "Acceleration (m/s²)", "Versnelling (m/s²)", .1m, 40),
        Setting("brakeMps2", "Braking (m/s²)", "Remkracht (m/s²)", .1m, 60),
        Setting("ragdollExitKmh", "Fall on exit (km/h)", "Val bij uitstap (km/u)", 0, 180) with
        {
            Help = "Minimum speed for a fall on exit. Set to 0 to turn it off.",
            HelpNl = "Minimumsnelheid voor een val bij uitstappen. Kies 0 om dit uit te zetten."
        }
    ], "Rijgedrag");

    private static ModValueForm.Field Setting(string key, string en, string nl, decimal min, decimal max) =>
        new(Drive + key, en, nl, Widget: "slider", Min: min, Max: max, Step: min == .1m ? .1m : 1);

    internal static ProjectArchive Project(Assembly design, bool truck, string name, string author,
        IReadOnlyDictionary<string, decimal> values, bool flight = false)
    {
        // Keep the ID independent even if the user gives two projects the same name.
        var spec = flight ? ObjectSamples.All.Single(s=>s.Ability) : Road(truck);
        var project = ObjectSamples.Create(spec with { Title = flight ? "Jetpack" : "Vehicle" }, name, author,
            (flight ? "jetpack-" : "vehicle-") + Guid.NewGuid().ToString("N"));
        var path = ObjectSamples.Model(project);
        // Refresh validates the rig, rewrites the mount array and binds node_actuator.
        ObjectSamples.Refresh(project, path, design.Glb);
        project.Entries[path] = design.Glb;
        project.Entries[flight ? "data/ModelBuilder/attachment.json" : Draft] = (design.Model with
            { Name = name, ArtifactSha256 = GuestWorkspace.Hash(design.Glb) }).Encode();
        if (flight)
        {
            var target = GuestBehavior.Assets(GuestBehavior.Kind(project),project.Manifest["id"]!.ToString(),true)[0];
            var layout = Flight with { Target = target };
            var ability = ModValueForm.ReadObject(project.ReadText(target));
            foreach (var field in layout.Fields) ability[field.Path[1..]] = (double)values[field.Path];
            _ = ModValueForm.Bind(layout, ability).ToArray();
            project.SetText(target,ModValueForm.Serialize(ability));
            project.SetText(ModValueForm.SourcePath(target),ModValueForm.Serialize(layout));
            return project;
        }
        var config = ModValueForm.ReadObject(project.ReadText(Config));
        var vehicle = config["vehicles"]![0]!;
        vehicle["health"]!["hardImpactsOnly"] = true;
        vehicle["guardImpact"]!["pushOnly"] = true;
        vehicle["guardImpact"]!["impactThresholdKmh"] = 6;
        vehicle["guardImpact"]!["damagePerKmh"] = 0;
        foreach (var field in Tuning.Fields)
            vehicle["drive"]![field.Path[Drive.Length..]] = (double)values[field.Path];
        _ = ModValueForm.Bind(Tuning, config).ToArray();
        GuestBehavior.CheckVehicleExit(config);
        project.SetText(Config, ModValueForm.Serialize(config));
        project.SetText(ModValueForm.SourcePath(Config), ModValueForm.Serialize(Tuning));
        return project;
    }
}
