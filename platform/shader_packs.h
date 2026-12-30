#pragma once
// Shared between the Windows launcher and the game. Choices are scoped to
// a single Mods directory. User files never change an approved package.
#include <nlohmann/json.hpp>
#include "../tools/SlyForgeSDK/guest/include-host/guest_preflight.h"
#include "shader_source.h"
#include "shader_pipeline.h"
#include "shader_libraries.h"
#include <algorithm>
#include <array>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <map>
#include <set>
#include <stdexcept>
#include <string>
#include <vector>
#ifdef _WIN32
#include <windows.h>
#endif

namespace slyforge::packs {
namespace fs = std::filesystem;
using Json = nlohmann::json;
constexpr auto engine = "shader-engine";
constexpr auto section = preflight::shaderV1Name;
constexpr auto stockVertex = "vec2 sfVertex(vec2 uv) { return uv; }\n";
struct Sources {
    std::string vertex, common, fragment;
    std::string pipeline{}; // Nonempty only for explicitly selected, validated v2.
    // Optional v2 images, top row first, packed sRGB RGB8. Empty means absent.
    std::vector<uint8_t> skyRgb{}, waterRgb{};
    bool operator==(const Sources&) const = default;
};
struct Choice {
    std::string id;
    bool watch = false;
    int paths = 0; // 0 off, 1 one indirect bounce, 2 two bounces
    // Multipliers in percent. Legacy selections use the authored material.
    int parallax = 100;
    int pbr = 100;
    // The launcher adds no processing by default. Mix scales the package's own strength.
    int mix = 100, saturation = 100, sharpness = 0, bloom = 0;
    bool operator==(const Choice&) const = default;
};
inline void require(bool test, const char* message) {
    if (!test) throw std::runtime_error(message);
}
inline bool valid(const std::string& id) {
    return !id.empty() && id.size() <= 31 && id.front() != '-' &&
        id.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789-") == std::string::npos;
}
inline std::string title(std::string id) {
    if (id.empty()) return "Off";
    if (id=="harbour-pbr") return "Harbour PBR";
    bool upper = true;
    for (auto& ch : id) {
        if (ch == '-') { ch = ' '; upper = true; continue; }
        if (upper && ch >= 'a' && ch <= 'z') ch -= 'a'-'A';
        upper = false;
    }
    return id;
}
inline bool plain(const fs::path& path, bool directory) {
    std::error_code ec;
    auto status = fs::symlink_status(path, ec);
    if (ec || !(directory ? fs::is_directory(status) : fs::is_regular_file(status))) return false;
#ifdef _WIN32
    if (GetFileAttributesW(path.c_str()) & FILE_ATTRIBUTE_REPARSE_POINT) return false;
#endif
    return true;
}
inline std::string read(const fs::path& path, size_t limit) {
    require(plain(path, false), "Expected a regular file");
    std::ifstream in(path, std::ios::binary | std::ios::ate);
    auto n = in.tellg();
    require(n >= 0 && n <= std::streamoff(limit), "File too large or unreadable");
    std::string out(size_t(n), '\0');
    in.seekg(0);
    require(bool(in.read(out.data(), std::streamsize(n))), "Read failed");
    return out;
}
inline void validatePipelineSources(const Sources& files) {
    require(!files.pipeline.empty(),"pipeline.json:1: Empty v2 pipeline");
    require(files.skyRgb.empty() || files.skyRgb.size()==preflight::shaderSkyBytes,
            "images/sky.rgb: Expected 512 x 256 RGB8");
    require(files.waterRgb.empty() || files.waterRgb.size()==preflight::shaderWaterBytes,
            "images/water.rgb: Expected 256 x 256 RGB8");
    auto pipeline=parsePipeline(files.pipeline);
    require(files.vertex.find_first_not_of(" \t\r\n")!=std::string::npos,"screen.vert:1: Empty shader stage");
    require(files.fragment.find_first_not_of(" \t\r\n")!=std::string::npos,"post.frag:1: Empty shader stage");
    // Inactive stages are editable fallbacks, never a way to bypass policy.
    if (pipeline.libraries) {
        (void)bounded::prepare(files.vertex,files.common,files.fragment,pipeline);
        return;
    }
    LoopSite fragment;
    source(files.vertex,"screen.vert",nullptr,true);
    source(files.common,"common.glsl",&fragment,true);
    source(files.fragment,"post.frag",&fragment,true);
}
inline Sources loadSources(const fs::path& dir, bool requireAll=false) {
    require(plain(dir,true), "Pack folder missing");
    auto present=[&](const char* name) {
        return fs::symlink_status(dir/name).type()!=fs::file_type::not_found;
    };
    auto stage=[&](const char* name, const char* fallback=nullptr) {
        if (fallback && !requireAll && !present(name)) return std::string(fallback);
        auto raw=read(dir/name,maxSourceBytes);
        return std::string(sourceFile(raw,name));
    };
    Sources files{stage("screen.vert",stockVertex),stage("common.glsl",""),stage("post.frag")};
    if (present("pipeline.json")) {
        files.pipeline=stage("pipeline.json");
        if (present("images")) {
            require(plain(dir/"images",true),"Expected a regular images directory");
            auto image=[&](const char* path,size_t bytes,std::vector<uint8_t>& dest) {
                if (!present(path)) return;
                const auto raw=read(dir/path,bytes);
                require(raw.size()==bytes,"Invalid shader image byte count");
                dest.assign(raw.begin(),raw.end());
            };
            image("images/sky.rgb",preflight::shaderSkyBytes,files.skyRgb);
            image("images/water.rgb",preflight::shaderWaterBytes,files.waterRgb);
        }
        validatePipelineSources(files);
    }
    return files;
}
inline std::map<std::string,Sources> embedded(const uint8_t* bytes, size_t size) {
    std::map<std::string,Sources> result;
    require(bytes && size<=8*1024*1024,"Invalid shader module size");
    preflight::Reader all{bytes,size};
    try {
        constexpr uint8_t header[]{0,97,115,109,1,0,0,0};
        for (auto v:header) require(all.byte()==v,"Expected WebAssembly v1");
        unsigned count=0;
        bool haveImages=false;
        while (all.left) {
            require(++count<=64,"Too many shader module sections");
            auto type = all.byte();
            auto s = all.take(all.number());
            if (type) continue;
            const auto payload=s.left;
            auto key=s.name();
            if (key==preflight::shaderImagesName) {
                require(!haveImages && result.size()==1 && !result.begin()->second.pipeline.empty(),
                        "Shader images require one preceding v2 profile");
                const auto images=preflight::readShaderImages(s);
                auto& files=result.begin()->second;
                files.skyRgb.assign(images.sky.p,images.sky.p+images.sky.left);
                files.waterRgb.assign(images.water.p,images.water.p+images.water.left);
                haveImages=true;
                continue;
            }
            const bool v2=key==preflight::shaderV2Name;
            if (key!=section && !v2) {
                require(!key.starts_with("slyforge.shaders."), "Unsupported shader section version");
                require(!key.starts_with("slyforge.images."), "Unsupported shader image section version");
                continue;
            }
            require(result.empty() && preflight::shaderSize(key,payload,s.left)!=preflight::ShaderSize::Invalid,
                    "Invalid shader section");
            // A last-wins parser could display different sources from another
            // reader. Reject duplicate pack/stage names and trailing NUL bytes.
            require(std::find(s.p,s.p+s.left,uint8_t(0))==s.p+s.left, "Invalid shader JSON");
            std::array<std::set<std::string>,5> seen;
            const auto doc = Json::parse(s.p,s.p+s.left,
                [&](int depth, Json::parse_event_t event, Json& value) {
                    require(depth>=0 && depth<5,"Shader nesting");
                    if (event==Json::parse_event_t::object_start && depth<4) seen[depth+1].clear();
                    if (event==Json::parse_event_t::key)
                        require(seen[depth].insert(value.get<std::string>()).second,"Duplicate shader key");
                    return true;
                });
            require(doc.is_object() && !doc.empty() && doc.size()<=16, "Invalid pack count");
            for (const auto& [id,data]:doc.items()) {
                require(valid(id) && data.is_object() && data.size()==(v2 ? 4u : 3u), "Invalid pack");
                auto stage=[&](const char* name) {
                    const auto& text=data.at(name).get_ref<const std::string&>();
                    return std::string(sourceFile(text,name));
                };
                Sources files{stage("screen.vert"),stage("common.glsl"),stage("post.frag")};
                if (v2) {
                    files.pipeline=stage("pipeline.json");
                    validatePipelineSources(files);
                }
                result.emplace(id,std::move(files));
            }
        }
    } catch (const char*) { throw std::runtime_error("Invalid shader module"); }
    require(!result.empty(), "No embedded shader packs");
    return result;
}
struct Library {
    fs::path root;
    std::map<std::string,Sources> stock;
    std::vector<std::string> ids;
    bool resources = false;
    // Keep the approved name separate from style IDs and the on-disk selection.
    std::string manifestName{};
    std::string displayTitle(const std::string& id, unsigned schema = 0) const {
        auto label = title(id);
        if (!resources && stock.size()==1 && stock.count(id) && manifestName.size()<=64 &&
            manifestName.find("##")==std::string::npos &&
            std::none_of(manifestName.begin(),manifestName.end(),[](unsigned char c){ return c<32 || c==127; })) {
            // Both callers supply UTF-8 from a parsed JSON string. ImGui treats
            // "##" as a hidden suffix. Never use a hidden or empty button label.
            const auto first=manifestName.find_first_not_of(' ');
            if (first!=std::string::npos)
                label=manifestName.substr(first,manifestName.find_last_not_of(' ')-first+1);
        }
        if (!id.empty() && (schema==1 || schema==2)) {
            const auto suffix=schema==2 ? " v2" : " v1";
            if (!label.ends_with(suffix)) label+=suffix;
        }
        return label;
    }
    bool canWatch(const std::string& id) const {
        return !resources && !id.empty() && !stock.count(id) &&
               std::find(ids.begin(),ids.end(),id)!=ids.end();
    }
    fs::path folder() const { return root / (resources ? "ResourcePacks" : "ShaderPacks"); }
    fs::path preferences() const { return root / ".slyforge" / (resources ? "resource-pack.json" : "shader-engine.json"); }
    bool present(const fs::path& p) const {
        return plain(p,true) && (resources ? (plain(p/"Textures",true) || plain(p/"Textures.pak",false) || plain(p/"Materials.json",false))
                                            : plain(p/"post.frag",false));
    }
    void scan() {
        ids.clear();
        for (auto& [id,p] : stock) ids.push_back(id);
        if (!plain(folder(),true)) return;
        std::error_code ec;
        for(fs::directory_iterator it(folder(),ec), end; !ec && it!=end; it.increment(ec)) {
            const auto& p = it->path();
            const auto s = p.filename().u8string();
            std::string id(s.begin(),s.end());
            if (valid(id) && !stock.count(id) && present(p))
                ids.push_back(id);
        }
        std::sort(ids.begin()+stock.size(), ids.end());
    }
    Sources load(const std::string& id) const {
        require(valid(id), "Invalid pack name");
        if (auto it=stock.find(id);it!=stock.end()) return it->second;
        auto dir = folder()/id;
        require(plain(folder(),true), "Pack folder missing");
        return loadSources(dir);
    }
    Choice selection() const {
        auto cfg=preferences();
        if (!plain(cfg.parent_path(),true) || !fs::exists(cfg)) return {};
        auto data=Json::parse(read(cfg,512));
        auto id=data.at("selected").get<std::string>();
        require(id.empty()||valid(id), "Invalid shader choice");
        const int paths = data.value("paths",0);
        require(paths >= 0 && paths <= 2,"Invalid bounce count");
        auto strength = [&](const char* name, int maximum=200, int fallback=100) {
            const auto v=data.find(name);
            return !resources && v!=data.end() && v->is_number_integer() && *v>=0 && *v<=maximum
                ? v->get<int>() : fallback;
        };
        return {id,data.value("watch",false),paths,strength("parallax"),strength("pbr"),
                strength("mix",100),strength("saturation"),strength("sharpness",100,0),strength("bloom",100,0)};
    }
    void save(const Choice& choice) const {
        require(choice.id.empty() || valid(choice.id), "Invalid shader choice");
        auto target=preferences();
        fs::create_directories(target.parent_path());
        require(plain(target.parent_path(),true), "Mod settings unavailable");
        Json settings{{"selected",choice.id}};
        if (!resources) {
            require(choice.paths>=0 && choice.paths<=2,"Invalid bounce count");
            settings["watch"]=choice.watch;
            settings["paths"]=choice.paths;
            require(choice.parallax>=0 && choice.parallax<=200 && choice.pbr>=0 && choice.pbr<=200,
                    "Invalid material strength");
            settings["parallax"]=choice.parallax;
            settings["pbr"]=choice.pbr;
            require(choice.mix>=0 && choice.mix<=100 && choice.saturation>=0 && choice.saturation<=200 &&
                    choice.sharpness>=0 && choice.sharpness<=100 && choice.bloom>=0 && choice.bloom<=100,
                    "Invalid shader adjustment");
            if (choice.mix!=100) settings["mix"]=choice.mix;
            if (choice.saturation!=100) settings["saturation"]=choice.saturation;
            if (choice.sharpness) settings["sharpness"]=choice.sharpness;
            if (choice.bloom) settings["bloom"]=choice.bloom;
        }
        const auto value=settings.dump();
#ifdef _WIN32
        auto tmp=target;
        tmp += "." + std::to_string(GetCurrentProcessId()) + ".tmp";
        auto f=CreateFileW(tmp.c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);
        require(f!=INVALID_HANDLE_VALUE,"Cannot save shader choice");
        DWORD written=0;
        bool ok=WriteFile(f,value.data(),DWORD(value.size()),&written,nullptr) && written==value.size();
        CloseHandle(f);
        if (!ok || !MoveFileExW(tmp.c_str(),target.c_str(),MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH)) {
            DeleteFileW(tmp.c_str());
            throw std::runtime_error("Cannot replace shader choice");
        }
#else
        std::ofstream out(target);
        require(bool(out<<value),"Cannot save shader choice");
#endif
    }
};
inline fs::path selectedResources(const fs::path& mods) {
    try {
        Library lib;
        lib.root=mods;
        lib.resources=true;
        auto id=lib.selection().id;
        if (!id.empty() && plain(lib.folder(),true) && lib.present(lib.folder()/id))
            return lib.folder()/id;
    } catch (const std::exception&) {
        // A missing pack or stale preference must not prevent starting a game.
    }
    return {};
}
}
