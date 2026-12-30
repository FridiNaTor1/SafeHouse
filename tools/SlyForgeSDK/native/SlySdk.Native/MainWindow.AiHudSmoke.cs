using System.IO;
using System.Text.Json;
using System.Windows;

namespace SlySdk.Native;

public partial class MainWindow
{
    // Called from --smoke-studio-assistant with a fresh, isolated output directory.
    private void SmokeAiHud(string root)
    {
        if (!IsSmokeTest()) throw new InvalidOperationException();
        static void Check(bool success, string step)
        {
            if (!success) throw new InvalidDataException("HUD assistant · " + step);
        }
        static void Reject(Action run)
        {
            try { run(); }
            catch (StudioAiException) { return; }
            throw new InvalidDataException("HUD assistant accepted an unsafe or stale edit.");
        }
        static StudioAiPlan Plan(StudioAiRequest request, string actions) =>
            request.Preview(JsonSerializer.Serialize(new {
                revision = request.Revision, summary = "HUD", actions = JsonSerializer.Deserialize<JsonElement>(actions)
            }));

        var initial = AssistantContext(AiTarget.Hud);
        Check(initial.Walkthrough != null && initial.Context.Contains("\"kind\":\"hud\""), "new target");
        var template = initial.Preview(initial.Walkthrough!).Steps[^1].Frame.Snapshot();
        var layout = ReadAiHud(template);
        Check(layout.Items.Single(i => i.Kind == HudKind.Bar).Value == 85, "starter walkthrough");
        layout.Name = "privateLayout";
        layout.Items[3].Id = "privateTitle";
        layout.Items[3].Text = "privateLabel";
        foreach (var (path, text) in layout.Generate(template)) template.SetText(path, text);
        string file = AiNewPath(Path.Combine(root, "AssistantHUD.slyn"));
        WriteAiStarter(AiTarget.Hud, template, file);
        Open(file);
        Check(HasHudDesign && guestWorkspace != null && SameProject(projectPath, file), "guest checkout");
        var header = GetScriptDocument(HudLayout.HeaderPath).Source;
        var manifest = GetScriptDocument(GuestWorkspace.Manifest).Source;
        OpenText(HudLayout.ScriptPath);
        var events = CodeEditor.Document;
        events.Insert(events.TextLength, "\n// privateSource\n");
        var before = CaptureProject();
        var request = AssistantContext();
        Check(!request.Context.Contains("private", StringComparison.OrdinalIgnoreCase) &&
            !request.Context.Contains("AssistantHUD") && !request.Context.Contains("on_apply") &&
            request.Context.Contains("\"linked\":true"), "local-only source, project and user labels");
        foreach (string invalid in new[] {
            """[{"op":"hud.menu","interactive":false}]""",
            """[{"op":"hud.edit","slot":7,"value":102}]""",
            """[{"op":"hud.edit","slot":0,"x":55}]""",
            """[{"op":"hud.edit","slot":4,"text":"not & supported"}]""",
            """[{"op":"hud.edit","slot":4,"text":"OK","script":"anything"}]""",
            """[{"op":"hud.edit","slot":8,"action":"LeftStick"}]""",
            """[{"op":"hud.edit","slot":8,"action":"1"}]""",
            """[{"op":"hud.edit","slot":8,"width":72}]""",
            """[{"op":"hud.edit","slot":1,"color":"#01020300"}]""",
            """[{"op":"hud.add","kind":"Button","x":611,"y":0}]""",
            """[{"op":"hud.remove","slot":1},{"op":"logic.hud"}]"""
        }) Reject(() => Plan(request, invalid));
        var plan = Plan(request, """
            [{"op":"hud.menu","name":"Travel"},
             {"op":"hud.edit","slot":4,"text":"Travel %{input:Cross}","color":"#FFB670FF"},
             {"op":"hud.edit","slot":8,"action":"Previous"},
             {"op":"hud.add","kind":"Button","action":"Next","x":148,"y":335,"linked":true},
             {"op":"hud.add","kind":"Label","text":"Next","x":192,"y":336,"width":80,"height":18},
             {"op":"hud.remove","slot":1}]
            """);
        Check(SameWorkingCopy(before, CaptureProject()) && !File.ReadAllText(Path.Combine(
            Path.GetDirectoryName(file)!, HudLayout.ScriptPath)).Contains("privateSource"), "review only");
        var after = plan.Steps[^1].Frame;
        using (var preview = new StudioAiCanvas(false))
        {
            foreach (var step in plan.Steps)
            {
                preview.ShowStep(step.Frame, step.Operation);
                preview.Measure(new Size(280, 146));
                Check(preview.Visibility == Visibility.Visible && preview.Children.Count == 1, "local HUD preview");
            }
        }
        plan.Apply();
        var applied = ReadAiHud(CaptureProject());
        var next = applied.Items.Single(i => i.HasScript && i.Action == HudAction.Next);
        Check(SameWorkingCopy(after, CaptureProject()) && header.Text == after.ReadText(HudLayout.HeaderPath) &&
            applied.Items.Single(i => i.Id == "privateTitle").Text == "Travel %{input:Cross}" &&
            events.Text.StartsWith(before.ReadText(HudLayout.ScriptPath), StringComparison.Ordinal) &&
            HudLayout.HandlerOffset(events.Text, next.Id) >= before.ReadText(HudLayout.ScriptPath).Length &&
            applied.Items.Single(i => i.Id == "apply").Action == HudAction.Previous, "append and preserve");
        Reject(plan.Apply);
        UndoAssistantChange();
        Check(SameWorkingCopy(before, CaptureProject()) && events.Text == before.ReadText(HudLayout.ScriptPath) &&
            header.Text == before.ReadText(HudLayout.HeaderPath), "undo open documents");
        Check(AssistantUndo(true, true) && SameWorkingCopy(after, CaptureProject()), "redo open documents");
        var passive = Plan(AssistantContext(), """
            [{"op":"hud.edit","slot":7,"linked":false},
             {"op":"hud.edit","slot":11,"linked":false},
             {"op":"hud.menu","interactive":false}]
            """);
        passive.Apply();
        Check(!manifest.Text.Contains(GuestLibrary.UiInputPermission) && manifest.Text.Contains(GuestLibrary.UiDrawPermission) &&
            !ReadAiHud(CaptureProject()).Interactive && events.Text == after.ReadText(HudLayout.ScriptPath),
            "passive removes input and retains handlers");
        UndoAssistantChange();
        Check(SameWorkingCopy(after, CaptureProject()) && manifest.Text == after.ReadText(GuestWorkspace.Manifest),
            "permission undo");
        Save(export: false);
        Open(file);
        Check(ReadAiHud(CaptureProject()).Name == "Travel" &&
            project!.ReadText(HudLayout.ScriptPath) == after.ReadText(HudLayout.ScriptPath), "save and reopen");
    }
}
