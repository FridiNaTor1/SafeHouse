using System.IO;
using System.Text.Json.Nodes;
using System.Windows;
using System.Windows.Controls;

namespace SlySdk.Native;

public partial class MainWindow
{
    private async Task SmokeRuntimeV1(string output)
    {
        var checks = new List<string>();
        void Require(bool ok, string step)
        {
            if (!ok) throw new InvalidOperationException(step + "\n" + Status.Text + "\n" + Status.ToolTip);
            checks.Add("PASS " + step);
        }
        var root = Path.GetFullPath(Path.Combine(output, Guid.NewGuid().ToString("N")));
        var file = GuestWorkspace.Create(Path.Combine(root, "Events", "Events.slyn"));
        Open(file);
        Run("language-en");
        const string negative = """
            #include <sly/commands.h>
            static volatile unsigned dynamicId = 20;
            int sly_mod_init() { return SLY_OK; }
            void sly_mod_update(float) {
                // sly::input::getAction(sly::input::Cross, value);
                const char* text = "sly::save::write";
                if (false) { sly::language::Locale lang{}; sly::language::getCurrent(lang); }
                sly_mod_command(0, nullptr, 0, nullptr, 0);
                sly_mod_command(dynamicId, nullptr, 0, nullptr, 0);
            }
            void sly_mod_shutdown() {}
            """;
        var starter = CodeEditor.Text;
        CodeEditor.Text = negative;
        var probe = await BuildActiveGuest() ?? throw new InvalidOperationException(Status.Text);
        var info = await Task.Run(() => GuestLibrary.InspectBuild(probe));
        Require(probe.Inspection.Imports.Any(GuestPermissionCommands.IsCommand) &&
            permissionProposal == null, "Unknown, computed and dead commands never suggest a grant");
        var bad = new GuestPermissionCommands(["(i32, i32, i32, i32, i32) -> i32", "(i32) -> void"]);
        // An apparent call in a floating-point literal, a truncated call and a
        // variable first argument with an unrelated constant below it.
        bad.Collect([0, 0x44, 0x41, 20, 0x10, 0, 0x0b, 0, 0, 0, 0x0b], 1);
        bad.Collect([0, 0x41, 20, 0x41, 0, 0x41, 4, 0x41, 0, 0x41, 12, 0x10, 0x80], 1);
        bad.Collect([0, 0x41, 20, 0x20, 0, 0x41, 0, 0x41, 4, 0x41, 0, 0x41, 12, 0x10, 0, 0x0b], 1);
        Require(bad.Resolve(0).Length == 0, "Immediate data, truncated instructions and variable IDs ignored");
        var helpers = new GuestPermissionCommands(["(i32, i32, i32, i32, i32) -> i32", "(i32) -> i32", "() -> i32"]);
        helpers.Collect([0, 0x20, 0, 0x41, 0, 0x41, 4, 0x41, 0, 0x41, 12, 0x10, 0, 0x0b], 1);
        helpers.Collect([0, 0x41, 20, 0x10, 1, 0x0b], 2);
        Require(helpers.Resolve(0).SequenceEqual([20]), "Constant ID through an unmodified helper argument");
        var roleProbe = probe.Inspection with { ConstantCommands = [2, 10, 40, 62, 112, 325, 327] };
        Require(GuestPermissionHints.Detect(info, roleProbe)?.Codes.SequenceEqual(["events.subscribe", "player.read",
            "entity.read", "player.write", "assets.read", "assets.write", "level.write", "save.write", "physics.write", "terrain.write"]) == true &&
            GuestPermissionHints.Detect(info with { Kind = "jetpack", Abi = "behavior.2" }, roleProbe)?.Codes
                .SequenceEqual(["events.subscribe", "equipment.write", "assets.read", "assets.write", "level.write", "save.write"]) == true &&
            GuestPermissionHints.Detect(info, roleProbe with { Imports = [new("sly", "sly_mod_command", "(i32) -> i32")] }) == null,
            "Prerequisites, role gates and exact signature");
        Require(GuestLibrary.CommandPermissions.All(Enumerable.Range(1, 335)
            .SelectMany(GuestPermissionCommands.Required).ToHashSet().Contains), "All 32 command permission names represented");

        CodeEditor.Text = starter + "\nSLY_EVENT(unsigned topic, unsigned, unsigned) {}\n";
        var custom = CreateRuntimeAssist();
        try { Require(!custom.Insert.IsEnabled, "An existing custom callback is never overwritten"); }
        finally { custom.Close(); }
        CodeEditor.Text = starter + "\n// SLY_EVENT example, no definition\n";
        var original = CodeEditor.Text;
        var originalManifest = project!.ReadText(GuestWorkspace.Manifest);
        foreach (string language in new[] { "en", "nl" })
        {
            Run("language-" + language);
            var assist = CreateRuntimeAssist();
            if (language == "en") { assist.Width = 680; assist.Height = 428; assist.FontSize = 15; }
            assist.Show();
            try
            {
                Require(assist.Insert.IsEnabled && assist.World.IsChecked == true &&
                    !assist.Snippet.Text.Contains("onEvent") && !assist.Grants.Text.Contains("events.subscribe"),
                    language + " automatic lifecycle requires no subscription");
                assist.Tick.IsChecked = true;
                assist.Trigger.SelectedIndex = 1;
                string pressed = language == "nl" ? " ingedrukt" : " pressed";
                Require(assist.Snippet.Text.Contains("sly::log(SLY_LOG_INFO, \"Cross" + pressed + "\");") &&
                    !assist.Snippet.Text.Contains("%{input:"), language + " plain button names in log messages");
                assist.Hud.IsChecked = true;
                Require(assist.Snippet.Text.Contains("sly::hud::message(\"%{input:Cross}" + pressed + "\");") &&
                    assist.FeedbackInfo.Text.Contains("%{input:"), language + " device-aware Cross HUD prompt and host hint");
                assist.Trigger.SelectedIndex = 5;
                Require(assist.Snippet.Text.Contains("sly::input::L1") &&
                    assist.Snippet.Text.Contains("%{input:L1}" + pressed) &&
                    !assist.Snippet.Text.Contains("%{input:Cross}"), language + " HUD token follows the selected button");
                assist.Trigger.SelectedIndex = 0;
                Require(!assist.Snippet.Text.Contains("%{input:") && !assist.Grants.Text.Contains("input.read"),
                    language + " periodic tick requires no input token or input grant");
                assist.Trigger.SelectedIndex = 1;
                await CapturePermissions(assist.Surface, output, "runtime-events-" + language);
                Require(assist.Choices.ScrollableWidth == 0 && assist.Insert.IsVisible &&
                    assist.HudLabel.ActualWidth + 18 <= assist.Hud.ActualWidth + 1 &&
                    assist.Insert.ActualWidth >= assist.Insert.DesiredSize.Width - assist.Insert.Margin.Left - 1 &&
                    assist.Snippet.ActualHeight > 45 && assist.Snippet.Text.Contains("sly::input::Cross") &&
                    assist.Snippet.Text.Contains("sly::hud::message") && !assist.Gadget.IsVisible && !assist.Vehicle.IsVisible,
                    language + " scrollable preview and controls fit");
                if (language == "nl") ApplyRuntimeAssist(assist);
                else Require(CodeEditor.Text == original, "Preview leaves current unsaved edits alone");
            }
            finally { assist.Close(); }
        }
        Require(CodeEditor.Text.Contains("SLY_EVENT(unsigned forgeTopic") && CodeEditor.Text.Contains("return show_message();") &&
            project.ReadText(GuestWorkspace.Manifest) == originalManifest, "One source-only insertion retains starter logic");
        int update = CodeEditor.Text.IndexOf("void sly_mod_update(", StringComparison.Ordinal);
        Require(update > 0 && !CodeEditor.Text[..update].Contains("onEvent") &&
            CodeEditor.Text[update..].Contains("if (!forgeTriedTick && seconds > 0.0f)") &&
            CodeEditor.Text[update..].Contains("forgeTriedTick = true;") &&
            CodeEditor.Text[update..].Contains("sly::guest::onEvent(sly::guest::Tick)") &&
            CodeEditor.Text[update..].Contains("SLY_LOG_WARNING"),
            "Source defers subscription until the first positive-time update and leaves init inert");
        CodeEditor.Undo();
        Require(CodeEditor.Text == original, "One undo removes include, subscription and handler");
        CodeEditor.Redo();
        var duplicate = CreateRuntimeAssist();
        try { Require(!duplicate.Insert.IsEnabled && !duplicate.Tick.IsEnabled, "Reopen blocks duplicate hooks"); }
        finally { duplicate.Close(); }
        var built = await BuildActiveGuest() ?? throw new InvalidOperationException(Status.Text);
        Require(built.Inspection.Exports.Any(item => item is { Name: "sly_mod_event", Signature: "(i32, i32, i32) -> void" }) &&
            built.Inspection.Exports.Any(item => item is { Name: "sly_mod_init", Signature: "() -> i32" }) &&
            built.Inspection.Exports.Any(item => item is { Name: "sly_mod_update", Signature: "(f32) -> void" }) &&
            permissionProposal?.Hints.Codes.SequenceEqual(["events.subscribe", "input.read"]) == true &&
            project.ReadText(GuestWorkspace.Manifest) == originalManifest,
            "Real linked Tick + input calls produce review only. Commands: " + string.Join(", ", built.Inspection.ConstantCommands));
        OpenText(GuestWorkspace.Manifest);
        var review = CreateGuestDependenciesEditor(originalManifest);
        review.Show();
        try
        {
            Require(review.SelectPermissions.IsVisible && review.Result == originalManifest &&
                review.CommandOptions["input.read"].IsChecked == false, "No silent permission selection");
            review.SelectPermissions.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
            await CapturePermissions(review.Surface, output, "runtime-events-review-nl");
            Require(review.CommandsTab.IsSelected && review.CommandOptions["events.subscribe"].IsChecked == true &&
                GuestLibrary.ReadPermissions(JsonNode.Parse(review.Result)!.AsObject())
                    .SequenceEqual(["runtime.basic", "hud.write", "input.read", "events.subscribe"]) &&
                CodeEditor.Text == originalManifest, "Explicit selection changes only the review dialog");
            ApplyGuestDependencies(originalManifest, review.Result);
        }
        finally { review.Close(); }
        CodeEditor.Undo();
        Require(CodeEditor.Text == originalManifest, "Manifest review can be undone separately");
        CodeEditor.Redo();
        var approved = await BuildActiveGuest() ?? throw new InvalidOperationException(Status.Text);
        Require(approved.RequiresLibrary && permissionProposal == null && !GuestLibrary.InspectBuild(approved).Enabled,
            "Reviewed rebuild still requires player activation");
        foreach (var sample in new[] { new BundledSample("jetpack", "Survey Jetpack", "PAL"),
                                      new BundledSample("canal-coupe", "Canal Coupe", "PAL") })
        {
            if (!File.Exists(sample.Source)) { checks.Add("SKIP Missing sample " + sample.Title); continue; }
            Open(sample.CopyTo(root));
            bool ability = sample.Kind == "jetpack";
            var editor = CreateRuntimeAssist();
            try
            {
                (ability ? editor.Gadget : editor.Vehicle).IsChecked = true;
                Require(editor.Hud.Visibility == Visibility.Collapsed &&
                    (ability ? editor.Vehicle : editor.Gadget).Visibility == Visibility.Collapsed, "Role filter " + sample.Title);
                ApplyRuntimeAssist(editor);
            }
            finally { editor.Close(); }
            var roleBuild = await BuildActiveGuest() ?? throw new InvalidOperationException(Status.Text);
            Require(permissionProposal?.Hints.Codes.SequenceEqual(["events.subscribe", ability ? "equipment.write" : "vehicle.read"]) == true,
                sample.Title + " callback and role-appropriate review. Commands: " + string.Join(", ", roleBuild.Inspection.ConstantCommands));
        }
        File.WriteAllLines(Path.Combine(output, "runtime-v1-pass.txt"), checks);
    }
}
