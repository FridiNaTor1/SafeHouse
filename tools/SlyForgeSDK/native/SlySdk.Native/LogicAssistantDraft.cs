#if !SLY_REVIEW
using System.Globalization;
using System.IO;
using System.Text.Json;

namespace SlySdk.Native;

// Operate on a private copy. Incomplete links are legal while building a graph,
// but the reviewed sequence must pass the editor's full checks before use.
internal sealed partial class LogicAssistantDraft(LogicDocument document, bool dutch, bool hudOnly = false)
{
    internal LogicDocument Document { get; } = document;
    internal string Operation { get; private set; } = "";
    internal string Id { get; private set; } = "";
    private JsonElement step;

    private StudioAiException Invalid(string name) => new(dutch
        ? $"Controleer de actie in Logic Studio ({name})."
        : $"Check the Logic Studio action ({name}).", $"Check Logic Studio parameter {name}. Use the documented ports and value types.");

    private bool Has(string key) => step.TryGetProperty(key, out _);
    private void Fields(params string[] allowed)
    {
        var seen = new HashSet<string>(StringComparer.Ordinal);
        foreach (var field in step.EnumerateObject())
            if ((field.Name != "op" && !allowed.Contains(field.Name)) || !seen.Add(field.Name))
                throw Invalid("fields");
    }

    private string Text(string key, int limit = 48, bool empty = false)
    {
        if (!step.TryGetProperty(key, out var item) || item.ValueKind != JsonValueKind.String ||
            item.GetString() is not { } s || s.Length > limit || (!(empty && s == "") && string.IsNullOrWhiteSpace(s)) ||
            s.Any(c => char.IsControl(c) || char.GetUnicodeCategory(c) == UnicodeCategory.Format))
            throw Invalid(key);
        return s;
    }

    private T Choice<T>(string key) where T : struct, Enum =>
        Text(key) is { } s && Enum.IsDefined(typeof(T), s) ? Enum.Parse<T>(s) : throw Invalid(key);

    private double Number(string key, double min, double max)
    {
        var item = step.GetProperty(key);
        return item.ValueKind == JsonValueKind.Number && item.TryGetDouble(out var value) && double.IsFinite(value) &&
            value >= min && value <= max ? value : throw Invalid($"{key} {min}…{max}");
    }

    private int Pixel(string key)
    {
        var item = step.GetProperty(key);
        return item.ValueKind == JsonValueKind.Number && item.TryGetInt32(out var value)
            ? value : throw Invalid(key);
    }

    internal void Apply(JsonElement action)
    {
        if (Vehicle != null) throw Invalid("logic.vehicle must be last");
        if (action.ValueKind != JsonValueKind.Object) throw Invalid("action");
        step = action;
        Operation = Text("op");
        Id = "";
        if (hudOnly && Operation != "logic.hud") throw Invalid("HUD");
        switch (Operation)
        {
            case "logic.project":
                Fields("name", "author", "version");
                if (Has("name")) Document.Name = Text("name");
                if (Has("author")) Document.Author = Text("author", 40);
                if (Has("version") && !GuestLibrary.ValidVersion(Document.Version = Text("version", 21)))
                    throw Invalid("version");
                break;
            case "logic.object": Place(); break;
            case "logic.model": Model(); break;
            case "logic.vehicle": VehicleReview(); break;
            case "logic.node": Node(); break;
            case "logic.connect": Wire(true); break;
            case "logic.disconnect": Wire(false); break;
            case "logic.hud": Hud(); break;
            case "logic.validate":
                Fields();
                Complete();
                return;
            default: throw Invalid("op");
        }
        Document.CheckStructure(dutch);
    }

    internal void Complete()
    {
        if (Document.Problems(dutch).FirstOrDefault() is { } problem)
            throw new StudioAiException(problem.Describe());
    }

    private void Place()
    {
        Fields("id", "shape", "copy", "name", "x", "y", "z", "yaw");
        Id = Text("id");
        var obj = Document.Objects.Find(o => o.Id == Id);
        if (obj == null)
        {
            if (!LogicDocument.ValidId(Id) || Has("copy") == Has("shape")) throw Invalid("id / shape / copy");
            obj = new LogicObject { Id = Id, Name = Id, X = Document.Objects.Count % 4 * 150 - 150,
                Y = 250 + Document.Objects.Count / 4 * 150 };
            if (Has("copy"))
            {
                var source = Text("copy");
                obj.Asset = Document.Objects.Find(o => o.Id == source)?.Asset ?? throw Invalid("copy");
                if (!Document.Assets.ContainsKey(obj.Asset)) throw Invalid("copy");
            }
            else
            {
                var shape = Text("shape");
                if (shape is not ("box" or "cylinder" or "beacon")) throw Invalid("shape");
                var glb = LogicStudioWindow.Shape(shape);
                var existing = Document.Assets.FirstOrDefault(e => e.Value.AsSpan().SequenceEqual(glb)).Key;
                obj.Asset = existing ?? LogicDocument.AssetRoot + "model" + GuestWorkspace.Hash(glb)[..16].ToLowerInvariant() + ".glb";
                if (existing == null && !Document.Assets.TryAdd(obj.Asset, glb)) throw Invalid("shape");
            }
            Document.Objects.Add(obj);
        }
        else if (Has("shape") || Has("copy")) throw Invalid("duplicate id");
        Transform(obj);
    }

    private void Transform(LogicObject obj)
    {
        if (Has("name")) obj.Name = Text("name", 38);
        if (Has("x")) obj.X = Number("x", -5000, 5000);
        if (Has("y")) obj.Y = Number("y", -5000, 5000);
        if (Has("z")) obj.Z = Number("z", -5000, 5000);
        if (Has("yaw")) obj.Yaw = Number("yaw", -360, 360);
    }

    private void Node()
    {
        Fields("id", "kind", "target", "text", "value", "a", "b", "c", "duration", "fixedArea");
        Id = Text("id");
        var n = Document.Nodes.Find(o => o.Id == Id);
        if (n == null)
        {
            if (!LogicDocument.ValidId(Id)) throw Invalid("id");
            n = new LogicNode { Id = Id, Kind = Choice<LogicKind>("kind") };
            LogicGraph.Defaults(n);
            Document.Nodes.Add(n);
        }
        else if (Has("kind")) throw Invalid("duplicate id");
        var kind = n.Kind;
        var pins = LogicGraph.Inputs(kind);
        bool Wired(string pin) => Document.Wires.Any(w => w.To == Id && w.Input == pin);
        if (Has("target"))
        {
            if (kind != LogicKind.Object && !pins.Any(p => p.Type == LogicType.Object)) throw Invalid("target");
            n.Target = Text("target", empty: true);
            if (n.Target != "" && (Wired("object") || !Document.Objects.Any(o => o.Id == n.Target))) throw Invalid("target");
        }
        if (kind == LogicKind.Object && n.Target == "") throw Invalid("target");
        if (Has("fixedArea"))
        {
            if (kind is not (LogicKind.EnterRadius or LogicKind.LeaveRadius or LogicKind.IsNear) ||
                step.GetProperty("fixedArea").ValueKind is not (JsonValueKind.True or JsonValueKind.False))
                throw Invalid("fixedArea");
            n.FixedArea = step.GetProperty("fixedArea").GetBoolean();
        }
        if (Has("text"))
        {
            if (kind == LogicKind.Message) n.Text = Text("text", LogicDocument.MaxMessage);
            else if (LogicGraph.IsSignal(kind) || LogicGraph.IsVariable(kind)) n.Text = Text("text", 24);
            else throw Invalid("text");
        }
        if (kind == LogicKind.Message && (n.Text == "" || n.Text.Any(c => c is < ' ' or > '~'))) throw Invalid("ASCII");
        if (LogicGraph.IsSignal(kind) && !LogicGraph.ValidSignal(n.Text) ||
            LogicGraph.IsVariable(kind) && (!LogicDocument.ValidId(n.Text) || n.Text.Contains('-'))) throw Invalid("text");
        foreach (var key in new[] { "value", "a", "b", "c", "duration" })
        {
            if (!Has(key)) continue;
            if (Wired(key) || !(kind == LogicKind.Number && key == "value") &&
                !pins.Any(p => p.Type == LogicType.Number && p.Name == key)) throw Invalid(key);
            var (min, max, _) = LogicGraph.Limits(kind, key);
            LogicGraph.SetNumber(n, key, Number(key, min, max));
        }
        if (kind is LogicKind.MoveX or LogicKind.MoveY or LogicKind.MoveUp or LogicKind.Rotate &&
            Math.Abs(n.Value) < .001 && !Wired("value")) throw Invalid("value");
        if (LogicGraph.IsSignal(kind)) CheckCycles();
    }

    private void Wire(bool connect)
    {
        Fields("from", "output", "to", "input");
        var wire = new LogicWire(Text("from"), Has("output") ? Text("output") : "next",
            Text("to"), Has("input") ? Text("input") : "in");
        Id = wire.To;
        if (!connect)
        {
            if (!Document.Wires.Remove(wire)) throw Invalid("wire");
            return;
        }
        var from = Document.Nodes.Find(n => n.Id == wire.From) ?? throw Invalid("from");
        var to = Document.Nodes.Find(n => n.Id == wire.To) ?? throw Invalid("to");
        var output = LogicGraph.Outputs(from.Kind).SingleOrDefault(p => p.Name == wire.Output);
        var input = LogicGraph.Inputs(to.Kind).SingleOrDefault(p => p.Name == wire.Input);
        if (input == null || output == null || output.Type != input.Type) throw Invalid("output / input");
        if (input.Type == LogicType.Object && to.Target != "" ||
            Document.Wires.Any(w => w.To == wire.To && w.Input == wire.Input ||
                output.Type == LogicType.Flow && w.From == wire.From && w.Output == wire.Output))
            throw Invalid("occupied port");
        Document.Wires.Add(wire);
        CheckCycles();
    }

    // Reject cycles immediately, even in a draft with missing input ports.
    // SendSignal also creates a directed edge to each matching OnSignal.
    private void CheckCycles()
    {
        var edges = Document.Wires.ToLookup(w => w.From, w => w.To);
        var nodes = Document.Nodes.ToDictionary(n => n.Id);
        var seen = new HashSet<string>();
        var path = new HashSet<string>();
        void Visit(string id)
        {
            if (path.Contains(id)) throw Invalid("cycle");
            if (!seen.Add(id) || !nodes.TryGetValue(id, out var n)) return;
            path.Add(id);
            foreach (var next in edges[id]) Visit(next);
            if (n.Kind == LogicKind.SendSignal)
                foreach (var receiver in nodes.Values.Where(x => x.Kind == LogicKind.OnSignal && x.Text == n.Text))
                    Visit(receiver.Id);
            path.Remove(id);
        }
        foreach (var key in nodes.Keys) Visit(key);
    }

    private void Hud()
    {
        Fields("id", "kind", "x", "y", "width", "height", "color", "text", "value", "action");
        var layout = Document.Hud is { } json ? LogicHud.Read(json, dutch) :
            new HudLayout { Name = "Logic Studio", Interactive = false };
        Id = Text("id", 40);
        var item = layout.Items.Find(i => i.Id == Id);
        if (item == null)
        {
            item = new HudItem { Id = Id, Kind = Choice<HudKind>("kind") };
            if (!Has("x") || !Has("y")) throw Invalid("x / y");
            if (item.Kind == HudKind.Button) { item.Width = 36; item.Height = 20; }
            else if (!Has("width") || !Has("height")) throw Invalid("width / height");
            layout.Items.Add(item);
        }
        else if (Has("kind")) throw Invalid("duplicate id");
        if (Has("x")) item.X = Pixel("x");
        if (Has("y")) item.Y = Pixel("y");
        if (Has("width")) item.Width = Pixel("width");
        if (Has("height")) item.Height = Pixel("height");
        if (Has("color"))
        {
            var color = Text("color", 9);
            if (color.Length != 9 || color[0] != '#' ||
                !uint.TryParse(color.AsSpan(1), NumberStyles.AllowHexSpecifier, CultureInfo.InvariantCulture, out var ink))
                throw Invalid("#RRGGBBAA");
            item.Color = ink;
        }
        if (Has("text"))
        {
            if (item.Kind is not (HudKind.Label or HudKind.Bar)) throw Invalid("text");
            item.Text = Text("text", HudLayout.MaxLabelCharacters, empty: item.Kind == HudKind.Bar);
            var literal = HudLayout.PreviewLabel(item.Text.Replace(LogicHud.Score, "", StringComparison.Ordinal));
            if (literal.Contains('{') || literal.Contains('}')) throw Invalid("{score}");
        }
        if (Has("value"))
        {
            if (item.Kind != HudKind.Bar || item.Text != "") throw Invalid("value");
            item.Value = Pixel("value");
        }
        if (Has("action"))
        {
            if (item.Kind != HudKind.Button) throw Invalid("action");
            item.Action = Choice<HudAction>("action");
        }
        Document.Hud = LogicHud.Encode(layout, dutch);
    }
}
#endif
