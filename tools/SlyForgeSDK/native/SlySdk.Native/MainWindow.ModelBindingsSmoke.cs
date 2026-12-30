using System.IO;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Threading;

namespace SlySdk.Native;

public partial class MainWindow
{
    private async Task SmokeModelBindings(string output)
    {
        Run("language-en");
        var starter = GuestWorkspace.CreateStarter("Harbor");
        const string model = "assets/models/harbor_door.glb";
        var door = BeginnerHarborDoor() with
        {
            PreservePartPivots = true,
            AttachmentPoints = [new("Door hinge", ModelBuilderAttachmentKind.Hinge, new(-.46, 0, 0), new(0, 0, 0))]
        };
        starter.Entries[model] = door.BuildGlb();
        var folder = Path.GetFullPath(Path.Combine(output, "Harbor"));
        var file = GuestWorkspace.CreateRecovered(starter, Path.Combine(folder, "Harbor.slyn"));
        Open(file);
        await Dispatcher.Yield(DispatcherPriority.ApplicationIdle);
        if (!CanGenerateModelBindings || !ModelBindingsMenu.IsEnabled || sourcePath != ModelBindings.Main)
            throw new InvalidOperationException("Model generation menu or mod sources unavailable.");
        var main = CodeEditor.Text + "\n// Handwritten mod code\n";
        CodeEditor.AppendText(main[CodeEditor.Text.Length..]);
        var bindings = await Generate(null);
        var saved = ProjectArchive.Load(file);
        var line = main.IndexOf('\n');
        var newline = line > 0 && main[line - 1] == '\r' ? "\r\n" : "\n";
        if (bindings.Attachments != 1 || !bindings.Header.Contains("attachment_door_hinge"))
            throw new InvalidOperationException($"Missing door hinge. Found {bindings.Attachments} attachments.");
        if (saved.ReadText(ModelBindings.Main) != bindings.Include + newline + main)
            throw new InvalidOperationException("The generated include or original main.cpp bytes differ.");
        if (saved.ReadText(bindings.PathInProject) != bindings.Header ||
            File.ReadAllText(Path.Combine(folder, bindings.PathInProject)) != bindings.Header)
            throw new InvalidOperationException("Stored or loose GLB header differs from the generated header.");
        if (sourcePath != bindings.PathInProject || CodeEditor.Text != bindings.Header || !VisibleScriptFiles().Contains(bindings.PathInProject))
            throw new InvalidOperationException($"Missing GLB header in editor. Current {sourcePath}, length {CodeEditor.Text.Length}, expected {bindings.Header.Length}.");
        await Capture(Path.Combine(output, "model-header.png"));
        Open(file);
        SaveModelBindings(bindings, true);
        if (project!.ReadText(ModelBindings.Main) != saved.ReadText(ModelBindings.Main))
            throw new InvalidOperationException("Duplicate include after regeneration.");
        var args = Environment.GetCommandLineArgs();
        int at = Array.IndexOf(args, "--model-glb");
        if (at >= 0)
        {
            var external = await Generate(args[at + 1]);
            if (ProjectArchive.Load(file).ReadText(external.PathInProject) != external.Header)
                throw new InvalidOperationException("External GLB bindings missing.");
        }
        OpenText(ModelBindings.Main);
        var expression = bindings.Scope + "::attachment_door_hinge.node.model_pivot";
        CodeEditor.AppendText($"\nstatic_assert({expression}.x < 0.f);\n");
        var build = await BuildActiveGuest() ?? throw new InvalidOperationException("Model header guest build failed.");
        var clangd = CppLanguageServer.Find(Environment.GetEnvironmentVariable("SLYFORGE_SMOKE_CLANGD"));
        if (clangd != null)
        {
            using var timeout = new CancellationTokenSource(TimeSpan.FromSeconds(30));
            using var server = await CppLanguageServer.StartAsync(clangd, timeout.Token);
            var prompt = "void check() { " + bindings.Scope + "::";
            var files = new Dictionary<string, string>
            {
                [ModelBindings.Main] = bindings.Include + "\n" + prompt + " }",
                [bindings.PathInProject] = project.ReadText(bindings.PathInProject)
            };
            await server.SyncAsync(files, ModelBindings.Main, timeout.Token);
            var result = await server.QueryAsync("textDocument/completion", ModelBindings.Main, 1, prompt.Length, timeout.Token);
            File.WriteAllText(Path.Combine(output, "model-completions.json"), result.ToString());
            if (!result.ToString().Contains("attachment_door_hinge")) throw new InvalidOperationException("Missing model completion.");
        }
        File.WriteAllText(Path.Combine(output, "model-bindings-pass.txt"),
            $"PASS · {bindings.Nodes} nodes · {bindings.Attachments} attachment · {expression} · {build.Sha256} · clangd {clangd ?? "not installed"}");

        async Task<ModelBindings> Generate(string? external)
        {
            var dispatch = Dispatcher.InvokeAsync(async () =>
            {
                var dialog = OwnedWindows.OfType<ModelBindingsDialog>().Single();
                try
                {
                    if (external != null) dialog.SelectExternal(external);
                    using var timeout = new CancellationTokenSource(TimeSpan.FromSeconds(30));
                    while (!dialog.Generate.IsEnabled && dialog.Error.Text == "") await Task.Delay(25, timeout.Token);
                    if (dialog.Error.Text != "") throw new InvalidOperationException(dialog.Error.Text);
                    await CapturePermissions(dialog.Surface, output, external == null ? "model-dialog" : "model-external");
                    var generated = dialog.Result();
                    dialog.Generate.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
                    if (dialog.Error.Text != "") throw new InvalidOperationException(dialog.Error.Text);
                    return generated;
                }
                finally { if (dialog.IsVisible) dialog.Close(); }
            }, DispatcherPriority.ApplicationIdle);
            OpenModelBindings();
            return await dispatch.Task.Unwrap();
        }
    }
}
