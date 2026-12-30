using System.IO;
using System.Text;
using System.Text.Json;
using System.Text.Json.Nodes;
using System.Windows;
using System.Windows.Automation;

namespace SlySdk.Native;

public partial class MainWindow
{
    private bool HasHudDesign => IsGuestProject && project!.Entries.ContainsKey(HudLayout.HeaderPath);
    private bool HasVehicleHud => IsGuestProject && GuestBehavior.Kind(project!) == "coupe"
        && GuestBehavior.Extended(project!) && project!.Entries.ContainsKey(GuestWorkspace.CppMain);
    private string HudDesignerAction => HasVehicleHud ? T("Voertuig-HUD en garage…", "Vehicle HUD and garage…")
        : HasHudDesign ? T("HUD-ontwerper…", "HUD Designer…")
        : T("Nieuw HUD-ontwerpproject…", "New HUD Designer project…");

    private string ModelBindingsCaption => T("C++-modelheader genereren…", "Generate C++ model header…");

    private void UpdateHudDesignerControls()
    {
        ModelBindingsMenu.Header = ModelBindingsCaption;
        ModelBindingsMenu.Visibility = IsGuestProject ? Visibility.Visible : Visibility.Collapsed;
        ModelBindingsMenu.IsEnabled = CanGenerateModelBindings;
        HudDesignerMenu.Header = HudDesignerAction;
        HudDesignerButton.Visibility = (HasHudDesign || HasVehicleHud) && current == "scripts" ? Visibility.Visible : Visibility.Collapsed;
        HudDesignerMenu.IsEnabled = HudDesignerButton.IsEnabled = guestCancellation == null;
        HudDesignerCaption.Text = HasVehicleHud ? T("HUD en garage", "HUD and garage") : T("HUD-ontwerper", "HUD Designer");
        AutomationProperties.SetName(HudDesignerButton, HudDesignerCaption.Text);
        HudDesignerButton.ToolTip = HasVehicleHud ? T("Bewerk de snelheidsmeter, HP-balk, garagekaart en menuteksten van dit voertuig.",
            "Edit this vehicle’s speedometer, HP bar, garage card and menu labels.")
            : T("Bewerk je menu. Rechtsklik op een knop om de C++-code te openen.",
            "Edit your menu. Right-click a button to open its C++ handler.");
    }

    private static string CreateHudProject(string file, string author)
    {
        // Use the dual-region UI manifest. Replace only the in-memory starter before publishing a new checkout.
        var archive = GuestWorkspace.CreateStarter(Path.GetFileNameWithoutExtension(file), author: author, uiWorkshop: true);
        archive.Entries.Remove(HudLayout.MainPath);
        var design = HudLayout.CreateDefault();
        foreach (var (path, text) in design.Generate(archive, newProject: true)) archive.SetText(path, text);
        return GuestWorkspace.CreateRecovered(archive, file);
    }

    private void OpenHudDesigner()
    {
        if (HasVehicleHud)
        {
            OpenVehicleHud();
            return;
        }
        if (!HasHudDesign || project is not { } archive || guestWorkspace is not { } workspace || guestCancellation != null) return;
        workspace.CheckDisk();
        var design = HudLayout.Read(archive) ?? throw new InvalidDataException(T(
            "Dit bestand bevat geen HUD-ontwerp. Kies een nieuw HUD-ontwerpproject.",
            "This file has no HUD layout. Create a new HUD Designer project."));
        var dialog = new HudDesignerWindow(design, settings.Language == "nl")
        {
            Owner = this, ShowActivated = ShowActivated, ShowInTaskbar = false
        };
        // A failed save must leave the form open, including its undo history.
        dialog.Closing += (_, e) =>
        {
            if (dialog.DialogResult != true || e.Cancel) return;
            try
            {
                if (project != archive || guestWorkspace != workspace || guestCancellation != null)
                    throw new InvalidOperationException(T("Het project is gewijzigd.", "The current project changed."));
                SaveHudDesign(dialog.Layout, dialog.ScriptItemId);
            }
            catch (Exception problem)
            {
                if (IsSmokeTest()) throw;
                e.Cancel = true;
                MessageBox.Show(dialog, problem.Message, T("HUD niet opgeslagen", "HUD not saved"),
                    MessageBoxButton.OK, MessageBoxImage.Warning);
            }
        };
        if (MainWindow.WithAssistant(dialog) == true && dialog.ScriptItemId is { } id)
        {
            OpenText(HudLayout.ScriptPath);
            var position = HudLayout.HandlerOffset(CodeEditor.Text, id);
            EditorJump(CodeEditor.Document.GetLineByOffset(position).LineNumber);
            CodeEditor.CaretOffset = position;
            CodeEditor.TextArea.Caret.BringCaretToView();
            var action = dialog.Layout.Items.Single(item => item.Id == id).Action;
            Log(T($"HUD-item {id} · actie {action} · hud::{HudLayout.ScriptName(id)}",
                $"HUD item {id} · trigger {action} · hud::{HudLayout.ScriptName(id)}"));
        }
    }

    private void OpenVehicleHud()
    {
        if (project is not { } archive || guestWorkspace is not { } workspace || guestCancellation != null) return;
        workspace.CheckDisk();
        const string main = GuestWorkspace.CppMain;
        var hud = ReadVehicleHud(archive);
        var dialog = new VehicleHudWindow(hud, T, settings.Language == "nl") { Owner = this, ShowActivated = ShowActivated };
        dialog.Closing += (_, e) =>
        {
            if (dialog.DialogResult != true || e.Cancel) return;
            try
            {
                if (project != archive || guestWorkspace != workspace || guestCancellation != null
                    || !HasVehicleHud || archive.ReadText(main) != hud.Source
                    || scriptDocuments.TryGetValue(main, out var buffer) && buffer.Source.Text != hud.Source)
                    throw new InvalidOperationException(T("De broncode is gewijzigd. Open de ontwerper opnieuw.",
                        "The source changed. Reopen the designer."));
                var snapshot = CaptureProject();
                var text = hud.Generate();
                if (snapshot.Entries[main].AsSpan().StartsWith(Encoding.UTF8.Preamble)) text = "\uFEFF" + text;
                snapshot.SetText(main, text);
                CommitHudChanges(snapshot, [main], sourcePath);
            }
            catch (Exception problem)
            {
                if (IsSmokeTest()) throw;
                e.Cancel = true;
                MessageBox.Show(dialog, problem.Message, T("HUD niet opgeslagen", "HUD not saved"),
                    MessageBoxButton.OK, MessageBoxImage.Warning);
            }
        };
        if (MainWindow.WithAssistant(dialog) != true && dialog.CodePhase is { } phase && project == archive)
        {
            OpenText(main);
            int position = CodeEditor.Text.IndexOf(phase, StringComparison.Ordinal);
            if (position >= 0) EditorJump(CodeEditor.Document.GetLineByOffset(position).LineNumber);
        }
    }

    private static VehicleHud ReadVehicleHud(ProjectArchive archive)
    {
        string source = archive.ReadText(GuestWorkspace.CppMain);
        // The preview may use the current tuning. A JSON draft must never prevent C++ edits.
        try
        {
            if (JsonNode.Parse(archive.ReadText("files/vehicles.json")) is JsonObject root &&
                root["vehicles"] is JsonArray { Count: 1 } cars && cars[0] is JsonObject vehicle &&
                vehicle["health"] is JsonObject health && health["maximum"] is JsonValue maximum &&
                maximum.TryGetValue<int>(out int hp) && hp is >= 1 and <= 5000)
            {
                int speed = vehicle["drive"] is JsonObject drive && drive["speedKmh"] is JsonValue value &&
                    value.TryGetValue<double>(out double kmh) && kmh is >= 1 and <= 999 ? (int)(kmh + .5) : 85;
                return new(source, hp, speed);
            }
        }
        catch (JsonException) { }
        return new(source);
    }

    private static string HudManifest(string original, bool interactive)
    {
        var doc = JsonNode.Parse(original, documentOptions: new JsonDocumentOptions { MaxDepth = 6 })!.AsObject();
        if (!GuestLibrary.SupportsUi(doc)) throw new InvalidDataException("HUD Designer requires an ABI 0.1 HUD mod.");
        var prior = GuestLibrary.ReadPermissions(doc);
        var grants = prior.Where(p => p is not (GuestLibrary.UiInputPermission or GuestLibrary.UiDrawPermission)).ToList();
        int at = grants.FindIndex(p => p.StartsWith("services.", StringComparison.Ordinal));
        if (at < 0) at = grants.Count;
        grants.Insert(at, GuestLibrary.UiDrawPermission);
        if (interactive) grants.Insert(at + 1, GuestLibrary.UiInputPermission);
        if (grants.SequenceEqual(prior)) return original;
        doc["permissions"] = JsonSerializer.SerializeToNode(grants);
        GuestLibrary.ReadPermissions(doc);
        return doc.ToJsonString(new JsonSerializerOptions { WriteIndented = true }) + "\n";
    }

    private void SaveHudDesign(HudLayout design, string? eventItem)
    {
        if (!HasHudDesign || guestWorkspace == null || projectPath == null || documentSession == null)
            throw new InvalidOperationException("Reopen the HUD Designer project.");
        var snapshot = CaptureProject();
        var changes = design.Generate(snapshot);
        foreach (var (path, text) in changes)
        {
            if (path == HudLayout.ScriptPath)
            {
                if (snapshot.Entries.TryGetValue(path, out var previous)
                    && !Encoding.UTF8.GetBytes(text).AsSpan().StartsWith(previous))
                    throw new InvalidDataException("Event handlers must be appended to the existing C++ code.");
            }
            else if (path != HudLayout.HeaderPath)
                throw new InvalidDataException("Unexpected file in HUD update.");
        }
        var original = snapshot.ReadText(GuestWorkspace.Manifest);
        var manifest = HudManifest(original, design.Interactive);
        if (manifest != original) changes.Add(GuestWorkspace.Manifest, manifest);
        foreach (var (path, text) in changes) snapshot.SetText(path, text);
        if (eventItem != null) HudLayout.HandlerOffset(snapshot.ReadText(HudLayout.ScriptPath), eventItem);
        if (changes.Count == 0 && !modified) return;
        CommitHudChanges(snapshot, changes.Keys, eventItem == null ? sourcePath : HudLayout.ScriptPath);
    }

    private void CommitHudChanges(ProjectArchive snapshot, IEnumerable<string> paths, string? selected)
    {
        CommitGeneratedSources(snapshot, paths, selected);
        Log(ShortcutTip("HUD en project opgeslagen. Test met F5.", "HUD and project saved. Press F5 to test."));
    }

    private void CommitGeneratedSources(ProjectArchive snapshot, IEnumerable<string> paths, string? selected)
    {
        if (projectPath == null || documentSession == null)
            throw new InvalidOperationException(T("Open het project opnieuw.", "Reopen the project."));
        // A guest save checks external edits and atomically updates the .slyn and the loose sources.
        // Keep all editor buffers unchanged until that operation succeeds.
        documentSession.Write(snapshot, current, selected);
        SaveDocument(projectPath, snapshot, ProjectSession.Read(snapshot), null);
        foreach (var path in paths)
        {
            project!.Entries[path] = snapshot.Entries[path];
            if (!scriptDocuments.TryGetValue(path, out var state)) continue;
            var text = snapshot.ReadText(path);
            var buffer = state.Source;
            if (text.StartsWith(buffer.Text, StringComparison.Ordinal)) buffer.Insert(buffer.TextLength, text[buffer.TextLength..]);
            else buffer.Replace(0, buffer.TextLength, text);
        }
        modified = false;
        ResetOverviewActivity();
        UpdateTree();
        RefreshProjectOverview();
        UpdateNativeSourceControls();
    }
}
