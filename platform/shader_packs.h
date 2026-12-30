#pragma once
// Shared between the Windows launcher and the game. Choices are scoped to
// a single Mods directory. User files never change an approved package.
#include <nlohmann/json.hpp>
#include "../tools/SlyForgeSDK/guest/include-host/guest_preflight.h"
#include <algorithm>
#include <array>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <map>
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
constexpr auto section = "slyforge.shaders.1";
constexpr auto stockVertex = "vec2 sfVertex(vec2 uv) { return uv; }\n";
struct Sources {
    std::string vertex, common, fragment;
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
inline std::map<std::string,Sources> embedded(const uint8_t* bytes, size_t size) {
    std::map<std::string,Sources> result;
    preflight::Reader all{bytes,size};
    try {
        all.take(8);
        while (all.left) {
            auto type = all.byte();
            auto s = all.take(all.number());
            if (type || s.name()!=section) continue;
            require(s.left && s.left<=65536 && result.empty(), "Invalid shader section");
            const auto doc = Json::parse(s.p,s.p+s.left,
                [](int depth, auto, auto&){require(depth < 5, "Shader nesting"); return true;});
            require(doc.is_object() && !doc.empty() && doc.size()<=16, "Invalid pack count");
            for (const auto& [id,data]:doc.items()) {
                require(valid(id) && data.is_object() && data.size()==3, "Invalid pack");
                result.emplace(id,Sources{data.at("screen.vert").get<std::string>(),
                    data.at("common.glsl").get<std::string>(), data.at("post.frag").get<std::string>()});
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
        require(plain(folder(),true) && plain(dir,true), "Pack folder missing");
        auto optional = [&](const char* file, const char* fallback) {
            return fs::exists(dir/file) ? read(dir/file,16384) : std::string(fallback);
        };
        return {optional("screen.vert",stockVertex), optional("common.glsl",""),read(dir/"post.frag",16384)};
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
