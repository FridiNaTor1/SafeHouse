// Build this offline setup only in the trusted Windows assembly job.
// It uses the Windows .NET Framework so it can check for .NET 9 Desktop.
using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.Drawing;
using System.Globalization;
using System.IO;
using System.IO.Compression;
using System.Runtime.InteropServices;
using System.Security.Cryptography;
using System.Text;
using System.Threading.Tasks;
using System.Windows.Forms;
using Microsoft.Win32;

internal static class OfflineSetup
{
    internal static readonly string Root = AppDomain.CurrentDomain.BaseDirectory;
    internal static readonly string Payload = Path.Combine(Root, "Payload");
    internal const string Label = "SlyForge Studio";
    internal static bool Dutch = CultureInfo.CurrentUICulture.TwoLetterISOLanguageName == "nl";
    internal static string T(string nl, string en) { return Dutch ? nl : en; }

    [DllImport("kernel32.dll")]
    private static extern bool SetDefaultDllDirectories(uint flags);

    private static void Require(bool ok, string detail)
    {
        if (!ok) throw new InvalidDataException(T("Controle mislukt voor ", "Check failed for ") + detail);
    }

    internal static string Hash(Stream stream)
    {
        stream.Position = 0;
        using (var algorithm = SHA256.Create())
            return BitConverter.ToString(algorithm.ComputeHash(stream)).Replace("-", "").ToLowerInvariant();
    }

    [DllImport("kernel32.dll", CharSet = CharSet.Unicode, SetLastError = true)]
    private static extern uint GetFileAttributes(string name);

    internal static void CheckLocal(string path)
    {
        string absolute = Path.GetFullPath(path);
        Require(absolute.Length < 248 && absolute.Length >= 3 && absolute[1] == ':' &&
                absolute[2] == '\\' && absolute.IndexOf(':', 2) < 0, absolute);
        var chain = new Stack<string>();
        for (string p = absolute; !String.IsNullOrEmpty(p); p = Path.GetDirectoryName(p)) chain.Push(p);
        foreach (string p in chain) {
            uint attributes = GetFileAttributes(p);
            if (attributes == UInt32.MaxValue) {
                int error = Marshal.GetLastWin32Error();
                Require(error == 2 || error == 3, p);
            }
            else Require((attributes & (uint)FileAttributes.ReparsePoint) == 0, p);
        }
    }

    internal static FileStream OpenVerified(string file, string sha)
    {
        string path = Path.Combine(Payload, file);
        CheckLocal(path);
        var stream = File.Open(path, FileMode.Open, FileAccess.Read, FileShare.Read);
        try {
            Require(Hash(stream) == sha, file);
            stream.Position = 0;
            return stream;
        }
        catch { stream.Dispose(); throw; }
    }

    // Inspect x64 shared frameworks without running a PATH-selected dotnet.exe.
    internal static bool HasDesktop()
    {
        var roots = new List<string> {
            Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.ProgramFiles), "dotnet") };
        using (var machine = RegistryKey.OpenBaseKey(RegistryHive.LocalMachine, RegistryView.Registry64))
        using (var key = machine.OpenSubKey(@"SOFTWARE\dotnet\Setup\InstalledVersions\x64"))
        {
            string root = key == null ? null : key.GetValue("InstallLocation") as string;
            if (!String.IsNullOrWhiteSpace(root) && Path.IsPathRooted(root)) roots.Add(root);
        }
        foreach (var root in roots)
            if (File.Exists(Path.Combine(root, "dotnet.exe"))
                && Installed(root, "Microsoft.NETCore.App", "coreclr.dll")
                && Installed(root, "Microsoft.WindowsDesktop.App", "PresentationFramework.dll")) return true;
        return false;
    }

    private static bool Installed(string root, string family, string binary)
    {
        string folder = Path.Combine(root, "shared", family);
        if (!Directory.Exists(folder)) return false;
        foreach (string dir in Directory.EnumerateDirectories(folder, "9.0.*")) {
            Version version;
            if (Version.TryParse(Path.GetFileName(dir), out version) && version.Major == 9 &&
                version.Minor == 0 && version.Build >= 0 && File.Exists(Path.Combine(dir, binary))) return true;
        }
        return false;
    }

    internal static void MicrosoftRuntime()
    {
        // The user explicitly selected the Microsoft installer. Keep the
        // hash-verified input locked against replacement until it exits.
        using (var input = OpenVerified(Pins.NetFile, Pins.NetHash))
        using (var process = Process.Start(new ProcessStartInfo(input.Name) {
            UseShellExecute = true, WorkingDirectory = Payload
        })) {
            process.WaitForExit();
            if (process.ExitCode == 3010 || process.ExitCode == 1641)
                throw new InvalidOperationException(T("Herstart Windows en open Setup opnieuw.",
                                                     "Restart Windows and open Setup again."));
            if (process.ExitCode != 0 || !HasDesktop())
                throw new InvalidOperationException(T("De Microsoft-installatie is niet voltooid.",
                                                     "Microsoft setup did not complete."));
        }
    }

    internal static void Extract(string stage, Action<int> progress)
    {
        using (var manifest = OpenVerified("files.tsv", Pins.Manifest))
        using (var reader = new StreamReader(manifest, Encoding.UTF8, true))
        using (var program = OpenVerified("Studio.zip", Pins.AppHash))
        using (var models = OpenVerified(Pins.BlenderRoot + ".zip", Pins.BlenderHash))
        using (var app = new ZipArchive(program, ZipArchiveMode.Read))
        using (var blender = new ZipArchive(models, ZipArchiveMode.Read))
        {
            var names = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
            string prefix = stage + Path.DirectorySeparatorChar;
            string line;
            int last = -1;
            while ((line = reader.ReadLine()) != null) {
                var fields = line.Split('\t');
                Require(fields.Length == 5 && (fields[2] == "S" || fields[2] == "B"), "files.tsv");
                string relative = fields[4];
                Require(!Path.IsPathRooted(relative) && relative.IndexOf(':') < 0 && relative.IndexOf('\\') < 0,
                        relative);
                string target = Path.GetFullPath(Path.Combine(stage, relative));
                Require(target.StartsWith(prefix, StringComparison.OrdinalIgnoreCase) && names.Add(target)
                        && target.Length < 248, relative);
                var entry = (fields[2] == "S" ? app : blender).GetEntry(fields[3]);
                Require(entry != null && entry.Length == Int64.Parse(fields[1], CultureInfo.InvariantCulture), relative);
                string directory = Path.GetDirectoryName(target);
                CheckLocal(directory);
                Directory.CreateDirectory(directory);
                CheckLocal(directory);
                using (var source = entry.Open())
                using (var output = new FileStream(target, FileMode.CreateNew, FileAccess.ReadWrite, FileShare.None)) {
                    source.CopyTo(output);
                    Require(output.Length == entry.Length && Hash(output) == fields[0], relative);
                }
                int percent = 100 * names.Count / Pins.Count;
                if (percent != last) { last = percent; progress(percent); }
            }
            Require(names.Count == Pins.Count && File.Exists(Path.Combine(stage, "SlySdk.exe"))
                    && File.Exists(Path.Combine(stage, "Blender", "blender.exe")), "files.tsv");
        }
    }

    private static void StageCheck(string destination, Action<int> progress)
    {
        CheckLocal(destination);
        Require(!Directory.Exists(destination) && !File.Exists(destination),
                T("bestaande map. De eerdere installatie blijft behouden.", "existing folder. The earlier copy was preserved."));
        string parent = Path.GetDirectoryName(destination);
        string stage = Path.Combine(parent, ".sf-new-" + Guid.NewGuid().ToString("N"));
        Require(Math.Max(stage.Length, destination.Length) + Pins.Longest + 1 < 248,
                T("de lengte van het installatiepad", "installation path length"));
        Require(new DriveInfo(Path.GetPathRoot(destination)).AvailableFreeSpace > Pins.Space, T("vrije schijfruimte", "available disk space"));
        Directory.CreateDirectory(parent);
        CheckLocal(parent);
        Require(!Directory.Exists(stage) && !File.Exists(stage), stage);
        Directory.CreateDirectory(stage);
        try {
            CheckLocal(stage);
            Extract(stage, progress);
            CheckLocal(parent);
            Directory.Move(stage, destination);
        }
        catch (Exception issue) {
            // No recursive deletion, replacement, registry update or rollback of another install.
            throw new InvalidOperationException(issue.Message + Environment.NewLine +
                T("De aparte tijdelijke map is ", "The separate staging folder is ") + stage, issue);
        }
    }

    internal static Task Apply(StudioMaintenance install, bool menu, bool desktop, IProgress<int> progress)
    {
        // The Windows shortcut COM objects and the CI entry point both use STA.
        var done = new TaskCompletionSource<bool>();
        var worker = new System.Threading.Thread(delegate() {
            try {
                install.Install(menu, desktop, progress.Report, Extract);
                done.SetResult(true);
            }
            catch (Exception problem) { done.SetException(problem); }
        });
        worker.SetApartmentState(System.Threading.ApartmentState.STA);
        worker.Start();
        return done.Task;
    }

    // Managed updates use the same transaction and verified payload as the
    // interactive installer. No first install, prerequisite install, shortcut
    // creation or arbitrary destination is allowed on this path.
    internal static int UpdateExisting(StudioMaintenance install, bool runtimePresent, bool verifyOnly,
                                       Action<string, Action<int>> extract)
    {
        if (!install.Updating) return 3;
        if (!runtimePresent) return 4;
        install.Preflight();
        if (!verifyOnly) install.Install(false, false, delegate { }, extract);
        return 0;
    }

    [STAThread]
    public static int Main(string[] args)
    {
        SetDefaultDllDirectories(0x800);
        if (args.Length == 1 && args[0] == "--remove-worker") return StudioMaintenance.Uninstall(true);
        if (String.Equals(Path.GetFileName(Application.ExecutablePath), StudioMaintenance.Uninstaller,
                          StringComparison.OrdinalIgnoreCase))
            return args.Length == 0 ? StudioMaintenance.Uninstall(false) : 2;
        if (args.Length == 1 && (args[0] == "--update-current-user" || args[0] == "--check-current-user")) {
            try {
                return UpdateExisting(StudioMaintenance.Current(), HasDesktop(),
                                      args[0] == "--check-current-user", Extract);
            }
            catch (Exception problem) {
                Console.Error.WriteLine(problem.Message);
                return 1;
            }
        }
        if (args.Length != 0) {
            if (args.Length != 1 || (args[0] != "--stage-check" && args[0] != "--layout-check") ||
                Environment.GetEnvironmentVariable("GITHUB_ACTIONS") != "true" ||
                Environment.GetEnvironmentVariable("RUNNER_ENVIRONMENT") != "github-hosted") return 2;
            try {
                if (args[0] == "--layout-check") {
                    string temp = Environment.GetEnvironmentVariable("RUNNER_TEMP");
                    if (String.IsNullOrWhiteSpace(temp) || !Path.IsPathRooted(temp) || !Directory.Exists(temp)) return 2;
                    string views = Path.Combine(temp, "workbench", "setup-views");
                    CheckLocal(views);
                    if (File.Exists(views) || Directory.Exists(views)) return 2;
                    Directory.CreateDirectory(views);
                    CheckLocal(views);
                    PreviewWindow.EnableDisplayScaling();
                    Application.EnableVisualStyles();
                    Application.SetCompatibleTextRenderingDefault(false);
                    PreviewWindow.CheckLayout(views);
                    return 0;
                }
                string stage = Path.Combine(Environment.GetEnvironmentVariable("RUNNER_TEMP"), "workbench", "stage-check");
                StageCheck(stage, delegate(int value) {});
                return 0;
            }
            catch (Exception issue) { Console.Error.WriteLine(issue); return 1; }
        }
        PreviewWindow.EnableDisplayScaling();
        Application.EnableVisualStyles();
        Application.SetCompatibleTextRenderingDefault(false);
        try { Application.Run(new PreviewWindow(StudioMaintenance.Current())); }
        catch (Exception issue) {
            MessageBox.Show(issue.Message, Label, MessageBoxButtons.OK, MessageBoxIcon.Warning);
            return 1;
        }
        return 0;
    }
}

internal sealed class PreviewWindow : Form
{
    private static readonly Color Ink = Color.FromArgb(11, 19, 32);
    private static readonly Color Card = Color.FromArgb(24, 40, 62);
    private static readonly Color Pale = Color.FromArgb(240, 246, 255);
    private static readonly Color Muted = Color.FromArgb(178, 199, 222);
    private static readonly Color Sky = Color.FromArgb(110, 198, 255);
    private static readonly Color Gold = Color.FromArgb(255, 202, 97);
    private static readonly Color Border = Color.FromArgb(65, 92, 123);
    private static readonly Color Mint = Color.FromArgb(114, 226, 190);
    private static string T(string nl, string en) { return OfflineSetup.T(nl, en); }

    [DllImport("user32.dll")]
    private static extern bool SetProcessDpiAwarenessContext(IntPtr context);
    [DllImport("user32.dll")]
    private static extern bool SetProcessDPIAware();
    [DllImport("dwmapi.dll")]
    private static extern int DwmSetWindowAttribute(IntPtr window, int attribute, ref int enabled, int bytes);

    internal static void EnableDisplayScaling()
    {
        try { if (SetProcessDpiAwarenessContext(new IntPtr(-4))) return; }
        catch (EntryPointNotFoundException) { }
        SetProcessDPIAware();
    }

    protected override void OnHandleCreated(EventArgs e)
    {
        base.OnHandleCreated(e);
        if (SystemInformation.HighContrast) return;
        // Let supported Windows versions match the title bar to the user's theme.
        int dark = 1;
        try { DwmSetWindowAttribute(Handle, 20, ref dark, sizeof(int)); }
        catch (DllNotFoundException) { }
        catch (EntryPointNotFoundException) { }
    }

    private sealed class Banner : Panel
    {
        internal Icon Mark;
        internal Rectangle MarkBounds;

        internal Banner() { DoubleBuffered = true; ResizeRedraw = true; }
        protected override void OnPaintBackground(PaintEventArgs e)
        {
            if (Width == 0 || Height == 0) return;
            var g = e.Graphics;
            using (var wash = new System.Drawing.Drawing2D.LinearGradientBrush(ClientRectangle,
                Color.FromArgb(31, 62, 96), Color.FromArgb(17, 29, 48), 10f))
                g.FillRectangle(wash, ClientRectangle);
            g.SmoothingMode = System.Drawing.Drawing2D.SmoothingMode.AntiAlias;
            using (var line = new Pen(Color.FromArgb(47, 128, 200, 255), Math.Max(1f, Height / 80f)))
                for (int i = 0; i < 3; i++)
                    g.DrawLine(line, Width - Height * (1.7f + i * .18f), Height,
                                Width - Height * (.9f + i * .18f), 0);
            using (var accent = new SolidBrush(Gold))
                g.FillRectangle(accent, 0, 0, Math.Max(3, Height / 24), Height);
            if (MarkBounds.IsEmpty) return;
            if (Mark != null) g.DrawIcon(Mark, MarkBounds);
            else {
                // Compact forge insignia for builds without an embedded app icon.
                int x = MarkBounds.Left, y = MarkBounds.Top, s = MarkBounds.Width;
                using (var edge = new Pen(Gold, s / 13f)) {
                    g.DrawPolygon(edge, new[] { new Point(x+s/2,y+s/12), new Point(x+s*11/12,y+s/2),
                        new Point(x+s/2,y+s*11/12), new Point(x+s/12,y+s/2) });
                    edge.Color = Sky;
                    g.DrawLines(edge, new[] { new Point(x+s*3/5,y+s/3), new Point(x+s*2/5,y+s/2),
                        new Point(x+s*3/5,y+s/2), new Point(x+s*2/5,y+s*2/3) });
                }
            }
        }
        protected override void Dispose(bool disposing)
        {
            if (disposing && Mark != null) { Mark.Dispose(); Mark = null; }
            base.Dispose(disposing);
        }
    }

    private sealed class Track : Control
    {
        internal int Percent;
        internal Track()
        {
            DoubleBuffered = true;
            ResizeRedraw = true;
            TabStop = false;
            SetStyle(ControlStyles.Selectable, false);
            AccessibleRole = AccessibleRole.ProgressBar;
        }
        protected override void OnPaint(PaintEventArgs e)
        {
            if (Width <= 0 || Height <= 0) return;
            e.Graphics.Clear(Color.FromArgb(43, 61, 84));
            if (Percent == 0) return;
            using (var fill = new System.Drawing.Drawing2D.LinearGradientBrush(ClientRectangle,
                Sky, Percent == 100 ? Mint : Gold, 0f))
                e.Graphics.FillRectangle(fill, 0, 0, Math.Max(1, Width * Percent / 100), Height);
        }
    }

    private enum Phase { Ready, Runtime, Installing, Complete, Interrupted }
    private Phase phase;
    private readonly Panel canvas = new Panel { Dock = DockStyle.Fill };
    private readonly Panel scroll = new Panel { AutoScroll = true };
    private readonly Panel page = new Panel();
    private readonly Banner hero = new Banner();
    private readonly Panel folder = new Panel { BackColor = Card };
    private readonly Panel footer = new Panel { BackColor = Color.FromArgb(16, 29, 47) };
    private readonly Label title = Line(Pale), edition = Line(Gold), intro = Line(Pale);
    private readonly Label caption = Line(Sky), size = Line(Muted), location = Line(Pale), note = Line(Muted);
    private readonly Label status = Line(Pale), value = Line(Gold);
    private readonly Track bar = new Track();
    // WinForms derives disabled text from the Windows control colour. It can
    // become nearly black on this surface. Keep native behaviour and mnemonics
    // for enabled controls and use the panel palette while they are locked.
    private sealed class SetupOption : CheckBox
    {
        protected override void OnPaint(PaintEventArgs e)
        {
            if (Enabled) { base.OnPaint(e); return; }
            var g = e.Graphics;
            g.Clear(BackColor);
            int side = Math.Max(12, Font.Height * 2 / 3);
            int top = (Height - side) / 2;
            using (var fill = new SolidBrush(Card))
            using (var pen = new Pen(Muted, Math.Max(1f, side / 10f))) {
                g.FillRectangle(fill, 1, top, side, side);
                g.DrawRectangle(pen, 1, top, side - 1, side - 1);
                if (Checked) g.DrawLines(pen, new[] {
                    new Point(1 + side / 5, top + side / 2),
                    new Point(1 + side * 2 / 5, top + side * 7 / 10),
                    new Point(1 + side * 4 / 5, top + side / 4) });
            }
            int inset = side + Font.Height / 3;
            TextRenderer.DrawText(g, Text, Font, new Rectangle(inset, 0, Math.Max(0, Width - inset), Height),
                Muted, TextFormatFlags.VerticalCenter | TextFormatFlags.SingleLine |
                       TextFormatFlags.HidePrefix | TextFormatFlags.NoPadding);
        }
    }

    private sealed class SetupButton : Button
    {
        protected override void OnPaint(PaintEventArgs e)
        {
            if (Enabled) { base.OnPaint(e); return; }
            e.Graphics.Clear(Card);
            using (var pen = new Pen(Border))
                e.Graphics.DrawRectangle(pen, 0, 0, Width - 1, Height - 1);
            TextRenderer.DrawText(e.Graphics, Text, Font, ClientRectangle, Muted,
                TextFormatFlags.VerticalCenter | TextFormatFlags.HorizontalCenter |
                TextFormatFlags.SingleLine | TextFormatFlags.HidePrefix);
        }
    }

    private readonly CheckBox link = new SetupOption { Checked = true, ForeColor = Pale, AutoSize = false };
    private readonly CheckBox desktopLink = new SetupOption { ForeColor = Pale, AutoSize = false };
    private readonly Button start = ActionButton(true), close = ActionButton(false), language = ActionButton(false);
    private readonly Dictionary<int, Font> fonts = new Dictionary<int, Font>();
    private readonly StudioMaintenance maintenance;
    private readonly bool updating, canMenu, canDesktop;
    private readonly string displayPath;
    private readonly bool layoutOnly;
    private bool desktop, busy, finished, layingOut;
    private float zoom;

    private static Label Line(Color color)
    {
        return new Label { ForeColor = color, BackColor = Color.Transparent, AutoSize = false,
                           TextAlign = ContentAlignment.MiddleLeft, UseMnemonic = false };
    }

    private static Button ActionButton(bool primary)
    {
        var button = new SetupButton { FlatStyle = FlatStyle.Flat, UseVisualStyleBackColor = false,
            Cursor = Cursors.Hand, BackColor = primary ? Gold : Card, ForeColor = primary ? Ink : Pale };
        button.FlatAppearance.BorderSize = primary ? 0 : 1;
        button.FlatAppearance.BorderColor = Border;
        button.FlatAppearance.MouseOverBackColor = primary ? Color.FromArgb(255, 221, 143) : Color.FromArgb(40, 66, 99);
        button.FlatAppearance.MouseDownBackColor = primary ? Color.FromArgb(244, 179, 61) : Color.FromArgb(31, 53, 83);
        return button;
    }

    internal PreviewWindow(StudioMaintenance plan) : this(0, OfflineSetup.HasDesktop(), plan.Root,
        plan.Updating, plan.MenuAvailable, plan.DesktopAvailable)
    {
        maintenance = plan;
    }

    private PreviewWindow(int testDpi, bool available, string path, bool update = false,
                          bool menuAvailable = true, bool desktopAvailable = true)
    {
        layoutOnly = testDpi > 0;
        updating = update;
        canMenu = menuAvailable;
        canDesktop = desktopAvailable;
        link.Checked = canMenu;
        desktop = available;
        displayPath = path;
        AutoScaleMode = AutoScaleMode.None;
        BackColor = Ink;
        DoubleBuffered = true;
        MaximizeBox = false;
        StartPosition = layoutOnly ? FormStartPosition.Manual : FormStartPosition.CenterScreen;
        if (layoutOnly) { ShowInTaskbar = false; Location = new Point(-16000, -16000); }
        using (var input = typeof(PreviewWindow).Assembly.GetManifestResourceStream("SlyForge.ico"))
            if (input != null) {
                using (var icon = new Icon(input, 64, 64)) hero.Mark = (Icon)icon.Clone();
                Icon = hero.Mark;
            }
        title.Text = "SlyForge Studio";
        edition.Text = "v" + Pins.Version + "    /    " + Pins.ShortRevision;
        value.TextAlign = size.TextAlign = ContentAlignment.MiddleRight;
        link.UseVisualStyleBackColor = false;
        link.BackColor = Ink;
        link.Cursor = Cursors.Hand;
        desktopLink.UseVisualStyleBackColor = false;
        desktopLink.BackColor = Ink;
        desktopLink.Cursor = Cursors.Hand;
        Controls.Add(canvas);
        canvas.Controls.AddRange(new Control[] { scroll, footer });
        scroll.Controls.Add(page);
        page.Controls.AddRange(new Control[] { hero, intro, folder, note, link, desktopLink });
        hero.Controls.AddRange(new Control[] { title, edition, language });
        folder.Controls.AddRange(new Control[] { caption, size, location });
        footer.Controls.AddRange(new Control[] { status, value, bar, close, start });
        scroll.TabIndex = 0; footer.TabIndex = 1; hero.TabIndex = 0; link.TabIndex = 1; desktopLink.TabIndex = 2;
        language.TabIndex = 0; close.TabIndex = 0; start.TabIndex = 1;
        AcceptButton = start;
        CancelButton = close;
        language.Enter += delegate { scroll.ScrollControlIntoView(language); };
        link.Enter += delegate { scroll.ScrollControlIntoView(link); };
        desktopLink.Enter += delegate { scroll.ScrollControlIntoView(desktopLink); };
        language.Click += delegate {
            OfflineSetup.Dutch = !OfflineSetup.Dutch;
            RefreshCopy();
            language.Focus();
        };
        // Diagnostic windows deliberately have no installation or launch handler.
        if (!layoutOnly) start.Click += Begin;
        close.Click += delegate { Close(); };
        FormClosing += delegate(object sender, FormClosingEventArgs e) { e.Cancel = busy; };
        Shown += delegate { start.Focus(); };
        if (testDpi == 0)
            using (var screen = Graphics.FromHwnd(IntPtr.Zero)) testDpi = (int)Math.Round(screen.DpiX);
        Rectangle area = Screen.FromPoint(Cursor.Position).WorkingArea;
        SetMetrics(testDpi, area);
        ClientSize = layoutOnly ? new Size(Px(640), Px(552)) :
            new Size(Math.Min(Px(640), area.Width - Px(36)), Math.Min(Px(552), area.Height - Px(66)));
        canvas.ClientSizeChanged += delegate { Arrange(); };
        RefreshCopy();
    }

    private int Px(int units) { return (int)Math.Round(units * zoom); }

    private Font Typeface(int units, bool bold)
    {
        int pixels = Px(units), key = bold ? -pixels : pixels;
        Font font;
        if (!fonts.TryGetValue(key, out font)) {
            font = new Font("Segoe UI", pixels, bold ? FontStyle.Bold : FontStyle.Regular, GraphicsUnit.Pixel);
            fonts.Add(key, font);
        }
        return font;
    }

    private void SetMetrics(int dpi, Rectangle area)
    {
        float factor = dpi / 96f;
        if (!layoutOnly) {
            // Keep the action row on screen even on high-zoom laptop displays.
            float fit = Math.Min((area.Width - 36 * factor) / 360f, (area.Height - 66 * factor) / 316f);
            factor = Math.Min(factor, fit);
        }
        zoom = Math.Max(1f, factor);
        Font = Typeface(15, false);
        title.Font = Typeface(24, true);
        edition.Font = caption.Font = language.Font = Typeface(12, true);
        size.Font = note.Font = status.Font = Typeface(14, false);
        value.Font = start.Font = close.Font = Typeface(15, true);
        MaximumSize = Size.Empty;
        MinimumSize = SizeFromClientSize(new Size(Px(360), Px(316)));
        MaximumSize = SizeFromClientSize(new Size(Px(790), Px(590)));
    }

    protected override void Dispose(bool disposing)
    {
        base.Dispose(disposing);
        if (disposing) { foreach (var item in fonts.Values) item.Dispose(); fonts.Clear(); }
    }

    protected override void WndProc(ref Message m)
    {
        if (m.Msg == 0x02E0 && !layoutOnly && zoom > 0 && m.LParam != IntPtr.Zero) {
            // WM_DPICHANGED supplies the recommended window rectangle, in pixels.
            int x = Marshal.ReadInt32(m.LParam), y = Marshal.ReadInt32(m.LParam, 4);
            Rectangle suggested = Rectangle.FromLTRB(x, y, Marshal.ReadInt32(m.LParam, 8), Marshal.ReadInt32(m.LParam, 12));
            Rectangle area = Screen.FromRectangle(suggested).WorkingArea;
            SetMetrics((int)(m.WParam.ToInt64() & 65535), area);
            int width = Math.Min(Math.Max(suggested.Width, MinimumSize.Width), area.Width);
            int height = Math.Min(Math.Max(suggested.Height, MinimumSize.Height), area.Height);
            SetBounds(Math.Max(area.Left, Math.Min(x, area.Right - width)),
                      Math.Max(area.Top, Math.Min(y, area.Bottom - height)), width, height);
            Arrange();
            m.Result = IntPtr.Zero;
            return;
        }
        base.WndProc(ref m);
    }

    private void RefreshCopy()
    {
        Text = "SlyForge Studio  ·  " + T("Installatie", "Setup");
        language.Text = T("&EN", "&NL");
        language.AccessibleName = T("Switch to English", "Overschakelen naar Nederlands");
        intro.Text = updating ?
            T("Werk Studio op deze locatie bij. Sluit Studio, Blender en alle testvensters voordat je begint.",
              "Update Studio in this folder. Close Studio, Blender and all playtest windows before you begin.") :
            T("Installeer Studio, Blender 4.5.18 en de testomgeving. Om te spelen heb je eigen speldata nodig.",
              "Install Studio, Blender 4.5.18 and the playtest host. To play, you need your own game data.");
        caption.Text = T("INSTALLATIEMAP", "INSTALL FOLDER");
        decimal gb = Math.Ceiling(Pins.Space / 100000000m) / 10m;
        size.Text = gb.ToString("0.0", CultureInfo.GetCultureInfo(T("nl-NL", "en-US"))) +
            T(" GB vrije schijfruimte", " GB free disk space");
        location.AccessibleName = displayPath;
        note.Text = updating ?
            T("Je projecten en koppelingen blijven behouden. De vorige versie gaat naar een herstelmap.",
              "Your projects and shortcuts stay in place. The previous version goes into a recovery folder.") :
            T("Je kunt Studio later via Windows-instellingen onder Apps verwijderen.",
              "You can remove Studio later under Apps in Windows Settings.");
        link.Text = canMenu ? T("Koppeling in het &startmenu toevoegen", "Add a &Start menu shortcut") :
            T("Startmenu blijft ongewijzigd", "Start menu left unchanged");
        desktopLink.Text = canDesktop ? T("&Bureaubladkoppeling toevoegen", "Add a &desktop shortcut") :
            T("Bureaublad blijft ongewijzigd", "Desktop left unchanged");
        close.Text = T("Sl&uiten", "&Close");
        start.Text = finished ? T("Studio &openen", "&Open Studio") :
                     busy ? T("Bezig…", "Working…") : updating ? T("Bij&werken", "&Update") : T("&Installeren", "&Install");
        language.Enabled = close.Enabled = start.Enabled = !busy;
        desktopLink.Enabled = canDesktop && !busy && !finished;
        link.Enabled = canMenu && !busy && !finished;
        start.BackColor = busy ? Border : Gold;
        bar.AccessibleName = T("Voortgang van de installatie", "Installation progress");
        status.ForeColor = phase == Phase.Interrupted ? Gold : finished ? Mint : Pale;
        switch (phase) {
            case Phase.Runtime:
                status.Text = T("Microsoft-installatieprogramma controleren en openen…",
                                "Checking and opening Microsoft setup…");
                break;
            case Phase.Installing:
                status.Text = T("Bestanden controleren en installeren…", "Verifying and installing files…");
                break;
            case Phase.Complete:
                status.Text = T("Studio is geïnstalleerd en klaar voor gebruik.", "Studio is installed and ready to use.");
                break;
            case Phase.Interrupted:
                status.Text = T("Installatie gestopt. Controleer de melding en probeer opnieuw.",
                                "Setup stopped. Check the message and try again.");
                break;
            default:
                status.Text = desktop ? T(".NET 9 Desktop is aanwezig.", ".NET 9 Desktop is available.") :
                    T(".NET 9 Desktop ontbreekt. Je kunt het meegeleverde installatieprogramma straks openen.",
                      ".NET 9 Desktop is missing. You can open the included installer in the next step.");
                break;
        }
        SetProgress(finished ? 100 : phase == Phase.Installing ? bar.Percent : 0);
        Arrange();
    }

    private void SetProgress(int percent)
    {
        bar.Percent = Math.Min(100, Math.Max(0, percent));
        value.Text = bar.Percent.ToString(CultureInfo.InvariantCulture) + "%";
        value.ForeColor = finished ? Mint : Gold;
        bar.AccessibleDescription = value.Text;
        bar.Invalidate();
    }

    private static int OneLine(Control c)
    {
        return TextRenderer.MeasureText(c.Text, c.Font, Size.Empty, TextFormatFlags.SingleLine |
            (c is Label ? TextFormatFlags.NoPrefix : TextFormatFlags.Default)).Width;
    }

    private int Paragraph(Label label, int x, int top, int width)
    {
        int height = label.GetPreferredSize(new Size(width, 0)).Height + Px(4);
        label.SetBounds(x, top, width, height);
        return label.Bottom;
    }

    // Prefer a folder boundary, but also handle long account names without
    // splitting a surrogate pair. The accessible name retains the exact path.
    private string WrapPath(int width)
    {
        var result = new StringBuilder();
        var elements = StringInfo.GetTextElementEnumerator(displayPath);
        string current = "";
        while (elements.MoveNext()) {
            string glyph = elements.GetTextElement();
            var proposed = current + glyph;
            if (current.Length > 0 && TextRenderer.MeasureText(proposed, location.Font, Size.Empty,
                TextFormatFlags.SingleLine | TextFormatFlags.NoPrefix).Width > width - Px(5)) {
                int end = current.LastIndexOf('\\') + 1;
                if (end < current.Length / 3 || end == 0) end = current.Length;
                result.AppendLine(current.Substring(0, end));
                current = current.Substring(end);
            }
            current += glyph;
        }
        return result.Append(current).ToString();
    }

    private int LayoutPage(int width)
    {
        bool compact = width < Px(510) || canvas.Height < Px(460);
        int edge = Px(compact ? 16 : 28), space = Px(compact ? 10 : 16);
        int w = width - 2 * edge, bannerHeight = Px(compact ? 80 : 98);
        hero.SetBounds(0, 0, width, bannerHeight);
        int mark = Px(compact ? 44 : 60);
        hero.MarkBounds = new Rectangle(edge, (bannerHeight - mark) / 2, mark, mark);
        int textLeft = hero.MarkBounds.Right + Px(compact ? 10 : 16);
        language.SetBounds(width - edge - Px(46), (bannerHeight - Px(34)) / 2, Px(46), Px(34));
        int titleWidth = language.Left - textLeft - Px(6);
        title.SetBounds(textLeft, bannerHeight / 2 - Px(28), titleWidth, Px(35));
        edition.SetBounds(textLeft + Px(2), title.Bottom, titleWidth - Px(2), Px(22));
        hero.Invalidate();
        int y = Paragraph(intro, edge, bannerHeight + space, w) + space;
        int inset = Px(compact ? 12 : 17);
        int inner = w - 2 * inset;
        int tail = OneLine(size) + Px(4);
        size.SetBounds(w - inset - tail, inset - Px(3), tail, Px(22));
        caption.SetBounds(inset, size.Top, inner - tail - Px(4), size.Height);
        location.Text = WrapPath(inner);
        int cardHeight = Paragraph(location, inset, size.Bottom + Px(4), inner) + inset - Px(2);
        folder.SetBounds(edge, y, w, cardHeight);
        y = Paragraph(note, edge, folder.Bottom + Px(9), w) + Px(compact ? 6 : 12);
        link.SetBounds(edge, y, w, Math.Max(Px(30), link.GetPreferredSize(new Size(w, 0)).Height + Px(3)));
        desktopLink.SetBounds(edge, link.Bottom + Px(2), w,
            Math.Max(Px(30), desktopLink.GetPreferredSize(new Size(w, 0)).Height + Px(3)));
        return desktopLink.Bottom + space;
    }

    private void Arrange()
    {
        if (layingOut || zoom == 0 || canvas.Width < Px(300) || canvas.Height < Px(240)) return;
        layingOut = true;
        canvas.SuspendLayout();
        scroll.SuspendLayout();
        try {
            int width = canvas.Width;
            bool compact = width < Px(510) || canvas.Height < Px(460);
            int pad = Px(compact ? 16 : 28), gap = Px(compact ? 12 : 18);
            int inside = width - 2 * pad;
            bool progress = phase == Phase.Installing || phase == Phase.Complete;
            value.Visible = bar.Visible = progress;
            int y = Paragraph(status, pad, gap, inside - (progress ? Px(63) : 0));
            value.SetBounds(width - pad - Px(56), gap, Px(56), status.Height);
            if (progress) {
                bar.SetBounds(pad, y + Px(8), inside, Px(6));
                y = bar.Bottom;
            }
            int action = Math.Max(Px(142), OneLine(start) + Px(32));
            int secondary = Math.Max(Px(98), OneLine(close) + Px(24));
            start.SetBounds(width - pad - action, y + gap, action, Px(43));
            close.SetBounds(start.Left - Px(12) - secondary, start.Top, secondary, start.Height);
            int bottom = start.Bottom + gap;
            footer.SetBounds(0, canvas.Height - bottom, width, bottom);
            scroll.AutoScrollPosition = Point.Empty;
            scroll.SetBounds(0, 0, width, footer.Top);
            int height = LayoutPage(width);
            if (height > scroll.Height) {
                width -= Math.Max(SystemInformation.VerticalScrollBarWidth, Px(20)) + 2;
                height = LayoutPage(width);
            }
            page.SetBounds(0, 0, width, height);
            scroll.AutoScrollMinSize = new Size(0, height);
        }
        finally {
            scroll.ResumeLayout(true);
            canvas.ResumeLayout(true);
            layingOut = false;
        }
    }

    private async void Begin(object sender, EventArgs args)
    {
        if (busy) return;
        if (finished) {
            try {
                string studio = Path.Combine(displayPath, "SlySdk.exe");
                OfflineSetup.CheckLocal(studio);
                using (var started = Process.Start(new ProcessStartInfo(studio) {
                    WorkingDirectory = displayPath, UseShellExecute = false })) {
                    if (started == null) throw new IOException(studio);
                }
                Close();
            }
            catch (Exception issue) {
                MessageBox.Show(this, T(
                    "Studio is geïnstalleerd, maar kon niet starten. Probeer het opnieuw of open Studio later via het startmenu.",
                    "Studio is installed, but could not start. Try again or open Studio later from the Start menu.")
                    + Environment.NewLine + issue.Message, Text, MessageBoxButtons.OK, MessageBoxIcon.Warning);
            }
            return;
        }
        busy = true;
        phase = Phase.Ready;
        RefreshCopy();
        try {
            maintenance.Preflight();
            if (!OfflineSetup.HasDesktop()) {
                string request = T("Microsoft .NET 9 Desktop x64 ontbreekt. Wil je het meegeleverde Microsoft-installatieprogramma openen? Dit kan Windows wijzigen en om beheerdersrechten vragen.",
                    "Microsoft .NET 9 Desktop x64 is missing. Open the included Microsoft installer? This can change Windows and request administrator privileges.");
                if (MessageBox.Show(this, request, Text, MessageBoxButtons.YesNo, MessageBoxIcon.Question,
                                    MessageBoxDefaultButton.Button2) != DialogResult.Yes) return;
                phase = Phase.Runtime;
                RefreshCopy();
                await Task.Run((Action)OfflineSetup.MicrosoftRuntime);
            }
            desktop = true;
            phase = Phase.Installing;
            RefreshCopy();
            IProgress<int> progress = new Progress<int>(p => { if (phase == Phase.Installing) SetProgress(p); });
            bool menu = link.Checked, onDesktop = desktopLink.Checked;
            await OfflineSetup.Apply(maintenance, menu, onDesktop, progress);
            finished = true;
            phase = Phase.Complete;
            if (maintenance.Backup != null)
                MessageBox.Show(this, T("De vorige map is bewaard in ", "The previous folder was kept in ") +
                    maintenance.Backup, Text, MessageBoxButtons.OK, MessageBoxIcon.Information);
        }
        catch (Exception issue) {
            phase = Phase.Interrupted;
            RefreshCopy();
            MessageBox.Show(this, issue.Message, Text, MessageBoxButtons.OK, MessageBoxIcon.Warning);
        }
        finally { busy = false; RefreshCopy(); start.Focus(); }
    }

    private static void Verify(bool ok, string detail)
    {
        if (!ok) throw new InvalidDataException("Setup layout: " + detail);
    }

    private void CheckChildren(Control parent)
    {
        var siblings = new List<Control>();
        foreach (Control child in parent.Controls) {
            if (!child.Visible) continue;
            string detail = child.GetType().Name + " " + child.Text + " " + child.Bounds;
            Verify(child.IsHandleCreated && child.Width > 0 && child.Height > 0, "missing " + detail);
            if (child == page)
                Verify(child.Left == 0 && child.Right <= scroll.ClientSize.Width, "horizontal overflow");
            else Verify(parent.ClientRectangle.Contains(child.Bounds), "outside parent " + detail);
            foreach (var other in siblings)
                Verify(!other.Bounds.IntersectsWith(child.Bounds), "overlap " + detail + " / " + other.Text);
            siblings.Add(child);
            if (child is Label) {
                Size preferred = child.GetPreferredSize(new Size(child.Width, 0));
                Verify(preferred.Height <= child.Height && preferred.Width <= child.Width, "clipped text " + detail);
            }
            if (child is Button || child is CheckBox) {
                int room = child is CheckBox ? Math.Max(SystemInformation.MenuCheckSize.Width, Px(14)) + Px(5) : Px(8);
                Verify(OneLine(child) + room <= child.Width && child.Font.Height + Px(4) <= child.Height,
                       "clipped control " + detail);
                Verify(child.TabStop && child.CanSelect == child.Enabled, "keyboard " + detail);
                if (!child.Enabled) {
                    // Measure the caption itself, excluding a checkbox and borders.
                    using (var image = new Bitmap(child.Width, child.Height)) {
                        child.DrawToBitmap(image, child.ClientRectangle);
                        int light = 0, left = child is CheckBox ? child.Font.Height + 4 : 3;
                        for (int y = 2; y < image.Height - 2; ++y)
                            for (int x = left; x < image.Width - 2; ++x)
                                if (image.GetPixel(x, y).G >= 150) ++light;
                        Verify(light >= 10, "unreadable disabled text " + detail);
                    }
                }
            }
            CheckChildren(child);
        }
    }

    private void Snapshot(string directory, string name, int width, int height, Phase state, bool available)
    {
        ClientSize = new Size(Px(width), Px(height));
        desktop = available;
        phase = state;
        busy = state == Phase.Installing || state == Phase.Runtime;
        finished = state == Phase.Complete;
        RefreshCopy();
        if (state == Phase.Installing) SetProgress(64);
        PerformLayout();
        Application.DoEvents();
        Verify(Visible && canvas.Visible && footer.Visible && start.Visible && close.Visible &&
               language.Visible && link.Visible && desktopLink.Visible, "required controls");
        Verify(footer.Bottom == canvas.Height && scroll.Height == footer.Top && !scroll.HorizontalScroll.Visible,
               "footer or scroll area");
        Verify(!hero.MarkBounds.IntersectsWith(title.Bounds) && hero.ClientRectangle.Contains(hero.MarkBounds),
               "brand placement");
        Verify(AcceptButton == start && CancelButton == close && !bar.TabStop && start.Enabled == !busy &&
               close.Enabled == !busy && language.Enabled == !busy && link.Enabled == (canMenu && !busy && !finished) &&
               desktopLink.Enabled == (canDesktop && !busy && !finished),
               "button states");
        Verify(bar.Visible == (state == Phase.Installing || finished) && value.Visible == bar.Visible &&
               bar.Percent == (finished ? 100 : state == Phase.Installing ? 64 : 0), "progress state");
        Verify(!finished || start.Text == T("Studio &openen", "&Open Studio"), "completion action");
        CheckChildren(canvas);
        string prefix = (OfflineSetup.Dutch ? "nl-" : "en-") + name;
        SaveView(directory, prefix);
        if (scroll.VerticalScroll.Visible) {
            scroll.ScrollControlIntoView(desktopLink);
            Application.DoEvents();
            var visible = scroll.RectangleToClient(desktopLink.RectangleToScreen(desktopLink.ClientRectangle));
            Verify(scroll.ClientRectangle.Contains(visible), "unreachable shortcut option");
            SaveView(directory, prefix + "-details");
            scroll.AutoScrollPosition = Point.Empty;
        }
    }

    private void SaveView(string directory, string name)
    {
        // Paint our own live controls, never the desktop or another window.
        using (var picture = new Bitmap(canvas.Width, canvas.Height)) {
            canvas.DrawToBitmap(picture, new Rectangle(Point.Empty, picture.Size));
            var colors = new HashSet<int>();
            for (int y = 5; y < picture.Height; y += 14)
                for (int x = 5; x < picture.Width; x += 14)
                    colors.Add(picture.GetPixel(x, y).ToArgb());
            Verify(colors.Count > 8, "empty rendering " + name);
            using (var output = new FileStream(Path.Combine(directory, name + ".png"),
                FileMode.CreateNew, FileAccess.Write, FileShare.None))
                picture.Save(output, System.Drawing.Imaging.ImageFormat.Png);
        }
    }

    internal static void CheckLayout(string directory)
    {
        string sample = Path.Combine(@"C:\Users\Alex\AppData\Local\Programs", OfflineSetup.Label);
        foreach (bool nl in new[] { true, false }) {
            OfflineSetup.Dutch = nl;
            using (var preview = new PreviewWindow(96, true, sample)) {
                preview.Show();
                preview.Snapshot(directory, "ready-100", 640, 552, Phase.Ready, true);
                string original = preview.start.Text;
                preview.language.PerformClick();
                Verify(OfflineSetup.Dutch != nl && preview.start.Text != original, "language switch");
                preview.language.PerformClick();
                Verify(OfflineSetup.Dutch == nl && preview.start.Text == original, "language restore");
                preview.Snapshot(directory, "runtime-100", 388, 506, Phase.Ready, false);
                preview.Snapshot(directory, "small-100", 360, 316, Phase.Interrupted, true);
            }
            using (var preview = new PreviewWindow(96, true, sample, true, true, false)) {
                preview.Show();
                preview.Snapshot(directory, "update-100", 640, 552, Phase.Ready, true);
                Verify(preview.start.Text == T("Bij&werken", "&Update"), "update action");
                Verify(!preview.desktopLink.Enabled && !preview.desktopLink.Checked, "redirected desktop");
            }
            using (var preview = new PreviewWindow(144, true, sample, true)) {
                preview.Show();
                preview.Snapshot(directory, "progress-150", 588, 516, Phase.Installing, true);
            }
            using (var preview = new PreviewWindow(192, true,
                Path.Combine(@"C:\Users\AlexandraSampleAccount\AppData\Local\Programs", OfflineSetup.Label))) {
                preview.Show();
                preview.Snapshot(directory, "complete-200", 430, 362, Phase.Complete, true);
            }
        }
    }
}
