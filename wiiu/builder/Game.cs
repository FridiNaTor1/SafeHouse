// The player's own disc image of Sly 2, and what is made from it: the start sound.
using System; using System.Collections.Generic; using System.IO; using System.Linq; using System.Text;

abstract class Source {   // one file of the title
    public string Path; public long Size;
    public abstract void Read(long offset, byte[] to, int at, int count);
}
sealed class Bytes : Source {
    readonly byte[] data;
    public Bytes(string path, byte[] b) { Path = path; data = b; Size = b.Length; }
    public override void Read(long offset, byte[] to, int at, int count) { Buffer.BlockCopy(data, (int)offset, to, at, count); }
}
sealed class Slice : Source {   // a piece of the disc image
    readonly Disc disc; readonly long from;
    public Slice(string path, Disc d, long at, long size) { Path = path; disc = d; from = at; Size = size; }
    public override void Read(long offset, byte[] to, int at, int count) { disc.Read(from + offset, to, at, count); }
}

static class BE {
    public static uint U(byte[] b, int o) { return (uint)(b[o] << 24 | b[o + 1] << 16 | b[o + 2] << 8 | b[o + 3]); }
    public static int S(byte[] b, int o) { return b[o] << 8 | b[o + 1]; }
    public static void Put(byte[] b, int o, ulong v, int n) { for (int k = 0; k < n; k++) b[o + k] = (byte)(v >> 8 * (n - 1 - k)); }
}

sealed class Disc : IDisposable {   // a PS2 disc image, 2048 bytes a sector
    const int Sector = 2048; const long Part = 1L << 30;   // the game reads the image in parts of 1 GB
    static readonly string[,] Editions = { { "SCES_525.29", "Europe" }, { "SCUS_973.16", "USA" }, { "SCPS_150.90", "Japan" }, { "SCKA_200.44", "Korea" } };
    public readonly string File; public readonly long Size; public string Serial = "", Version = ""; readonly FileStream f; readonly object gate = new object();
    public Disc(string file) {
        File = file; f = new FileStream(file, FileMode.Open, FileAccess.Read, FileShare.Read, 1 << 16, FileOptions.SequentialScan); Size = f.Length;
        try { Open(); } catch { f.Dispose(); throw; }
    }
    void Open() {
        if (Size < 17 * Sector) return; var v = Get(16 * Sector, Sector); if (v[0] != 1 || Encoding.ASCII.GetString(v, 1, 5) != "CD001") return;
        long at; int n; if (!Find("SYSTEM.CNF", v, out at, out n) || n > 4096) return;
        foreach (var l in Encoding.ASCII.GetString(Get(at, n)).Split('\n')) {
            var q = l.Split(new[] { '=' }, 2); if (q.Length < 2) continue; string k = q[0].Trim(), x = q[1].Trim();
            if (k == "BOOT2") Serial = x.Split('\\', ':').Last().Split(';')[0].ToUpperInvariant(); else if (k == "VER") Version = x;
        }
        Whole = Size >= (long)BitConverter.ToUInt32(v, 80) * Sector;
    }
    public bool Whole;
    public string Edition { get { for (int i = 0; i < Editions.GetLength(0); i++) if (Editions[i, 0] == Serial) return Editions[i, 1] + " " + Version + " (" + Serial.Replace("_", "-").Replace(".", "") + ")"; return null; } }
    public bool Tested { get { return Serial == "SCES_525.29" && Version == "2.01"; } }
    bool Find(string name, byte[] v, out long at, out int size) {   // a file in the disc's top folder
        at = size = 0; long d = (long)BitConverter.ToUInt32(v, 158) * Sector; int n = (int)Math.Min(BitConverter.ToUInt32(v, 166), 1 << 20); if (d + n > Size) return false; var b = Get(d, n);
        for (int o = 0; o < n;) { int l = b[o]; if (l == 0) { o = (o / Sector + 1) * Sector; continue; } if (o + l > n || l < 34) return false; string s = Encoding.ASCII.GetString(b, o + 33, Math.Min(b[o + 32], l - 33)).Split(';')[0]; if (s == name) { at = (long)BitConverter.ToUInt32(b, o + 2) * Sector; size = (int)BitConverter.ToUInt32(b, o + 10); return at + size <= Size; } o += l; }
        return false;
    }
    public byte[] Get(long at, int n) { var b = new byte[n]; Read(at, b, 0, n); return b; }
    public void Read(long at, byte[] to, int o, int n) { lock (gate) { if (f.Position != at) f.Position = at; while (n > 0) { int k = f.Read(to, o, n); if (k <= 0) throw new EndOfStreamException(T._("cut", File)); o += k; n -= k; } } }
    public List<Source> Parts() { var L = new List<Source>(); for (long at = 0; at < Size; at += Part) L.Add(new Slice("content/disc/parts/" + L.Count.ToString("00"), this, at, Math.Min(Part, Size - at))); return L; }
    public void Dispose() { f.Dispose(); }
}

static class BootSound {   // the start of the title tune, 5.25 seconds; null when the disc has it somewhere else
    const long Sector = 332032; const int Channels = 5, Piece = 0x1000, Left = 3, Right = 4, Rate = 44100;
    static readonly int[,] K = { { 0, 0 }, { 60, 0 }, { 115, -52 }, { 98, -55 }, { 122, -60 } };
    static short[] Channel(byte[] d, int c, int pieces) {   // the PlayStation's own sound coding
        var o = new short[pieces * Piece / 16 * 28]; int n = 0, h1 = 0, h2 = 0;
        for (int p = 0; p < pieces; p++) for (int b = (p * Channels + c) * Piece, e = b + Piece; b < e; b += 16) {
            int s = d[b] & 15, f = Math.Min(d[b] >> 4, 4);
            for (int j = 0; j < 28; j++) { int x = d[b + 2 + j / 2] >> 4 * (j & 1) & 15; if (x > 7) x -= 16; int v = ((x << 12) >> s) + ((h1 * K[f, 0] + h2 * K[f, 1] + 32) >> 6); v = Math.Max(-32768, Math.Min(32767, v)); h2 = h1; h1 = v; o[n++] = (short)v; }
        }
        return o;
    }
    public static byte[] Make(Disc disc) {
        const int Out = 48000, Frames = 252000, Quiet = 33600, Pieces = 34; int size = Pieces * Channels * Piece;
        if ((Sector + 1) * 2048 + size > disc.Size) return null; var h = disc.Get(Sector * 2048, 24);
        if (Encoding.ASCII.GetString(h, 0, 4) != " KPV" || BitConverter.ToInt32(h, 4) != 2338720 || BitConverter.ToInt32(h, 8) != 2048 || BitConverter.ToInt32(h, 16) != Rate || BitConverter.ToInt32(h, 20) != Channels) return null;
        var d = disc.Get((Sector + 1) * 2048, size); var ch = new[] { Channel(d, Left, Pieces), Channel(d, Right, Pieces) }; var o = new double[2 * Frames]; double top = 0;
        for (int i = 0; i < Frames; i++) {
            double p = i * (double)Rate / Out, t = i / (double)Out, g = Math.Min(1, t / .02) * Math.Max(0, Math.Min(1, (5.25 - t) / .9)); int m = (int)p;
            for (int c = 0; c < 2; c++) {
                double v = 0; for (int k = Math.Max(0, m - 7); k <= m + 8 && k < ch[c].Length; k++) { double x = p - k, w = x == 0 ? 1 : Math.Abs(x) >= 8 ? 0 : Math.Sin(Math.PI * x) / (Math.PI * x) * Math.Sin(Math.PI * x / 8) / (Math.PI * x / 8); v += w * ch[c][k]; }
                o[2 * i + c] = v * g; top = Math.Max(top, Math.Abs(v * g));
            }
        }
        if (top < 1) return null; var b = new byte[8 + 4 * (Frames + Quiet)]; BE.Put(b, 0, 2, 4); BE.Put(b, 4, Frames, 4);
        for (int i = 0; i < o.Length; i++) BE.Put(b, 8 + 2 * i, (ushort)(short)Math.Round(o[i] * Math.Min(.9, 27500 / top)), 2);
        return b;
    }
}
