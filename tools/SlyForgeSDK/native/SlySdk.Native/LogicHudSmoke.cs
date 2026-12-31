using System.IO;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Controls.Primitives;
using System.Windows.Threading;

namespace SlySdk.Native;

internal static class LogicHudSmoke
{
    internal static async Task Verify(DirectoryInfo root, Action<bool, string> check, Action<string> report,
        CancellationToken token)
    {
        var layout = LogicHud.Starter();
        layout.Items.Add(new() { Id = "action", Kind = HudKind.Button, X = 32, Y = 164, Width = 36, Height = 20, Action = HudAction.Next });
        layout.Items.Add(new() { Id = "plain", Kind = HudKind.Bar, X = 32, Y = 192, Height = 6, Value = 23 });
        layout.Items.Add(new() { Id = "literal", Kind = HudKind.Label, X = 76, Y = 164, Width = 288, Height = 16, Text = "\"); unsafe_call(); // %{input:Cross}" });
        string json = LogicHud.Encode(layout, false)!;
        var doc = new LogicDocument { Hud = json };
        var bare = LogicSource.Project(doc, true);
        string source = bare.ReadText(GuestWorkspace.CppMain);
        check(LogicSource.Permissions(doc).SequenceEqual(new[] { "runtime.basic", "hud.write", "ui.draw" }) &&
            source.Contains("drawLogicHud();") && source.Contains("const float raw = 0.f;") &&
            source.Contains("slyforge::ui::Next") && !source.Contains("unsafe_call") && source.Contains(@"\x22\x29\x3B"),
            "HUD without objects, inputs or script interpolation");
        void Invalid(string data, string label)
        {
            var bad = doc.Clone();
            bad.Hud = data;
            check(bad.Validate(false).Length != 0 && bad.Validate(true).Length != 0, "HUD rejects " + label);
        }
        Invalid("{\"Name\":\"alias\"," + json[1..], "duplicate fields");
        Invalid("{\"Code\":\"run\"," + json[1..], "unknown fields");
        Invalid(json.Replace("\"Interactive\":false", "\"Interactive\":true"), "modal input");
        Invalid(json.Replace("\"HasScript\":false", "\"HasScript\":true"), "script bindings");
        Invalid(json.Replace("Score  {score}", new string('A', 38) + "{score}"), "overflow after substitution");
        Invalid(json.Replace("\"Width\":208", "\"Width\":641"), "out-of-bounds item");
        Invalid(new string(' ', 25000) + json, "oversized nested document");
        doc.Nodes = [new() { Id = "start", Kind = LogicKind.Start },
            new() { Id = "points", Kind = LogicKind.SetVariable, Text = "score", Value = 37 }];
        doc.Wires = [new("start", "next", "points", "in")];
        var path = Path.Combine(root.FullName, "score.slyn");
        LogicProject.Save(path, doc, true);
        var reopened = LogicProject.Read(path, false);
        check(reopened.CanReplace && reopened.Document.Clone().Hud == json &&
            reopened.Archive.ReadText(GuestWorkspace.CppMain).Contains("const float raw = s.vars["),
            "HUD and graph binding survive clone, save and cross-language reopen");
        var build = await LogicProject.Build(root, reopened.Document, false, report, token);
        var info = GuestLibrary.InspectBuild(build);
        check(info.UiDraw && !info.UiInput && info.IndependentUi && !info.Enabled,
            "HUD module imports sly_ui_submit without taking input or the shared message slot");
        report(build.Sha256);
    }
}

internal partial class LogicStudioWindow
{
    // Called with a fresh project. Exercise the toolbar entry and both undo stacks.
    internal void CheckLogicHud(Button tool, Action<bool, string> check, Action<Window, string> capture)
    {
        var original = Document.Clone();
        static void Click(ButtonBase button)
        {
            if (!button.IsEnabled) throw new InvalidOperationException("Disabled HUD control " + button.Name);
            button.RaiseEvent(new RoutedEventArgs(ButtonBase.ClickEvent));
        }
        void Open(Action<HudDesignerWindow> test)
        {
            var pending = Dispatcher.InvokeAsync(() =>
            {
                var dialog = OwnedWindows.OfType<HudDesignerWindow>().Single();
                try
                {
                    if (nl) { dialog.Width = 780; dialog.Height = 500; }
                    dialog.UpdateLayout();
                    test(dialog);
                }
                finally
                {
                    if (dialog.IsVisible)
                    {
                        dialog.Stage.Focus();
                        while (dialog.Undo.IsEnabled) Click(dialog.Undo);
                        dialog.Close();
                    }
                }
            }, DispatcherPriority.ApplicationIdle);
            Click(tool);
            if (!pending.Task.IsCompleted) pending.Abort();
            pending.Task.GetAwaiter().GetResult();
        }
        try
        {
            Click(Advanced);
            Open(dialog =>
            {
                check(!dialog.Interactive.IsVisible && !dialog.Script.IsVisible && dialog.ScoreLink?.IsChecked == true,
                    "HUD opens on the score bar without C++ commands");
                dialog.Progress.Value = 37;
                check(!dialog.Undo.IsEnabled && dialog.Stage.Children.OfType<Border>().Any(b =>
                    b.Child is Viewbox { Child: TextBlock { Text: "Score  37" } }), "HUD preview follows score without editing the graph");
                dialog.Progress.BringIntoView();
                capture(dialog, "meter");
                var binding = dialog.ScoreLink!;
                binding.IsChecked = false;
                Click(binding);
                check(dialog.Layout.Items.Single(i => i.Id == "meter").Text == "", "HUD bar can use static fill");
                Click(dialog.Undo);
                check(binding.IsChecked == true, "HUD undo restores the score binding");
                dialog.Layers.SelectedItem = dialog.Layers.Items.OfType<ListBoxItem>().Single(i => i.Tag is HudItem { Id: "points" });
                dialog.LabelText.Text = "Points ";
                dialog.LabelText.Select(7, 0);
                Click(dialog.InsertInput);
                dialog.InsertInput.BringIntoView();
                dialog.UpdateLayout();
                check(dialog.LabelText.Text == "Points {score}" && dialog.InputChoice.ActualWidth >= 72,
                    "HUD insert at caret and compact picker");
                capture(dialog, "label");
                Click(dialog.Save);
            });
            string? snapshot = Document.Hud;
            check(snapshot != null && LogicHud.Read(snapshot, nl).Items.Any(i => i.Text == "Points {score}"),
                "HUD edits applied to the open graph");
            Click(Undo);
            check(Document.Hud == null && !Dirty, "one graph undo removes the HUD");
            Click(Redo);
            check(Document.Hud == snapshot, "graph redo restores the entire HUD");
            Open(dialog =>
            {
                dialog.Progress.Value = 80;
                Click(dialog.Cancel);
            });
            check(Document.Hud == snapshot && !Redo.IsEnabled, "closing a preview leaves the HUD and history untouched");
            Open(dialog =>
            {
                while (dialog.Layout.Items.Count != 0) Click(dialog.Delete);
                Click(dialog.Save);
            });
            check(Document.Hud == null && !LogicSource.Permissions(Document).Contains("ui.draw"),
                "empty layout removes HUD and its grant");
            Click(Undo);
            check(Document.Hud == snapshot, "HUD removal is undoable");
        }
        finally
        {
            Click(Basic);
            Reset(original, CurrentFile);
        }
    }
}
