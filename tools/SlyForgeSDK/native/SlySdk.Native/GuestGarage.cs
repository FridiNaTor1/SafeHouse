using System.IO;
using System.Text;

namespace SlySdk.Native;

// Shared CLI and editor choices for new vehicles. After creation the mod
// owns the entire card in src/main.cpp. No extra engine metadata is needed.
internal sealed class GuestGarage
{
    internal static readonly string[] Icons = ["Car", "Ship", "Bike", "Plane", "Helicopter", "Rocket"];
    internal string Icon { get; }
    internal string Category { get; }
    internal static string DefaultCategory(string icon) => icon + "s";

    internal static bool ValidCategory(string value) =>
        value.Length > 0 && value.Trim() == value && Encoding.UTF8.GetByteCount(value) <= 31 &&
        !value.Any(ch => ch == '&' || char.IsControl(ch) || ch is >= '\u2028' and <= '\u202e' or >= '\u2066' and <= '\u2069');

    internal GuestGarage(string icon, string? category = null)
    {
        Icon = Icons.FirstOrDefault(name => name.Equals(icon, StringComparison.OrdinalIgnoreCase))
            ?? throw new InvalidDataException("Choose a garage icon from " + string.Join(", ", Icons) + ".");
        Category = category ?? DefaultCategory(Icon);
        if (!ValidCategory(Category))
            throw new InvalidDataException("Choose a category of 1–31 UTF-8 bytes. Avoid &, control characters and surrounding spaces.");
    }

    // Labels end up in a C++ literal. Preserve punctuation safely, replace
    // display markup and shorten the name only at a UTF-8 code point.
    private static string Escape(string text) => text.Replace("\\", "\\\\").Replace("\"", "\\\"");

    internal static string Label(string name, string fallback)
    {
        var label = new StringBuilder();
        var remaining = 47;
        foreach (var rune in name.Trim().EnumerateRunes())
        {
            if (rune.Value is >= 0x2028 and <= 0x202e or >= 0x2066 and <= 0x2069) continue;
            remaining -= rune.Utf8SequenceLength;
            if (remaining < 0) break;
            label.Append(rune.Value == '&' ? "+" : rune.ToString());
        }
        var text = label.ToString().Trim();
        return text.Length == 0 ? fallback : text;
    }

    internal string ApplyToStarter(string source, string name, string id)
    {
        const string example = "garage::car(in.header, \"Cars\", \"Canal Coupe\", 0xf3bd59ff)";
        if (!source.Contains(example, StringComparison.Ordinal))
            throw new InvalidDataException("The selected vehicle template does not include garage cards.");
        var title = Escape(Label(name, id));
        string call = Icon == "Car" ? "garage::car(in.header" : $"garage::icon(in.header, garage::Shape::{Icon}";
        return source.Replace(example, $"{call}, \"{Escape(Category)}\", \"{title}\", 0xf3bd59ff)", StringComparison.Ordinal);
    }
}
