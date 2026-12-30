using System.IO;
using System.Runtime.InteropServices;
using System.Text.Json;

namespace SlySdk.Native;

internal static class SafeHouseWorldBridge
{
    private const string Library = "SlySafeHouseBridge";
    private static readonly JsonSerializerOptions Json = new(JsonSerializerDefaults.Web);

    [DllImport(Library, EntryPoint = "sly_sdk_inspect_world", CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
    private static extern nint InspectWorld([MarshalAs(UnmanagedType.LPWStr)] string directory, int record);

    [DllImport(Library, EntryPoint = "sly_sdk_free_result", CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
    private static extern void FreeResult(nint result);

    internal static World ReadWorld(string directory, int record)
    {
        var result = InspectWorld(directory, record);
        if (result == 0) throw new InvalidDataException("SafeHouse did not return a world index.");
        try
        {
            var data = Marshal.PtrToStringUTF8(result) ?? throw new InvalidDataException("The SafeHouse world index is unreadable.");
            using var document = JsonDocument.Parse(data);
            var root = document.RootElement;
            if (root.TryGetProperty("error", out var error))
                throw new InvalidDataException(error.GetString());
            if (root.GetProperty("schema").GetInt32() != 1)
                throw new InvalidDataException("The SafeHouse world bridge schema is incompatible with this SDK.");
            var world = root.Deserialize<World>(Json) ?? throw new InvalidDataException("The SafeHouse world index is empty.");
            if (world.Record != record || world.Groups is null || world.Groups.Any(group => group.Objects is null))
                throw new InvalidDataException("The world index is inconsistent.");
            return world;
        }
        finally { FreeResult(result); }
    }

    internal sealed record World(int Record, string Code, string Name, int Episode, string IndexFile, string TextPart, Group[] Groups);
    internal sealed record Group(int Index, string Name, bool Level, string ObjectsPart, string ScriptsPart, WorldObject[] Objects)
    {
        public int ObjectCount => Objects.Length;
        public string DisplayName => string.IsNullOrWhiteSpace(Name) ? $"#{Index}" : Name;
    }
    internal sealed record WorldObject(int Oid, int ClassId, string ClassName, long Offset, long Size);
}
