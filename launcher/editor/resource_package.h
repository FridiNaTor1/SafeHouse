#pragma once
// Data-only packages use the ordinary mod manifest and ZIP reader, but have
// their own closed set of destinations. They can never install a guest module.
#include "mod_archive.h"
#include "resource_png.h"
#include "../../platform/sha256.h"
#include "../../platform/shader_packs.h"
#include "../../platform/pack_optics.h"
#include "../../platform/shader_source.h"

#include <atomic>
#include <charconv>
#include <cstring>
#include <map>
#include <set>
#include <vector>

namespace cane::mods::resource {
namespace fs = std::filesystem;
namespace zip = archive_detail;
namespace packs = slyforge::packs;
using Json = nlohmann::json;
using config::require;

constexpr size_t metadataLimit = 32 * 1024;
constexpr size_t indexLimit = 8 * 1024 * 1024;
constexpr size_t layerLimit = 96 * 1024 * 1024;
constexpr size_t rulesLimit = 4 * 1024 * 1024;
constexpr auto indexName = "SHA256SUMS";

inline Json parse(const std::string& data, bool uniqueKeys=false) {
    std::vector<std::set<std::string>> keys;
    return Json::parse(data, [&](int depth, Json::parse_event_t event, Json& value) {
        require(depth <= 6, "Invalid resource pack metadata.");
        if (uniqueKeys) {
            if (event==Json::parse_event_t::object_start) keys.emplace_back();
            if (event==Json::parse_event_t::key)
                require(!keys.empty() && keys.back().insert(value.get<std::string>()).second,
                        "Duplicate resource pack property.");
            if (event==Json::parse_event_t::object_end) keys.pop_back();
        }
        return true;
    });
}
inline bool validName(const std::string& name) { return packs::valid(name) && zip::safeComponent(name); }
inline bool lowercaseHash(std::string_view s, size_t width = 64) {
    return s.size() == width && s.find_first_not_of("0123456789abcdef") == s.npos;
}
inline bool versionNumber(std::string_view v) {
    for (int i = 0; i < 3; ++i) {
        const auto sep = v.find('.');
        auto part = v.substr(0, sep);
        if (part.empty() || part.size() > 6 || part.find_first_not_of("0123456789") != part.npos) return false;
        if (i == 2) return sep == v.npos;
        if (sep == v.npos) return false;
        v.remove_prefix(sep + 1);
    }
    return false;
}
inline std::string digest(const std::string& value) { return sha256Hex(value.data(), value.size()); }
inline std::string portable(const fs::path& path) {
    const auto s = path.generic_u8string();
    return {s.begin(), s.end()};
}

struct Info {
    std::string id, name, version, preset, indexHash, identity;
    unsigned textures = 0, materials = 0;
    std::string author;
    bool materialOnly() const { return textures==0 && materials!=0; }
    std::string resources() const { return "ResourcePacks/" + id; }
    std::string shader() const { return "ShaderPacks/" + preset; }
    std::string fragment() const { return shader() + "/post.frag"; }
};

inline Info describe(const std::string& raw) {
    require(raw.size() <= metadataLimit, "Resource pack manifest is too large.");
    const auto json = parse(raw);
    Manifest m;
    std::string error;
    require(json.is_object() && json.value("format_version", 0) == 1 && json.at("format_version").is_number_integer() &&
            manifestFromJson(json, m, error) && m.game == "sly3" && validName(m.id) &&
            json.contains("version") && versionNumber(m.version), "Invalid Sly 3 resource pack manifest.");
    for (const auto& [key, value] : json.items()) {
        require(key == "format" || key == "format_version" || key == "game" || key == "regions" ||
                key == "id" || key == "name" || key == "author" || key == "description" || key == "version" ||
                key == "resource_pack", "Unexpected field in resource pack manifest.");
    }
    // Resource selection is shared by both regions. Texture names already
    // include the game's content hash; unknown names fall back to the disc.
    require(m.regions.size() == 2 && std::set<std::string>(m.regions.begin(), m.regions.end()) ==
            std::set<std::string>{"Europe","USA"}, "This pack must support both Europe and USA.");
    require(!m.name.empty() && m.name.size() <= 100 && m.name.find("##") == m.name.npos &&
            std::none_of(m.name.begin(), m.name.end(), [](unsigned char ch){return ch < 32 || ch == 127;}),
            "Invalid resource pack display name.");
    require(m.author.size() <= 100 &&
            std::none_of(m.author.begin(), m.author.end(), [](unsigned char ch){return ch < 32 || ch == 127;}),
            "Invalid resource pack author.");
    const auto& d = json.at("resource_pack");
    require(d.is_object() && d.size() == 5 && d.at("format").is_number_integer() &&
            d.at("textures").is_number_unsigned() && d.at("textures") <= 32768 &&
            d.at("materials").is_number_unsigned() && d.at("materials") <= 8192, "Invalid resource pack file counts.");
    // Keep format 1 strict. Never infer a native material pack from a broken texture pack.
    if (d.at("format")==2) {
        require(d.at("textures")==0 && d.at("materials")>=1 && d.at("preset")=="",
                "A material-only pack cannot include textures or a shader preset.");
        (void)parse(raw,true); // reject ambiguous keys without changing legacy parsing
    } else {
        require(d.at("format")==1 && d.at("textures")>=1, "Invalid texture pack format or file counts.");
    }
    Info result{m.id, m.name, m.version, d.at("preset").get<std::string>(), d.at("index_sha256").get<std::string>(),
                digest(raw), d.at("textures").get<unsigned>(), d.at("materials").get<unsigned>(), m.author};
    require((result.preset.empty() || validName(result.preset)) && lowercaseHash(result.indexHash),
            "Invalid shader name or resource index.");
    return result;
}

struct Dimensions {
    unsigned width=0, height=0;
    bool operator==(const Dimensions&) const=default;
};
inline bool textureName(std::string_view name, Dimensions& dims) {
    auto number = [&](char sep,unsigned& n) {
        const auto end = name.find(sep);
        if (end == name.npos || end == 0 || end > 4 || name.front() == '0') return false;
        const auto r = std::from_chars(name.data(), name.data() + end, n);
        if (r.ec != std::errc{} || r.ptr != name.data()+end || !n || n > 8192) return false;
        name.remove_prefix(end+1);
        return true;
    };
    return number('x',dims.width) && number('_',dims.height) && name.size() == 20 &&
           lowercaseHash(name.substr(0,16),16) && name.ends_with(".png");
}

using Index = std::map<std::string,std::string>;
inline Index readIndex(const Info& info, const std::string& data) {
    require(data.size() <= indexLimit && digest(data) == info.indexHash, "Resource pack index checksum failed.");
    Index result;
    const auto folder = info.resources() + "/";
    const auto textures = folder + "Textures/";
    const auto layers = folder + "Materials/";
    auto src = std::string_view(data);
    unsigned colors = 0, atlases = 0, shaders = 0;
    while (!src.empty()) {
        const auto end = src.find('\n');
        require(end != src.npos && end > 66 && end <= 210 && src.substr(64,2) == "  " &&
                lowercaseHash(src.substr(0,64)), "Invalid resource pack checksum line.");
        const std::string name(src.substr(66,end-66));
        Dimensions dims;
        if (name.starts_with(textures) && textureName(std::string_view(name).substr(textures.size()),dims)) {
            ++colors;
        } else if (name.starts_with(layers) && name.ends_with(".png") &&
                   validName(name.substr(layers.size(),name.size()-layers.size()-4))) {
            ++atlases;
        } else if (!info.preset.empty() && name == info.fragment()) {
            ++shaders;
        } else require(name == folder+"Materials.json", "File not allowed in a resource pack.");
        require(result.size() < 50000 && result.emplace(name,src.substr(0,64)).second, "Duplicate resource file.");
        src.remove_prefix(end+1);
    }
    require(colors == info.textures && atlases == info.materials && shaders == unsigned(!info.preset.empty()) &&
            (!atlases || result.contains(folder+"Materials.json")), "Incomplete resource pack.");
    return result;
}

using Paired = std::map<std::string,Dimensions>;
inline void validateRules(const Info& info, const Index& index, const std::string& data, Paired& paired) {
    const bool native=info.materialOnly();
    const auto doc = parse(data,native);
    const auto& rules = doc.at("materials");
    require(doc.at("format") == 1 && (!doc.contains("applyToReplacements") || doc.at("applyToReplacements").is_boolean()) &&
            rules.is_object() && rules.size() <= 32768, "Unsupported Materials.json.");
    if (native)
        require(doc.at("format").is_number_integer() && !rules.empty() &&
                doc.size()==(doc.contains("applyToReplacements") ? 3u : 2u) &&
                !doc.value("applyToReplacements",false), "Expected native material rules.");
    const auto optics = packs::readOptics(doc);
    for (const auto& file : optics.rim) if (!file.empty()) {
        const auto path = info.resources()+"/Textures/"+file;
        require(index.contains(path) && !rules.contains(file), "Missing or conflicting optics texture.");
        paired.emplace(path, Dimensions{1024,1536});
    }
    std::set<std::string> used;
    std::map<std::string,std::string> tileAxes;
    for (const auto& [name, settings] : rules.items()) {
        Dimensions dims;
        require(textureName(name,dims) && (native || index.contains(info.resources()+"/Textures/"+name)) &&
                settings.is_object(), "Missing material texture.");
        const bool pair=settings.value("palettePair",false);
        if (native)
            require(settings.contains("atlas") && !pair &&
                    (!settings.contains("palettePair") || settings.at("palettePair").is_boolean()) &&
                    !settings.contains("heightSource") && !settings.contains("grain"),
                    "Expected a single native material atlas.");
        const auto axes=settings.value("tileAxes",std::string{"xy"});
        require(!settings.contains("tileAxes") || (pair &&
                (axes=="none" || axes=="x" || axes=="y" || axes=="xy")), "Invalid material tile axes.");
        const auto source=settings.value("heightSource",std::string{});
        require((source.empty() || (source=="luma" && !settings.contains("atlas"))) &&
                (!pair || settings.contains("atlas")), "Invalid material source.");
        for (const auto& [key,v]:settings.items()) {
            if (key=="atlas" || key=="heightSource" || key=="palettePair" || key=="tileAxes") continue;
            require(v.is_number(),"Invalid material parameter.");
            const auto num=v.get<double>();
            require((key=="roughness" && num>=0.07 && num<=1) ||
                    (key=="metallic" && num>=0 && num<=1) ||
                    (key=="normalScale" && num>=0 && num<=2) ||
                    (key=="emission" && num>=0 && num<=4) ||
                    (key=="grain" && num>=0 && num<=0.15 && (!num || !source.empty())) ||
                    (key=="heightScale" && num>=0 && num<=(pair?0.12:0.05) &&
                        (!num || !source.empty() || settings.contains("atlas"))), "Unsupported material parameter.");
        }
        if (auto at = settings.find("atlas"); at != settings.end()) {
            const auto key = at->get<std::string>();
            require(validName(key) && index.contains(info.resources()+"/Materials/"+key+".png"), "Missing material atlas.");
            used.insert(key);
            if (pair) {
                require(tileAxes.emplace(key,axes).first->second==axes, "Palette layers must use the same tile axes.");
                const Dimensions size{dims.width*8,dims.height*8};
                auto result=paired.emplace(info.resources()+"/Materials/"+key+".png",size);
                require(result.first->second==size,"Incompatible palette atlas.");
            }
        }
    }
    require(used.size() == info.materials, "Unreferenced material atlas.");
}

inline std::string smallEntry(zip::Contents& contents, mz_uint i, size_t limit) {
    auto* reader = &contents.archive.reader;
    mz_zip_archive_file_stat s{};
    require(mz_zip_reader_file_stat(reader,i,&s) && s.m_uncomp_size && s.m_uncomp_size <= limit,
            "Invalid resource pack entry size.");
    std::string data(size_t(s.m_uncomp_size), '\0');
    require(mz_zip_reader_extract_to_mem(reader,i,data.data(),data.size(),0), "Cannot read resource pack metadata.");
    return data;
}

struct Package {
    Info info;
    std::string checksums;
    Index index;
    Paired paired;
};
inline Package inspect(zip::Contents& contents) {
    Package p;
    p.info = describe(contents.manifest);
    auto* reader = &contents.archive.reader;
    require(contents.entries.size() == mz_zip_reader_get_num_files(reader), "Unexpected resource directory entry.");
    for (const auto& file : contents.entries)
        if (file.path == indexName) p.checksums = smallEntry(contents,file.index,indexLimit);
    p.index = readIndex(p.info,p.checksums);
    require(contents.entries.size() == p.index.size()+2, "Unexpected resource pack contents.");
    for (const auto& file : contents.entries) {
        const auto name = portable(file.path);
        if (name == kManifestName || name == indexName) continue;
        mz_zip_archive_file_stat s{};
        require(p.index.contains(name) && mz_zip_reader_file_stat(reader,file.index,&s) &&
                s.m_uncomp_size && s.m_uncomp_size <= layerLimit, "Invalid resource pack entry.");
        if (name.ends_with(".png")) continue;
        const bool shader = name == p.info.fragment();
        const auto data = smallEntry(contents,file.index,shader ? 16384 : rulesLimit);
        require(digest(data) == p.index.at(name), "Resource metadata checksum failed.");
        if (shader) {
            require(packs::source(data).find("sfShade") != std::string::npos, "Missing shader entry point.");
        } else validateRules(p.info,p.index,data,p.paired);
    }
    return p;
}

struct Progress {
    std::atomic<bool> cancel{false};
    std::atomic<bool> committed{false};
    std::atomic<uint64_t> bytes{0}, total{0};
    std::atomic<unsigned> files{0}, fileCount{0};
    enum class Phase { Checking, Extracting, Installing };
    std::atomic<Phase> phase{Phase::Checking};
    bool canCancel() const { return phase!=Phase::Installing && !committed && !cancel; }
    void check() const { require(!cancel, "Cancelled"); }
};

struct Output {
    Progress& progress;
    std::ofstream out;
    uint64_t expected, written = 0;
    Sha256 hash;
    bool image=false, invalidImage=false;
    PngStream png;

    static size_t write(void* ctx, mz_uint64 offset, const void* data, size_t size) {
        auto& self = *static_cast<Output*>(ctx);
        if (self.progress.cancel || self.written != offset || size > self.expected-self.written) return 0;
        if (self.image && !self.png.feed(static_cast<const unsigned char*>(data),size)) {
            self.invalidImage=true;
            return 0;
        }
        if (!self.out.write(static_cast<const char*>(data),std::streamsize(size))) return 0;
        self.hash.update(data,size);
        self.written += size;
        self.progress.bytes += size;
        return size;
    }
    bool validImage(const std::string& name, const Paired& paired) const {
        if (!png.complete()) return false;
        const auto match=paired.find(name);
        if (name.find("/Materials/")!=name.npos || match!=paired.end()) {
            return png.alpha && !(png.width%2) && !(png.height%2) &&
                   (match==paired.end() || match->second==Dimensions{png.width,png.height});
        }
        Dimensions dims;
        return textureName(std::string_view(name).substr(name.find_last_of('/')+1),dims) &&
               dims.width*png.height==dims.height*png.width;
    }
};

// The staging directory was created exclusively for this transaction. Never
// concatenate a name from the ZIP until it is in the reviewed allowlist.
inline void extract(zip::Contents& c, const Package& p, const fs::path& stage, Progress& progress) {
    auto* reader = &c.archive.reader;
    const auto folder = stage/p.info.resources();
    fs::create_directories(folder);
    if (p.info.textures) fs::create_directory(folder/"Textures");
    if (p.info.materials) fs::create_directory(folder/"Materials");
    if (!p.info.preset.empty()) fs::create_directories(stage/p.info.shader());
    config::safePath(folder);
    if (p.info.textures) config::safePath(folder/"Textures");
    if (p.info.materials) config::safePath(folder/"Materials");
    if (!p.info.preset.empty()) config::safePath(stage/p.info.shader());
    progress.bytes = 0;
    progress.files = 0;
    progress.fileCount = unsigned(p.index.size());
    progress.total = c.total - p.checksums.size() - c.manifest.size();
    progress.phase = Progress::Phase::Extracting;
    for (const auto& file : c.entries) {
        progress.check();
        const auto name = portable(file.path);
        if (name == kManifestName || name == indexName) continue;
        const auto& checksum = p.index.at(name);
        const auto path = stage/file.path;
        mz_zip_archive_file_stat stat{};
        require(!fs::exists(fs::symlink_status(path)) && mz_zip_reader_file_stat(reader,file.index,&stat),
                "Resource path is already occupied.");
        Output target{progress, std::ofstream(path,std::ios::binary),stat.m_uncomp_size};
        target.image=name.ends_with(".png");
        const bool ok = target.out && mz_zip_reader_extract_to_callback(reader,file.index,Output::write,&target,0);
        target.out.close();
        progress.check();
        if (!target.out) throw std::runtime_error("Cannot write "+name);
        if (target.invalidImage || (ok && target.image && !target.validImage(name,p.paired)))
            throw std::runtime_error("Invalid PNG data or dimensions in "+name);
        if (!ok || target.written!=target.expected || target.hash.hex()!=checksum)
            throw std::runtime_error("Checksum failed for "+name);
        ++progress.files;
    }
    config::writeAtomic(folder/kManifestName,c.manifest);
    config::writeAtomic(folder/indexName,p.checksums);
    if (!p.info.preset.empty())
        config::writeAtomic(stage/p.info.shader()/".resource-owner",p.info.identity);
}
} // namespace cane::mods::resource
