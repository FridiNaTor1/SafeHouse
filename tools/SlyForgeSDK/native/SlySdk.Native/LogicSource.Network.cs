using System.Text;
using K = SlySdk.Native.LogicKind;

namespace SlySdk.Native;

internal static partial class LogicSource
{
    // One expression per output, one sample per logical control and one register
    // per named variable. User input never becomes executable source text.
    private sealed partial class Network(LogicDocument doc, Dictionary<string,int> ids,
        Dictionary<(string,string), LogicNode> source, Func<LogicNode,int> target)
    {
        private readonly string[] variables = doc.Nodes.Where(n => LogicGraph.IsVariable(n.Kind))
            .Select(n => n.Text).Distinct(StringComparer.Ordinal).ToArray();
        public bool Enabled => doc.Hud != null || doc.Nodes.Any(n => (int)n.Kind > (int)K.ResetPose) ||
            doc.Wires.Any(w => w.Input is "value" or "duration");
        public bool Position => doc.Nodes.Any(n => LogicGraph.ReadsPosition(n.Kind) ||
            n.Kind is K.IsNear or K.EnterRadius or K.LeaveRadius);
        private bool Uses(K kind) => doc.Nodes.Any(n => n.Kind == kind);
        public string Ref(LogicNode n) => "v" + ids[n.Id];
        private string Slot(LogicNode n) => $"s.vars[{Array.IndexOf(variables, n.Text)}]";
        private string Flag(LogicNode n, string port) => Ref(source[(n.Id,port)]);
        public string Area(LogicNode n) =>
            $"{(n.FixedArea ? "insideStart" : "inside")}({target(n)}, {Number(n,"value")})";

        public string Number(LogicNode n, string port)
        {
            if (!source.TryGetValue((n.Id, port), out var src)) return F(LogicGraph.Number(n, port));
            var (min, max, _) = LogicGraph.Limits(n.Kind, port);
            return min == -1000000 && max == 1000000 ? Ref(src) : $"limitNumber({Ref(src)}, {F(min)}, {F(max)})";
        }
        public void StateFields(StringBuilder text, bool movement, bool delays)
        {
            if (Uses(K.NumberChanged)) text.AppendLine("    float previous[NODE_COUNT+1];");
            if (DrivingEvents) text.AppendLine("    bool wasDriving, drivingSampled;");
            if (variables.Length > 0) text.AppendLine($"    float vars[{variables.Length}];");
            if (Position && doc.Objects.Count == 0) text.AppendLine("    scene::Vector player, origin; bool anchored;");
            if (Uses(K.Elapsed) || Uses(K.AfterTime)) text.AppendLine("    float time;");
            if (Uses(K.Every)) text.AppendLine("    float timers[NODE_COUNT+1];");
            if (movement || delays) text.AppendLine("    float span;");
            if (movement) text.AppendLine("    float amount;");
        }
        public void Declarations(StringBuilder text)
        {
            TriggerFunctions(text);
            if (Position && doc.Objects.Count == 0)
                text.AppendLine("""
                    int readPlayer() {
                        sly_handle_t actor = 0;
                        int rc = player::entity(actor);
                        if (rc != SLY_OK) return rc;
                        rc = entity::position(actor, s.player);
                        if (rc == SLY_OK && !s.anchored) { s.origin = s.player; s.anchored = true; }
                        return rc;
                    }
                    """);
            if (Uses(K.Distance))
                text.AppendLine("""
                    float distanceTo(unsigned index) {
                        const auto& p = s.poses[index].position;
                        const float x = s.player.x-p.x, y = s.player.y-p.y, z = s.player.z-p.z;
                        return __builtin_sqrtf(x*x + y*y + z*z);
                    }
                    """);
            text.AppendLine("""
                float limitNumber(float v, float low = -1000000.f, float high = 1000000.f) {
                    if (low > high) { float tmp = low; low = high; high = tmp; }
                    if (v != v) v = 0.f;
                    return v < low ? low : (v > high ? high : v);
                }
                """);
            // Standalone WASM guests do not import libm. Fold the input to
            // +/- pi/2. For atan, reduce once more to |x| <= tan(pi/8).
            if (Uses(K.Sine) || Uses(K.Cosine))
                text.AppendLine("""
                    float sinDegrees(float angle) {
                        angle -= 360.f * __builtin_floorf((angle + 180.f) / 360.f);
                        if (angle > 90.f) angle = 180.f-angle;
                        if (angle < -90.f) angle = -180.f-angle;
                        const float x = angle * 0.01745329252f, u = x*x;
                        return x*(1.f-u*(1.f/6.f-u*(1.f/120.f-u*(1.f/5040.f-u*(1.f/362880.f-u/39916800.f)))));
                    }
                    """);
            if (Uses(K.Atan2))
                text.AppendLine("""
                    float directionDegrees(float y, float x) {
                        float a = __builtin_fabsf(x), b = __builtin_fabsf(y);
                        if (a == 0.f && b == 0.f) return 0.f;
                        float t = a >= b ? b/a : a/b;
                        const bool fold = t > .41421356237f;
                        if (fold) t = (t-1.f)/(t+1.f);
                        const float u = t*t;
                        float angle = t*(1.f-u*(1.f/3.f-u*(1.f/5.f-u*(1.f/7.f-u*(1.f/9.f-u*(1.f/11.f-u/13.f))))))*57.295779513f;
                        if (fold) angle += 45.f;
                        if (a < b) angle = 90.f-angle;
                        if (x < 0.f) angle = 180.f-angle;
                        return y < 0.f ? -angle : angle;
                    }
                    """);
            int score = Array.IndexOf(variables, "score");
            if (doc.Hud != null) text.AppendLine(LogicHud.RenderSource(doc, score >= 0 ? $"s.vars[{score}]" : "0.f"));
        }
        public static string Button(K kind)
        {
            string key = kind.ToString();
            return key.StartsWith("Press", StringComparison.Ordinal) ? key[5..] :
                key.StartsWith("Release", StringComparison.Ordinal) ? key[7..] :
                key.StartsWith("Held", StringComparison.Ordinal) ? key[4..] : key;
        }

        public void Sample(StringBuilder text)
        {
            SampleState(text);
            foreach (var key in doc.Nodes.Where(n => LogicGraph.ReadsInput(n.Kind)).Select(n => Button(n.Kind)).Distinct())
            {
                text.AppendLine($"    input::Value pad{key}{{}};");
                text.AppendLine($"    if (int rc = input::getAction(input::{key}, pad{key}); rc != SLY_OK) return rc;");
            }
            if (Uses(K.AfterTime) || Uses(K.Elapsed)) text.AppendLine("    s.time += seconds;");
            var visited = new HashSet<string>();
            void SampleOnce(LogicNode n)
            {
                if (!visited.Add(n.Id)) return;
                var type = LogicGraph.Outputs(n.Kind)[0].Type;
                if (type is not (LogicType.Number or LogicType.Bool)) return;
                foreach (var input in LogicGraph.Inputs(n.Kind))
                    if (source.TryGetValue((n.Id, input.Name), out var upstream)) SampleOnce(upstream);
                var value = Expression(n);
                text.AppendLine(type == LogicType.Number
                    ? $"    const float {Ref(n)} = limitNumber({value});"
                    : $"    const bool {Ref(n)} = {value};");
            }
            foreach (var n in doc.Nodes) SampleOnce(n);
        }

        private string Expression(LogicNode n)
        {
            string axis = char.ToLowerInvariant(n.Kind.ToString()[^1]).ToString();
            string A() => Number(n,"a");
            string B() => Number(n,"b");
            string C() => Number(n,"c");
            string Abs(string x) => $"__builtin_fabsf({x})";
            string Op(string op) => $"({A()} {op} {B()})";
            string Logic(string op) => $"({Flag(n,"a")} {op} {Flag(n,"b")})";
            return n.Kind switch
            {
                K.ReadVariable => Slot(n),
                K.Number => F(n.Value),
                K.Elapsed => "s.time",
                K.IsNear => Area(n),
                K.Distance => $"distanceTo({target(n)})",
                K.ObjectX or K.ObjectY or K.ObjectZ => $"s.poses[{target(n)}].position.{axis} - s.origin.{axis}",
                K.ObjectYaw => $"s.poses[{target(n)}].degrees.z",
                K.PlayerX or K.PlayerY or K.PlayerZ => $"s.player.{axis} - s.origin.{axis}",
                K.LeftX or K.LeftY or K.RightX or K.RightY => $"pad{n.Kind}.value",
                K.VerticalSpeed => "velocity.z",
                K.PlayerSpeed => "__builtin_sqrtf(velocity.x*velocity.x + velocity.y*velocity.y)",
                K.IsDriving => "driving",
                K.SupportsEvents => "(playerFlags & SLY_ENTITY_PLAYER_EVENTS) != 0",
                _ when LogicGraph.ReadsInput(n.Kind) => $"pad{Button(n.Kind)}.value > .5f",
                K.True => "true", K.False => "false",
                K.Not => "!" + Flag(n,"a"),
                K.And => Logic("&&"), K.Or => Logic("||"), K.Xor => Logic("!="),
                K.Less => Op("<"), K.LessEqual => Op("<="),
                K.Greater => Op(">"), K.GreaterEqual => Op(">="),
                K.Equal => Op("=="), K.NotEqual => Op("!="),
                K.NearlyEqual => $"{Abs(Op("-"))} <= {C()}",
                K.Add => Op("+"), K.Subtract => Op("-"), K.Multiply => Op("*"),
                K.Divide => $"{B()} == 0.f ? 0.f : {Op("/")}",
                K.Min => $"{Op("<")} ? {A()} : {B()}",
                K.Max => $"{Op(">")} ? {A()} : {B()}",
                K.Absolute => Abs(A()), K.Negate => $"-({A()})",
                K.Floor => $"__builtin_floorf({A()})",
                K.Ceil => $"__builtin_ceilf({A()})",
                K.Round => $"{A()} < 0.f ? __builtin_ceilf({A()} - .5f) : __builtin_floorf({A()} + .5f)",
                K.SquareRoot => $"{A()} > 0.f ? __builtin_sqrtf({A()}) : 0.f",
                K.Power2 => $"{A()} * {A()}",
                K.Sine => $"sinDegrees({A()})", K.Cosine => $"sinDegrees({A()} + 90.f)",
                K.Atan2 => $"directionDegrees({A()}, {B()})",
                K.Clamp => $"limitNumber({A()}, {B()}, {C()})",
                K.Lerp => $"{A()} + ({B()} - {A()}) * {C()}",
                K.Select => $"{Flag(n,"condition")} ? {A()} : {B()}",
                _ => throw new InvalidOperationException($"Unknown output for {n.Kind}")
            };
        }

        public void Schedule(StringBuilder text, LogicNode n, int next)
        {
            var i = ids[n.Id];
            var period = Number(n,"value");
            if (n.Kind == K.AfterTime)
                text.AppendLine($"    if (!s.inside[{i}] && s.time >= {period}) {{ s.inside[{i}] = true; s.queue[{i}] = {next}; }}");
            else
            {
                // Keep fractional time, coalesce missed ticks without polling in a loop.
                text.AppendLine($"    s.timers[{i}] += seconds;");
                text.AppendLine($"    if (s.timers[{i}] >= {period}) {{");
                text.AppendLine($"        s.timers[{i}] -= __builtin_floorf(s.timers[{i}] / {period}) * {period};");
                text.AppendLine($"        s.queue[{i}] = {next};");
                text.AppendLine("    }");
            }
        }

        public void Slide(StringBuilder text, LogicNode n, string label)
        {
            string Axis(K axis) => n.Kind == axis ? "s.amount" : "0.f";
            string reset = n.Kind == K.ResetPose ? "true" : "false";
            text.AppendLine(label + "{");
            text.AppendLine("        if (!s.moving) {");
            text.AppendLine($"            s.span = {Number(n, "duration")};");
            if (n.Kind != K.ResetPose) text.AppendLine($"            s.amount = {Number(n, "value")};");
            text.AppendLine("        }");
            text.AppendLine($"        return slide({target(n)}, seconds, s.span, {Axis(K.MoveX)}, {Axis(K.MoveY)}, {Axis(K.MoveUp)}, {Axis(K.Rotate)}, {reset});");
            text.AppendLine("    }");
        }

        public void Assign(StringBuilder text, LogicNode n, string label)
        {
            var value = Number(n,"value");
            if (n.Kind == K.AddVariable) value = $"limitNumber({Slot(n)} + {value})";
            text.AppendLine(label + $"{Slot(n)} = {value}; s.reporting = true; return confirm();");
        }
    }
}
