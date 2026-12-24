using System.IO;
using System.Text.Json;

namespace SlySdk.Native;

internal static class SafeHouseCharacterIndex
{
    internal sealed record Actor(string Group, string World, int WorldRecord, int GroupIndex, int Oid, int ClassId,
        string ClassName, string Part)
    {
        internal string Identity => $"{World}:{GroupIndex}:{Oid}";
    }

    internal static Actor[] Read(SafeHouseInstallations.Installation game)
    {
        var actors = new List<Actor>();
        foreach (var world in game.Worlds)
        {
            if (world.Code.IndexOfAny(Path.GetInvalidFileNameChars()) >= 0 || world.Code is "." or "..") continue;
            var directory = Path.Combine(game.DataDirectory, "Worlds", world.Code);
            var index = Path.Combine(directory, world.Code + ".world.json");
            if (!File.Exists(index)) continue;
            using var stream = File.OpenRead(index);
            using var document = JsonDocument.Parse(stream);
            var root = document.RootElement;
            var groups = root.GetProperty("groups").EnumerateArray().ToDictionary(
                item => item.GetProperty("index").GetInt32(), item => item.GetProperty("name").GetString() ?? "");
            foreach (var part in root.GetProperty("parts").EnumerateArray())
            {
                if (!part.TryGetProperty("objects", out var objects) || !part.TryGetProperty("file", out var file)
                    || file.GetString() is not { Length: > 0 } relative || Path.IsPathRooted(relative)) continue;
                var group = part.GetProperty("group").GetInt32();
                if (!groups.TryGetValue(group, out var groupName)) continue;
                var resolved = Path.GetFullPath(Path.Combine(directory, relative));
                if (Path.GetRelativePath(directory, resolved).StartsWith("..", StringComparison.Ordinal) || !File.Exists(resolved)) continue;
                foreach (var entry in objects.EnumerateArray())
                {
                    var type = entry.GetProperty("cid").GetInt32();
                    var oid = entry.GetProperty("oid").GetInt32();
                    if (type is < 0x33 or > 0x43 || oid <= 0) continue;
                    var name = groupName.StartsWith("FK$X", StringComparison.Ordinal) ? groupName[4..] : groupName;
                    var kind = entry.TryGetProperty("class", out var label) ? label.GetString() ?? "" : "";
                    actors.Add(new Actor(name, world.Code, world.Record, group, oid, type, kind,
                        Path.GetRelativePath(game.DataDirectory, resolved)));
                }
            }
        }
        return actors.ToArray();
    }
}
