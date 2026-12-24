using System.Diagnostics;
using System.Globalization;
using System.IO;
using System.Text.Json;
using System.Text.Json.Serialization;

namespace SlySdk.Native;

internal sealed class SafeHouseLuaDebug(DirectoryInfo directory)
{
    private const string Prefix = "mods: LuaDebug ";
    private static readonly JsonSerializerOptions Protocol = new(JsonSerializerDefaults.Web);

    internal sealed record Local(string Name, string Value);
    internal sealed record Frame(string Name, int Line);
    internal sealed record Update([property: JsonPropertyName("event")] string Event, int Sequence, int Line,
        Local[]? Locals, Frame[]? Stack);

    internal static SafeHouseLuaDebug Attach(ProcessStartInfo start, DirectoryInfo session, string packageId, int line)
    {
        var directory = session.CreateSubdirectory("LuaDebug");
        start.Environment["SLY3_MOD_LUA_DEBUG_ID"] = packageId;
        start.Environment["SLY3_MOD_LUA_DEBUG_LINE"] = line.ToString(CultureInfo.InvariantCulture);
        start.Environment["SLY3_MOD_LUA_DEBUG_DIR"] = directory.FullName;
        return new SafeHouseLuaDebug(directory);
    }

    internal static Update? ReadLine(string line)
    {
        if (line.Length > 32768 || !line.StartsWith(Prefix, StringComparison.Ordinal)) return null;
        try
        {
            var update = JsonSerializer.Deserialize<Update>(line.AsSpan(Prefix.Length).ToString(), Protocol);
            return update is { Sequence: > 0 } && (update.Event == "resumed" || update is { Event: "paused", Line: > 0 })
                ? update : null;
        }
        catch (JsonException) { return null; }
    }

    internal void Resume(int sequence, bool step)
    {
        var command = Path.Combine(directory.FullName, $"resume-{sequence.ToString(CultureInfo.InvariantCulture)}.txt");
        var staging = command + ".pending";
        File.WriteAllText(staging, step ? "step" : "continue");
        File.Move(staging, command, overwrite: true);
    }
}
