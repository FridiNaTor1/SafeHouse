namespace SlySdk.Native;

internal static class ScriptApi
{
    internal sealed record Entry(string Name, string Signature, string Dutch, string English);

    internal static readonly Entry[] WorldReady =
    [
        new("context.world", "context.world · string", "Code van het zojuist geladen level, bijvoorbeeld v_ext.",
            "Code of the world that just loaded, such as v_ext."),
        new("context.record", "context.record · integer", "Recordnummer van dit level in de gekoppelde installatie.",
            "Record number of this world in the connected installation."),
        new("context.region", "context.region · string", "Editie van de lopende game. PAL geeft Europe.",
            "Edition of the running game. PAL reports Europe.")
    ];

    internal static readonly Entry[] Lua =
    [
        new("assert", "assert(value, message)", "Stopt je Lua-script als de voorwaarde onwaar is.", "Stops Lua execution if the condition is false."),
        new("ipairs", "ipairs(list)", "Doorloopt een lijst op volgorde van de numerieke indices.", "Iterates a sequence in numerical index order."),
        new("pairs", "pairs(table)", "Doorloopt de sleutels en waarden van een tabel zonder vaste volgorde.", "Iterates table keys and values without ordering guarantees."),
        new("tonumber", "tonumber(value)", "Zet een waarde om naar een getal of geeft nil bij ongeldige invoer.", "Converts a value to a number or returns nil for invalid input."),
        new("tostring", "tostring(value)", "Zet een Lua-waarde om naar tekst.", "Converts a Lua value to text."),
        new("type", "type(value)", "Geeft het Lua-type terug als tekst.", "Returns the Lua type name as text."),
        new("table.insert", "table.insert(list, value)", "Voegt een waarde toe aan het einde van een tabel.", "Appends a value to the end of a table."),
        new("table.remove", "table.remove(list, index)", "Verwijdert en retourneert een element.", "Removes and returns an element."),
        new("math.min", "math.min(a, b)", "Geeft de kleinste invoer terug.", "Returns the smallest input."),
        new("math.max", "math.max(a, b)", "Geeft de grootste invoer terug.", "Returns the largest input."),
        new("string.format", "string.format(format, ...)", "Bouwt tekst met waarden en een opmaakpatroon.", "Builds a string from values and a format pattern.")
    ];
}
