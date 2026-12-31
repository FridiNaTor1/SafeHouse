using System.IO;
using System.Text;

namespace SlySdk.Native;

// All inputs are synthetic. Exercises the production save, checkout, compiler,
// package reader and validator. Does not launch a game or install a package.
internal static class LogicSmoke
{
    internal static async Task Run(string output, CancellationToken token = default)
    {
        var root = Directory.CreateDirectory(Path.Combine(output, "logic-" + Guid.NewGuid().ToString("N")));
        string FileAt(string name) => Path.Combine(root.FullName, name);
        string log = FileAt("logic-backend.txt");
        void Report(string line) => File.AppendAllText(log, line + Environment.NewLine);
        void Check(bool success, string label)
        {
            if (!success) throw new InvalidDataException("Logic smoke failed · " + label);
            Report("PASS · " + label);
        }
        void Reject(Action action, string label)
        {
            try { action(); }
            catch (Exception ex) when (ex is IOException or InvalidDataException)
            {
                Report("PASS · " + label + " · " + ex.Message);
                return;
            }
            throw new InvalidDataException("Logic smoke accepted " + label);
        }

        token.ThrowIfCancellationRequested();
        var blank = new LogicDocument();
        var draft = LogicProject.Save(FileAt("blank.slyn"), blank, true);
        Check(draft.CanReplace && draft.Document.Objects.Count == 0 &&
            draft.Archive.ReadText(GuestWorkspace.CppMain).StartsWith("#error", StringComparison.Ordinal), "empty draft");
        Reject(() => LogicSource.Project(blank, false), "empty build");

        const string model = LogicDocument.AssetRoot + "beacon.glb";
        const string spare = LogicDocument.AssetRoot + "spare.glb";
        byte[] box = new ModelBuilderDocument("Beacon",
            [ModelBuilderDocument.Primitive(ModelBuilderShape.Box, "Marker", 0)]).BuildGlb();
        var scene = new LogicDocument
        {
            Name = "Logic test", Author = "Studio", PackageId = "logic-smoke",
            Objects = [new LogicObject { Id = "beacon", Name = "Marker", Asset = model, X = 150, Y = 250 }],
            Assets = new(StringComparer.Ordinal) { [model] = box, [spare] = box.ToArray() }
        };
        var objectOnly = LogicSource.Project(scene, true);
        Check(scene.Validate(false).Length == 0 && objectOnly.ReadText(GuestWorkspace.CppMain).Contains("#define NODE_COUNT 0")
            && !LogicSource.Permissions(scene).Contains("input.read") && LogicSource.Models(scene).SequenceEqual(new[] { model }),
            "standalone object with an unreferenced private file");
        var hud = new LogicDocument
        {
            Nodes = [new() { Id = "start", Kind = LogicKind.Start },
                new() { Id = "hello", Kind = LogicKind.Message, Text = "Hi" }],
            Wires = [new("start", "next", "hello", "in")]
        };
        Check(hud.Validate(true).Length == 0 && LogicSource.Permissions(hud).SequenceEqual(new[] { "runtime.basic", "hud.write" }),
            "HUD only without player or command permissions");
        var doc = scene.Clone();
        doc.Nodes =
        [
            new() { Id = "enter", Kind = LogicKind.EnterRadius, Target = "beacon", Value = 375 },
            new() { Id = "object", Kind = LogicKind.Object, Target = "beacon" },
            new() { Id = "near", Kind = LogicKind.IsNear, Value = 375 },
            new() { Id = "branch", Kind = LogicKind.Branch },
            new() { Id = "welcome", Kind = LogicKind.Message, Text = "Marker found" },
            new() { Id = "turn", Kind = LogicKind.Rotate, Value = 45 },
            new() { Id = "rise", Kind = LogicKind.MoveUp, Target = "beacon", Value = 30 },
            new() { Id = "button", Kind = LogicKind.PressL1 },
            new() { Id = "pressed", Kind = LogicKind.Message, Text = "L1 pressed" }
        ];
        doc.Wires =
        [
            new("enter", "next", "branch", "in"), new("object", "object", "near", "object"),
            new("near", "value", "branch", "condition"), new("branch", "true", "welcome", "in"),
            new("welcome", "next", "turn", "in"), new("object", "object", "turn", "object"),
            new("turn", "next", "rise", "in"), new("button", "next", "pressed", "in")
        ];
        Check(doc.Validate(true).Length == 0 && doc.Validate(false).Length == 0,
            "two events, reusable object and conditional typed flow");
        var guest = LogicSource.Project(doc, true);
        string cpp = guest.ReadText(GuestWorkspace.CppMain);
        Check(new[] { "Logic Message welcome", "Logic Rotate turn", "Logic MoveUp rise" }.All(s => cpp.Contains(s)),
            "successful action logging");
        Check(LogicSource.Permissions(doc).SequenceEqual(new[] { "runtime.basic", "hud.write", "player.read", "entity.read",
            "input.read", "assets.read", "assets.write", "entity.write", "mesh.write" }), "exact minimal approved requests");

        void Invalid(Action<LogicDocument> edit, string label)
        {
            var bad = doc.Clone();
            edit(bad);
            Check(bad.Validate(true).Length != 0 && bad.Validate(false).Length != 0, "validation · " + label);
            Reject(() => LogicSource.Project(bad, false), "generation · " + label);
        }
        Invalid(d => d.Wires[2] = new("object", "object", "branch", "condition"), "object into Boolean");
        Invalid(d => d.Wires.RemoveAt(2), "missing Boolean");
        Invalid(d => d.Wires.Add(d.Wires[0]), "duplicate wire");
        Invalid(d => d.Wires.Add(new("branch", "false", "welcome", "in")), "multiple writers");
        Invalid(d => d.Nodes.Add(new() { Id = "orphan", Kind = LogicKind.Object, Target = "beacon" }), "unreachable");
        Invalid(d =>
        {
            d.Nodes.Add(new() { Id = "cycle", Kind = LogicKind.Message, Text = "Again" });
            d.Wires.Add(new("cycle", "next", "cycle", "in"));
            Check(d.Validate(false).Any(e => e.Contains("cycle in the graph")), "explicit cycle diagnostic");
        }, "cycle");
        Invalid(d => d.Nodes[2].Target = "beacon", "ambiguous object source");
        Invalid(d => d.Nodes[2].Value = -50, "negative radius");
        Invalid(d => d.Nodes[0].Duration = 1, "duration on event");
        Invalid(d => d.Nodes[4].FixedArea = true, "fixed area on message");
        Invalid(d => d.Nodes[5].Duration = 120.01, "excessive duration");
        Invalid(d => d.Nodes[5].Duration = double.NaN, "non-finite duration");
        Invalid(d => { d.Nodes[4].Kind=LogicKind.Delay; d.Nodes[4].Value=0; }, "zero delay");
        Invalid(d => { d.Nodes[6].Kind=LogicKind.Delay; d.Nodes[6].Target=""; }, "delay without next action");
        Check(!cpp.Contains("slide(") && !cpp.Contains("delayStep(") && !cpp.Contains("insideStart("),
            "legacy graph compiles without additional runtime helpers");
        Invalid(d => d.Objects[0].X = double.NaN, "non-finite coordinates");
        Invalid(d => d.Nodes[2].Id = "enter", "duplicate node ID");
        Invalid(d => d.Nodes[4].Text = new string('A', 49), "HUD capacity");
        Invalid(d => d.Assets.Remove(model), "missing private model");
        Invalid(d => d.Assets[model][0] ^= 1, "damaged private model");
        Invalid(d => d.Objects[0].Asset = "files/assets/mod/../main.cpp", "path traversal");
        Invalid(d => d.PackageId = "logic-x\";return 0;", "invalid ID");
        var literal = doc.Clone();
        literal.Nodes[4].Text = "\"); unsafe_call(); //";
        string encoded = LogicSource.Project(literal, false).ReadText(GuestWorkspace.CppMain);
        Check(!encoded.Contains("unsafe_call") && encoded.Contains(@"\x22\x29\x3B"), "escaped text");
        var json = Encoding.UTF8.GetString(doc.Encode());
        Reject(() => LogicDocument.Read(Encoding.UTF8.GetBytes("{\"Name\":\"alias\"," + json[1..]), doc.Assets, false),
            "duplicate JSON key");
        Reject(() => LogicDocument.Read(Encoding.UTF8.GetBytes("{\"Source\":\"code\"," + json[1..]), doc.Assets, true),
            "unknown JSON field");
        var mismatched = doc.Clone();
        mismatched.Assets[model][^1] ^= 1;
        Reject(() => LogicDocument.Read(doc.Encode(), mismatched.Assets, true), "model digest mismatch");

        string path = FileAt("logic.slyn");
        var first = LogicProject.Save(path, doc, false);
        var reopened = LogicProject.Read(path, true);
        Check(reopened.CanReplace && reopened.Document.Encode().SequenceEqual(doc.Encode()) &&
            reopened.Document.Assets[model].SequenceEqual(box) && reopened.Document.Assets[spare].SequenceEqual(box),
            "NL and EN reload those exact two GLBs");
        reopened.Document.Name = "Edited graph";
        var edited = LogicProject.Save(path, reopened.Document, true, reopened);
        Reject(() => LogicProject.Save(path, first.Document, false, first), "stale revision");
        Check(LogicProject.Read(path, false).Revision == edited.Revision, "newer revision preserved");
        var outside = ProjectArchive.Load(path);
        outside.SetText(GuestWorkspace.CppMain, "#error Never compile this external edit.\n");
        string externalPath = FileAt("external.slyn");
        outside.SaveChecked(externalPath, null);
        var external = LogicProject.Read(externalPath, false);
        Check(!external.CanReplace, "foreign code blocks in-place save");
        Reject(() => LogicProject.Save(externalPath, external.Document, true, external), "replace external code");
        var copy = LogicProject.Save(FileAt("copy.slyn"), external.Document, false, external);
        Check(copy.CanReplace && copy.Archive.ReadText(GuestWorkspace.CppMain) == cpp, "save copy regenerates safe code");
        token.ThrowIfCancellationRequested();
        var result = await LogicProject.Build(root, external.Document, false, Report, token);
        Check(File.Exists(result.Package) && ProjectArchive.FileHash(externalPath) == external.Revision,
            "regenerated PAL and USA WASM and verified referenced GLB, preserving external project");
        var movement = scene.Clone();
        movement.PackageId = "logic-steps";
        movement.Nodes = [
            new() { Id="near", Kind=LogicKind.EnterRadius, Target="beacon", FixedArea=true, Value=375 },
            new() { Id="slide", Kind=LogicKind.MoveX, Target="beacon", Value=90, Duration=.3 },
            new() { Id="wait", Kind=LogicKind.Delay, Value=.15 },
            new() { Id="climb", Kind=LogicKind.MoveUp, Target="beacon", Value=120, Duration=.4 },
            new() { Id="across", Kind=LogicKind.MoveY, Target="beacon", Value=-20, Duration=.25 },
            new() { Id="rotate", Kind=LogicKind.Rotate, Target="beacon", Value=-270, Duration=.3 },
            new() { Id="leave", Kind=LogicKind.LeaveRadius, Target="beacon", FixedArea=true, Value=375 },
            new() { Id="home", Kind=LogicKind.ResetPose, Target="beacon", Duration=.5 }
        ];
        for (int i=0;i<movement.Nodes.Count;++i)
        {
            movement.Nodes[i].X=48+(i%3)*310;
            movement.Nodes[i].Y=48+(i/3)*205;
            if (i>0 && i!=6)
                movement.Wires.Add(new(movement.Nodes[i-1].Id,"next",movement.Nodes[i].Id,"in"));
        }
        Check(movement.Validate(false).Length==0 && movement.Validate(true).Length==0 &&
            LogicSource.Permissions(movement).SequenceEqual(LogicSource.Permissions(scene)),
            "exit, timed moves, wait and return need no extra permissions");
        string timed=Path.Combine(output,"motion.slyn");
        LogicProject.Save(timed, movement, false);
        var roundTrip=LogicProject.Read(timed,true);
        Check(roundTrip.CanReplace && roundTrip.Document.Clone().Encode().SequenceEqual(movement.Encode()),
            "editable motion values survive clone and cross-language reopening");
        var motion = await LogicProject.Build(root,roundTrip.Document,false,Report,token);
        var built=GuestLibrary.InspectBuild(motion);
        Check(File.Exists(motion.Package) && !built.Enabled && built.UsesCommands &&
            built.Permissions.SequenceEqual(LogicSource.Permissions(scene)), "verified motion package");
        File.Copy(motion.Package,Path.Combine(output,"motion.sly3mod"));
        Report(motion.Sha256);
        await LogicHudSmoke.Verify(root, Check, Report, token);
        await LogicNetworkSmoke.Verify(root, output, Check, Report, token);
        Report(result.Package);
        Report(result.Sha256);
        File.WriteAllText(Path.Combine(output, "logic-backend-pass.txt"), log + Environment.NewLine +
            result.Package + Environment.NewLine + result.Sha256 + Environment.NewLine);
    }
}
