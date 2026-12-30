using System.Buffers.Binary;
using System.IO;
using System.Security.Cryptography;
using System.Text.Json;
using Game = SlySdk.Native.SafeHouseInstallations.Installation;
using World = SlySdk.Native.SafeHouseInstallations.World;

namespace SlySdk.Native;

// Independent, bounded reader for the extracted level records. Only offsets
// reached by a supported class loader can become editable fields.
internal static partial class AnimationOther
{
    internal sealed record Part(World World, string Index, string WorldHash, string File, string Hash);
    internal enum Storage { Float, Fixed16, Fixed1024, Seconds, Byte, Frame }
    internal sealed class Field(int offset, Storage storage, float value, int key)
    {
        internal readonly int Offset = offset;
        internal readonly Storage Encoding = storage;
        internal readonly int Key = key;
        internal readonly float Original = value;
        internal float Value { get; set; } = value;
        internal int Size => Encoding switch { Storage.Byte => 1, Storage.Seconds or Storage.Float => 4, _ => 2 };
        internal int Scale => Encoding == Storage.Fixed16 ? 16 : 1024;
        internal bool Changed => Original != Value;
        internal float Read(byte[] data) => Encoding switch
        {
            Storage.Byte => data[Offset],
            Storage.Frame => BinaryPrimitives.ReadUInt16LittleEndian(data.AsSpan(Offset)),
            Storage.Seconds or Storage.Float => BinaryPrimitives.ReadSingleLittleEndian(data.AsSpan(Offset)),
            _ => (float)BinaryPrimitives.ReadInt16LittleEndian(data.AsSpan(Offset)) / Scale
        };
        internal bool TryValue(float input, out float rounded)
        {
            rounded = input;
            if (!float.IsFinite(input)) return false;
            if (input == Original) return true;
            switch (Encoding)
            {
                case Storage.Seconds: return input is >= 0 and <= 600;
                case Storage.Float: return Math.Abs(input) <= 10_000_000;
                case Storage.Byte: return input is >= 0 and <= 255 && MathF.Truncate(input) == input;
                case Storage.Frame: return input is >= 0 and <= 65535 && MathF.Truncate(input) == input;
                default:
                    var packed = MathF.Round(input * Scale);
                    rounded = packed / Scale;
                    return packed is >= short.MinValue and <= short.MaxValue;
            }
        }
        internal void Write(byte[] data)
        {
            if (!TryValue(Value, out var rounded) || rounded != Value)
                throw new InvalidDataException("Invalid motion value.");
            if (!Changed) return;
            var target = data.AsSpan(Offset);
            switch (Encoding)
            {
                case Storage.Byte: target[0] = checked((byte)Value); break;
                case Storage.Frame: BinaryPrimitives.WriteUInt16LittleEndian(target, checked((ushort)Value)); break;
                case Storage.Seconds:
                case Storage.Float: BinaryPrimitives.WriteSingleLittleEndian(target, Value); break;
                default: BinaryPrimitives.WriteInt16LittleEndian(target, checked((short)(Value * Scale))); break;
            }
        }
    }

    internal sealed class Lane(string name)
    {
        public string Name { get; } = name;
        internal readonly List<Field> Values = [];
    }

    internal sealed class Entry(Part part, string group, int cid, int oid, int offset, int? parent)
    {
        internal readonly Part Part = part;
        internal readonly int Cid = cid, Oid = oid, Offset = offset;
        internal readonly int? Parent = parent;
        internal int Frames, Events, Nodes, Edges;
        internal bool Closed;
        internal readonly List<Lane> Lanes = [];
        internal IEnumerable<Field> Fields => Lanes.SelectMany(lane => lane.Values);
        internal bool Changed => Fields.Any(field => field.Changed);
        internal bool IsPath => Cid is >= 9 and <= 13;
        public string WorldCode => Part.World.Code;
        public string Group { get; } = group;
        public string Kind { get; set; } = "";
        public string Title => $"{WorldCode}   /   {Group}";
        public string Detail => $"{Kind}   #{Oid}" + (Parent.HasValue ? $"   ·   SM #{Parent}" : "");
        public string Location => $"{Part.File}   +{Offset}";
        internal Lane Track(string name)
        {
            var lane = new Lane(name);
            Lanes.Add(lane);
            return lane;
        }
    }

    internal sealed class Index
    {
        internal readonly List<Entry> Entries = [];
        internal readonly List<string> Issues = [];
        internal int WorldsRead;
    }

    internal static string TypeName(int cid, bool en) => cid switch
    {
        130 => en ? "Level animation" : "Levelanimatie",
        132 => en ? "State machine" : "Toestandsmachine",
        138 => en ? "Screen fade" : "Beeldverloop",
        5 => en ? "Camera point" : "Camerapunt",
        9 => en ? "Path" : "Pad",
        10 => en ? "Pipe" : "Buis",
        11 => en ? "Ledge" : "Rand",
        12 => "Rail",
        13 => en ? "Navigation path" : "Navigatiepad",
        _ => throw new InvalidDataException("Unknown source type.")
    };
    private static bool Supported(int cid) => cid is 5 or (>= 9 and <= 13) or 130 or 132 or 138;
    private static void Require(bool ok)
    {
        if (!ok) throw new InvalidDataException("Unexpected record layout.");
    }
    private static string Digest(byte[] bytes) => Convert.ToHexString(SHA256.HashData(bytes));
    private static byte[] Read(Game game, string path)
    {
        ProjectArchive.ValidatePath(path);
        using var stream = File.OpenRead(Path.Combine(game.DataDirectory, path));
        Require(stream.Length is > 0 and <= ProjectArchive.MaxEntrySize);
        var bytes = new byte[checked((int)stream.Length)];
        stream.ReadExactly(bytes);
        return bytes;
    }
    private static bool LocalError(Exception e) => e is InvalidDataException or IOException or JsonException or
        UnauthorizedAccessException or KeyNotFoundException or InvalidOperationException or FormatException or
        OverflowException or ArgumentException;

    internal static Index Scan(Game game, bool en, CancellationToken token, IProgress<int>? progress = null)
    {
        var result = new Index();
        var seen = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
        int current = 0;
        foreach (var world in game.Worlds)
        {
            token.ThrowIfCancellationRequested();
            try
            {
                Require(world.Code.Length > 0 && world.Code.All(c => char.IsAsciiLetterOrDigit(c) || c is '_' or '-'));
                var root = $"Worlds/{world.Code}/";
                var index = root + world.Code + ".world.json";
                using var document = JsonDocument.Parse(Read(game, index));
                var json = document.RootElement;
                var hash = json.GetProperty("fnv64").GetString() ?? "";
                Require(hash.Length == 16 && hash.All(Uri.IsHexDigit));
                var groups = json.GetProperty("groups").EnumerateArray().ToDictionary(
                    g => g.GetProperty("index").GetInt32(), g => g.GetProperty("name").GetString() ?? world.Code);
                foreach (var item in json.GetProperty("parts").EnumerateArray())
                {
                    token.ThrowIfCancellationRequested();
                    if (!item.TryGetProperty("objects", out var objects) ||
                        !objects.EnumerateArray().Any(o => Supported(o.GetProperty("cid").GetInt32()))) continue;
                    var file = root + item.GetProperty("file").GetString();
                    try
                    {
                        Require(file.StartsWith(root + "World/", StringComparison.Ordinal)
                            && file.EndsWith("/Objects.bin", StringComparison.Ordinal) && seen.Add(file));
                        var data = Read(game, file);
                        var part = new Part(world, index, hash, file, Digest(data));
                        var group = groups[item.GetProperty("group").GetInt32()];
                        using var reader = new BinaryReader(new MemoryStream(data, false));
                        Require(reader.ReadUInt16() == objects.GetArrayLength());
                        var entries = new List<Entry>();
                        foreach (var obj in objects.EnumerateArray())
                        {
                            int offset = obj.GetProperty("offset").GetInt32(), size = obj.GetProperty("size").GetInt32();
                            Require(reader.BaseStream.Position == offset && size > 0 && size <= data.Length - offset);
                            var header = Header(reader, offset + size);
                            Require(header.End == offset + size && header.Oid == obj.GetProperty("oid").GetInt32()
                                && header.Cid == obj.GetProperty("cid").GetInt32());
                            if (Supported(header.Cid))
                            {
                                try { Parse(reader, header, part, group, null, en, entries); }
                                catch (Exception problem) when (LocalError(problem))
                                {
                                    result.Issues.Add($"{file}  #{header.Oid}  +{offset}  {problem.Message}");
                                }
                            }
                            reader.BaseStream.Position = header.End;
                        }
                        Require(data.Length - reader.BaseStream.Position <= 15);
                        result.Entries.AddRange(entries);
                    }
                    catch (Exception problem) when (LocalError(problem)) { result.Issues.Add($"{file}  {problem.Message}"); }
                }
                result.WorldsRead++;
            }
            catch (Exception problem) when (LocalError(problem)) { result.Issues.Add($"{world.Code}  {problem.Message}"); }
            progress?.Report(++current);
        }
        return result;
    }

    private readonly record struct Record(int Cid, int Oid, int Start, int End);
    private static int Position(BinaryReader r) => checked((int)r.BaseStream.Position);
    private static void Skip(BinaryReader r, int length, int end)
    {
        Require(length >= 0 && length <= end - Position(r));
        r.BaseStream.Position += length;
    }
    private static Record Header(BinaryReader r, int end)
    {
        int start = Position(r), mode = r.ReadByte();
        Require(mode <= 3);
        if (mode == 1)
        {
            int filters = r.ReadByte(), conditions = r.ReadByte();
            Require(filters <= 128 && conditions <= 128);
            Skip(r, filters * 2 + conditions * 4, end);
        }
        int cid = r.ReadInt16(), oid = r.ReadInt32();
        r.ReadInt16();
        int length = r.ReadInt32();
        Require(length >= 0 && length <= end - Position(r));
        return new Record(cid, oid, start, Position(r) + length);
    }

    private static void Parse(BinaryReader r, Record h, Part part, string group, int? parent, bool en, List<Entry> output)
    {
        var e = new Entry(part, group, h.Cid, h.Oid, h.Start, parent) { Kind = TypeName(h.Cid, en) };
        if (h.Cid == 132)
        {
            // sm.cpp LoadSmFromBrx. Never scan for a binary tag inside unknown data.
            Require(parent == null);
            var children = new List<Entry>();
            int count = r.ReadUInt16();
            for (int i = 0; i < count; i++)
            {
                var child = Header(r, h.End);
                if (child.Cid == 130) Parse(r, child, part, group, h.Oid, en, children);
                r.BaseStream.Position = child.End;
            }
            e.Nodes = r.ReadByte();
            Skip(r, e.Nodes * 8, h.End);
            e.Edges = r.ReadByte();
            Skip(r, e.Edges * 24, h.End);
            Skip(r, h.End - Position(r) - 2, h.End); // preserve the SM's option list
            Require(r.ReadInt16() == -1);
            output.Add(e);
            output.AddRange(children);
            return;
        }
        if (e.IsPath)
        {
            // LoadPathFromBrx stores local XYZ, then incoming and outgoing tangents.
            Skip(r, 54, h.End);
            int cubic = r.ReadByte(), closed = r.ReadByte(), count = r.ReadUInt16();
            Require(cubic <= 1 && closed <= 1 && count > 0);
            e.Closed = closed != 0;
            Skip(r, count * 4, h.End); // authored path parameters, not frame numbers
            Require(count * (cubic == 1 ? 36 : 12) <= h.End - Position(r) - 2);
            foreach (var role in cubic == 1 ? new[] { en ? "Point" : "Punt", en ? "In tangent" : "Raaklijn in",
                         en ? "Out tangent" : "Raaklijn uit" } : new[] { en ? "Point" : "Punt" })
            {
                var xyz = Axes(e, role);
                for (int key = 0; key < count; key++)
                    foreach (var lane in xyz) Add(r, lane, Storage.Float, key);
            }
            Skip(r, h.End - Position(r) - 2, h.End); // leave all options opaque
            Require(r.ReadInt16() == -1);
        }
        else if (h.Cid == 5)
        {
            Skip(r, 38, h.End);
            foreach (var lane in Axes(e, en ? "Position" : "Positie")) Add(r, lane, Storage.Float, 0);
            Skip(r, h.End - Position(r) - 2, h.End);
            Require(r.ReadInt16() == -1);
        }
        else if (h.Cid == 138) Fade(r, h.End, e, en);
        else Segment(r, h.End, e, en);
        Require(Position(r) == h.End);
        output.Add(e);
    }

    private static Lane[] Axes(Entry e, string label) => [e.Track(label + " · X"), e.Track(label + " · Y"), e.Track(label + " · Z")];
    private static void Add(BinaryReader r, Lane lane, Storage encoding, int key)
    {
        int offset = Position(r);
        float value = encoding switch
        {
            Storage.Byte => r.ReadByte(),
            Storage.Frame => r.ReadUInt16(),
            Storage.Float or Storage.Seconds => r.ReadSingle(),
            Storage.Fixed16 => r.ReadInt16() / 16f,
            _ => r.ReadInt16() / 1024f
        };
        Require(float.IsFinite(value));
        lane.Values.Add(new Field(offset, encoding, value, key));
    }

    // hudwidget.cpp RgbaFade. In the extracted list 1077/1079/1078 map
    // to the entry, hold and exit phases, in that order.
    private static void Fade(BinaryReader r, int end, Entry e, bool en)
    {
        var times = e.Track(en ? "Phase duration · s" : "Faseduur · s");
        var colors = new[] { "R", "G", "B", "A" }.Select(c => e.Track((en ? "Colour · " : "Kleur · ") + c)).ToArray();
        var seen = new HashSet<int>();
        while (true)
        {
            var code = r.ReadInt16();
            if (code == -1) break;
            Require(Position(r) <= end && seen.Add(code));
            if (code == 27) continue;
            if (code == 1080) Skip(r, 4, end);
            else if (code is >= 1074 and <= 1076)
                foreach (var lane in colors) Add(r, lane, Storage.Byte, code - 1074);
            else
            {
                Require(code is 1077 or 1078 or 1079);
                Add(r, times, Storage.Seconds, code == 1077 ? 0 : code == 1079 ? 1 : 2);
            }
        }
        foreach (var lane in e.Lanes)
        {
            Require(lane.Values.Count == 3);
            lane.Values.Sort((a, b) => a.Key.CompareTo(b.Key));
        }
    }

    // game/aseg3.cpp and game/trk3.cpp. Standalone and state-owned level
    // segments only. Character banks have a separate decoder in MotionReader.
    private static void Segment(BinaryReader r, int end, Entry e, bool en)
    {
        while (true)
        {
            var opt = r.ReadInt16();
            if (opt == -1) break;
            Skip(r, opt switch { 113 => 18, 115 => 4, 116 => 12, 117 => 8, _ => -1 }, end);
        }
        Require(r.ReadSByte() == 0);
        e.Frames = r.ReadUInt16();
        int lists = r.ReadUInt16();
        r.ReadUInt16();
        Require(lists <= (end - Position(r)) / 2);
        var times = new int[lists][];
        for (int i = 0; i < lists; i++)
        {
            int wide = r.ReadByte(), count = r.ReadByte();
            Require(wide <= 1 && count > 0);
            times[i] = new int[count];
            for (int k = 0; k < count; k++)
            {
                int frame = wide == 0 ? r.ReadByte() : r.ReadUInt16();
                Require(frame <= e.Frames && (k == 0 || frame > times[i][k - 1]));
                times[i][k] = frame;
            }
        }
        int channels = r.ReadInt16();
        Require(channels >= 0 && channels <= (end - Position(r)) / 9);
        for (int i = 0; i < channels; i++)
        {
            int oid = r.ReadInt32() << 12 >> 12, sub = r.ReadInt16() << 22 >> 22;
            string label = $"{i + 1}   #{oid} / {sub}";
            int kind = r.ReadSByte();
            Require(kind is >= -1 and <= 7);
            if (kind >= 2)
            {
                var xyz = Axes(e, label);
                if (kind <= 3)
                {
                    var encoding = kind == 2 ? Storage.Float : Packed(r);
                    foreach (var lane in xyz) Add(r, lane, encoding, 0);
                }
                else
                {
                    int length = r.ReadInt32();
                    var frames = ReadTimes(r, times);
                    int mask = r.ReadByte();
                    Require(mask is >= 1 and <= 7);
                    var encoding = kind >= 6 ? Packed(r) : Storage.Float;
                    int first = Position(r);
                    Require(length >= 0 && length <= end - first);
                    for (int j = 0; j < 3; j++)
                        if ((mask & (1 << j)) == 0) Add(r, xyz[j], encoding, 0);
                    foreach (int frame in frames)
                    {
                        if (kind >= 6) Skip(r, kind == 6 ? 4 : 2, end);
                        for (int j = 0; j < 3; j++)
                        {
                            if ((mask & (1 << j)) == 0) continue;
                            if (kind <= 5) Skip(r, kind == 4 ? 8 : 4, end);
                            Add(r, xyz[j], encoding, frame);
                        }
                    }
                    Require(Position(r) - first == length);
                }
            }
            Scalar(r, times, end, e, label);
            r.ReadByte(); // channel flags, retained
        }
        int changes = r.ReadByte();
        for (int i = 0; i < changes; i++)
        {
            Skip(r, 5, end);
            Scalar(r, times, end, e, "Parameter " + (i + 1));
        }
        ReadOnlySpan<byte> widths = [26,2,6,8,4,6,0,8,8,0,0,4,4,8,8,8,8,12,0,0,12,2,4,0,24,4,4];
        for (int phase = 0; phase < 3; phase++)
        {
            int events = r.ReadByte();
            e.Events += events;
            Lane? eventTimes = phase == 1 && events > 0 ? e.Track(en ? "Event · frame" : "Gebeurtenis · frame") : null;
            for (int i = 0; i < events; i++)
            {
                int kind = r.ReadByte();
                Require(kind < widths.Length);
                if (eventTimes != null) Add(r, eventTimes, Storage.Frame, i);
                Skip(r, widths[kind], end);
            }
        }
    }

    private static Storage Packed(BinaryReader r) => r.ReadByte() switch
    {
        0 => Storage.Fixed16, 1 or 2 => Storage.Fixed1024, _ => throw new InvalidDataException("Unknown packed scale.")
    };
    private static int[] ReadTimes(BinaryReader r, int[][] times)
    {
        int list = r.ReadUInt16();
        r.ReadUInt16();
        Require(list < times.Length);
        return times[list];
    }
    private static void Scalar(BinaryReader r, int[][] times, int end, Entry entry, string name)
    {
        int kind = r.ReadSByte();
        if (kind is -1 or 2) return;
        Require(kind is 0 or 1);
        var lane = entry.Track(name);
        if (kind == 0) Add(r, lane, Storage.Float, 0);
        else foreach (var key in ReadTimes(r, times))
        {
            Add(r, lane, Storage.Float, key);
            Skip(r, 8, end);
        }
    }
}
