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

    // Bound a single dependency graph independently of the size of the library.
    private const int MaxTransitiveDependencies=63;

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
            if(done.Count+path.Count>MaxTransitiveDependencies) return new(region,"dependencies",item.Id);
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
        private readonly Dictionary<string,string> roles=new(StringComparer.Ordinal);
        private readonly Dictionary<string,string> parts=new(StringComparer.OrdinalIgnoreCase);
        private readonly Dictionary<string,string> worlds=new(StringComparer.OrdinalIgnoreCase);
        private readonly Dictionary<string,Issue> rejected=new(StringComparer.Ordinal);

        private Issue Block(Info item,string owner) => new(region,"conflict",item.Id,owner);

        private Issue? Reserve(Info item,bool preview=false)
        {
            bool scopedAbility=item.Abi=="behavior.2" && item.Permissions.Contains("equipment.write");
            if(item.Kind=="coupe" || item.IndependentUi || scopedAbility) return null;
            if(roles.TryGetValue(item.Kind,out var owner)) return Block(item,owner);
            if(!preview) roles.Add(item.Kind,item.Id);
            return null;
        }

        private Issue? Claim(Info item,LegacyFiles? legacy,bool preview=false)
        {
            if(legacy?.Owner(item,region) is { } owner) return Block(item,owner);
            var selected=item.LevelPartsFor(region);
            foreach(var part in selected)
            {
                string table=part.Index[..part.Index.LastIndexOf('/')]+"/World/Groups.bin";
                if(parts.TryGetValue(part.Path,out var other) || parts.TryGetValue(table,out other) ||
                   part.Path==table && worlds.TryGetValue(part.Index,out other)) return Block(item,other);
            }
            if(!preview) foreach(var part in selected)
            {
                parts.Add(part.Path,item.Id);
                worlds.TryAdd(part.Index,item.Id);
            }
            return null;
        }

        internal Issue? Admit(Info item) => Reserve(item) ?? Claim(item,null);
        internal Issue? Conflict(Info item) => rejected.GetValueOrDefault(item.Id);
        internal Issue? Preview(Info item,LegacyFiles? legacy) => Reserve(item,true) ?? Claim(item,legacy,true);

        internal void Discover(Info[] entries,LegacyFiles? legacy,string? replacing)
        {
            var ready=new PriorityQueue<Info,string>(StringComparer.Ordinal);
            var waiting=new Dictionary<string,List<(Info Item,string Version)>>(StringComparer.Ordinal);
            var missing=new Dictionary<string,int>(StringComparer.Ordinal);
            foreach(var item in entries.OrderBy(x=>x.Id,StringComparer.Ordinal)) {
                if(!item.Enabled || !item.Regions.Contains(region) || item.Id==replacing) continue;
                if(Reserve(item) is { } problem) { rejected.Add(item.Id,problem); continue; }
                if(item.Dependencies.Length==0) { ready.Enqueue(item,item.Id); continue; }
                missing.Add(item.Id,item.Dependencies.Length);
                foreach(var dep in item.Dependencies) {
                    if(!waiting.TryGetValue(dep.Id,out var consumers)) waiting.Add(dep.Id,consumers=[]);
                    consumers.Add((item,dep.Version));
                }
            }

            // Match the loader's tie-break after every admission. A blocked package
            // cannot claim a different file or supply a dependency to another mod.
            while(ready.TryDequeue(out var next,out _)) {
                if(Claim(next,legacy) is { } problem) { rejected.Add(next.Id,problem); continue; }
                if(!waiting.TryGetValue(next.Id,out var consumers)) continue;
                foreach(var (item,version) in consumers)
                    if(Matches(next.Version,version) &&
                        (!item.Permissions.Contains(ServicePrefix+next.Id) || next.ProvidesService) &&
                        --missing[item.Id]==0) ready.Enqueue(item,item.Id);
            }
        }
    }

    internal static Info Assess(Info candidate,Info[] entries) => Assess(candidate,entries,null);

    private static Info Assess(Info candidate,Info[] entries,LegacyFiles? legacy) =>
        new Assessment(entries,legacy,candidate.Enabled ? null : candidate.Id).Review(candidate);

    // Resolve each region once per scan. Disabled previews must never reserve
    // a role or file that another candidate in the same list could use.
    private sealed class Assessment(Info[] entries,LegacyFiles? legacy,string? replacing=null)
    {
        private readonly Dictionary<string,Info> map=entries.ToDictionary(x=>x.Id,StringComparer.Ordinal);
        private readonly Dictionary<string,Reservations> regions=new(StringComparer.Ordinal);

        internal Info Review(Info candidate)
        {
            var issues=new List<Issue>();
            var active=new List<string>();
            foreach(var region in candidate.Regions) {
                if(!regions.TryGetValue(region,out var slots)) {
                    slots=new Reservations(region);
                    slots.Discover(entries,legacy,replacing);
                    regions.Add(region,slots);
                }
                var issue=candidate.Enabled ? slots.Conflict(candidate) : slots.Preview(candidate,legacy);
                issue??=Resolve(candidate,region,id=>map.GetValueOrDefault(id),slots.Conflict,[]);
                if(issue!=null) issues.Add(issue);
                else if(candidate.Enabled) active.Add(region);
            }
            return candidate with { ActiveRegions=active.ToArray(), Diagnostics=issues.ToArray() };
        }
    }

    private static string Explain(Issue issue) => issue.Region+" · "+issue.Id+" · "+(issue.Code switch {
        "missing"=>"install the required guest package",
        "approval"=>"review and grant this package separately",
        "provider"=>"services.provide is required by "+issue.Detail,
        "region"=>"unsupported region",
        "version"=>"requires "+issue.Detail,
        "cycle"=>"dependency cycle "+issue.Detail,
        "dependencies"=>"too many transitive dependencies",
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

    internal static bool SupportsSolo(Info item, string region) =>
        item.LocalVehicleWorld == null && item.Dependencies.Length == 0 &&
        item.LevelParts.Length == 0 && item.Atmospheres.Length == 0 &&
        item.ActiveRegions.Contains(region);

    internal static Info StageSolo(string modsRoot, Info selection, string region, string newTempModsRoot)
    {
        var root = Root(modsRoot);
        var target = StageTarget(root, region, newTempModsRoot);
        var actual = List(root).SingleOrDefault(i => i.Id == selection.Id && i.Digest == selection.Digest &&
            SupportsSolo(i, region)) ?? throw new InvalidDataException(
                "The selected mod changed, is disabled or needs a different world. Reopen Mod Library.");
        // Stage only the exact, still-approved image. Never touch the installed grants.
        PublishTest(root, target, null, [actual]);
        return actual;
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
                Check(catalog.Count<MaxTransitiveDependencies,"Too many transitive dependencies.");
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
