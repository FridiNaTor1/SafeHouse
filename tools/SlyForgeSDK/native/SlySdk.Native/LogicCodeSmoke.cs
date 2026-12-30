using System.IO;
using K = SlySdk.Native.LogicKind;

namespace SlySdk.Native;

// Exercises the real graph emitter in memory. Nothing typed in the editor is
// passed to a compiler, a checkout, the game or an installation.
internal static class LogicCodeSmoke
{
    internal static void Verify(Action<bool, string> check)
    {
        const string encoded = "\"\\x48\\x69\"";
        var doc = new LogicDocument
        {
            Nodes = [
                new() { Id="clock", Kind=K.Every, Value=.8 },
                new() { Id="amount", Kind=K.Number, Value=125.00000000001 },
                new() { Id="mix", Kind=K.Lerp, B=-15, C=.5 },
                new() { Id="set", Kind=K.SetVariable, Text="score" },
                new() { Id="pause", Kind=K.Delay, Value=.8 },
                new() { Id="flag", Kind=K.True },
                new() { Id="branch", Kind=K.Branch },
                new() { Id="yes", Kind=K.Message, Text="Hi" },
                new() { Id="no", Kind=K.Message, Text="Hi" }
            ],
            Wires = [
                new("clock","next","set","in"), new("amount","value","mix","a"),
                new("mix","value","set","value"), new("set","next","pause","in"),
                new("pause","next","branch","in"), new("flag","value","branch","condition"),
                new("branch","true","yes","in"), new("branch","false","no","in")
            ]
        };
        var original = doc.Encode();
        string code = LogicCodeBridge.Generate(doc);
        check(code == LogicSource.Project(doc, true).ReadText(GuestWorkspace.CppMain) &&
            LogicCodeBridge.Span(doc, "unknown") == (0,0) &&
            doc.Nodes.All(n => LogicCodeBridge.Span(doc, n.Id, code).Length > 0),
            "C++ bridge · production source and addressable event, data and action spans");
        check(LogicCodeBridge.TryConvert(doc, code, out var same, out _) &&
            !ReferenceEquals(same, doc) && same.Encode().SequenceEqual(original),
            "C++ bridge · no-op preserves precision on a separate graph");

        var edits = Change(doc, code, ("clock","0.8f","1.25f"), ("mix","-15.0f","-20.0f"),
            ("mix","0.5f","0.75f"), ("flag","true","false"), ("yes",encoded,"\"Go \\\"now\\\"!\""));
        var result = Convert(doc, edits, true);
        LogicNode Pick(string id) => result.Nodes.Single(n => n.Id == id);
        check(Pick("clock").Value == 1.25 && Pick("pause").Value == .8 &&
            Pick("mix").B == -20 && Pick("mix").C == .75 && Pick("flag").Kind == K.False &&
            Pick("yes").Text == "Go \"now\"!" && Pick("no").Text == "Hi" &&
            Pick("amount").Value == 125.00000000001 && doc.Encode().SequenceEqual(original) &&
            doc.Wires.SequenceEqual(result.Wires),
            "C++ bridge · repeated event value, B/C, Boolean, readable text and untouched equal literals");
        var canonical = LogicCodeBridge.Generate(result);
        var fresh = Convert(doc, canonical, false);
        check(fresh.Encode().SequenceEqual(result.Encode()), "C++ bridge · canonical hexadecimal text round-trip");

        var literal = Change(doc,code,("amount","125.0f","160.0f"), ("pause","0.8f","0.25f"));
        check(LogicCodeBridge.Generate(Convert(doc, literal, false)) == literal,
            "C++ bridge · direct number and delay changes regenerate byte for byte");

        void Reject(string edited, string label)
        {
            if (edited == code) throw new InvalidDataException("Empty negative test " + label);
            bool ok = LogicCodeBridge.TryConvert(doc, edited, out var rejected, out var error, true);
            check(!ok && ReferenceEquals(rejected, doc) && error.Length != 0 && doc.Encode().SequenceEqual(original),
                "C++ bridge rejects " + label);
        }
        var timer = LogicCodeBridge.Span(doc,"clock",code);
        int period = code.IndexOf("0.8f", timer.Start, timer.Length, StringComparison.Ordinal);
        Reject(code.Remove(period,4).Insert(period,"1.0f"), "partial change of a repeated period");
        Reject(Change(doc, code, ("mix","0.5f","1.25f")), "out-of-range interpolation factor");
        Reject(Change(doc, code, ("mix","-15.0f","-0.0f")), "negative zero lost by an optional JSON field");
        Reject(Change(doc, code, ("amount","125.0f","1e999f")), "non-finite number");
        Reject(Change(doc, code, ("amount","125.0f","s.time")), "arbitrary expression");
        Reject(Change(doc, code, ("yes",encoded,"\"\\x41B\"")), "ambiguous C++ hex escape");
        Reject(Change(doc, code, ("yes",encoded,"\"Hello\\n\"")), "non-printable text");
        Reject(Change(doc, code, ("yes",encoded,"\"" + new string('A',49) + "\"")), "long message");
        Reject(Change(doc, code, ("yes",encoded,"\"Hi\" \"there\"")), "adjacent string literals");
        Reject(edits + "\n// retain separately\n", "a mixed known and unknown edit");
        Reject(code.Replace("s.vars[0]", "s.vars[1]", StringComparison.Ordinal), "register rewrite");
        Reject(code.Replace("\n", "\r\n", StringComparison.Ordinal), "unrequested line ending conversion");
        Reject(" " + code, "unexpected whitespace");
        Reject(new string(' ', 1024*1024), "oversized editor input");

        var triggers = new LogicDocument
        {
            Nodes = [
                new() { Id="jump", Kind=K.Jump },
                new() { Id="send", Kind=K.SendSignal, Text="alarm" },
                new() { Id="first", Kind=K.OnSignal, Text="alarm" },
                new() { Id="say", Kind=K.Message, Text="Hi" },
                new() { Id="second", Kind=K.OnSignal, Text="alarm" },
                new() { Id="count", Kind=K.AddVariable, Text="score", Value=1 }
            ],
            Wires = [
                new("jump","next","send","in"), new("first","next","say","in"), new("second","next","count","in")
            ]
        };
        string events = LogicCodeBridge.Generate(triggers);
        var renamed = events.Replace("trigger_alarm(", "trigger_new_alarm(", StringComparison.Ordinal);
        var converted = Convert(triggers, renamed, false);
        check(triggers.Nodes.All(n => LogicCodeBridge.Span(triggers,n.Id,events).Length > 0) &&
            converted.Nodes.Count(n => n.Text == "new_alarm") == 3 && LogicCodeBridge.Generate(converted) == renamed &&
            triggers.Nodes.Count(n => n.Text == "alarm") == 3,
            "C++ bridge · jump event and consistent rename across a sender and two listeners");
        var partial = Change(triggers,events,("send","trigger_alarm(","trigger_new_alarm("));
        check(!LogicCodeBridge.TryConvert(triggers,partial,out _,out _) &&
            !LogicCodeBridge.TryConvert(triggers,events.Replace("trigger_alarm(", "trigger_bad__name("),out _,out _),
            "C++ bridge rejects partial and invalid signal names");

        var scene = Legacy();
        var originalScene = scene.Encode();
        var cpp = LogicCodeBridge.Generate(scene);
        var changed = Change(scene, cpp, ("enter","375.0f","250.0f"), ("near","375.0f","125.0f"),
            ("rise","0.8f","1.25f"), ("rise","55.0f","-70.0f"), ("leave","inside(","insideStart("));
        var moved = Convert(scene,changed,true);
        check(moved.Nodes.Single(n => n.Id == "enter").Value == 250 &&
            moved.Nodes.Single(n => n.Id == "near").Value == 125 &&
            moved.Nodes.Single(n => n.Id == "rise") is { Value:-70, Duration:1.25 } &&
            moved.Nodes.Single(n => n.Id == "leave").FixedArea &&
            LogicCodeBridge.Span(scene, "marker", cpp).Length > 0 &&
            LogicCodeBridge.Generate(moved) == changed && scene.Encode().SequenceEqual(originalScene) &&
            !ReferenceEquals(scene.Assets.Single().Value, moved.Assets.Single().Value),
            "C++ bridge · legacy inline area, object, lift, duration and independent model bytes");
    }

    private static LogicDocument Convert(LogicDocument doc, string code, bool nl)
    {
        if (!LogicCodeBridge.TryConvert(doc, code, out var result, out var error, nl))
            throw new InvalidDataException("Unexpected C++ bridge rejection · " + error);
        return result;
    }

    private static string Change(LogicDocument doc, string code, params (string Id,string Old,string New)[] changes)
    {
        var replacements = changes.GroupBy(c => c.Id)
            .Select(g => (Span:LogicCodeBridge.Span(doc, g.Key, code), Changes:g))
            .OrderByDescending(part => part.Span.Start).ToArray();
        foreach (var (span, group) in replacements)
        {
            var fragment = code.Substring(span.Start,span.Length);
            foreach (var (id,before,after) in group)
            {
                if (!fragment.Contains(before, StringComparison.Ordinal))
                    throw new InvalidDataException("Missing C++ field at node " + id + " · " + before);
                fragment = fragment.Replace(before,after,StringComparison.Ordinal);
            }
            code = code.Remove(span.Start, span.Length).Insert(span.Start, fragment);
        }
        return code;
    }

    private static LogicDocument Legacy()
    {
        const string path = LogicDocument.AssetRoot + "marker.glb";
        return new LogicDocument
        {
            Objects = [new() { Id="item", Name="Marker", Asset=path, X=50 }],
            Assets = new(StringComparer.Ordinal)
            {
                [path] = new ModelBuilderDocument("Marker",
                    [ModelBuilderDocument.Primitive(ModelBuilderShape.Box,"Probe",0)]).BuildGlb()
            },
            Nodes = [
                new() { Id="enter", Kind=K.EnterRadius, Target="item", FixedArea=true, Value=375 },
                new() { Id="marker", Kind=K.Object, Target="item" },
                new() { Id="near", Kind=K.IsNear, Value=375 },
                new() { Id="branch", Kind=K.Branch },
                new() { Id="rise", Kind=K.MoveUp, Target="item", Value=55, Duration=.8 },
                new() { Id="leave", Kind=K.LeaveRadius, Target="item", Value=375 },
                new() { Id="home", Kind=K.ResetPose, Target="item", Duration=.8 }
            ],
            Wires = [
                new("enter","next","branch","in"), new("marker","object","near","object"),
                new("near","value","branch","condition"), new("branch","true","rise","in"),
                new("leave","next","home","in")
            ]
        };
    }
}
