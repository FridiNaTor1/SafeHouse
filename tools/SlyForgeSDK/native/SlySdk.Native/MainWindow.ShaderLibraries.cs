using Microsoft.Win32;
using System.IO;
using System.Text;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Threading;

namespace SlySdk.Native;

public partial class MainWindow
{
    private bool HasShaderLibraries()
    {
        if (!HasPipeline(project)) return false;
        try { return GuestShaderPipeline.Parse(project!.ReadText(GuestShaders.Pipeline)).ContainsKey("libraries"); }
        catch (InvalidDataException) { return false; }
    }

    private void EditShaderLibraries(object sender, RoutedEventArgs e) => Try(() => OpenShaderLibraries());

    private void OpenShaderLibraries(string? key = null, int line = 1, int column = 1,
        Action<ShaderLibraryEditor>? probe = null)
    {
        if (probe != null && !IsSmokeTest()) throw new InvalidOperationException();
        if (!ShaderEditing || !HasPipeline(project) || project is not { } p || shaderCheck != null) return;
        var baseline = CaptureProject();
        bool copyRequired = !GuestShaderPipeline.Parse(p.ReadText(GuestShaders.Pipeline)).ContainsKey("libraries");
        if (key != null && !GuestShaderPipeline.Libraries(GuestShaderPipeline.Parse(p.ReadText(GuestShaders.Pipeline))).ContainsKey(key))
        {
            OpenText(GuestShaders.Pipeline);
            RevealShaderCode();
            return;
        }
        string? copy = null;
        var dialog = new ShaderLibraryEditor(p, glslHighlighting, settings.Language != "en", key, line, column)
        {
            Owner = this, FontSize = FontSize, SmokeProbe = probe != null, ApplyEdits = (owner, edits) =>
            {
                if (project != p || !ShaderEditing || !SameWorkingCopy(baseline, CaptureProject()))
                    throw new InvalidOperationException(T("Het project is gewijzigd. Open de bibliotheek opnieuw.",
                        "The project changed. Open the library again."));
                if (!copyRequired)
                {
                    ChangeShader(edits);
                    return true;
                }
                string folder = SafeName(p.Name) + "-libraries";
                var picker = new OpenFolderDialog { Title = T($"Waar mag SlyForge de map {folder} maken?",
                    $"Where should SlyForge create the {folder} folder?") };
                PortableProjects.Configure(picker);
                if (picker.ShowDialog(owner) != true) return false;
                string path = Path.GetFullPath(Path.Combine(picker.FolderName, folder));
                if (guestWorkspace != null && path.StartsWith(Path.TrimEndingDirectorySeparator(guestWorkspace.Root)
                    + Path.DirectorySeparatorChar, StringComparison.OrdinalIgnoreCase))
                    throw new IOException(T("Kies een map buiten het bronproject.", "Choose a folder outside the source project."));
                var target = baseline.Snapshot();
                foreach (var (name, body) in edits)
                {
                    if (!GuestShaders.Source(name) || !target.Entries.TryGetValue(name, out var raw))
                        throw new InvalidDataException("Unknown shader source.");
                    target.SetText(name, raw.AsSpan().StartsWith(Encoding.UTF8.Preamble) ? "\uFEFF" + body : body);
                }
                _ = GuestShaders.DraftSectionBytes(target);
                copy = GuestWorkspace.CreateRecovered(target, Path.Combine(path, folder + ".slyn"));
                return true;
            }
        };
        Exception? failure = null;
        if (probe != null)
            dialog.Loaded += (_, _) => Dispatcher.InvokeAsync(() =>
            {
                try { probe(dialog); }
                catch (Exception issue) { failure = issue; }
                finally { if (dialog.IsVisible) dialog.Close(); }
            }, DispatcherPriority.ApplicationIdle);
        bool applied = dialog.ShowDialog() == true;
        if (failure != null) throw new InvalidDataException("Shader library probe failed.", failure);
        if (!applied || copy == null) return;
        Log(T("Projectkopie gemaakt · ", "Project copy created · ") + copy);
        if (!ConfirmClose()) return;
        Open(copy);
        OpenText(GuestShaders.Fragment);
        RevealShaderCode();
    }

    private void SmokeShaderLibraryEditor(ProjectArchive source, string output)
    {
        if (!IsSmokeTest()) throw new InvalidOperationException();
        var diagnostic = ShaderLocations.Matches("lib/a.glsl:3:12: Unknown function.\n" +
            "src/post.frag:7: Related source\nlib/a.glsl:3:12");
        if (diagnostic.Count != 3 || diagnostic[0].Groups[1].Value != "lib/a.glsl" ||
            diagnostic[0].Groups[2].Value != "3" || diagnostic[0].Groups[3].Value != "12" ||
            diagnostic[1].Groups[1].Value != "post.frag" || diagnostic[1].Groups[3].Success ||
            diagnostic[2].Groups[3].Value != "12" || ShaderLocations.IsMatch("lib/../a.glsl:3:12"))
            throw new InvalidDataException("A mixed library diagnostic was mapped incorrectly.");
        var preview = source.Snapshot();
        preview.SetText(GuestShaders.Pipeline, GuestShaderPipeline.Defaults);
        var library = new ShaderLibraryDraft(preview);
        library.Enable();
        library.Add("lib/a.glsl");
        library.Add("lib/aa.glsl");
        library.Replace("lib/a.glsl", "// Header\n// Line 2\nvec3 local(vec3 c) { return c; }\n");
        preview.SetText(GuestShaders.Pipeline, library.Encode());
        var location = diagnostic[0].Groups;
        var jump = new ShaderLibraryEditor(preview, glslHighlighting, false, location[1].Value,
            int.Parse(location[2].Value), int.Parse(location[3].Value)) { Owner = this, SmokeProbe = true };
        bool landed = false;
        jump.Loaded += (_, _) => Dispatcher.InvokeAsync(() =>
        {
            landed = Equals(jump.Libraries.SelectedItem, "lib/a.glsl") && jump.Source.TextArea.Caret.Line == 3 &&
                jump.Source.TextArea.Caret.Column == 12 && !jump.Apply.IsEnabled;
            jump.Close();
        }, DispatcherPriority.ApplicationIdle);
        jump.ShowDialog();
        if (!landed) throw new InvalidDataException("Library diagnostics opened the wrong source or character.");
        foreach (bool nl in new[] { true, false })
        {
            var copy = source.Snapshot();
            copy.SetText(GuestShaders.Pipeline, GuestShaderPipeline.Defaults);
            (string Path, string Text)[] edits = [];
            Exception? problem = null;
            var panel = new ShaderLibraryEditor(copy, glslHighlighting, nl)
            {
                Owner = this, FontSize = nl ? 16 : 13, SmokeProbe = true,
                ApplyEdits = (_, changes) => { edits = changes; return true; }
            };
            if (nl) { panel.Width = panel.MinWidth; panel.Height = panel.MinHeight; }
            panel.Loaded += (_, _) => Dispatcher.InvokeAsync(() =>
            {
                void Click(Button button)
                {
                    if (!button.IsEnabled) throw new InvalidOperationException(button.Name + " is disabled.");
                    button.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
                }
                try
                {
                    Click(panel.Enable);
                    panel.VerifyLooseFiles(output);
                    Click(panel.Example);
                    if (panel.Source.Text != ShaderLibraryDraft.Glow || !Equals(panel.Destination.SelectedItem, GuestShaders.Fragment))
                        throw new InvalidDataException("Library starter target.");
                    Click(panel.Insert);
                    panel.Destination.SelectedItem = GuestShaders.Common;
                    Click(panel.Insert);
                    panel.Source.Document.Insert(panel.Source.Document.TextLength, "\n// Å · 光\n");
                    panel.UpdateLayout();
                    if (panel.Source.ActualHeight < 60 || panel.NameInput.ActualWidth < 35 ||
                        panel.Libraries.ActualWidth < 95 || !panel.OpenLoose.IsVisible || !panel.SaveLoose.IsVisible ||
                        panel.OpenLoose.ActualWidth < panel.OpenLoose.DesiredSize.Width - panel.OpenLoose.Margin.Left - 1 ||
                        panel.SaveLoose.ActualWidth < panel.SaveLoose.DesiredSize.Width - panel.SaveLoose.Margin.Left - 1 ||
                        panel.Apply.ActualWidth <= 0 || !panel.Source.IsVisible)
                        throw new InvalidDataException("Library editor clipped.");
                    CaptureValueForm(panel, output, nl ? "libraries-nl.png" : "libraries-en.png");
                    Click(panel.Apply);
                }
                catch (Exception issue) { problem = issue; }
                finally { if (panel.IsVisible) panel.Close(); }
            }, DispatcherPriority.ApplicationIdle);
            if (panel.ShowDialog() != true || edits.Length != 2 || edits[1].Path != GuestShaders.Common ||
                !edits[1].Text.StartsWith("#include \"lib/glow.glsl\"",StringComparison.Ordinal) ||
                !GuestShaderPipeline.Libraries(GuestShaderPipeline.Parse(edits[0].Text))["lib/glow.glsl"].Contains("Å · 光"))
                throw new InvalidOperationException("Library editor interaction failed.", problem);
        }
    }

    private static void SmokeShaderLibraryDraft(ProjectArchive project)
    {
        var copy = project.Snapshot();
        copy.SetText(GuestShaders.Pipeline, GuestShaderPipeline.Defaults);
        var draft = new ShaderLibraryDraft(copy);
        if (draft.Enabled || draft.CanAdd("lib/a.glsl") || draft.Encode() != copy.ReadText(GuestShaders.Pipeline))
            throw new InvalidDataException("Implicit feature upgrade.");
        draft.Enable();
        if (!draft.CanAdd("lib/glow.glsl") || draft.CanAdd("lib/../glow.glsl") || draft.CanAdd("lib/Glow.glsl") ||
            draft.CanAdd("lib/x.glsl\n") || draft.CanAdd("lib/_x.glsl"))
            throw new InvalidDataException("Local name validation.");
        draft.Add("lib/glow.glsl");
        const string text = "// Ж · Å\r\nvec3 glow(vec3 c) { return c*0.9; }\r\n";
        draft.Replace("lib/glow.glsl", text);
        draft.Toggle("lib/glow.glsl", GuestShaders.Fragment);
        var edits = draft.Changes();
        if (edits.Length != 2 || edits[1].Path != GuestShaders.Fragment ||
            !edits[1].Text.StartsWith("#include \"lib/glow.glsl\"", StringComparison.Ordinal) ||
            !edits[1].Text.EndsWith(copy.ReadText(GuestShaders.Fragment), StringComparison.Ordinal))
            throw new InvalidDataException("Include insertion affected existing source.");
        draft.Toggle("lib/glow.glsl", GuestShaders.Fragment);
        if (draft.Changes().Length != 1) throw new InvalidDataException("Cancelled include insertion.");
        copy.SetText(GuestShaders.Pipeline, draft.Encode());
        var reopened = new ShaderLibraryDraft(copy);
        if (!reopened.Enabled || reopened.Changed || reopened.Read("lib/glow.glsl") != text ||
            reopened.Encode() != copy.ReadText(GuestShaders.Pipeline))
            throw new InvalidDataException("Local source round trip.");
        for (int i = 1; i < 8; ++i) reopened.Add($"lib/x{i}.glsl");
        if (reopened.CanAdd("lib/ninth.glsl")) throw new InvalidDataException("Ninth library accepted.");
        reopened.Replace("lib/glow.glsl", new string('λ', 8192));
        if (reopened.Bytes <= GuestShaders.MaxFileBytes) throw new InvalidDataException("UTF-8 length mismatch.");
        try { _ = reopened.Encode(); throw new InvalidOperationException("Oversized pipeline accepted."); }
        catch (InvalidDataException) { }
    }
}
