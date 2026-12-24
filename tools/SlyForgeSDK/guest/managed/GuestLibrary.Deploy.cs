using System.IO;

namespace SlySdk.Native;

internal static partial class GuestLibrary
{
    // Developer operations only. The caller selects the library and reviews the
    // digest and permissions. Package code cannot supply a deployment target.
    internal static Info Validate(string modsRoot,string package) =>
        AssessForInstall(Inspect(package),modsRoot);

    internal sealed record Removal(string Id,string Digest,string? RetiredFolder)
    {
        public bool Removed => true;
        public bool CleanupPending => RetiredFolder!=null;
    }

    internal static Removal Remove(string modsRoot,string id,string expectedDigest)
    {
        CheckId(id);
        var root=Root(modsRoot);
        using var guard=Lock(root);
        var entries=Installed(root,out _,out _,id);
        var current=entries.SingleOrDefault(x=>x.Id==id) ?? throw new InvalidDataException("Guest package not installed.");
        Check(current.Digest==expectedDigest,"Installed package changed. Review it before removal.");
        var users=entries.Where(x=>x.Enabled && x.Dependencies.Any(d=>d.Id==id)).Select(x=>x.Id).ToArray();
        Check(users.Length==0,"Disable the dependent packages before removal: "+string.Join(", ",users));

        var grant=Grant(root,id);
        var cover=Child(root,".slyforge","covers",id+".png");
        var live=Child(root,"Packages",id);
        if(Attributes(grant)!=null)
            Check(Object(ReadFile(grant,4096))["id"]?.GetValue<string>()==id,"Unexpected grant owner.");
        if(Attributes(cover)!=null)
            Check(IsCover(ReadFile(cover,Limit(CoverEntry))),"Unexpected launcher cover.");
        // Installed checks the rollback tree. Check any interrupted update too,
        // otherwise the next install could recover a version we just removed.
        Snapshot(root,"pending",id);

        // Move only the validated package and its own SDK metadata. A locked
        // file must leave the complete old installation and grant recoverable.
        var retired=Child(root,".slyforge","retired-"+Guid.NewGuid().ToString("N"));
        Directory.CreateDirectory(retired);
        var undo=new Stack<Action>();
        void Detach(string source,string name,bool directory)
        {
            var target=Child(retired,name);
            if(directory) {
                Directory.Move(source,target);
                undo.Push(()=>Directory.Move(target,source));
            } else {
                File.Move(source,target);
                undo.Push(()=>File.Move(target,source));
            }
        }
        try {
            if(File.Exists(grant)) Detach(grant,"grant.json",false);
            if(File.Exists(cover)) Detach(cover,CoverEntry,false);
            foreach(var bucket in new[]{"rollback","pending"}) {
                var path=Child(root,".slyforge",bucket,id);
                if(Attributes(path)==null) continue;
                Check(Directory.Exists(path),"Unexpected snapshot path.");
                Detach(path,bucket,true);
            }
            Detach(live,"package",true);
            Check(ContentDigest(ReadFolderFiles(Child(retired,"package"),Names(current)))==expectedDigest,
                "Package changed during removal.");
        } catch {
            while(undo.TryPop(out var restore)) restore();
            Directory.Delete(retired);
            throw;
        }

        // After commit a locked file may delay cleanup. Never restore a
        // partially deleted tree or present it as an installed package.
        try {
            Directory.Delete(retired,true);
            return new(id,expectedDigest,null);
        } catch(Exception e) when(e is IOException or UnauthorizedAccessException) {
            return new(id,expectedDigest,retired);
        }
    }
}
