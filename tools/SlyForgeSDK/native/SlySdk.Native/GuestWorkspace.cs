using System.IO;
using System.Security.Cryptography;
using System.Text;
using System.Text.Json;
using System.Text.RegularExpressions;

namespace SlySdk.Native;

// .slyn remains the portable source snapshot. Beside it, ordinary files are the
// editable checkout. Never extract arbitrary names from a project archive.
internal sealed partial class GuestWorkspace
{
    internal const string Schema = "slyforge.guest/1";
    internal const string Marker = "slyforge.project.json";
    internal const string Manifest = "manifest.json";
    internal string Root { get; }
    internal string FileName { get; }
    internal static string Kit => Path.Combine(AppContext.BaseDirectory, "GuestSDK");
    private readonly object saveGate = new();
    private Dictionary<string,string> stamps = new(StringComparer.OrdinalIgnoreCase);
    private static readonly UTF8Encoding Utf8 = new(false,true);

    internal static bool IsGuest(ProjectArchive? p) => p?.Manifest["workspace"]?.ToString() == Schema;
    internal const string CMain = "src/main.c";
    internal const string CppMain = "src/main.cpp";

    // Keep the existing C++ entry point in a mixed project, regardless of enumeration order.
    internal static string? EntrySource(IEnumerable<string> names)
    {
        string? c = null;
        foreach (var name in names) {
            if (name == CppMain) return CppMain;
            if (name == CMain) c = CMain;
        }
        return c;
    }

    internal static string MainSource(ProjectArchive project) => EntrySource(project.Entries.Keys)
        ?? throw new InvalidDataException("Missing src/main.cpp or src/main.c.");

    internal static bool UsesC(string path, IEnumerable<string> names) =>
        path.EndsWith(".c", StringComparison.Ordinal) ||
        (path.EndsWith(".h", StringComparison.Ordinal) && EntrySource(names) == CMain);

    internal static bool Source(string name) =>
        GuestShaders.Source(name) ||
        Regex.IsMatch(name, @"\A(?:src/[A-Za-z0-9_][A-Za-z0-9_.-]*\.(?:cpp|c)|include/[A-Za-z0-9_][A-Za-z0-9_.-]*\.h(?:pp)?)\z");
    private static bool Editable(string name) => name == Manifest || Source(name);
    private string[] assets=[];
    private bool Tracked(string name) => Editable(name) || GuestShaderImages.IsImage(name) ||
        assets.Contains(name,StringComparer.Ordinal) || GuestLibrary.AssetName(name);
    internal static string Hash(byte[] bytes) => Convert.ToHexString(SHA256.HashData(bytes));

    private GuestWorkspace(string file)
    {
        FileName = Path.GetFullPath(file);
        Root = Path.GetDirectoryName(FileName)!;
        if (!Path.IsPathFullyQualified(file) || !Path.GetExtension(file).Equals(".slyn",StringComparison.OrdinalIgnoreCase)
            || Root.StartsWith(@"\\") || Directory.GetParent(Root) == null)
            throw new InvalidDataException("Choose a dedicated local C/C++ mod folder.");
        ProjectArchive.ValidatePath(Path.GetFileName(file));
        CheckRoot();
    }

    private void CheckRoot()
    {
        for (var dir = new DirectoryInfo(Root); dir != null; dir = dir.Parent)
        {
            if (!dir.Exists) continue;
            var path = dir.FullName;
            if ((dir.Attributes & FileAttributes.ReparsePoint) != 0 ||
                File.Exists(Path.Combine(path,"CMakeCache.txt")) ||
                File.Exists(Path.Combine(path,"SlySdk.exe")) ||
                File.Exists(Path.Combine(path,"Sly3-Release.exe")) ||
                Directory.Exists(Path.Combine(path,"Sly3-Release")) ||
                Directory.Exists(Path.Combine(path,"tools","SlyForgeSDK")) ||
                File.Exists(Path.Combine(path,"SlySdk.Native.csproj")) ||
                Directory.Exists(Path.Combine(path,"World")) ||
                Directory.Exists(Path.Combine(path,"installations")) ||
                (path != Root && File.Exists(Path.Combine(path,Marker))))
                throw new InvalidDataException("Choose a local folder outside engine, game, SDK, build and linked directories.");
        }
    }

    internal string Safe(string name)
    {
        CheckRoot();
        string path = Root;
        foreach (var part in ProjectArchive.ValidatePath(name))
        {
            path = Path.Combine(path, part);
            try {
                if ((File.GetAttributes(path) & FileAttributes.ReparsePoint) != 0)
                    throw new InvalidDataException("Linked paths not allowed: " + name);
            } catch (FileNotFoundException) { }
              catch (DirectoryNotFoundException) { }
        }
        return path;
    }

    private static byte[] Read(string path, long limit)
    {
        using var input = File.OpenRead(path);
        if (input.Length > limit) throw new InvalidDataException("Oversized mod file: " + path);
        var bytes = new byte[(int)input.Length];
        input.ReadExactly(bytes);
        return bytes;
    }

    internal static string Create(string file,string? kind=null,string? original=null,bool deriveIdentity=false,
        string? author=null,bool speedCamera=false,GuestGarage? garage=null,bool uiWorkshop=false)
    {
        var ws = new GuestWorkspace(file);
        if (Directory.Exists(ws.Root) || File.Exists(ws.Root)) throw new IOException("Choose a new, unused folder.");
        ws.WriteNew(CreateStarter(Path.GetFileNameWithoutExtension(ws.FileName), kind, original, deriveIdentity, author, speedCamera, garage, uiWorkshop));
        return ws.FileName;
    }

    internal static string CreateC(string file, string? author = null, string? region = null)
    {
        if (region is not (null or "Europe" or "USA"))
            throw new ArgumentException("Expected Europe or USA.", nameof(region));
        var project = CreateStarter(Path.GetFileNameWithoutExtension(file), author: author, cGuest: true);
        if (region != null) project.Manifest["regions"] = new System.Text.Json.Nodes.JsonArray(region);
        return CreateRecovered(project, file);
    }

    internal static ProjectArchive CreateStarter(string name,string? kind=null,string? original=null,
        bool deriveIdentity=false,string? author=null,bool speedCamera=false,GuestGarage? garage=null,bool uiWorkshop=false,
        bool cGuest=false)
    {
        if ((cGuest && (speedCamera || uiWorkshop || kind != null)) ||
            (speedCamera && uiWorkshop) || ((speedCamera || uiWorkshop) && kind != null) || (garage != null && kind != "coupe"))
            throw new ArgumentException("Choose a single project template.");
        var project = kind == null ? ProjectArchive.Create(name, author ?? Environment.UserName, "") : GuestBehavior.FromSample(kind,original!,deriveIdentity ? name : null,garage);
        return Initialize(project, speedCamera, uiWorkshop, cGuest);
    }

    // Built-in samples and imported projects use the same ABI and permission defaults.
    internal static ProjectArchive Initialize(ProjectArchive project, bool speedCamera = false,
        bool uiWorkshop = false, bool cGuest = false)
    {
        string? kind = GuestBehavior.Kind(project);
        string id=project.Manifest["id"]!.ToString();
        bool extended=GuestBehavior.Extended(project);
        project.Manifest["workspace"] = Schema;
        project.Manifest["projectGuid"] = Guid.NewGuid().ToString("D");
        // Keep the regions from the project or imported sample. New generic projects already target both.
        if (cGuest) {
            project.Entries[CMain] = Read(Path.Combine(Kit,"samples","c","main.c"), 1024*1024);
        }
        else if(speedCamera || uiWorkshop) {
            project.SetText("src/main.cpp", File.ReadAllText(Path.Combine(Kit,"samples",uiWorkshop ? "ui-workshop" : "camera","main.cpp")));
        }
        else if(kind==null) foreach (string item in new[]{"src/main.cpp","src/message.cpp","include/message.hpp"})
            project.SetText(item, File.ReadAllText(Path.Combine(Kit,"starter",item)));
        project.SetText(Manifest, JsonSerializer.Serialize(new {
            id = project.Manifest["id"]!.ToString(), version = project.Version,
            runtime = GuestBehavior.Runtime(kind,id,extended),
            permissions = GuestBehavior.Role(kind,extended) switch {
                null when uiWorkshop => new[] { "runtime.basic", "hud.write", GuestLibrary.UiDrawPermission, GuestLibrary.UiInputPermission },
                null when speedCamera => new[] { "runtime.basic", "hud.write", "player.read", "entity.read",
                    GuestLibrary.CameraReadPermission, GuestLibrary.CameraWritePermission },
                "vehicle" => new[] { "runtime.basic", "behavior.vehicle", GuestLibrary.PanelPermission, GuestLibrary.MenuPermission },
                "ability" => new[] { "runtime.basic", "behavior.ability", GuestLibrary.PanelPermission },
                var role => new[] { "runtime.basic", role == null ? "hud.write" : "behavior." + role }
            }
        }, new JsonSerializerOptions{WriteIndented=true}) + "\n");
        return project;
    }

    // The guest payload and editable sources have independent byte budgets.
    // Keep the shared file-count bound used by interrupted-save recovery.
    internal struct CheckoutBudget
    {
        private int count, sourceBytes, privateBytes;

        internal void Include(string name, int length)
        {
            if (++count > 128 || length > 1024*1024)
                throw new InvalidDataException("Expected up to 128 project files of at most 1 MiB each.");
            if (GuestShaderImages.IsImage(name)) GuestShaderImages.CheckEntry(name, length);
            else if (GuestLibrary.AssetName(name)) GuestLibrary.CheckAssetTotal(privateBytes += length);
            else if ((sourceBytes += length) > 8*1024*1024)
                throw new InvalidDataException("C/C++ source and built-in behavior files exceed 8 MiB.");
        }
    }

    private KeyValuePair<string,byte[]>[] Checkout(ProjectArchive project)
    {
        GuestShaderImages.Validate(project);
        var files = project.Entries.Where(x => Tracked(x.Key)).ToArray();
        var budget = new CheckoutBudget();
        if (!project.Entries.ContainsKey(Manifest) || EntrySource(project.Entries.Keys) == null ||
            assets.Any(name => !project.Entries.ContainsKey(name)))
            throw new InvalidDataException("Missing C/C++ source, manifest or required asset.");
        foreach (var (name, bytes) in files) {
            budget.Include(name, bytes.Length);
            ProjectArchive.ValidatePath(name);
            if (Editable(name)) Utf8.GetCharCount(bytes);
        }
        return files;
    }

    private void WriteNew(ProjectArchive project)
    {
        assets=GuestBehavior.Assets(GuestBehavior.Kind(project),project.Manifest["id"]!.ToString(),GuestBehavior.Extended(project));
        var files = Checkout(project);
        ProjectSession.Read(project).Write(project, "scripts",
            project.Entries.ContainsKey(GuestShaders.Fragment) ? GuestShaders.Fragment : MainSource(project));
        Directory.CreateDirectory(Root);
        if (Directory.EnumerateFileSystemEntries(Root).Any()) throw new IOException("Folder is no longer empty.");
        foreach (var folder in new[]{"assets","src","include"}) Directory.CreateDirectory(Safe(folder));
        Write(Safe(Marker), JsonSerializer.SerializeToUtf8Bytes(new {
            schema=Schema, projectGuid=project.Manifest["projectGuid"]!.ToString(), project=Path.GetFileName(FileName)
        }), false);
        foreach (var (name, bytes) in files) {
            Directory.CreateDirectory(Path.GetDirectoryName(Safe(name))!);
            Write(Safe(name),bytes,false);
        }
        project.SaveChecked(Safe(Path.GetFileName(FileName)), null);
    }

    internal static string CreateRecovered(ProjectArchive snapshot, string file)
    {
        var destination = new GuestWorkspace(file);
        if (Directory.Exists(destination.Root) || File.Exists(destination.Root))
            throw new IOException("Choose a new, unused folder.");
        if (!IsGuest(snapshot)) throw new InvalidDataException("Expected a C++ mod project.");
        var project = snapshot.Snapshot();
        project.Entries.Remove("editor/recovery.json");
        project.Entries.Remove("editor/session.json");
        project.Manifest["projectGuid"] = Guid.NewGuid().ToString("D");

        // Publish the entire checkout with a single no-overwrite rename on the same volume.
        string parent = Path.GetDirectoryName(destination.Root)!;
        string folder = Path.Combine(parent, $".sly-recovery-{Guid.NewGuid():N}");
        var copy = new GuestWorkspace(Path.Combine(folder, Path.GetFileName(file)));
        if (Directory.Exists(folder) || File.Exists(folder)) throw new IOException("Recovery folder already exists.");
        try {
            copy.WriteNew(project);
            copy.CheckRoot();
            destination.CheckRoot();
            Directory.Move(copy.Root, destination.Root);
            return destination.FileName;
        } catch {
            // Only remove paths in this private, unpublished checkout. Never traverse an unexpected link.
            var directories = new HashSet<string>(StringComparer.Ordinal) { "assets", "src", "include" };
            foreach (var name in project.Entries.Keys.Where(copy.Tracked).Append(Marker).Append(Path.GetFileName(file))) {
                Cleanup(() => File.Delete(copy.Safe(name)));
                for (int i = name.LastIndexOf('/'); i > 0; i = name.LastIndexOf('/', i - 1))
                    directories.Add(name[..i]);
            }
            foreach (var name in directories.OrderByDescending(n => n.Length))
                Cleanup(() => Directory.Delete(copy.Safe(name)));
            Cleanup(() => { copy.CheckRoot(); Directory.Delete(copy.Root); });
            throw;
        }
    }

    internal static GuestWorkspace Load(ProjectArchive project, string file)
    {
        var ws = new GuestWorkspace(file);
        if (!IsGuest(project)) throw new InvalidDataException("Expected a C++ mod project.");
        GuestShaderImages.Validate(project);
        ws.Safe(Path.GetFileName(file));
        byte[] marker = Read(ws.Safe(Marker),4096);
        using var json = JsonDocument.Parse(marker);
        var m = json.RootElement;
        if (m.GetProperty("schema").GetString()!=Schema || m.GetProperty("project").GetString()!=Path.GetFileName(file)
            || !Guid.TryParseExact(m.GetProperty("projectGuid").GetString(),"D",out var guid)
            || guid.ToString("D")!=project.Manifest["projectGuid"]?.ToString())
            throw new InvalidDataException("The selected folder does not match this C++ project.");
        ws.stamps[Marker]=Hash(marker);
        string archive = Path.GetFileName(file);
        ws.stamps[archive] = ws.DiskStamp(archive);
        ws.assets=GuestBehavior.Assets(GuestBehavior.Kind(project),project.Manifest["id"]!.ToString(),GuestBehavior.Extended(project));
        var names = ws.Names();
        // A missing image is valid only halfway through a recorded deletion.
        // Check the save record first, then reject all unrecorded omissions.
        static InvalidDataException Missing(string name) => new($"Missing {name}. Recover it from the .slyn snapshot or restore the project folder.");
        foreach (var name in project.Entries.Keys.Where(ws.Tracked))
            if (!names.Contains(name) && !GuestShaderImages.IsImage(name)) throw Missing(name);
        var budget = new CheckoutBudget();
        foreach (string name in names) {
            var bytes=Read(ws.Safe(name),1024*1024);
            budget.Include(name, bytes.Length);
            if(Editable(name)) Utf8.GetString(bytes);
            project.Entries[name]=bytes;
            ws.stamps.Add(name,Hash(bytes));
        }
        ws.ReadInterruptedSave(project);
        if (!ws.HasInterruptedSave)
            foreach (var path in GuestShaderImages.Paths)
                if (project.Entries.ContainsKey(path) && !names.Contains(path)) throw Missing(path);
        GuestShaderImages.Validate(project);
        SyncVersion(project, project.ReadText(Manifest));
        return ws;
    }

    // The editable manifest is also used by the CLI and external editors.
    // Keep an incomplete edit open for repair, with the last valid version on the project.
    internal static void SyncVersion(ProjectArchive project, string text)
    {
        if (text.Length > 16384) return;
        try
        {
            using var json = JsonDocument.Parse(text, new JsonDocumentOptions { MaxDepth = 6 });
            var root = json.RootElement;
            if (root.ValueKind == JsonValueKind.Object && root.TryGetProperty("version", out var value) &&
                value.ValueKind == JsonValueKind.String && value.GetString() is { } version &&
                GuestLibrary.ValidVersion(version) && project.Version != version)
                project.Manifest["version"] = version;
        }
        catch (JsonException) { /* Build reports invalid JSON. */ }
    }

    private HashSet<string> Names()
    {
        var names=new HashSet<string>(StringComparer.Ordinal){Manifest};
        foreach (var dir in new[]{"src","include"})
        foreach (var file in Directory.EnumerateFileSystemEntries(Safe(dir))) {
            var name=dir+"/"+Path.GetFileName(file);
            if (name == GuestShaderImages.Folder && Directory.Exists(Safe(name))) {
                foreach (var entry in Directory.EnumerateFileSystemEntries(Safe(name))) {
                    var image = name + "/" + Path.GetFileName(entry);
                    if (!GuestShaderImages.IsImage(image) || !names.Add(image) || names.Count > 128 || !File.Exists(Safe(image)))
                        throw new InvalidDataException("Expected only sky.rgb or water.rgb under src/images: " + image);
                }
                continue;
            }
            if (!Source(name) || !names.Add(name) || names.Count>128 || !File.Exists(Safe(name)))
                throw new InvalidDataException("Expected up to 127 flat C/C++ source files and headers: " + name);
        }
        names.UnionWith(assets);
        const string modAssets="files/assets/mod";
        if(Directory.Exists(Safe(modAssets))) {
            foreach (var file in Directory.EnumerateFileSystemEntries(Safe(modAssets))) {
                var name=modAssets+"/"+Path.GetFileName(file);
                if(!GuestLibrary.AssetName(name) || !names.Add(name) || names.Count>128 || !File.Exists(Safe(name)))
                    throw new InvalidDataException("Expected a flat folder of private GLB, PNG and PCM WAV assets: "+name);
            }
        }
        if(EntrySource(names) == null) throw new InvalidDataException("Missing src/main.cpp or src/main.c.");
        return names;
    }

    // Hash only the opened checkout. An external edit must not change the recovery baseline.
    internal string Revision()
    {
        lock (saveGate) return RevisionOf(stamps);
    }

    private string DiskStamp(string name, string? stagedName = null)
    {
        string path = Safe(stagedName ?? name);
        if (name.EndsWith(".slyn", StringComparison.OrdinalIgnoreCase)) return ProjectArchive.FileHash(path);
        int limit = name == Marker ? 4096 : 1024*1024;
        using var input = File.OpenRead(path);
        if (input.Length > limit) throw new InvalidDataException("Oversized mod file: " + name);
        return Convert.ToHexString(SHA256.HashData(input));
    }

    internal void CheckDisk()
    {
        lock (saveGate) CheckDisk(stamps);
    }

    internal void CheckBuildInputs(ProjectArchive project)
    {
        GuestShaderImages.Validate(project);
        lock (saveGate) {
            CheckDisk(stamps);
            // Both a replaced image and a removal awaiting Save must stop a
            // build, even if the opened files on disk are entirely unchanged.
            foreach (var name in GuestShaderImages.Paths) {
                string? current = project.Entries.TryGetValue(name, out var bytes) ? Hash(bytes) : null;
                if (current != stamps.GetValueOrDefault(name))
                    throw new IOException("Unsaved or changed shader image: " + name);
            }
        }
    }

    private void CheckDisk(Dictionary<string,string> expected)
    {
        if (!Names().SetEquals(expected.Keys.Where(Tracked)))
            throw new IOException("External source list changed. Reopen before saving.");
        foreach (var (name, stamp) in expected)
            if (DiskStamp(name) != stamp)
                throw new IOException($"External change to {name}. Save your edits separately and reopen to resolve the conflict.");
    }

    private static void Cleanup(Action action)
    {
        try { action(); }
        catch (Exception e) when (e is IOException or UnauthorizedAccessException or InvalidDataException) { }
    }

    // A null Ready publishes an explicit image removal by moving to Backup.
    private sealed record SaveItem(string Name, string? Ready, string? Backup);

    internal void Save(ProjectArchive project,string file)
    {
        if (!FileName.Equals(Path.GetFullPath(file),StringComparison.OrdinalIgnoreCase))
            throw new IOException("Use the original C++ project folder.");
        lock (saveGate) {
            // Share the SDK's archive lock with other editor instances throughout rollback as well.
            using var gate = CheckoutMutex();
            try { if (!gate.WaitOne(TimeSpan.FromSeconds(3))) throw new IOException("Project is being saved."); }
            catch (AbandonedMutexException) { /* CheckDisk will verify the opened revision. */ }
            try { SaveCheckout(project); }
            finally { gate.ReleaseMutex(); }
        }
    }

    private void SaveCheckout(ProjectArchive project)
    {
        CheckDisk(stamps);
        if (PendingFolder() != pendingSave?.Folder)
            throw new IOException("An interrupted save was found. Reopen the project before saving.");
        CheckPendingSave();
        var files = Checkout(project);
        if (stamps.Keys.Any(name => Tracked(name) && !GuestShaderImages.IsImage(name) && !project.Entries.ContainsKey(name)))
            throw new IOException("A tracked file is missing from the project. Reopen before saving.");
        var next = new Dictionary<string,string>(stamps, stamps.Comparer);
        var items = new List<SaveItem>();
        string folder = SavePrefix + Guid.NewGuid().ToString("N");
        string archive = Path.GetFileName(FileName);
        int published = 0;
        bool prepared = false, preserve = false;
        if (Directory.Exists(Safe(folder))) throw new IOException("Save folder already exists.");
        Directory.CreateDirectory(Safe(folder));
        try {
            foreach (var name in GuestShaderImages.Paths) {
                if (project.Entries.ContainsKey(name) || !next.Remove(name)) continue;
                items.Add(new(name, null, $"{folder}/{items.Count}.previous"));
            }
            // Keep temporary names out of src/ and include/ while preparing all writes.
            foreach (var (name, bytes) in files) {
                string hash = Hash(bytes);
                if (stamps.TryGetValue(name, out var previous) && previous == hash) continue;
                if (GuestShaderImages.IsImage(name)) Directory.CreateDirectory(Safe(GuestShaderImages.Folder));
                string prefix = $"{folder}/{items.Count}";
                items.Add(new(name, prefix + ".ready", previous == null ? null : prefix + ".previous"));
                Write(Safe(prefix + ".ready"), bytes, false);
                next[name] = hash;
            }
            var snapshot = new SaveItem(archive, folder + "/project.ready", folder + "/project.previous");
            items.Add(snapshot);
            next[archive] = project.SaveChecked(Safe(snapshot.Ready!), null);
            CheckDisk(stamps);
            PrepareRecovery(folder, items, next);
            prepared = true;

            foreach (var item in items) {
                if (item.Ready == null) File.Move(Safe(item.Name), Safe(item.Backup!));
                else if (item.Backup == null) File.Move(Safe(item.Ready), Safe(item.Name));
                else File.Replace(Safe(item.Ready), Safe(item.Name), Safe(item.Backup));
                ++published;
                // Detect a concurrent edit between the last check and replacement.
                if (item.Backup != null && DiskStamp(item.Name, item.Backup) != stamps[item.Name])
                    throw new IOException($"External change to {item.Name}. Reopen before saving.");
            }
            CheckDisk(next);
            RetirePendingSave();
            stamps = next;
        } catch (Exception failure) {
            List<Exception> errors = [failure];
            // A failed Windows replacement can already have moved the target to its backup.
            if (published < items.Count && items[published] is { Backup: { } backup } failed) {
                try {
                    if (File.Exists(Safe(backup)) && !File.Exists(Safe(failed.Name)))
                        File.Move(Safe(backup), Safe(failed.Name));
                } catch (Exception error) { errors.Add(error); }
            }
            while (published > 0) {
                var item = items[--published];
                try {
                    if (item.Ready == null) {
                        // Never overwrite a file independently restored by the user.
                        File.Move(Safe(item.Backup!), Safe(item.Name));
                        continue;
                    }
                    if (DiskStamp(item.Name) != next[item.Name])
                        throw new IOException($"External change during recovery of {item.Name}.");
                    if (item.Backup == null) File.Delete(Safe(item.Name));
                    else File.Move(Safe(item.Backup), Safe(item.Name), true);
                } catch (Exception error) { errors.Add(error); }
            }
            preserve = errors.Count > 1;
            if (preserve)
                throw new IOException($"Save recovery incomplete. Keep the backups in {folder}.", new AggregateException(errors));
            throw;
        } finally {
            if (!preserve) {
                foreach (var item in items) {
                    if (item.Ready != null) Cleanup(() => File.Delete(Safe(item.Ready)));
                    if (stamps == next && item.Backup != null) Cleanup(() => File.Delete(Safe(item.Backup)));
                }
                if (prepared) Cleanup(() => File.Delete(Safe(folder + SaveRecord)));
                Cleanup(() => Directory.Delete(Safe(folder)));
            }
        }
    }

    internal static void Write(string file,byte[] content,bool overwrite)
    {
        string temp=file+"."+Guid.NewGuid().ToString("N")+".tmp";
        try {
            using(var output=new FileStream(temp,FileMode.CreateNew,FileAccess.Write,FileShare.None))
                output.Write(content);
            File.Move(temp,file,overwrite);
        } finally { if(File.Exists(temp)) File.Delete(temp); }
    }
}
