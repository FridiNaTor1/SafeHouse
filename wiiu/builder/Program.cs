// Sly 2 for Wii U: makes the installable title from the player's own disc image.
// The image is found by what is in it, in the folder the program lies in. --build <image, or - to look for it> <out folder> [log] does the same without a window.
using System; using System.Collections.Generic; using System.Drawing; using System.Globalization; using System.IO; using System.IO.Compression; using System.Linq; using System.Reflection; using System.Runtime.InteropServices; using System.Security.Cryptography; using System.Text; using System.Threading; using System.Threading.Tasks; using System.Windows.Forms;
[assembly: AssemblyTitle("Sly 2 - Wii U builder")] [assembly: AssemblyVersion("1.0.0.0")] [assembly: AssemblyFileVersion("1.0.0.0")]

static class T {   // the texts, in the language of Windows (texts.txt); English when it is not there
    static readonly string[] Names = { "en", "no", "sv", "da", "de", "fr", "es", "it", "nl", "pt" }; static readonly Dictionary<string, string[]> All = Load(); public static int Now = Find(CultureInfo.CurrentUICulture.TwoLetterISOLanguageName);
    public static int Find(string l) { return Math.Max(0, Array.IndexOf(Names, l == "nb" || l == "nn" ? "no" : l)); }
    static Dictionary<string, string[]> Load() { using (var r = new StreamReader(Assembly.GetExecutingAssembly().GetManifestResourceStream("texts.txt"), Encoding.UTF8)) return r.ReadToEnd().Split('\n').Select(l => l.Trim()).Where(l => l != "" && l[0] != '#').Select(l => l.Split('|')).ToDictionary(q => q[0], q => q.Skip(1).ToArray()); }
    public static string _(string key, params object[] v) { return string.Format(All[key][Now], v); }
}

sealed class Found : IDisposable {   // the disc image, and what is worth knowing about it
    public Disc Disc; public string Movie; public List<string> Notes = new List<string>();
    static readonly string[] Packed = { ".chd", ".cso", ".zso", ".gz", ".7z", ".zip", ".rar" };
    public static Found Look(string here, string chosen) {
        var r = new Found(); string m = Path.Combine(here, "bootMovie.h264"); if (File.Exists(m)) r.Movie = m;
        foreach (var f in chosen != null ? new[] { chosen } : Directory.GetFiles(here).OrderBy(x => x, StringComparer.OrdinalIgnoreCase).ToArray()) {
            string e = Path.GetExtension(f).ToLowerInvariant(), n = Path.GetFileName(f);
            if (Packed.Contains(e) && (chosen != null || n.IndexOf("sly", StringComparison.OrdinalIgnoreCase) >= 0)) { r.Notes.Add(T._("packed", n)); continue; }
            if (chosen == null && e != ".iso") continue;
            Disc d = null;
            try {
                d = new Disc(f);
                if (d.Edition == null) r.Notes.Add(T._("notdisc", n)); else if (!d.Whole) r.Notes.Add(T._("cut", n));
                else if (r.Disc == null || !r.Disc.Tested && d.Tested) { var was = r.Disc; r.Disc = d; d = was; }
            } catch (Exception x) { if (!(x is IOException || x is UnauthorizedAccessException || x is ArgumentException)) throw; r.Notes.Add(T._("unreadable", n, x.Message)); }
            finally { if (d != null) d.Dispose(); }
        }
        return r;
    }
    public void Dispose() { if (Disc != null) Disc.Dispose(); }
}

static class Build {
    public const string Folder = "Sly 2 Band of Thieves";
    static ZipArchive Data() { return new ZipArchive(Assembly.GetExecutingAssembly().GetManifestResourceStream("data.zip")); }
    static byte[] Get(ZipArchiveEntry e) { using (var s = e.Open()) { var m = new MemoryStream(); s.CopyTo(m); return m.ToArray(); } }
    static bool Ours(string dir) { return Directory.GetDirectories(dir).Length == 0 && Directory.GetFiles(dir).All(f => { string n = Path.GetFileName(f).ToLowerInvariant(), e = Path.GetExtension(n); return e == ".app" || e == ".h3" || n == "title.tmd" || n == "title.tik" || n == "title.cert"; }); }

    // Returns the finished folder. say: text and share done (0-1). warn: things worth knowing afterwards.
    public static string Run(Found f, string parent, Action<string, double> say, List<string> warn, CancellationToken stop) {
        if (f.Disc == null) throw new InvalidDataException(T._("nogame"));
        string dir = Path.Combine(parent, Folder), tmp = dir + ".partial";
        if (Directory.Exists(dir) && !Ours(dir)) throw new IOException(T._("otherfiles", dir));
        if (Directory.Exists(tmp)) { if (!Ours(tmp)) throw new IOException(tmp); Directory.Delete(tmp, true); }
        var files = new List<Source>(); byte[] tik, cert; var known = new Dictionary<string, string[]>();
        using (var z = Data()) {
            foreach (var e in z.Entries.Where(x => x.FullName.StartsWith("title/"))) files.Add(new Bytes(e.FullName.Substring(6), Get(e)));
            tik = Get(z.GetEntry("title.tik")); cert = Get(z.GetEntry("title.cert"));
            foreach (var l in Encoding.ASCII.GetString(Get(z.GetEntry("disc-list.txt"))).Split('\n')) { var q = l.Split('\t'); known[q[0]] = q; }
        }
        if (f.Movie != null) { files.RemoveAll(x => x.Path == "meta/bootMovie.h264"); files.Add(new Bytes("meta/bootMovie.h264", File.ReadAllBytes(f.Movie))); }
        say(T._("reading"), 0);
        files.AddRange(f.Disc.Parts()); var sound = BootSound.Make(f.Disc); if (sound != null) files.Add(new Bytes("meta/bootSound.btsnd", sound)); stop.ThrowIfCancellationRequested();
        const double at = .02;
        long need = files.Sum(x => x.Size) * 103 / 100 + (64 << 20); var drive = new DriveInfo(Path.GetPathRoot(Path.GetFullPath(parent)));
        if (drive.AvailableFreeSpace < need) throw new IOException(T._("nospace", drive.Name, need >> 20, drive.AvailableFreeSpace >> 20));
        Directory.CreateDirectory(tmp); bool ready = false; int odd = 0;
        try {
            Wup.Write(tmp, files, tik, cert, (n, of) => say(T._("making", n >> 20, of >> 20), at + (.75 - at) * n / of), (p, h) => { string[] k; if (p.StartsWith("content/") && (!known.TryGetValue(p, out k) || k[2] != Hex(h))) odd++; }, stop);
            string bad = Wup.Check(tmp, (n, of) => say(T._("checking", n >> 20, of >> 20), .75 + .25 * n / of), stop); if (bad != "") throw new IOException(T._("badwrite", bad));
            if (!f.Disc.Tested) warn.Add(T._("untested", f.Disc.Edition)); else if (odd > 0) warn.Add(T._("changed"));
            if (Directory.Exists(dir)) Directory.Delete(dir, true); Directory.Move(tmp, dir); ready = true; say(T._("done"), 1); return dir;
        } finally { if (!ready) try { Directory.Delete(tmp, true); } catch (IOException) { } catch (UnauthorizedAccessException) { } }
    }
    static string Hex(byte[] b) { return BitConverter.ToString(b).Replace("-", "").ToLowerInvariant(); }
}

sealed class Window : Form {
    readonly string here = AppDomain.CurrentDomain.BaseDirectory; Found found; CancellationTokenSource stop; string stamp = "", lastDir, chosen;
    readonly Label[] rows = new Label[1]; readonly Label notes = new Label(), state = new Label(); readonly ComboBox to = new ComboBox(); readonly Button go = new Button(), open = new Button(), browse = new Button(); readonly ProgressBar bar = new ProgressBar(); readonly System.Windows.Forms.Timer timer = new System.Windows.Forms.Timer { Interval = 1500 };
    static readonly Color Night = Color.FromArgb(0x17, 0x2A, 0x3A), Soft = Color.FromArgb(0x5B, 0x66, 0x70), Good = Color.FromArgb(0x1D, 0x7A, 0x46), Miss = Color.FromArgb(0xB0, 0x3A, 0x2E);
    public Window() {
        Text = T._("title"); AutoScaleDimensions = new SizeF(96, 96); AutoScaleMode = AutoScaleMode.Dpi; Font = new Font("Segoe UI", 10); BackColor = Color.White; ForeColor = Night; FormBorderStyle = FormBorderStyle.FixedSingle; MaximizeBox = false; StartPosition = FormStartPosition.CenterScreen; Icon = Icon.ExtractAssociatedIcon(Application.ExecutablePath);
        var all = new TableLayoutPanel { Dock = DockStyle.Fill, ColumnCount = 1, Padding = new Padding(24, 18, 24, 18), AutoSize = true, AutoSizeMode = AutoSizeMode.GrowAndShrink }; all.ColumnStyles.Add(new ColumnStyle(SizeType.Absolute, 580));
        Action<Control, int> add = (c, top) => { c.Margin = new Padding(0, top, 0, 0); all.Controls.Add(c); }; Func<string, Font, Color, Label> text = (s, f, c) => new Label { Text = s, Font = f, ForeColor = c, AutoSize = true, UseMnemonic = false, MaximumSize = new Size(580, 0) };
        add(text("Sly 2: Band of Thieves", new Font("Segoe UI Semibold", 17), Night), 0);
        add(text(T._("intro"), Font, Soft), 2);
        for (int i = 0; i < 1; i++) add(rows[i] = text("", Font, Night), i == 0 ? 18 : 8);
        notes.AutoSize = true; notes.UseMnemonic = false; notes.MaximumSize = new Size(580, 0); notes.ForeColor = Soft; add(notes, 10); browse.AutoSize = true; browse.Padding = new Padding(8, 2, 8, 2); browse.Text = T._("browse"); add(browse, 10);
        browse.Click += (s, e) => { using (var d = new OpenFileDialog { Title = T._("choose"), Filter = "ISO|*.iso|*.*|*.*" }) if (d.ShowDialog(this) == DialogResult.OK) { chosen = d.FileName; stamp = ""; Look(); } };
        add(text(T._("savein"), Font, Night), 18); to.DropDownStyle = ComboBoxStyle.DropDownList; to.Width = 580; add(to, 4);
        var line = new FlowLayoutPanel { AutoSize = true, WrapContents = false }; go.AutoSize = open.AutoSize = true; go.Padding = open.Padding = new Padding(14, 5, 14, 5); go.Font = new Font(Font, FontStyle.Bold); open.Text = T._("open"); open.Visible = false; go.Margin = new Padding(0, 0, 10, 0); open.Margin = new Padding(0); line.Controls.Add(go); line.Controls.Add(open); add(line, 18);
        bar.Width = 580; bar.Height = 14; bar.Maximum = 1000; bar.Visible = false; add(bar, 14); state.AutoSize = true; state.UseMnemonic = false; state.MaximumSize = new Size(580, 0); add(state, 8);
        Controls.Add(all); AutoSize = true; AutoSizeMode = AutoSizeMode.GrowAndShrink;
        go.Click += (s, e) => { if (stop != null) { stop.Cancel(); go.Enabled = false; } else Start(); }; open.Click += (s, e) => System.Diagnostics.Process.Start("explorer.exe", "/select,\"" + lastDir + "\"");
        timer.Tick += (s, e) => Look(); Load += (s, e) => { Look(); timer.Start(); }; FormClosing += (s, e) => { if (stop != null) { stop.Cancel(); e.Cancel = true; } };
    }
    sealed class Place { public string Path, Text; public override string ToString() { return Text; } }
    void Look() {
        if (stop != null) return; string now; List<Place> P;
        try { now = string.Join("|", new DirectoryInfo(here).GetFileSystemInfos().Select(f => f.Name + (f is FileInfo ? ((FileInfo)f).Length : 0) + f.LastWriteTimeUtc.Ticks)); } catch (IOException) { return; }
        P = new List<Place> { new Place { Path = here, Text = T._("thisfolder", here) } };
        foreach (var d in DriveInfo.GetDrives()) try { if (d.DriveType == DriveType.Removable && d.IsReady && Directory.Exists(d.Name + "wiiu")) P.Insert(0, new Place { Path = d.Name + "install", Text = T._("sdcard", d.Name, d.VolumeLabel, d.AvailableFreeSpace >> 20) }); } catch (IOException) { } catch (UnauthorizedAccessException) { }
        now += string.Join("|", P.Select(p => p.Path)); if (now == stamp) return; stamp = now;
        if (found != null) found.Dispose(); found = null; try { found = Found.Look(here, chosen); } catch (IOException) { stamp = ""; return; }
        var g = found.Disc; Row(0, g != null, g != null ? T._("game", Path.GetFileName(g.File)) + "\n" + g.Edition + (g.Tested ? "" : "\n" + T._("untested", g.Edition)) : T._("nogame"), true);
        notes.Text = string.Join("\n", found.Notes.Take(5)); notes.Visible = notes.Text != ""; int k = to.SelectedIndex; to.Items.Clear(); to.Items.AddRange(P.ToArray()); to.SelectedIndex = k >= 0 && k < P.Count ? k : 0;
        go.Text = T._("make"); go.Enabled = g != null;
    }
    void Row(int i, bool ok, string what, bool must) { rows[i].Text = (ok ? "✓  " : must ? "✗  " : "–  ") + what; rows[i].ForeColor = ok ? Good : must ? Miss : Soft; }
    async void Start() {
        string p = ((Place)to.SelectedItem).Path; stop = new CancellationTokenSource(); go.Text = T._("cancel"); to.Enabled = browse.Enabled = false; open.Visible = false; bar.Visible = true; bar.Value = 0; state.ForeColor = Night; var warn = new List<string>(); string dir = null; long last = 0;
        Action<string, double> say = (s, v) => { long t = Environment.TickCount; if (v > 0 && v < 1 && Math.Abs(t - Interlocked.Read(ref last)) < 80) return; Interlocked.Exchange(ref last, t); BeginInvoke((Action)(() => { state.Text = s; bar.Value = Math.Max(0, Math.Min(1000, (int)(v * 1000))); })); };
        SetThreadExecutionState(0x80000001);
        try {
            var f = found; var token = stop.Token; dir = await Task.Run(() => { Directory.CreateDirectory(p); return Build.Run(f, p, say, warn, token); }); lastDir = dir; open.Visible = true; state.ForeColor = Good;
            var tell = new List<string> { T._("finished") }; if (p == here) tell.Add(T._("copy", Build.Folder)); tell.Add(T._("install")); state.Text = string.Join("\n", tell.Concat(warn));
        } catch (Exception x) { var e = x is AggregateException ? x.InnerException : x; state.ForeColor = Miss; state.Text = e is OperationCanceledException ? T._("cancelled") : e is OutOfMemoryException ? T._("nomemory") : e.Message; bar.Visible = false; }
        SetThreadExecutionState(0x80000000); stop.Dispose(); stop = null; to.Enabled = browse.Enabled = true; stamp = ""; Look();
    }
    [DllImport("kernel32.dll")] static extern uint SetThreadExecutionState(uint f);
    [DllImport("user32.dll")] static extern bool SetProcessDPIAware();

    [STAThread] static int Main(string[] a) {
        if (a.Length >= 2 && a[0] == "--lang") { T.Now = T.Find(a[1]); a = a.Skip(2).ToArray(); }   // to look at another language
        if (a.Length >= 3 && a[0] == "--build") {
            var log = new StringWriter(); int rc = 0; string was = "";
            try { using (var f = Found.Look(AppDomain.CurrentDomain.BaseDirectory, a[1] == "-" ? null : a[1])) { log.WriteLine("disc: " + (f.Disc == null ? "-" : f.Disc.File + " " + f.Disc.Edition)); foreach (var n in f.Notes) log.WriteLine("note: " + n);
                var w = new List<string>(); var t = System.Diagnostics.Stopwatch.StartNew(); Directory.CreateDirectory(a[2]); log.WriteLine(Build.Run(f, a[2], (s, v) => { lock (log) { string k = s.Split('0', '1', '2', '3', '4', '5', '6', '7', '8', '9')[0]; if (k != was) { was = k; log.WriteLine(t.ElapsedMilliseconds + " ms " + s); } } }, w, CancellationToken.None)); foreach (var x in w) log.WriteLine("warning: " + x); log.WriteLine("peak memory " + (System.Diagnostics.Process.GetCurrentProcess().PeakWorkingSet64 >> 20) + " MB"); } }
            catch (Exception x) { log.WriteLine("FAILED: " + x); rc = 1; }
            if (a.Length > 3) File.WriteAllText(a[3], log.ToString()); return rc;
        }
        SetProcessDPIAware(); Application.EnableVisualStyles(); Application.SetCompatibleTextRenderingDefault(false); Application.Run(new Window()); return 0;
    }
}
