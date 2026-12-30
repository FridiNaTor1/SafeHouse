using System.IO;
using System.Text.Json;
using System.Text.Json.Nodes;
using System.Text.RegularExpressions;

namespace SlySdk.Native;

internal static partial class GuestLibrary
{
    // See platform/mod_package.h and ModLoader::discover. Legacy packages and loose
    // files share an overlay. Query only paths that a validated guest could use.
    private sealed class LegacyFiles(string root)
    {
        internal LegacySample? Replacement { get; set; }
        private sealed record Package(string Id,string Folder,string Version,string[] Regions,Dependency[] Dependencies);
        private readonly List<Package> installed=[];
        private readonly Dictionary<string,Package[]> regions=new(StringComparer.Ordinal);
        private readonly Dictionary<(string Region,string Id),string?> owners=[];

        internal void Add(string folder,JsonObject doc)
        {
            string name=Path.GetFileName(folder);
            if(name.StartsWith('.') || name.EndsWith(".disabled",StringComparison.Ordinal) ||
                doc["format"]?.ToString()!="safehouse-mod" || doc["format_version"]?.GetValue<int>() is not (1 or 2) ||
                doc["game"]?.ToString() is not (null or "" or "sly3") || doc["id"]?.ToString() is not { } id ||
                !Regex.IsMatch(id,@"\A[a-zA-Z0-9_-][a-zA-Z0-9_.-]{0,63}\z")) return;
            if(doc["format_version"]!.GetValue<int>()==2 && (doc["game"]?.ToString()!="sly3" ||
                doc["runtime"] is not JsonObject runtime || runtime["api"]?.GetValue<int>()!=1 ||
                runtime["entry"]?.ToString()!="scripts/main.lua" || !Exists(folder,"scripts/main.lua",false))) return;
            var dependencies=doc["dependencies"]?.AsArray().Select(dep=>
                new Dependency(dep?["id"]?.ToString() ?? "",dep?["version"]?.ToString() ?? "")).ToArray() ?? [];
            installed.Add(new(id,folder,doc["version"]?.ToString() ?? "1.0.0",
                doc["regions"]?.Deserialize<string[]>() ?? [],dependencies));
        }

        // Legacy version predicates compare numeric prefixes of dot-separated fields.
        // Missing fields count as zero and a bare version is a lower bound.
        private static bool Satisfies(string version,string rule)
        {
            if(rule is "" or "*") return true;
            static string Number(string field) => Regex.Match(field,@"\A[0-9]*").Value.TrimStart('0');
            string op=Regex.Match(rule,@"\A(?:>=|<=|==|=|<|>)?").Value;
            var have=version.Split('.');
            var need=rule[op.Length..].Split('.');
            int order=0;
            for(int i=0;order==0 && i<Math.Max(have.Length,need.Length);++i) {
                string a=Number(have.ElementAtOrDefault(i) ?? ""),b=Number(need.ElementAtOrDefault(i) ?? "");
                order=a.Length==b.Length ? string.CompareOrdinal(a,b) : a.Length.CompareTo(b.Length);
            }
            return op switch { "<"=>order<0, "<="=>order<=0, ">"=>order>0, "=" or "=="=>order==0, _=>order>=0 };
        }

        private Package[] Active(string region)
        {
            if(regions.TryGetValue(region,out var active)) return active;
            var candidates=new Dictionary<string,Package>(StringComparer.Ordinal);
            foreach(var item in installed)
                if(item.Regions.Length==0 || item.Regions.Contains(region)) candidates.TryAdd(item.Id,item);
            while(candidates.Values.FirstOrDefault(item=>item.Dependencies.Any(dep=>
                !candidates.TryGetValue(dep.Id,out var other) || !Satisfies(other.Version,dep.Version))) is { } blocked)
                candidates.Remove(blocked.Id);
            return regions[region]=candidates.Values.ToArray();
        }

        private static bool Exists(string folder,string relative,bool ignoreCase)
        {
            FileAttributes? attrs=null;
            foreach(string part in relative.Split('/')) {
                string path=Path.Combine(folder,part);
                attrs=Attributes(path);
                if(attrs==null || !ignoreCase && !Directory.EnumerateFileSystemEntries(folder,part)
                    .Any(entry=>Path.GetFileName(entry)==part)) return false;
                folder=path;
            }
            return attrs?.HasFlag(FileAttributes.Directory)==false;
        }

        private static IEnumerable<string> LevelPaths(GuestLevelParts.Part part)
        {
            string world=part.Index[..part.Index.LastIndexOf('/')];
            yield return part.Path;
            yield return part.Index;
            yield return part.Index[..^".world.json".Length]+".brx";
            yield return world+".brx";
            yield return world+"/World/Groups.bin";
        }

        internal string? Owner(Info item,string region)
        {
            var key=(region,item.Id);
            if(owners.TryGetValue(key,out var owner)) return owner;
            var assets=GuestBehavior.Assets(item.Kind=="hud"?null:item.Kind,item.Id,item.Abi=="behavior.2");
            var levels=item.LevelPartsFor(region).SelectMany(LevelPaths).Distinct(StringComparer.OrdinalIgnoreCase).ToArray();
            bool Occupied(string folder) => assets.Any(path=>Exists(folder,path["files/".Length..],false)) ||
                levels.Any(path=>Exists(folder,path,true));
            if(Occupied(root)) return owners[key]="loose mod files";
            foreach(var legacy in Active(region)) {
                if(item.Id==legacy.Id) return owners[key]=legacy.Id;
                var files=Path.Combine(legacy.Folder,"files");
                if(Attributes(files)?.HasFlag(FileAttributes.Directory)==true && Occupied(files))
                    return owners[key]=legacy.Id;
            }
            return owners[key]=null;
        }
    }
}
