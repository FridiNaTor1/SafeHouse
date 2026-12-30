using K = SlySdk.Native.LogicKind;
namespace SlySdk.Native;

internal static class LogicTriggerSmoke
{
    internal static LogicDocument Events()
    {
        var doc = new LogicDocument { PackageId = "logic-events", Name = "Player events", Author = "Studio" };
        int i = 0;
        foreach (var k in Enum.GetValues<K>().Where(k => LogicGraph.Group(k) == "Player"))
        {
            string id = k.ToString().ToLowerInvariant();
            int x = 48 + i%2*650, y = 48 + i/2*196;
            doc.Nodes.Add(new() { Id = id, Kind = k, X = x, Y = y });
            doc.Nodes.Add(new() { Id = "saw_" + id, Kind = K.AddVariable, Text = id, Value = 1, X = x+300, Y = y });
            doc.Wires.Add(new(id, "next", "saw_" + id, "in"));
            ++i;
        }
        return doc;
    }

    internal static LogicDocument Alarm() => new()
    {
        Name = "Custom alarm", PackageId = "logic-alarm", Author = "Studio",
        Hud = LogicHud.Encode(LogicHud.Starter(), false),
        Nodes = [
            new() { Id = "start", Kind = K.Start, X = 48, Y = 48 },
            new() { Id = "send", Kind = K.SendSignal, Text = "alarm", X = 348, Y = 48 },
            new() { Id = "listen", Kind = K.OnSignal, Text = "alarm", X = 48, Y = 240 },
            new() { Id = "points", Kind = K.SetVariable, Text = "score", Value = 90, X = 348, Y = 240 },
            new() { Id = "also", Kind = K.OnSignal, Text = "alarm", X = 48, Y = 432 },
            new() { Id = "msg", Kind = K.Message, Text = "Alarm received", X = 348, Y = 432 },
            new() { Id = "source", Kind = K.ReadVariable, Text = "score", X = 670, Y = 48 },
            new() { Id = "enough", Kind = K.GreaterEqual, B = 90, X = 670, Y = 244 },
            new() { Id = "edge", Kind = K.OnTrue, X = 970, Y = 244 },
            new() { Id = "bonus", Kind = K.AddVariable, Text = "score", Value = 10, X = 970, Y = 432 }
        ],
        Wires = [
            new("start","next","send","in"), new("listen","next","points","in"), new("also","next","msg","in"),
            new("source","value","enough","a"), new("enough","value","edge","condition"), new("edge","next","bonus","in")
        ]
    };

    internal static LogicDocument Inputs()
    {
        var doc = new LogicDocument { PackageId = "logic-edges", Name = "Input edges", Author = "Studio" };
        int i = 0;
        LogicNode Put(K k)
        {
            var n = new LogicNode { Id = "key"+i, Kind = k, X = 48 + 310*(i%9), Y = 48 + 218*(i/9) };
            LogicGraph.Defaults(n);
            doc.Nodes.Add(n);
            ++i;
            return n;
        }
        void Link(LogicNode a, LogicNode b, string from = "next", string to = "in") =>
            doc.Wires.Add(new(a.Id, from, b.Id, to));
        foreach (var kind in Enum.GetValues<K>().Where(k => (int)k >= (int)K.PressL3 && LogicGraph.IsEvent(k)))
            Link(Put(kind), Put(K.AddVariable));
        int gate = 0;
        foreach (var k in Enum.GetValues<K>().Where(k => (int)k >= (int)K.HeldL2)
            .Concat([K.IsDriving,K.SupportsEvents]))
        {
            var input = Put(k);
            var edge = Put((gate++ % 3) switch { 0 => K.OnTrue, 1 => K.OnFalse, _ => K.OnChange });
            Link(input, edge, "value", "condition");
            Link(edge, Put(K.AddVariable));
        }
        foreach (var k in new[] { K.PlayerSpeed, K.VerticalSpeed })
        {
            var input = Put(k);
            var edge = Put(K.NumberChanged);
            Link(input, edge, "value", "value");
            Link(edge, Put(K.SetVariable));
        }
        return doc;
    }

    internal static void Verify(Action<bool,string> check)
    {
        var alarm = Alarm();
        var bad = alarm.Clone();
        void Invalid(string title) => check(bad.Validate(false).Length > 0 && bad.Validate(true).Length > 0, title);
        bad.Nodes[1].Text = "alram";
        Invalid("reject orphaned sender and receivers");
        bad = alarm.Clone();
        foreach (var n in bad.Nodes.Where(n => LogicGraph.IsSignal(n.Kind))) n.Text = "x__z";
        Invalid("reserved identifiers cannot enter generated code");
        bad = alarm.Clone();
        bad.Wires.RemoveAt(0);
        bad.Wires.Add(new("points", "next", "send", "in"));
        check(bad.Validate(false).Any(s => s.Contains("cycle", StringComparison.OrdinalIgnoreCase)), "reject indirect trigger cycles");
        var old = LogicSource.Project(alarm, false).ReadText(GuestWorkspace.CppMain);
        check(old.Contains("void trigger_alarm()") && !old.Contains("entity::state") && old.Contains("#define READ_L1 0") &&
            !LogicSource.Permissions(alarm).Any(key => key is "input.read" or "entity.read"),
            "custom triggers require no input or entity state");
        var pulses = LogicSource.Project(Events(), false).ReadText(GuestWorkspace.CppMain);
        check(pulses.Split("entity::state(").Length == 2 && pulses.Split("playerFlags & SLY_ENTITY_PLAYER_EVENTS").Length == 9,
            "all eight gameplay pulses share one state sample and check host support");
    }
}
