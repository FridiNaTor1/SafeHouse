#pragma once
#include "host.h"
#include "command_rights.h"
#include "level_parts.h"
#include "../../platform/sha256.h"
#include "../../platform/mod_config.h"
#include <algorithm>
#include <cstdio>
#include <map>
#include <set>
#include <string_view>

namespace slyforge::library {

inline bool validId(const std::string& id) {
    constexpr std::string_view chars = "abcdefghijklmnopqrstuvwxyz0123456789";
    if (id.empty() || id.size() > 64 || chars.find(id.front()) == chars.npos ||
        id.back() == '.' || id.ends_with(".disabled") ||
        id.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789_.-") != id.npos) return false;
    const auto base = id.substr(0, id.find('.'));
    return !(base=="aux" || base=="con" || base=="prn" || base=="nul" ||
        (base.size()==4 && (base.starts_with("com") || base.starts_with("lpt")) &&
         base.back()>='0' && base.back()<='9'));
}

inline bool validVersion(std::string_view value) {
    if (value.size()>64) return false;
    for (int i=0; i<3; ++i) {
        auto dot = value.find('.');
        auto num = value.substr(0,dot);
        if (num.empty() || num.find_first_not_of("0123456789") != num.npos ||
            (num.size()>1 && num.front()=='0')) return false;
        if (dot == value.npos) return i==2;
        value.remove_prefix(dot+1);
    }
    return false;
}

// Strict decimal triples can be larger than any native integer. With no
// leading zeroes, compare the number of digits first, then the digits.
inline bool matches(std::string_view have, std::string_view spec) {
    if (spec.empty()) return true;
    if (!spec.starts_with(">=")) return have == (spec.starts_with('=') ? spec.substr(1) : spec);
    spec.remove_prefix(2);
    for (int i=0; i<3; ++i) {
        auto a=have.substr(0,have.find('.'));
        auto b=spec.substr(0,spec.find('.'));
        if (a.size()!=b.size()) return a.size()>b.size();
        if (a!=b) return a>b;
        if (i==2) break;
        have.remove_prefix(a.size()+1);
        spec.remove_prefix(b.size()+1);
    }
    return true;
}

inline void parseRequirements(Package& pkg, const Json& list) {
    auto check=preflight::Reader::require;
    check(list.is_array() && list.size()<=16,"invalid dependency count");
    std::set<std::string> seen;
    for (const auto& entry : list) {
        check(entry.is_object() && entry.contains("id") && entry.size()==(entry.contains("version")?2:1),
              "invalid dependency fields");
        auto id=entry.at("id").get<std::string>();
        check(validId(id) && id!=pkg.id && seen.insert(id).second,"invalid or duplicate dependency id");
        auto spec=entry.value("version",std::string{});
        auto version=std::string_view(spec);
        if (version.starts_with(">=")) version.remove_prefix(2);
        else if (version.starts_with('=')) version.remove_prefix(1);
        check(spec.empty() || validVersion(version),"invalid dependency version");
        pkg.dependencies.push_back({id,spec});
    }
}

// Input is verified, same-region and in ordinal ID order. Keep the tie-break
// deterministic after every admission. A rejected node never satisfies an edge.
inline std::vector<Package> resolve(std::vector<Package> candidates) {
    std::vector<Package> ordered;
    // Keep an ordered ready queue. Re-scanning the full list after each
    // grant makes the cost of a long chain grow with the square of its size.
    const size_t count = candidates.size();
    std::map<std::string_view, size_t> byId;
    for (size_t i = 0; i < count; ++i) byId.emplace(candidates[i].id, i);
    std::vector<std::vector<size_t>> waiting(count);
    std::vector<size_t> needed(count);
    std::vector<bool> rejected(count);
    std::set<size_t> ready;
    for (size_t i = 0; i < count; ++i) {
        const auto& pkg = candidates[i];
        for (const auto& dep : pkg.dependencies) {
            auto it = byId.find(dep.id);
            const auto* provider = it == byId.end() ? nullptr : &candidates[it->second];
            if (!provider || !matches(provider->version, dep.version) || (dep.calls && !provider->provides)) {
                std::fprintf(stderr,"sly-runtime: skipped %s: requires %s %s (available: %s)\n",
                    pkg.id.c_str(), dep.id.c_str(), dep.version.c_str(),
                    provider ? provider->version.c_str() : "none");
                rejected[i] = true;
                break;
            }
            waiting[it->second].push_back(i);
            ++needed[i];
        }
        if (!rejected[i] && !needed[i]) ready.insert(i);
    }
    byId.clear(); // IDs move into ordered below.
    ordered.reserve(count);
    while (!ready.empty()) {
        const auto i = *ready.begin();
        ready.erase(ready.begin());
        ordered.push_back(std::move(candidates[i]));
        for (size_t j : waiting[i])
            if (!--needed[j] && !rejected[j]) ready.insert(j);
    }
    for (size_t i = 0; i < count; ++i)
        if (needed[i] && !rejected[i])
            std::fprintf(stderr,"sly-runtime: skipped %s: missing dependency or cycle\n", candidates[i].id.c_str());
    return ordered;
}

inline void hashEntry(cane::Sha256& hash, const std::string& name, const std::vector<uint8_t>& data) {
    hash.update(name.c_str(),name.size()+1);
    const auto hex = cane::sha256Hex(data.data(), data.size());
    const auto nibble = [](char c){ return c>='a' ? c-'a'+10 : c-'0'; };
    uint8_t raw[32];
    for (size_t i=0; i<32; ++i) raw[i] = uint8_t(nibble(hex[2*i])*16+nibble(hex[2*i+1]));
    hash.update(raw,sizeof raw);
}

// Enumerate only directories implied by the manifest. Never descend into an
// unlisted tree. Compare the on-disk spellings even on case-insensitive hosts.
inline void checkLayout(const fs::path& dir, const std::set<std::string>& expected) {
    auto check = preflight::Reader::require;
    std::set<std::string> folders{""};
    for (const auto& file : expected)
        for (auto pos = file.find('/'); pos != file.npos; pos = file.find('/',pos+1))
            folders.insert(file.substr(0,pos));
    std::set<std::string> seen;
    for (const auto& folder : folders) {
        const auto parent = folder.empty() ? dir : dir / folder;
        SafeGuestPath(parent);
        for (const auto& entry : fs::directory_iterator(parent)) {
            const auto name = entry.path().lexically_relative(dir).generic_string();
            SafeGuestPath(entry.path());
            check(seen.insert(name).second &&
                  (entry.is_directory() ? folders.contains(name) : expected.contains(name)), "unexpected package entry");
        }
    }
    check(seen.size() == folders.size()-1 + expected.size(), "missing guest file");
}

// What the player reviews before a grant: the facts of the package exactly as the game would check and run it.
struct Contents {
    Package package;
    Json manifest;   // without its optional parts (assets, settings, dependencies, level parts)
    cane::mods::config::Config settings;
    size_t manifestBytes{};
    std::vector<std::string> regions;

    // The module and its files are the same bytes on every disc; only replaced level parts belong to one edition. So
    // a mod made for both Europe and the USA also runs on the other editions. One made for a single edition may know
    // that edition's object ids (the API reports the ids of the inserted disc) and runs only there.
    bool runsOn(std::string_view region) const {
        const auto lists = [&](std::string_view r) { return std::find(regions.begin(), regions.end(), r) != regions.end(); };
        return lists(region) || (package.levelParts.empty() && lists("Europe") && lists("USA"));
    }
};

// Verify the exact bytes of a package folder and retain the validated code in memory. Null for the region: any.
// The package is empty (no id) if it is not for the region.
inline Contents readContents(const fs::path& dir, const std::string& id, const char* region) {
    auto check = preflight::Reader::require;
    check(validId(id),"invalid package id");
    Contents contents;
    Package& pkg = contents.package;
    pkg.id=id;
    pkg.kind="hud";
    std::string error;
    std::vector<uint8_t> manifest;
    check(ReadStagedGuest(dir,pkg.module,error,&pkg.kind,&pkg.key,&pkg.worldRead,&manifest,
                          &pkg.extended,&pkg.panel,&pkg.menu,&pkg.independentUi),"invalid v3 package or module");
    contents.manifestBytes = manifest.size();
    auto& doc=contents.manifest=GuestJson(manifest);
    // Local IDs are never guest-supplied paths. Keep these out of the game
    // overlay so two mods can declare the same private filename.
    std::set<std::string> privateAssets;
    if (doc.contains("assets")) {
        const auto& assets=doc.at("assets");
        check(assets.is_object() && !assets.empty() && assets.size()<=3,"invalid asset declarations");
        for (const auto& [key,ext] : assets.items()) {
            const bool device=key=="con" || key=="nul" || key=="prn" || key=="aux" ||
                (key.size()==4 && (key.starts_with("lpt") || key.starts_with("com")) &&
                 key.back()>='0' && key.back()<='9');
            check(!device && !key.empty() && key.size()<=48 && key!="body" && key!="attachment" &&
                key.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789_-")==std::string::npos &&
                (ext=="glb" || ext=="png" || ext=="wav"), "invalid asset id or type");
            privateAssets.insert("files/assets/mod/"+key+"."+ext.get<std::string>());
        }
        doc.erase("assets");
    }
    auto& declared = contents.settings;
    if (doc.contains("settings")) {
        cane::mods::config::customFields(declared,doc.at("settings"));
        doc.erase("settings");
    }
    if (doc.contains("dependencies")) parseRequirements(pkg,doc.at("dependencies"));
    doc.erase("dependencies");
    if (doc.contains("levelParts")) {
        parseLevelParts(pkg,doc.at("levelParts"));
        doc.erase("levelParts");
    }
    for (const auto& value : doc.at("permissions")) {
        const auto& permission=value.get_ref<const std::string&>();
        if (permission=="player.read") pkg.playerRead=true;
        pkg.commandRights |= commands::right(permission);
        if (permission=="entity.read") pkg.entityRead=true;
        if (permission=="gadget.read") pkg.gadgetRead=true;
        if (permission=="camera.read") pkg.cameraRead=true;
        if (permission=="camera.write") pkg.cameraWrite=true;
        if (permission=="ui.draw") pkg.uiDraw=true;
        if (permission=="ui.input") pkg.uiInput=true;
        if (permission=="services.provide") pkg.provides=true;
        constexpr std::string_view prefix="services.call.";
        if (!permission.starts_with(prefix)) continue;
        const auto target=permission.substr(prefix.size());
        auto it=std::find_if(pkg.dependencies.begin(),pkg.dependencies.end(),
            [&](const Requirement& dep) { return dep.id==target; });
        check(it!=pkg.dependencies.end() && !it->calls,"invalid or duplicate service target");
        it->calls=true;
    }
    pkg.version=doc.at("version").get<std::string>();
    check(doc.size()==11 && doc.at("id")==id && doc.at("name").is_string() && !doc.at("name").get<std::string>().empty()
          && doc.at("author").is_string() && doc.at("description").is_string()
          && validVersion(pkg.version) && doc.at("permissions").at(0)=="runtime.basic",
          "invalid installed manifest");
    const auto control=[](unsigned char ch){ return ch<32 || ch==127; };
    const auto& title=doc.at("name").get_ref<const std::string&>();
    const auto& author=doc.at("author").get_ref<const std::string&>();
    check(title.find_first_not_of(' ')!=title.npos && !std::any_of(title.begin(),title.end(),control)
          && !std::any_of(author.begin(),author.end(),control)
          && doc.at("description").get_ref<const std::string&>().find('\0')==std::string::npos,"invalid metadata");
    const auto& regions=doc.at("regions");
    check(regions.is_array() && regions.size()>=1 && regions.size()<=(pkg.levelParts.empty()?3u:1u), "invalid regions");
    std::set<std::string> editions;
    for (auto& r : regions) check((r=="Europe" || r=="USA" || r=="Korea") && editions.insert(r.get<std::string>()).second,
                                  "unknown or repeated region");
    contents.regions.assign(editions.begin(), editions.end());
    if (region && !contents.runsOn(region)) {
        contents.package = {};
        return contents;
    }

    std::set<std::string> expected{"mod.json","binaries/main.wasm"};
    expected.insert(privateAssets.begin(),privateAssets.end());
    if (pkg.kind=="ability") {
        std::string prefix="files/Gadgets/Definitions/"+id+"/";
        if (pkg.extended) {
            for (auto* suffix : {"ability.json","Models/attachment.glb","Audio/start.wav","Audio/stop.wav","Audio/limit.wav"})
                expected.insert(prefix+suffix);
        } else for (auto* suffix : {"jetpack.json","Models/jetpack.glb","Audio/jetpack-start.wav",
                             "Audio/jetpack-stop.wav","Audio/jetpack-overheat.wav"}) expected.insert(prefix+suffix);
    } else if (pkg.kind=="vehicle") {
        expected.insert("files/vehicles.json");
        expected.insert(pkg.extended ? "files/assets/models/vehicles/body.glb" : "files/assets/models/vehicles/rc-custom.glb");
    }
    for (const auto& part : pkg.levelParts) expected.insert("files/" + part.path);
    checkLayout(dir, expected);
    size_t levelBytes = 0;
    auto level = pkg.levelParts.begin();
    cane::Sha256 hash, contract;
    hashEntry(contract,"mod.json",manifest);
    const bool privateReload = !privateAssets.empty() && pkg.levelParts.empty() &&
        !pkg.provides && pkg.dependencies.empty() && (pkg.commandRights & commands::AssetsRead);
    cane::Sha256 privateContract;
    if (privateReload) hashEntry(privateContract, "mod.json", manifest);
    for (const auto& name : expected) {
        if (name=="mod.json") hashEntry(hash,name,manifest);
        else if (name=="binaries/main.wasm") hashEntry(hash,name,pkg.module);
        else {
            const auto path=dir/name;
            SafeGuestPath(path);
#ifdef _WIN32
            // Legacy asset consumers re-open paths during streaming.
            HANDLE lock=CreateFileW(path.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,
                                    FILE_FLAG_OPEN_REPARSE_POINT,nullptr);
            check(lock!=INVALID_HANDLE_VALUE,"asset busy");
            pkg.locks.emplace_back(lock,CloseHandle);
#endif
            const bool isLevel = name.starts_with("files/Worlds/");
            if (isLevel) check(level != pkg.levelParts.end() && level->path == name.substr(6), "unexpected level part");
            const auto limit = isLevel ? levelReadLimit(pkg,*level) : size_t(1024*1024);
            auto bytes=ReadGuestFile(path,isLevel ? std::min(limit,levelTotalLimit-levelBytes) : limit);
            hashEntry(hash,name,bytes);
            hashEntry(contract,name,bytes);
            const bool local = privateAssets.contains(name);
            if (privateReload) {
                // Manifest locks each private name and type. Everything else,
                // including a vehicle body and attachment, keeps its exact hash.
                if (local) hashEntry(privateContract, name, {});
                else hashEntry(privateContract, name, bytes);
            }
            if (local) {
                pkg.assetFiles.emplace_back(name.substr(sizeof("files/assets/mod/")-1),std::move(bytes));
                continue;
            }
            if ((pkg.commandRights & commands::AssetsRead) && pkg.extended && name.ends_with(".glb"))
                pkg.assetFiles.emplace_back(pkg.kind=="vehicle"?"body":"attachment",std::move(bytes));
            pkg.files.push_back(name.substr(6));
            if (isLevel) {
                if (level->group == -1) placement::tableOffset(bytes);
                else checkLevelBytes(bytes,limit);
                levelBytes += bytes.size();
                level->bytes = std::move(bytes);
                ++level;
            }
        }
    }
    // Code reload and replay cannot introduce a text writer after discovery.
    // The local approval digest still covers the exact package bytes only.
    if (pkg.independentUi) hashEntry(contract,"ui.canvas-only",{1});
    pkg.contractDigest=contract.hex();
    if (privateReload) {
        if (pkg.independentUi) hashEntry(privateContract, "ui.canvas-only", {1});
        pkg.privateReloadContract = privateContract.hex();
    }
    auto digest=hash.hex();
    for (auto& ch : digest) if (ch>='a' && ch<='f') ch=char(ch-'a'+'A');
    pkg.digest=std::move(digest);
    return contents;
}

inline Json grantFor(const Contents& contents) {
    return {{"id",contents.package.id},{"digest",contents.package.digest},{"permissions",contents.manifest.at("permissions")}};
}

// The grant is a local decision outside the package. Verify it before exposing any overlay path.
inline Package load(const fs::path& root, const std::string& id, const char* region, size_t* metadataBytes = nullptr) {
    auto check = preflight::Reader::require;
    check(validId(id),"invalid grant id");
    const auto dir = root/"Packages"/id;
    const auto grantBytes = ReadGuestFile(root/".slyforge"/"grants"/(id+".json"),4096);
    const auto grant = GuestJson(grantBytes);
    auto contents = readContents(dir, id, region);
    if (metadataBytes) *metadataBytes = grantBytes.size() + contents.manifestBytes;
    auto& pkg = contents.package;
    if (pkg.id.empty()) return {};
    check(grant==grantFor(contents),"grant mismatch, review this package again");
    const auto& declared = contents.settings;
    if (!declared.fields.empty()) {
        cane::mods::config::Config local;
        std::string issue;
        // A broken profile must not prevent a verified mod from starting.
        const bool ok=cane::mods::config::load(root,dir,id,local,issue);
        for (const auto& field:declared.fields) {
            double value=field.defaultValue;
            if(ok) for (const auto& setting:local.fields)
                if (setting.custom && setting.key==field.key && setting.kind==field.kind &&
                    cane::mods::config::validValue(field,setting.value)) value=setting.value;
            pkg.settings.emplace_back(field.key,value);
        }
    }
    if (pkg.commandRights & (commands::SaveRead | commands::SaveWrite))
        pkg.userStorage = root/".slyforge"/"progress"/id;
    return std::move(pkg);
}

inline std::vector<Package> discover(const fs::path& root,const char* region,const LevelSource& source = {}) {
    std::vector<Package> result;
    try {
        auto grants=root/".slyforge"/"grants";
        if (!fs::exists(grants)) return {};
        SafeGuestPath(grants);
        std::set<std::string> ids;
        // Bound memory by actual input bytes. A folder full of unrelated
        // files cannot hide approved packages and does not create guest slots.
        constexpr size_t metadataLimit = 16 * 1024 * 1024;
        constexpr size_t payloadLimit = 512 * 1024 * 1024;
        size_t idBytes = 0, metadata = 0, payload = 0;
        for (const auto& entry : fs::directory_iterator(grants)) {
            if (entry.path().extension() != ".json") continue;
            const auto id = entry.path().stem().string();
            if (!validId(id)) continue;
            idBytes += sizeof(std::string) + id.size();
            preflight::Reader::require(idBytes <= metadataLimit, "guest directory metadata too large");
            ids.insert(id);
        }
        std::set<std::string> kinds;
        for (const auto& id : ids) {
            try {
                size_t bytes = 0;
                auto pkg = load(root, id, region, &bytes);
                if (pkg.id.empty()) continue;
                size_t retained = pkg.module.size();
                for (const auto& part : pkg.levelParts) retained += part.bytes.size();
                for (const auto& asset : pkg.assetFiles) retained += asset.second.size();
                preflight::Reader::require(bytes <= metadataLimit - metadata, "guest metadata budget exceeded");
                preflight::Reader::require(retained <= payloadLimit - payload, "guest data budget exceeded");
                if (!pkg.levelParts.empty()) checkLevelSource(pkg,region,source);
                // Explicit per-character abilities have their own native definition
                // and scope. Preserve the shared slot for old unscoped packages.
                preflight::Reader::require(pkg.kind == "vehicle" || pkg.independentUi ||
                                           (pkg.kind == "ability" && (pkg.commandRights & commands::EquipmentWrite)) ||
                                           kinds.insert(pkg.kind).second,"guest kind already active");
                result.push_back(std::move(pkg));
                metadata += bytes;
                payload += retained;
            } catch (const char* reason) {
                std::fprintf(stderr,"sly-runtime: rejected %s: %s\n",validId(id)?id.c_str():"grant",reason);
            } catch (const std::exception&) {
                std::fprintf(stderr,"sly-runtime: rejected unreadable guest or grant\n");
            }
        }
    } catch (...) {
        std::fprintf(stderr,"sly-runtime: invalid guest library\n");
        return {};
    }
    return resolve(std::move(result));
}
}
