using System.Globalization;
using System.IO;
using System.Text;
using System.Text.Json;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Media;

namespace SlySdk.Native;

public partial class MainWindow
{
    private const string AiHudInstructions = """
        This is a standalone HUD Designer project. Never send code or request private labels, IDs or handlers.
        Use hud.items in drawing order, slot 1 first. Slots refer to the current step. Edit before removing,
        remove only when requested, highest slot first. Each step needs 1..32 items inside 640 x 448 px.
        {"op":"hud.menu","name":"Travel","interactive":true} sets either or both fields. Name is 1..80 chars.
        Interactive menus use ui.input, open with L3+L1 and close with Back. A passive HUD is always drawn.
        Detach all links before switching to passive. Never change menu mode unless asked.
        {"op":"hud.add","kind":"Bar","x":32,"y":54,"width":200,"height":12,"value":65,"color":"#55DFCAFF"}
        appends an item. Kinds: Rectangle, Bar, Label, Button. Require integer x,y,width,height on add,
        except Button has fixed size 36x20. Optional color #RRGGBBAA, nonzero alpha. Bar value 0..100.
        Label needs text (1..47 printable ASCII characters excluding &) and height 8..32. For controller
        glyphs use e.g. %{input:Cross} from hud.inputButtons. Pair a Button with a separate Label for captions.
        {"op":"hud.edit","slot":4,"text":"Equipment"} changes supplied fields only. Do not change kind.
        {"op":"hud.add","kind":"Button","x":70,"y":300,"action":"Next","linked":true}
        Button action: Confirm, Back, Previous, Next, LeftStick (display only). Any interactive menu item
        can use linked:true and one of the first four actions to call its existing handler or append a new
        empty handler. Only link on request. New handlers do nothing until the creator implements them.
        Use linked:false to detach a handler without deleting code. Never claim a new game action exists.
        {"op":"hud.remove","slot":6} removes one item and retains its source. Unspecified fields stay unchanged.
        """;

    private static ProjectArchive AiHudStarter(string name)
    {
        var archive = GuestWorkspace.CreateStarter(name, author: "Creator", uiWorkshop: true);
        archive.Entries.Remove(HudLayout.MainPath);
        foreach (var (path, text) in HudLayout.CreateDefault().Generate(archive, newProject: true))
            archive.SetText(path, text);
        return archive;
    }

    private static bool AiHudPresent(ProjectArchive archive) =>
        GuestWorkspace.IsGuest(archive) && archive.Entries.ContainsKey(HudLayout.HeaderPath);

    private static HudLayout ReadAiHud(ProjectArchive archive)
    {
        if (!AiHudPresent(archive) || !archive.Entries.ContainsKey(HudLayout.MainPath) ||
            !archive.Entries.ContainsKey(HudLayout.ScriptPath) || HudLayout.Read(archive) is not { } layout)
            throw new InvalidDataException("Open a HUD Designer project.");
        // A text or colour change must never silently grant input or drawing permissions.
        string original = archive.ReadText(GuestWorkspace.Manifest);
        if (HudManifest(original, layout.Interactive) != original)
            throw new InvalidDataException("Check the permissions in HUD Designer first.");
        return layout;
    }

    private static object AiHudContext(ProjectArchive before)
    {
        var layout = ReadAiHud(before);
        // Free text, project metadata, IDs, handlers and the local rendering stay off the wire.
        return new {
            interactive = layout.Interactive, inputButtons = HudLayout.InputButtons,
            items = layout.Items.Select((item, index) => new {
                slot = index + 1, kind = item.Kind.ToString(), x = item.X, y = item.Y,
                width = item.Width, height = item.Height, color = $"#{item.Color:X8}",
                value = item.Kind == HudKind.Bar ? (int?)item.Value : null,
                characters = item.Text.Length, action = item.Action.ToString(), linked = item.HasScript
            }).ToArray()
        };
    }

    private (string Example, string? Demo) AiHudExample(ProjectArchive before, string revision)
    {
        var layout = ReadAiHud(before);
        int index = layout.Items.FindIndex(i => i.Kind == HudKind.Bar);
        int slot = Math.Max(0, index) + 1;
        bool bar = index >= 0;
        int value = bar && layout.Items[index].Value == 85 ? 60 : 85;
        var color = layout.Items[slot - 1].Color == 0x56E7D7FF ? "#FFBE6BFF" : "#56E7D7FF";
        string example = bar ? T($"Zet de eerste balk op {value}%.", $"Set the first bar to {value}%.")
            : T($"Geef het eerste element de kleur {color}.", $"Set the first item’s colour to {color}.");
        object action = bar ? new { op = "hud.edit", slot, value } : new { op = "hud.edit", slot, color };
        return (example, JsonSerializer.Serialize(new { revision, summary = example, actions = new[] { action } }));
    }

    private string AiHudAction(ProjectArchive draft, string op, JsonElement action)
    {
        var layout = ReadAiHud(draft);
        string review;
        HudItem? linked = null;
        var invalid = new StudioAiException(T("Controleer de HUD-velden, afmetingen en knopacties.",
            "Check the HUD fields, bounds and button actions."),
            "Check slots, dimensions, item-specific fields and menu mode. Detach handlers before switching to passive.");
        TEnum Choice<TEnum>(string field) where TEnum : struct, Enum =>
            action.GetProperty(field).GetString() is { } raw && Enum.GetNames<TEnum>().Contains(raw)
                ? Enum.Parse<TEnum>(raw) : throw invalid;
        if (op == "hud.menu")
        {
            AiProperties(action, "op", "name", "interactive");
            if (action.TryGetProperty("name", out var name))
            {
                layout.Name = name.GetString() ?? throw invalid;
                if (layout.Name.Any(c => char.GetUnicodeCategory(c) == UnicodeCategory.Format)) throw invalid;
            }
            if (action.TryGetProperty("interactive", out var menu)) layout.Interactive = menu.GetBoolean();
            if (!layout.Interactive && layout.Items.Any(i => i.HasScript)) throw invalid;
            review = layout.Name + " · " + (layout.Interactive
                ? T("Interactief menu met invoer (ui.input)", "Interactive menu with input (ui.input)")
                : T("Passieve HUD zonder invoer", "Passive HUD without input"));
        }
        else
        {
            bool add = op == "hud.add";
            if (!add && op is not ("hud.edit" or "hud.remove")) throw invalid;
            int slot = add ? layout.Items.Count + 1 : action.GetProperty("slot").GetInt32();
            if (!add && (slot < 1 || slot > layout.Items.Count)) throw invalid;
            HudItem item;
            if (add)
            {
                var kind = Choice<HudKind>("kind");
                // Never bind a new button to a dormant, creator-owned function with the same ID.
                string events = draft.ReadText(HudLayout.ScriptPath);
                string id;
                int n = 0;
                do
                {
                    if (++n > 256) throw invalid;
                    id = kind.ToString().ToLowerInvariant() + n.ToString(CultureInfo.InvariantCulture);
                } while (layout.Items.Any(i => i.Id == id) || events.Contains(HudLayout.ScriptName(id), StringComparison.Ordinal));
                item = new HudItem { Id = id, Kind = kind, Width = 36, Height = 20 };
                layout.Items.Add(item);
            }
            else item = layout.Items[slot - 1];
            if (op == "hud.remove")
            {
                AiProperties(action, "op", "slot");
                layout.Items.RemoveAt(slot - 1);
                review = T($"Verwijder #{slot} ({item.Id})", $"Remove #{slot} ({item.Id})");
                if (item.HasScript) review += T(" · actie losgekoppeld, code behouden", " · handler detached, code retained");
            }
            else
            {
                AiProperties(action, "op", add ? "kind" : "slot", "x", "y", "width", "height", "color", "text", "value", "action", "linked");
                int Pixel(string key, int fallback) => action.TryGetProperty(key, out var field) ? field.GetInt32()
                    : add && (key is "x" or "y" || item.Kind != HudKind.Button) ? throw invalid : fallback;
                item.X = Pixel("x", item.X);
                item.Y = Pixel("y", item.Y);
                item.Width = Pixel("width", item.Width);
                item.Height = Pixel("height", item.Height);
                if (action.TryGetProperty("color", out var color))
                {
                    if (color.GetString() is not { Length: 9 } hex || hex[0] != '#' ||
                        !uint.TryParse(hex.AsSpan(1), NumberStyles.AllowHexSpecifier, CultureInfo.InvariantCulture, out uint rgba))
                        throw invalid;
                    item.Color = rgba;
                }
                if (action.TryGetProperty("text", out var text))
                {
                    if (item.Kind != HudKind.Label || string.IsNullOrWhiteSpace(text.GetString())) throw invalid;
                    item.Text = text.GetString()!;
                }
                if (action.TryGetProperty("value", out var value))
                {
                    if (item.Kind != HudKind.Bar) throw invalid;
                    item.Value = value.GetInt32();
                }
                bool wasLinked = item.HasScript;
                if (action.TryGetProperty("linked", out var link)) item.HasScript = link.GetBoolean();
                if (action.TryGetProperty("action", out _))
                {
                    if (item.Kind != HudKind.Button && !item.HasScript) throw invalid;
                    item.Action = Choice<HudAction>("action");
                }
                if (item.HasScript) linked = item;
                review = (add ? T("Voeg toe", "Add") : T("Bewerk", "Edit")) +
                    $" #{slot} ({item.Id}) · {item.X}, {item.Y} · {item.Width} × {item.Height} px · #{item.Color:X8}";
                if (item.Kind == HudKind.Label) review += $" · “{item.Text}”";
                if (item.Kind == HudKind.Bar) review += $" · {item.Value}%";
                if (item.Kind == HudKind.Button || item.HasScript) review += $" · {item.Action}";
                if (wasLinked && !item.HasScript) review += T(" · actie losgekoppeld", " · handler detached");
            }
        }

        var changes = layout.Generate(draft);
        var original = draft.ReadText(GuestWorkspace.Manifest);
        var manifest = HudManifest(original, layout.Interactive);
        if (manifest != original) changes.Add(GuestWorkspace.Manifest, manifest);
        if (changes.Count == 0) throw invalid;
        foreach (var (path, text) in changes)
        {
            if (path == HudLayout.ScriptPath)
            {
                if (linked == null || !Encoding.UTF8.GetBytes(text).AsSpan().StartsWith(draft.Entries[path])) throw invalid;
            }
            else if (path is not (HudLayout.HeaderPath or GuestWorkspace.Manifest)) throw invalid;
            draft.SetText(path, text);
        }
        if (linked != null)
        {
            HudLayout.HandlerOffset(draft.ReadText(HudLayout.ScriptPath), linked.Id);
            review += changes.ContainsKey(HudLayout.ScriptPath)
                ? T(" · nieuwe lege C++-functie", " · new empty C++ handler")
                : T(" · gekoppeld aan bestaande C++-functie", " · linked to existing C++ handler");
        }
        return review;
    }

    // HUD Designer shares three files with the code editor. Keep the same open documents,
    // including unsaved edits captured before review, on both apply and undo.
    private bool TryApplyAiHudBuffers(AiHistory history, bool forward)
    {
        if (!AiHudPresent(history.Before)) return false;
        var from = forward ? history.Before : history.After;
        var to = forward ? history.After : history.Before;
        if (project is not { } target || target != history.State || history.Session != projectSession ||
            history.Batch != null || !CanReviewAi || loadingCode || !SameWorkingCopy(from, CaptureProject()))
            throw AiStale();
        foreach (var path in history.Paths)
        {
            if (path is not (HudLayout.HeaderPath or HudLayout.ScriptPath or GuestWorkspace.Manifest) ||
                !from.Entries.ContainsKey(path) || !to.Entries.ContainsKey(path) ||
                (scriptDocuments.TryGetValue(path, out var doc) ? doc.Source.Text != from.ReadText(path) : sourceWindows.ContainsKey(path)))
                throw AiStale();
        }
        guestWorkspace?.CheckDisk();
        void Write(ProjectArchive state)
        {
            foreach (var path in history.Paths)
            {
                target.Entries[path] = state.Entries[path];
                if (!scriptDocuments.TryGetValue(path, out var doc)) continue;
                var buffer = doc.Source;
                var text = state.ReadText(path);
                if (buffer.Text == text) continue;
                if (text.StartsWith(buffer.Text, StringComparison.Ordinal))
                    buffer.Insert(buffer.TextLength, text[buffer.TextLength..]);
                else if (buffer.Text.StartsWith(text, StringComparison.Ordinal))
                    buffer.Remove(text.Length, buffer.TextLength - text.Length);
                else buffer.Replace(0, buffer.TextLength, text);
            }
        }
        bool dirty = modified;
        loadingCode = true;
        try
        {
            Write(to);
            if (!SameWorkingCopy(to, CaptureProject())) throw AiStale();
            modified = true;
        }
        catch
        {
            Write(from);
            modified = dirty;
            throw;
        }
        finally { loadingCode = false; }
        ResetOverviewActivity();
        UpdateTree();
        if (current == "overview") RefreshProjectOverview();
        UpdateNativeSourceControls();
        Status.Text = forward ? T("HUD bijgewerkt. Sla je project op om het te bewaren.",
            "HUD updated. Save your project to keep it.") : T("HUD-wijziging ongedaan gemaakt.", "HUD change undone.");
        return true;
    }
}

internal sealed partial class StudioAiCanvas
{
    private Page? HudPage(ProjectArchive snapshot)
    {
        var layout = HudLayout.Read(snapshot);
        if (layout == null) return null;
        var mode = layout.Interactive ? T("Interactief menu", "Interactive menu") : T("Passieve HUD", "Passive HUD");
        return new Page(mode, "640 × 448", () =>
        {
            // Use the entire viewport so moving an item is visible even in a one-item project.
            var canvas = new Canvas { Width = 640, Height = 448, Background = Ink(0x243450) };
            foreach (var item in layout.Items)
            {
                var c = item.Color;
                var ink = new SolidColorBrush(Color.FromArgb((byte)c, (byte)(c >> 24), (byte)(c >> 16), (byte)(c >> 8)));
                bool button = item.Kind == HudKind.Button;
                var part = new Border {
                    Width = item.Kind == HudKind.Bar ? item.Width * item.Value / 100d : item.Width,
                    Height = item.Height, Background = item.Kind is HudKind.Bar or HudKind.Rectangle ? ink : null,
                    BorderBrush = ink, BorderThickness = new Thickness(button ? 1 : 0), CornerRadius = new CornerRadius(button ? 4 : 0)
                };
                if (button || item.Kind == HudKind.Label)
                    part.Child = new Viewbox {
                        StretchDirection = StretchDirection.DownOnly,
                        HorizontalAlignment = button ? HorizontalAlignment.Center : HorizontalAlignment.Left,
                        Child = new TextBlock {
                            Text = button ? new[] { "A", "B", "LB", "RB", "LS" }[(int)item.Action] : HudLayout.PreviewLabel(item.Text),
                            Foreground = ink, FontSize = button ? 11 : item.Height * .9, FontWeight = FontWeights.SemiBold
                        }
                    };
                Canvas.SetLeft(part, item.X);
                Canvas.SetTop(part, item.Y);
                canvas.Children.Add(part);
            }
            return new Viewbox { Child = canvas, Stretch = Stretch.Uniform };
        });
    }
}
