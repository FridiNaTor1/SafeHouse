using System.IO;
using System.Text.Json.Nodes;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Threading;

namespace SlySdk.Native;

public partial class MainWindow
{
    private async Task SmokePermissionHints(string output)
    {
        var checks = new List<string>();
        string Details() => Status.ToolTip as string ?? Status.Text;
        void Require(bool ok, string step)
        {
            if (!ok) throw new InvalidOperationException(step + "\n" + Status.Text);
            checks.Add("PASS " + step);
        }

        var root = Path.GetFullPath(Path.Combine(output, Guid.NewGuid().ToString("N")));
        var file = GuestWorkspace.Create(Path.Combine(root, "HintTest.slyn"));
        var manifest = Path.Combine(root, GuestWorkspace.Manifest);
        var source = Path.Combine(root, GuestWorkspace.CppMain);
        var original = File.ReadAllText(manifest);
        Run("language-en");
        Open(file);
        CodeEditor.Text = """
            #include <sly/sdk.h>
            int sly_mod_init() { return SLY_OK; }
            void sly_mod_update(float) {
                sly_handle_t actor{};
                sly_player_get_entity(&actor);
                sly_mod_command(0, nullptr, 0, nullptr, 0);
                if (false) sly_camera_acquire(&actor);
                // sly_camera_get_state is only a comment.
            }
            void sly_mod_shutdown() {}
            """;
        var first = await BuildActiveGuest() ?? throw new InvalidOperationException(Status.Text);
        Require(lastValidationPassed == true && permissionProposal?.Hints.Codes.SequenceEqual(["player.read"]) == true &&
            Details().Contains("Build → Permissions and mods") && Details().Contains("sly_player_get_entity") &&
            first.Inspection.Imports.Any(i => i.Name == "sly_mod_command"), "Runtime-only warning, no command or dead-code guesses");
        var info = await Task.Run(() => GuestLibrary.InspectBuild(first));
        Require(!info.Enabled && info.Permissions.SequenceEqual(["runtime.basic", "hud.write"]), "Warning leaves the package unchanged");
        var probe = first.Inspection with { Imports = [
            new("other", "sly_camera_get_state", "(i32) -> i32"), new("sly", "sly_camera_get_state", "(i64) -> i32"),
            new("sly", "sly_mod_call", "(i32, i32, i32, i32, i32) -> i32"),
            new("sly", "sly_ui_input", "(i32, i32) -> i32"), new("sly", "sly_gadget_get_state", "(i32, i32) -> i32"),
            new("sly", "sly_camera_acquire", "(i32) -> i32"), new("sly", "sly_camera_release", "(i64) -> i32")
        ] };
        Require(GuestPermissionHints.Detect(info, probe)?.Codes.SequenceEqual(["gadget.read", "camera.write", "ui.draw", "ui.input"]) == true &&
            GuestPermissionHints.Detect(info with { Kind = "jetpack", Abi = "behavior.2" }, probe)?.Codes.SequenceEqual(["camera.write"]) == true,
            "Exact module, signature, role, UI prerequisite and independent camera write");

        CodeEditor.Text = CodeEditor.Text.Replace("// sly_camera_get_state is only a comment.",
            "sly::camera::View view{}; sly::camera::state(view);");
        Require(!HasSuggestion() && ExplorerReview.Visibility == Visibility.Collapsed, "Pending source edit invalidates the previous suggestion");
        Require(await BuildActiveGuest() == null && lastValidationPassed == false &&
            Details().Contains("Build → Permissions and mods") && Details().Contains("sly_camera_get_state → camera.read") &&
            permissionProposal?.Hints.Codes.SequenceEqual(["player.read", "camera.read"]) == true &&
            GuestWorkspace.Hash(File.ReadAllBytes(first.Package)) == first.Sha256, "Camera rejection explains the fix and preserves prior output");
        Require(ExplorerReview.Visibility == Visibility.Visible && ExplorerReviewLabel.Text.Contains("(2)") &&
            ExplorerReview.ToolTip.ToString()!.Contains("camera.read"), "Explorer links to the two missing permissions");
        File.WriteAllText(Path.Combine(output, "permission-error-en.txt"), Details());
        Require(!Status.Text.Contains('\n') && Status.Text.Contains("Review permissions") && Status.Text.Contains("camera.read") &&
            Details().Contains("player.read") && Details().Contains("sly-validate"), "Single line summary keeps full build diagnostic");
        await Preview("en");
        Open(file);
        Require(!HasSuggestion(), "Reopening starts a new session without old suggestions");
        Run("language-nl");
        Require(await BuildActiveGuest() == null && Details().Contains("Build → Rechten en mods") &&
            Details().Contains("sly_camera_get_state → camera.read"), "Dutch build error shows the exact permission and menu path");
        File.WriteAllText(Path.Combine(output, "permission-error-nl.txt"), Details());
        await Preview("nl");
        OpenText(GuestWorkspace.Manifest);
        var apply = Dispatcher.InvokeAsync(() =>
        {
            var dialog = OwnedWindows.OfType<GuestDependenciesWindow>().Single(w => w.IsVisible);
            try
            {
                dialog.SelectPermissions.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
                dialog.Apply.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
            }
            finally { if (dialog.IsVisible) dialog.Close(); }
        }, DispatcherPriority.ApplicationIdle);
        Require(ExplorerReview.IsVisible, "Dutch project offers a direct review");
        ExplorerReview.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
        await apply.Task;
        string[] expected = ["runtime.basic", "hud.write", "player.read", "camera.read"];
        Require(GuestLibrary.ReadPermissions(JsonNode.Parse(CodeEditor.Text)!.AsObject()).SequenceEqual(expected) &&
            File.ReadAllText(manifest) == original && !HasSuggestion(), "Apply changes the editable manifest only");
        Require(ExplorerReview.Visibility == Visibility.Collapsed, "Applying the reviewed permissions removes the action");
        CodeEditor.Undo();
        Require(CodeEditor.Text == original, "One undo removes the selection");
        CodeEditor.Redo();
        var rebuilt = await BuildActiveGuest() ?? throw new InvalidOperationException(Status.Text);
        var package = await Task.Run(() => GuestLibrary.InspectBuild(rebuilt));
        Require(!package.Enabled && package.Permissions.SequenceEqual(expected) && permissionProposal == null &&
            rebuilt.RequiresLibrary, "Rebuild validates, clears hints and still requires separate approval");
        File.WriteAllLines(Path.Combine(output, "permission-hints-pass.txt"), checks);

        bool HasSuggestion()
        {
            var editor = CreateGuestDependenciesEditor(project!.ReadText(GuestWorkspace.Manifest));
            try { return editor.PermissionNotice.Visibility == Visibility.Visible; }
            finally { editor.Close(); }
        }

        async Task Preview(string language)
        {
            var editor = CreateGuestDependenciesEditor(original);
            if (language == "nl") { editor.Width = 650; editor.Height = 395; editor.FontSize = 15; }
            editor.Show();
            try
            {
                await CapturePermissions(editor.Surface, output, "permission-hints-" + language);
                Require(editor.SelectPermissions.IsVisible && editor.SelectPermissions.ActualWidth > 40 &&
                    editor.Scroll.ScrollableWidth == 0 && editor.SuggestedRights.Text.Contains("camera.read") &&
                    editor.CameraRead.IsChecked == false && editor.Result == original, language + " suggestion is visible and opt-in");
                editor.SelectPermissions.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
                Require(editor.CameraRead.IsChecked == true && editor.PlayerRead.IsChecked == true && editor.CameraWrite.IsChecked == false &&
                    editor.Apply.IsEnabled && editor.Result != original && project!.ReadText(GuestWorkspace.Manifest) == original &&
                    File.ReadAllText(manifest) == original, language + " selection changes the dialog only");
                await CapturePermissions(editor.Surface, output, "permission-selected-" + language);
                if (language == "nl")
                {
                    var saved = File.ReadAllBytes(source);
                    try
                    {
                        File.AppendAllText(source, "\n// external edit");
                        editor.Apply.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
                        Require(!editor.Apply.IsEnabled && !HasSuggestion(), "External edit blocks stale Apply and subsequent suggestions");
                    }
                    finally { File.WriteAllBytes(source, saved); }
                }
            }
            finally { editor.Close(); }
        }
    }
}
