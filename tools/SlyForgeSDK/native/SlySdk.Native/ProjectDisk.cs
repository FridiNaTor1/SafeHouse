using System.IO;

namespace SlySdk.Native;

// Read the ZIP and its digest from the same revision. A guest revision also
// covers the checkout's marker, editable manifest, sources and linked assets.
internal sealed record ProjectDisk(string PathName, ProjectArchive Archive, GuestWorkspace? Guest,
    string Revision, ProjectSession Session)
{
    internal static ProjectDisk Open(string file) => Open(file, null)!;

    // Only the interactive Open action can offer to unpack a standalone project.
    // Watchers, recovery and CLI reads must remain side-effect free.
    internal static ProjectDisk? Open(string file, Func<string, string?>? chooseParent)
    {
        file = Path.GetFullPath(file);
        using var guard = File.OpenRead(file);
        var archive = ProjectArchive.Load(file);
        // The bundled examples have a marker for reference, but opening them in place
        // would put the user's new sources and build products in the install directory.
        var bundled = file.StartsWith(Path.Combine(AppContext.BaseDirectory, "Samples") + Path.DirectorySeparatorChar,
            StringComparison.OrdinalIgnoreCase);
        if (chooseParent != null && GuestWorkspace.IsGuest(archive) &&
            Path.GetExtension(file).Equals(".slyn", StringComparison.OrdinalIgnoreCase) &&
            (bundled || !Path.Exists(Path.Combine(Path.GetDirectoryName(file)!, GuestWorkspace.Marker))))
        {
            ProjectSession.Read(archive);
            var name = Path.GetFileNameWithoutExtension(file);
            if (bundled && Path.GetFileName(Path.GetDirectoryName(file)) is "PAL" or "USA")
                name += " - " + Path.GetFileName(Path.GetDirectoryName(file));
            var parent = chooseParent(name);
            if (parent == null) return null;
            var target = Path.Combine(parent, name, Path.GetFileName(file));
            return Open(GuestWorkspace.CreateRecovered(archive, target));
        }
        var guest = GuestWorkspace.IsGuest(archive) ? GuestWorkspace.Load(archive, file) : null;
        return new(file, archive, guest, guest?.Revision() ?? ProjectArchive.FileHash(file), ProjectSession.Read(archive));
    }

    internal static bool Matches(string file, string revision, bool guest)
    {
        try { return (guest ? Open(file).Revision : ProjectArchive.FileHash(file)) == revision; }
        catch (Exception) { return false; } // unreadable, invalid or removed is a conflict
    }

    // Classic projects can share ordinary folders. Check the actual destination,
    // including existing ancestors of a new copy, before creating anything there.
    internal static void CheckDestination(string file, bool export = false)
    {
        var extension = export ? ".sly3mod" : ".slyn";
        if (!Path.IsPathFullyQualified(file) || !Path.GetExtension(file).Equals(extension, StringComparison.OrdinalIgnoreCase)
            || file.StartsWith(@"\\?\") || file.StartsWith(@"\\.\"))
            throw new InvalidDataException($"Choose a {extension} file.");
        file = Path.GetFullPath(file);
        ProjectArchive.ValidatePath(Path.GetFileName(file));
        RejectLink(file);
        for (var dir = Directory.GetParent(file); dir != null; dir = dir.Parent)
        {
            var path = dir.FullName;
            RejectLink(path);
            if (File.Exists(Path.Combine(path, "CMakeCache.txt")) ||
                File.Exists(Path.Combine(path, "SlySdk.exe")) ||
                File.Exists(Path.Combine(path, "SlySdk.Native.csproj")) ||
                File.Exists(Path.Combine(path, "Sly3-Release.exe")) ||
                Directory.Exists(Path.Combine(path, "Sly3-Release")) ||
                Directory.Exists(Path.Combine(path, "tools", "SlyForgeSDK")) ||
                File.Exists(Path.Combine(path, "extraction_manifest.json")) ||
                (!export && File.Exists(Path.Combine(path, GuestWorkspace.Marker))))
                throw new InvalidDataException("Choose a folder outside the engine, build, SDK, game data and C++ checkout.");
        }
    }

    private static void RejectLink(string path)
    {
        try
        {
            var attributes = File.GetAttributes(path);
            if ((attributes & FileAttributes.ReparsePoint) == 0) return;
            // Cloud placeholders can be reparse points without redirecting the path.
            FileSystemInfo item = (attributes & FileAttributes.Directory) != 0 ? new DirectoryInfo(path) : new FileInfo(path);
            if (item.LinkTarget != null)
                throw new InvalidDataException("Choose a destination outside linked files and folders.");
        }
        catch (FileNotFoundException) { }
        catch (DirectoryNotFoundException) { }
    }

    internal static string Backup(string file, string revision, bool guest)
    {
        if (!guest) CheckDestination(file); // The approval dialog may have been open for some time.
        using var guard = File.OpenRead(file);
        if (!Matches(file, revision, guest)) throw new IOException("Cannot migrate a changed project.");
        var backup = file + ".pre-v2-" + ProjectArchive.FileHash(file)[..12] + ".bak";
        RejectLink(backup);
        if (!File.Exists(backup)) File.Copy(file, backup, overwrite:false);
        if (ProjectArchive.FileHash(file) != ProjectArchive.FileHash(backup))
            throw new IOException("The migration backup does not match the project.");
        return backup;
    }

    internal static FileSystemWatcher Watch(string file, bool guest, Action changed)
    {
        var root = Path.GetDirectoryName(file)!;
        var watcher = new FileSystemWatcher(root)
        {
            IncludeSubdirectories = guest,
            Filter = guest ? "*" : Path.GetFileName(file),
            NotifyFilter = NotifyFilters.LastWrite | NotifyFilters.Size | NotifyFilters.FileName | NotifyFilters.DirectoryName
        };
        bool Related(string? name)
        {
            if (name == null || !guest) return true;
            name = name.Replace('\\','/');
            return name.Equals(Path.GetFileName(file), StringComparison.OrdinalIgnoreCase)
                || name.Equals(GuestWorkspace.Marker, StringComparison.OrdinalIgnoreCase)
                || name.Equals(GuestWorkspace.Manifest, StringComparison.OrdinalIgnoreCase)
                || new[] { "src", "include", "files", "assets", "data", "vehicle" }.Any(dir =>
                    name.Equals(dir, StringComparison.OrdinalIgnoreCase) || name.StartsWith(dir + "/", StringComparison.OrdinalIgnoreCase));
        }
        void Notify(object sender, FileSystemEventArgs e)
        {
            if (Related(e.Name) || e is RenamedEventArgs moved && Related(moved.OldName)) changed();
        }
        watcher.Changed += Notify;
        watcher.Created += Notify;
        watcher.Deleted += Notify;
        watcher.Renamed += Notify;
        watcher.Error += (_, _) => changed();
        try { watcher.EnableRaisingEvents = true; return watcher; }
        catch { watcher.Dispose(); throw; }
    }
}
