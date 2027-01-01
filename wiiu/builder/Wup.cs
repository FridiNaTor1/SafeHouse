// The installable title: file table, hash trees, encryption with the package's own key. Same layout as NUSPacker makes.
// title.tik is ready made: it holds that key locked for the console, and is the same for everyone (one title ID, one key).
using System; using System.Collections.Generic; using System.IO; using System.Linq; using System.Security.Cryptography; using System.Text; using System.Threading; using System.Threading.Tasks;

sealed class Wup {
    const ulong TitleId = 0x0005000010F100F2; const int Group = 0x100F, Data = 0xFC00, Block = 0x10000, Pad = 0x8000;
    static readonly byte[] Key = Enumerable.Range(0, 16).Select(i => (byte)(i % 2 == 0 ? 0x13 : 0x37)).ToArray();
    sealed class Content { public int Index; public bool Tree; public int FstFlags; public List<Source> Files = new List<Source>(); public long Plain, Size; public byte[] Hash; }
    sealed class Node { public string Name; public Source File; public List<Node> Kids = new List<Node>(); public int Content, Flags; public long Offset; }

    static Aes NewAes() { var a = new AesCryptoServiceProvider { Mode = CipherMode.CBC, Padding = PaddingMode.None, Key = Key }; return a; }
    static byte[] Sha1(byte[] b, int at, int n) { using (var s = new SHA1CryptoServiceProvider()) return s.ComputeHash(b, at, n); }
    static byte[] Sha256(byte[] b, int at, int n) { using (var s = new SHA256CryptoServiceProvider()) return s.ComputeHash(b, at, n); }

    static int ContentOf(string p) {   // which part of the package a file belongs to
        if (p == "code/app.xml") return 1; if (p == "code/cos.xml") return 2; if (p == "meta/meta.xml") return 3; if (p == "meta/bootMovie.h264") return 5; if (p == "meta/bootLogoTex.tga") return 6;
        if (p.StartsWith("meta/")) return 4; if (p.EndsWith(".rpl")) return 7; if (p.EndsWith(".rpx")) return 8;
        if (p.StartsWith("content/disc/parts/")) return string.CompareOrdinal(p, "content/disc/parts/02") < 0 ? 9 : 10; throw   // 2 GB in the first: no file may pass 4 GB on the SD card
        new InvalidDataException(p);
    }
    static long Up(long v, long to) { return (v + to - 1) / to * to; }

    // Writes the package. progress: bytes done of the total; file: each finished file with its SHA-1.
    public static void Write(string dir, List<Source> files, byte[] tik, byte[] cert, Action<long, long> progress, Action<string, byte[]> file, CancellationToken stop) {
        var C = Enumerable.Range(0, 11).Select(i => new Content { Index = i, Tree = i >= 3 && i <= 6 || i >= 9, FstFlags = i >= 9 ? 0x400 : i >= 3 && i <= 6 ? 0x40 : 0 }).ToArray();
        var root = new Node { Name = "" };
        foreach (var f in files) {
            var at = root; var parts = f.Path.Split('/');
            foreach (var d in parts.Take(parts.Length - 1)) { var k = at.Kids.FirstOrDefault(x => x.File == null && x.Name == d); if (k == null) at.Kids.Add(k = new Node { Name = d }); at = k; }
            at.Kids.Add(new Node { Name = parts.Last(), File = f });
        }
        // Numbering: the files of a folder first, then its folders, each by name.
        var list = new List<Node>(); var parent = new List<int>(); var next = new List<int>(); Action<Node, int> number = null;
        number = (n, up) => {
            int me = list.Count; list.Add(n); parent.Add(up); next.Add(0);
            if (n.File != null) { var c = C[n.Content = ContentOf(n.File.Path)]; n.Offset = c.Plain; c.Files.Add(n.File); c.Plain += Up(n.File.Size, 32); n.Flags = c.FstFlags; return; }
            foreach (var k in n.Kids.OrderBy(x => x.File == null).ThenBy(x => x.Name, StringComparer.OrdinalIgnoreCase)) number(k, me);
            next[me] = list.Count;
        };
        number(root, 0);
        for (int i = 1; i < list.Count; i++) if (list[i].File == null) {   // a folder counts to the part its files are in
            int top = i; while (parent[top] != 0) top = parent[top]; list[i].Content = list[top].Name == "code" ? 8 : list[top].Name == "content" ? 9 : 6; list[i].Flags = C[list[i].Content].FstFlags;
        }
        foreach (var c in C.Skip(1)) c.Size = c.Tree ? Up(c.Plain, Data) / Data * Block : Up(c.Plain, Pad);
        var fst = Table(C, list, parent, next); C[0].Size = fst.Length;
        long total = C.Sum(c => c.Size), done = 0;
        for (int i = 0; i < C.Length; i++) {
            var c = C[i]; Action<long> step = n => { done += n; progress(done, total); stop.ThrowIfCancellationRequested(); };
            using (var o = new FileStream(System.IO.Path.Combine(dir, i.ToString("X8") + ".app"), FileMode.CreateNew, FileAccess.Write, FileShare.None, 1 << 20)) {
                if (c.Tree) { var h3 = Tree(c, o, step, file, stop); System.IO.File.WriteAllBytes(System.IO.Path.Combine(dir, i.ToString("X8") + ".h3"), h3); c.Hash = Sha1(h3, 0, h3.Length); }
                else {
                    byte[] b = i == 0 ? fst : new byte[c.Size]; int at = 0; if (i != 0) foreach (var f in c.Files) { f.Read(0, b, at, (int)f.Size); if (file != null) file(f.Path, Sha1(b, at, (int)f.Size)); at += (int)Up(f.Size, 32); }
                    c.Hash = Sha1(b, 0, b.Length); var iv = new byte[16]; iv[1] = (byte)i; using (var a = NewAes()) using (var e = a.CreateEncryptor(Key, iv)) { var x = e.TransformFinalBlock(b, 0, b.Length); o.Write(x, 0, x.Length); } step(c.Size);
                }
                o.Flush(true);
            }
        }
        System.IO.File.WriteAllBytes(System.IO.Path.Combine(dir, "title.tmd"), Tmd(C)); System.IO.File.WriteAllBytes(System.IO.Path.Combine(dir, "title.tik"), tik); System.IO.File.WriteAllBytes(System.IO.Path.Combine(dir, "title.cert"), cert);
    }

    static byte[] Table(Content[] C, List<Node> L, List<int> parent, List<int> next) {
        var names = new MemoryStream(); var at = new int[L.Count];
        for (int i = 0; i < L.Count; i++) { at[i] = (int)names.Length; var s = Encoding.ASCII.GetBytes(L[i].Name + "\0"); names.Write(s, 0, s.Length); }
        int e = 0x20 + C.Length * 0x20, size = e + L.Count * 16 + (int)names.Length; var b = new byte[Up(size, Pad)]; C[0].Size = b.Length;
        Encoding.ASCII.GetBytes("FST", 0, 3, b, 0); BE.Put(b, 4, 32, 4); BE.Put(b, 8, (ulong)C.Length, 4); long pos = 0;
        foreach (var c in C) {
            int o = 0x20 + c.Index * 0x20; long n = c.Size / Pad, w = n; if (c.Tree) w = Math.Max(0, n - (n / 64 + 1) * 2); if (c.Index == 0) { w = 0; n = 2; }   // the table itself: whatever its size, as NUSPacker writes it
            BE.Put(b, o, (ulong)pos, 4); BE.Put(b, o + 4, (ulong)w, 4); pos += n; int g = c.Index >= 9 ? Group : c.FstFlags == 0x40 ? 0x400 : 0;
            if (c.Index >= 9) BE.Put(b, o + 8, TitleId, 8); BE.Put(b, o + 16, (ulong)g, 4); b[o + 20] = (byte)(c.Index == 0 ? 0 : c.Tree ? 2 : 1);
        }
        for (int i = 0; i < L.Count; i++, e += 16) {
            bool d = L[i].File == null; BE.Put(b, e, (ulong)((d ? 1u << 24 : 0) | (uint)at[i]), 4); BE.Put(b, e + 4, (ulong)(d ? parent[i] : L[i].Offset >> 5), 4);
            BE.Put(b, e + 8, (ulong)(d ? next[i] : L[i].File.Size), 4); BE.Put(b, e + 12, (ulong)L[i].Flags, 2); BE.Put(b, e + 14, (ulong)L[i].Content, 2);
        }
        names.ToArray().CopyTo(b, e); return b;
    }

    // Data in blocks of 0xFC00, each with a header of three hash levels; 4096 blocks share one hash of the fourth.
    static byte[] Tree(Content c, Stream o, Action<long> step, Action<string, byte[]> done, CancellationToken stop) {
        const int G = 4096; long blocks = c.Size / Block; var buf = new byte[Math.Min(blocks, G) * Block]; var h3 = new byte[(blocks + G - 1) / G * 20];
        int fi = 0; long fo = 0; SHA1 sha = null;
        for (long g = 0; g * G < blocks; g++) {
            int n = (int)Math.Min(G, blocks - g * G); long room = (long)n * Data, at = 0; Array.Clear(buf, 0, buf.Length);
            while (at < room && fi < c.Files.Count) {
                var f = c.Files[fi]; if (sha == null) sha = new SHA1CryptoServiceProvider();
                while (fo < f.Size && at < room) { int k = (int)Math.Min(Math.Min(f.Size - fo, room - at), Data - at % Data), p = (int)(at / Data * Block + 0x400 + at % Data); f.Read(fo, buf, p, k); sha.TransformBlock(buf, p, k, null, 0); fo += k; at += k; if ((at & 0xFFFFF) < Data) stop.ThrowIfCancellationRequested(); }
                if (fo < f.Size) break;
                sha.TransformFinalBlock(buf, 0, 0); if (done != null) done(f.Path, sha.Hash); sha.Dispose(); sha = null;
                at += Up(f.Size, 32) - f.Size; fo = 0; fi++;   // never past the block group: both are multiples of 32
            }
            var h0 = new byte[G * 20]; var h1 = new byte[256 * 20]; var h2 = new byte[16 * 20];
            Parallel.For(0, n, i => Sha1(buf, i * Block + 0x400, Data).CopyTo(h0, i * 20));
            for (int i = 0; i < (n + 15) / 16; i++) Sha1(h0, i * 320, 320).CopyTo(h1, i * 20);
            for (int i = 0; i < (n + 255) / 256; i++) Sha1(h1, i * 320, 320).CopyTo(h2, i * 20);
            Sha1(h2, 0, 320).CopyTo(h3, g * 20);
            Parallel.For(0, n, NewAes, (i, s, a) => {
                int p = i * Block; Buffer.BlockCopy(h0, i / 16 * 320, buf, p, 320); Buffer.BlockCopy(h1, i / 256 * 320, buf, p + 320, 320); Buffer.BlockCopy(h2, 0, buf, p + 640, 320);
                var iv = new byte[16]; Buffer.BlockCopy(h0, i * 20, iv, 0, 16);
                using (var e = a.CreateEncryptor(Key, new byte[16])) e.TransformBlock(buf, p, 0x400, buf, p); using (var e = a.CreateEncryptor(Key, iv)) e.TransformBlock(buf, p + 0x400, Data, buf, p + 0x400); return a;
            }, a => a.Dispose());
            for (int i = 0; i < n; i += 128) { int k = Math.Min(128, n - i); o.Write(buf, i * Block, k * Block); step((long)k * Block); }
        }
        return h3;
    }

    static byte[] Tmd(Content[] C) {
        var b = new byte[0xB04 + 48 * C.Length]; BE.Put(b, 0, 0x00010004, 4); Encoding.ASCII.GetBytes("Root-CA00000003-CP0000000b").CopyTo(b, 0x140); b[0x180] = 1;
        BE.Put(b, 0x184, 0x000500101000400A, 8); BE.Put(b, 0x18C, TitleId, 8); BE.Put(b, 0x194, 0x100, 4); BE.Put(b, 0x198, Group, 2); BE.Put(b, 0x19A, 0x80000000, 4); BE.Put(b, 0x1DE, (ulong)C.Length, 2);
        foreach (var c in C) { int o = 0xB04 + 48 * c.Index; BE.Put(b, o, (ulong)c.Index, 4); BE.Put(b, o + 4, (ulong)c.Index, 2); BE.Put(b, o + 6, (ulong)Type(c), 2); BE.Put(b, o + 8, (ulong)c.Size, 8); c.Hash.CopyTo(b, o + 16); }
        BE.Put(b, 0x206, (ulong)C.Length, 2); Sha256(b, 0xB04, 48 * C.Length).CopyTo(b, 0x208); Sha256(b, 0x204, 0x900).CopyTo(b, 0x1E4); return b;
    }
    static int Type(Content c) { return 0x2001 | (c.Tree ? 2 : 0) | 0; }

    // Reads the package back from the disk and follows every hash up to title.tmd. Empty when all is well.
    public static string Check(string dir, Action<long, long> progress, CancellationToken stop) {
        var t = System.IO.File.ReadAllBytes(System.IO.Path.Combine(dir, "title.tmd")); int n = BE.S(t, 0x1DE); long total = 0, done = 0;
        for (int i = 0; i < n; i++) total += (long)BE.U(t, 0xB04 + 48 * i + 12);
        for (int i = 0; i < n; i++) {
            int e = 0xB04 + 48 * i; long size = BE.U(t, e + 12); bool tree = (t[e + 7] & 2) != 0; string name = i.ToString("X8"); byte[] want = t.Skip(e + 16).Take(20).ToArray(), h3 = null;
            if (tree) { h3 = System.IO.File.ReadAllBytes(System.IO.Path.Combine(dir, name + ".h3")); if (!Sha1(h3, 0, h3.Length).SequenceEqual(want)) return name + ".h3"; }
            using (var f = new FileStream(System.IO.Path.Combine(dir, name + ".app"), FileMode.Open, FileAccess.Read, FileShare.Read, 1 << 20, FileOptions.SequentialScan)) {
                if (f.Length != size) return name + ".app";
                if (!tree) { var b = new byte[size]; Full(f, b, b.Length); var iv = new byte[16]; iv[1] = (byte)i; using (var a = NewAes()) using (var d = a.CreateDecryptor(Key, iv)) b = d.TransformFinalBlock(b, 0, b.Length); if (!Sha1(b, 0, b.Length).SequenceEqual(want)) return name + ".app"; done += size; progress(done, total); continue; }
                var x = new byte[256 * Block]; long first = 0; int bad = 0;
                while (first * Block < size) {
                    stop.ThrowIfCancellationRequested(); int k = (int)Math.Min(256, size / Block - first); Full(f, x, k * Block); long at = first;
                    Parallel.For(0, k, NewAes, (j, s, a) => {
                        int p = j * Block; long q = at + j; byte[] h, d; using (var c = a.CreateDecryptor(Key, new byte[16])) h = c.TransformFinalBlock(x, p, 0x400); var iv = new byte[16]; Buffer.BlockCopy(h, (int)(q % 16) * 20, iv, 0, 16);
                        using (var c = a.CreateDecryptor(Key, iv)) d = c.TransformFinalBlock(x, p + 0x400, Data);
                        if (!Same(Sha1(d, 0, Data), h, (int)(q % 16) * 20) || !Same(Sha1(h, 0, 320), h, 320 + (int)(q / 16 % 16) * 20) || !Same(Sha1(h, 320, 320), h, 640 + (int)(q / 256 % 16) * 20) || !Same(Sha1(h, 640, 320), h3, (int)(q / 4096) * 20)) Interlocked.Exchange(ref bad, 1); return a;
                    }, a => a.Dispose());
                    if (bad != 0) return name + ".app"; first += k; done += (long)k * Block; progress(done, total);
                }
            }
        }
        return "";
    }
    static bool Same(byte[] a, byte[] b, int at) { for (int i = 0; i < a.Length; i++) if (a[i] != b[at + i]) return false; return true; }
    static void Full(Stream f, byte[] b, int n) { int at = 0; while (at < n) { int k = f.Read(b, at, n - at); if (k <= 0) throw new EndOfStreamException(); at += k; } }
}
