using System.Globalization;
using System.IO;
using System.Text;
using System.Text.Json;
using System.Text.Json.Serialization;
using System.Text.RegularExpressions;

namespace SlySdk.Native;

// HUDs embedded in a graph are passive. Input stays in the graph and the
// standalone designer remains the owner of all hand-written C++ handlers.
internal static class LogicHud
{
    internal const string Score = "{score}";
    private const int MaxBytes = 24576;
    private static readonly JsonSerializerOptions Options = new()
    {
        MaxDepth = 5, UnmappedMemberHandling = JsonUnmappedMemberHandling.Disallow,
        RespectNullableAnnotations = true,
        Converters =
        {
            new JsonStringEnumConverter<HudKind>(allowIntegerValues: false),
            new JsonStringEnumConverter<HudAction>(allowIntegerValues: false)
        }
    };

    internal static HudLayout Starter() => new()
    {
        Name = "Logic Studio", Interactive = false,
        Items =
        [
            new() { Id = "panel", X = 32, Y = 100, Width = 208, Height = 56, Color = 0x10172bed },
            new() { Id = "points", Kind = HudKind.Label, X = 44, Y = 108, Width = 184, Height = 18, Text = "Score  {score}" },
            new() { Id = "track", X = 44, Y = 136, Width = 184, Height = 7, Color = 0x38435fff },
            new() { Id = "meter", Kind = HudKind.Bar, X = 44, Y = 136, Width = 184, Height = 7, Color = 0x56e7d7ff, Text = Score }
        ]
    };

    // Reserve room for the sign and all nine digits before accepting a label.
    internal static int LabelLength(string text) => text.Replace(Score, "-999999999", StringComparison.Ordinal).Length;

    internal static void Validate(HudLayout layout, bool nl)
    {
        layout.Validate();
        if (layout.Interactive || layout.DetachedHandlers != null || layout.Items.Any(item => item.HasScript))
            throw new InvalidDataException(nl ? "Gebruik de knopen in Logic Studio voor invoer en acties."
                : "Use Logic Studio nodes for input and actions.");
        foreach (var item in layout.Items)
        {
            if (item.Kind == HudKind.Label && LabelLength(item.Text) > HudLayout.MaxLabelCharacters)
                throw new InvalidDataException(nl
                    ? $"Kort {item.Id} in. Binnen 47 tekens heeft elke score 10 plaatsen nodig."
                    : $"Shorten {item.Id}. Allow 10 of the 47 characters for each score.");
            if (item.Value is < 0 or > 100 || item.Kind != HudKind.Label && item.Text != "" &&
                !(item.Kind == HudKind.Bar && item.Text == Score))
                throw new InvalidDataException(nl ? $"Ongeldige HUD-waarde voor {item.Id}."
                    : $"Invalid HUD value for {item.Id}.");
        }
    }

    internal static string? Encode(HudLayout layout, bool nl)
    {
        if (layout.Items.Count == 0) return null;
        Validate(layout, nl);
        return JsonSerializer.Serialize(layout, Options);
    }

    internal static HudLayout Read(string json, bool nl)
    {
        try
        {
            if (json.Length == 0 || Encoding.UTF8.GetByteCount(json) > MaxBytes) throw new JsonException();
            // Use the archive reader's duplicate-key checks for this nested document too.
            var data = GuestLibrary.Object(Encoding.UTF8.GetBytes(json), Options.MaxDepth);
            var layout = data.Deserialize<HudLayout>(Options) ?? throw new JsonException();
            Validate(layout, nl);
            return layout;
        }
        catch (Exception ex) when (ex is JsonException or InvalidOperationException or ArgumentException or FormatException or OverflowException)
        {
            throw new InvalidDataException(nl ? "Het HUD-ontwerp in dit project is ongeldig."
                : "This project contains an invalid HUD layout.", ex);
        }
    }

    internal static void Check(LogicDocument doc, bool nl)
    {
        if (doc.Hud is { } json) _ = Read(json, nl);
    }

    // Each byte is its own C escape. Only the generator may introduce the
    // 0x01 placeholder, since HUD labels contain printable ASCII exclusively.
    private static string Literal(string value) =>
        "\"" + string.Concat(value.Select(c => "\\x" + ((int)c).ToString("X2", CultureInfo.InvariantCulture))) + "\"";

    internal static string RenderSource(LogicDocument doc, string scoreExpression)
    {
        if (doc.Hud is not { } json) return "";
        var layout = Read(json, false);
        bool labels = layout.Items.Any(i => i.Kind == HudKind.Label && i.Text.Contains(Score, StringComparison.Ordinal));
        bool bars = layout.Items.Any(i => i.Kind == HudKind.Bar && i.Text == Score);
        var code = new StringBuilder("void drawLogicHud() {\n    static slyforge::ui::Canvas frame{};\n");
        if (labels || bars)
        {
            if (!Regex.IsMatch(scoreExpression, @"\A(?:0\.f|s\.vars\[[0-9]{1,3}\])\z", RegexOptions.CultureInvariant))
                throw new InvalidDataException("Expected a generated score slot.");
            code.AppendLine($"    const float raw = {scoreExpression};");
            code.AppendLine("""
                    const int score = raw >= 1.e9f ? 999999999 : raw <= -1.e9f ? -999999999 :
                        (raw > 0.f || raw < 0.f) ? static_cast<int>(raw) : 0;
                    static int previous{};
                    if (!frame.count || previous != score) {
                        previous = score;
                """);
        }
        else code.AppendLine("    if (!frame.count) {");
        code.AppendLine("        frame.reset();");
        if (labels) code.AppendLine(FormatScore);
        if (bars) code.AppendLine("        const int percent = score < 0 ? 0 : score > 100 ? 100 : score;");
        foreach (var item in layout.Items)
        {
            string xy = FormattableString.Invariant($"{item.X}, {item.Y}");
            string rect = FormattableString.Invariant($"{xy}, {item.Width}, {item.Height}");
            string color = "0x" + item.Color.ToString("x8", CultureInfo.InvariantCulture) + "u";
            string command = item.Kind switch
            {
                HudKind.Rectangle => $"rect({rect}, {color})",
                HudKind.Bar => $"bar({rect}, {(item.Text == Score ? "percent" : item.Value.ToString(CultureInfo.InvariantCulture))}, {color})",
                HudKind.Label => $"label({rect}, {Label(item.Text)}, {color})",
                HudKind.Button => $"button({xy}, slyforge::ui::{item.Action}, {color})",
                _ => throw new InvalidDataException("Unknown HUD item.")
            };
            code.AppendLine($"        frame.{command};");
        }
        code.AppendLine("    }");
        code.AppendLine("    (void)slyforge::ui::submit(frame);");
        code.Append('}');
        return code.ToString().ReplaceLineEndings("\n");

        static string Label(string text) => text.Contains(Score, StringComparison.Ordinal)
            ? "format(" + Literal(text.Replace(Score, "\x01", StringComparison.Ordinal)) + ")" : Literal(text);
    }

    // Canvas.label copies its argument, so the same bounded line buffer can
    // be used for every label. No heap, format strings or C library imports.
    private const string FormatScore = """
                char digits[10];
                int first = 10, value = score < 0 ? -score : score;
                do { digits[--first] = char('0' + value % 10); value /= 10; } while (value);
                if (score < 0) digits[--first] = '-';
                char line[48];
                const auto format = [&](const char* pattern) {
                    unsigned n = 0;
                    for (; *pattern && n < 47; ++pattern) {
                        if (*pattern == 1) {
                            for (int i = first; i < 10 && n < 47; ++i) line[n++] = digits[i];
                        } else line[n++] = *pattern;
                    }
                    line[n] = 0;
                    return line;
                };
        """;
}
