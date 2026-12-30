using System.Globalization;
using System.IO;
using System.IO.Compression;
using System.Text.Json.Nodes;

namespace SlySdk.Native;

public sealed partial class ProjectArchive
{
    // Round-trip a classic environment-only export. A mixed native package
    // must keep its original editor project. Never silently drop its files.
    private static ProjectArchive? ReadEnvironmentPackage(ZipArchive zip,long size,JsonObject native)
    {
        if (native["worlds"] is not JsonArray { Count:0 } ||
            native["regions"] is not JsonArray { Count:1 or 2 } regions ||
            regions.Any(r => Text(r) is not ("Europe" or "USA")) ||
            regions.Count == 2 && Text(regions[0]) == Text(regions[1]) ||
            Text(native["game"])!="sly3" || Number(native["format_version"])!=1 || size>6*1024*1024 ||
            zip.Entries.Count is <2 or >130 || zip.GetEntry(ManifestPath)==null ||
            native.Any(kv=>kv.Key is not ("format" or "format_version" or "game" or "regions" or "id" or "name" or
                "version" or "author" or "description" or "category" or "worlds" or "cover"))) return null;
        var sdk=(JsonObject)native.DeepClone();
        sdk.Remove("worlds");
        sdk.Remove("format_version");
        sdk.Remove("cover");
        sdk["format"]="slymod";
        sdk["formatVersion"]=1;
        sdk["apiVersion"]=1;
        sdk["changes"]=new JsonArray();
        ValidateManifest(sdk);
        var project=new ProjectArchive(sdk,new(StringComparer.Ordinal));
        foreach (var entry in zip.Entries)
        {
            if (entry.FullName==ManifestPath || entry.FullName==SafeHouseModCover.EntryName) continue;
            var parts=entry.FullName.Split('/');
            if (parts is not ["files","levels",var number,"atmosphere.json"] ||
                !int.TryParse(number,NumberStyles.None,CultureInfo.InvariantCulture,out var id) ||
                id.ToString(CultureInfo.InvariantCulture)!=number || id>=40 ||
                entry.Length is <=0 or >SafeHouseNativeWorldProject.AtmosphereLimit) return null;
            var world=new SafeHouseInstallations.World(id,number);
            var contents=SafeHouseNativeWorldProject.ValidateAtmosphere(world,ReadEntry(entry));
            if (regions.Count == 2 && !SafeHouseNativeWorldProject.IndependentAtmosphere(id,contents))
                throw new InvalidDataException("A shared environment cannot target a menu, native object or water group.");
            // The archive declares one common profile. Give each declared edition
            // an independent working copy so later edits never change its peer.
            foreach (var region in regions)
                project.Entries.Add(SafeHouseNativeWorldProject.AtmosphereKey(Text(region)!,world),contents.ToArray());
        }
        if (project.Entries.Count==0) return null;
        var cover=zip.GetEntry(SafeHouseModCover.EntryName);
        if (cover!=null)
        {
            if (Text(native["cover"])!=SafeHouseModCover.EntryName || cover.Length is <=0 or >4194304) return null;
            var bytes=ReadEntry(cover);
            project.SetCover(SafeHouseModCover.ProjectPath(bytes),bytes);
            SafeHouseModCover.ReadFrom(project);
        }
        else if (native.ContainsKey("cover")) return null;
        return project;
    }
}
