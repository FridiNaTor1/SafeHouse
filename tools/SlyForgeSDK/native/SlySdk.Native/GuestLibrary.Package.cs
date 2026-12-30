using System.Buffers.Binary;
using System.IO;
using System.IO.Compression;
using System.Security.Cryptography;
using System.Text;
using System.Text.Json;
using System.Text.Json.Nodes;
using System.Text.RegularExpressions;

namespace SlySdk.Native;

internal static partial class GuestLibrary
{
    internal sealed record Info(string Id,string Name,string Version,string Digest,string Abi,
        string[] Permissions,string[] Regions,bool Enabled,bool CanRollback,string Kind,string Author)
    {
        [System.Text.Json.Serialization.JsonIgnore(Condition=System.Text.Json.Serialization.JsonIgnoreCondition.WhenWritingNull)]
        public LegacySample? ReplacesLegacy { get; init; }
        public Dependency[] Dependencies { get; init; }=[];
        public GuestLevelParts.Part[] LevelParts { get; init; }=[];
        public GuestAtmosphere.Entry[] Atmospheres { get; init; }=[];
        internal GuestAtmosphere.Entry[] AtmospheresFor(string region) => Atmospheres.Where(p=>p.Region==region).ToArray();
        internal GuestLevelParts.Part[] LevelPartsFor(string region) =>
            Regions.Contains(region) ? GuestLevelParts.ForRegion(LevelParts, region) : [];
        public string[] ActiveRegions { get; init; }=[];
        public Issue[] Diagnostics { get; init; }=[];
        public bool ProvidesService => Permissions.Contains("services.provide");
        public string[] ServiceCalls => Permissions.Where(x=>x.StartsWith(ServicePrefix,StringComparison.Ordinal))
            .Select(x=>x[ServicePrefix.Length..]).ToArray();
        public bool HasServices => ProvidesService || ServiceCalls.Length!=0;
        public bool UsesPanel => Permissions.Contains(PanelPermission);
        public bool UsesMenu => Permissions.Contains(MenuPermission);
        public bool ReadsEntities => Permissions.Contains("player.read") || Permissions.Contains("entity.read");
        public bool GadgetRead => Permissions.Contains(GadgetReadPermission);
        public bool HasSettings { get; init; }
        public string[] Assets { get; init; }=[];
        [System.Text.Json.Serialization.JsonIgnore(Condition=System.Text.Json.Serialization.JsonIgnoreCondition.WhenWritingNull)]
        public string? Launch { get; init; }
        public bool UsesCommands => HasSettings || Permissions.Any(CommandPermissions.Contains);
        public bool CameraRead => Permissions.Contains(CameraReadPermission);
        public bool CameraWrite => Permissions.Contains(CameraWritePermission);
        public bool UiDraw => Permissions.Contains(UiDrawPermission);
        public bool UiInput => Permissions.Contains(UiInputPermission);
        public bool IndependentUi { get; init; }
        internal string? ObjectMode { get; init; }
        internal bool HasCover { get; init; }
        internal int ManifestBytes { get; init; }
        internal string? LocalVehicleWorld { get; init; }
        internal bool UsesCamera => CameraRead || CameraWrite;
    }
    private sealed record Image(Info Details,Dictionary<string,byte[]> Files,byte[]? Cover=null);
    private const int MiB=1024*1024;
    internal const int MaxPrivateAssets=32;
    internal const int MaxPrivateBytes=8*MiB;
    internal const string CoverEntry="cover.png";
    // Archive artwork belongs to the launcher. Never put it in the runtime's
    // file allowlist, execution digest, grants, snapshots, or test overlays.
    internal static bool IsCover(ReadOnlySpan<byte> bytes)
    {
        if(bytes.Length is < 57 or > 4*MiB || !bytes.StartsWith(new byte[]{137,80,78,71,13,10,26,10}) ||
           BinaryPrimitives.ReadUInt32BigEndian(bytes[8..])!=13 || !bytes.Slice(12,4).SequenceEqual("IHDR"u8)) return false;
        uint width=BinaryPrimitives.ReadUInt32BigEndian(bytes[16..]), height=BinaryPrimitives.ReadUInt32BigEndian(bytes[20..]);
        if(width is 0 or >4096 || height is 0 or >4096 || width*height>12*MiB) return false;
        bool pixels=false;
        for(int pos=8;pos<=bytes.Length-12;) {
            uint size=BinaryPrimitives.ReadUInt32BigEndian(bytes[pos..]);
            if(size>bytes.Length-pos-12) return false;
            var chunk=bytes.Slice(pos+4,4);
            pos+=12+(int)size;
            if(chunk.SequenceEqual("IDAT"u8) && size>0) pixels=true;
            if(chunk.SequenceEqual("IEND"u8)) return pixels && size==0 && pos==bytes.Length;
        }
        return false;
    }
    // The level budget covers both editions. Leave room for code, private assets, cover and ZIP records.
    internal const int OrdinaryPackageBytes = 16 * MiB;
    internal const int LevelPackageBytes = GuestLevelParts.MaxTotalBytes + 32 * MiB;

    private static int Limit(string path,int remaining=GuestLevelParts.MaxTotalBytes,
        int privateRemaining=MaxPrivateBytes) => path switch {
        "mod.json" => 65536, GuestBuild.Module => 8*MiB, CoverEntry => 4*MiB,
        _ when GuestAtmosphere.IsProfile(path) => GuestAtmosphere.AtmosphereLimit,
        _ when GuestLevelParts.IsLevelFile(path) => Math.Min(remaining,GuestLevelParts.FileLimit(path)),
        _ when AssetName(path) => Math.Min(privateRemaining,MiB),
        _ => MiB
    };

    private static void Check(bool ok,string message)
    {
        if(!ok) throw new InvalidDataException(message);
    }

    private static void CheckId(string id) => Check(ValidId(id),"Invalid mod id.");
    internal static bool ValidId(string id) =>
        Regex.IsMatch(id,@"\A[a-z0-9][a-z0-9_.-]{0,63}\z") && !id.EndsWith('.') &&
            !id.EndsWith(".disabled",StringComparison.Ordinal) &&
            !Regex.IsMatch(id,@"\A(?:aux|con|prn|nul|com[0-9]|lpt[0-9])(?:\.|\z)");

    internal static JsonObject Object(byte[] bytes,int depth=8)
    {
        var doc=JsonNode.Parse(bytes,documentOptions:new JsonDocumentOptions { MaxDepth=depth })?.AsObject()
            ?? throw new InvalidDataException("Expected a JSON object.");
        // Materializing every dictionary forces duplicate-key checks even on nested objects.
        static void Walk(JsonNode? node)
        {
            if(node is JsonObject obj) foreach(var field in obj) Walk(field.Value);
            if(node is JsonArray array) foreach(var item in array) Walk(item);
        }
        Walk(doc);
        return doc;
    }

    internal static string[] ReadRegions(JsonObject doc)
    {
        var regions=doc["regions"]?.Deserialize<string[]>() ?? [];
        Check(regions.Length is 1 or 2 && regions.Distinct().Count()==regions.Length &&
            regions.All(x=>x is "Europe" or "USA"),"Invalid guest regions.");
        return regions;
    }

    // Keep in sync with platform/mod_config.h. Only numeric and boolean scalars
    // declared by the author can cross the settings boundary into a module.
    private static void ValidateSettings(JsonNode? settings)
    {
        if(settings is not JsonObject fields || fields.Count is <1 or >48)
            throw new InvalidDataException("Expected 1–48 settings.");
        foreach(var (key,node) in fields) {
            if(key.Length is <1 or >48 || !key.All(c=>char.IsAsciiLetterOrDigit(c) || c is '_' or '-') ||
               node is not JsonObject field) throw new InvalidDataException("Invalid setting key or definition.");
            string Text(string name,string fallback) => !field.ContainsKey(name) ? fallback :
                field[name]?.GetValue<string>() ?? throw new InvalidDataException("Expected text in "+key+"."+name);
            var type=Text("type","");
            var label=Text("label",key);
            var description=Text("description","");
            Check(type is "integer" or "number" or "boolean" &&
                Encoding.UTF8.GetByteCount(label) is >=1 and <=80 && !label.Contains("##") &&
                Encoding.UTF8.GetByteCount(description)<=240 && !label.Contains('\0') && !description.Contains('\0') &&
                field.All(p=>p.Key is "type" or "label" or "description" or "default" ||
                    (type!="boolean" && p.Key is "min" or "max" or "step")),"Invalid setting definition for "+key);
            if(type=="boolean") {
                Check(field["default"] is JsonValue b && b.TryGetValue<bool>(out _),"Expected a boolean default for "+key);
                continue;
            }
            double Number(string name) {
                if(field[name] is JsonValue n && n.TryGetValue<double>(out var value) && double.IsFinite(value) &&
                   (type!="integer" || Math.Truncate(value)==value)) return value;
                throw new InvalidDataException("Invalid number in "+key+"."+name);
            }
            double min=Number("min"), max=Number("max"), initial=Number("default");
            double step=field.ContainsKey("step")?Number("step"):(type=="integer"?1:.1);
            Check(min>=-1e7 && max<=1e7 && min<max && initial>=min && initial<=max && step is >=.000001 and <=1e7,
                "Invalid range, step or default for "+key);
        }
    }

    internal const string LoadingMovie = "files/assets/mod/loading.m2v";
    internal static bool AssetName(string name) => name == LoadingMovie ||
        Regex.IsMatch(name,@"\Afiles/assets/mod/(?!(?:body|attachment|con|aux|nul|prn|com[0-9]|lpt[0-9])\.)[a-z0-9_-]{1,48}\.(?:png|glb|wav)\z");

    // Check chunk lengths before slicing. Only uncompressed, frame-aligned PCM
    // feeds the native mixer. The runtime validates these same approved bytes.
    private static bool ValidWave(ReadOnlySpan<byte> wave)
    {
        if(wave.Length < 44 || !wave.StartsWith("RIFF"u8) || !wave[8..].StartsWith("WAVE"u8)
            || BinaryPrimitives.ReadUInt32LittleEndian(wave[4..]) != wave.Length - 8) return false;
        int offset=12, align=0, chunks=0;
        bool data=false;
        while(offset < wave.Length) {
            if (++chunks>64 || wave.Length-offset<8) return false;
            var header=wave[offset..];
            uint size=BinaryPrimitives.ReadUInt32LittleEndian(header[4..]);
            if (size>header.Length-8) return false;
            var chunk=header.Slice(8,(int)size);
            if(header.StartsWith("fmt "u8)) {
                if(align!=0 || size is not (16 or 18) || BinaryPrimitives.ReadUInt16LittleEndian(chunk)!=1 ||
                   (size==18 && BinaryPrimitives.ReadUInt16LittleEndian(chunk[16..])!=0)) return false;
                int channels=BinaryPrimitives.ReadUInt16LittleEndian(chunk[2..]);
                uint hz=BinaryPrimitives.ReadUInt32LittleEndian(chunk[4..]);
                align=channels*2;
                if(channels is not (1 or 2) || hz is <8000 or >48000 ||
                   BinaryPrimitives.ReadUInt32LittleEndian(chunk[8..]) != hz*align ||
                   BinaryPrimitives.ReadUInt16LittleEndian(chunk[12..]) != align ||
                   BinaryPrimitives.ReadUInt16LittleEndian(chunk[14..]) != 16) return false;
            } else if(header.StartsWith("data"u8)) {
                if(data || align==0 || size==0 || size%align!=0) return false;
                data=true;
            }
            offset+=8+(int)size+(int)(size&1);
        }
        return data && offset==wave.Length;
    }

    internal static void CheckAssetTotal(long bytes) =>
        Check(bytes<=MaxPrivateBytes,"Private assets exceed 8 MiB in total.");

    // Match the native loading player before installation. No containers, audio,
    // external references or general codec selection are accepted.
    private static bool LoadingStream(ReadOnlySpan<byte> b)
    {
        int frames = 0, key = -1;
        bool header = false, extension = false;
        if (b.Length < 12 || b.Length > MiB || !b.StartsWith("\0\0\u0001"u8)) return false;
        while (b.Length >= 4) {
            int cut = b.IndexOf("\0\0\u0001"u8);
            if (cut < 0 || cut + 4 > b.Length) break;
            b = b[cut..];
            switch (b[3]) {
                case 0xb3:
                    if (header || b.Length < 12 || b[4] != 0x3c || b[5] != 0x02 ||
                        b[6] != 0x1c || (b[7] & 15) != 5) return false;
                    header = true;
                    extension = false;
                    break;
                case 0xb5:
                    if (b.Length < 5) return false;
                    if ((b[4] >> 4) == 1) {
                        if (!header || extension || b.Length < 10 || (b[5] & 15) != 10 ||
                            (b[6] & 0xe0) != 0 || (b[9] & 0x7f) != 0) return false;
                        extension = true;
                    }
                    break;
                case 0:
                    if (b.Length < 8 || frames >= 204) return false;
                    int kind = (b[5] >> 3) & 7;
                    if (kind is not (1 or 2)) return false;
                    if (header) {
                        if (!extension || kind != 1) return false;
                        key = frames;
                        header = false;
                    }
                    if (key < 0 || frames - key >= 12) return false;
                    ++frames;
                    break;
                default:
                    if (b[3] >= 0xb9) return false;
                    break;
            }
            b = b[4..];
        }
        return frames == 204 && !header;
    }

    internal static void CheckAsset(string name,byte[] bytes)
    {
        if (name == LoadingMovie) {
            Check(LoadingStream(bytes),"Expected a 960x540, 30 fps MPEG-2 loading movie with 204 progressive I/P frames, a sequence header every 12 frames and at most 1 MiB.");
            return;
        }
        Check(AssetName(name) && bytes.Length<=MiB && (name.EndsWith(".png",StringComparison.Ordinal)
            ? IsCover(bytes)
            : name.EndsWith(".wav",StringComparison.Ordinal) ? ValidWave(bytes)
            : bytes.Length>=20 && bytes.AsSpan().StartsWith("glTF"u8) &&
              BinaryPrimitives.ReadUInt32LittleEndian(bytes.AsSpan(4))==2 &&
              BinaryPrimitives.ReadUInt32LittleEndian(bytes.AsSpan(8))==bytes.Length),
            "Invalid private asset, expected a PNG, GLB or PCM WAV of at most 1 MiB: "+name);
    }

    // Exactly one built-in destination, never a path, executable or list of options.
    internal static string? ReadLaunch(JsonObject doc)
    {
        if(!doc.TryGetPropertyValue("launch",out var value)) return null;
        Check(value is JsonValue text && text.TryGetValue<string>(out var launch) && launch=="sea" &&
            doc["runtime"] is JsonObject runtime && runtime["abi"] is JsonValue version &&
            version.TryGetValue<string>(out var abi) && abi=="0.1" && !runtime.ContainsKey("behavior"),
            "The only supported launch value is \"sea\" for a standalone ABI 0.1 mod.");
        return "sea";
    }

    internal static string[] ReadAssets(JsonObject doc)
    {
        if(!doc.ContainsKey("assets")) return [];
        var map=doc["assets"] as JsonObject ?? throw new InvalidDataException("Expected an assets object.");
        bool intro = map["loading"]?.GetValue<string>() == "m2v";
        Check(!intro || ReadLaunch(doc) == "sea","A loading movie requires a sea launch.");
        Check(map.Count >= 1 && map.Count <= MaxPrivateAssets + (intro ? 1 : 0),$"Declare one to {MaxPrivateAssets} assets plus an optional loading movie.");
        var assets=new List<string>();
        foreach(var (key,value) in map) {
            string? type=value?.GetValue<string>();
            var assetPath="files/assets/mod/"+key+"."+type;
            Check((type is "glb" or "png" or "wav" || assetPath == LoadingMovie) && AssetName(assetPath),"Invalid asset name or type.");
            assets.Add(assetPath);
        }
        return assets.ToArray();
    }

    internal static Info Parse(byte[] bytes)
    {
        JsonObject doc=Object(bytes);
        string Field(string key) => doc[key]?.GetValue<string>() ?? throw new InvalidDataException("Missing "+key);
        Check(Field("format")=="safehouse-mod" && doc["format_version"]?.GetValue<int>()==3 &&
              Field("game")=="sly3","Expected a Sly 3 v3 guest package.");
        var dependencies=ReadDependencies(doc);
        doc.Remove("dependencies");
        var assets=ReadAssets(doc);
        doc.Remove("assets");
        var launch=ReadLaunch(doc);
        doc.Remove("launch");
        bool hasSettings=doc.ContainsKey("settings");
        if(hasSettings) {
            ValidateSettings(doc["settings"]);
            doc.Remove("settings");
        }
        string id=Field("id"),version=Field("version"),name=Field("name");
        CheckId(id);
        Check(!string.IsNullOrWhiteSpace(name) && !name.Any(char.IsControl) &&
            !Field("author").Any(char.IsControl) && !Field("description").Contains('\0'),"Invalid mod details.");
        Check(ValidVersion(version),"Expected version major.minor.patch.");
        var regions=ReadRegions(doc);
        var runtime=doc["runtime"]?.AsObject() ?? throw new InvalidDataException("Missing guest runtime.");
        string? kind=runtime["behavior"]?.GetValue<string>();
        bool extended=runtime["abi"]?.ToString()=="behavior.2";
        var projectKind=kind switch { "ability"=>"jetpack", "vehicle"=>"coupe", _=>kind };
        Check((projectKind is null or "jetpack" or "coupe") && JsonNode.DeepEquals(runtime,GuestBehavior.Runtime(projectKind,id,extended)),
            "Unsupported guest runtime or behavior key.");
        var levels=GuestLevelParts.Parse(doc,regions);
        var atmospheres=GuestAtmosphere.Parse(doc,regions);
        doc.Remove("atmospheres");
        var permissions=ReadPermissions(doc,kind,dependencies,levels.Length!=0);
        Check(atmospheres.Length==0 || kind==null && permissions.Contains("world.read") && permissions.Contains("level.write")
              && permissions.Length <= 39 + (levels.Length==0 ? 0 : 1), "Atmospheres require world.read and level.write on a standalone ABI 0.1 mod.");
        Check(assets.Length==0 || permissions.Contains("assets.read"),"Declaring assets requires assets.read.");
        Check(doc.Count==(levels.Length==0?11:12),"Unexpected manifest fields.");
        return new Info(id,name,version,"",runtime["abi"]!.GetValue<string>(),permissions,regions,false,false,projectKind??"hud",Field("author"))
            { Dependencies=dependencies,LevelParts=levels,Atmospheres=atmospheres,HasSettings=hasSettings,Assets=assets,Launch=launch,ManifestBytes=bytes.Length };
    }

    internal const string PanelPermission = "hud.panel";
    internal static bool SupportsPanel(JsonObject doc) =>
        doc["runtime"]?["abi"]?.GetValue<string>() == "behavior.2" &&
        doc["runtime"]?["behavior"]?.GetValue<string>() is "ability" or "vehicle";

    internal const string MenuPermission = "ui.menu";
    internal static bool SupportsMenu(JsonObject doc) =>
        doc["runtime"]?["abi"]?.GetValue<string>() == "behavior.2" &&
        doc["runtime"]?["behavior"]?.GetValue<string>() == "vehicle";

    internal const string GadgetReadPermission = "gadget.read";
    internal static readonly string[] CommandPermissions = [
        "equipment.write", "physics.read", "navigation.read", "input.read", "localization.read",
        "events.subscribe", "save.read", "save.write", "vehicle.read", "vehicle.write", "assets.read", "assets.write",
        "entity.write", "player.write", "physics.write", "render.read", "render.write",
        "level.write", "mesh.write", "terrain.write", "animation.read",
        "animation.write", "render.material.read", "render.material.write", "effects.write",
        "interaction.write", "gameplay.write", "ai.write", "mission.write",
        "audio.write", "dialogue.write", "cinematic.write"
    ];
    internal const string CameraReadPermission = "camera.read";
    internal const string CameraWritePermission = "camera.write";
    internal const string UiDrawPermission = "ui.draw";
    internal const string UiInputPermission = "ui.input";
    internal static bool SupportsUi(JsonObject doc) =>
        doc["runtime"]?["abi"]?.GetValue<string>() == "0.1" && doc["runtime"]?["behavior"] == null;
    private const string ServicePrefix="services.call.";

    internal static string[] ReadPermissions(JsonObject doc) =>
        ReadPermissions(doc,doc["runtime"]?["behavior"]?.GetValue<string>(),ReadDependencies(doc));

    private static string[] ReadPermissions(JsonObject doc,string? kind,Dependency[] dependencies,bool hasLevels=false)
    {
        var permissions=doc["permissions"]?.Deserialize<string[]>() ?? [];
        Check((kind is null or "jetpack" or "coupe" or "ability" or "vehicle") && permissions.Length>=2 && permissions[0]=="runtime.basic" &&
            permissions[1]==(kind==null?"hud.write":"behavior."+kind),"Unsupported guest permissions.");
        if(hasLevels) Check(permissions[^1]==GuestLevelParts.Permission,"Level changes require level.patch as the last permission.");
        int index=2;
        if(kind==null) {
            if(permissions.ElementAtOrDefault(index)=="world.read") ++index;
            if(permissions.ElementAtOrDefault(index)=="player.read") ++index;
            if(permissions.ElementAtOrDefault(index)=="entity.read") ++index;
            if(permissions.ElementAtOrDefault(index)==GadgetReadPermission) ++index;
        }
        if(permissions.ElementAtOrDefault(index)==PanelPermission && SupportsPanel(doc)) ++index;
        if(permissions.ElementAtOrDefault(index)==MenuPermission && SupportsMenu(doc)) ++index;
        if(permissions.ElementAtOrDefault(index)==CameraReadPermission) ++index;
        if(permissions.ElementAtOrDefault(index)==CameraWritePermission) ++index;
        if(permissions.ElementAtOrDefault(index)==UiDrawPermission && SupportsUi(doc)) {
            ++index;
            if(permissions.ElementAtOrDefault(index)==UiInputPermission) ++index;
        }
        var commands=new HashSet<string>(StringComparer.Ordinal);
        while(index<permissions.Length && CommandPermissions.Contains(permissions[index])) {
            var name=permissions[index++];
            Check(commands.Add(name),"Duplicate permission "+name);
            if(name=="equipment.write")
                Check(SupportsPanel(doc) && kind=="ability","equipment.write requires a behavior.2 ability.");
            if(name is "vehicle.read" or "vehicle.write")
                Check(SupportsMenu(doc),"Vehicle access requires a behavior.2 vehicle.");
        }
        if (commands.Overlaps(["entity.write", "player.write", "physics.write"]))
            Check(kind == null && permissions.Contains("player.read") && permissions.Contains("entity.read"),
                  "Moving an actor requires a standalone mod with player.read and entity.read.");
        Check(!commands.Contains("assets.write") || commands.Contains("assets.read"),"assets.write requires assets.read.");
        if(permissions.ElementAtOrDefault(index)=="services.provide") ++index;
        var targets=dependencies.Select(x=>ServicePrefix+x.Id).ToHashSet(StringComparer.Ordinal);
        for(;index<permissions.Length-(hasLevels?1:0);index++) {
            if(permissions[index]==GadgetReadPermission)
                throw new InvalidDataException("Use gadget.read once in a standalone ABI 0.1 mod, after any world, player and entity access and before camera, UI and services.");
            if(permissions[index] is CameraReadPermission or CameraWritePermission)
                throw new InvalidDataException("Use each camera permission once after HUD or behavior options and before ui.draw and services. If using both, put camera.read before camera.write.");
            if(permissions[index] is UiDrawPermission or UiInputPermission)
                throw new InvalidDataException(SupportsUi(doc)
                    ? "Use ui.draw once after optional camera permissions and before services. Optional ui.input must immediately follow ui.draw."
                    : "ui.draw and ui.input require a standalone ABI 0.1 HUD mod.");
            if(permissions[index]==MenuPermission)
                throw new InvalidDataException("Use ui.menu once after behavior.vehicle and optional hud.panel, before services in a behavior.2 mod.");
            if(permissions[index]==PanelPermission)
                throw new InvalidDataException("Use hud.panel once directly after behavior.ability or behavior.vehicle in a behavior.2 mod.");
            if(permissions[index] is "world.read" or "player.read" or "entity.read")
                throw new InvalidDataException(kind==null
                    ? "Use each optional read once after hud.write, in order (world.read, player.read, entity.read, gadget.read), before camera, UI and services."
                    : "Optional world, player and entity access requires a standalone ABI 0.1 mod.");
            Check(targets.Remove(permissions[index]),"Expected a unique services.call.<id> for a direct dependency. Check permission order.");
        }
        return permissions;
    }

    private static string[] Names(Info info) =>
        ["mod.json",GuestBuild.Module,..GuestBehavior.Assets(info.Kind=="hud"?null:info.Kind,info.Id,info.Abi=="behavior.2"),
            ..info.Assets,..info.LevelParts.Select(part=>part.ArchivePath),..info.Atmospheres.Select(entry=>entry.ArchivePath)];

    private static string ContentDigest(Dictionary<string,byte[]> files)
    {
        using var hash=IncrementalHash.CreateHash(HashAlgorithmName.SHA256);
        foreach(var name in files.Keys.Order(StringComparer.Ordinal)) {
            hash.AppendData(Encoding.UTF8.GetBytes(name+"\0"));
            hash.AppendData(SHA256.HashData(files[name]));
        }
        return Convert.ToHexString(hash.GetHashAndReset());
    }

    private static Image Validate(Info info,Dictionary<string,byte[]> files)
    {
        GuestLevelParts.CheckPayload(info.LevelParts,files);
        foreach(var profile in info.Atmospheres)
            GuestAtmosphere.Check(files[profile.ArchivePath],profile.Record,profile.ArchivePath);
        foreach(var name in Names(info).Order(StringComparer.Ordinal)) {
            var bytes=files[name];
            if(name.StartsWith("files/",StringComparison.Ordinal)) {
                if(info.Assets.Contains(name)) CheckAsset(name,bytes);
                else if(GuestLevelParts.IsLevelFile(name) || GuestAtmosphere.IsProfile(name)) continue;
                else if(name.EndsWith(".json",StringComparison.Ordinal)) {
                    var data=Object(bytes,32);
                    if(info.Kind=="jetpack" && info.Abi=="behavior.2" && name.EndsWith("/ability.json",StringComparison.Ordinal))
                        GuestBehavior.CheckMenuIcons(data);
                    if(info.Kind=="coupe") GuestBehavior.CheckVehicleExit(data);
                    if (info.Kind=="coupe" && data.ContainsKey("object"))
                    {
                        // Free Test World objects have no garage entry. Match the native
                        // loader exactly, including the owner, mode and fixed local path.
                        Check(bytes.Length <= 4096 && info.Abi=="behavior.2" &&
                            data.Count==3 && data["schemaVersion"]?.GetValue<int>()==1 &&
                            data["vehicles"] is JsonArray { Count:0 } &&
                            data["object"] is JsonObject { Count:3 } obj &&
                            obj["id"]?.GetValue<string>()==info.Id &&
                            obj["mode"]?.GetValue<string>() is "air" or "water" &&
                            obj["model"]?.GetValue<string>()=="assets/models/vehicles/body.glb",
                            "Invalid Test World object definition.");
                        info=info with { ObjectMode=data["object"]!["mode"]!.GetValue<string>() };
                    }
                    else if(info.Kind=="coupe") Check(data["vehicles"] is JsonArray { Count:1 } cars &&
                        cars[0]?["id"]?.GetValue<string>()==info.Id &&
                        cars[0]?["model"]?.GetValue<string>()==(info.Abi=="behavior.2"?"assets/models/vehicles/body.glb":"assets/models/vehicles/rc-custom.glb"),
                        "Unexpected vehicle id or model.");
                } else if(name.EndsWith(".glb",StringComparison.Ordinal)) {
                    Check(bytes.Length>=20 && bytes.AsSpan().StartsWith("glTF"u8) &&
                        BinaryPrimitives.ReadUInt32LittleEndian(bytes.AsSpan(4))==2 &&
                        BinaryPrimitives.ReadUInt32LittleEndian(bytes.AsSpan(8))==bytes.Length,"Invalid GLB model.");
                } else Check(bytes.Length>=44 && bytes.AsSpan().StartsWith("RIFF"u8) &&
                    BinaryPrimitives.ReadUInt32LittleEndian(bytes.AsSpan(4))==bytes.Length-8 &&
                    bytes.AsSpan(8,4).SequenceEqual("WAVE"u8),"Invalid WAV audio.");
            }
        }
        if (files.TryGetValue(GuestVehicleLink.Body, out var glb) &&
            GuestVehicleLink.Read(glb,info.Regions,info.ObjectMode ?? "ground") is { } link)
        {
            Check(info.Kind=="coupe" && info.Abi=="behavior.2" && info.LevelParts.Length==0 &&
                info.Dependencies.Length==0, "Test a linked vehicle on its own.");
            info=info with { ObjectMode=link.Mode, LocalVehicleWorld=link.World };
        }
        using var tools=new GuestToolchain(validatorOnly:true);
        using var timeout=new CancellationTokenSource(TimeSpan.FromSeconds(10));
        GuestBuild.Run(tools.Validator,GuestWorkspace.Kit,GuestBuild.ValidatorFlags(info),timeout.Token,files[GuestBuild.Module])
            .GetAwaiter().GetResult();
        GuestModuleReport.CheckShaderPipeline(files[GuestBuild.Module], info);
        // Mirror native discovery. Even a shutdown-only text import needs
        // the singleton HUD slot. A manifest permission alone proves nothing.
        if(info.UiDraw) {
            var imports=GuestModuleReport.Read(files[GuestBuild.Module]).Imports;
            info=info with { IndependentUi=imports.Any(i=>i.Name=="sly_ui_submit") &&
                !imports.Any(i=>i.Name=="sly_hud_set_message") };
        }
        return new Image(info with { Digest=ContentDigest(files) },files);
    }

    // The SDK emits a small, single-disk ZIP with no extra fields, descriptors or comments.
    // Bound the central directory before opening ZipArchive. Cross-check local names and
    // sizes so another reader cannot interpret the same bytes as a different package.
    private static void CheckZip(byte[] data)
    {
        int U16(int n) => BinaryPrimitives.ReadUInt16LittleEndian(data.AsSpan(n));
        uint U32(int n) => BinaryPrimitives.ReadUInt32LittleEndian(data.AsSpan(n));
        const string invalid="Invalid or unsupported guest ZIP structure.";
        int end=data.Length-22;
        Check(end>=0 && U32(end)==0x06054b50 && U32(end+4)==0 && U16(end+20)==0,invalid);
        int count=U16(end+10),central=checked((int)U32(end+16)),local=0;
        // Manifest, module, up to five behavior files, optional cover and declared payload.
        Check(count>=2 && count<=9+MaxPrivateAssets+GuestLevelParts.MaxCount+GuestAtmosphere.MaxCount && count==U16(end+8) && central<=end && U32(end+12)==end-central,invalid);
        int offset=central;
        for(int i=0;i<count;i++) {
            Check(offset<=end-46 && U32(offset)==0x02014b50 && local<=central-30 && U32(local)==0x04034b50,invalid);
            int length=U16(offset+28);
            Check(length is >0 and <=256 && length<=end-offset-46 && length<=central-local-30 &&
                U16(offset+8) is 0 or 2048 && U16(offset+10) is 0 or 8 &&
                U32(offset+30)==0 && U16(offset+34)==0 && U32(offset+42)==local && U16(local+28)==0 &&
                data.AsSpan(offset+8,22).SequenceEqual(data.AsSpan(local+6,22)) &&
                data.AsSpan(offset+46,length).SequenceEqual(data.AsSpan(local+30,length)),invalid);
            Check(U16(offset+40)>>12 is 0 or 8 && (U16(offset+38)&(int)(FileAttributes.Directory|FileAttributes.ReparsePoint))==0,
                "Invalid ZIP file type.");
            offset+=46+length;
            local=checked(local+30+length+(int)U32(local+18));
        }
        Check(local==central && offset==end,invalid);
    }

    private static readonly uint[] ZipCrcTable = Enumerable.Range(0,256).Select(index => {
        uint crc=(uint)index;
        for(int bit=0;bit<8;bit++) crc=(crc>>1)^((crc&1)!=0?0xedb88320u:0);
        return crc;
    }).ToArray();

    private static Image Archive(string package, string? expectedArchiveHash=null)
    {
        Check(Path.GetExtension(package).Equals(".sly3mod",StringComparison.OrdinalIgnoreCase),"Choose a .sly3mod package.");
        var data=ReadFile(LocalPath(package),LevelPackageBytes);
        if(expectedArchiveHash!=null) Check(Convert.ToHexString(SHA256.HashData(data))==expectedArchiveHash,
            "The package has changed since the build. Rebuild before reviewing.");
        CheckZip(data);
        using var zip=new ZipArchive(new MemoryStream(data,false),ZipArchiveMode.Read,false,new UTF8Encoding(false,true));
        var info=Parse(GuestBehavior.Read(zip,"mod.json",Limit("mod.json")));
        Check(info.LevelParts.Length!=0 || data.Length<=OrdinaryPackageBytes, "A package without level changes exceeds 16 MiB.");
        var names=Names(info);
        var allowed=names.ToHashSet(StringComparer.Ordinal);
        if(zip.GetEntry(CoverEntry)!=null) allowed.Add(CoverEntry);
        Check(zip.Entries.Count==allowed.Count && zip.Entries.All(e=>allowed.Remove(e.FullName)),
            "Missing, duplicate or unexpected guest package entries.");
        var files=new Dictionary<string,byte[]>(StringComparer.Ordinal);
        int budget=GuestLevelParts.MaxTotalBytes;
        foreach(var part in info.LevelParts) {
            var entry=zip.GetEntry(part.ArchivePath)!; // verified above, including both editions
            GuestLevelParts.CheckLength(entry.FullName,entry.Length,budget);
            budget-=checked((int)entry.Length);
        }
        int remaining=GuestLevelParts.MaxTotalBytes, privateRemaining=MaxPrivateBytes;
        foreach(var entry in zip.Entries) {
            var body=GuestBehavior.Read(zip,entry.FullName,Limit(entry.FullName,remaining,privateRemaining));
            if(GuestLevelParts.IsLevelFile(entry.FullName)) remaining-=body.Length;
            if(AssetName(entry.FullName)) privateRemaining-=body.Length;
            uint crc=uint.MaxValue;
            foreach(byte b in body) crc=(crc>>8)^ZipCrcTable[(crc^b)&255];
            Check(~crc==entry.Crc32,"Corrupt ZIP entry "+entry.FullName);
            files.Add(entry.FullName,body);
        }
        if(files.Remove(CoverEntry,out var cover)) Check(IsCover(cover),"Invalid PNG cover.");
        return Validate(info with { HasCover=cover!=null },files) with { Cover=cover };
    }

    // Resolve only the copy staged after consent. Never resolve a path supplied by a mod.
    internal static GuestVehicleLink StagedVehicle(string staging, string id, string region, string digest)
    {
        CheckId(id);
        var root=Root(staging);
        var image=Folder(Child(root,"Packages",id),id);
        var info=image.Details;
        Check(info.Digest==digest && info.LocalVehicleWorld!=null && info.Regions.SequenceEqual([region]) &&
            Granted(root,info), "Missing or changed permission for this local vehicle.");
        return GuestVehicleLink.Read(image.Files[GuestVehicleLink.Body],info.Regions,info.ObjectMode!) ??
            throw new InvalidDataException("Missing local model reference.");
    }

    // A playable package contains compiled code. Editing a known example
    // starts from the SDK sources, never from a binary or arbitrary ZIP paths.
    internal static (Info Details, byte[][] Assets, byte[]? Cover) ReadBehaviorSample(string package, string kind, string id)
    {
        var image = Archive(package);
        var info = image.Details;
        Check(info.Id == id && info.Kind == kind && info.Abi is "behavior.1" or "behavior.2" &&
            info.ObjectMode == null && !info.HasServices && info.Dependencies.Length == 0 &&
            info.LevelParts.Length == 0 && !info.HasSettings && info.Assets.Length == 0,
            "Select the matching standalone Jetpack or Canal Coupe sample. Use the mod library to install other packages.");
        var paths = GuestBehavior.Assets(kind, id, info.Abi == "behavior.2");
        return (info, paths.Select(path => image.Files[path]).ToArray(), image.Cover);
    }

    internal static Info Inspect(string package) => Archive(package).Details;
    internal static Info InspectBuild(GuestBuild.Result result) => Archive(result.Package,result.Sha256).Details;
}
