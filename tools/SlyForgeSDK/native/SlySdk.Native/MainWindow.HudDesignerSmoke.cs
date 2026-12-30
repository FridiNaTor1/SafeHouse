using System.IO;
using System.Text.Json;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Threading;

namespace SlySdk.Native;

public partial class MainWindow
{
    private async Task SmokeHudDesigner(string output)
    {
        Run("language-en");
        var folder = Path.GetFullPath(Path.Combine(output, "MissionControl"));
        var file = CreateHudProject(Path.Combine(folder, "MissionControl.slyn"), "Studio");
        Open(file);
        await Dispatcher.Yield(DispatcherPriority.ApplicationIdle);
        Require(HasHudDesign && !platformDeveloperMode && HudDesignerMenu.IsEnabled && HudDesignerButton.IsVisible
            && sourcePath == HudLayout.MainPath && !CodeEditor.IsReadOnly, "Editable C++ template");
        var original = HudLayout.Read(project!)!;
        var compact = new HudDesignerWindow(original,true) { Owner=this,Width=780,Height=500,ShowActivated=false };
        try
        {
            compact.Show();
            await Dispatcher.Yield(DispatcherPriority.ApplicationIdle);
            await CheckInputPicker(compact,true);
        }
        finally
        {
            DiscardSmoke(compact);
        }
        var main = CodeEditor.Text + "\n// User code survives design changes.\n";
        CodeEditor.AppendText(main[CodeEditor.Text.Length..]);
        OpenText(HudLayout.ScriptPath);
        const string noAction = "(void)event;";
        Require(CodeEditor.Text.Contains("void hud::on_apply(hud::Event& event)") &&
            !CodeEditor.Text.Contains("event.close = true;"), "Qualified callback leaves the menu open");
        var previous = CodeEditor.Text.Replace(noAction, "event.close = false; // keep editing");
        CodeEditor.Document.Replace(0, CodeEditor.Document.TextLength, previous);
        Require(previous.Contains("keep editing"), "Editable default callback");
        var eventsBuffer = CodeEditor.Document;

        // Open the real modal through the toolbar so selection, saving and returning to code all run.
        var dialogTest = Dispatcher.InvokeAsync(async () =>
        {
            var window = OwnedWindows.OfType<HudDesignerWindow>().Single();
            try
            {
                await CapturePermissions(window.Surface, output, "hud-designer");
                await CheckInputPicker(window,false);
                window.SmokeAddAndEdit();
                return window.ScriptItemId;
            }
            finally
            {
                if (window.IsVisible) DiscardSmoke(window);
            }
        }, DispatcherPriority.ApplicationIdle);
        HudDesignerButton.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
        string id = await dialogTest.Task.Unwrap() ?? throw new InvalidOperationException("No script event selected.");
        var design = HudLayout.Read(project!)!;
        string events = CodeEditor.Text;
        Require(design.Items.Single(item => item.Id == "caption").Text == "Press %{input:Cross} to continue"
            && project!.ReadText(HudLayout.HeaderPath).Contains("\"Press %{input:Cross} to continue\""),
            "Dynamic button preserved in the saved layout and generated C++");
        Require(design.Items.Count == original.Items.Count + 1 && design.Items.Any(i => i.Id == id && i.HasScript && i.Action == HudAction.Next),
            "Button and script link saved");
        Require(sourcePath == HudLayout.ScriptPath && !CodeEditor.IsReadOnly && CodeEditor.Document == eventsBuffer
            && events.StartsWith(previous, StringComparison.Ordinal)
            && events.Contains($"void hud::{HudLayout.ScriptName(id)}(hud::Event& event)")
            && CodeEditor.CaretOffset == events.IndexOf(HudLayout.ScriptName(id) + "(", previous.Length, StringComparison.Ordinal),
            "Existing editor, preserved edits and correct function");
        Require(File.ReadAllText(Path.Combine(folder, HudLayout.MainPath)) == main
            && File.ReadAllText(Path.Combine(folder, HudLayout.ScriptPath)) == events && !modified, "Saved loose files");
        await Capture(Path.Combine(output, "hud-event.png"));
        // This demo intentionally closes on Next. Exercise an author's edit rather
        // than making every new handler dismiss the menu.
        int body = events.IndexOf(noAction, previous.Length, StringComparison.Ordinal);
        Require(body >= 0, "New callback has no automatic close");
        CodeEditor.Document.Replace(body, noAction.Length, "event.close = true;");
        SaveHudDesign(design, id);
        events = CodeEditor.Text;
        Require(File.ReadAllText(Path.Combine(folder, HudLayout.ScriptPath)) == events && !modified,
            "Explicit Next action saved before playtest");
        var stored = ProjectArchive.Load(file);
        Require(stored.ReadText(HudLayout.MainPath) == main && stored.ReadText(HudLayout.ScriptPath) == events
            && HudLayout.Read(stored)?.Items.Count == design.Items.Count, "Portable snapshot");
        Open(file);
        Require(HudLayout.Read(project!)!.Generate(project!).Count == 0, "Round-trip without duplicate handlers");

        var passive = design.Clone();
        passive.Interactive = false;
        foreach (var item in passive.Items) item.HasScript = false;
        SaveHudDesign(passive, null);
        var passiveBuild = await BuildActiveGuest();
        Require(passiveBuild is { UiDraw:true, UiInput:false }
            && File.ReadAllText(Path.Combine(folder, HudLayout.ScriptPath)) == events, "Passive build retains detached scripts");
        SaveHudDesign(design, id);
        Open(file);
        var build = await BuildActiveGuest() ?? throw new InvalidOperationException("HUD Designer build failed.");
        var info = await Task.Run(() => GuestLibrary.InspectBuild(build));
        Require(info.UiDraw && info.UiInput && info.IndependentUi && project!.ReadText(HudLayout.ScriptPath) == events,
            "Interactive mod builds and reuses handlers");

        var changed = project!.Snapshot();
        changed.SetText(HudLayout.HeaderPath, changed.ReadText(HudLayout.HeaderPath) + "// manual edit\n");
        var blocked = false;
        try { design.Generate(changed); }
        catch (InvalidDataException) { blocked = true; }
        Require(blocked, "Edited generated header protected");
        File.WriteAllText(Path.Combine(output, "hud-designer-pass.json"), JsonSerializer.Serialize(new
        {
            file, build.Package, build.Sha256, info.Permissions, info.IndependentUi,
            items = design.Items.Count, handler = HudLayout.ScriptName(id), passive = passiveBuild!.Sha256
        }, new JsonSerializerOptions { WriteIndented = true }));

        static void DiscardSmoke(HudDesignerWindow window)
        {
            window.Stage.Focus();
            while (window.Undo.IsEnabled) window.Undo.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
            window.Close();
        }

        async Task CheckInputPicker(HudDesignerWindow window,bool nl)
        {
            window.Layers.SelectedItem = window.Layers.Items.OfType<ListBoxItem>().Single(row => row.Tag is HudItem { Id: "caption" });
            Require(window.InputChoice.Items.Count == 16 && HudLayout.PreviewLabel("%{input:Unknown}") == "%{input:Unknown}",
                "Picker choices and unknown names");
            foreach (var name in window.InputChoice.Items.OfType<string>())
                Require(HudLayout.PreviewLabel($"A %{{input:{name}}} B") == $"A [{name}] B", "Preview " + name);
            window.LabelText.Focus();
            window.LabelText.Text = new string('x',HudLayout.MaxLabelCharacters);
            window.LabelText.Select(0,0);
            Require(!window.InsertInput.IsEnabled,"No truncated token");
            window.LabelText.SelectAll();
            Require(window.InsertInput.IsEnabled,"Selected text frees room");
            string prefix = nl ? "Druk op " : "Press ";
            string suffix = nl ? " om door te gaan" : " to continue";
            string button = nl ? "Triangle" : "Cross";
            window.LabelText.Text = prefix + "?" + suffix;
            window.LabelText.Select(prefix.Length,1);
            window.InputChoice.Focus();
            window.InputChoice.SelectedItem = button;
            window.InsertInput.Focus();
            window.InsertInput.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
            string expected = prefix + HudLayout.InputToken(button) + suffix;
            Require(window.LabelText.Text == expected && window.LabelText.CaretIndex == expected.Length-suffix.Length,
                "Insert at a selection and restore the caret");
            window.Undo.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
            Require(window.LabelText.Text == "Energy","Undo label token");
            window.Redo.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
            Require(window.LabelText.Text == expected && window.Stage.Children.OfType<Border>().Any(b =>
                b.Child is Viewbox { Child: TextBlock text } && text.Text == prefix + "[" + button + "]" + suffix),
                "Redo restores readable preview");
            await CapturePermissions(window.Surface,output,nl ? "hud-input-nl-compact" : "hud-input-en");
            Require(window.InputChoice.ActualWidth >= 82 && window.InsertInput.IsVisible &&
                window.InsertInput.ActualWidth + 1 >= window.InsertInput.DesiredSize.Width - window.InsertInput.Margin.Left,
                "Compact token controls fit");
        }

        static void Require(bool ok, string step)
        {
            if (!ok) throw new InvalidOperationException("HUD Designer failed. " + step);
        }
    }
}
