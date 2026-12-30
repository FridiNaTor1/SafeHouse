using System.Globalization;
using System.IO;
using System.Text;
using System.Text.Json;
using System.Text.Json.Nodes;

namespace SlySdk.Native;

internal static partial class LogicSource
{
    // State-only events also resolve the player handle, even in a scene with
    // no placed model or position node. Share this rule with package checks.
    internal static bool ReadsEntities(LogicDocument doc) => doc.Objects.Count != 0 ||
        doc.Nodes.Any(n => LogicGraph.ReadsPosition(n.Kind) || LogicGraph.ReadsState(n.Kind));

    internal static string[] Permissions(LogicDocument doc)
    {
        // ABI 0.1 requires the first two grants, even for an object-only project.
        var result = new List<string> { "runtime.basic", "hud.write" };
        bool models = doc.Objects.Count != 0;
        if (ReadsEntities(doc)) result.AddRange(["player.read", "entity.read"]);
        if (doc.Hud != null) result.Add(GuestLibrary.UiDrawPermission);
        if (doc.Nodes.Any(n => LogicGraph.ReadsInput(n.Kind))) result.Add("input.read");
        // Spawn of a nonempty prefab requires both entity.write and mesh.write.
        if (models) result.AddRange(["assets.read", "assets.write", "entity.write", "mesh.write"]);
        return result.ToArray();
    }

    internal static string[] Models(LogicDocument doc) => doc.Objects.Select(o => o.Asset)
        .Where(doc.Assets.ContainsKey).Distinct(StringComparer.Ordinal).Order(StringComparer.Ordinal).ToArray();

    internal static ProjectArchive Project(LogicDocument doc, bool nl, bool draft = false)
    {
        doc.CheckStructure(nl);
        var error = LogicGraph.Problems(doc, nl).FirstOrDefault()?.Describe();
        if (error != null && !draft) throw new InvalidDataException(error);
        var project = ProjectArchive.Create(string.IsNullOrWhiteSpace(doc.Name) ? "Logic" : doc.Name,
            doc.Author, "SlyForge Studio");
        var version = GuestLibrary.ValidVersion(doc.Version) ? doc.Version : "1.0.0";
        project.Manifest["id"] = doc.PackageId;
        project.Manifest["version"] = version;
        project.Manifest["workspace"] = GuestWorkspace.Schema;
        project.Manifest["projectGuid"] = Guid.NewGuid().ToString("D");
        project.Entries[LogicDocument.Entry] = doc.Encode();
        foreach (var (name, data) in doc.Assets) project.Entries[name] = data.ToArray();
        doc.SaveModelSources(project);
        var manifest = new JsonObject
        {
            ["id"] = doc.PackageId, ["version"] = version,
            ["runtime"] = GuestBehavior.Runtime(null, doc.PackageId),
            ["permissions"] = JsonSerializer.SerializeToNode(Permissions(doc))
        };
        var models = Models(doc);
        if (models.Length > 0)
        {
            var assets = new JsonObject();
            foreach (var path in models) assets[Path.GetFileNameWithoutExtension(path)] = "glb";
            manifest["assets"] = assets;
        }
        project.SetText(GuestWorkspace.Manifest, manifest.ToJsonString(new JsonSerializerOptions { WriteIndented = true }) + "\n");
        project.SetText(GuestWorkspace.CppMain, error == null ? Generate(doc)
            : "#error Complete the logic graph in SlyForge Studio before building.\n");
        return project;
    }

    // User labels and filenames are never identifiers or snippets. The only
    // free text is a bounded ASCII HUD string. Each byte is its own C escape.
    private static string Literal(string value) =>
        "\"" + string.Concat(value.Select(c => "\\x" + ((int)c).ToString("X2", CultureInfo.InvariantCulture))) + "\"";
    private static string F(double value)
    {
        var s = ((float)value).ToString("R", CultureInfo.InvariantCulture);
        return s + (s.Contains('.') || s.Contains('E') ? "f" : ".0f");
    }

    private static string Generate(LogicDocument doc)
    {
        var nodes = doc.Nodes;
        var objects = doc.Objects;
        var indexes = nodes.Select((n, i) => (n.Id, Idx: i + 1)).ToDictionary(x => x.Id, x => x.Idx);
        var source = doc.Wires.ToDictionary(w => (w.To, w.Input), w => nodes[indexes[w.From] - 1]);
        int Next(LogicNode node, string port = "next") =>
            doc.Wires.FirstOrDefault(w => w.From == node.Id && w.Output == port) is { } w ? indexes[w.To] : 0;
        int Target(LogicNode node)
        {
            var id = node.Target.Length > 0 ? node.Target : source[(node.Id, "object")].Target;
            return objects.FindIndex(o => o.Id == id);
        }
        // Keep the text of older graphs byte-stable so an automatic rebuild
        // does not flag their generated file as a hand-edited C++ project.
        var net = new Network(doc, indexes, source, Target);
        bool modern = net.Enabled;
        string Near(LogicNode node) => net.Area(node);
        bool Animated(LogicNode n) => modern ? LogicGraph.IsMotion(n.Kind) : n.Kind is LogicKind.MoveX or LogicKind.MoveY or LogicKind.ResetPose ||
            n.Duration > 0 && LogicGraph.IsMotion(n.Kind);
        bool movement = nodes.Any(Animated), delays = nodes.Any(n => n.Kind == LogicKind.Delay);
        var text = new StringBuilder();
        text.AppendLine("// Generated by SlyForge Studio. Edit the graph in the project.");
        text.AppendLine($"#define MODEL_COUNT {objects.Count}");
        text.AppendLine($"#define NODE_COUNT {nodes.Count}");
        text.AppendLine($"#define READ_L1 {(!modern && nodes.Any(n => n.Kind == LogicKind.PressL1) ? 1 : 0)}");
        text.AppendLine($"#define READ_RADIUS {(net.Position ? 1 : 0)}");
        text.AppendLine($"#define SHOW_HUD {(nodes.Any(n => n.Kind == LogicKind.Message) ? 1 : 0)}");
        if (doc.Hud != null) text.AppendLine("#include <sly/ui.h>");
        text.AppendLine(State);
        if (modern) net.StateFields(text, movement, delays);
        if (movement || delays) text.AppendLine("    float elapsed;");
        if (movement) text.AppendLine("    scene::Pose basePose; bool moving, finalPose;");
        text.AppendLine(StateEnd);
        if (objects.Count != 0)
        {
            text.AppendLine("constexpr ObjectSpec models[] = {");
            foreach (var o in objects)
                text.AppendLine("    {\"" + Path.GetFileNameWithoutExtension(o.Asset) + "\", {" +
                    $"{F(o.X)}, {F(o.Y)}, {F(o.Z)}" + "}, " + F(o.Yaw % 360) + "},");
            text.AppendLine("};");
        }
        text.AppendLine(Setup);
        if (modern) net.Declarations(text);
        if (nodes.Any(n => n.FixedArea)) text.AppendLine(FixedArea);
        text.AppendLine("int confirm() {");
        text.AppendLine("    int rc = SLY_OK, next = 0;");
        text.AppendLine("    switch (s.active) {");
        foreach (var n in nodes.Where(n => n.Kind is LogicKind.Message or LogicKind.Delay or LogicKind.SetVariable or LogicKind.AddVariable or LogicKind.ClearMessage or LogicKind.SendSignal || LogicGraph.IsMotion(n.Kind)))
            text.AppendLine($"    case {indexes[n.Id]}: rc = log(SLY_LOG_INFO, \"Logic {n.Kind} {n.Id}\"); next = {Next(n)}; break;");
        text.AppendLine("    default: return SLY_E_INVALID_ARGUMENT;");
        text.AppendLine("    }");
        text.AppendLine("    if (rc == SLY_E_LIMIT) return SLY_OK; // retry the report, never the action");
        text.AppendLine("    if (rc == SLY_OK) { s.active = next; s.reporting = false; }");
        text.AppendLine("    return rc;");
        text.AppendLine("}");
        if (delays) text.AppendLine(Delay);
        if (movement) text.AppendLine(Motion);
        text.AppendLine(Events);
        if (modern) net.Sample(text);
        foreach (var n in nodes.Where(n => LogicGraph.IsEvent(n.Kind)))
        {
            int i = indexes[n.Id];
            if (modern && net.Trigger(text, n, Next(n))) continue;
            if (modern && LogicGraph.ReadsInput(n.Kind)) {
                string edge = n.Kind.ToString().StartsWith("Release", StringComparison.Ordinal) ? "released" : "pressed";
                text.AppendLine($"    if (pad{Network.Button(n.Kind)}.{edge}) s.queue[{i}] = {Next(n)};");
                continue;
            }
            if (n.Kind is LogicKind.Every or LogicKind.AfterTime) {
                net.Schedule(text, n, Next(n));
                continue;
            }
            string test = n.Kind switch
            {
                LogicKind.Start => "!s.started",
                LogicKind.PressL1 => "pad.pressed != 0",
                _ => Near(n)
            };
            if (n.Kind is LogicKind.EnterRadius or LogicKind.LeaveRadius)
            {
                text.AppendLine($"    const bool near{i} = {test};");
                string edge = n.Kind == LogicKind.EnterRadius
                    ? $"near{i} && !s.inside[{i}]" : $"!near{i} && s.inside[{i}]";
                text.AppendLine($"    if ({edge}) s.queue[{i}] = {Next(n)};");
                text.AppendLine($"    s.inside[{i}] = near{i};");
            }
            else text.AppendLine($"    if ({test}) s.queue[{i}] = {Next(n)};");
        }
        if (modern) net.EndTriggers(text);
        text.AppendLine(Dispatch);
        foreach (var n in nodes)
        {
            string label = $"    case {indexes[n.Id]}: ";
            if (Animated(n))
            {
                if (modern)
                {
                    net.Slide(text, n, label);
                    continue;
                }
                string Axis(LogicKind kind) => n.Kind == kind ? F(n.Value) : "0.f";
                var reset = n.Kind == LogicKind.ResetPose ? "true" : "false";
                text.AppendLine(label + $"return slide({Target(n)}, seconds, {F(n.Duration)}, " +
                    $"{Axis(LogicKind.MoveX)}, {Axis(LogicKind.MoveY)}, {Axis(LogicKind.MoveUp)}, {Axis(LogicKind.Rotate)}, {reset});");
                continue;
            }
            switch (n.Kind)
            {
                case LogicKind.SendSignal:
                    text.AppendLine(label + $"trigger_{n.Text}(); s.reporting = true; return confirm();");
                    break;
                case LogicKind.ClearMessage:
                    text.AppendLine(label + "hud::clear(); s.messageTime = 0.f; s.reporting = true; return confirm();");
                    break;
                case LogicKind.SetVariable:
                case LogicKind.AddVariable:
                    net.Assign(text, n, label);
                    break;
                case LogicKind.Delay:
                    if (modern)
                        text.AppendLine(label + $"if (s.elapsed == 0.f) s.span = {net.Number(n, "value")}; return delayStep(seconds, s.span);");
                    else text.AppendLine(label + $"return delayStep(seconds, {F(n.Value)});");
                    break;
                case LogicKind.Branch:
                    var test = source[(n.Id, "condition")];
                    text.AppendLine(label + $"s.active = {(modern ? net.Ref(test) : Near(test))} ? {Next(n, "true")} : {Next(n, "false")}; return SLY_OK;");
                    break;
                case LogicKind.Message:
                    text.AppendLine(label + "{");
                    text.AppendLine("        if (s.messageTime > 0.f) return SLY_OK;");
                    text.AppendLine($"        const int rc = hud::message({Literal(n.Text)});");
                    text.AppendLine("        if (rc != SLY_OK) return rc;");
                    text.AppendLine("        s.messageTime = 3.f; s.reporting = true; return confirm();");
                    text.AppendLine("    }");
                    break;
                case LogicKind.Rotate:
                    text.AppendLine(label + $"return changePose({Target(n)}, {F(n.Value)}, 0.f);");
                    break;
                case LogicKind.MoveUp:
                    text.AppendLine(label + $"return changePose({Target(n)}, 0.f, {F(n.Value)});");
                    break;
            }
        }
        text.AppendLine(doc.Hud == null ? Finish : Finish.Replace("const int rc = tick(seconds);",
            "const int rc = tick(seconds);\n    if (rc == SLY_OK) drawLogicHud();", StringComparison.Ordinal));
        return text.ToString().ReplaceLineEndings("\n");
    }

    private const string State = """
#include <sly/scene.h>
using namespace sly;
namespace {
struct ObjectSpec { const char* asset; scene::Vector offset; float yaw; };
struct State {
    bool started, announced, failed, reporting;
    unsigned active, cursor;
    unsigned queue[NODE_COUNT + 1];
    bool inside[NODE_COUNT + 1];
    float messageTime;
#if MODEL_COUNT
    scene::Vector origin, player;
    scene::Pose poses[MODEL_COUNT], desired;
    scene::Handle objects[MODEL_COUNT];
    assets::Handle model;
    command::Ticket pending;
    unsigned placed;
    bool anchored, loaded;
#endif
""";

    private const string StateEnd = """
};
State s{};
""";

    private const string Setup = """
#if MODEL_COUNT
int readPlayer() {
    sly_handle_t actor = 0;
    int rc = player::entity(actor);
    if (rc != SLY_OK) return rc;
    return entity::position(actor, s.player);
}
int poll() {
    int result = SLY_E_NOT_READY;
    const int rc = command::getResult(s.pending, result);
    if (rc != SLY_OK) return rc;
    s.pending = 0;
    return result;
}
int place() {
    if (!s.anchored) {
        const int rc = readPlayer();
        if (rc != SLY_OK) return rc;
        s.origin = s.player;
        s.anchored = true;
    }
    if (s.pending) {
        const auto ticket = s.pending;
        const int rc = poll();
        if (rc != SLY_OK) return rc;
        if (!s.loaded) s.loaded = true;
        else {
            s.objects[s.placed++] = ticket;
            s.loaded = false;
            s.model = 0;
            return SLY_OK;
        }
    }
    const auto& spec = models[s.placed];
    if (!s.loaded) {
        const int rc = assets::resolve(spec.asset, assets::Model, s.model);
        if (rc != SLY_OK) return rc;
        return assets::request(s.model, s.pending);
    }
    auto& pose = s.poses[s.placed];
    pose.position = {s.origin.x + spec.offset.x, s.origin.y + spec.offset.y, s.origin.z + spec.offset.z};
    pose.degrees.z = spec.yaw;
    return entity::spawn(s.model, pose, s.pending);
}
bool inside(unsigned index, float radius) {
    const auto& p = s.poses[index].position;
    const float x = s.player.x - p.x, y = s.player.y - p.y, z = s.player.z - p.z;
    return x*x + y*y + z*z <= radius*radius;
}
int confirm();
int changePose(unsigned index, float angle, float height) {
    if (!s.pending) {
        s.desired = s.poses[index];
        auto& z = s.desired.degrees.z;
        z += angle;
        if (z >= 360.f) z -= 360.f;
        if (z <= -360.f) z += 360.f;
        s.desired.position.z += height;
        return entity::setPose(s.objects[index], s.desired, s.pending);
    }
    const int rc = poll();
    if (rc != SLY_OK) return rc;
    s.poses[index] = s.desired;
    s.reporting = true;
    return confirm();
}
#endif
""";

    // Emit only helpers selected by the graph. Plain projects keep their
    // generated code, so saving an older .slyn need not replace hand edits.
    private const string FixedArea = """
bool insideStart(unsigned index, float radius) {
    const auto& base = models[index].offset;
    const float x = s.player.x - (s.origin.x + base.x);
    const float y = s.player.y - (s.origin.y + base.y);
    const float z = s.player.z - (s.origin.z + base.z);
    return x*x + y*y + z*z <= radius*radius;
}
""";

    private const string Delay = """
int delayStep(float seconds, float duration) {
    s.elapsed += seconds;
    if (s.elapsed < duration) return SLY_OK;
    s.elapsed = 0.f;
    s.reporting = true;
    return confirm();
}
""";

    private const string Motion = """
int slide(unsigned index, float seconds, float duration, float dx, float dy, float dz, float angle, bool reset) {
    if (!s.moving) {
        s.moving = true;
        s.elapsed = 0.f;
        s.basePose = s.poses[index];
    }
    // Consume time in game seconds. Keep only one request outstanding. An
    // acknowledged pose is also the pose used for subsequent proximity tests.
    s.elapsed += seconds;
    if (s.pending) {
        const int rc = poll();
        if (rc != SLY_OK) return rc;
        s.poses[index] = s.desired;
        if (s.finalPose) {
            s.moving = false;
            s.elapsed = 0.f;
            s.reporting = true;
            return confirm();
        }
    }
    const auto& base = s.basePose.position;
    const auto& spec = models[index];
    if (reset) {
        dx = (s.origin.x + spec.offset.x) - base.x;
        dy = (s.origin.y + spec.offset.y) - base.y;
        dz = (s.origin.z + spec.offset.z) - base.z;
        angle = spec.yaw - s.basePose.degrees.z;
        if (angle > 360.f) angle -= 360.f;
        if (angle < -360.f) angle += 360.f;
        if (angle > 180.f) angle -= 360.f;
        if (angle < -180.f) angle += 360.f;
    }
    s.finalPose = s.elapsed >= duration;
    const float t = s.finalPose ? 1.f : s.elapsed / duration;
    const float u = t*t*(3.f - 2.f*t);
    s.desired = s.basePose;
    if (reset && s.finalPose) {
        s.desired.position = {s.origin.x + spec.offset.x, s.origin.y + spec.offset.y, s.origin.z + spec.offset.z};
        s.desired.degrees.z = spec.yaw;
    } else {
        s.desired.position = {base.x + u * dx, base.y + u * dy, base.z + u * dz};
        auto& z = s.desired.degrees.z;
        z += angle * u;
        if (z >= 360.f) z -= 360.f;
        if (z <= -360.f) z += 360.f;
    }
    return entity::setPose(s.objects[index], s.desired, s.pending);
}
""";

    private const string Events = """
int tick(float seconds) {
#if MODEL_COUNT
    if (s.placed < MODEL_COUNT) return place();
#endif
    if (!s.announced) {
        const int rc = log(SLY_LOG_INFO, "Logic ready");
        if (rc != SLY_OK) return rc;
        s.announced = true;
    }
#if SHOW_HUD
    if (s.messageTime > 0.f) {
        s.messageTime -= seconds;
        if (s.messageTime <= 0.f) hud::clear();
    }
#endif
#if READ_RADIUS
    const int positionResult = readPlayer();
    if (positionResult != SLY_OK) return positionResult;
#endif
#if READ_L1
    input::Value pad{};
    const int inputResult = input::getAction(input::L1, pad);
    if (inputResult != SLY_OK) return inputResult;
#endif
""";

    private const string Dispatch = """
    s.started = true;
    // One queued activation per event. Round robin avoids starving a second
    // trigger while a command or a HUD message finishes in the first chain.
    if (!s.active) {
        for (unsigned i = 0; i < NODE_COUNT; ++i) {
            if (++s.cursor > NODE_COUNT) s.cursor = 1;
            if (s.queue[s.cursor] == 0) continue;
            s.active = s.queue[s.cursor];
            s.queue[s.cursor] = 0;
            break;
        }
    }
    if (s.reporting) return confirm();
    switch (s.active) {
    case 0: return SLY_OK;
""";

    private const string Finish = """
    default: return SLY_E_INVALID_ARGUMENT;
    }
}
}
int sly_mod_init() { return SLY_OK; }
SLY_EVENT(unsigned type, unsigned, unsigned) {
    if (type == SLY_WORLD_UNLOADING || type == SLY_WORLD_LOADED) s = {};
}
void sly_mod_update(float seconds) {
    if (s.failed || !(seconds > 0.f)) return;
    const int rc = tick(seconds);
    if (rc == SLY_OK || rc == SLY_E_NOT_READY || rc == SLY_E_BUSY || rc == SLY_E_CONFLICT) return;
    s.failed = true;
    log(SLY_LOG_WARNING, "Logic command failed");
}
void sly_mod_shutdown() {}
""";
}
