// Separate console entry point, compiled only in the GitHub-hosted job.
// All Windows values stay in memory. All links and files live below RUNNER_TEMP.
using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.IO;
using System.Text;
using Tx = StudioMaintenance;
using Shell = StudioShell;

internal static class StudioMaintenanceChecks
{
    private static string work, setup, list, expected, legacyApp, legacyRemove;
    private static Dictionary<string, object> values;
    private static Shell shell;
    private static int checks;
    private static void Assert(bool ok, string detail)
    {
        if (!ok) throw new InvalidDataException(detail);
        Console.WriteLine("OK " + detail);
        checks++;
    }

    private static void Reject(Action action, string test)
    {
        try { action(); }
        catch (InvalidDataException) { Assert(true, test); return; }
        catch (IOException) { Assert(true, test); return; }
        throw new Exception("Unexpected success: " + test);
    }

    private static void Put(string root, string relative, string data)
    {
        string path = Tx.Under(root, relative);
        Directory.CreateDirectory(Path.GetDirectoryName(path));
        File.WriteAllText(path, data, new UTF8Encoding(false));
    }

    private static string Read(string root, string relative)
    {
        return File.ReadAllText(Tx.Under(root, relative));
    }

    private static Tx Plan()
    {
        return new Tx(shell, setup, list, expected, Pins.Version, legacyApp, legacyRemove);
    }

    private static void Account(string name)
    {
        string dir = Path.Combine(work, name);
        string menu = Directory.CreateDirectory(Path.Combine(dir, "Menu")).FullName;
        string desktop = Directory.CreateDirectory(Path.Combine(dir, "Desktop")).FullName;
        string programs = Directory.CreateDirectory(Path.Combine(dir, "Programs")).FullName;
        values = new Dictionary<string, object>(StringComparer.OrdinalIgnoreCase);
        shell = new Shell(programs, menu, desktop, values);
    }

    private static readonly string[] Parts = {
        "SlySdk.exe", "SlySdk.dll", "SlyForge.Cli.exe", "SlyForge.Project.ico", "Blender/blender.exe",
        "GuestRuntime/Sly3-Release.exe", "WorldEditor/Sly3-Release.exe",
        "Samples/changed.slyn", "Samples/clean.slyn", "Packages/starter.sly3mod",
        "Samples/canal-coupe/Canal Coupe.slyn",
        "Samples/canal-coupe/README.md", "Samples/canal-taxi/README.md", "Samples/jetpack/README.md"
    };

    private static string release;
    private static void Fill(string path, Action<int> progress)
    {
        foreach (var name in Parts) Put(path, name, release + "-" + name);
        progress(100);
    }

    private static void Payload(string name)
    {
        release = name;
        string directory = Directory.CreateDirectory(Path.Combine(work, name)).FullName;
        Fill(directory, delegate { });
        list = Path.Combine(directory, "files.tsv");
        using (var output = new StreamWriter(list, false, new UTF8Encoding(false))) {
            foreach (var n in Parts) {
                string path = Tx.Under(directory, n);
                output.WriteLine(Tx.Digest(path) + "\t" + new FileInfo(path).Length + "\tS\t" + n + "\t" + n);
            }
        }
        expected = Tx.Digest(list);
    }

    private static void Install(Tx app, bool desktop = true)
    {
        int last = -1;
        app.Install(true, desktop, delegate(int n) { last = n; }, Fill);
        Assert(last == 100, "progress reached committed state");
    }

    private static void InjectFailure() { throw new IOException("intentional pre-commit failure"); }

    private static void ExistingUserUpdate()
    {
        Account("update-only");
        var application = Plan();
        string root = shell.DefaultRoot;
        Assert(OfflineSetup.UpdateExisting(application, true, false, Fill) == 3 &&
               !Directory.Exists(root) && values.Count == 0, "update-only cannot create a fresh installation");
        application.Install(false, false, delegate {}, Fill);
        Assert(shell.Read(Shell.ReviewKey, Shell.ReviewValue) == Path.Combine(root, "SlySdk.exe"),
               "standalone launcher discovers the Studio reviewer");
        string state = Tx.Digest(Tx.Under(root, Tx.Stamp));
        Payload("update-only-next");
        var update = Plan();
        Assert(OfflineSetup.UpdateExisting(update, false, false, Fill) == 4 &&
               OfflineSetup.UpdateExisting(update, true, true, Fill) == 0 &&
               Tx.Digest(Tx.Under(root, Tx.Stamp)) == state && update.Backup == null,
               "no framework installation or mutation during the readiness check");
        Assert(OfflineSetup.UpdateExisting(update, true, false, Fill) == 0 &&
               Directory.Exists(update.Backup) && !File.Exists(shell.Desktop) && !File.Exists(shell.Start) &&
               Read(root, "SlySdk.dll") == release + "-SlySdk.dll", "update-only reuses the registered folder");
        Assert(Plan().Remove() == null && values.Count == 0, "removal cleans the reviewer that Studio registered");

        Account("custom-reviewer");
        const string custom = @"D:\Studio Beta\SlySdk.exe";
        shell.Set(Shell.ReviewKey, Shell.ReviewValue, custom);
        shell.Commit();
        Install(Plan());
        Assert(shell.Read(Shell.ReviewKey, Shell.ReviewValue) == custom && Plan().Remove() == null &&
               shell.Read(Shell.ReviewKey, Shell.ReviewValue) == custom, "preserve a custom reviewer");

        Account("changed-reviewer");
        Install(Plan());
        shell.Set(Shell.ReviewKey, Shell.ReviewValue, custom);
        shell.Commit();
        Assert(Plan().Remove() == null && shell.Read(Shell.ReviewKey, Shell.ReviewValue) == custom,
               "preserve a reviewer selected after installation");
    }

    private static void Managed()
    {
        Account("managed");
        string root = shell.DefaultRoot;
        string profile = Path.Combine(work, "ExternalProfile");
        Put(profile, "preferences.txt", "profile");
        shell.Set(Shell.Ext, "", "AnotherApp.Project");
        shell.Set(Shell.App, "EditorPreference", "untouched");
        shell.Commit();
        var fresh = Plan();
        Assert(!fresh.Updating, "new user");
        Install(fresh);
        Assert(shell.Read(Shell.Apps, "InstallLocation") == root &&
               shell.Read(Shell.Apps, "UninstallString") == Shell.RemoveCommand(root) &&
               shell.Read(Shell.Apps, "DisplayVersion") == Pins.Version &&
               Tx.Digest(Tx.Under(root, Tx.Uninstaller)) == Tx.Digest(setup), "Apps and actual bootstrap copy");
        Assert(Shell.Matches(shell.Start, root) && Shell.Matches(shell.Desktop, root), "real private Windows shortcuts");
        string menu = Tx.Digest(shell.Start), desk = Tx.Digest(shell.Desktop);
        Assert(shell.Read(Shell.Ext, "") == "AnotherApp.Project" &&
               shell.Read(Shell.Command, "") == Shell.OpenCommand(root), "preserve foreign default and register project command");
        Put(root, "Samples/changed.slyn", "user project");
        Put(root, "Packages/starter.sly3mod", "custom package");
        Put(root, "Other/private.txt", "personal");
        string catalog = Tx.Under(root, Tx.Inventory);
        byte[] original = File.ReadAllBytes(catalog);
        File.AppendAllText(catalog, "changed");
        Reject(delegate { Plan(); }, "tampered installed inventory");
        File.WriteAllBytes(catalog, original);
        Payload("second");
        var update = Plan();
        Assert(update.Updating, "recognized managed installation");
        using (var locked = File.Open(Tx.Under(root, "SlySdk.dll"), FileMode.Open, FileAccess.Read, FileShare.None))
            Reject(delegate { Install(update); }, "locked update");
        Assert(Read(root, "SlySdk.dll") == "first-SlySdk.dll" && Tx.Digest(shell.Start) == menu, "locked update did not activate");
        string stamp = Tx.Digest(Tx.Under(root, Tx.Stamp));
        update.FailBeforeCommit = InjectFailure;
        Reject(delegate { Install(update); }, "failed registration rolls back");
        Assert(Read(root, "SlySdk.dll") == "first-SlySdk.dll" && shell.Read(Shell.App, "MarkerSha256") == stamp &&
               Tx.Digest(Tx.Under(root, Tx.Stamp)) == stamp && Tx.Digest(shell.Desktop) == desk,
               "old program, marker, shell and shortcut restored");
        update = Plan();
        Install(update);
        Assert(Read(root, "SlySdk.dll") == "second-SlySdk.dll" &&
               Read(update.Backup, "SlySdk.dll") == "first-SlySdk.dll" &&
               Read(update.Backup, "Samples/changed.slyn") == "user project", "in-place activation and complete rollback tree");
        Assert(Read(root, "Samples/clean.slyn") == "second-Samples/clean.slyn" &&
               Read(root, "Samples/changed.slyn") == "user project" &&
               Read(root, "Packages/starter.sly3mod") == "custom package" &&
               Read(root, "Other/private.txt") == "personal", "changed examples, new clean examples and loose files");
        Assert(Tx.Digest(shell.Start) == menu && Tx.Digest(shell.Desktop) == desk &&
               shell.Read(Shell.Command, "") == Shell.OpenCommand(root), "preserve shortcut bytes and .slyn");
        var repeated = Plan();
        Install(repeated);
        Assert(Read(root, "Samples/changed.slyn") == "user project" &&
               Tx.Digest(shell.Start) == menu, "same-version reinstall keeps work");
        var removing = Plan();
        using (var locked = File.Open(Tx.Under(root, "SlySdk.dll"), FileMode.Open, FileAccess.Read, FileShare.None))
            Reject(delegate { removing.Remove(); }, "locked uninstall");
        Assert(File.Exists(Tx.Under(root, "SlySdk.exe")) && Tx.Digest(shell.Start) == menu &&
               shell.Read(Shell.App, "InstallDirectory") == root, "locked uninstall restores program and registration");
        removing.FailBeforeCommit = InjectFailure;
        Reject(delegate { removing.Remove(); }, "uninstall rollback after moving files");
        Assert(File.Exists(Tx.Under(root, Tx.Uninstaller)) && Tx.Digest(shell.Desktop) == desk,
               "uninstaller and shortcut restored");
        Put(root, "Blender/blender.exe", "modified by user");
        Put(root, "SlySdk.exe", "edited launcher");
        Put(root, "SlySdk.dll", "edited editor");
        File.WriteAllText(shell.Desktop, "foreign shortcut replacement");
        var final = Plan();
        Assert(final.Remove() == root && !File.Exists(Tx.Under(root, "SlySdk.exe")) &&
               !File.Exists(Tx.Under(root, "Samples/clean.slyn")) &&
               !File.Exists(Tx.Under(root, "Blender/blender.exe")) && !File.Exists(Tx.Under(root, "SlySdk.dll")) &&
               Read(final.Recovered, "Blender/blender.exe") == "modified by user" &&
               Read(final.Recovered, "SlySdk.exe") == "edited launcher" &&
               Read(final.Recovered, "SlySdk.dll") == "edited editor" &&
               Read(root, Tx.Stamp).Contains("Mode=Retained") &&
               Read(root, "Samples/changed.slyn") == "user project" &&
               Read(root, "Packages/starter.sly3mod") == "custom package" &&
               Read(root, "Other/private.txt") == "personal", "keep edited components outside user data");
        Assert(!File.Exists(shell.Start) && File.ReadAllText(shell.Desktop) == "foreign shortcut replacement" &&
               shell.Read(Shell.Apps, "DisplayName") == "" && shell.Read(Shell.Command, "") == "" &&
               shell.Read(Shell.Ext, "") == "AnotherApp.Project" && shell.Read(Shell.App, "EditorPreference") == "untouched" &&
               Read(profile, "preferences.txt") == "profile", "preserve foreign registrations, shortcuts and profile");
        Install(Plan(), false);
        Assert(Read(root, "Samples/changed.slyn") == "user project" &&
               Read(root, "Packages/starter.sly3mod") == "custom package" &&
               Read(root, "SlySdk.exe") == "second-SlySdk.exe" &&
               Read(root, "SlySdk.dll") == "second-SlySdk.dll" &&
               Read(root, "Blender/blender.exe") == "second-Blender/blender.exe" &&
               Read(final.Recovered, "SlySdk.exe") == "edited launcher" &&
               File.ReadAllText(shell.Desktop) == "foreign shortcut replacement",
               "direct reinstall uses package binaries and retains projects and recovery files");
    }

    private static void ChangedComponents()
    {
        Account("modified-components");
        string root = shell.DefaultRoot;
        Install(Plan());
        Put(root, "SlySdk.exe", "changed app");
        Put(root, "SlySdk.dll", "changed library");
        Put(root, "GuestRuntime/Sly3-Release.exe", "changed host");
        var update = Plan();
        update.FailBeforeCommit = InjectFailure;
        Reject(delegate { Install(update); }, "rollback when replacing modified app files");
        Assert(Read(root, "SlySdk.exe") == "changed app" && Read(root, "SlySdk.dll") == "changed library" &&
               Read(root, "GuestRuntime/Sly3-Release.exe") == "changed host", "original edited components restored");
        update = Plan();
        Install(update);
        Assert(Read(root, "SlySdk.exe") == "second-SlySdk.exe" && Read(root, "SlySdk.dll") == "second-SlySdk.dll" &&
               Read(root, "GuestRuntime/Sly3-Release.exe") == "second-GuestRuntime/Sly3-Release.exe" &&
               Read(update.Backup, "SlySdk.exe") == "changed app" &&
               Read(update.Backup, "SlySdk.dll") == "changed library" &&
               Read(update.Backup, "GuestRuntime/Sly3-Release.exe") == "changed host",
               "modified program files remain in backup and never replace fresh components");

        Put(root, "SlySdk.exe", "altered again");
        Put(root, "WorldEditor/Sly3-Release.exe", "altered editor");
        var removing = Plan();
        removing.FailBeforeCommit = InjectFailure;
        Reject(delegate { removing.Remove(); }, "rollback both uninstall directories");
        Assert(Read(root, "SlySdk.exe") == "altered again" &&
               Read(root, "WorldEditor/Sly3-Release.exe") == "altered editor" &&
               Read(root, "SlySdk.dll") == "second-SlySdk.dll" && Shell.Matches(shell.Start, root) &&
               shell.Read(Shell.Apps, "InstallLocation") == root, "uninstall rollback reunites modified and original files");
        removing = Plan();
        Assert(removing.Remove() == null && !Directory.Exists(root) &&
               Read(removing.Recovered, "SlySdk.exe") == "altered again" &&
               Read(removing.Recovered, "WorldEditor/Sly3-Release.exe") == "altered editor",
               "changed component recovery without a leftover installation root");
        Install(Plan());
        Assert(Read(root, "SlySdk.exe") == "second-SlySdk.exe" &&
               Read(removing.Recovered, "SlySdk.exe") == "altered again", "fresh reinstall with separate recovery");

        // A collision without any package provenance is still a hard stop.
        Put(root, "Projects/Personal.slyn", "personal");
        Plan().Remove();
        Put(root, "Blender/blender.exe", "unknown custom program");
        Reject(delegate { Install(Plan()); }, "refuse reinstall over unowned binary path");
        Assert(Read(root, "Blender/blender.exe") == "unknown custom program" &&
               Read(root, "Projects/Personal.slyn") == "personal", "unowned collision leaves all user files alone");
    }

    private static void LegacyGuides()
    {
        const string coupe = "0367038acc9a66330cd8a8f70b84c3816a841e695c3e384f47f20a2327b62d53";
        const string taxi = "be56498ccd26a763cd0f09e5761c3fba5dab18a324034bc75370c7f545a12e2c";
        const string jet = "089a8a23cd278d30950e74757409044bfd2ad36da6714e9099c287789a0f09f2";
        Assert(Tx.ReplaceR2Guide("Samples/canal-coupe/README.md", coupe, true) &&
               Tx.ReplaceR2Guide("Samples/canal-taxi/README.md", taxi, true) &&
               Tx.ReplaceR2Guide("Samples/jetpack/README.md", jet, true), "three known R2 guides yield to universal guides");
        Assert(!Tx.ReplaceR2Guide("Samples/canal-coupe/README.md", taxi, true) &&
               !Tx.ReplaceR2Guide("Samples/canal-taxi/README.md", taxi, false) &&
               !Tx.ReplaceR2Guide("Samples/private/README.md", jet, true) &&
               !Tx.ReplaceR2Guide("Samples/jetpack/README.md", new string('0', 64), true),
               "keep wrong-path, retired and edited R2 guides");
    }

    private static void Legacy(bool redirected)
    {
        Account(redirected ? "R2-redirected" : "R2");
        string root = shell.DefaultRoot;
        Put(root, "SlySdk.exe", "R2 app");
        Put(root, "SlySdk.dll", "post-R2 Open Seas update");
        Put(root, Tx.Uninstaller, "R2 uninstaller");
        Put(root, "Toolchain/llvm-mingw/bin/old.exe", "retired compiler");
        Put(root, "Samples/Local/test.slyn", "my legacy work");
        Put(root, "Samples/canal-coupe/PAL/Canal Coupe.slyn", "my PAL car");
        Put(root, "Samples/canal-coupe/USA/Canal Coupe.slyn", "my USA car");
        Put(root, "Samples/changed.slyn", "legacy sample");
        Put(root, "Samples/canal-coupe/README.md", "edited R2 guide");
        Put(root, "Samples/Local/README.md", "private guide");
        Put(root, "notes.txt", "private note");
        string marker = "[Studio]\r\nFamily=SlyForge.Studio.Windows.x64\r\nMode=Installed\r\nPath=" + root +
            "\r\nVersion=1.0.0\r\nDesktop=1\r\n[Samples]\r\ntime=12.34\r\n";
        File.WriteAllText(Tx.Under(root, Tx.Stamp), marker, Encoding.Unicode);
        shell.Register(root, true, true, false, false, "temporary", "1.0.0", 40);
        foreach (string key in new[] { "MarkerSha256", "DesktopSha256", "StartSha256" }) shell.Set(Shell.App, key, null);
        shell.Set(Shell.Apps, "QuietUninstallString", Shell.RemoveCommand(root) + " /S");
        shell.Commit();
        string menu = Tx.Digest(shell.Start);
        string direct = shell.Desktop, originalLink = Tx.Digest(direct);
        if (redirected) {
            // R2 created a real shortcut and recorded Desktop=1. The shell
            // folder is now behind a junction, like a redirected desktop.
            string account = Path.Combine(work, "R2-redirected");
            using (var process = Process.Start(new ProcessStartInfo(
                Path.Combine(Environment.SystemDirectory, "cmd.exe"), "/d /c mklink /J Redirected Desktop") {
                WorkingDirectory = account, UseShellExecute = false, CreateNoWindow = true })) {
                process.WaitForExit();
                Assert(process.ExitCode == 0, "R2 desktop junction created inside the fixture");
            }
            shell = new Shell(Path.GetDirectoryName(root), Path.GetDirectoryName(shell.Start),
                              Path.Combine(account, "Redirected"), values);
            Reject(delegate { OfflineSetup.CheckLocal(shell.Desktop); }, "R2 desktop ancestor rejected");
        }
        legacyApp = Tx.Digest(Tx.Under(root, "SlySdk.exe"));
        legacyRemove = Tx.Digest(Tx.Under(root, Tx.Uninstaller));
        Put(root, Tx.Uninstaller, "unrecognized");
        Reject(delegate { Plan(); }, "unmatched R2 uninstaller");
        Put(root, Tx.Uninstaller, "R2 uninstaller");
        Put(root, "SlySdk.exe", "foreign executable");
        Reject(delegate { Plan(); }, "unmatched R2 executable");
        Put(root, "SlySdk.exe", "R2 app");
        Put(root, Tx.Stamp, marker.Replace("Mode=Installed", "Mode=Portable"));
        Reject(delegate { Plan(); }, "never adopt portable");
        Put(root, Tx.Stamp, marker);
        shell.Set(Shell.Apps, "InstallLocation", work);
        Reject(delegate { Plan(); }, "inconsistent registration");
        shell.Restore();
        var update = Plan();
        Assert(update.Updating && update.DesktopAvailable == !redirected &&
               Read(root, Tx.Stamp).Contains("Desktop=1"), "R2 desktop state and UI choice");
        update.FailBeforeCommit = InjectFailure;
        Reject(delegate { Install(update, !redirected); }, "R2 rollback");
        Assert(Tx.Digest(direct) == originalLink, "R2 rollback preserves the desktop shortcut");
        Assert(Read(root, "SlySdk.dll") == "post-R2 Open Seas update" && Read(root, Tx.Stamp) == marker &&
               shell.Read(Shell.Apps, "DisplayVersion") == "1.0.0" &&
               shell.Read(Shell.Apps, "QuietUninstallString") == Shell.RemoveCommand(root) + " /S" &&
               Tx.Digest(Tx.Under(root, Tx.Uninstaller)) == legacyRemove, "restore old R2 identity and uninstaller");
        update = Plan();
        Install(update, !redirected);
        Assert(Tx.Digest(direct) == originalLink && Shell.Matches(direct, root) &&
               Read(root, Tx.Stamp).Contains("Desktop=1"), "R2 desktop link still points to the active editor");
        if (redirected)
            Assert(shell.Read(Shell.App, "DesktopSha256") == "", "no ownership of redirected desktop");
        Assert(!File.Exists(Tx.Under(root, "Toolchain/llvm-mingw/bin/old.exe")) &&
               Read(update.Backup, "Toolchain/llvm-mingw/bin/old.exe") == "retired compiler" &&
               Read(root, "Samples/Local/test.slyn") == "my legacy work" && Read(root, "notes.txt") == "private note" &&
               Read(root, "Samples/changed.slyn") == "legacy sample" && Tx.Digest(shell.Start) == menu &&
               shell.Read(Shell.Apps, "QuietUninstallString") == "" && shell.Read(Shell.Ext, "") == Shell.ProgId,
               "migrate R2 and later DLL, keep projects, retire old toolchain");
        const string car = "Samples/canal-coupe/Canal Coupe.slyn";
        Assert(Read(root, car) == "second-" + car &&
               Read(root, "Samples/canal-coupe/PAL/Canal Coupe.slyn") == "my PAL car" &&
               Read(root, "Samples/canal-coupe/USA/Canal Coupe.slyn") == "my USA car",
               "add a universal project alongside edited PAL and USA copies");
        Assert(Read(root, "Samples/canal-coupe/README.md") == "edited R2 guide" &&
               Read(root, "Samples/Local/README.md") == "private guide" &&
               Read(root, "Samples/jetpack/README.md") == "second-Samples/jetpack/README.md",
               "upgrade keeps edited and private guides and adds the new guide when absent");
        Plan().Remove();
        Assert(!File.Exists(Tx.Under(root, car)) &&
               Read(root, "Samples/canal-coupe/PAL/Canal Coupe.slyn") == "my PAL car" &&
               Read(root, "Samples/canal-coupe/USA/Canal Coupe.slyn") == "my USA car",
               "uninstall only the pristine universal project");
        Assert(Read(root, "Samples/canal-coupe/README.md") == "edited R2 guide" &&
               Read(root, "Samples/Local/README.md") == "private guide" &&
               !File.Exists(Tx.Under(root, "Samples/jetpack/README.md")), "uninstall preserves edited guides");
        Assert(shell.Read(Shell.Ext, "") == "" && !File.Exists(shell.Start) &&
               (redirected ? Tx.Digest(direct) == originalLink : !File.Exists(direct)),
               "remove local shortcuts only, preserve redirected R2 desktop bytes");
    }

    private static void Guards()
    {
        Account("guards");
        foreach (var bad in new[] { "../other", "x/y/../../other", "D:/x", "x\\y", "x:stream",
                                     "xyz.", "x//y", "CON", "nul.log", new string('a', 250) }) {
            string item = bad;
            Reject(delegate { Tx.Under(work, item); }, "unsafe relative name");
        }
        Put(shell.DefaultRoot, "personal.txt", "do not replace");
        Reject(delegate { Plan(); }, "do not replace unknown folder");
        Account("preview");
        Put(shell.DefaultRoot + " Preview 0123456789", "SlySdk.exe", "unregistered preview");
        Reject(delegate { Plan().Preflight(); }, "refuse duplicate unregistered preview");
        Account("links");
        string target = Directory.CreateDirectory(Path.Combine(work, "LinkTarget")).FullName;
        Put(target, "untouched.txt", "keep");
        // Literal relative fixture names. No user path is interpreted by cmd.
        using (var process = Process.Start(new ProcessStartInfo(
            Path.Combine(Environment.SystemDirectory, "cmd.exe"), "/d /c mklink /J LinkJunction LinkTarget") {
            WorkingDirectory = work, UseShellExecute = false, CreateNoWindow = true })) {
            process.WaitForExit();
            Assert(process.ExitCode == 0, "private junction fixture created");
        }
        Reject(delegate { OfflineSetup.CheckLocal(Path.Combine(work, "LinkJunction", "missing")); },
               "junction in a missing file's ancestors");
        Put(target, "SlyForge Studio.lnk", "foreign link");
        shell = new Shell(Path.GetDirectoryName(shell.DefaultRoot), Path.GetDirectoryName(shell.Start),
                          Path.Combine(work, "LinkJunction"), values);
        var redirected = Plan();
        Assert(!redirected.DesktopAvailable && redirected.MenuAvailable, "redirected desktop is optional");
        Install(redirected);
        Install(Plan());
        Plan().Remove();
        Assert(Read(target, "untouched.txt") == "keep" && Read(target, "SlyForge Studio.lnk") == "foreign link",
               "install, update and remove without touching redirected desktop");
        string source = Directory.CreateDirectory(Path.Combine(work, "original")).FullName;
        Put(source, "original.txt", "original");
        string backup = Path.Combine(work, "backup");
        Reject(delegate { Tx.Switch(source, Path.Combine(work, "missing"), backup, delegate {}, delegate {}); },
               "second rename failure");
        Assert(Read(source, "original.txt") == "original" && !Directory.Exists(backup), "restore after rename failure");
        Account("clean");
        var app = Plan();
        app.Install(false, false, delegate {}, Fill);
        Assert(!File.Exists(shell.Start) && !File.Exists(shell.Desktop), "honor unchecked shortcuts");
        Assert(Plan().Remove() == null && !Directory.Exists(shell.DefaultRoot) && values.Count == 0,
               "clean uninstall leaves no files or values");
    }

    [STAThread]
    public static int Main()
    {
        if (Environment.GetEnvironmentVariable("GITHUB_ACTIONS") != "true" ||
            Environment.GetEnvironmentVariable("RUNNER_ENVIRONMENT") != "github-hosted") return 2;
        try {
            string temp = Environment.GetEnvironmentVariable("RUNNER_TEMP");
            if (String.IsNullOrWhiteSpace(temp) || !Path.IsPathRooted(temp) || !Directory.Exists(temp)) return 2;
            string parent = Path.Combine(temp, "workbench");
            work = Path.Combine(parent, "maintenance-check");
            OfflineSetup.CheckLocal(work);
            if (Directory.Exists(work) || File.Exists(work)) return 2;
            Directory.CreateDirectory(work);
            setup = Path.Combine(parent, "checked", "SlyForge", "Setup.exe");
            OfflineSetup.CheckLocal(setup);
            string realList = Path.Combine(parent, "checked", "SlyForge", "Payload", "files.tsv");
            Assert(Tx.ReadFiles(realList, Pins.Manifest, Path.Combine(parent, "stage-check")).Count == Pins.Count,
                   "the actual payload is accepted by the uninstall inventory reader");
            Payload("first");
            Managed();
            ChangedComponents();
            LegacyGuides();
            Legacy(false);
            Legacy(true);
            Guards();
            ExistingUserUpdate();
            Console.WriteLine("Passed " + checks + " isolated Studio maintenance checks.");
            return 0;
        }
        catch (Exception issue) { Console.Error.WriteLine(issue); return 1; }
    }
}
