namespace SlySdk.Native;

internal enum LogicKind
{
    Start, EnterRadius, PressL1, Object, IsNear, Branch, Message, Rotate, MoveUp, LeaveRadius, Delay, MoveX, MoveY, ResetPose,
    PressR1, PressL2, PressR2, PressCross, PressSquare, PressCircle, PressTriangle, PressUp, PressDown, PressLeft, PressRight, AfterTime, Every,
    ClearMessage,
    Distance, ObjectX, ObjectY, ObjectZ, ObjectYaw, PlayerX, PlayerY, PlayerZ, Elapsed,
    LeftX, LeftY, RightX, RightY, HeldL1, HeldR1, HeldCross, HeldSquare,
    True, False, Not, And, Or, Xor,
    Less, LessEqual, Greater, GreaterEqual, Equal, NotEqual, NearlyEqual,
    Number, Add, Subtract, Multiply, Divide, Min, Max, Absolute, Negate, Floor, Ceil, Round, SquareRoot, Power2, Sine, Cosine, Atan2, Clamp, Lerp, Select,
    ReadVariable, SetVariable, AddVariable,
    WaterEnter, Drown, Hit, Burn, Respawn, Jump, Land, Death, VehicleEnter, VehicleExit, OnTrue, OnFalse, OnChange, NumberChanged, OnSignal, SendSignal, IsDriving, PlayerSpeed, VerticalSpeed, SupportsEvents,
    PressL3, PressR3, ReleaseL1, ReleaseR1, ReleaseL2, ReleaseR2, ReleaseCross, ReleaseSquare, ReleaseCircle, ReleaseTriangle, ReleaseUp, ReleaseDown, ReleaseLeft, ReleaseRight, ReleaseL3, ReleaseR3,
    HeldL2, HeldR2, HeldCircle, HeldTriangle, HeldUp, HeldDown, HeldLeft, HeldRight, HeldL3, HeldR3,
}
internal enum LogicType { Flow, Bool, Object, Number }
internal sealed record LogicPort(string Name, LogicType Type);

internal sealed record LogicProblem(string Message, string? Node = null, string? Object = null, string? Source = null)
{
    internal string Describe() =>
        (Node != null || Object != null ? (Source == null ? "" : Source + " → ") + (Node ?? Object) + " · " : "") + Message;
}

internal static class LogicGraph
{
    private static readonly LogicPort In = new("in", LogicType.Flow);
    private static readonly LogicPort Next = new("next", LogicType.Flow);
    private static readonly LogicPort Object = new("object", LogicType.Object);

    private static readonly LogicPort Value = new("value", LogicType.Number);
    private static readonly LogicPort Duration = new("duration", LogicType.Number);
    private static readonly LogicPort A = new("a", LogicType.Number);
    private static readonly LogicPort B = new("b", LogicType.Number);
    private static readonly LogicPort C = new("c", LogicType.Number);
    private static readonly LogicPort Flag = new("condition", LogicType.Bool);
    private static readonly LogicPort YesNo = new("value", LogicType.Bool);

    internal static string Group(LogicKind kind) => kind switch
    {
        >= LogicKind.WaterEnter and <= LogicKind.VehicleExit => "Player",
        >= LogicKind.OnTrue and <= LogicKind.OnSignal or LogicKind.SendSignal => "Triggers",
        >= LogicKind.IsDriving and <= LogicKind.SupportsEvents => "Scene",
        >= LogicKind.PressL3 and <= LogicKind.ReleaseR3 => "Events",
        >= LogicKind.HeldL2 and <= LogicKind.HeldR3 => "Input",
        LogicKind.Start or LogicKind.EnterRadius or LogicKind.LeaveRadius or LogicKind.PressL1 or
            LogicKind.PressR1 or LogicKind.PressL2 or LogicKind.PressR2 or LogicKind.PressCross or
            LogicKind.PressSquare or LogicKind.PressCircle or LogicKind.PressTriangle or LogicKind.PressUp or
            LogicKind.PressDown or LogicKind.PressLeft or LogicKind.PressRight or LogicKind.AfterTime or
            LogicKind.Every => "Events",
        LogicKind.Branch or LogicKind.Delay or LogicKind.Message or LogicKind.ClearMessage => "Flow",
        LogicKind.Rotate or LogicKind.MoveUp or LogicKind.MoveX or LogicKind.MoveY or
            LogicKind.ResetPose => "Motion",
        LogicKind.Object or LogicKind.IsNear or LogicKind.Distance or LogicKind.ObjectX or
            LogicKind.ObjectY or LogicKind.ObjectZ or LogicKind.ObjectYaw or LogicKind.PlayerX or
            LogicKind.PlayerY or LogicKind.PlayerZ or LogicKind.Elapsed => "Scene",
        LogicKind.LeftX or LogicKind.LeftY or LogicKind.RightX or LogicKind.RightY or
            LogicKind.HeldL1 or LogicKind.HeldR1 or LogicKind.HeldCross or LogicKind.HeldSquare => "Input",
        LogicKind.True or LogicKind.False or LogicKind.Not or LogicKind.And or
            LogicKind.Or or LogicKind.Xor => "Logic",
        LogicKind.Less or LogicKind.LessEqual or LogicKind.Greater or LogicKind.GreaterEqual or
            LogicKind.Equal or LogicKind.NotEqual or LogicKind.NearlyEqual => "Compare",
        LogicKind.Number or LogicKind.Add or LogicKind.Subtract or LogicKind.Multiply or
            LogicKind.Divide or LogicKind.Min or LogicKind.Max or LogicKind.Absolute or
            LogicKind.Negate or LogicKind.Floor or LogicKind.Ceil or LogicKind.Round or
            LogicKind.SquareRoot or LogicKind.Power2 or LogicKind.Sine or LogicKind.Cosine or
            LogicKind.Atan2 or LogicKind.Clamp or LogicKind.Lerp or LogicKind.Select => "Math",
        LogicKind.ReadVariable or LogicKind.SetVariable or LogicKind.AddVariable => "Memory",
        _ => throw new ArgumentOutOfRangeException(nameof(kind))
    };

    internal static LogicPort[] Inputs(LogicKind kind) => kind switch
    {
        LogicKind.EnterRadius or LogicKind.LeaveRadius or LogicKind.IsNear => [Object, Value],
        LogicKind.Distance or LogicKind.ObjectX or LogicKind.ObjectY or LogicKind.ObjectZ or LogicKind.ObjectYaw => [Object],
        LogicKind.OnTrue or LogicKind.OnFalse or LogicKind.OnChange => [Flag],
        LogicKind.NumberChanged => [Value],
        LogicKind.SendSignal => [In],
        LogicKind.Branch => [In, Flag],
        LogicKind.Message or LogicKind.ClearMessage => [In],
        LogicKind.SetVariable or LogicKind.AddVariable or LogicKind.Delay => [In, Value],
        LogicKind.Every or LogicKind.AfterTime => [Value],
        LogicKind.Rotate or LogicKind.MoveUp or LogicKind.MoveX or LogicKind.MoveY => [In, Object, Value, Duration],
        LogicKind.ResetPose => [In, Object, Duration],
        LogicKind.Not => [new("a", LogicType.Bool)],
        LogicKind.And or LogicKind.Or or LogicKind.Xor => [new("a", LogicType.Bool), new("b", LogicType.Bool)],
        LogicKind.Select => [Flag, A, B],
        LogicKind.NearlyEqual or LogicKind.Clamp or LogicKind.Lerp => [A, B, C],
        LogicKind.Absolute or LogicKind.Negate or LogicKind.Floor or LogicKind.Ceil or LogicKind.Round or
            LogicKind.SquareRoot or LogicKind.Power2 or LogicKind.Sine or LogicKind.Cosine => [A],
        LogicKind.Number => [],
        _ when Group(kind) is "Compare" or "Math" => [A, B],
        _ => []
    };

    internal static LogicPort[] Outputs(LogicKind kind) => kind switch
    {
        >= LogicKind.HeldL2 and <= LogicKind.HeldR3 or LogicKind.IsDriving or LogicKind.SupportsEvents => [YesNo],
        LogicKind.Object => [Object],
        LogicKind.IsNear or LogicKind.HeldL1 or LogicKind.HeldR1 or LogicKind.HeldCross or LogicKind.HeldSquare => [YesNo],
        LogicKind.Branch => [new("true", LogicType.Flow), new("false", LogicType.Flow)],
        LogicKind.ReadVariable => [Value],
        _ when Group(kind) is "Compare" or "Logic" => [YesNo],
        _ when Group(kind) is "Math" or "Input" or "Scene" => [Value],
        _ => [Next]
    };

    internal static bool IsEvent(LogicKind kind) => Group(kind) is "Events" or "Player" ||
        kind is >= LogicKind.OnTrue and <= LogicKind.OnSignal;
    internal static bool IsSignal(LogicKind kind) => kind is LogicKind.OnSignal or LogicKind.SendSignal;
    internal static bool ValidSignal(string value) =>
        value.Length <= 24 && LogicDocument.ValidId(value) && !value.Contains('-') && !value.Contains("__", StringComparison.Ordinal);
    internal static bool ReadsState(LogicKind kind) => Group(kind) == "Player" ||
        kind is LogicKind.IsDriving or LogicKind.PlayerSpeed or LogicKind.VerticalSpeed or LogicKind.SupportsEvents;
    internal static bool IsMotion(LogicKind kind) => Group(kind) == "Motion";
    internal static bool IsVariable(LogicKind kind) => Group(kind) == "Memory";
    internal static bool ReadsInput(LogicKind kind) => Group(kind) == "Input" || kind.ToString().StartsWith("Press", StringComparison.Ordinal) ||
        kind.ToString().StartsWith("Release", StringComparison.Ordinal);
    internal static bool ReadsPosition(LogicKind kind) =>
        kind is LogicKind.PlayerX or LogicKind.PlayerY or LogicKind.PlayerZ or LogicKind.Distance;

    internal static void Defaults(LogicNode n)
    {
        if (IsSignal(n.Kind)) n.Text = "alarm";
        if (IsVariable(n.Kind)) n.Text = "score";
        n.Value = n.Kind switch
        {
            LogicKind.IsNear or LogicKind.EnterRadius or LogicKind.LeaveRadius => 375,
            LogicKind.AfterTime or LogicKind.Every or LogicKind.Delay or LogicKind.Number or LogicKind.AddVariable => 1,
            LogicKind.MoveX or LogicKind.MoveY => 100,
            LogicKind.Rotate => 45, LogicKind.MoveUp => 50, _ => 0
        };
        n.B = n.Kind switch { LogicKind.Lerp or LogicKind.Divide or LogicKind.Multiply or LogicKind.Atan2 => 1, _ => 0 };
        n.C = n.Kind switch { LogicKind.Clamp => 1, LogicKind.Lerp => .5, LogicKind.NearlyEqual => .001, _ => 0 };
        n.Duration = IsMotion(n.Kind) ? .8 : 0;
    }

    internal static double Number(LogicNode n, string input) => input switch
    {
        "value" or "a" => n.Value, "b" => n.B, "c" => n.C, "duration" => n.Duration,
        _ => throw new ArgumentException("Unknown numeric port", nameof(input))
    };

    internal static void SetNumber(LogicNode n, string input, double value)
    {
        switch (input)
        {
            case "value": case "a": n.Value = value; break;
            case "b": n.B = value; break;
            case "c": n.C = value; break;
            case "duration": n.Duration = value; break;
            default: throw new ArgumentException("Unknown numeric port", nameof(input));
        }
    }

    internal static (double Min, double Max, string Unit) Limits(LogicKind kind, string input) =>
        (kind, input) switch
        {
            (_, "duration") => (0, 120, "s"),
            (LogicKind.Delay, _) => (.01, 120, "s"),
            (LogicKind.AfterTime or LogicKind.Every, _) => (.01, 3600, "s"),
            (LogicKind.EnterRadius or LogicKind.LeaveRadius or LogicKind.IsNear, _) => (1, 100000, "cm"),
            (LogicKind.MoveUp or LogicKind.MoveX or LogicKind.MoveY, _) => (-100000, 100000, "cm"),
            (LogicKind.Rotate, _) => (-360, 360, "°"),
            (LogicKind.Sine or LogicKind.Cosine, _) => (-1000000, 1000000, "°"),
            (LogicKind.NearlyEqual, "c") => (0, 1000000, ""),
            (LogicKind.Lerp, "c") => (0, 1, ""),
            _ => (-1000000, 1000000, "")
        };

    internal static IEnumerable<LogicProblem> Problems(LogicDocument doc, bool nl)
    {
        string T(string dutch, string english) => nl ? dutch : english;
        if (string.IsNullOrWhiteSpace(doc.Name) || string.IsNullOrWhiteSpace(doc.Author))
            yield return new LogicProblem(T("Vul de naam en de maker in.", "Enter a name and an author."));
        if (!GuestLibrary.ValidVersion(doc.Version))
            yield return new LogicProblem(T("Gebruik een versie zoals 1.0.0.", "Use a version such as 1.0.0."));
        if (doc.Objects.Count == 0 && doc.Nodes.Count == 0 && doc.Hud == null)
            yield return new LogicProblem(T("Plaats een object of voeg een gebeurtenis met een actie toe.",
                "Place an object or add an event with an action."));

        var objectIds = doc.Objects.Select(o => o.Id).ToHashSet(StringComparer.Ordinal);
        foreach (var o in doc.Objects)
        {
            if (string.IsNullOrWhiteSpace(o.Name)) yield return new LogicProblem(T("Geef het object een naam.", "Name this object."), Object: o.Id);
            if (o.Asset.Length == 0 || !doc.Assets.Keys.Contains(o.Asset, StringComparer.Ordinal))
                yield return new LogicProblem(T("Kies een eigen GLB.", "Choose your own GLB."), Object: o.Id);
        }

        var nodes = doc.Nodes.ToDictionary(n => n.Id, StringComparer.Ordinal);
        var inputs = new HashSet<(string, string)>();
        var flow = new HashSet<(string, string)>();
        var unique = new HashSet<LogicWire>();
        var links = doc.Nodes.ToDictionary(n => n.Id, _ => new List<string>());
        var usedBy = doc.Nodes.ToDictionary(n => n.Id, _ => new List<string>());
        foreach (var wire in doc.Wires)
        {

            if (!unique.Add(wire))
            {
                yield return new LogicProblem(T("Dubbele verbinding.", "Duplicate connection."), wire.To, Source: wire.From);
                continue;
            }
            if (!nodes.TryGetValue(wire.From, out var from) || !nodes.TryGetValue(wire.To, out var to))
            {
                yield return new LogicProblem(T("Blok ontbreekt.", "Missing node."), wire.To, Source: wire.From);
                continue;
            }
            var output = Outputs(from.Kind).SingleOrDefault(port => port.Name == wire.Output);
            var input = Inputs(to.Kind).SingleOrDefault(port => port.Name == wire.Input);
            if (output == null || input == null || output.Type != input.Type)
            {
                yield return new LogicProblem(T("Verbind twee poorten van hetzelfde type.", "Connect two ports of the same type."), wire.To, Source: wire.From);
                continue;
            }
            if (!inputs.Add((to.Id, wire.Input)))
                yield return new LogicProblem(T("Deze ingang is al verbonden.", "This input is already connected."), wire.To, Source: wire.From);
            if (input.Type == LogicType.Flow)
            {
                if (!flow.Add((from.Id, wire.Output)))
                    yield return new LogicProblem(T("Verbind de volgende actie na de vorige.", "Chain the next action after the previous one."), wire.To, Source: wire.From);
                links[from.Id].Add(to.Id);
            }
            else usedBy[to.Id].Add(from.Id);
        }
        // Named connections participate in reachability and cycle checks just like wires.
        var signals = doc.Nodes.Where(n => IsSignal(n.Kind)).ToLookup(n => n.Text, StringComparer.Ordinal);
        foreach (var node in doc.Nodes)
        {
            if (IsSignal(node.Kind))
            {
                if (!ValidSignal(node.Text))
                    yield return new LogicProblem(T("Begin met a–z. Gebruik maximaal 24 tekens uit a–z, 0–9 en _ zonder dubbele _.",
                        "Start with a–z. Use up to 24 characters from a–z, 0–9 and _ without double underscores."), node.Id);
                else if (node.Kind == LogicKind.SendSignal)
                {
                    var targets = signals[node.Text].Where(n => n.Kind == LogicKind.OnSignal).ToArray();
                    if (targets.Length == 0)
                        yield return new LogicProblem(T($"Voeg een ontvanger toe voor ‘{node.Text}’.",
                            $"Add a receiver for ‘{node.Text}’."), node.Id);
                    foreach (var target in targets) links[node.Id].Add(target.Id);
                }
                else if (!signals[node.Text].Any(n => n.Kind == LogicKind.SendSignal))
                    yield return new LogicProblem(T($"Verstuur ‘{node.Text}’ vanuit een actie.",
                        $"Send ‘{node.Text}’ from an action."), node.Id);
            }
            bool direct = node.Target.Length > 0;
            bool acceptsObject = node.Kind == LogicKind.Object || Inputs(node.Kind).Any(p => p.Type == LogicType.Object);
            if (direct && (!acceptsObject || !objectIds.Contains(node.Target)) || node.Kind == LogicKind.Object && !direct)
                yield return new LogicProblem(T("Kies een geldig doelobject.", "Choose a valid target object."), node.Id);
            foreach (var port in Inputs(node.Kind))
            {
                bool connected = inputs.Contains((node.Id, port.Name));
                if (port.Type == LogicType.Number)
                {
                    if (connected) continue;
                    var value = Number(node, port.Name);
                    var limits = Limits(node.Kind, port.Name);
                    if (value < limits.Min || value > limits.Max)
                        yield return new LogicProblem(T($"Waarde buiten bereik voor ‘{port.Name}’.", $"Out of range for ‘{port.Name}’."), node.Id);
                }
                else if (port.Type == LogicType.Object && direct)
                {
                    if (connected) yield return new LogicProblem(T("Kies een doel of verbind een object, gebruik één van beide.",
                        "Choose one object source, either a target or a wire."), node.Id);
                }
                else if (!connected)
                    yield return new LogicProblem(T($"Verbind de ingang ‘{port.Name}’.", $"Connect the ‘{port.Name}’ input."), node.Id);
            }
            if ((IsEvent(node.Kind) || node.Kind is LogicKind.Branch or LogicKind.Delay) && links[node.Id].Count == 0)
                yield return new LogicProblem(T("Verbind een volgende actie.", "Connect a following action."), node.Id);
            if (node.FixedArea && node.Kind is not (LogicKind.EnterRadius or LogicKind.LeaveRadius or LogicKind.IsNear))
                yield return new LogicProblem(T("Deze knoop gebruikt geen gebied.", "This node does not use an area."), node.Id);
            if (node.Duration is < 0 or > 120 || node.Duration != 0 && !IsMotion(node.Kind))
                yield return new LogicProblem(T("Alleen bewegingen hebben een duur van 0 tot 120 seconden.",
                    "Only motion nodes accept a duration of 0 to 120 seconds."), node.Id);
            if (IsVariable(node.Kind) && (node.Text.Length > 24 || !LogicDocument.ValidId(node.Text) || node.Text.Contains('-')))
                yield return new LogicProblem(T("Gebruik voor variabelen 1–24 kleine letters, cijfers of _ en begin met een letter.",
                    "Use 1–24 lowercase letters, digits or _ for variables. Start with a letter."), node.Id);
            if (node.Kind == LogicKind.Delay && node.Value is < .01 or > 120)
                yield return new LogicProblem(T("Kies een wachttijd van 0,01 tot 120 seconden.", "Wait between 0.01 and 120 seconds."), node.Id);
            if (node.Kind is LogicKind.EnterRadius or LogicKind.LeaveRadius or LogicKind.IsNear && node.Value is < 1 or > 100000)
                yield return new LogicProblem(T("Kies een straal van 1 tot 100.000 cm.", "Choose a radius of 1 to 100,000 cm."), node.Id);
            if (node.Kind is LogicKind.Rotate or LogicKind.MoveUp or LogicKind.MoveX or LogicKind.MoveY &&
                (Math.Abs(node.Value) < .001 && !inputs.Contains((node.Id, "value")) || Math.Abs(node.Value) > (node.Kind == LogicKind.Rotate ? 360 : 100000)))
                yield return new LogicProblem((node.Kind == LogicKind.Rotate
                    ? T("Kies een draaiing tot 360° met een waarde anders dan nul.", "Choose a nonzero rotation of up to 360°.")
                    : T("Kies een verplaatsing tot 100.000 cm, anders dan nul.", "Choose a nonzero offset up to 100,000 cm.")), node.Id);
            if (node.Kind == LogicKind.Message && (string.IsNullOrWhiteSpace(node.Text) ||
                node.Text.Length > LogicDocument.MaxMessage || node.Text.Any(c => c is < ' ' or > '~')))
                yield return new LogicProblem(T("Schrijf 1 tot 48 tekens zonder accenten of emoji.",
                    "Write 1 to 48 printable ASCII characters without accents or emoji."), node.Id);
        }

        // Validate both the execution flow and the independent data dependencies, including disconnected cycles.
        string? cycleNode = null;
        var state = new Dictionary<string, int>();
        bool Cyclic(string id)
        {
            if (state.TryGetValue(id, out var color))
            {
                if (color == 1) cycleNode = id;
                return color == 1;
            }
            state[id] = 1;
            if (links[id].Any(Cyclic) || usedBy[id].Any(Cyclic)) return true;
            state[id] = 2;
            return false;
        }
        if (nodes.Keys.Any(Cyclic))
            yield return new LogicProblem(T("Verwijder de lus in het schema.", "Remove the cycle in the graph."), cycleNode);
        var seen = new HashSet<string>();
        void Visit(string id)
        {
            if (!seen.Add(id)) return;
            foreach (var next in links[id]) Visit(next);
            foreach (var source in usedBy[id]) Visit(source);
        }
        foreach (var n in doc.Nodes.Where(n => IsEvent(n.Kind) && n.Kind != LogicKind.OnSignal)) Visit(n.Id);
        foreach (var n in doc.Nodes.Where(n => !seen.Contains(n.Id)))
            yield return new LogicProblem(T("Geen gebeurtenis gebruikt dit blok.", "No event uses this node."), n.Id);
    }
}
