// Per-user, single-location upgrades. Nothing in a rollback directory is ever
// removed automatically. No legacy executable is loaded to determine ownership.
using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.Globalization;
using System.IO;
using System.Runtime.InteropServices;
using System.Text;
using System.Threading;
using System.Windows.Forms;

internal sealed class StudioMaintenance
{
    internal const string Stamp = ".slyforge-studio.ini", Uninstaller = "Uninstall.exe";
    internal const string Inventory = ".slyforge-files.tsv";
    private const string Family = "SlyForge.Studio.Windows.x64";
    private const string R2App = "f936d76c120170879f84a877bccd3f8e6f1475ed601eda2c4de7f37d20314b45";
    private const string R2Remove = "fa4b519da882ab1a2b7dec46245acfc67a8eb98828a4aac10074940db62aa0bb";
    private static readonly StringComparer Win = StringComparer.OrdinalIgnoreCase;
    private readonly StudioShell shell;
    private readonly string setup, list, expected, version, legacyApp, legacyRemove;
    private readonly string identity;
    private readonly bool legacy, hadDesktop, retained;
    internal readonly string Root;
    internal readonly bool Updating;
    internal bool MenuAvailable { get { return StudioShell.LocalLink(shell.Start); } }
    internal bool DesktopAvailable { get { return StudioShell.LocalLink(shell.Desktop); } }
    internal string Backup { get; private set; }
    internal string Recovered { get; private set; }

    private static string T(string nl, string en) { return OfflineSetup.T(nl, en); }
    private static void Check(bool ok, string detail)
    {
        if (!ok) throw new InvalidDataException(T("Controle mislukt voor ", "Check failed for ") + detail);
    }
    private static string Field(IDictionary<string, string> values, string name)
    {
        string value;
        return values.TryGetValue(name, out value) ? value : "";
    }

    private static string Special(Environment.SpecialFolder which)
    {
        string folder = Environment.GetFolderPath(which, Environment.SpecialFolderOption.DoNotVerify);
        Check(!String.IsNullOrEmpty(folder), which.ToString());
        return folder;
    }

    internal static StudioMaintenance Current()
    {
        var shell = new StudioShell(Path.Combine(Special(Environment.SpecialFolder.LocalApplicationData), "Programs"),
            Special(Environment.SpecialFolder.Programs), Special(Environment.SpecialFolder.DesktopDirectory), null);
        return new StudioMaintenance(shell, Application.ExecutablePath, Path.Combine(OfflineSetup.Payload, "files.tsv"),
            Pins.Manifest, Pins.Version, R2App, R2Remove);
    }

    internal StudioMaintenance(StudioShell store, string installer, string manifest, string manifestSha,
                               string productVersion, string r2Exe, string r2Uninstall)
    {
        shell = store;
        setup = installer;
        list = manifest;
        expected = manifestSha;
        version = productVersion;
        legacyApp = r2Exe;
        legacyRemove = r2Uninstall;
        string location = shell.Read(StudioShell.App, "InstallDirectory");
        Root = location == "" ? shell.DefaultRoot : location;
        Check(Root.Length > 3 && Root[1] == ':' && Root[2] == '\\' && !Root.EndsWith("\\") &&
              Win.Equals(Root, Path.GetFullPath(Root)) && Root.IndexOf(':', 2) < 0 &&
              new DriveInfo(Path.GetPathRoot(Root)).DriveType == DriveType.Fixed, Root);
        OfflineSetup.CheckLocal(Root);
        string parent = Path.GetDirectoryName(shell.DefaultRoot);
        Check(!Win.Equals(Root, parent) && !parent.StartsWith(Root + "\\", StringComparison.OrdinalIgnoreCase) &&
              !shell.Start.StartsWith(Root + "\\", StringComparison.OrdinalIgnoreCase) &&
              !shell.Desktop.StartsWith(Root + "\\", StringComparison.OrdinalIgnoreCase), Root);
        Updating = location != "";
        retained = !Updating && File.Exists(Under(Root, Stamp));
        var state = Inspect();
        identity = state == null ? "" : Digest(Under(Root, Stamp));
        legacy = Updating && Field(state, "Version") == "1.0.0";
        hadDesktop = Updating && Field(state, "Desktop") == "1";
    }

    internal static string Under(string root, string relative)
    {
        Check(!String.IsNullOrEmpty(relative) && relative.IndexOfAny(new[] {'\\', ':', '*', '?', '"', '|', '<', '>'}) < 0,
              "filename");
        foreach (string part in relative.Split('/')) {
            string stem = part.Split('.')[0].TrimEnd().ToUpperInvariant();
            Check(part.Length > 0 && !part.EndsWith(".") && !part.EndsWith(" ") && stem != "AUX" &&
                stem != "NUL" && stem != "CON" && stem != "PRN" && !(stem.Length == 4 &&
                (stem.StartsWith("COM") || stem.StartsWith("LPT")) && Char.IsDigit(stem[3])), relative);
        }
        string path = Path.GetFullPath(Path.Combine(root, relative.Replace('/', '\\')));
        Check(path.StartsWith(root + "\\", StringComparison.OrdinalIgnoreCase) && path.Length < 248, relative);
        return path;
    }

    internal static string Digest(string file)
    {
        OfflineSetup.CheckLocal(file);
        using (var stream = File.Open(file, FileMode.Open, FileAccess.Read, FileShare.Read))
            return OfflineSetup.Hash(stream);
    }

    // R2 wrote a Windows INI. Read just its Studio section, never the timestamps
    // of edited samples. StreamReader accepts both an ANSI file and a UTF-16 BOM.
    private Dictionary<string, string> Inspect()
    {
        string registered = shell.Read(StudioShell.App, "InstallDirectory");
        string apps = shell.Read(StudioShell.Apps, "InstallLocation");
        string uninstall = shell.Read(StudioShell.Apps, "UninstallString");
        OfflineSetup.CheckLocal(Root);
        Check(!File.Exists(Root), Root);
        if (!Updating) {
            Check(registered == "" && apps == "" && uninstall == "" &&
                  shell.Read(StudioShell.Apps, "QuietUninstallString") == "" &&
                  shell.Read(StudioShell.Apps, "DisplayName") == "" &&
                  shell.Read(StudioShell.App, "MarkerSha256") == "", StudioShell.Apps);
            if (!retained) {
                Check(!Directory.Exists(Root) || Directory.GetFileSystemEntries(Root).Length == 0,
                      T("onbekende bestaande map ", "unrecognized existing folder ") + Root);
                return null;
            }
        }
        else {
            string quiet = shell.Read(StudioShell.Apps, "QuietUninstallString");
            Check(Win.Equals(registered, Root) && Win.Equals(apps, Root) &&
                  Win.Equals(uninstall, StudioShell.RemoveCommand(Root)) &&
                  (quiet == "" || Win.Equals(quiet, StudioShell.RemoveCommand(Root) + " /S")), StudioShell.Apps);
        }
        string file = Under(Root, Stamp);
        OfflineSetup.CheckLocal(file);
        Check(new FileInfo(file).Length <= 1024 * 1024, Stamp);
        var values = new Dictionary<string, string>(Win);
        bool inSection = false;
        foreach (string row in File.ReadLines(file, Encoding.Default)) {
            if (row.StartsWith("[")) { inSection = Win.Equals(row, "[Studio]"); continue; }
            int split = row.IndexOf('=');
            if (inSection && split > 0) values.Add(row.Substring(0, split), row.Substring(split + 1));
        }
        Check(Field(values, "Family") == Family && Win.Equals(Field(values, "Path"), Root) &&
              Field(values, "Mode") == (retained ? "Retained" : "Installed"), file);
        if (retained) {
            Check(!File.Exists(Under(Root, Uninstaller)) && !File.Exists(Under(Root, "SlySdk.exe")) &&
                  !File.Exists(Under(Root, Inventory)), Root);
            return values;
        }
        string release = Field(values, "Version");
        Check(release == shell.Read(StudioShell.Apps, "DisplayVersion"), file);
        string removeHash = Digest(Under(Root, Uninstaller));
        if (release == "1.0.0") {
            Check(removeHash == legacyRemove && Digest(Under(Root, "SlySdk.exe")) == legacyApp &&
                  shell.Read(StudioShell.App, "MarkerSha256") == "", T("R2-herkomst", "R2 identity"));
        }
        else {
            Version current;
            Check(Version.TryParse(release, out current) && current >= new Version(1, 1, 0) &&
                  current <= new Version(version) && Digest(file) == shell.Read(StudioShell.App, "MarkerSha256") &&
                  removeHash == Field(values, "Uninstaller") &&
                  Digest(Under(Root, Inventory)) == Field(values, "Manifest"), file);
        }
        return values;
    }

    private void Recheck()
    {
        var now = Inspect();
        Check((now == null ? "" : Digest(Under(Root, Stamp))) == identity,
              T("gewijzigde installatie", "installation changed"));
    }

    private void RejectDuplicate()
    {
        string parent = Path.GetDirectoryName(shell.DefaultRoot);
        OfflineSetup.CheckLocal(parent);
        if (!Directory.Exists(parent)) return;
        if (!Win.Equals(shell.DefaultRoot, Root)) {
            OfflineSetup.CheckLocal(shell.DefaultRoot);
            Check(!File.Exists(Under(shell.DefaultRoot, "SlySdk.exe")), shell.DefaultRoot);
        }
        foreach (string preview in Directory.EnumerateDirectories(parent, OfflineSetup.Label + " Preview *")) {
            if (Win.Equals(preview, Root)) continue;
            OfflineSetup.CheckLocal(preview);
            Check(!File.Exists(Under(preview, "SlySdk.exe")), T("Bewaar de losse preview eerst buiten Programs. ",
                  "Move the separate preview outside Programs first. ") + preview);
        }
    }

    internal void Preflight()
    {
        Recheck();
        RejectDuplicate();
        shell.CheckAssociation(Root);
        OfflineSetup.CheckLocal(setup);
        Check(!setup.StartsWith(Root + "\\", StringComparison.OrdinalIgnoreCase), setup);
        Check(Math.Max(Root.Length, Path.GetDirectoryName(Root).Length + 24) + Pins.Longest + 1 < 248, Root);
        NotRunning();
    }

    private void NotRunning()
    {
        foreach (string name in new[] { "SlySdk", "SlyForge.Cli", "Sly3-Release", "SlyMotionReader",
            "SlyForge.Portable", "blender", "clang", "clangd", "wasm-ld", "sly-validate" })
        foreach (var proc in Process.GetProcessesByName(name))
        using (proc) {
            string executable;
            try { executable = proc.MainModule.FileName; }
            catch (InvalidOperationException) { continue; }
            catch (System.ComponentModel.Win32Exception) { continue; }
            Check(!executable.StartsWith(Root + "\\", StringComparison.OrdinalIgnoreCase),
                  T("sluit eerst ", "close this application first ") + executable);
        }
    }

    internal static Dictionary<string, string> ReadFiles(string file, string sha, string root)
    {
        OfflineSetup.CheckLocal(file);
        var files = new Dictionary<string, string>(Win);
        using (var input = File.Open(file, FileMode.Open, FileAccess.Read, FileShare.Read)) {
            Check(input.Length < 16 * 1024 * 1024 && OfflineSetup.Hash(input) == sha, Inventory);
            input.Position = 0;
            using (var reader = new StreamReader(input, new UTF8Encoding(false, true))) {
                string line;
                while ((line = reader.ReadLine()) != null) {
                    var fields = line.Split('\t');
                    long bytes;
                    Check(files.Count < 16000 && fields.Length == 5 && fields[0].Length == 64 &&
                          Int64.TryParse(fields[1], NumberStyles.None, CultureInfo.InvariantCulture, out bytes) &&
                          bytes >= 0 && fields[3].Length > 0 && (fields[2] == "S" || fields[2] == "B"), Inventory);
                    foreach (char digit in fields[0]) Check(Uri.IsHexDigit(digit), Inventory);
                    string name = fields[4];
                    Under(root, name);
                    Check(!Win.Equals(name, Stamp) && !Win.Equals(name, Uninstaller) &&
                          !Win.Equals(name, Inventory), name);
                    Check(!files.ContainsKey(name), name);
                    files.Add(name, fields[0].ToLowerInvariant());
                }
            }
        }
        foreach (string item in new[] { "SlySdk.exe", "SlySdk.dll", "SlyForge.Project.ico", "Blender/blender.exe",
                                        "GuestRuntime/Sly3-Release.exe", "WorldEditor/Sly3-Release.exe" })
            Check(files.ContainsKey(item), item);
        return files;
    }

    private static bool Example(string name)
    {
        return name.StartsWith("Samples/", StringComparison.OrdinalIgnoreCase) ||
               name.StartsWith("Packages/", StringComparison.OrdinalIgnoreCase) ||
               name.StartsWith("GuestSDK/samples/", StringComparison.OrdinalIgnoreCase) ||
               name.EndsWith(".slyn", StringComparison.OrdinalIgnoreCase) ||
               name.EndsWith(".sly3mod", StringComparison.OrdinalIgnoreCase);
    }

    // R2 did not install a content manifest. Its sample timestamps cannot
    // distinguish an edited guide. Only these exact release bytes may yield to
    // a replacement at the same path. All other R2 examples are kept.
    internal static bool ReplaceR2Guide(string relative, string hash, bool replacement)
    {
        if (!replacement) return false;
        switch (relative.ToLowerInvariant()) {
            case "samples/canal-coupe/readme.md":
                return hash == "0367038acc9a66330cd8a8f70b84c3816a841e695c3e384f47f20a2327b62d53";
            case "samples/canal-taxi/readme.md":
                return hash == "be56498ccd26a763cd0f09e5761c3fba5dab18a324034bc75370c7f545a12e2c";
            case "samples/jetpack/readme.md":
                return hash == "089a8a23cd278d30950e74757409044bfd2ad36da6714e9099c287789a0f09f2";
            default:
                return false;
        }
    }

    // Do not mix the previous private .NET runtime or old compiler with this
    // framework-dependent release. Keep them intact in the original directory.
    private static bool LegacyComponent(string name, bool incoming)
    {
        string n = name.ToLowerInvariant();
        if (n.StartsWith("toolchain/")) return true;
        if (incoming && (n.StartsWith("assets/") || n.StartsWith("licenses/") ||
            n.StartsWith("guestsdk/") || n.StartsWith("guestruntime/") || n.StartsWith("worldeditor/"))) return true;
        bool runtime = n.IndexOf('/') < 0 || n.StartsWith("guestsdk/") || n.StartsWith("guestruntime/") ||
                       n.StartsWith("worldeditor/");
        return n.EndsWith(".resources.dll") || n == "slyforge.project.ico" || (runtime &&
               (n.EndsWith(".exe") || n.EndsWith(".dll") || n.EndsWith(".deps.json") || n.EndsWith(".runtimeconfig.json")));
    }

    private void Preserve(string stage, string backup, string prefix, Dictionary<string, string> old,
                          Dictionary<string, string> next)
    {
        string current = prefix == "" ? Root : Under(Root, prefix);
        OfflineSetup.CheckLocal(current);
        foreach (var source in Directory.EnumerateFileSystemEntries(current)) {
            string name = (prefix == "" ? "" : prefix + "/") + Path.GetFileName(source);
            Under(backup, name);
            Check((File.GetAttributes(source) & FileAttributes.ReparsePoint) == 0, name);
            if (Win.Equals(name, Stamp) || (Updating && Win.Equals(name, Uninstaller)) ||
                (Updating && !legacy && Win.Equals(name, Inventory))) continue;
            string target = Under(stage, name);
            bool example = Example(name);
            if (Directory.Exists(source)) {
                if (!legacy || !LegacyComponent(name + "/", false) || example) {
                    OfflineSetup.CheckLocal(target);
                    Directory.CreateDirectory(target);
                }
                Preserve(stage, backup, name, old, next);
                continue;
            }
            // Refuse a live writer even if the R2 file is about to be retired.
            using (var probe = File.Open(source, FileMode.Open, FileAccess.Read, FileShare.None)) { }
            bool replaced = next.ContainsKey(name);
            if (legacy && !example && LegacyComponent(name, replaced)) continue;
            string former;
            bool owned = old.TryGetValue(name, out former);
            // The complete old tree becomes Backup. Never overlay a managed
            // program component onto a fresh package, even when locally edited
            // or when the new package has retired that component.
            if (owned && !example) continue;
            string hash = Digest(source);
            if (owned && replaced && former == hash) continue;
            if (legacy && example && ReplaceR2Guide(name, hash, replaced)) continue;
            if (replaced && hash == next[name]) continue;
            Check(!replaced || example, T("eigen bestand op programmapad ", "user file on program path ") + name);
            OfflineSetup.CheckLocal(target);
            Directory.CreateDirectory(Path.GetDirectoryName(target));
            OfflineSetup.CheckLocal(target);
            if (replaced) {
                Check(Digest(target) == next[name], name);
                File.Delete(target); // only our own unactivated, verified example
            }
            File.Copy(source, target, false);
            Check(Digest(target) == hash, name);
        }
    }

    private void Marker(string stage, bool installed, bool desktop)
    {
        string contents = "[Studio]\r\nFamily=" + Family + "\r\nMode=" + (installed ? "Installed" : "Retained") +
            "\r\nPath=" + Root + "\r\nVersion=" + version + "\r\n";
        if (installed) contents += "Desktop=" + (desktop ? "1" : "0") + "\r\nRevision=" + Pins.ShortRevision +
             "\r\nManifest=" + expected + "\r\nUninstaller=" + Digest(Under(stage, Uninstaller)) + "\r\n";
        OfflineSetup.CheckLocal(Under(stage, Stamp));
        using (var output = new StreamWriter(new FileStream(Under(stage, Stamp), FileMode.CreateNew,
            FileAccess.Write, FileShare.None), Encoding.Unicode)) output.Write(contents);
    }

    [DllImport("kernel32.dll", CharSet = CharSet.Unicode, SetLastError = true)]
    private static extern bool CreateDirectory(string path, IntPtr security);

    private string Sibling(string prefix)
    {
        string parent = Path.GetDirectoryName(Root);
        OfflineSetup.CheckLocal(parent);
        string path = Path.Combine(parent, prefix + Guid.NewGuid().ToString("N").Substring(0, 12));
        OfflineSetup.CheckLocal(path);
        Check(!Directory.Exists(path) && !File.Exists(path), path);
        return path;
    }

    private static void Exclusive(Action run)
    {
        using (var mutex = new Mutex(false, @"Local\SlyForge-Studio-Setup-1")) {
            try { Check(mutex.WaitOne(0), T("lopende installatie", "another setup in progress")); }
            catch (AbandonedMutexException) { }
            try { run(); } finally { mutex.ReleaseMutex(); }
        }
    }

    internal static void Switch(string root, string stage, string backup, Action register, Action restore)
    {
        bool moved = false, activated = false;
        try {
            if (Directory.Exists(root)) { Directory.Move(root, backup); moved = true; }
            Directory.Move(stage, root);
            activated = true;
            register();
        }
        catch {
            try {
                if (activated) Directory.Move(root, stage);
                if (moved) Directory.Move(backup, root);
            }
            finally { if (activated) restore(); }
            throw;
        }
    }

#if STUDIO_FIXTURE
    // Compiled exclusively into the runner's alternate entry point.
    internal Action FailBeforeCommit;
#endif
    private void Commit()
    {
#if STUDIO_FIXTURE
        if (FailBeforeCommit != null) FailBeforeCommit();
#endif
        shell.Commit();
    }

    internal void Install(bool menu, bool desktop, Action<int> progress, Action<string, Action<int>> extract)
    {
        Exclusive(delegate {
            Preflight();
            Check(new DriveInfo(Path.GetPathRoot(Root)).AvailableFreeSpace > Pins.Space,
                  T("vrije schijfruimte", "free disk space"));
            string parent = Path.GetDirectoryName(Root);
            Directory.CreateDirectory(parent);
            string stage = Sibling(".sf-new-"), backup = Sibling(".sf-old-");
            var next = ReadFiles(list, expected, Root);
            var prior = Updating && !legacy ? ReadFiles(Under(Root, Inventory), Field(Inspect(), "Manifest"), Root)
                                            : new Dictionary<string, string>(Win);
            Check(CreateDirectory(stage, IntPtr.Zero), stage);
            try {
                OfflineSetup.CheckLocal(stage);
                extract(stage, delegate(int value) { progress(value * 85 / 100); });
                string copy = Under(stage, Uninstaller);
                File.Copy(setup, copy, false);
                Check(Digest(copy) == Digest(setup), Uninstaller);
                File.Copy(list, Under(stage, Inventory), false);
                Check(Digest(Under(stage, Inventory)) == expected, Inventory);
                Recheck();
                if (Directory.Exists(Root)) Preserve(stage, backup, "", prior, next);
                progress(94);
                Marker(stage, true, (desktop && DesktopAvailable) || hadDesktop);
                string mark = Digest(Under(stage, Stamp));
                Preflight();
                OfflineSetup.CheckLocal(stage);
                OfflineSetup.CheckLocal(backup);
                Check(!Directory.Exists(backup) && !File.Exists(backup), backup);
                bool previous = Directory.Exists(Root);
                Switch(Root, stage, backup, delegate {
                    shell.Register(Root, menu, desktop, legacy, hadDesktop, mark, version,
                                   (int)((Pins.Space - 256 * 1024 * 1024) / 1024));
                    Check(Digest(Under(Root, Stamp)) == mark &&
                          Digest(Under(Root, "SlySdk.exe")) == next["SlySdk.exe"] &&
                          Digest(Under(Root, "SlySdk.dll")) == next["SlySdk.dll"], Root);
                    Commit();
                }, shell.Restore);
                Backup = previous ? backup : null;
            }
            catch (Exception problem) {
                string detail = Directory.Exists(backup) ? backup + Environment.NewLine + stage : stage;
                throw new IOException(problem.Message + Environment.NewLine +
                    T("Controleer de aparte map ", "Review the separate folder ") + detail, problem);
            }
            progress(100);
        });
    }

    private void RequireCurrent()
    {
        Check(Updating && !legacy && Digest(setup) == Digest(Under(Root, Uninstaller)) &&
              expected == Field(Inspect(), "Manifest"), Uninstaller);
        Recheck();
    }

    private static void Prune(string tree, HashSet<string> directories)
    {
        var ordered = new List<string>(directories);
        ordered.Sort(delegate(string a, string b) { return b.Length.CompareTo(a.Length); });
        foreach (string relative in ordered) {
            string sub = Under(tree, relative);
            OfflineSetup.CheckLocal(sub);
            if (Directory.Exists(sub) && Directory.GetFileSystemEntries(sub).Length == 0) Directory.Delete(sub, false);
        }
    }

    // Unchanged package files go into a temporary removal directory. Modified
    // program components move to their own recovery tree. User projects and
    // edited examples stay at their original paths. Both moves are reversible.
    internal string Remove()
    {
        string remaining = null;
        Exclusive(delegate {
            RequireCurrent();
            NotRunning();
            var owned = ReadFiles(Under(Root, Inventory), expected, Root);
            owned.Add(Inventory, expected);
            owned.Add(Stamp, identity);
            owned.Add(Uninstaller, Digest(setup));
            var moved = new List<string>();
            var directories = new HashSet<string>(Win);
            var saved = new HashSet<string>(Win);
            string trash = Sibling(".sf-del-"), recovery = null;
            Check(CreateDirectory(trash, IntPtr.Zero), trash);
            try {
                // Check the shortcuts while their actual targets still exist.
                shell.Unregister(Root, version);
                foreach (var item in owned) {
                    string path = Under(Root, item.Key);
                    OfflineSetup.CheckLocal(path);
                    if (!File.Exists(path)) continue;
                    string actual = Digest(path);
                    bool changed = actual != item.Value;
                    if (changed) {
                        if (Example(item.Key)) continue;
                        // Changed ownership data is a verification failure, never
                        // an invitation to accept a different removal inventory.
                        Check(!Win.Equals(item.Key, Stamp) && !Win.Equals(item.Key, Inventory) &&
                              !Win.Equals(item.Key, Uninstaller), item.Key);
                        if (recovery == null) {
                            recovery = Sibling(".sf-kept-");
                            Check(CreateDirectory(recovery, IntPtr.Zero), recovery);
                        }
                        saved.Add(item.Key);
                    }
                    string dest = Under(changed ? recovery : trash, item.Key);
                    OfflineSetup.CheckLocal(dest);
                    Directory.CreateDirectory(Path.GetDirectoryName(dest));
                    OfflineSetup.CheckLocal(dest);
                    for (int end = item.Key.LastIndexOf('/'); end > 0; end = item.Key.LastIndexOf('/', end - 1))
                        directories.Add(item.Key.Substring(0, end));
                    File.Move(path, dest);
                    moved.Add(item.Key);
                    Check(Digest(dest) == actual, item.Key);
                }
                Check(moved.Contains(Stamp) && moved.Contains(Inventory) && moved.Contains(Uninstaller), Root);
                Commit();
                Recovered = recovery;
            }
            catch (Exception problem) {
                try {
                    for (int i = moved.Count - 1; i >= 0; --i) {
                        string original = Under(Root, moved[i]);
                        OfflineSetup.CheckLocal(original);
                        string copy = Under(saved.Contains(moved[i]) ? recovery : trash, moved[i]);
                        OfflineSetup.CheckLocal(copy);
                        File.Move(copy, original);
                    }
                }
                catch (Exception rollback) {
                    throw new IOException(trash + (recovery == null ? "" : Environment.NewLine + recovery),
                                          new AggregateException(problem, rollback));
                }
                finally { shell.Restore(); }
                throw;
            }
            try {
                Prune(Root, directories);
                if (Directory.GetFileSystemEntries(Root).Length == 0) Directory.Delete(Root, false);
                else {
                    remaining = Root;
                    if (!File.Exists(Under(Root, "SlySdk.exe"))) Marker(Root, false, false);
                }
                foreach (string relative in moved) {
                    if (saved.Contains(relative)) continue;
                    string path = Under(trash, relative);
                    if (Digest(path) == owned[relative]) File.Delete(path);
                }
                Prune(trash, directories);
                Directory.Delete(trash, false);
            }
            catch (Exception ex) {
                throw new IOException(T("Studio is afgemeld. Controleer de bewaarde bestanden in ",
                    "Studio was unregistered. Review the retained files in ") + Root + Environment.NewLine + trash +
                    (Recovered == null ? "" : Environment.NewLine + Recovered), ex);
            }
        });
        return remaining;
    }

    // The installed executable cannot delete itself. Start a verified copy in
    // the user's temporary folder and derive the target solely from our keys.
    internal static int Uninstall(bool worker)
    {
        try {
            var app = Current();
            string folder = Path.GetFullPath(Path.GetTempPath()).TrimEnd('\\');
            OfflineSetup.CheckLocal(folder);
            app.RequireCurrent();
            if (!worker) {
                Check(Win.Equals(Application.ExecutablePath, Under(app.Root, Uninstaller)), Uninstaller);
                string temporary = Under(folder, "SlyForge-remove-" + Guid.NewGuid().ToString("N") + ".exe");
                File.Copy(Application.ExecutablePath, temporary, false);
                Check(Digest(temporary) == Digest(Application.ExecutablePath), temporary);
                using (var child = Process.Start(new ProcessStartInfo(temporary, "--remove-worker") {
                    WorkingDirectory = folder, UseShellExecute = false })) Check(child != null, temporary);
                return 0;
            }
            Check(Win.Equals(Path.GetDirectoryName(Application.ExecutablePath), folder) &&
                  Path.GetFileName(Application.ExecutablePath).StartsWith("SlyForge-remove-", StringComparison.Ordinal),
                  Uninstaller);
            if (MessageBox.Show(T("SlyForge Studio verwijderen? Je projecten, gewijzigde voorbeelden en voorkeuren blijven behouden.",
                "Remove SlyForge Studio? Your projects, modified samples and preferences will be kept.") +
                Environment.NewLine + app.Root, OfflineSetup.Label, MessageBoxButtons.YesNo,
                MessageBoxIcon.Question, MessageBoxDefaultButton.Button2) != DialogResult.Yes) return 0;
            string remaining = app.Remove();
            string message = T("Studio is verwijderd.", "Studio has been removed.");
            if (remaining != null)
                message += Environment.NewLine + T("Bewaarde bestanden in ", "Files retained in ") + remaining;
            if (app.Recovered != null)
                message += Environment.NewLine + T("Aangepaste programmaonderdelen in ",
                    "Modified program components saved in ") + app.Recovered;
            MessageBox.Show(message, OfflineSetup.Label);
            return 0;
        }
        catch (Exception issue) {
            MessageBox.Show(issue.Message, OfflineSetup.Label, MessageBoxButtons.OK, MessageBoxIcon.Warning);
            return 1;
        }
    }
}
