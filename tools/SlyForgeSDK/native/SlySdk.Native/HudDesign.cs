using System.Globalization;
using System.IO;
using System.Text;
using System.Text.Json;
using System.Text.Json.Serialization;
using System.Text.RegularExpressions;

namespace SlySdk.Native;

internal enum HudKind { Rectangle, Bar, Label, Button }
internal enum HudAction { Confirm, Back, Previous, Next, LeftStick }

internal sealed class HudItem
{
    public string Id { get; set; } = "";
    public HudKind Kind { get; set; }
    public int X { get; set; }
    public int Y { get; set; }
    public int Width { get; set; } = 128;
    public int Height { get; set; } = 24;
    public int Value { get; set; } = 65;
    public uint Color { get; set; } = 0xffffffff;
    public string Text { get; set; } = "";
    public HudAction Action { get; set; }
    public bool HasScript { get; set; }

    internal HudItem Clone() => (HudItem)MemberwiseClone();
}

internal sealed class HudLayout
{
    internal const int MaxLabelCharacters = 47;
    internal static readonly string[] InputButtons =
    [
        "Cross", "Circle", "Square", "Triangle", "L1", "R1", "L2", "R2",
        "L3", "R3", "Up", "Right", "Down", "Left", "Select", "Start"
    ];
    internal static string InputToken(string button) => "%{input:" + button + "}";

    // Keep source labels intact. Only the designer substitutes names for the game's device glyphs.
    internal static string PreviewLabel(string text)
    {
        if (!text.Contains("%{input:", StringComparison.Ordinal)) return text;
        foreach (var button in InputButtons)
            text = text.Replace(InputToken(button), "[" + button + "]", StringComparison.Ordinal);
        return text;
    }

    internal const string HeaderPath = "include/hud_design.hpp";
    internal const string ScriptPath = "src/hud_events.cpp";
    internal const string MainPath = "src/main.cpp";
    private const string Marker = "// SlyForge HUD 1 ";
    private static readonly UTF8Encoding Utf8 = new(false, true);
    private static readonly JsonSerializerOptions Options = new()
    {
        MaxDepth = 5,
        UnmappedMemberHandling = JsonUnmappedMemberHandling.Disallow,
        Converters = { new JsonStringEnumConverter<HudKind>(), new JsonStringEnumConverter<HudAction>() }
    };

    public string Name { get; set; } = "Mission control";
    public bool Interactive { get; set; } = true;
    public List<HudItem> Items { get; set; } = [];

    // A qualified C++ definition needs a declaration even when the item is no
    // longer drawn. Omit the field for existing headers with no detached code.
    [JsonInclude, JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)]
    internal string[]? DetachedHandlers { get; private set; }

    internal static HudLayout CreateDefault() => new()
    {
        Items =
        [
            new() { Id = "shadow", X = 146, Y = 137, Width = 356, Height = 184, Color = 0x04091870 },
            new() { Id = "panel", X = 142, Y = 132, Width = 356, Height = 184, Color = 0x10172bf5 },
            new() { Id = "accent", X = 142, Y = 132, Width = 6, Height = 184, Color = 0x56e7d7ff },
            new() { Id = "title", Kind = HudKind.Label, X = 168, Y = 152, Width = 300, Height = 24, Text = "Mission control" },
            new() { Id = "caption", Kind = HudKind.Label, X = 168, Y = 196, Width = 240, Height = 16, Text = "Energy", Color = 0xb9c9e6ff },
            new() { Id = "track", X = 168, Y = 222, Width = 304, Height = 9, Color = 0x33405eff },
            new() { Id = "energy", Kind = HudKind.Bar, X = 168, Y = 222, Width = 304, Height = 9, Color = 0x56e7d7ff },
            new() { Id = "apply", Kind = HudKind.Button, X = 168, Y = 270, Width = 36, Height = 20, HasScript = true },
            new() { Id = "applyLabel", Kind = HudKind.Label, X = 210, Y = 272, Width = 102, Height = 16, Text = "Confirm" },
            new() { Id = "back", Kind = HudKind.Button, X = 350, Y = 270, Width = 36, Height = 20, Action = HudAction.Back },
            new() { Id = "backLabel", Kind = HudKind.Label, X = 392, Y = 272, Width = 84, Height = 16, Text = "Close" }
        ]
    };

    internal HudLayout Clone() => new()
    {
        Name = Name, Interactive = Interactive, Items = Items.Select(item => item.Clone()).ToList(),
        DetachedHandlers = DetachedHandlers?.ToArray()
    };

    internal static string ScriptName(HudItem item) => ScriptName(item.Id);
    internal static string ScriptName(string itemId)
    {
        if (itemId == null || !Regex.IsMatch(itemId, @"\A[A-Za-z_][A-Za-z0-9_]{0,39}\z", RegexOptions.CultureInvariant))
            throw new InvalidDataException("Item IDs need 1–40 letters, digits or underscores and cannot start with a digit.");
        return "on_" + itemId;
    }

    // Share recognition between navigation and regeneration. Skip comments,
    // quoted examples and prototypes. Offsets refer to the unmodified buffer.
    private static readonly Regex HandlerSyntax = new(
        """//[^\r\n]*|/\*[\s\S]*?\*/|"(?:\\[\s\S]|[^"\\])*"|'(?:\\.|[^'\\\r\n])*'|\bvoid\s+(?<qualified>hud\s*::\s*)?(?<name>on_[A-Za-z_][A-Za-z0-9_]*)\s*\([^;{}]*\)\s*(?:noexcept\s*)?\{""",
        RegexOptions.CultureInvariant | RegexOptions.NonBacktracking);

    private static Dictionary<string, (int Offset, bool Qualified)> Handlers(string text)
    {
        var result = new Dictionary<string, (int, bool)>(StringComparer.Ordinal);
        foreach (Match match in HandlerSyntax.Matches(text))
        {
            var name = match.Groups["name"];
            if (name.Success) result.TryAdd(name.Value, (name.Index, match.Groups["qualified"].Success));
        }
        return result;
    }

    internal static int HandlerOffset(string text, string itemId)
    {
        var name = ScriptName(itemId);
        if (!Handlers(text).TryGetValue(name, out var handler))
            throw new InvalidDataException($"Missing C++ handler hud::{name} in {ScriptPath}.");
        return handler.Offset;
    }

    internal void Validate()
    {
        if (string.IsNullOrWhiteSpace(Name) || Name.Length > 80 || Name.Any(char.IsControl))
            throw new InvalidDataException("Choose a layout name of 1–80 characters.");
        if (Items == null || Items.Count is < 1 or > 32)
            throw new InvalidDataException("Use 1–32 HUD items.");
        var ids = new HashSet<string>(StringComparer.Ordinal);
        foreach (var item in Items)
        {
            if (item == null || !Enum.IsDefined(item.Kind) || !Enum.IsDefined(item.Action))
                throw new InvalidDataException("Unknown HUD item or action.");
            _ = ScriptName(item.Id);
            if (!ids.Add(item.Id)) throw new InvalidDataException("Duplicate HUD item ID " + item.Id);
            if (item.Width is < 1 or > 640 || item.Height is < 1 or > 448 || item.X < 0 || item.Y < 0
                || item.X > 640 - item.Width || item.Y > 448 - item.Height || (item.Color & 255) == 0)
                throw new InvalidDataException($"{item.Id} needs a visible colour and bounds within 640 × 448.");
            if (item.Kind == HudKind.Bar && item.Value is < 0 or > 100)
                throw new InvalidDataException($"{item.Id} needs a percentage from 0 to 100.");
            if (item.Kind == HudKind.Button && (item.Width != 36 || item.Height != 20))
                throw new InvalidDataException($"{item.Id} needs a 36 × 20 prompt.");
            if (item.Text == null || item.Text.Length > MaxLabelCharacters || item.Text.Any(c => c is < ' ' or > '~' or '&')
                || (item.Kind == HudKind.Label && (item.Text.Length == 0 || item.Height is < 8 or > 32)))
                throw new InvalidDataException($"{item.Id} needs 1–47 printable ASCII characters without & and a label height of 8–32.");
            if (item.HasScript && (!Interactive || item.Action == HudAction.LeftStick))
                throw new InvalidDataException($"{item.Id} requires an interactive menu action. LeftStick is a display-only prompt.");
        }
    }

    // Only the generated header is owned by the designer. Its first line
    // stores the layout, so the editable source checkout and .slyn agree.
    internal static HudLayout? Read(ProjectArchive archive)
    {
        if (!archive.Entries.TryGetValue(HeaderPath, out var bytes)) return null;
        if (bytes.Length > 65536) throw new InvalidDataException("The generated HUD header is too large.");
        try
        {
            var text = Utf8.GetString(bytes);
            int end = text.IndexOf('\n');
            if (end > Marker.Length && text.StartsWith(Marker, StringComparison.Ordinal))
            {
                var layout = JsonSerializer.Deserialize<HudLayout>(text[Marker.Length..end], Options);
                if (layout != null)
                {
                    layout.Validate();
                    if (text == layout.Header()) return layout;
                }
            }
        }
        catch (Exception ex) when (ex is JsonException or DecoderFallbackException)
        {
            throw new InvalidDataException("Cannot read the layout in " + HeaderPath, ex);
        }
        throw new InvalidDataException($"Keep your edits to {HeaderPath} in a separate file and restore the generated header before using the designer.");
    }

    // Return only changed files. The caller applies them to a project
    // snapshot together with manifest changes and saves through GuestWorkspace.
    internal Dictionary<string, string> Generate(ProjectArchive archive, bool newProject = false)
    {
        Validate();
        var changes = new Dictionary<string, string>(StringComparer.Ordinal);
        var previous = Read(archive);
        foreach (var path in new[] { HeaderPath, MainPath, ScriptPath })
            if (archive.Entries.Keys.Any(key => path.Equals(key, StringComparison.OrdinalIgnoreCase) && (newProject || key != path)))
                throw new InvalidDataException($"Cannot replace an existing file at {path}.");
        if (newProject) changes[MainPath] = MainSource;
        else if (previous == null || !archive.Entries.ContainsKey(MainPath) || !archive.Entries.ContainsKey(ScriptPath))
            throw new InvalidDataException("Open a HUD Designer project containing the layout header, main.cpp and hud_events.cpp.");

        // Decode exact UTF-8 bytes. ReadText removes a leading BOM.
        string events = newProject ? EventSource : Utf8.GetString(archive.Entries[ScriptPath]);
        var handlers = Handlers(events);
        var active = Items.Where(item => item.HasScript).ToArray();
        var next = Clone();
        var keep = (previous?.DetachedHandlers ?? [])
            .Concat(previous?.Items.Where(item => item.HasScript).Select(item => item.Id) ?? [])
            .Where(id => !active.Any(item => item.Id == id) &&
                handlers.TryGetValue(ScriptName(id), out var handler) && handler.Qualified)
            .Distinct(StringComparer.Ordinal).ToArray();
        next.DetachedHandlers = keep.Length == 0 ? null : keep;
        string header = next.Header();
        if (Utf8.GetByteCount(header) > 65536) throw new InvalidDataException("The generated HUD header is too large.");
        if (newProject || archive.ReadText(HeaderPath) != header) changes[HeaderPath] = header;
        var newline = events.Contains("\r\n", StringComparison.Ordinal) ? "\r\n" : "\n";
        var appended = new StringBuilder();
        foreach (var item in active)
        {
            var name = ScriptName(item);
            // Existing callbacks stay entirely user-owned. A manually renamed
            // function is a build error, never a reason to duplicate a stub.
            if (previous?.Items.Any(x => x.HasScript && x.Id == item.Id) == true ||
                events.Contains("// SlyForge event " + name + "()", StringComparison.Ordinal) ||
                handlers.ContainsKey(name))
                continue;
            appended.Append(Stub(item).ReplaceLineEndings(newline));
        }
        if (newProject || appended.Length != 0)
        {
            var source = events + appended;
            if (Utf8.GetByteCount(source) > 1024 * 1024)
                throw new InvalidDataException("The event file exceeds the 1 MiB source limit.");
            changes[ScriptPath] = source;
        }
        return changes;
    }

    private const string MainSource = """
        #include <sly/sdk.h>
        #include "hud_design.hpp"

        // Add your own logic here. The designer never rewrites this file.
        // Edit button actions in src/hud_events.cpp.
        int sly_mod_init() { return SLY_OK; }
        void sly_mod_update(float dt) { hud::update(dt); }
        void sly_mod_shutdown() { hud::open = false; }

        """;

    private const string EventSource = """
        #include "hud_design.hpp"

        // HUD Designer adds one handler per item. Edit the function body here.
        // event.item is the selected item. event.canvas contains the whole frame.
        // Use event.input for mapped controls and event.dt for elapsed seconds.
        // Back closes the menu. Other actions can set event.close to true.

        """;

    private static string Stub(HudItem item) => $$"""

        // {{item.Kind}} "{{item.Id}}" initially listens for {{item.Action}}. Change the trigger in HUD Designer.
        void hud::{{ScriptName(item)}}(hud::Event& event) {
            (void)event;
        }

        """;

    private string Header()
    {
        var code = new StringBuilder(Marker).Append(JsonSerializer.Serialize(this, Options)).Append('\n');
        code.Append("""
            // Generated by SlyForge HUD Designer. Edit main.cpp or hud_events.cpp instead.
            #pragma once
            #include <sly/sdk.h>
            #include <sly/ui.h>

            namespace hud {
            namespace ui = slyforge::ui;
            inline bool open{};

            struct Event {
                ui::Canvas& canvas;
                ui::Item& item;
                const ui::Input& input;
                float dt;
                bool& close;
            };

            """);
        foreach (var item in Items.Where(x => x.HasScript))
            code.Append("void ").Append(ScriptName(item)).Append("(Event& event);\n");
        if (DetachedHandlers is { Length: > 0 })
        {
            code.Append("// Detached handlers still defined in hud_events.cpp\n");
            foreach (var id in DetachedHandlers)
                code.Append("void ").Append(ScriptName(id)).Append("(Event& event);\n");
        }
        code.Append("\ninline void draw(ui::Canvas& frame) {\n");
        foreach (var item in Items)
        {
            var xy = FormattableString.Invariant($"{item.X}, {item.Y}");
            var rect = FormattableString.Invariant($"{xy}, {item.Width}, {item.Height}");
            var color = "0x" + item.Color.ToString("x8", CultureInfo.InvariantCulture) + "u";
            string command = item.Kind switch
            {
                HudKind.Rectangle => $"rect({rect}, {color})",
                HudKind.Bar => FormattableString.Invariant($"bar({rect}, {item.Value}, {color})"),
                HudKind.Label => $"label({rect}, \"{item.Text.Replace("\\", "\\\\").Replace("\"", "\\\"")}\", {color})",
                HudKind.Button => $"button({xy}, ui::{item.Action}, {color})",
                _ => throw new InvalidDataException("Unknown HUD item.")
            };
            code.Append("    frame.").Append(command).Append("; // ").Append(item.Id).Append('\n');
        }
        code.Append("""
            }

            inline void update(float dt) {
                static ui::Canvas frame{};

            """);
        if (Interactive)
        {
            code.Append("""
                    ui::Input pad{};
                    if (ui::input(pad) != SLY_OK || !pad.available) open = false;
                    else if (pad.pressed & ui::Toggle) open = !open;
                    if (open) {
                        frame.reset(true);
                        draw(frame);
                        // Ignore the opener chord. Run actions in drawing order.
                        bool close = false;
                        const unsigned presses = (pad.pressed & ui::Toggle) ? 0u : pad.pressed;

                """);
            for (int i = 0; i < Items.Count; ++i)
            {
                var item = Items[i];
                if (!item.HasScript) continue;
                code.Append("        if (presses & ui::").Append(item.Action).Append(") {\n")
                    .Append("            Event event{frame, frame.items[").Append(i.ToString(CultureInfo.InvariantCulture))
                    .Append("], pad, dt, close};\n            ").Append(ScriptName(item)).Append("(event);\n        }\n");
            }
            code.Append("""
                        if (close || (presses & ui::Back)) open = false;
                    }
                    if (!open) {
                        // Left stick + previous shoulder button, using mapped prompts.
                        frame.reset();
                        frame.rect(32, 100, 166, 36, 0x10172bedu);
                        frame.button(40, 108, ui::LeftStick);
                        frame.label(82, 110, 12, 14, "+");
                        frame.button(100, 108, ui::Previous);
                        frame.label(142, 110, 50, 14, "Menu");
                    }

                """);
        }
        else code.Append("    frame.reset();\n    draw(frame);\n");
        code.Append("""
                if (ui::submit(frame) != SLY_OK) open = false;
            }
            } // namespace hud

            """);
        return code.ToString().ReplaceLineEndings("\n");
    }
}
