#if !SLY_REVIEW
using System.IO;
using System.Text.Json;
using System.Windows;

namespace SlySdk.Native;

internal static class StudioLogicTools
{
    internal static string Instructions { get; } = """
        Logic Studio actions use "op" and the listed fields only. Build the ENTIRE requested, valid graph.
        Use unique lowercase ids [a-z][a-z0-9_]{0,39}. To edit, use an existing id and OMIT kind/shape/copy.
        logic.project: optional name, author, version (major.minor.patch).
        logic.object: id, shape (box/cylinder/beacon) OR copy (existing object id). Optional name, x,y,z in cm
        from spawn (-5000..5000), yaw in degrees (-360..360). Area nodes need a target or an object wire.
        logic.model: id, optional name,x,y,z,yaw as above, parts array of 1..96 custom coloured parts.
        Use detailed separate components and fittings. Root detail:"high" is default, "low" on request.
        For textures set per-part material: wood|steel|brass|rubber|leather|painted-metal|fabric|stone.
        Supply replace:true ONLY to redesign that existing object's geometry; links and other copies survive.
        Each part has shape box|wedge|cylinder|plane, position:[x,y,z] base centre, size:[width,height,depth],
        color:"#RRGGBB", optional rotation:[x,y,z] degrees and name. Local metres, Y up, Z forward.
        For a shaped shell use shape:"loft" with sections instead of size: 2..16 successive cross sections
        [z,bottomHalfWidth,floorY,roofY,roofHalfWidth], increasing z. Keep space around the driver's seat.
        Logic models are props. For drivable or wearable output finish the plan with logic.vehicle AFTER
        logic.validate. It opens a review of a SEPARATE project linked to a real controller, no auto-save.
        logic.vehicle: id (source model object), chassis car|truck|jetpack, optional turns 0..3 quarter turns.
        Road: fit body (default, omit wheels) or accessory; optional speedKmh 1..180, reverseKmh 1..60,
        steerDegrees 1..60, accelerationMps2 0.1..40, brakeMps2 0.1..60, ragdollExitKmh 0..180.
        Jetpack: no fit, optional fuelCapacity 1..1000, fuelPerSecond 0.1..1000, fuelRecoveryPerSecond 0..1000,
        liftAcceleration 100..10000, maxRiseSpeed 50..3000. Use integers except tenths for rates and acceleration/brake.
        Keep the graph/HUD/triggers in the source Logic mod. The copy has its own driving or flight code.
        A skateboard is a prop, or a board-shaped car with seated driver. No standing skate controller.
        logic.node: id, kind from palette. Optional target (object id), fixedArea (boolean for area nodes),
        numeric input literals by exact pin name, value for Number. Timers/duration in seconds, radius and
        movement in cm. Use text for Message (1..48 printable ASCII), signal or variable (e.g. score).
        logic.connect or logic.disconnect: from, to (node ids), output (default next), input (default in).
        Match types. One source per input, one destination per flow output. Chain actions. No loops.
        All nodes must be reachable from events. Branch uses true/false outputs. Wire values override literals.
        logic.hud: id, kind Rectangle/Label/Bar/Button, integer x,y,width,height inside 640×448, optional color
        #RRGGBBAA. Label text is ASCII without &, height 8..32, up to 47 characters counting {score} as 10.
        Bar uses integer value 0..100 OR text "{score}". SetVariable or AddVariable with text "score" controls {score}.
        Button is a passive 36×20 prompt, action Confirm/Back/Previous/Next/LeftStick. No scripts.
        In Logic Studio finish with logic.validate (op only). In a logic HUD dialog use only logic.hud.
        Palette Kind(input:type,...)→output:type (Flow=execution):
        """ + "\n" + Palette();

    private static string Palette()
    {
        static string Ports(LogicPort[] pins) => string.Join(",", pins.Select(p => $"{p.Name}:{p.Type}"));
        return string.Join("\n", Enum.GetValues<LogicKind>()
            .GroupBy(k => $"({Ports(LogicGraph.Inputs(k))})→{Ports(LogicGraph.Outputs(k))}")
            .Select(g => string.Join("|", g) + g.Key));
    }

    internal static JsonElement[] Example() => JsonSerializer.Deserialize<JsonElement[]>("""
        [
          {"op":"logic.object","id":"beacon","shape":"beacon","name":"Beacon","x":150,"y":250},
          {"op":"logic.node","id":"entered","kind":"EnterRadius","target":"beacon","value":375},
          {"op":"logic.node","id":"points","kind":"AddVariable","text":"score","value":10},
          {"op":"logic.connect","from":"entered","to":"points"},
          {"op":"logic.node","id":"turn","kind":"Rotate","target":"beacon","value":45,"duration":0.8},
          {"op":"logic.connect","from":"points","to":"turn"},
          {"op":"logic.hud","id":"panel","kind":"Rectangle","x":32,"y":100,"width":208,"height":56,"color":"#10172BED"},
          {"op":"logic.hud","id":"points_label","kind":"Label","text":"Score  {score}","x":44,"y":108,"width":184,"height":18},
          {"op":"logic.hud","id":"track","kind":"Rectangle","x":44,"y":136,"width":184,"height":7,"color":"#38435FFF"},
          {"op":"logic.hud","id":"meter","kind":"Bar","text":"{score}","x":44,"y":136,"width":184,"height":7,"color":"#56E7D7FF"},
          {"op":"logic.validate"}
        ]
        """)!;

    private sealed record Source(LogicDocument Document, object Owner, bool Dutch, bool Ready, bool HudOnly)
    {
        internal string Revision => GuestWorkspace.Hash(Document.Encode());
    }

    private static Source? Read(Window target)
    {
        target.Dispatcher.VerifyAccess();
        if (target is LogicStudioWindow editor)
            return new(editor.Document, editor.Document, editor.AssistantDutch, editor.AssistantReady, false);
        if (target is HudDesignerWindow { AssistantLogic: true } hud)
            return new(new LogicDocument { PackageId = "logic-hud",
                Hud = LogicHud.Encode(hud.Layout, hud.AssistantDutch) }, hud.Layout, hud.AssistantDutch, hud.AssistantReady, true);
        return null;
    }

    private static Source Ready(Window target)
    {
        var source = Read(target) ?? throw new StudioAiException("Open Logic Studio.");
        if (!target.IsLoaded || !target.IsVisible || !target.IsEnabled || !source.Ready)
            throw new StudioAiException(source.Dutch ? "Rond eerst de huidige bewerking in Logic Studio af."
                : "Finish the current edit in Logic Studio first.");
        return source;
    }

    internal static string Context(Window target)
    {
        if (Read(target) is not { } source) return "";
        var doc = source.Document;
        var hud = doc.Hud == null ? null : LogicHud.Read(doc.Hud, source.Dutch);
        return JsonSerializer.Serialize(new
        {
            kind = source.HudOnly ? "logic-hud" : "logic", revision = source.Revision,
            language = source.Dutch ? "nl" : "en", ready = source.Ready && target.IsVisible && target.IsEnabled,
            project = source.HudOnly ? null : new { doc.Name, doc.Author, doc.Version },
            selection = target is LogicStudioWindow editor ? editor.AssistantSelection : ((HudDesignerWindow)target).AssistantSelection,
            objects = doc.Objects.Select(o => new { o.Id, o.Name, o.X, o.Y, o.Z, o.Yaw }),
            nodes = doc.Nodes.Select(Node),
            wires = doc.Wires,
            hud = hud?.Items.Select(i => new { i.Id, kind = i.Kind.ToString(), i.X, i.Y, i.Width, i.Height,
                color = $"#{i.Color:X8}", i.Text, i.Value, action = i.Action.ToString() }),
            problems = source.HudOnly ? [] : doc.Problems(source.Dutch).Take(6).Select(p => p.Describe()).ToArray()
        }, JsonSerializerOptions.Web);

        static Dictionary<string, object> Node(LogicNode n)
        {
            var fields = new Dictionary<string, object> { ["id"] = n.Id, ["kind"] = n.Kind.ToString() };
            if (n.Target != "") fields["target"] = n.Target;
            if (n.Text != "") fields["text"] = n.Text;
            if (n.FixedArea) fields["fixedArea"] = true;
            if (n.Kind == LogicKind.Number) fields["value"] = n.Value;
            foreach (var pin in LogicGraph.Inputs(n.Kind).Where(p => p.Type == LogicType.Number))
                fields[pin.Name] = LogicGraph.Number(n, pin.Name);
            return fields;
        }
    }

    private static LogicAssistantDraft Stage(Source source, JsonElement[] actions, bool complete)
    {
        var draft = new LogicAssistantDraft(source.Document.Clone(), source.Dutch, source.HudOnly);
        try
        {
            string before = source.Revision;
            foreach (var action in actions)
            {
                draft.Apply(action);
                var after = GuestWorkspace.Hash(draft.Document.Encode());
                if (before == after && draft.Operation is not ("logic.validate" or "logic.vehicle"))
                    throw new StudioAiException(source.Dutch ? "Deze stap verandert niets." : "This step makes no change.");
                before = after;
            }
            if (complete && actions.Length != 0 && draft.Operation != "logic.validate") draft.Complete();
            return draft;
        }
        catch (Exception e) when (e is InvalidDataException or JsonException or InvalidOperationException or ArgumentException or OverflowException)
        {
            throw new StudioAiException(e.Message);
        }
    }

    internal static void Validate(Window target, JsonElement[] actions) => Stage(Ready(target), actions, true);

    internal static void ValidateNew(JsonElement[] actions, bool dutch)
    {
        var empty = new LogicDocument
        {
            Name = dutch ? "Mijn mod" : "My mod", Author = dutch ? "Maker" : "Creator", Version = "1.0.0"
        };
        Stage(new(empty, empty, dutch, true, false), actions, true);
    }

    internal static Action Prepare(Window target, JsonElement action)
    {
        var source = Ready(target);
        var revision = source.Revision;
        var draft = Stage(source, [action], false);
        bool applied = false;
        return () =>
        {
            var now = Ready(target);
            if (applied || !ReferenceEquals(now.Owner, source.Owner) || now.Revision != revision)
                throw new StudioAiException(source.Dutch ? "Logic Studio is gewijzigd. Vraag een nieuw voorstel."
                    : "Logic Studio changed. Request a new proposal.");
            applied = true;
            if (target is LogicStudioWindow editor) editor.ApplyAssistantStep(draft);
            else ((HudDesignerWindow)target).ApplyAssistantStep(draft);
        };
    }
}
#endif
