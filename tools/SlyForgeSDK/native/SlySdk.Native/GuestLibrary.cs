using Microsoft.Win32.SafeHandles;
using System.IO;
using System.Runtime.InteropServices;
using System.Text.Json;
using System.Text.Json.Nodes;

namespace SlySdk.Native;

// Only validated files are published. Packages never contain grants, SDK state or staging trees.
internal static partial class GuestLibrary
{
    private const int MaxLibraryMetadata=16*MiB;
    private const string MetadataExceeded="Installed package manifests and approvals exceed 16 MiB.";
    private static FileAttributes? Attributes(string path)
    {
        try {
            var attrs=File.GetAttributes(path);
            Check((attrs&FileAttributes.ReparsePoint)==0,"Linked path not allowed: "+path);
            return attrs;
        } catch(FileNotFoundException) { return null; }
          catch(DirectoryNotFoundException) { return null; }
    }

    private static string LocalPath(string path)
    {
        Check(Path.IsPathFullyQualified(path) && !path.StartsWith(@"\\") && !path.StartsWith("//") &&
            !path.AsSpan(2).Contains(':'),"Use an absolute local path.");
        var full=Path.TrimEndingDirectorySeparator(Path.GetFullPath(path));
        Check(full==Path.TrimEndingDirectorySeparator(path.Replace('/',Path.DirectorySeparatorChar)) && Path.GetDirectoryName(full)!=null,
              "Choose a dedicated local folder.");
        for(var part=full;part!=null;part=Path.GetDirectoryName(part)) {
            var name=Path.GetFileName(part);
            Check(!name.EndsWith('.') && !name.EndsWith(' ') && !name.Contains('~'),"Path aliases are not allowed.");
            Attributes(part);
        }
        return full;
    }

    // Reject hard-linked files as well as symlinks/junctions. Check the actual opened handle.
    [StructLayout(LayoutKind.Sequential)]
    private struct FileInfoByHandle
    {
        public uint Attributes,CreatedLow,CreatedHigh,AccessLow,AccessHigh,WriteLow,WriteHigh,Volume,SizeHigh,SizeLow,Links,IndexHigh,IndexLow;
    }

    [DllImport("kernel32.dll",SetLastError=true)]
    private static extern bool GetFileInformationByHandle(SafeFileHandle file,out FileInfoByHandle info);

    private static byte[] ReadFile(string path,int limit,string? entry=null)
    {
        Attributes(path);
        using var file=File.OpenRead(path);
#if SLYFORGE_PORTABLE
        if (OperatingSystem.IsLinux()) PortableTools.CheckRegularFile(file.SafeFileHandle, path);
        else
#endif
        Check(GetFileInformationByHandle(file.SafeFileHandle,out var info) && info.Links==1,"Invalid or linked file: "+path);
        if(entry!=null) GuestLevelParts.CheckLength(entry,file.Length,limit);
        Check(file.Length>0 && file.Length<=limit,"Invalid file size: "+path);
        byte[] bytes=new byte[file.Length];
        file.ReadExactly(bytes);
        Check(file.ReadByte()==-1,"File changed while reading.");
        return bytes;
    }

    // A portable installation can itself be staged inside a build tree.
    // Only its dedicated Sly 3 profile is a boundary for the ancestor check.
    private static string? PortableProfileRoot(string root)
    {
        string? dir=root;
        foreach(var name in new[]{"Mods","sly3","user","data"}) {
            if(dir==null || !string.Equals(Path.GetFileName(dir),name,StringComparison.OrdinalIgnoreCase)) return null;
            dir=Path.GetDirectoryName(dir);
        }
        static bool Regular(string path) => Attributes(path) is { } attrs && !attrs.HasFlag(FileAttributes.Directory);
        if(dir==null || !Regular(Path.Combine(dir,"portable.txt"))) return null;
        var bin=Path.Combine(dir,"bin");
        return Attributes(bin) is { } flags && flags.HasFlag(FileAttributes.Directory) &&
            Regular(Path.Combine(bin,"SafeHouse.exe")) && Regular(Path.Combine(bin,"Sly3-Release.exe")) ? dir : null;
    }

#if SLYFORGE_DESKTOP_GLSL
    // A copy from Studio must never bypass package review. Apply the same
    // path, alias and junction checks as import, without opening the library.
    internal static bool OutsideModLibrary(string file, HashSet<string> roots)
    {
        for (var dir = Path.GetDirectoryName(LocalPath(file)); dir != null; dir = Path.GetDirectoryName(dir))
        {
            if (roots.Contains(dir) || PortableProfileRoot(dir) != null) return false;
            // An installed library can outlive the Studio session that selected it.
            if (Directory.Exists(Path.Combine(dir, ".slyforge")) &&
                (Directory.Exists(Path.Combine(dir, "Packages")) || File.Exists(Path.Combine(dir, ".slyforge", "library.lock"))))
                return false;
        }
        return true;
    }
#endif

    private static string Root(string modsRoot)
    {
        var root=LocalPath(modsRoot);
        Check(!Path.GetFileName(root).Equals("Packages",StringComparison.OrdinalIgnoreCase),
            "Select the mods folder containing Packages.");
        var portable=PortableProfileRoot(root);
        for(var dir=root;dir!=null;dir=Path.GetDirectoryName(dir)) {
            Check(!File.Exists(Path.Combine(dir,"SlySdk.exe")) && !File.Exists(Path.Combine(dir,"Sly3-Release.exe")) &&
                !File.Exists(Path.Combine(dir,GuestWorkspace.Marker)) && !File.Exists(Path.Combine(dir,"CMakeCache.txt")) &&
                !Directory.Exists(Path.Combine(dir,"Sly3-Release")) && !Directory.Exists(Path.Combine(dir,"tools","SlyForgeSDK")),
                "Select a separate mods folder outside the game, engine, SDK, project and build folders.");
            if(dir==portable) break;
        }
        return root;
    }

    private static string Child(string root,params string[] names)
    {
        foreach(string name in names) {
            var path=Path.Combine(root,name);
            if(Attributes(path)!=null)
                Check(Directory.EnumerateFileSystemEntries(root,name).Any(p=>Path.GetFileName(p)==name),
                    "Unexpected path alias: "+path);
            root=path;
        }
        return root;
    }

    private static string Grant(string root,string id) => Child(root,".slyforge","grants",id+".json");
    private static byte[] GrantBytes(Info info) => JsonSerializer.SerializeToUtf8Bytes(
        new { id=info.Id,digest=info.Digest,permissions=info.Permissions });

    private static bool Granted(string root,Info info) => Granted(root,info,out _);

    private static bool Granted(string root,Info info,out int length)
    {
        length=0;
        string path=Grant(root,info.Id);
        if(!File.Exists(path)) return false;
        try {
            var bytes=ReadFile(path,4096);
            length=bytes.Length;
            return JsonNode.DeepEquals(Object(bytes),JsonNode.Parse(GrantBytes(info)));
        } catch(Exception e) when(e is JsonException or InvalidDataException or ArgumentException or InvalidOperationException) {
            return false;
        }
    }

    private static FileStream Lock(string root)
    {
        Directory.CreateDirectory(Child(root,".slyforge"));
        return new FileStream(Child(root,".slyforge","library.lock"),FileMode.OpenOrCreate,FileAccess.ReadWrite,FileShare.None);
    }

    private static Image Folder(string path,string id,byte[]? manifest=null)
    {
        manifest??=ReadFile(Child(path,"mod.json"),Limit("mod.json"));
        Info info=Parse(manifest);
        Check(info.Id==id,"Package id does not match its directory.");
        return Validate(info,ReadFolderFiles(path,Names(info),manifest));
    }

    private static Dictionary<string,byte[]> ReadFolderFiles(string path,string[] required,byte[]? manifest=null)
    {
        var files=new Dictionary<string,byte[]>(StringComparer.Ordinal);
        int remaining=GuestLevelParts.MaxTotalBytes, privateRemaining=MaxPrivateBytes;
        void Walk(string dir,string prefix)
        {
            foreach(var item in Directory.EnumerateFileSystemEntries(dir)) {
                string name=prefix+Path.GetFileName(item);
                var attrs=Attributes(item);
                if((attrs&FileAttributes.Directory)==FileAttributes.Directory) {
                    Check(required.Any(x=>x.StartsWith(name+"/",StringComparison.Ordinal)),"Unexpected guest directory: "+name);
                    Walk(item,name+"/");
                } else {
                    Check(required.Contains(name,StringComparer.Ordinal),"Unexpected guest file: "+name);
                    var body=name=="mod.json" && manifest!=null?manifest:ReadFile(item,Limit(name,remaining,privateRemaining),name);
                    if(GuestLevelParts.IsLevelFile(name)) remaining-=body.Length;
                    if(AssetName(name)) privateRemaining-=body.Length;
                    files.Add(name,body);
                }
            }
        }
        Walk(path,"");
        Check(files.Count==required.Length,"Missing guest files.");
        return files;
    }

    private static Image? Snapshot(string root,string bucket,string id)
    {
        string dir=Child(root,".slyforge",bucket,id);
        if(!Directory.Exists(dir)) return null;
        var entries=Directory.EnumerateFileSystemEntries(dir).Take(2).ToArray();
        if(entries.Length==0) return null;
        Check(entries.Length==1 && Attributes(entries[0])?.HasFlag(FileAttributes.Directory)==true,
            "Unexpected rollback structure.");
        var image=Folder(entries[0],id);
        Check(image.Details.Digest==Path.GetFileName(entries[0]),"Rollback snapshot has changed.");
        return image;
    }

    // Bound the sort input even for directories full of unrelated or empty folders.
    private static IEnumerable<string> PackagePaths(string packages)
    {
        int remaining=MaxLibraryMetadata;
        foreach(var path in Directory.EnumerateFileSystemEntries(packages)) {
            remaining-=path.Length*sizeof(char);
            Check(remaining>=0,"Package directory names exceed 16 MiB.");
            yield return path;
        }
    }

    // Keep an exact allowance for replacing this package or its approval. A
    // failed size check must leave the current installation and grant intact.
    private static Info[] Installed(string root,out LegacyFiles legacy,out int available,string? incoming=null,Info? candidate=null,
        Action<string,JsonObject>? classic=null)
    {
        legacy=new LegacyFiles(root);
        available=MaxLibraryMetadata;
        string packages=Child(root,"Packages");
        if(!Directory.Exists(packages)) return [];
        var result=new List<Info>();
        int replaced=0;
        foreach(var folder in PackagePaths(packages).Order(StringComparer.Ordinal)) {
            if(Attributes(folder)?.HasFlag(FileAttributes.Directory)!=true) continue;
            var path=Child(folder,"mod.json");
            if(!File.Exists(path)) continue;
            var bytes=ReadFile(path,Limit("mod.json"));
            available-=bytes.Length;
            Check(available>=0,MetadataExceeded);
            var manifest=Object(bytes);
            string id=Path.GetFileName(folder);
            if(manifest["format_version"]?.GetValue<int>()!=3) {
                if(incoming!=null && incoming.Equals(manifest["id"]?.ToString(),StringComparison.OrdinalIgnoreCase)) {
                    if(candidate==null || legacy.Replacement!=null)
                        throw new InvalidDataException("This id belongs to a legacy package.");
                    legacy.Replacement=ReviewLegacySample(root,folder,candidate);
                    replaced=bytes.Length;
                    continue;
                }
                legacy.Add(folder,manifest);
                classic?.Invoke(Path.GetFileName(folder),manifest);
                continue;
            }
            CheckId(id);
            var info=Folder(folder,id,bytes).Details;
            bool enabled=Granted(root,info,out int grantBytes);
            available-=grantBytes;
            Check(available>=0,MetadataExceeded);
            if(id==incoming) replaced=bytes.Length+grantBytes;
            result.Add(info with { Enabled=enabled,CanRollback=Snapshot(root,"rollback",id)!=null });
        }
        if(legacy.Replacement!=null)
            Check(!result.Any(i=>i.Id==incoming),"Multiple packages have this id. Resolve the duplicate before replacing one.");
        available+=replaced;
        return result.ToArray();
    }

    internal static Info[] List(string modsRoot) => List(modsRoot, null);

    private static Info[] List(string modsRoot, Action<string,JsonObject>? classic)
    {
        var entries=Installed(Root(modsRoot),out var legacy,out _,classic:classic);
        return entries.Select(new Assessment(entries,legacy).Review).ToArray();
    }

    internal static Info AssessForInstall(Info preview,string modsRoot)
    {
        CheckId(preview.Id);
        var root=Root(modsRoot);
        var entries=Installed(root,out var legacy,out int available,preview.Id,preview);
        Check(preview.ManifestBytes<=available,MetadataExceeded);
        Check(entries.Any(item=>item.Id==preview.Id) || legacy.Replacement?.Folder==preview.Id ||
            Attributes(Child(root,"Packages",preview.Id))==null,
            "A different package already uses this folder.");
        return Assess(preview,entries,legacy) with { ReplacesLegacy=legacy.Replacement };
    }

    internal static Info Enable(string modsRoot,string id,string expectedDigest)
    {
        CheckId(id);
        var root=Root(modsRoot);
        using var guard=Lock(root);
        var entries=Installed(root,out var legacy,out int available,id);
        var info=entries.SingleOrDefault(x=>x.Id==id) ?? throw new InvalidDataException("Guest package not installed.");
        Check(info.Digest==expectedDigest,"Package changed. Review it again before granting permissions.");
        var preview=Assess(info,entries,legacy);
        Check(preview.Diagnostics.Length<info.Regions.Length && !preview.Diagnostics.Any(i=>i.Code=="conflict"),
            string.Join(Environment.NewLine,preview.Diagnostics.Select(Explain)));
        var grant=GrantBytes(info);
        Check(info.ManifestBytes+grant.Length<=available,MetadataExceeded);
        Directory.CreateDirectory(Child(root,".slyforge","grants"));
        GuestWorkspace.Write(Grant(root,id),grant,true);
        return preview with { Enabled=true,
            ActiveRegions=info.Regions.Except(preview.Diagnostics.Select(i=>i.Region)).ToArray() };
    }

    internal static void Disable(string modsRoot,string id)
    {
        CheckId(id);
        var root=Root(modsRoot);
        using var guard=Lock(root);
        // Revocation must still work when an installed package has become unreadable.
        var grant=Grant(root,id);
        if(File.Exists(grant)) File.Delete(grant);
    }

    internal static Info Install(string modsRoot,string package,string expectedDigest,string? replaceLegacy=null)
    {
        var image=Archive(package);
        Check(image.Details.Digest==expectedDigest,"Package changed. Inspect it again before installing.");
        return Publish(Root(modsRoot),image.Details.Id,image,null,replaceLegacy);
    }

    internal static Info Rollback(string modsRoot,string id,string expectedDigest)
    {
        CheckId(id);
        return Publish(Root(modsRoot),id,null,expectedDigest);
    }

    // An interrupted update leaves the validated old tree in pending. If publishing
    // finished, it becomes rollback. Otherwise restore it without silently enabling it.
    private static void Recover(string root,string id,string live)
    {
        var old=Snapshot(root,"pending",id);
        if(old==null) return;
        var pending=Child(root,".slyforge","pending",id,old.Details.Digest);
        if(!Directory.Exists(live)) { Directory.Move(pending,live); return; }
        Folder(live,id);
        var previous=Snapshot(root,"rollback",id);
        var rollback=Child(root,".slyforge","rollback",id);
        Directory.CreateDirectory(rollback);
        // Never delete a snapshot in place. A locked file could leave only
        // part of it and prevent recovery of both the old and new packages.
        string? retired=null;
        if(previous!=null) {
            retired=Child(root,".slyforge","retired-"+Guid.NewGuid().ToString("N"));
            Directory.Move(Child(rollback,previous.Details.Digest),retired);
        }
        try {
            Directory.Move(pending,Child(rollback,old.Details.Digest));
        } catch {
            if(retired!=null) Directory.Move(retired,Child(rollback,previous!.Details.Digest));
            throw;
        }
        if(retired!=null) {
            // After commit, a transient cleanup failure cannot undo the new version.
            try { Directory.Delete(retired,true); }
            catch(IOException) { }
            catch(UnauthorizedAccessException) { }
        }
    }

    private static void WriteImage(string stage,Image image)
    {
        foreach(var (name,bytes) in image.Files) {
            var file=Path.Combine(stage,name);
            Directory.CreateDirectory(Path.GetDirectoryName(file)!);
            GuestWorkspace.Write(file,bytes,false);
        }
        Check(Folder(stage,image.Details.Id).Details.Digest==image.Details.Digest,"Staged package changed.");
    }

    private static Info Publish(string root,string id,Image? candidate,string? currentDigest,string? replaceLegacy=null)
    {
        using var guard=Lock(root);
        var packages=Child(root,"Packages");
        var live=Child(packages,id);
        Recover(root,id,live);
        var entries=Installed(root,out var legacy,out int available,id,candidate?.Details);
        Check(legacy.Replacement?.ReviewCode==replaceLegacy,
            "Review the installed sample again. Replacing a legacy sample requires explicit confirmation.");
        var current=entries.SingleOrDefault(x=>x.Id==id);
        Check(current!=null || legacy.Replacement?.Folder==id || Attributes(live)==null,"A different package already uses this folder.");
        if(candidate==null) {
            Check(current!=null && current.Digest==currentDigest,"Installed package changed. Review it before rollback.");
            candidate=Snapshot(root,"rollback",id) ?? throw new InvalidDataException("Missing rollback snapshot.");
        }
        Check(candidate.Details.ManifestBytes<=available,MetadataExceeded);
        // The cover is presentation metadata. The exact same approved mod may
        // gain new artwork without replacing its files or changing its grant.
        string? artwork=null;
        if(candidate.Cover!=null) {
            Directory.CreateDirectory(Child(root,".slyforge","covers"));
            artwork=Child(root,".slyforge","covers",id+".png");
            Check(!Directory.Exists(artwork),"Expected a launcher cover file.");
        }
        if(current!=null && current.Digest==candidate.Details.Digest) {
            if(artwork!=null) GuestWorkspace.Write(artwork,candidate.Cover!,true);
            return Assess(current,entries,legacy);
        }
        var preview=Assess(candidate.Details with { CanRollback=current!=null },entries,legacy);

        Directory.CreateDirectory(packages);
        string stage=Child(root,".slyforge","stage-"+Guid.NewGuid().ToString("N"));
        Directory.CreateDirectory(stage);
        try {
            WriteImage(stage,candidate);
            string grant=Grant(root,id);
            if(legacy.Replacement is { } sample) {
                ReplaceLegacySample(root,sample,candidate,stage,live,grant,artwork);
                return preview;
            }
            string? pending=null;
            if(current!=null) {
                Directory.CreateDirectory(Child(root,".slyforge","pending",id));
                pending=Child(root,".slyforge","pending",id,current.Digest);
            }
            if(File.Exists(grant)) File.Delete(grant);
            try {
                if(pending!=null) Directory.Move(live,pending);
                Directory.Move(stage,live);
                Recover(root,id,live);
            } catch {
                if(pending!=null && Directory.Exists(pending)) {
                    if(!Directory.Exists(stage)) Directory.Move(live,stage);
                    Directory.Move(pending,live);
                }
                if(current?.Enabled==true && Folder(live,id).Details.Digest==current.Digest)
                    GuestWorkspace.Write(grant,GrantBytes(current),false);
                throw;
            }
            if(artwork!=null) GuestWorkspace.Write(artwork,candidate.Cover!,true);
            return preview;
        } finally {
            if(Directory.Exists(stage)) Directory.Delete(stage,true);
        }
    }
}
