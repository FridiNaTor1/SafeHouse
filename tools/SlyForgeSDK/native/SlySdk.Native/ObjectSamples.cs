using System.Globalization;
using System.IO;
using System.Text;
using System.Text.Json;
using System.Text.Json.Nodes;

namespace SlySdk.Native;

// Independent object projects. Only the guest owns control policy, geometry and tuning.
// Stock references are separate editor metadata and never masquerade as guest assets.
internal static class ObjectSamples
{
    internal sealed record Spec(string Kind, string Title, string Part, string PartNl, string Summary, string SummaryNl)
    {
        public bool Ability => Kind == "ability";
        public bool Road => Kind is "rc-car" or "dump-truck";
        public bool Free => !Ability && !Road;
    }
    internal static readonly Spec[] All =
    [
        new("rc-car", "Switchback RC", "rear wing", "achtervleugel",
            "Adjust steering and watch the wing respond to speed. This is a new road vehicle with the SDK driver.",
            "Stel de besturing in en zie hoe de vleugel reageert op snelheid. Een eigen wegvoertuig met de SDK-bestuurder."),
        new("dump-truck", "Quarry Hauler", "tipper bed", "laadbak",
            "Tune acceleration and reverse to raise the bed. The bed has a separate hinge and a visual tilt.",
            "Stel de versnelling in en rijd achteruit om de laadbak te kantelen. De bak heeft een eigen scharnier."),
        new("ability", "Lift Fan", "fan", "ventilator",
            "Set lift and energy use. Follow the input through the C++ controller to a spinning wearable fan.",
            "Wijzig de stuwkracht en het verbruik. Volg de invoer via C++ tot aan de draaiende ventilator."),
        new("biplane", "Cloud Courier", "propeller", "propeller",
            "Explore turn, climb and propeller speed in an original two-wing aircraft.",
            "Bewerk bochten, klimmen en het propellertoerental van een eigen dubbeldekker."),
        new("rc-helicopter", "Harbor Rotor", "main rotor", "hoofdrotor",
            "Edit lift, sideways movement and rotor animation on a compact helicopter.",
            "Bewerk stijgen, zijwaarts bewegen en de rotorsnelheid van een kleine helikopter."),
        new("ship", "Tide Runner", "rudder", "roer",
            "Edit heading, forward speed and the rudder on a new hull.",
            "Pas de koers, snelheid en roeruitslag van een eigen romp aan.")
    ];

    private const string SourceKey = "SlyForge/object/1/";
    private const string Alias = "parts";
    internal static Spec? Of(ProjectArchive? p) => GuestWorkspace.IsGuest(p)
        ? All.FirstOrDefault(x => x.Kind == p!.Manifest["objectSample"]?.ToString()) : null;
    internal static string Model(ProjectArchive p)
        => GuestBehavior.Assets(GuestBehavior.Kind(p), p.Manifest["id"]!.ToString(), true)[1];
    private static byte[] Definition(JsonNode node)
        => JsonSerializer.SerializeToUtf8Bytes(node, new JsonSerializerOptions { WriteIndented = true });
    private static string Kit(params string[] path) => File.ReadAllText(Path.Combine([GuestWorkspace.Kit, ..path]));

    internal static ProjectArchive Create(Spec spec, string name, string author, string? customId = null)
    {
        if (string.IsNullOrWhiteSpace(name) || name.Length > 48 || name.Any(char.IsControl))
            throw new InvalidDataException("Choose a project name of 1 to 48 characters.");
        var p = ProjectArchive.Create(name, author, "");
        if (customId != null) p.Manifest["id"] = customId;
        var id = p.Manifest["id"]!.ToString();
        if (!GuestLibrary.ValidId(id)) throw new InvalidDataException("Choose a different project name.");
        p.Manifest["regions"] = new JsonArray("Europe","USA");
        p.Manifest["objectSample"] = spec.Kind;
        p.Manifest["guestBehavior"] = spec.Ability ? "ability" : "vehicle";
        p.Manifest["policyVersion"] = 2;
        GuestWorkspace.Initialize(p);
        var assets = GuestBehavior.Assets(GuestBehavior.Kind(p), id, true);
        var doc = SampleObjectModels.Create(spec.Kind, name);
        var glb = doc.BuildGlb();
        p.Entries[assets[1]] = glb;
        p.Entries["data/ModelBuilder/" + Path.GetFileNameWithoutExtension(assets[1]) + ".json"] =
            (doc with {ArtifactSha256 = GuestWorkspace.Hash(glb)}).Encode();
        p.SetText("include/behavior.h", Kit("include","sly","behavior.h"));
        p.SetText("include/object_control.h", ControlHeader);
        if (spec.Road)
        {
            var json = RoadSettings(p, glb);
            var vehicle = json["vehicles"]![0]!;
            vehicle["drive"]!["speedKmh"] = spec.Kind == "dump-truck" ? 27 : 53;
            vehicle["drive"]!["accelerationMps2"] = spec.Kind == "dump-truck" ? 6 : 14;
            p.Entries[assets[0]] = Definition(json);
        }
        else if (spec.Ability)
        {
            p.Entries[assets[0]] = JsonSerializer.SerializeToUtf8Bytes(new {
                name, description = "Hold the assigned action to rise. Release it to let the fan cool.",
                schema = 1, behavior = "ability", fuelCapacity = 80, fuelPerSecond = 30,
                fuelRecoveryPerSecond = 26, heatPerSecond = 52, heatRecoveryPerSecond = 45,
                liftAcceleration = 1200, maxRiseSpeed = 650, startSoundFile = "start.wav",
                stopSoundFile = "stop.wav", overheatSoundFile = "limit.wav",
                attachment = new { file = "attachment.glb", joint = 61,
                    offset = new[]{.43,-.23,0}, rotation = new[]{0,-90,90}, scale = .57 }
            }, new JsonSerializerOptions {WriteIndented=true});
            p.Entries[assets[2]]=Tone(320,625);
            p.Entries[assets[3]]=Tone(530,208);
            p.Entries[assets[4]]=Tone(180,120);
        }
        else
        {
            ConfigureFree(p, spec, assets[0]);
            p.SetText("include/pilot.h", PilotHeader);
            p.SetText("src/pilot.cpp", Pilot);
        }
        p.SetText("src/main.cpp", spec.Free ? FreeMain(spec) : GameplayMain(spec, name, id));
        p.SetText("src/object_control.cpp", Controller(spec));
        ModelBindings.Generate(glb, SourceKey + assets[1], Alias).Apply(p, false);
        return p;
    }

    private static JsonObject RoadSettings(ProjectArchive project, byte[] glb)
    {
        // Reuse the normal rig validator, including the wheel, entry and seat checks.
        var temp = ProjectArchive.Create(project.Name, "", "");
        const string model = "assets/models/body.glb";
        temp.Entries[model] = glb;
        SafeHouseVehicleAppearance.Save(temp, model, true);
        var settings = SafeHouseVehicleAppearance.PackageEntries(temp.Entries, project.Manifest).First();
        var data = JsonNode.Parse(settings.Bytes)!.AsObject();
        data["vehicles"]![0]!["id"] = project.Manifest["id"]!.ToString();
        data["vehicles"]![0]!["model"] = "assets/models/vehicles/body.glb";
        return data;
    }

    internal static void Refresh(ProjectArchive project, string path, byte[] glb)
    {
        if (Of(project) is not { } spec || Model(project) != path) return;
        var bindings = ModelBindings.Generate(glb, SourceKey + path, Alias);
        bindings.CheckTarget(project);
        byte[]? updated = null;
        if (spec.Road)
        {
            var settings = JsonNode.Parse(project.ReadText("files/vehicles.json"))!.AsObject();
            var fresh = RoadSettings(project, glb);
            settings["vehicles"]![0]!["mounts"] = fresh["vehicles"]![0]!["mounts"]!.DeepClone();
            updated = Definition(settings);
        }
        bindings.Apply(project, false);
        if (updated != null) project.Entries["files/vehicles.json"] = updated;
    }

    private static byte[] Tone(double from, double to)
    {
        const int rate=22050, n=3308;
        using var buffer = new MemoryStream();
        using var writer = new BinaryWriter(buffer, Encoding.ASCII, leaveOpen:true);
        writer.Write("RIFF"u8); writer.Write(36+2*n); writer.Write("WAVEfmt "u8); writer.Write(16);
        writer.Write((short)1); writer.Write((short)1); writer.Write(rate); writer.Write(rate*2);
        writer.Write((short)2); writer.Write((short)16); writer.Write("data"u8); writer.Write(2*n);
        double phase=0;
        for (int i=0;i<n;++i)
        {
            double t=i/(double)(n-1);
            phase += Math.Tau * (from+(to-from)*t)/rate;
            writer.Write((short)(3200*Math.Sin(phase)*Math.Sin(Math.PI*t)));
        }
        return buffer.ToArray();
    }

    private const string ControlHeader = """
        #pragma once
        #include "behavior.h"
        #include <sly/pose.h>

        namespace object_control {
        // Returns true after answering a model request. No engine pointers cross this boundary.
        bool update(slyforge::behavior::Header request, float dt, float control);
        }
        """ + "\n";

    private static string GameplayMain(Spec spec, string name, string id)
    {
        var starter = Kit("samples",spec.Ability ? "jetpack" : "canal-coupe","src","main.cpp");
        string action = spec.Ability ? "out.actions" : "out.action";
        string signal = spec.Kind switch
        {
            "ability" => "in.active ? 1.f : 0.f",
            "rc-car" => "in.speedKmh / 48.f",
            _ => "bedRaised ? 1.f : 0.f"
        };
        if (spec.Road)
            starter = new GuestGarage("Car",spec.Kind == "rc-car" ? "RC" : "Trucks").ApplyToStarter(starter, name, id);
        // The helper macro names are private to the template.
        starter = starter.ReplaceLineEndings("\n").Replace("CANAL_COUPE_", "SAMPLE_");
        string early = spec.Kind == "dump-truck"
            ? "    static bool bedRaised = false;\n    if (in.header.phase == Control) bedRaised = (in.flags & Reverse) != 0;\n" : "";
        const string guard = "|| !__builtin_isfinite(dt) || dt < 0) return;";
        string registration = $"if ({action} && supportsMotion(in)) {action} |= DefineMotion;";
        if (!starter.Contains(guard) || !starter.Contains(registration))
            throw new InvalidDataException("The installed controller does not match the sample API.");
        return $"// {spec.Title} | Open src/object_control.cpp to edit the {spec.Part}.\n" +
            "// Edit the model in Model Builder. Saving refreshes include/model_parts.hpp.\n" +
            "#include \"object_control.h\"\n" + starter.Replace(guard,guard+"\n"+
                early+"    if ((in.header.phase == ModelLayout || in.header.phase == ModelPose) &&\n"+
                $"        object_control::update(in.header, dt, {signal})) return;\n")
            .Replace(registration, registration+$"\n        if (supportsParts(in)) {action} |= DefineParts;");
    }

    private static string Controller(Spec spec)
    {
        var axis = SampleObjectModels.Axis(spec.Kind);
        var ax = FormattableString.Invariant($"{{{axis.X}, {axis.Y}, {axis.Z}}}");
        string motion = spec.Kind switch
        {
            "rc-car" => "const float target = control * 24.f;\n    angle += (target - angle) * blend;",
            "dump-truck" => "const float target = control * 42.f;\n    angle += (target - angle) * blend;",
            "ship" => "const float angle = control * 30.f;",
            _ => "angle += dt * (80.f + 720.f * control);\n    if (angle >= 360.f) angle -= 360.f;"
        };
        return $$"""
            #include <sly/sdk.h>
            #include "object_control.h"
            #include "model_parts.hpp"

            using namespace slyforge::behavior;

            // The model's actuator mesh is the {{spec.Part}}. Select it in Model Builder.
            // Rename it there and the compiler will show you which symbol needs updating.
            bool object_control::update(Header request, float dt, float control) {
                constexpr auto& part = model_parts::node_actuator;
                if (request.phase == ModelLayout) {
                    PartLayout layout{request};
                    layout.add(part.index);
                    sly_mod_submit_frame(&layout, sizeof layout);
                    return true;
                }
                if (request.phase != ModelPose) return false;

                // Animate around the authored pivot in metres. This does not move collision.
                {{(spec.Kind == "ship" ? "(void)dt; // The helm already smooths the rudder in drive()." : "static float angle = 0.f;\n    if (dt > .1f) dt = .1f;")}}
                if (control > 1.f) control = 1.f;
                if (control < -1.f) control = -1.f;
                {{(spec.Road ? "const float blend = dt * 5.f;" : spec.Kind == "ship" ? "" : "// Spin faster when the input rises.")}}
                {{motion}}
                PoseResult pose{request};
                pose.hinge(part, part.model_pivot, {{ax}}, angle);
                sly_mod_submit_frame(&pose, sizeof pose);
                return true;
            }
            """ + "\n";
    }

    internal static string? Mode(ProjectArchive? p) => Of(p) switch {
        { Free:true, Kind:"ship" } => "water",
        { Free:true } => "air",
        { Road:true } when p!.Entries.ContainsKey(GuestVehicleLink.EditKey) => "ground",
        _ => null
    };

    private static void ConfigureFree(ProjectArchive p, Spec spec, string config)
    {
        p.Entries[config] = JsonSerializer.SerializeToUtf8Bytes(new {
            schemaVersion = 1, vehicles = Array.Empty<int>(),
            @object = new {id=p.Manifest["id"]!.ToString(),mode=Mode(p),model="assets/models/vehicles/body.glb"}
        }, new JsonSerializerOptions{WriteIndented=true});
        var manifest = JsonNode.Parse(p.ReadText(GuestWorkspace.Manifest))!.AsObject();
        manifest["permissions"] = new JsonArray("runtime.basic","behavior.vehicle");
        p.SetText(GuestWorkspace.Manifest, Encoding.UTF8.GetString(Definition(manifest))+"\n");
    }

    private const string PilotHeader = """
        #pragma once
        #include <sly/object.h>

        namespace pilot {
        struct Controls { float throttle, turn, lift; };
        void reset();
        Controls read(const slyforge::behavior::ObjectFrame& frame);
        }
        """ + "\n";

    // A small feedback controller. The game supplies only a snapshot and mapped buttons.
    private const string Pilot = """
        #include "pilot.h"
        using namespace slyforge::behavior;

        namespace pilot {
        // Edit this route in metres. X is right, Z is forward. Air samples also use altitude.
        struct Point { float x, z, altitude; };
        static constexpr Point route[] = {
            {  0,  30,  7 }, { 28,  30, 10 }, { 28, -20,  8 },
            {-26, -20, 12 }, {-26,  30,  7 }
        };
        static constexpr unsigned count = sizeof(route) / sizeof(route[0]);
        static bool automatic;
        static unsigned next;

        void reset() { automatic = false; next = 0; }

        static float clamp(float value) {
            return value < -1.f ? -1.f : value > 1.f ? 1.f : value;
        }

        // Compass bearing in degrees without a math library. Yaw zero looks along +Z.
        static float bearing(float x, float z) {
            const float side = __builtin_fabsf(x);
            const float ahead = __builtin_fabsf(z);
            if (side + ahead < .001f) return 0.f;
            const float ratio = side > ahead ? ahead / side : side / ahead;
            float angle = ratio * (45.f + 15.6f * (1.f - ratio));
            if (side > ahead) angle = 90.f - angle;
            if (z < 0.f) angle = 180.f - angle;
            return x < 0.f ? -angle : angle;
        }

        Controls read(const ObjectFrame& frame) {
            // Tap Triangle to start or stop. Steering or touching the throttle takes over.
            if (frame.pressed & ObjectTriangle) automatic = !automatic;
            const auto buttons = frame.held;
            if (__builtin_fabsf(frame.leftX) > .15f ||
                (buttons & (ObjectCross | ObjectSquare | ObjectL1 | ObjectR1 | ObjectL2 | ObjectR2)))
                automatic = false;
            if (!automatic) return {
                float(bool(buttons & ObjectCross)) - float(bool(buttons & ObjectSquare)),
                frame.leftX,
                float(bool(buttons & ObjectR2)) - float(bool(buttons & ObjectL2))
            };

            const auto pos = frame.position;
            const float dx = route[next].x - pos.x, dz = route[next].z - pos.z;
            if (dx * dx + dz * dz < 6.f * 6.f) next = (next + 1) % count;
            const auto goal = route[next];
            float error = bearing(goal.x - pos.x, goal.z - pos.z) - frame.yaw;
            if (error > 180.f) error -= 360.f;
            if (error < -180.f) error += 360.f;
            const float throttle = __builtin_fabsf(error) > 40.f ? .08f : .52f;
            const float lift = frame.mode == ObjectAir ? clamp((goal.altitude - pos.y) * .28f) : 0.f;
            return {throttle, clamp(error / 30.f), lift};
        }
        }
        """ + "\n";

    private static string FreeMain(Spec spec)
    {
        var state = spec.Kind == "ship" ? "speed, partInput, yawRate, heel" : "speed, partInput";
        var reset = spec.Kind == "ship" ? "yawRate = heel = " : "";
        var ship = spec.Kind == "ship";
        var readInput = ship ? """
            // Release the wheel and coast while the left stick moves the player.
            const bool walking = (in.held & OnDeck) != 0;
            if (walking) pilot::reset();
            const auto input = walking ? pilot::Controls{} : pilot::read(in);
            """ : "const auto input = pilot::read(in);";
        var sendMotion = ship ? """
            if (useDeck) {
                DeckResult reply{out};
                if (!(in.held & ReturningToHelm)) {
                    if (in.pressed & ObjectL1) {
                        reply.action = walking ? TakeHelm : LeaveHelm;
                    } else if (walking) {
                        reply.walkRight = in.leftX;
                        reply.walkForward = in.leftY;
                        const bool atRail = in.held & (AtPort | AtStarboard);
                        if ((in.pressed & ObjectCross) && atRail && (in.held & StationReady))
                            reply.action = UseStation;
                    }
                }
                sly_mod_submit_frame(&reply, sizeof reply);
                return;
            }
            sly_mod_submit_frame(&out, sizeof out);
            """ : "sly_mod_submit_frame(&out, sizeof out);";
        var register = ship ? """
            out.action = AddToMenu | DefineObject | DefineParts;
            useDeck = supportsDeck(in);
            if (useDeck) out.action |= DefineDeck;
            """ : "out.action = AddToMenu | DefineObject | DefineParts;";
        var control = spec.Kind switch
        {
            "ship" => """
                // Manual steering and the pilot share this motion, including during handover.
                if (dt > .1f) dt = .1f;
                const auto ease = [dt](float value, float goal, float seconds) {
                    return value + (goal - value) * (dt / (seconds + .5f * dt));
                };

                // Let the hull coast in neutral. Opposite thrust slows it before reversing.
                const float targetSpeed = throttle < 0.f ? throttle * 5.f : throttle * 12.f;
                const float acceleration = throttle == 0.f ? 2.4f : speed * throttle < 0.f ? 6.f : 5.f;
                const float previousSpeed = speed;
                speed = approach(speed, targetSpeed, dt * acceleration);
                out.forward = .5f * (previousSpeed + speed);

                // The visible rudder can move at rest. The hull needs water flowing past it.
                const float previousRudder = partInput;
                partInput = ease(previousRudder, turn, .12f);
                const float rudder = .5f * (previousRudder + partInput);
                const float flow = 1.15f * out.forward / (1.8f + __builtin_fabsf(out.forward));
                const float targetYaw = rudder * flow * 38.f;
                const float previousYaw = yawRate;
                yawRate = ease(yawRate, targetYaw, targetYaw * yawRate < 0.f ? .14f : .19f);
                out.yawRate = .5f * (previousYaw + yawRate);

                // Heel builds gently from lateral acceleration during a sustained turn.
                const float load = (out.forward / 12.f) * (out.yawRate / 38.f);
                heel = ease(heel, -.75f * load, .35f);
                out.roll = heel;
                """,
            "biplane" => """
                // Ease into forward flight. Pitch up to climb and bank into turns.
                speed = approach(speed, throttle * 34.f, dt * 14.f);
                out.forward = speed;
                out.yawRate = turn * 80.f;
                out.up = lift * 12.f;
                out.pitch = lift * 22.f;
                out.roll = turn * 45.f;
                partInput = __builtin_fabsf(speed) / 34.f;
                """,
            _ => """
                // Hover when idle. Hold the shoulder buttons to slide sideways.
                const float slide = float(bool(in.held & ObjectR1)) - float(bool(in.held & ObjectL1));
                speed = approach(speed, throttle * 18.f, dt * 12.f);
                out.forward = speed;
                out.right = slide * 9.f;
                out.yawRate = turn * 115.f;
                out.up = lift * 9.f;
                out.pitch = -speed * .75f;
                out.roll = slide * 14.f;
                partInput = .65f + lift * .35f;
                """
        };
        return $$"""
            // {{spec.Title}} | Use Test World. Edit src/object_control.cpp to change the {{spec.Part}}.
            // Save in Model Builder to refresh include/model_parts.hpp.
            #include <sly/sdk.h>
            #include "object_control.h"
            #include "pilot.h" // Triangle toggles the route in src/pilot.cpp.

            using namespace slyforge::behavior;
            static float {{state}};
            {{(ship ? "static bool useDeck;" : "")}}

            static float approach(float value, float goal, float step) {
                if (goal > value + step) return value + step;
                if (goal < value - step) return value - step;
                return goal;
            }

            // Input comes from the current SafeHouse mapping. Speeds are metres per second.
            static void drive(const ObjectFrame& in, float dt) {
                ObjectResult out{in.header};
                {{readInput.ReplaceLineEndings("\n    ")}}
                const float throttle = input.throttle, turn = input.turn;
                {{(spec.Kind != "ship" ? "const float lift = input.lift;" : "")}}
                {{control.ReplaceLineEndings("\n    ")}}
                {{sendMotion.ReplaceLineEndings("\n    ")}}
            }

            int sly_mod_init() { pilot::reset(); {{reset}}speed = partInput = 0.f; return SLY_OK; }
            void sly_mod_shutdown() {}
            void sly_mod_update(float dt) {
                if (!__builtin_isfinite(dt) || dt < 0.f) return;
                ObjectFrame input{};
                if (sly_mod_read_frame(&input, sizeof input) == SLY_OK) {
                    if (input.header.kind == Vehicle && input.header.phase == ObjectControl &&
                        input.mode == {{(spec.Kind == "ship" ? "ObjectWater" : "ObjectAir")}})
                        drive(input, dt);
                    return;
                }
                VehicleFrame in{};
                if (sly_mod_read_frame(&in, sizeof in) != SLY_OK || in.header.kind != Vehicle) return;
                if (in.header.phase == Register) {
                    VehicleResult out{};
                    out.header = in.header;
                    if (supportsObject(in) && supportsParts(in)) {
                        {{register.ReplaceLineEndings("\n            ")}}
                    }
                    sly_mod_submit_frame(&out, sizeof out);
                    return;
                }
                object_control::update(in.header, dt, partInput);
            }
            """ + "\n";
    }
}
