using System.Buffers.Binary;
using System.IO;
using System.Numerics;
using System.Security.Cryptography;
using System.Windows.Media.Media3D;

namespace SlySdk.Native;

// Runtime identifiers are not unique animation identifiers. The source record, its
// extent and its actual bytes must still agree when a lazy preview is requested.
internal sealed class LevelMotionSource
{
    internal sealed record Clip(int Id, int Offset, int Body, int End, int BodyOffset, string PayloadHash, string RecordHash);

    private readonly string file;
    private readonly int actorStart, actorEnd;
    internal string Fingerprint { get; }
    internal string ActorHash { get; }
    private LevelMotionSource(string path, int start, int end, string fingerprint, string actorHash)
        => (file, actorStart, actorEnd, Fingerprint, ActorHash) = (path, start, end, fingerprint, actorHash);

    private static FileStream Open(string path)
    {
        var stream = File.OpenRead(path);
        if (stream.Length is >= 15 and <= 8 * 1024 * 1024) return stream;
        stream.Dispose();
        throw new InvalidDataException("Invalid motion container size.");
    }

    private static (int ClassId, int Id, int ScriptModule, int Body, int End) Record(byte[] bytes, int start, int limit)
    {
        var pos = start;
        if (pos < 0 || pos > limit - 13 || bytes[pos] > 3) throw new InvalidDataException("Invalid motion record.");
        if (bytes[pos++] == 1) pos += 2 + 2 * bytes[pos] + 4 * bytes[pos + 1];
        if (pos > limit - 12) throw new InvalidDataException("Invalid motion selector.");
        var length = BinaryPrimitives.ReadInt32LittleEndian(bytes.AsSpan(pos + 8));
        if (length < 0 || length > limit - (pos + 12)) throw new InvalidDataException("Motion record exceeds its owner.");
        return (BinaryPrimitives.ReadUInt16LittleEndian(bytes.AsSpan(pos)),
                BinaryPrimitives.ReadInt32LittleEndian(bytes.AsSpan(pos + 2)),
                BinaryPrimitives.ReadInt16LittleEndian(bytes.AsSpan(pos + 6)), pos + 12, pos + 12 + length);
    }

    internal static LevelMotionSource Capture(string path, int oid, int cid)
    {
        using var stream = Open(path);
        var bytes = new byte[(int)stream.Length];
        stream.ReadExactly(bytes);
        var count = BinaryPrimitives.ReadUInt16LittleEndian(bytes);
        if (count is 0 or > 2048 || oid <= 0 || cid is < 0x33 or > 0x43)
            throw new InvalidDataException("Invalid character motion source.");
        int pos = 2, start = -1, end = -1;
        for (int i = 0; i < count; ++i)
        {
            var row = Record(bytes, pos, bytes.Length);
            if (row.Id == oid && row.ClassId == cid)
            {
                if (start >= 0 || bytes[pos] > 1) throw new InvalidDataException("Ambiguous character motion source.");
                start = row.Body;
                end = row.End;
            }
            pos = row.End;
        }
        if (start < 0 || bytes.Length - pos >= 16 || bytes.AsSpan(pos).IndexOfAnyExcept((byte)0) >= 0)
            throw new InvalidDataException("Character source does not match the level.");
        return new(path, start, end, Convert.ToHexString(SHA256.HashData(bytes)),
            Convert.ToHexStringLower(SHA256.HashData(bytes.AsSpan(start, end - start))));
    }

    internal void Verify()
    {
        using var stream = Open(file);
        if (Convert.ToHexString(SHA256.HashData(stream)) != Fingerprint)
            throw new InvalidDataException("The level data changed. Reopen this character.");
    }

    internal Clip[] VerifyIndex(LevelMotions.Motion[] motions, LevelMotions.Notice[]? notices = null)
    {
        if (motions.Length > 4096) throw new InvalidDataException("Too many character motions.");
        using var stream = Open(file);
        var bytes = new byte[(int)stream.Length];
        stream.ReadExactly(bytes);
        if (Convert.ToHexString(SHA256.HashData(bytes)) != Fingerprint)
            throw new InvalidDataException("The level data changed. Reopen this character.");
        var verified = new List<Clip>();
        var next = actorStart;
        foreach (var motion in motions.OrderBy(m => m.Offset))
        {
            if (motion.Offset < next) throw new InvalidDataException("Overlapping character motions.");
            var row = Record(bytes, motion.Offset, actorEnd);
            if (row.ClassId != 0x82 || row.Id != motion.Id || row.ScriptModule < -1 || bytes[motion.Offset] > 1
                || row.End - row.Body is <= 0 or > 512 * 1024 || motion.Ticks is <= 0 or > 3600
                || !float.IsFinite(motion.Rate) || motion.Rate is <= 0 or > 100)
                throw new InvalidDataException("Motion does not belong to this character.");
            var hash = Convert.ToHexString(SHA256.HashData(bytes.AsSpan(row.Body, row.End - row.Body)));
            var record = Convert.ToHexString(SHA256.HashData(bytes.AsSpan(motion.Offset, row.End - motion.Offset)));
            verified.Add(new(motion.Id, motion.Offset, row.Body, row.End, row.Body - actorStart, hash, record));
            next = row.End;
        }
        if (notices is { Length: > 0 })
        {
            // These are display-only rows. Require real, disjoint ASEG records in
            // the same actor even when a cached index was supplied by an old kit.
            var ranges = verified.Select(c => (Start: c.Offset, c.End)).ToList();
            foreach (var notice in notices)
            {
                var row = Record(bytes, notice.Offset, actorEnd);
                if (row.ClassId != 0x82 || unchecked((uint)row.Id) != notice.Id)
                    throw new InvalidDataException("Unavailable motion does not match the game.");
                ranges.Add((notice.Offset, row.End));
            }
            next = actorStart;
            foreach (var range in ranges.OrderBy(r => r.Start))
            {
                if (range.Start < next) throw new InvalidDataException("Overlapping character motions.");
                next = range.End;
            }
        }
        return verified.ToArray();
    }

    internal byte[] CheckedRecord(Clip clip)
    {
        using var stream = Open(file);
        if (clip.Offset < actorStart || clip.Body - actorStart != clip.BodyOffset || clip.End > actorEnd ||
            clip.Body < clip.Offset + 13 || clip.Body >= clip.End)
            throw new InvalidDataException("Animation record outside its actor.");
        var buffer = new byte[clip.End - clip.Offset];
        stream.Position = clip.Offset;
        stream.ReadExactly(buffer);
        if (Convert.ToHexString(SHA256.HashData(buffer)) != clip.RecordHash)
            throw new InvalidDataException("Animation changed. Reopen this character.");
        return buffer;
    }

    // Display distinct source numbers even if the body bytes match. Do not lose a
    // different clip that happens to use an already embedded number.
    internal static LevelMotions.Motion[] Select(LevelMotions.Motion[] motions, IReadOnlySet<int> embedded)
    {
        var unique = motions.GroupBy(m => m.Id).Where(g => g.Count() == 1).Select(g => g.Key).ToHashSet();
        return motions.Where(m => !embedded.Contains(m.Id) || !unique.Contains(m.Id))
            .OrderBy(m => m.Id).ThenBy(m => m.Offset).ToArray();
    }

    internal static bool MatchesBindPose(Matrix3D m, Matrix4x4 r)
    {
        static bool Near(double a, float b) => double.IsFinite(a) && float.IsFinite(b) && Math.Abs(a - b) <= 0.001;
        return Near(m.M11, r.M11) && Near(m.M12, r.M12) && Near(m.M13, r.M13)
            && Near(m.M21, r.M21) && Near(m.M22, r.M22) && Near(m.M23, r.M23)
            && Near(m.M31, r.M31) && Near(m.M32, r.M32) && Near(m.M33, r.M33)
            && Near(m.OffsetX, r.M41) && Near(m.OffsetY, r.M42) && Near(m.OffsetZ, r.M43)
            && Near(m.M14, 0) && Near(m.M24, 0) && Near(m.M34, 0) && Near(m.M44, 1)
            && Vector3.Distance(new((float)m.OffsetX, (float)m.OffsetY, (float)m.OffsetZ), r.Translation) <= 0.001f;
    }
}
