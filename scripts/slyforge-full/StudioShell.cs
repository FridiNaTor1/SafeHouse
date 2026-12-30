// Only per-user Studio values and shortcuts. The CI entry point injects an
// in-memory store and two ordinary fixture folders instead of shell locations.
using System;
using System.Collections.Generic;
using System.IO;
using System.Runtime.InteropServices;
using Microsoft.Win32;

internal sealed class StudioShell
{
    internal const string App = @"Software\SlyForgeStudio";
    internal const string ReviewKey = @"Software\SlySDK";
    internal const string ReviewValue = "ModReviewExecutable";
    private const string ProjectUrl = "https://github.com/Mr-Shakos/SafeHouse";
    internal const string Apps = @"Software\Microsoft\Windows\CurrentVersion\Uninstall\SlyForgeStudio";
    internal const string Ext = @"Software\Classes\.slyn";
    internal const string ProgId = "SlyForgeStudio.Project";
    internal const string Project = @"Software\Classes\" + ProgId;
    internal const string Command = Project + @"\shell\open\command";
    const string Link = "SlyForge Studio.lnk";
    internal readonly string DefaultRoot, Start, Desktop;
    private readonly Dictionary<string, object> memory;
    private readonly Stack<Action> undo = new Stack<Action>();
    private static readonly StringComparer Win = StringComparer.OrdinalIgnoreCase;

    internal StudioShell(string programs, string menu, string desktop, Dictionary<string, object> mock)
    {
        DefaultRoot = Path.Combine(programs, OfflineSetup.Label);
        Start = Path.Combine(menu, Link);
        Desktop = Path.Combine(desktop, Link);
        memory = mock;
    }

    private object Get(string key, string name)
    {
        if (memory != null) {
            object stored;
            return memory.TryGetValue(key + "|" + name, out stored) ? stored : null;
        }
        using (var k = Registry.CurrentUser.OpenSubKey(key)) {
            if (k == null) return null;
            object value = k.GetValue(name, null, RegistryValueOptions.DoNotExpandEnvironmentNames);
            if (value != null && k.GetValueKind(name) != RegistryValueKind.String &&
                k.GetValueKind(name) != RegistryValueKind.DWord)
                throw new InvalidDataException(key + " / " + name);
            return value;
        }
    }

    internal string Read(string key, string name)
    {
        object value = Get(key, name);
        if (value != null && !(value is string)) throw new InvalidDataException(key + " / " + name);
        return (string)value ?? "";
    }

    private void Write(string key, string name, object value)
    {
        if (memory != null) {
            if (value == null) memory.Remove(key + "|" + name);
            else memory[key + "|" + name] = value;
            return;
        }
        if (value != null) {
            using (var k = Registry.CurrentUser.CreateSubKey(key))
                k.SetValue(name, value, value is int ? RegistryValueKind.DWord : RegistryValueKind.String);
            return;
        }
        using (var k = Registry.CurrentUser.OpenSubKey(key, true))
            if (k != null) k.DeleteValue(name, false);
        // Never remove a non-empty key, a user's unrelated values or UserChoice.
        for (string p = key; p == App || p == Apps || p == ReviewKey || p.StartsWith(Ext, StringComparison.Ordinal) ||
             p.StartsWith(Project, StringComparison.Ordinal); p = p.Substring(0, p.LastIndexOf('\\'))) {
            using (var k = Registry.CurrentUser.OpenSubKey(p))
                if (k == null || k.ValueCount != 0 || k.SubKeyCount != 0) break;
            Registry.CurrentUser.DeleteSubKey(p, false);
        }
    }

    internal void Set(string key, string name, object value)
    {
        object was = Get(key, name);
        if (Object.Equals(was, value)) return;
        undo.Push(delegate {
            object current = Get(key, name);
            if (Object.Equals(current, was)) return;
            if (!Object.Equals(current, value)) throw new IOException(key + " / " + name);
            Write(key, name, was);
        });
        Write(key, name, value);
        if (!Object.Equals(Get(key, name), value)) throw new IOException(key + " / " + name);
    }

    private void ClearOwn(string key, string name, object expected)
    {
        if (Object.Equals(Get(key, name), expected)) Set(key, name, null);
    }

    private static string Quote(string value) { return "\"" + value + "\""; }
    internal static string OpenCommand(string root) { return Quote(Path.Combine(root, "SlySdk.exe")) + " \"%1\""; }
    internal static string RemoveCommand(string root) { return Quote(Path.Combine(root, StudioMaintenance.Uninstaller)); }
    private static string ProjectIcon(string root) { return Quote(Path.Combine(root, "SlyForge.Project.ico")) + ",0"; }

    internal void CheckAssociation(string root)
    {
        string existing = Read(Command, "");
        if (existing.Length != 0 && !Win.Equals(existing, OpenCommand(root)))
            throw new InvalidDataException(OfflineSetup.T("Een andere app gebruikt ", "Another app uses ") + ProgId);
    }

    private static dynamic Shortcut(string path)
    {
        dynamic shell = Activator.CreateInstance(Type.GetTypeFromProgID("WScript.Shell", true));
        return shell.CreateShortcut(path);
    }

    internal static bool Matches(string path, string root)
    {
        OfflineSetup.CheckLocal(path);
        if (!File.Exists(path)) return false;
        dynamic link = Shortcut(path);
        return Win.Equals((string)link.TargetPath, Path.Combine(root, "SlySdk.exe")) &&
               String.IsNullOrEmpty((string)link.Arguments);
    }

    // Shell folders may be redirected to a cloud provider, junction or share.
    // They are optional. Never inspect, create or remove a link through one.
    internal static bool LocalLink(string path)
    {
        try {
            OfflineSetup.CheckLocal(path);
            return Directory.Exists(Path.GetDirectoryName(path));
        }
        catch (InvalidDataException) { return false; }
        catch (IOException) { return false; }
        catch (UnauthorizedAccessException) { return false; }
    }

    private string EnsureLink(string path, string root, bool requested, bool legacy, string previous)
    {
        if ((!requested && !legacy && previous == "") || !LocalLink(path)) return "";
        OfflineSetup.CheckLocal(path);
        if (File.Exists(path)) {
            // Keep the entire shortcut, including custom arguments, icons and hotkeys.
            if (!Matches(path, root)) return "";
            string fingerprint = StudioMaintenance.Digest(path);
            return legacy || Win.Equals(previous, fingerprint) ? fingerprint : "";
        }
        if (!requested) return "";
        string folder = Path.GetDirectoryName(path);
        if (!Directory.Exists(folder)) throw new DirectoryNotFoundException(folder);
        string temporary = Path.Combine(folder, ".sf-" + Guid.NewGuid().ToString("N") + ".lnk");
        OfflineSetup.CheckLocal(temporary);
        dynamic link = Shortcut(temporary);
        link.TargetPath = Path.Combine(root, "SlySdk.exe");
        link.WorkingDirectory = root;
        link.Description = OfflineSetup.Label;
        link.Save();
        if (!Matches(temporary, root)) throw new IOException(temporary);
        string digest = StudioMaintenance.Digest(temporary);
        File.Move(temporary, path);
        undo.Push(delegate {
            if (StudioMaintenance.Digest(path) != digest) throw new IOException(path);
            File.Delete(path);
        });
        return digest;
    }

    private void ForgetLink(string path, string hash, string root)
    {
        if (String.IsNullOrEmpty(hash) || !LocalLink(path) || !File.Exists(path) || StudioMaintenance.Digest(path) != hash ||
            !Matches(path, root)) return;
        byte[] bytes = File.ReadAllBytes(path);
        File.Delete(path);
        undo.Push(delegate {
            OfflineSetup.CheckLocal(path);
            using (var output = new FileStream(path, FileMode.CreateNew, FileAccess.Write, FileShare.None))
                output.Write(bytes, 0, bytes.Length);
        });
    }

    internal void Register(string root, bool menu, bool desktop, bool legacy, bool hadDesktop,
                           string marker, string version, int kilobytes)
    {
        CheckAssociation(root);
        string menuDigest = EnsureLink(Start, root, menu, legacy, Read(App, "StartSha256"));
        string desktopDigest = EnsureLink(Desktop, root, desktop, legacy && hadDesktop, Read(App, "DesktopSha256"));
        Set(App, "InstallDirectory", root);
        Set(App, "MarkerSha256", marker);
        Set(App, "StartSha256", menuDigest);
        Set(App, "DesktopSha256", desktopDigest);
        Set(Apps, "InstallLocation", root);
        Set(Apps, "DisplayVersion", version);
        Set(Apps, "Publisher", "Mr-Shakos");
        if (Get(Apps, "URLInfoAbout") == null) Set(Apps, "URLInfoAbout", ProjectUrl);
        Set(Apps, "DisplayIcon", Path.Combine(root, "SlySdk.exe") + ",0");
        Set(Apps, "UninstallString", RemoveCommand(root));
        if (Win.Equals(Read(Apps, "QuietUninstallString"), RemoveCommand(root) + " /S"))
            Set(Apps, "QuietUninstallString", null);
        Set(Apps, "NoRepair", 1);
        Set(Apps, "NoModify", 1);
        Set(Apps, "EstimatedSize", kilobytes);
        Set(Ext + @"\OpenWithProgids", ProgId, "");
        if (Read(Ext, "").Length == 0) Set(Ext, "", ProgId);
        Set(Project, "", "SlyForge Studio project");
        Set(Project + @"\DefaultIcon", "", ProjectIcon(root));
        Set(Command, "", OpenCommand(root));
        // The standalone SafeHouse launcher uses this fallback only when a
        // bundled reviewer is absent. Never replace a user's existing choice.
        string reviewer = Path.Combine(root, "SlySdk.exe");
        if (Get(ReviewKey, ReviewValue) == null && File.Exists(reviewer) &&
            File.Exists(Path.Combine(root, "SlyForge.Cli.exe"))) {
            Set(ReviewKey, ReviewValue, reviewer);
            Set(App, "RegisteredReviewer", reviewer);
        }
        Set(Apps, "DisplayName", OfflineSetup.Label);
    }

    internal void Unregister(string root, string version)
    {
        ForgetLink(Start, Read(App, "StartSha256"), root);
        ForgetLink(Desktop, Read(App, "DesktopSha256"), root);
        if (Win.Equals(Read(Command, ""), OpenCommand(root))) {
            ClearOwn(Ext, "", ProgId);
            ClearOwn(Ext + @"\OpenWithProgids", ProgId, "");
            ClearOwn(Project + @"\DefaultIcon", "", ProjectIcon(root));
            ClearOwn(Project, "", "SlyForge Studio project");
            Set(Command, "", null);
        }
        ClearOwn(Apps, "DisplayVersion", version);
        ClearOwn(Apps, "Publisher", "Mr-Shakos");
        ClearOwn(Apps, "URLInfoAbout", ProjectUrl);
        ClearOwn(Apps, "DisplayIcon", Path.Combine(root, "SlySdk.exe") + ",0");
        ClearOwn(Apps, "NoRepair", 1);
        ClearOwn(Apps, "NoModify", 1);
        Set(Apps, "EstimatedSize", null);
        if (Win.Equals(Read(Apps, "QuietUninstallString"), RemoveCommand(root) + " /S"))
            Set(Apps, "QuietUninstallString", null);
        Set(Apps, "UninstallString", null);
        Set(Apps, "InstallLocation", null);
        Set(Apps, "DisplayName", null);
        string reviewer = Path.Combine(root, "SlySdk.exe");
        if (Object.Equals(Get(App, "RegisteredReviewer"), reviewer)) {
            ClearOwn(ReviewKey, ReviewValue, reviewer);
            ClearOwn(App, "RegisteredReviewer", reviewer);
        }
        foreach (string name in new[] { "InstallDirectory", "StartSha256", "DesktopSha256", "MarkerSha256" })
            Set(App, name, null);
    }

    [DllImport("shell32.dll")]
    private static extern void SHChangeNotify(uint eventId, uint flags, IntPtr item1, IntPtr item2);

    internal void Commit()
    {
        if (memory == null) SHChangeNotify(0x08000000, 0, IntPtr.Zero, IntPtr.Zero);
        undo.Clear();
    }

    internal void Restore()
    {
        Exception problem = null;
        while (undo.Count > 0) try { undo.Pop()(); } catch (Exception ex) { problem = ex; }
        if (problem != null) throw new IOException("Windows / SlyForge Studio", problem);
    }
}
