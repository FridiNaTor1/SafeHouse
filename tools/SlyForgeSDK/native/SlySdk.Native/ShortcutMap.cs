using System.Text.RegularExpressions;

namespace SlySdk.Native;

// Persist action IDs and invariant chords. Labels and WPF key names can change independently.
internal sealed record ShellShortcut(string Id, string Default, string Nl, string En, string Group)
{
    internal string Title(bool english) => english ? En : Nl;
}

internal sealed class ShortcutMap
{
    internal static readonly IReadOnlyList<ShellShortcut> Commands = Array.AsReadOnly<ShellShortcut>(
    [
        new("new", "Ctrl+N", "Nieuw project", "New project", "project"),
        new("open", "Ctrl+O", "Project of pakket openen", "Open project or package", "project"),
        new("save", "Ctrl+S", "Opslaan", "Save", "project"),
        new("buildGuest", "Ctrl+Shift+B", "C++-mod bouwen", "Build C++ mod", "project"),
        new("playtest", "F5", "Test starten", "Start playtest", "project"),
        new("commands", "Ctrl+K", "Gereedschap zoeken", "Find tools", "workspace"),
        new("focus-editor", "F11", "Editor vergroten of herstellen", "Expand or restore editor", "workspace"),
        new("home", "Ctrl+1", "Start", "Start", "workspace"),
        new("overview", "Ctrl+2", "Projectoverzicht", "Project overview", "workspace"),
        new("worlds", "Ctrl+3", "Levels", "Levels", "workspace"),
        new("assets", "Ctrl+4", "Assets", "Assets", "workspace"),
        new("scripts", "Ctrl+5", "Code-editor", "Code editor", "workspace"),
        new("getting-started", "Ctrl+F1", "Aan de slag", "Getting started", "help"),
        new("help-api", "F1", "API-naslag", "API reference", "help")
    ]);

    private static readonly Dictionary<string, ShellShortcut> ByDefault = Commands.ToDictionary(c => c.Default);
    private static readonly Regex Hint = new(@"(?<![\w+])(?:" +
        string.Join("|", ByDefault.Keys.Select(Regex.Escape)) + @")(?![\w+])", RegexOptions.CultureInvariant);
    private readonly Dictionary<string, string> keys = Commands.ToDictionary(c => c.Id, c => c.Default);
    private readonly Dictionary<string, string> future = new();
    private readonly Dictionary<string, ShellShortcut> bindings = new();
    internal bool InvalidPreferences { get; private set; }

    internal ShortcutMap(IReadOnlyDictionary<string,string>? overrides)
    {
        if (overrides != null)
        {
            foreach (var (id, value) in overrides)
            {
                if (!keys.ContainsKey(id)) future[id] = value;
                else if (Canonical(value) is { } chord) keys[id] = chord;
                else InvalidPreferences = true;
            }
            // Accept complete swaps, but unwind every conflicting chain back to safe defaults.
            // Each pass restores at least one key. File order never determines a winner.
            while (true)
            {
                var collisions = keys.GroupBy(p => p.Value).Where(g => g.Count() > 1)
                    .SelectMany(g => g.Select(p => p.Key)).ToHashSet();
                if (collisions.Count == 0) break;
                InvalidPreferences = true;
                foreach (var c in Commands.Where(c => collisions.Contains(c.Id))) keys[c.Id] = c.Default;
            }
        }
        foreach (var c in Commands) bindings.Add(keys[c.Id], c);
    }

    internal Dictionary<string,string> Overrides()
    {
        var result = new Dictionary<string,string>(future);
        foreach (var c in Commands)
            if (keys[c.Id] != c.Default) result.Add(c.Id, keys[c.Id]);
        return result;
    }

    internal string this[string action] => keys[action];
    internal string Describe(string text) => Hint.Replace(text, m => keys[ByDefault[m.Value].Id]);
    internal string? Action(string chord) => bindings.GetValueOrDefault(chord)?.Id;

    internal static bool Available(string? action, bool home, bool guest, bool canFocus) => action switch
    {
        null => false,
        "playtest" => !home,
        "buildGuest" => !home && guest,
        "focus-editor" => canFocus,
        _ => true
    };

    // Ctrl+F/P/G/H, clipboard, history, completion, F3 and debugging stay local.
    // Avoid system chords, menu access keys, printable text, AltGr and scene manipulation.
    private static string? Canonical(string? value)
    {
        if (value is null || value.Length is < 2 or > 16 || value.Any(c => c > 127)) return null;
        string chord = value.ToUpperInvariant();
        bool shifted = chord.StartsWith("CTRL+SHIFT+", StringComparison.Ordinal);
        bool control = chord.StartsWith("CTRL+", StringComparison.Ordinal);
        string key = chord[(shifted ? 11 : control ? 5 : 0)..];
        if (key is not ("F1" or "F2" or "F5" or "F7" or "F11")
            && !(control && key.Length == 1 && "0123456789BEJKMNOQRSTW".Contains(key[0]))) return null;
        return (shifted ? "Ctrl+Shift+" : control ? "Ctrl+" : "") + key;
    }

    internal bool Assign(string action, string? value, out ShellShortcut? conflict)
    {
        conflict = null;
        if (Canonical(value) is not { } chord || !keys.TryGetValue(action, out var previous)) return false;
        if (previous == chord) return true;
        if (bindings.TryGetValue(chord, out conflict)) return false;
        bindings.Add(chord, bindings[previous]);
        bindings.Remove(previous);
        keys[action] = chord;
        return true;
    }

    internal void Reset()
    {
        bindings.Clear();
        foreach (var c in Commands)
        {
            keys[c.Id] = c.Default;
            bindings.Add(c.Default, c);
        }
        InvalidPreferences = false;
    }
}
