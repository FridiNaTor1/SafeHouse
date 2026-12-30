using System.Globalization;
using System.IO;
using System.Text;
using System.Text.RegularExpressions;

namespace SlySdk.Native;

// Bind literal spans in the vehicle starter. Each phase must match independently,
// including the conditions that determine which translations or readouts are used.
// Never run user code, regenerate a phase or replace identical literals elsewhere.
internal sealed class VehicleHud
{
    private const string Panel = """
        if (in.header.phase == Presentation) {
            PanelResult panel{in.header};
            const int percent = int(100.f * in.health / in.maxHealth + .5f);
            Readout speed, hp;
            panel.rect($n_panelX, $n_panelY, $n_panelW, $n_panelH, $c_panelColor);
            panel.rect($n_trackX, $n_trackY, $n_trackW, $n_trackH, $c_trackColor);
            panel.bar($n_barX, $n_barY, $n_barW, $n_barH, percent, percent > $n_threshold ? $c_healthy : $c_damaged);
            panel.label($n_speedX, $n_speedY, $n_speedSize, speed.number(unsigned(in.speedKmh + .5f)).append($s_speedSuffix).text $o_speedColor);
            panel.label($n_hpX, $n_hpY, $n_hpSize, hp.number(in.health).append($s_separator).number(in.maxHealth).append($s_hpSuffix).text $o_hpColor);
            sly_mod_submit_frame(&panel, sizeof panel);
            return;
        }
        """;

    private const string Garage = """
        if (in.header.phase == GarageProfile) {
            auto card = garage::car(in.header, $s_category, $s_name, $c_accent);
            sly_mod_submit_frame(&card, sizeof card);
            return;
        }
        """;

    private const string Menu = """
        if (in.header.phase == MenuLayout) {
            MenuResult menu{in.header};
            const bool en = in.language == 0, nl = in.language == 5;
            const bool parked = (in.flags & Parked) != 0;
            const bool driving = (in.flags & Driving) != 0;
            menu.doorButton = InteractTriangle;
            menu.text(menu.title, nl ? $s_nlTitle : en ? $s_enTitle : "");
            menu.text(menu.prompt, nl ? (driving ? $s_nlExit : $s_nlEnter)
                                      : en ? (driving ? $s_enExit : $s_enEnter) : "");
            menu.text(menu.notice, nl ? $s_nlNotice : en ? $s_enNotice : "");
            if (!driving) {
                menu.add(Place, nl ? (parked ? $s_nlMove : $s_nlPlace)
                                   : en ? (parked ? $s_enMove : $s_enPlace) : "");
                if (parked) menu.add(Remove, nl ? $s_nlRemove : en ? $s_enRemove : "");
            }
            sly_mod_submit_frame(&menu, sizeof menu);
            return;
        }
        """;

    private sealed record Slot(int At, int Length, char Type, string Initial);
    private readonly Dictionary<string, Slot> slots = [];
    internal Dictionary<string, string> Values { get; } = [];
    internal string Source { get; }
    internal int MaxHealth { get; }
    internal int PreviewSpeed { get; }
    internal bool HasPanel => slots.ContainsKey("panelX");
    internal bool HasMenu => slots.ContainsKey("enTitle");
    internal bool HasGarage => slots.ContainsKey("name");
    internal bool Changed => slots.Any(p => Values[p.Key] != p.Value.Initial);
    internal int Number(string key) => int.Parse(Values[key], CultureInfo.InvariantCulture);
    internal static readonly string[] Elements = ["panel", "track", "bar", "speed", "hp"];

    // Consume entire comments and quoted tokens. Decline raw strings, macro
    // continuations and unterminated quotes instead of guessing at their extent.
    private static readonly Regex Token = new(
        """\s+|//[^\r\n]*|/\*[\s\S]*?\*/|/\*|(?:u8|u|U|L)?R"|"(?:(?:\\.)|[^"\\\r\n])*"|'(?:(?:\\.)|[^'\\\r\n])*'|\$?\w+|==|!=|::|.""",
        RegexOptions.CultureInvariant, TimeSpan.FromSeconds(1));

    private static IEnumerable<Match> Tokens(string source)
    {
        foreach (Match m in Token.Matches(source))
        {
            string token = m.Value;
            if (token is "/*" or "\"" or "'" or "\\" || token.EndsWith("R\"", StringComparison.Ordinal) && token[0] != '"')
                throw new InvalidDataException();
            if (!char.IsWhiteSpace(token[0]) && !token.StartsWith("//", StringComparison.Ordinal)
                && !token.StartsWith("/*", StringComparison.Ordinal)) yield return m;
        }
    }

    internal VehicleHud(string source, int maxHealth = 100, int previewSpeed = 85)
    {
        Source = source;
        MaxHealth = maxHealth;
        PreviewSpeed = previewSpeed;
        if (source.Contains("\\\n") || source.Contains("\\\r")) return;
        Match[] input;
        try { input = Tokens(source).ToArray(); }
        catch (Exception ex) when (ex is InvalidDataException or RegexMatchTimeoutException) { return; }
        // Only accept direct, unambiguous phase branches in the update function.
        var start = Tokens("void sly_mod_update(float dt) {").Select(m => m.Value).ToArray();
        int at = Array.FindIndex(input, t => t.Value == "sly_mod_update");
        if (at < 1 || input.Count(t => t.Value == "sly_mod_update") != 1
            || !input.Skip(at - 1).Take(start.Length).Select(t => t.Value).SequenceEqual(start)) return;
        var branches = new Dictionary<string, int>();
        // Only the sample's known feature guards are understood. An old copy in
        // #if 0 or a user-controlled conditional must never become an edit target.
        var conditions = new Stack<bool>();
        int depth = 1;
        for (int i = 0; i < input.Length && depth > 0; i++)
        {
            if (input[i].Value == "#" && i + 1 < input.Length)
            {
                switch (input[i + 1].Value)
                {
                    case "ifdef":
                        conditions.Push(i + 2 < input.Length && input[i + 2].Value is "SLY_BEHAVIOR_V2" or "CANAL_COUPE_GARAGE" or "CANAL_TAXI_GARAGE");
                        break;
                    case "ifndef": case "if": conditions.Push(false); break;
                    case "else": case "elif":
                        if (!conditions.TryPop(out _)) return;
                        conditions.Push(false);
                        break;
                    case "endif": if (!conditions.TryPop(out _)) return; break;
                }
            }
            if (i < at - 1 + start.Length) continue;
            if (input[i].Value == "{") ++depth;
            else if (input[i].Value == "}") --depth;
            else if (depth == 1 && input[i].Value == "if" && i + 8 < input.Length && input[i + 7].Value == "==")
            {
                string phase = input[i + 8].Value;
                if (conditions.Contains(false) || !branches.TryAdd(phase, i)) branches[phase] = -1;
            }
        }
        if (depth != 0) return;
        Bind("Presentation", Panel);
        Bind("MenuLayout", Menu);
        if (!BindGarage(Garage))
            foreach (var shape in GuestGarage.Icons)
                if (BindGarage(Garage.Replace("car(in.header,", $"icon(in.header, garage::Shape::{shape},"))) break;
        foreach (var (key, slot) in slots) Values[key] = slot.Initial;

        bool BindGarage(string pattern) => Bind("GarageProfile", pattern) ||
            Bind("GarageProfile", pattern.Replace("$c_accent", "$c_accent, $c_paint"));

        bool Bind(string phase, string pattern)
        {
            if (!branches.TryGetValue(phase, out var index) || index < 0) return false;
            var found = new Dictionary<string, Slot>();
            foreach (var expected in Tokens(pattern))
            {
                if (index >= input.Length) return false;
                string item = expected.Value;
                if (item[0] != '$')
                {
                    if (input[index++].Value != item) return false;
                    continue;
                }
                string key = item[3..];
                char kind = item[1];
                if (kind == 'o')
                {
                    if (input[index].Value == ")")
                    {
                        found[key] = new(input[index - 1].Index + input[index - 1].Length, 0, 'c', "eee6ffff");
                        continue;
                    }
                    if (input[index++].Value != "," || index >= input.Length) return false;
                    kind = 'c';
                }
                Match token = input[index++];
                string value = token.Value;
                switch (kind)
                {
                    case 'c':
                        if (value.Length != 10 || !value.StartsWith("0x", StringComparison.OrdinalIgnoreCase)
                            || !value[2..].All(char.IsAsciiHexDigit)) return false;
                        value = value[2..];
                        break;
                    case 'n':
                        if (!int.TryParse(value, NumberStyles.None, CultureInfo.InvariantCulture, out _)
                            || value.Length > 1 && value[0] == '0') return false;
                        break;
                    case 's':
                        if (value[0] != '"' || !ValidEscapes(value)) return false;
                        value = value[1..^1].Replace("\\\"", "\"").Replace("\\\\", "\\");
                        break;
                }
                found[key] = new(token.Index, token.Length, kind, value);
            }
            foreach (var (key, slot) in found) slots.Add(key, slot);
            return true;
        }

        static bool ValidEscapes(string literal)
        {
            for (int i = 1; i < literal.Length - 1; i++)
                if (literal[i] == '\\' && literal[++i] is not ('\\' or '"')) return false;
            return true;
        }
    }

    internal (int Width, int Height) Bounds(string id)
    {
        if (id is not ("speed" or "hp")) return (Number(id + "W"), Number(id + "H"));
        // behavior_bridge.h reserves a full font height for each character.
        int size = Number(id + "Size");
        int length = id == "speed" ? 3 + Values["speedSuffix"].Length
            : 2 * MaxHealth.ToString(CultureInfo.InvariantCulture).Length + Values["separator"].Length + Values["hpSuffix"].Length;
        return (length * size, size + 3);
    }

    internal (string Key, string Error)? Validate(Func<string, string, string> t)
    {
        foreach (var (key, slot) in slots)
        {
            string value = Values[key];
            if (slot.Type == 'c' && (value.Length != 8 || !value.All(char.IsAsciiHexDigit) || value.EndsWith("00")))
                return (key, t("Gebruik RRGGBBAA met een zichtbare dekking.", "Use RRGGBBAA with a nonzero opacity."));
            if (slot.Type == 'n')
            {
                var (min, max) = key switch
                {
                    "threshold" => (0, 100),
                    _ when key.EndsWith("Size") => (9, 20),
                    _ when key.EndsWith('W') => (1, 256),
                    _ when key.EndsWith('H') => (1, 72),
                    _ when key.EndsWith('X') => (12, 627),
                    _ => (12, 435)
                };
                if (!int.TryParse(value, NumberStyles.None, CultureInfo.InvariantCulture, out int n)
                    || n < min || n > max || value.Length > 1 && value[0] == '0')
                    return (key, t($"Kies een geheel getal van {min} tot {max}.", $"Enter an integer from {min} to {max}."));
            }
            if (slot.Type != 's') continue;
            if (key is "speedSuffix" or "hpSuffix" or "separator")
            {
                if (value.Any(c => c is < ' ' or > '~'))
                    return (key, t("Gebruik afdrukbare ASCII-tekens.", "Use printable ASCII characters."));
                continue;
            }
            int limit = key == "category" ? 31 : key.EndsWith("Notice") ? 95 : 47;
            if (key is "category" or "name" && (value.Length == 0 || value.Trim() != value))
                return (key, t("Vul tekst zonder spaties aan de randen in.", "Enter text without surrounding spaces."));
            if (value.Any(c => c == '&' || char.IsControl(c) || c is >= '\u2028' and <= '\u202e' or >= '\u2066' and <= '\u2069')
                || Encoding.UTF8.GetByteCount(value) > limit)
                return (key, t($"Maximaal {limit} UTF-8-bytes. Vermijd & en stuurtekens.", $"Up to {limit} UTF-8 bytes. Avoid & and control characters."));
        }
        if (HasPanel)
        {
            foreach (string id in Elements)
            {
                var (w, h) = Bounds(id);
                if (id is "speed" or "hp" && w > Number(id + "Size") * 23)
                    return (id + "Suffix", t("Maximaal 23 tekens inclusief de cijfers.", "Up to 23 characters including digits."));
                if (Number(id + "X") + w > 628 || Number(id + "Y") + h > 436)
                    return (id + "X", t("Houd 12 px afstand tot de rand, ook bij volle HP en drie snelheidscijfers.",
                        "Leave a 12 px margin, including at full HP and three speed digits."));
            }
        }
        return null;
    }

    internal string Generate()
    {
        if (Validate((_, en) => en) is { } problem) throw new InvalidDataException(problem.Error);
        var result = new StringBuilder(Source);
        foreach (var (key, slot) in slots.OrderByDescending(p => p.Value.At))
        {
            var value = Values[key];
            if (value == slot.Initial) continue;
            var literal = slot.Type switch
            {
                's' => "\"" + value.Replace("\\", "\\\\").Replace("\"", "\\\"") + "\"",
                'c' => (slot.Length == 0 ? ", " : "") + "0x" + value,
                _ => value
            };
            result.Remove(slot.At, slot.Length).Insert(slot.At, literal);
        }
        return result.ToString();
    }
}
