using System.IO;
using System.IO.Compression;
using K = SlySdk.Native.LogicKind;

namespace SlySdk.Native;

// Exercises the same project reader, compiler, ABI validator and package reader
// as Export. The score fixture is also used for the PAL and USA playtests.
internal static class LogicNetworkSmoke
{
    internal static async Task Verify(DirectoryInfo root, string output, Action<bool,string> check,
        Action<string> report, CancellationToken token)
    {
        token.ThrowIfCancellationRequested();
        var score = Score();
        var all = Network();
        var events = LogicTriggerSmoke.Events();
        var alarm = LogicTriggerSmoke.Alarm();
        var inputs = LogicTriggerSmoke.Inputs();
        var samples = new[] { all, events, alarm, inputs };
        check(samples.SelectMany(s => s.Nodes).Select(n => n.Kind).Distinct().Order().SequenceEqual(Enum.GetValues<K>()) &&
            samples.All(d => d.Nodes.Count <= LogicDocument.MaxNodes && d.Wires.Count <= LogicDocument.MaxWires),
            $"all {Enum.GetValues<K>().Length} node types · {samples.Sum(s => s.Nodes.Count)} nodes, {samples.Sum(s => s.Wires.Count)} wires");
        LogicTriggerSmoke.Verify(check);
        LogicCodeSmoke.Verify(check);
        await CheckDraft(root, score, check, report, token);
        CheckInvalid(score, all, check);

        await Export(events, ["runtime.basic", "hud.write", "player.read", "entity.read"]);
        await Export(alarm, ["runtime.basic", "hud.write", "ui.draw"]);
        await Export(inputs, ["runtime.basic", "hud.write", "player.read", "entity.read", "input.read"]);
        await Export(score, ["runtime.basic", "hud.write", "ui.draw"]);
        await Export(Inputs(), ["runtime.basic", "hud.write", "player.read", "entity.read", "input.read"]);
        await Export(all, ["runtime.basic", "hud.write", "player.read", "entity.read", "input.read",
            "assets.read", "assets.write", "entity.write", "mesh.write"]);

        async Task Export(LogicDocument doc, string[] expected)
        {
            token.ThrowIfCancellationRequested();
            string id = doc.PackageId;
            var errors = doc.Validate(false).Concat(doc.Validate(true)).ToArray();
            check(errors.Length == 0, id + " · validation in both languages" +
                (errors.Length == 0 ? "" : " · " + string.Join(" / ", errors)));
            string path = Path.Combine(output, id + ".slyn");
            var saved = LogicProject.Save(path, doc, true);
            var project = LogicProject.Read(path, false);
            var snapshot = project.Document.Clone();
            check(saved.Revision == project.Revision && project.CanReplace &&
                snapshot.Encode().SequenceEqual(doc.Encode()) &&
                doc.Assets.All(e => snapshot.Assets[e.Key].SequenceEqual(e.Value)),
                id + " · exact graph, values, controls and models after NL save, EN reopen and clone");

            var result = await LogicProject.Build(root, snapshot, false, report, token);
            var info = GuestLibrary.InspectBuild(result);
            check(info.Id == id && info.Version == doc.Version && !info.Enabled && !info.UiInput &&
                info.Regions.SequenceEqual(["Europe", "USA"]) && info.Permissions.SequenceEqual(expected) &&
                info.Assets.SequenceEqual(doc.Objects.Select(o => o.Asset).Distinct()) &&
                info.Dependencies.Length == 0 && !info.HasServices && !info.UsesCamera,
                id + " · isolated PAL + USA package · " + string.Join(", ", info.Permissions));

            // Inspect the bytes *inside* the archive. A manifest and the loose
            // compiler output alone do not prove which module was delivered.
            using (var zip = ZipFile.OpenRead(result.Package))
            {
                var files = new[] { "mod.json", GuestBuild.Module }.Concat(info.Assets).Order();
                check(zip.Entries.Select(e => e.FullName).Order().SequenceEqual(files),
                    id + " · no editor, project or unreferenced files");
                using var stream = zip.GetEntry(GuestBuild.Module)!.Open();
                var wasm = File.ReadAllBytes(result.Wasm);
                var packed = new byte[wasm.Length];
                stream.ReadExactly(packed);
                check(stream.ReadByte() == -1 && packed.SequenceEqual(wasm), id + " · exact packaged WASM");
                var module = GuestModuleReport.Read(packed);
                bool Imports(string name) => module.Imports.Any(i => i.Module == "sly" && i.Name == name);
                bool hud = expected.Contains("ui.draw");
                bool messages = doc.Nodes.Any(n => n.Kind is K.Message or K.ClearMessage);
                bool position = doc.Objects.Count != 0 || doc.Nodes.Any(n => LogicGraph.ReadsPosition(n.Kind));
                bool commands = expected.Any(GuestLibrary.CommandPermissions.Contains);
                if (ReferenceEquals(doc, events))
                    check(info.ReadsEntities && !info.UsesCommands && Imports("sly_entity_get_state") &&
                        !Imports("sly_entity_get_position") && !Imports("sly_hud_set_message"),
                        "player events without a model read state without position or HUD message imports");
                check(new[] { "sly_mod_init", "sly_mod_update", "sly_mod_shutdown" }.All(name =>
                    module.Exports.Any(e => e.Kind == "function" && e.Name == name)) &&
                    GuestPermissionHints.Detect(info, module) == null &&
                    Imports("sly_hud_set_message") == messages && Imports("sly_ui_submit") == hud && !Imports("sly_ui_input") &&
                    Imports("sly_player_get_entity") == expected.Contains("player.read") &&
                    info.ReadsEntities == expected.Contains("entity.read") &&
                    Imports("sly_entity_get_position") == position &&
                    Imports("sly_entity_get_state") == doc.Nodes.Any(n => LogicGraph.ReadsState(n.Kind)) &&
                    module.Imports.Any(GuestPermissionCommands.IsCommand) == commands && info.UsesCommands == commands &&
                    info.UiDraw == hud && info.IndependentUi == (hud && !messages),
                    id + " · WASM exports and actual host imports match grants");
                // Remove one direct import grant in memory. The diagnostic
                // must identify exactly that grant without changing the mod.
                var omitted = hud ? "ui.draw" : "entity.read";
                var reduced = info with { Permissions = expected.Where(p => p != omitted).ToArray() };
                check(GuestPermissionHints.Detect(reduced, module)?.Codes.SequenceEqual([omitted]) == true &&
                    info.Permissions.SequenceEqual(expected), id + " · reports missing " + omitted + " only");
            }

            token.ThrowIfCancellationRequested();
            var package = Path.Combine(output, id + ".sly3mod");
            File.Copy(result.Package, package);
            check(ProjectArchive.FileHash(package) == result.Sha256 &&
                ProjectArchive.FileHash(path) == saved.Revision && doc.Encode().SequenceEqual(snapshot.Encode()),
                id + " · " + result.Sha256 + " · copied without modifying the project");
        }
    }

    private static LogicDocument Score() => new()
    {
        PackageId = "logic-score", Name = "Score challenge", Author = "Studio",
        Hud = LogicHud.Encode(LogicHud.Starter(), false),
        // At half-second ticks the score should read 10, 25, 40, 55, 70, 85,
        // 100, 100... The comparison must read the updated score on the same
        // tick. The single message should first appear at 40, never at 55.
        Nodes = [
            new() { Id="start", Kind=K.Start, X=48, Y=48 },
            new() { Id="init", Kind=K.SetVariable, Text="score", Value=10, X=352, Y=48 },
            new() { Id="tick", Kind=K.Every, Value=.5, X=656, Y=48 },
            new() { Id="score", Kind=K.ReadVariable, Text="score", X=48, Y=352 },
            new() { Id="limit", Kind=K.Less, B=100, X=352, Y=264 },
            new() { Id="step", Kind=K.Select, Value=15, B=0, X=656, Y=264 },
            new() { Id="gain", Kind=K.AddVariable, Text="score", X=960, Y=264 },
            new() { Id="reached", Kind=K.Equal, B=40, X=960, Y=492 },
            new() { Id="reward", Kind=K.Branch, X=1264, Y=264 },
            new() { Id="prize", Kind=K.Message, Text="Score 40 unlocked", X=1568, Y=264 }
        ],
        Wires = [
            new("start","next","init","in"), new("tick","next","gain","in"),
            new("score","value","limit","a"), new("limit","value","step","condition"),
            new("step","value","gain","value"), new("gain","next","reward","in"),
            new("score","value","reached","a"), new("reached","value","reward","condition"),
            new("reward","true","prize","in")
        ]
    };

    // No model, HUD canvas or L1. Player and stick inputs must still be
    // requested, without giving a read-only graph any world editing rights.
    private static LogicDocument Inputs() => new()
    {
        PackageId = "logic-input", Name = "Input probe", Author = "Studio",
        Nodes = [
            new() { Id="player", Kind=K.PlayerX, X=48, Y=264 },
            new() { Id="stick", Kind=K.LeftY, X=48, Y=48 },
            new() { Id="positive", Kind=K.Greater, X=352, Y=264 },
            new() { Id="press", Kind=K.PressR2, X=352, Y=48 },
            new() { Id="check", Kind=K.Branch, X=656, Y=48 },
            new() { Id="report", Kind=K.Message, Text="Input detected", X=960, Y=48 }
        ],
        Wires = [
            new("press","next","check","in"), new("check","true","report","in"),
            new("stick","value","positive","a"), new("player","value","positive","b"),
            new("positive","value","check","condition")
        ]
    };

    private static LogicDocument Network()
    {
        const string model = LogicDocument.AssetRoot + "marker.glb";
        var doc = new LogicDocument
        {
            Name = "Complete node network", Author = "Studio", PackageId = "logic-network",
            Objects = [new() { Id="marker", Name="Marker", Asset=model, X=100, Y=200 }],
            Assets = new(StringComparer.Ordinal)
            {
                [model] = new ModelBuilderDocument("Marker",
                    [ModelBuilderDocument.Primitive(ModelBuilderShape.Box, "Probe", 0)]).BuildGlb()
            }
        };
        LogicNode Add(K kind, string id)
        {
            int i = doc.Nodes.Count;
            var node = new LogicNode { Kind=kind, Id=id, X=48 + i%10*308, Y=48 + i/10*225 };
            LogicGraph.Defaults(node);
            doc.Nodes.Add(node);
            return node;
        }
        var n = Enum.GetValues<K>().Where(k => (int)k <= (int)K.AddVariable).ToDictionary(k => k, k => Add(k, k.ToString().ToLowerInvariant()));
        void Value(LogicNode source, LogicNode target, string input) =>
            doc.Wires.Add(new(source.Id, "value", target.Id, input));
        void Feed(K source, K target, string input = "value") => Value(n[source], n[target], input);
        void Pair(K target, K a, K b) { Feed(a,target,"a"); Feed(b,target,"b"); }
        void Next(K source, K target, string output = "next") =>
            doc.Wires.Add(new(n[source].Id, output, n[target].Id, "in"));

        n[K.Object].Target = "marker";
        n[K.Message].Text = "Network ready";
        n[K.Number].Value = .25;
        n[K.Clamp].B = 200;
        n[K.Clamp].C = 360;
        n[K.MoveUp].Value = 0; // legal for a wired signal
        n[K.EnterRadius].FixedArea = n[K.LeaveRadius].FixedArea = true;
        foreach (var target in new[] { K.EnterRadius, K.LeaveRadius, K.IsNear, K.Distance, K.ObjectX,
            K.ObjectY, K.ObjectZ, K.ObjectYaw, K.MoveX, K.MoveY, K.MoveUp, K.Rotate, K.ResetPose })
            doc.Wires.Add(new(n[K.Object].Id, "object", n[target].Id, "object"));
        foreach (var target in new[] { K.EnterRadius, K.LeaveRadius, K.IsNear }) Feed(K.Clamp, target);
        foreach (var target in new[] { K.Every, K.AfterTime, K.Delay }) Feed(K.Number, target);
        foreach (var target in new[] { K.MoveX, K.MoveY, K.MoveUp, K.Rotate, K.ResetPose })
            Feed(K.Number, target, "duration");

        Next(K.Start, K.SetVariable);
        Next(K.SetVariable, K.Delay);
        Next(K.Delay, K.Branch);
        Next(K.Branch, K.Message, "true");
        Next(K.Branch, K.ClearMessage, "false");
        Next(K.Every, K.AddVariable);
        Next(K.AfterTime, K.ResetPose);
        Next(K.EnterRadius, K.MoveUp);
        Next(K.LeaveRadius, K.MoveY);
        Next(K.PressL1, K.Rotate);
        Next(K.PressR1, K.MoveX);

        Feed(K.Distance, K.Clamp, "a");
        Pair(K.Subtract, K.PlayerX, K.ObjectX);
        Feed(K.Subtract, K.Absolute, "a");
        Feed(K.PlayerY, K.Power2, "a");
        Feed(K.Power2, K.SquareRoot, "a");
        Feed(K.ObjectY, K.Negate, "a");
        Feed(K.PlayerZ, K.Floor, "a");
        Feed(K.ObjectZ, K.Ceil, "a");
        Feed(K.ObjectYaw, K.Round, "a");
        Feed(K.ObjectYaw, K.Sine, "a");
        Feed(K.ObjectYaw, K.Cosine, "a");
        Pair(K.Atan2, K.LeftY, K.LeftX);
        Pair(K.Divide, K.RightX, K.RightY);
        Pair(K.Add, K.Elapsed, K.ReadVariable);
        Pair(K.Multiply, K.Sine, K.Cosine);
        Pair(K.Max, K.Floor, K.Ceil);
        Pair(K.Min, K.Negate, K.Round);
        Pair(K.Lerp, K.Absolute, K.SquareRoot);
        Feed(K.Number, K.Lerp, "c");
        Pair(K.Select, K.Min, K.Max);
        Feed(K.IsNear, K.Select, "condition");
        Feed(K.Select, K.AddVariable);
        Feed(K.Absolute, K.MoveUp);
        Feed(K.Lerp, K.MoveX);
        Feed(K.Min, K.MoveY);
        Feed(K.Atan2, K.Rotate);

        // Each event needs a distinct action. No unconnected demonstration
        // nodes are exempt from reachability checks.
        foreach (var (press, expression) in new[] {
            (K.PressL2, K.Add), (K.PressR2, K.Multiply), (K.PressCross, K.Divide), (K.PressSquare, K.Negate),
            (K.PressCircle, K.Min), (K.PressTriangle, K.Max), (K.PressUp, K.Floor), (K.PressDown, K.Ceil),
            (K.PressLeft, K.Atan2), (K.PressRight, K.SquareRoot) })
        {
            var action = Add(K.SetVariable, "set_" + n[press].Id);
            doc.Wires.Add(new(n[press].Id, "next", action.Id, "in"));
            Value(n[expression], action, "value");
        }

        Pair(K.Less, K.PlayerX, K.ObjectX);
        Pair(K.LessEqual, K.PlayerY, K.ObjectY);
        Pair(K.Greater, K.PlayerZ, K.ObjectZ);
        Feed(K.ReadVariable, K.GreaterEqual, "a");
        Feed(K.Round, K.Equal, "a");
        Feed(K.Atan2, K.NotEqual, "a");
        Pair(K.NearlyEqual, K.LeftX, K.RightX);
        Feed(K.Number, K.NearlyEqual, "c");
        Feed(K.HeldSquare, K.Not, "a");
        var flags = new Queue<LogicNode>(new[] { K.HeldL1, K.True, K.HeldR1, K.False, K.HeldCross,
            K.Not, K.Less, K.LessEqual, K.Greater, K.GreaterEqual, K.Equal, K.NotEqual, K.NearlyEqual }
            .Select(kind => n[kind]));
        var operators = new[] { K.And, K.Or, K.Xor };
        for (int i = 0; flags.Count > 1; ++i)
        {
            var kind = operators[i % operators.Length];
            var gate = i < operators.Length ? n[kind] : Add(kind, "gate_" + i);
            Value(flags.Dequeue(), gate, "a");
            Value(flags.Dequeue(), gate, "b");
            flags.Enqueue(gate);
        }
        Value(flags.Dequeue(), n[K.Branch], "condition");
        return doc;
    }

    private static async Task CheckDraft(DirectoryInfo root, LogicDocument score, Action<bool,string> check,
        Action<string> report, CancellationToken token)
    {
        // Numeric feedback through a Boolean condition. Both inputs are typed
        // correctly, neither has two writers and the cycle is event-reachable.
        var draft = score.Clone();
        var loop = new LogicWire("step", "value", "limit", "b");
        draft.Wires.Add(loop);
        var path = Path.Combine(root.FullName, "feedback.slyn");
        LogicProject.Save(path, draft, false);
        var reopened = LogicProject.Read(path, true);
        var problems = reopened.Document.Problems(false);
        check(reopened.CanReplace && problems.Length == 1 && (problems[0].Node is "step" or "limit") &&
            reopened.Document.Problems(true).Length == 1, "typed feedback is editable and isolated to the cycle");
        try
        {
            await LogicProject.Build(root, reopened.Document, false, report, token);
            throw new InvalidOperationException("A feedback loop unexpectedly produced a package.");
        }
        catch (InvalidDataException ex) when (ex.Message == problems[0].Describe())
        {
            check(ProjectArchive.FileHash(path) == reopened.Revision, "invalid draft cannot build or overwrite itself");
        }
        reopened.Document.Wires.Remove(loop);
        var repaired = LogicProject.Save(path, reopened.Document, true, reopened);
        check(repaired.CanReplace && repaired.Document.Validate(false).Length == 0 &&
            repaired.Document.Encode().SequenceEqual(score.Encode()), "repair, save and reopen the same project");
    }

    private static void CheckInvalid(LogicDocument score, LogicDocument all, Action<bool,string> check)
    {
        void Invalid(LogicDocument original, string label, Action<LogicDocument> edit)
        {
            var broken = original.Clone();
            edit(broken);
            check(broken.Validate(false).Length != 0 && broken.Validate(true).Length != 0,
                "network rejects " + label);
        }
        void InvalidValue(K kind, string input, double value, string label)
        {
            Invalid(all, label, d =>
            {
                var node = d.Nodes.Single(n => n.Kind == kind);
                d.Wires.RemoveAll(w => w.To == node.Id && w.Input == input);
                LogicGraph.SetNumber(node, input, value);
            });
        }
        Invalid(score, "numeric self-reference", d => d.Wires.Add(new("step","value","step","a")));
        Invalid(score, "Boolean amount", d => d.Wires.Add(new("limit","value","step","b")));
        Invalid(score, "two writers for one number", d => d.Wires.Add(new("score","value","gain","value")));
        Invalid(score, "missing selector condition", d => d.Wires.RemoveAll(w => w.To == "step"));
        Invalid(score, "sub-centisecond repeating timer", d => d.Nodes.Single(n => n.Kind == K.Every).Value = .009);
        Invalid(score, "invalid variable identifier", d => d.Nodes.Single(n => n.Kind == K.ReadVariable).Text = "1bad-key");
        Invalid(score, "25-character variable", d => d.Nodes.Single(n => n.Kind == K.SetVariable).Text = new string('a',25));
        InvalidValue(K.AfterTime, "value", 3600.01, "excessive one-shot timer");
        InvalidValue(K.Lerp, "c", 1.01, "unwired interpolation factor above one");
        InvalidValue(K.NearlyEqual, "c", -.01, "negative tolerance");
        InvalidValue(K.MoveUp, "value", 0, "zero literal motion after disconnect");
        InvalidValue(K.Clamp, "b", double.NaN, "non-finite B");
        InvalidValue(K.Clamp, "c", double.PositiveInfinity, "non-finite C");
    }
}
