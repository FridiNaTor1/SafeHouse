using System.IO;
using System.Text.Json.Nodes;
using System.Text.RegularExpressions;

namespace SlySdk.Native;

internal static partial class GuestLibrary
{
    internal sealed record Dependency(string Id,string Version);
    internal sealed record Issue(string Region,string Code,string Id,string Detail="");

    internal static bool ValidVersion(string version) => version.Length<=64 &&
        Regex.IsMatch(version,@"\A(?:0|[1-9][0-9]*)\.(?:0|[1-9][0-9]*)\.(?:0|[1-9][0-9]*)\z");
    private static string RequiredVersion(string rule) => rule.StartsWith(">=",StringComparison.Ordinal)
        ? rule[2..] : rule.StartsWith('=') ? rule[1..] : rule;

    internal static bool ValidConstraint(string rule) => rule.Length==0 || ValidVersion(RequiredVersion(rule));

    private static bool Matches(string version,string rule)
    {
        if(rule.Length==0) return true;
        var required=RequiredVersion(rule);
        if(!rule.StartsWith(">=",StringComparison.Ordinal)) return version==required;
        // Already validated decimal triples without leading zeros. Avoid machine integer limits.
        foreach(var (a,b) in version.Split('.').Zip(required.Split('.'))) {
            if(a.Length!=b.Length) return a.Length>b.Length;
            if(a!=b) return string.CompareOrdinal(a,b)>0;
        }
        return true;
    }

    internal static Dependency[] ReadDependencies(JsonObject doc)
    {
        if(!doc.TryGetPropertyValue("dependencies",out var value)) return [];
        if(value is not JsonArray { Count:<=16 } deps)
            throw new InvalidDataException("Expected an array of up to 16 guest dependencies.");
        string owner=doc["id"]?.GetValue<string>() ?? throw new InvalidDataException("Missing package id.");
        CheckId(owner);
        var ids=new HashSet<string>(StringComparer.Ordinal) {owner};
        var result=new List<Dependency>();
        foreach(var node in deps) {
            if(node is not JsonObject dep || dep["id"]?.GetValue<string>() is not string id ||
                dep.Count!=(dep.ContainsKey("version")?2:1))
                throw new InvalidDataException("Each dependency requires an id and optional version only.");
            CheckId(id);
            Check(ids.Add(id),"Duplicate dependency or self-reference: "+id);
            string version=dep.TryGetPropertyValue("version",out var v)
                ? v?.GetValue<string>() ?? throw new InvalidDataException("Invalid dependency version.") : "";
            Check(ValidConstraint(version),"Invalid dependency version for "+id+". Use x.y.z, =x.y.z or >=x.y.z.");
            result.Add(new(id,version));
        }
        return result.ToArray();
    }

    // Visit transitive requirements before checking their approvals. That also
    // reports a cycle when neither side has ever been allowed to run.
    private static Issue? Resolve(Info candidate,string region,Func<string,Info?> find,
        Func<Info,Issue?> conflict,List<Info> closure)
    {
        var path=new List<string>();
        var done=new HashSet<string>(StringComparer.Ordinal);
        Issue? Visit(Info item)
        {
            if(done.Contains(item.Id)) return null;
            if(path.Contains(item.Id)) return new(region,"cycle",item.Id,string.Join(" → ",path.Append(item.Id)));
            if(!item.Regions.Contains(region)) return new(region,"region",item.Id);
            path.Add(item.Id);
            foreach(var dep in item.Dependencies.OrderBy(d=>d.Id,StringComparer.Ordinal)) {
                Info? next=dep.Id==candidate.Id ? candidate : find(dep.Id);
                if(next==null) return new(region,"missing",dep.Id);
                if(!Matches(next.Version,dep.Version)) return new(region,"version",dep.Id,dep.Version);
                if(item.Permissions.Contains(ServicePrefix+dep.Id) && !next.ProvidesService)
                    return new(region,"provider",dep.Id,item.Id);
                var problem=Visit(next);
                if(problem!=null) return problem;
            }
            path.RemoveAt(path.Count-1);
            if(item.Id!=candidate.Id && !item.Enabled) return new(region,"approval",item.Id);
            if(conflict(item) is { } blocked) return blocked;
            done.Add(item.Id);
            closure.Add(item);
            return null;
        }
        return Visit(candidate);
    }

    // Only the shared text HUD and ability reserve a role. Vehicles and independent
    // canvases can coexist. Only resolved guests can claim shared world parts.
    private sealed class Reservations(string region)
    {
        private const int MaxGuests=8;
        private int count;
        private readonly Dictionary<string,string> roles=new(StringComparer.Ordinal);
        private readonly Dictionary<string,string> parts=new(StringComparer.OrdinalIgnoreCase);
        private readonly Dictionary<string,Issue> rejected=new(StringComparer.Ordinal);

        private Issue? Block(Info item,string owner) =>
            rejected[item.Id]=new(region,"conflict",item.Id,owner);

        private Issue? Reserve(Info item)
        {
            if(count>=MaxGuests) return Block(item,"8 guest limit");
            bool scopedAbility=item.Abi=="behavior.2" && item.Permissions.Contains("equipment.write");
            if(item.Kind!="coupe" && !item.IndependentUi && !scopedAbility && !roles.TryAdd(item.Kind,item.Id)) return Block(item,roles[item.Kind]);
            ++count;
            return null;
        }

        private Issue? Claim(Info item,LegacyFiles? legacy)
        {
            if(legacy?.Owner(item,region) is { } owner) return Block(item,owner);
            foreach(var part in item.LevelParts)
                if(parts.TryGetValue(part.Path,out var other)) return Block(item,other);
            foreach(var part in item.LevelParts) parts.Add(part.Path,item.Id);
            return null;
        }

        internal Issue? Admit(Info item) => Reserve(item) ?? Claim(item,null);
        internal Issue? Conflict(Info item) => rejected.GetValueOrDefault(item.Id);

        internal void Discover(Info candidate,Info[] entries,LegacyFiles? legacy)
        {
            var pending=new List<Info>();
            foreach(var item in entries.OrderBy(x=>x.Id,StringComparer.Ordinal))
                if(item.Enabled && item.Regions.Contains(region) && (item.Id!=candidate.Id || candidate.Enabled)
                    && Reserve(item)==null) pending.Add(item);

            // Match the loader's tie-break after every admission. A blocked package
            // cannot claim a different file or supply a dependency to another mod.
            var ready=new Dictionary<string,Info>(StringComparer.Ordinal);
            while(pending.FirstOrDefault(item=>item.Dependencies.All(dep=>
                ready.TryGetValue(dep.Id,out var provider) && Matches(provider.Version,dep.Version) &&
                (!item.Permissions.Contains(ServicePrefix+dep.Id) || provider.ProvidesService))) is { } next) {
                pending.Remove(next);
                if(Claim(next,legacy)==null) ready.Add(next.Id,next);
            }
            // A new approval must never steal a reservation from another enabled mod.
            if(!candidate.Enabled && Reserve(candidate)==null) Claim(candidate,legacy);
        }
    }

    internal static Info Assess(Info candidate,Info[] entries) => Assess(candidate,entries,null);

    // Enabled records the local approval even when one or both regions are blocked.
    private static Info Assess(Info candidate,Info[] entries,LegacyFiles? legacy)
    {
        var issues=new List<Issue>();
        var active=new List<string>();
        var map=entries.ToDictionary(x=>x.Id,StringComparer.Ordinal);
        foreach(var region in candidate.Regions) {
            var slots=new Reservations(region);
            slots.Discover(candidate,entries,legacy);
            var issue=slots.Conflict(candidate) ?? Resolve(candidate,region,id=>map.GetValueOrDefault(id),slots.Conflict,[]);
            if(issue!=null) issues.Add(issue);
            else if(candidate.Enabled) active.Add(region);
        }
        return candidate with { ActiveRegions=active.ToArray(), Diagnostics=issues.ToArray() };
    }

    private static string Explain(Issue issue) => issue.Region+" · "+issue.Id+" · "+(issue.Code switch {
        "missing"=>"install the required guest package",
        "approval"=>"review and grant this package separately",
        "provider"=>"services.provide is required by "+issue.Detail,
        "region"=>"unsupported region",
        "version"=>"requires "+issue.Detail,
        "cycle"=>"dependency cycle "+issue.Detail,
        "conflict"=>"conflict with "+issue.Detail,
        _=>issue.Code
    });

    internal static IReadOnlyList<Info> StageTest(string modsRoot,GuestBuild.Result build,string region,string newTempModsRoot) =>
        StageImage(modsRoot,Archive(build.Package,build.Sha256),region,newTempModsRoot);

    internal static void StageTest(string modsRoot,string package,string expectedDigest,string region,string newTempModsRoot)
    {
        var image=Archive(package);
        Check(image.Details.Digest==expectedDigest,"Package changed. Inspect it again before testing.");
        StageImage(modsRoot,image,region,newTempModsRoot);
    }

    private static string StageTarget(string root,string region,string newTempModsRoot)
    {
        Check(region is "Europe" or "USA","Choose Europe or USA.");
        var target=Root(newTempModsRoot);
        Check(!target.Equals(root,StringComparison.OrdinalIgnoreCase) &&
            !target.StartsWith(root+Path.DirectorySeparatorChar,StringComparison.OrdinalIgnoreCase) &&
            Attributes(target)==null,"Choose a new test folder outside the mods library.");
        return target;
    }

    internal static IReadOnlyList<Info> StageEnabled(string modsRoot,string region,string newTempModsRoot)
    {
        var root=Root(modsRoot);
        var target=StageTarget(root,region,newTempModsRoot);
        var active=List(root).Where(item=>item.ActiveRegions.Contains(region)).ToArray();
        Check(active.Length!=0,"No active guest packages for "+region+".");
        PublishTest(root,target,null,active);
        return active;
    }

    internal static Info StageLinkedTest(string modsRoot, Info vehicle, string region, string newTempModsRoot)
    {
        var root=Root(modsRoot);
        var target=StageTarget(root,region,newTempModsRoot);
        var actual=List(root).SingleOrDefault(i=>i.Id==vehicle.Id && i.Digest==vehicle.Digest &&
            i.LocalVehicleWorld!=null && i.ActiveRegions.Contains(region) && i.Dependencies.Length==0);
        if (actual==null) throw new InvalidDataException("This linked model is disabled, changed or in a different region.");
        // PublishTest re-reads both the local package and the exact grant under its digest.
        PublishTest(root,target,null,[actual]);
        return actual;
    }

    private static IReadOnlyList<Info> StageImage(string modsRoot,Image build,string region,string newTempModsRoot)
    {
        var root=Root(modsRoot);
        var target=StageTarget(root,region,newTempModsRoot);

        // Resolve just this project's graph. Each dependency comes from a validated
        // directory and its own exact local grant. No unrelated packages are copied.
        // Cache metadata only. An invalid chain can contain dozens of large
        // modules, but only the final resolved closure is eligible for copying.
        var catalog=new Dictionary<string,Info>(StringComparer.Ordinal);
        Info? Find(string id)
        {
            if(!catalog.TryGetValue(id,out var info)) {
                Check(catalog.Count<MaxPackages-1,"Too many transitive dependencies.");
                var dir=Child(root,"Packages",id);
                if(!Directory.Exists(dir)) return null;
                info=Folder(dir,id).Details;
                catalog.Add(id,info);
            }
            return info with { Enabled=Granted(root,info) };
        }

        var closure=new List<Info>();
        var issue=Resolve(build.Details,region,Find,new Reservations(region).Admit,closure);
        if(issue!=null) throw new InvalidDataException(Explain(issue));
        PublishTest(root,target,build,closure);
        return closure;
    }

    private static void PublishTest(string root,string target,Image? build,IReadOnlyList<Info> closure)
    {
        var parent=Path.GetDirectoryName(target)!;
        Directory.CreateDirectory(parent);
        string temporary=Child(parent,"stage-"+Guid.NewGuid().ToString("N"));
        Directory.CreateDirectory(temporary);
        try {
            Directory.CreateDirectory(Child(temporary,".slyforge","grants"));
            foreach(var item in closure) {
                var stage=Child(temporary,"Packages",item.Id);
                var image=item.Id==build?.Details.Id ? build : Folder(Child(root,"Packages",item.Id),item.Id);
                Check(image.Details.Digest==item.Digest,"Dependency changed while staging: "+item.Id);
                WriteImage(stage,image);
                GuestWorkspace.Write(Grant(temporary,item.Id),GrantBytes(item),false);
            }
            foreach(var item in closure) {
                Check(Granted(temporary,item),"Staged grant changed: "+item.Id);
                if(item.Id!=build?.Details.Id)
                    Check(Granted(root,item),
                        "Dependency changed while staging: "+item.Id);
            }
            Directory.Move(temporary,target);
        } finally {
            if(Directory.Exists(temporary)) Directory.Delete(temporary,true);
        }
    }
}
