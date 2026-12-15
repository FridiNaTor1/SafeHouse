using System.IO;
using System.Security.Cryptography;
using System.Text;

namespace SlySdk.Native;

internal static partial class GuestLibrary
{
    internal sealed record LegacySample(string Folder,string Digest,string ReviewCode)
    {
        internal string BackupName => Folder+"-"+Digest[..12];
        public string Backup => ".slyforge/legacy-backups/"+BackupName;
    }

    // The first Alpha Jetpack predates cover.png and has its own manifest.
    // Pin each complete tree. Removing a later cover must not qualify it.
    private static string CheckLegacyTree(string path,Info candidate,string? reviewedDigest=null)
    {
        Check(Attributes(path)?.HasFlag(FileAttributes.Directory)==true,"Missing legacy sample folder.");
        bool hasCover=Attributes(Child(path,CoverEntry))!=null;
        string expected=(candidate.Id,candidate.Kind,candidate.Regions[0],hasCover) switch {
            ("canal-coupe","coupe","Europe",true)=>"ABB483B1F254769916AED35C573A6CB15FB080AC7397123149E90887C04BC7B3",
            ("canal-coupe","coupe","USA",true)=>"BF07848D4C75575C8FE1CC3F36958CBA10CC21C33F835F522D7F6B92B03E7D44",
            ("outback-survey-jetpack","jetpack","Europe",true)=>"F29ACDC2A9CBE1D341A6E0295F9161190567A1B5D3F448DD9A56F7A39474B492",
            ("outback-survey-jetpack","jetpack","USA",true)=>"64FDE825A92B04D3CA328D290A96A3F26FF093A2D16EE3D040AEC5904F83699A",
            ("outback-survey-jetpack","jetpack","Europe",false)=>"3E2DAB0B0F41E22AE04DF95743BB732798EAD4D47EAB97D1F7E613594744651F",
            ("outback-survey-jetpack","jetpack","USA",false)=>"6D0CA54EA3C6A09A377F74F3F1C5A1EE5CB07C81D67E4C4835EE3DFD7E267A9B",
            _=>throw new InvalidDataException("Choose the matching original legacy sample, role and region.")
        };
        var assets=GuestBehavior.Assets(candidate.Kind,candidate.Id);
        string[] names=hasCover ? ["mod.json",CoverEntry,..assets] : ["mod.json",..assets];
        string digest;
        try {
            digest=ContentDigest(ReadFolderFiles(path,names));
        } catch(InvalidDataException e) {
            throw new InvalidDataException("The legacy sample is incomplete or contains unexpected files. Back it up manually before importing.",e);
        }
        Check(digest==expected && (reviewedDigest==null || digest==reviewedDigest),
            "The installed sample was modified or belongs to another region. Back it up manually before importing.");
        return digest;
    }

    private static LegacySample ReviewLegacySample(string root,string path,Info candidate)
    {
        string folder=Path.GetFileName(path);
        Check((folder==candidate.Id || folder==candidate.Id+".disabled") && candidate.Abi=="behavior.2" &&
            candidate.Regions.Length==1 && candidate.ObjectMode==null,
            "This id belongs to a legacy package. Only matching original samples can be upgraded.");
        string digest=CheckLegacyTree(path,candidate);
        // Bind confirmation to this profile, the enabled/disabled folder name
        // and both sets of files. Recompute under the library lock on install.
        string review=Convert.ToHexString(SHA256.HashData(Encoding.UTF8.GetBytes(path+"\0"+digest+"\0"+candidate.Digest)));
        var sample=new LegacySample(folder,digest,review);
        Check(Attributes(Child(root,".slyforge","legacy-backups",sample.BackupName))==null,
            "A legacy backup already exists. Move it to a safe location before retrying.");
        return sample;
    }

    // Keep Alpha backups separate from v3 rollback snapshots. Restoring an
    // enabled Alpha package there would bypass the normal v3 permission review.
    private static void ReplaceLegacySample(string root,LegacySample sample,Image image,
        string stage,string live,string grant,string? artwork)
    {
        var old=Child(root,"Packages",sample.Folder);
        var backups=Child(root,".slyforge","legacy-backups");
        Directory.CreateDirectory(backups);
        var backup=Child(backups,sample.BackupName);
        CheckLegacyTree(old,image.Details,sample.Digest);
        Directory.Move(old,backup);
        try {
            CheckLegacyTree(backup,image.Details,sample.Digest);
            if(File.Exists(grant)) File.Delete(grant);
            Directory.Move(stage,live);
            try {
                if(artwork!=null) GuestWorkspace.Write(artwork,image.Cover!,true);
            } catch {
                Directory.Move(live,stage);
                throw;
            }
        } catch {
            Directory.Move(backup,old);
            throw;
        }
    }
}
