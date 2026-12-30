using P = SlySdk.Native.ModelBuilderPoint;
using Mount = SlySdk.Native.ModelBuilderAttachmentKind;

namespace SlySdk.Native;

// Model space uses metres, +Y up, +Z forward. Keep one independently
// addressable mesh for the entire moving assembly, including all its blades.
internal static class SampleObjectModels
{
    internal static ModelBuilderDocument Create(string kind, string name) => new Builder(kind).Build(name);

    internal static ModelBuilderPoint Axis(string kind) => kind switch
    {
        "rc-car" => new(1, 0, 0),
        "dump-truck" => new(-1, 0, 0),
        "biplane" or "ability" => new(0, 0, 1),
        "rc-helicopter" or "ship" => new(0, 1, 0),
        _ => throw new ArgumentOutOfRangeException(nameof(kind), kind, "Unknown sample object.")
    };

    internal static ModelBuilderPoint Pivot(string kind) => kind switch
    {
        "rc-car" => new(0, 1.08, -1.45),
        "dump-truck" => new(0, .96, -1.87),
        "biplane" => new(0, 1.18, 1.74),
        "rc-helicopter" => new(0, 1.78, .24),
        "ship" => new(0, .36, -2.16),
        "ability" => new(0, .58, -.26),
        _ => throw new ArgumentOutOfRangeException(nameof(kind), kind, "Unknown sample object.")
    };

    private sealed class Builder(string kind)
    {
        private const string Ink = "#172339", Tyre = "#252B3A", Metal = "#748FA4", Silver = "#C4D5D6";
        private const string Ivory = "#FFF0CE", Gold = "#FFB533", Coral = "#EE543C", Glass = "#24617E";
        private const string Mint = "#66EDC3", Teal = "#079A9B", Navy = "#244661", Lamp = "#FFF297";
        private static readonly P AlongX = new(0, 0, 90), AlongZ = new(90, 0, 0);
        private static readonly (int Sign, string Name)[] Sides = [(-1, "left"), (1, "right")];

        private readonly List<ModelBuilderPart> parts = [];
        private readonly List<ModelBuilderAttachmentPoint> mounts = [];
        private P Hinge => Pivot(kind);

        internal ModelBuilderDocument Build(string name)
        {
            Point("actuator_hinge", Mount.Hinge, Hinge);
            switch (kind)
            {
                case "rc-car": RallyCar(); break;
                case "dump-truck": DumpTruck(); break;
                case "biplane": Biplane(); break;
                case "rc-helicopter": Helicopter(); break;
                case "ship": Tugboat(); break;
                case "ability": TurbinePack(); break;
            }
            return new(name, [.. parts], PreservePartPivots: true, AttachmentPoints: [.. mounts]);
        }

        private void Point(string name, Mount type, P position) => mounts.Add(new(name, type, position, default));

        private void Box(string name, string color, P center, P size, P rotation = default) =>
            Primitive(ModelBuilderShape.Box, name, color, center, size, rotation);

        private void Tube(string name, string color, P center, double diameter, double length, P rotation = default) =>
            Primitive(ModelBuilderShape.Cylinder, name, color, center, new(diameter, length, diameter), rotation);

        private void Primitive(ModelBuilderShape shape, string name, string color, P center, P size, P rotation)
        {
            var template = ModelBuilderDocument.Primitive(shape, name, 0);
            parts.Add(template with
            {
                Vertices = template.Vertices.Select(v => v with { Y = v.Y - .5 }).ToArray(),
                Translation = center, Scale = size, Rotation = rotation, Hex = color
            });
        }

        // Join successive counter-clockwise outlines and cap the two ends. A
        // centre fan also handles the concave, star-shaped outline of a rotor.
        private void Solid(string name, string color, P origin, P rotation, params P[][] rings)
        {
            int n = rings[0].Length;
            var vertices = rings.SelectMany(ring => ring).ToList();
            var faces = new List<ModelBuilderTriangle>();
            for (int row = 1; row < rings.Length; row++)
            for (int i = 0; i < n; i++)
            {
                int a = (row - 1) * n + i, b = (row - 1) * n + (i + 1) % n;
                int face = faces.Count;
                faces.Add(new(face, new(a, new(0, 0)), new(b, new(1, 0)), new(b + n, new(1, 1))));
                faces.Add(new(face, new(a, new(0, 0)), new(b + n, new(1, 1)), new(a + n, new(0, 1))));
            }
            Cap(0, true);
            Cap(rings.Length - 1, false);
            parts.Add(new(name, ModelBuilderShape.Box, [.. vertices], origin, rotation, new(1, 1, 1),
                color, new(1, 1), default, Topology: [.. faces], Pivot: name == "actuator" ? new P() : null));

            void Cap(int row, bool reverse)
            {
                var ring = rings[row];
                int middle = vertices.Count, face = faces.Count;
                vertices.Add(new(ring.Average(v => v.X), ring.Average(v => v.Y), ring.Average(v => v.Z)));
                for (int i = 0; i < n; i++)
                {
                    var a = Rim(i);
                    var b = Rim((i + 1) % n);
                    faces.Add(new(face, new(middle, new(.5, .5)), reverse ? b : a, reverse ? a : b));
                }
                ModelBuilderCorner Rim(int index)
                {
                    double angle = Math.Tau * index / n;
                    return new(row * n + index, new(.5 + .5 * Math.Cos(angle), .5 + .5 * Math.Sin(angle)));
                }
            }
        }

        // Width and height describe the complete section at a given Z.
        private readonly record struct Section(double Z, double Y, double Width, double Height);

        private void Body(string name, string color, bool round, params Section[] sections)
        {
            Solid(name, color, default, default, sections.Select(section =>
            {
                double x = section.Width / 2, h = section.Height / 2, y = section.Y, z = section.Z;
                if (round)
                    return Enumerable.Range(0, 12).Select(i =>
                        new P(x * Math.Cos(i * Math.Tau / 12), y + h * Math.Sin(i * Math.Tau / 12), z)).ToArray();
                return new P[] { new(-.76*x,y-h,z), new(.76*x,y-h,z), new(x,y-.44*h,z), new(x,y+.44*h,z),
                    new(.76*x,y+h,z), new(-.76*x,y+h,z), new(-x,y+.44*h,z), new(-x,y-.44*h,z) };
            }).ToArray());
        }

        private void Rotor(string name, string color, P hub, double radius, double thickness,
                           int blades, double width, P rotation)
        {
            Solid(name, color, hub, rotation, Outline(-thickness / 2), Outline(thickness / 2));
            P[] Outline(double depth)
            {
                var contour = new List<P>();
                for (int blade = 0; blade < blades; blade++)
                {
                    double start = blade * Math.Tau / blades;
                    Add(.13, -1.25);
                    Add(.35, -.64);
                    Add(.84, -.32);
                    Add(.98, -.11);
                    Add(1, .06);
                    Add(.965, .23);
                    Add(.73, .36);
                    Add(.31, .55);
                    Add(.13, 1.08);

                    void Add(double reach, double sweep)
                    {
                        double a = start + sweep * width;
                        contour.Add(new(radius * reach * Math.Cos(a), radius * reach * Math.Sin(a), depth));
                    }
                }
                return [.. contour];
            }
        }

        private void RunningGear(double track, double front, double rear, double radius, double width, string rim)
        {
            foreach (var (side, label) in Sides)
            foreach (var (axle, z) in new[] { ("front", front), ("rear", rear) })
            {
                string suffix = axle + "_" + label;
                Tube("wheel_" + suffix, Tyre, new(side * track / 2, radius, z), 2 * radius, width, AlongX);
                Tube("hub_" + suffix, rim, new(side * (track + width) / 2, radius, z), radius * 1.12, .048, AlongX);
            }
        }

        private void Controls(P seat, P entry, P handle, P lights)
        {
            Point("driver_seat", Mount.Seat, seat);
            Point("driver_entry", Mount.Interaction, entry);
            Point("driver_handle", Mount.Interaction, handle);
            Box("door_latch", Silver, handle, new(.06, .048, .17));
            Box("seat_cushion", Tyre, seat with { Y = seat.Y - .06 }, new(.58, .12, .54));
            Box("seat_back", Ink, new(seat.X, seat.Y + .21, seat.Z - .27), new(.57, .56, .12), new(-10, 0, 0));
            var steering = new P(seat.X, seat.Y + .28, seat.Z + .53);
            Box("steering_bar", Ink, steering, new(.39, .05, .06));
            Tube("steering_column", Metal, steering with { Y = steering.Y - .15 }, .064, .32);
            foreach (var (s, side) in Sides)
            {
                var grip = steering with { X = steering.X + s * .16 };
                Tube("steering_" + side, Tyre, grip, .058, .15);
                Point("driver_" + side + "_grip", Mount.Interaction, grip);
                var light = lights with { X = s * lights.X };
                Box("headlamp_" + side, Lamp, light, new(.29, .135, .068));
                Point("headlight_" + side, Mount.Light, light with { Z = light.Z + .04 });
            }
        }

        private void RallyCar()
        {
            Body("chassis", Ink, false, new(-1.64,.42,1.26,.23), new(-.74,.40,1.43,.34),
                new(.85,.40,1.43,.34), new(1.68,.37,1.25,.18));
            Body("sport_nose", Teal, false, new(.43,.64,1.37,.37), new(.91,.63,1.42,.34),
                new(1.61,.51,1.38,.22), new(1.70,.47,1.29,.17));
            Body("rear_deck", Teal, false, new(-1.62,.60,1.37,.32), new(-.82,.64,1.4,.39), new(-.64,.64,1.32,.36));
            Box("splitter", Ink, new(0,.29,1.57), new(1.49,.082,.34));
            Box("air_intake", Tyre, new(0,.46,1.705), new(.58,.13,.039));
            Box("windscreen", Glass, new(0,.89,.45), new(1.22,.31,.06), new(-24,0,0));
            Box("windscreen_rim", Silver, new(0,1.036,.385), new(1.25,.04,.063));
            Box("racing_stripe", Gold, new(0,.725,1.21), new(.27,.025,.79), new(14.5,0,0));
            Box("roll_bar", Ink, new(0,1.24,-.58), new(1.02,.08,.08));
            foreach (var (s, side) in Sides)
            {
                Box("sill_" + side, Teal, new(s*.64,.57,-.06), new(.17,.34,1.26));
                Box("flash_" + side, Gold, new(s*.73,.57,-.06), new(.031,.094,1.13), new(-6,0,0));
                Box("mirror_" + side, Coral, new(s*.76,.87,.39), new(.27,.11,.15));
                Box("roll_post_" + side, Ink, new(s*.47,.94,-.58), new(.08,.60,.08));
                Box("wing_pylon_" + side, Metal, new(s*.48,.91,-1.45), new(.08,.34,.12));
                Box("tail_lamp_" + side, Coral, new(s*.44,.62,-1.628), new(.36,.11,.048));
            }
            // The rear wing tips and centre airfoil move as one piece.
            Solid("actuator", Gold, Hinge, default, Foil(-.15,.82,.055), Foil(.05,.91,.08), Foil(.16,.76,.045));
            RunningGear(1.74, 1.10, -1.10, .34, .286, Ivory);
            Controls(new(0,.63,-.25), new(-1.29,.44,-.13), new(-.74,.70,-.31), new(.45,.51,1.686));
            static P[] Foil(double z, double w, double t) =>
                [new(-w,-t/2,z), new(w,-t/2,z), new(w,t/2,z), new(-w,t/2,z)];
        }

        private void DumpTruck()
        {
            Box("chassis", Ink, new(0,.59,0), new(1.5,.32,4.14));
            Box("tipper_frame", Navy, new(0,.81,-.72), new(1.46,.21,2.4));
            Tube("tipper_axle", Metal, Hinge, .17, 1.96, AlongX);
            Box("cab", Gold, new(0,.956,1.38), new(1.68,.50,1.42));
            Box("cab_back", Gold, new(0,1.63,.73), new(1.68,.97,.12));
            Box("windscreen", Glass, new(0,1.63,2.004), new(1.48,.89,.085), new(-9,0,0));
            Box("sun_visor", Navy, new(0,2.082,1.97), new(1.88,.085,.38));
            Box("roof", Ivory, new(0,2.15,1.38), new(1.86,.132,1.61));
            Box("front_bumper", Metal, new(0,.56,2.094), new(1.87,.22,.21));
            Box("radiator", Ink, new(0,.942,2.099), new(.77,.42,.058));
            for (int row = 0; row < 3; row++)
                Box("grille_" + row, Metal, new(0,.82 + .12*row,2.137), new(.67,.043,.036));
            foreach (var (s, side) in Sides)
            {
                Box("cab_pillar_" + side, Gold, new(s*.785,1.63,2.00), new(.125,.96,.12), new(-9,0,0));
                Box("cab_step_" + side, Metal, new(s*.875,.62,.75), new(.26,.09,.38));
                Box("mirror_brace_" + side, Ink, new(s*.934,1.73,1.89), new(.33,.047,.05));
                Box("mirror_" + side, Navy, new(s*1.065,1.69,1.89), new(.14,.28,.10));
                Tube("beacon_base_" + side, Ink, new(s*.63,2.24,1.74), .21, .064);
                Tube("beacon_" + side, Coral, new(s*.63,2.32,1.74), .157, .14);
                Box("tail_lamp_" + side, Coral, new(s*.53,.63,-2.085), new(.29,.12,.064));
            }
            // Traverse the outer shell, rim, then the inner walls back to the
            // floor. The hollow load bed is a single closed, editable mesh.
            Solid("actuator", "#F28A27", Hinge, new(-90,0,0), Tray(.78,2.28,.07,.00,.00),
                Tray(.91,2.34,.10,.17,.17), Tray(1.02,2.42,.18,1.02,.76),
                Tray(.922,2.32,.08,1.02,.76), Tray(.79,2.22,.015,.16,.16));
            RunningGear(1.89, 1.38, -1.31, .445, .352, Gold);
            Controls(new(-.33,1.23,1.26), new(-1.41,.56,1.02), new(-.853,1.095,1.07), new(.62,.95,2.10));
            static P[] Tray(double x, double front, double rear, double high, double low) =>
                [new(-x,-front,high), new(x,-front,high), new(x,rear,low), new(-x,rear,low)];
        }

        private void Biplane()
        {
            const string Red = "#CD3545";
            Body("fuselage", Red, true, new(-2.01,1.04,.135,.17), new(-1.37,1.04,.35,.37),
                new(-.46,1.07,.72,.69), new(.54,1.13,.91,.86), new(1.38,1.18,.88,.87));
            Tube("engine_band", Ivory, new(0,1.18,1.395), .90, .14, AlongZ);
            Tube("engine_cowl", Red, new(0,1.18,1.52), .94, .18, AlongZ);
            Tube("engine_face", Ink, new(0,1.18,1.62), .789, .045, AlongZ);
            Tube("prop_shaft", Metal, new(0,1.18,1.683), .18, .16, AlongZ);
            Rotor("actuator", Gold, Hinge, .996, .071, 2, .38, new(0,0,31));
            Tube("spinner", Red, new(0,1.18,1.828), .29, .146, AlongZ);
            Tube("spinner_button", Ivory, new(0,1.18,1.915), .148, .06, AlongZ);
            Body("cockpit_lip", Gold, true, new(-.73,1.324,.22,.07), new(-.42,1.397,.56,.14), new(-.11,1.441,.37,.11));
            Body("cockpit", Ink, true, new(-.69,1.36,.19,.076), new(-.42,1.438,.48,.12), new(-.12,1.482,.29,.07));
            Box("wind_deflector", Glass, new(0,1.548,-.095), new(.42,.225,.053), new(-23,0,0));
            Point("pilot_seat", Mount.Seat, new(0,1.338,-.45));
            Point("cockpit_entry", Mount.Interaction, new(-.58,.99,-.42));
            Box("tail_plane", Ivory, new(0,1.09,-1.69), new(1.51,.062,.46));
            Body("tail_fin", Red, false, new(-1.99,1.33,.092,.62), new(-1.74,1.39,.102,.75), new(-1.22,1.14,.073,.12));
            Box("tail_skid", Ink, new(0,.873,-1.85), new(.066,.355,.072), new(28,0,0));
            Tube("landing_axle", Metal, new(0,.224,.715), .088, 1.33, AlongX);
            foreach (var (layer, y, z, width) in new[] { ("upper", 1.925, .53, 4.65), ("lower", .875, .39, 4.19) })
            {
                Body(layer + "_wing", Red, false, new(z-.49,y,width-.25,.054),
                    new(z+.18,y+.021,width,.132), new(z+.46,y,width-.11,.068));
                foreach (var (s, side) in Sides)
                    Box(layer + "_tip_" + side, Ivory, new(s*(width/2-.117),y+.015,z),
                        new(.17,.143,.837));
            }
            foreach (var (s, side) in Sides)
            {
                Box("wing_strut_front_" + side, Ink, new(s*1.65,1.40,.755), new(.061,1.067,.064), new(8,0,0));
                Box("wing_strut_back_" + side, Ink, new(s*1.65,1.40,.156), new(.061,1.087,.064), new(8,0,0));
                Box("wing_brace_" + side, Gold, new(s*1.65,1.4,.455), new(.043,1.275,.043), new(-31,0,0));
                Box("cabane_" + side, Ink, new(s*.39,1.577,.59), new(.055,.81,.065), new(0,0,-s*18));
                Box("gear_strut_" + side, Metal, new(s*.441,.535,.709), new(.085,.806,.078), new(0,0,s*31));
                Tube("landing_wheel_" + side, Tyre, new(s*.643,.224,.715), .448, .139, AlongX);
                Tube("landing_hub_" + side, Red, new(s*.715,.224,.715), .24, .047, AlongX);
                Point("wingtip_" + side, Mount.Light, new(s*2.29,1.94,.76));
            }
        }

        private void Helicopter()
        {
            const string Lime = "#B9CF39";
            Body("airframe", Lime, true, new(-.91,.891,.267,.372), new(-.40,.88,.82,.96),
                new(.34,.83,1.09,1.045), new(.976,.799,.789,.787), new(1.193,.766,.386,.34));
            Body("bubble_canopy", "#275171", true, new(.16,1.02,1.00,.78), new(.58,1.009,1.053,.88),
                new(1.036,.947,.852,.68), new(1.252,.842,.37,.28));
            Body("belly", Navy, true, new(-.54,.573,.50,.27), new(.36,.485,.894,.43), new(1.124,.624,.574,.29));
            Body("tail_boom", Navy, true, new(-2.263,1.082,.112,.127), new(-.84,.93,.256,.269), new(-.49,.911,.503,.412));
            Body("vertical_fin", Lime, false, new(-2.312,1.171,.069,.76), new(-2.16,1.196,.08,.725), new(-1.918,1.094,.067,.199));
            Box("stabilizer", Coral, new(0,1.012,-1.813), new(.898,.048,.193));
            Tube("tail_shaft", Metal, new(.089,1.177,-2.163), .093, .193, AlongX);
            Rotor("tail_rotor", Ivory, new(.184,1.177,-2.163), .358, .039, 3, .29, new(0,90,0));
            Tube("tail_cap", Coral, new(.218,1.177,-2.163), .099, .061, AlongX);
            Body("transmission", Lime, false, new(-.58,1.224,.28,.21), new(-.148,1.36,.61,.364), new(.466,1.355,.459,.278));
            Tube("mast_bearing", Ink, new(0,1.527,.24), .323, .116);
            Tube("mast", Silver, new(0,1.682,.24), .11, .248);
            Rotor("actuator", Ink, Hinge, 2.162, .064, 3, .157, new(-90,19,0));
            Tube("rotor_cap", Coral, new(0,1.844,.24), .274, .114);
            Box("nose_searchlight", Lamp, new(0,.662,1.144), new(.196,.118,.123));
            Point("searchlight", Mount.Light, new(0,.662,1.214));
            Point("pilot_seat", Mount.Seat, new(0,.758,.479));
            Point("sling_hook", Mount.Interaction, new(0,.242,.11));
            foreach (var (s, side) in Sides)
            {
                Tube("skid_" + side, Metal, new(s*.476,.052,.09), .104, 1.704, AlongZ);
                Tube("skid_tip_" + side, Metal, new(s*.476,.107,1.033), .104, .256, new(61,0,0));
                Box("rear_support_" + side, Ink, new(s*.382,.302,-.352), new(.079,.582,.095), new(0,0,s*21));
                Box("front_support_" + side, Ink, new(s*.382,.302,.616), new(.079,.582,.095), new(0,0,s*21));
                Box("canopy_frame_" + side, Lime, new(s*.493,1.008,.245), new(.095,.68,.069), new(12,0,0));
                Box("access_panel_" + side, Navy, new(s*.448,.892,-.134), new(.036,.278,.27));
                Box("rescue_flash_" + side, Coral, new(s*.469,.898,-.141), new(.039,.187,.076), new(28,0,0));
                Tube("air_inlet_" + side, Ink, new(s*.259,1.343,-.208), .204, .413, AlongZ);
            }
        }

        private void Tugboat()
        {
            const string Hull = "#1D4568";
            // Waterline, flared bulwark and wooden deck follow the same stations.
            HullLayer("keel", Coral, .036, .387, .66, .94);
            HullLayer("hull", Hull, .384, .786, .94, 1);
            HullLayer("gunwale", Ivory, .781, .864, 1.015, 1.02);
            HullLayer("teak_deck", "#B47548", .86, .889, .964, .964);
            Tube("rudder_stock", Metal, new(0,.461,-2.16), .103, .789);
            Box("stern_bracket", Navy, new(0,.664,-2.078), new(.22,.136,.274));
            Solid("actuator", Gold, Hinge, default, Blade(-.465,.139,.014), Blade(-.321,.231,-.028), Blade(.032,.246,0));
            Box("wheelhouse", Ivory, new(0,1.124,.235), new(1.108,.482,1.505));
            Box("wheelhouse_glass", Glass, new(0,1.563,.235), new(1.138,.459,1.515));
            Box("roof", Coral, new(0,1.849,.235), new(1.345,.145,1.759));
            Box("center_post", Ivory, new(0,1.576,.999), new(.077,.491,.073));
            Tube("funnel", Gold, new(0,1.434,-.966), .497, 1.13);
            Tube("funnel_band", Coral, new(0,1.827,-.966), .508, .133);
            Tube("funnel_cap", Ink, new(0,2.016,-.966), .563, .177);
            Tube("mast", Metal, new(0,2.241,.417), .067, .717);
            Box("signal_bar", Navy, new(0,2.426,.417), new(1.014,.055,.061));
            Tube("mast_light", Lamp, new(0,2.632,.417), .129, .142);
            Point("mast_lamp", Mount.Light, new(0,2.702,.417));
            Point("captain_seat", Mount.Seat, new(0,1.252,.404));
            Point("tow_line", Mount.Interaction, new(0,1.083,-1.765));
            Tube("towing_bollard", Ink, new(0,1.003,-1.765), .216, .272);
            Tube("bollard_cap", Metal, new(0,1.164,-1.765), .307, .067);
            foreach (var (s, side) in Sides)
            {
                Box("bridge_rear_" + side, Ivory, new(s*.544,1.567,-.491), new(.092,.478,.104));
                Box("bridge_front_" + side, Ivory, new(s*.544,1.567,.968), new(.092,.478,.104));
                Box("bridge_divider_" + side, Ivory, new(s*.565,1.567,.231), new(.063,.478,.068));
                Tube("side_light_" + side, s < 0 ? Coral : Mint, new(s*.45,2.495,.417), .132, .106);
                Tube("bow_post_" + side, Navy, new(s*.342,1.017,1.49), .087, .309);
                Tube("bow_cap_" + side, Silver, new(s*.342,1.194,1.49), .152, .069);
                Tube("lifebuoy_" + side, Coral, new(s*.595,1.109,.17), .408, .118, AlongX);
                Tube("buoy_center_" + side, Ivory, new(s*.659,1.109,.17), .216, .014, AlongX);
                foreach (var (label, z) in new[] { ("bow", .655), ("stern", -.883) })
                {
                    Box(label + "_line_" + side, Metal, new(s*.924,.769,z), new(.037,.309,.041));
                    Tube(label + "_fender_" + side, Tyre, new(s*.956,.559,z), .402, .134, AlongX);
                    Tube(label + "_inset_" + side, Hull, new(s*1.023,.559,z), .173, .015, AlongX);
                }
            }

            void HullLayer(string name, string color, double low, double high, double keel, double deck)
            {
                Solid(name, color, default, default, Station(-2.046,.712), Station(-1.538,.953),
                    Station(.694,.968), Station(1.571,.617), Station(2.203,.107));
                P[] Station(double z, double w) =>
                    [new(-w*keel,low,z), new(w*keel,low,z), new(w*deck,high,z), new(-w*deck,high,z)];
            }

            static P[] Blade(double z, double h, double y) =>
                [new(-.049,y-h,z), new(.049,y-h,z), new(.049,y+h,z), new(-.049,y+h,z)];
        }

        private void TurbinePack()
        {
            const string Aqua = "#10B2AD";
            Box("backplate", Navy, new(0,.503,.037), new(.394,.826,.135));
            Box("harness", Ink, new(0,.538,.101), new(.336,.587,.072));
            Box("control_panel", Metal, new(0,.872,-.059), new(.344,.188,.161));
            Tube("fan_housing", Ink, new(0,.58,-.113), .465, .178, AlongZ);
            Tube("fan_rim", Gold, new(0,.58,-.202), .428, .062, AlongZ);
            Tube("fan_well", Navy, new(0,.58,-.233), .373, .021, AlongZ);
            Rotor("actuator", Mint, Hinge, .174, .024, 5, .415, new(0,0,18));
            Tube("fan_spindle", Silver, new(0,.58,-.27), .095, .076, AlongZ);
            Tube("fan_cap", Coral, new(0,.58,-.312), .069, .021, AlongZ);
            Box("charge_gauge", Ink, new(0,.874,-.143), new(.238,.099,.037));
            for (int i = 0; i < 3; i++)
                Box("charge_cell_" + i, i == 2 ? Gold : Mint, new((i-1)*.063,.874,-.166), new(.041,.056,.021));
            Point("back_anchor", Mount.Interaction, new(0,.474,.139));
            foreach (var (s, side) in Sides)
            {
                double x = s * .227;
                Tube("tank_" + side, Aqua, new(x,.514,-.047), .173, .757);
                Tube("tank_crown_" + side, Gold, new(x,.916,-.047), .162, .107);
                Tube("valve_" + side, Ink, new(x,.996,-.047), .095, .073);
                Tube("upper_band_" + side, Silver, new(x,.823,-.047), .187, .063);
                Tube("lower_band_" + side, Navy, new(x,.248,-.047), .187, .071);
                Tube("nozzle_" + side, Metal, new(x,.107,-.047), .157, .139);
                Tube("nozzle_lip_" + side, Gold, new(x,.036,-.047), .192, .061);
                Tube("core_" + side, Mint, new(x,.004,-.047), .119, .038);
                Point("exhaust_" + side, Mount.Light, new(x,-.027,-.047));
                Box("shoulder_" + side, Tyre, new(s*.137,.793,.129), new(.069,.31,.074), new(22,0,0));
            }
        }
    }
}
