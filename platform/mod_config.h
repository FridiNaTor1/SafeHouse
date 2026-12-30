#pragma once
// The installed package stays byte-for-byte identical to what the player approved.
// Store only changed scalars under the local profile, never paths or script text.
#include <nlohmann/json.hpp>
#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <string>
#include <string_view>
#include <vector>
#include <stdexcept>
#ifdef __SWITCH__
#include "switch/file_io.h"
#include "switch/mod_path.h"
#endif
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace cane::mods::config {
namespace fs = std::filesystem;
using Json = nlohmann::json;
enum class Kind { Boolean, Integer, Number };
struct Field {
    std::string key, label, description;
    Kind kind;
    double value, defaultValue, min, max, step;
    bool custom = false;
};
struct Config {
    std::vector<Field> fields;
    std::string version;
    Json original = Json::object();
};
inline void require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}
inline bool validKey(std::string_view key) {
    return !key.empty() && key.size() <= 48 &&
        key.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-")==key.npos;
}
inline void safePath(const fs::path& path) {
#ifdef __SWITCH__
    require(cane::sly3mods::sdPath(path),"Invalid local settings path.");
#else
    require(path.is_absolute() && path.lexically_normal()==path,"Invalid local settings path.");
#endif
    for (auto p=path; !p.empty(); p=p.parent_path()) {
#ifdef __SWITCH__
        if (p=="sdmc:") break;
#endif
#ifdef _WIN32
        auto attrs = GetFileAttributesW(p.c_str());
        require(attrs!=INVALID_FILE_ATTRIBUTES && !(attrs & FILE_ATTRIBUTE_REPARSE_POINT),"Missing or linked settings path.");
#else
        require(fs::exists(p) && !fs::is_symlink(p),"Missing or linked settings path.");
#endif
        if (p==p.root_path()) break;
    }
}
// Links inside the mod library are refused. One above it (a home folder or a data folder on another drive) is normal
// outside Windows, so the library is looked up at its real place there.
inline fs::path realFolder(const fs::path& folder) {
#if defined(_WIN32) || defined(__SWITCH__)
    return folder;
#else
    std::error_code ec;
    const auto real=fs::weakly_canonical(folder,ec);
    return ec ? folder : real;
#endif
}
inline Json read(const fs::path& path) {
    safePath(path);
    require(fs::is_regular_file(path) && fs::hard_link_count(path)==1 && fs::file_size(path)<=65536,
            "Invalid settings file.");
    std::ifstream in(path,std::ios::binary);
    std::string bytes(65537,'\0');
    in.read(bytes.data(),bytes.size());
    require(in.eof() && !in.bad(),"Cannot read settings.");
    bytes.resize(size_t(in.gcount()));
    auto limit = [](int depth,Json::parse_event_t,Json&) {
        require(depth<=16,"Settings nested too deeply.");
        return true;
    };
    return Json::parse(bytes,limit);
}
inline void validateId(const std::string& id) {
    require(!id.empty() && id.size()<=64 && id.front()!='.' && id.back()!='.' &&
        id.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789._-")==std::string::npos,"Invalid package name.");
}
inline bool hasConfig(const fs::path& folder) {
    try {
        const auto packageDir=realFolder(folder.parent_path())/folder.filename();
        auto m=read(packageDir/"mod.json");
        if (m.at("format_version")!=3) return false;
        if (m.contains("settings")) return true;
        const auto& rt=m.at("runtime");
        if (rt.at("abi")!="behavior.2") return false;
        if (rt.at("behavior")=="ability") return true;
        if (rt.at("behavior")!="vehicle") return false;
        const auto data=read(packageDir/"files"/"vehicles.json");
        return data.at("vehicles").is_array() && data.at("vehicles").size()==1;
    } catch (...) { return false; }
}
inline bool validValue(const Field& f,double n) {
    return std::isfinite(n) && n>=f.min && n<=f.max &&
        (f.kind==Kind::Number || std::trunc(n)==n);
}
inline double scalar(const Json& v,Kind kind) {
    if (kind==Kind::Boolean) return v.get<bool>() ? 1 : 0;
    require(v.is_number(),"Expected a numeric setting.");
    return v.get<double>();
}
inline Json value(const Field& f) {
    if (f.kind==Kind::Boolean) return f.value!=0;
    if (f.kind==Kind::Integer) return int64_t(f.value);
    return f.value;
}
inline void customFields(Config& config,const Json& schema) {
    require(schema.is_object() && !schema.empty() && schema.size()<=48,"Expected 1–48 settings.");
    for (const auto& [key,def] : schema.items()) {
        require(validKey(key) && def.is_object(),"Invalid setting key.");
        auto type=def.at("type").get<std::string>();
        require(type=="boolean" || type=="number" || type=="integer","Invalid setting type.");
        auto kind=type=="boolean"?Kind::Boolean:type=="integer"?Kind::Integer:Kind::Number;
        for (const auto& [name,unused] : def.items()) {
            require(name=="type" || name=="label" || name=="description" || name=="default" ||
                (kind!=Kind::Boolean && (name=="min" || name=="max" || name=="step")),
                "Unknown setting property.");
        }
        const double n=scalar(def.at("default"),kind);
        auto label=def.value("label",key);
        auto description=def.value("description",std::string{});
        Field f{key,label,description,kind,n,n,0,1,1,true};
        if (kind!=Kind::Boolean) {
            f.min=scalar(def.at("min"),kind);
            f.max=scalar(def.at("max"),kind);
            f.step=def.contains("step")?scalar(def.at("step"),kind):(kind==Kind::Integer?1.:.1);
        }
        require(!label.empty() && label.size()<=80 && description.size()<=240 &&
            label.find("##")==label.npos && label.find('\0')==label.npos && description.find('\0')==description.npos &&
            f.min>=-1e7 && f.max<=1e7 && f.min<f.max && f.step>=.000001 && f.step<=1e7 &&
            validValue(f,n) && validValue(f,f.min) && validValue(f,f.max) &&
            (kind!=Kind::Integer || std::trunc(f.step)==f.step),"Invalid setting range or default.");
        config.fields.push_back(std::move(f));
    }
}
#ifndef N_
#define N_(text) text
#define CANE_LOCAL_SETTINGS_LABELS
#endif
inline void builtins(Config& config,const Json& data,bool vehicle) {
    auto add=[&](std::string key,const char* label,double low,double high,double step=1.,Kind kind=Kind::Number) {
        auto dot=key.find('.');
        const auto* obj=&data;
        if (dot!=key.npos) {
            if(!data.contains(key.substr(0,dot))) return;
            obj=&data.at(key.substr(0,dot));
        }
        auto name=key.substr(dot==key.npos?0:dot+1);
        if (!obj->contains(name)) return;
        auto n=scalar(obj->at(name),kind);
        Field f{key,label,"",kind,n,n,low,high,step};
        require(validValue(f,n),"Invalid packaged default.");
        config.fields.push_back(std::move(f));
    };
    if (vehicle) {
        add("drive.speedKmh",N_("Top speed (km/h)"),1,180);
        add("drive.reverseKmh",N_("Reverse speed (km/h)"),1,60);
        add("drive.steerDegrees",N_("Steering angle (degrees)"),1,60);
        add("drive.accelerationMps2",N_("Acceleration (m/s²)"),.1,40,.5);
        add("drive.brakeMps2",N_("Braking (m/s²)"),.1,60,.5);
        add("guardImpact.impactThresholdKmh",N_("Guard collision threshold (km/h)"),0,250);
        if (!data.contains("guardImpact") || !data.at("guardImpact").is_object() ||
            !data.at("guardImpact").value("pushOnly",false))
            add("guardImpact.damagePerKmh",N_("Guard impact damage per km/h"),0,100,.1);
        add("health.maximum",N_("Vehicle durability"),1,5000,1,Kind::Integer);
        add("health.impactThresholdKmh",N_("Vehicle damage threshold (km/h)"),0,250);
        add("health.impactDamagePerKmh",N_("Vehicle damage per km/h"),0,100,.05);
        add("headlights.enabledAtSpawn",N_("Start with headlights on"),0,1,1,Kind::Boolean);
        add("headlights.rangeMetres",N_("Headlight range (m)"),2,40);
        add("camera.pitchOffsetDegrees",N_("Camera pitch (degrees)"),0,30);
        add("camera.distanceScale",N_("Camera distance"),.8,1.7,.05);
        add("water.depthThreshold",N_("Water threshold (m)"),.05,5,.05);
    } else {
        add("fuelCapacity",N_("Fuel capacity"),1,1000);
        add("fuelPerSecond",N_("Fuel use per second"),.1,1000,.1);
        add("fuelRecoveryPerSecond",N_("Fuel recovery per second"),0,1000,.1);
        add("heatPerSecond",N_("Heat per second"),.1,1000,.1);
        add("heatRecoveryPerSecond",N_("Cooling per second"),.1,1000,.1);
        add("liftAcceleration",N_("Lift acceleration"),100,10000,10);
        add("maxRiseSpeed",N_("Maximum climb speed"),50,3000,10);
        add("showFuelPercent",N_("Show fuel percentage"),0,1,1,Kind::Boolean);
        add("showHeatMeter",N_("Show heat meter"),0,1,1,Kind::Boolean);
    }
}
#ifdef CANE_LOCAL_SETTINGS_LABELS
#undef CANE_LOCAL_SETTINGS_LABELS
#undef N_
#endif
inline fs::path settingsPath(const fs::path& root,const std::string& id) {
    return root/".slyforge"/"settings"/(id+".json");
}
inline bool load(const fs::path& mods,const fs::path& folder,const std::string& id,Config& config,std::string& error) {
    config={};
    error.clear();
    try {
        validateId(id);
        require(folder.lexically_normal()==(mods/"Packages"/id).lexically_normal(),"Package outside the current profile.");
        const auto root=realFolder(mods), package=root/"Packages"/id;
        auto manifest=read(package/"mod.json");
        require(manifest.at("id")==id && manifest.at("format_version")==3,"Package identity changed.");
        Config next;
        next.version=manifest.at("version").get<std::string>();
        const auto& rt=manifest.at("runtime");
        if (rt.at("abi")=="behavior.2") {
            if (rt.at("behavior")=="ability")
                builtins(next,read(package/"files"/"Gadgets"/"Definitions"/id/"ability.json"),false);
            if (rt.at("behavior")=="vehicle") {
                // Air and water test objects also use the vehicle ABI, but
                // carry only the author's custom settings and no drive entry.
                const auto data=read(package/"files"/"vehicles.json");
                const auto& list=data.at("vehicles");
                require(list.is_array() && list.size()<=1,"Invalid vehicle definition.");
                if (!list.empty()) builtins(next,list.front(),true);
            }
        }
        if (manifest.contains("settings")) customFields(next,manifest.at("settings"));
        require(!next.fields.empty(),"This mod has no editable settings.");
        const auto path=settingsPath(root,id);
        if (fs::exists(path)) {
            const auto prior=read(path);
            require(prior.at("id")==id && prior.at("schema")==1 && prior.at("values").is_object(),"Invalid settings profile.");
            next.original=prior;
            if (prior.at("version")==next.version) {
                for (auto& f:next.fields) {
                    auto key=f.custom?"custom."+f.key:f.key;
                    if (!prior.at("values").contains(key)) continue;
                    auto n=scalar(prior.at("values").at(key),f.kind);
                    require(validValue(f,n),"Setting outside allowed range.");
                    f.value=n;
                }
            }
        }
        config=std::move(next);
        return true;
    } catch(const std::exception& e) { error=e.what(); return false; }
}
inline void writeAtomic(const fs::path& path,std::string_view bytes, bool callerHoldsLibraryLock=false) {
    safePath(path.parent_path());
    if(fs::exists(path)) {
        safePath(path);
        require(fs::is_regular_file(path) && fs::hard_link_count(path)==1,"Unsafe settings file.");
    }
    auto tmp=path;
    tmp+=".new";
    // A previous process may have stopped between flushing a journal and
    // renaming it. While holding the exclusive library lock we can choose a
    // fresh temporary name, leaving any unrecognised file untouched.
    if (callerHoldsLibraryLock) {
        for (unsigned i=1;fs::exists(fs::symlink_status(tmp));++i) {
            require(i<=1024,"Too many pending writes.");
            tmp=path;
            tmp+=".new."+std::to_string(i);
        }
    }
#ifdef _WIN32
    HANDLE h=CreateFileW(tmp.c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);
    require(h!=INVALID_HANDLE_VALUE,"Another write is pending.");
    DWORD count=0;
    bool ok=WriteFile(h,bytes.data(),DWORD(bytes.size()),&count,nullptr) && count==bytes.size() && FlushFileBuffers(h);
    CloseHandle(h);
    if(!ok || !MoveFileExW(tmp.c_str(),path.c_str(),MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH)) {
        DeleteFileW(tmp.c_str());
        throw std::runtime_error("Could not save settings.");
    }
#else
    require(!fs::exists(fs::symlink_status(tmp)),"Another write is pending.");
    std::ofstream out(tmp,std::ios::binary);
    out.write(bytes.data(),std::streamsize(bytes.size()));
    out.close();
    require(out.good(),"Could not write settings.");
#ifdef __SWITCH__
    require(CaneIo::AtomicReplace(tmp,path),"Could not save settings.");
#else
    fs::rename(tmp,path);
#endif
#endif
}
inline void ensureDirectory(const fs::path& dir) {
    safePath(dir.parent_path());
    if (!fs::exists(dir)) fs::create_directory(dir);
    safePath(dir);
    require(fs::is_directory(dir),"Invalid settings directory.");
}
inline bool save(const fs::path& mods,const fs::path& package,const std::string& id,const Config& config,std::string& error) {
    try {
        Config fresh;
        if(!load(mods,package,id,fresh,error)) return false;
        const auto root=realFolder(mods);
        require(fresh.version==config.version && fresh.original==config.original &&
            fresh.fields.size()==config.fields.size(),"Settings changed. Reopen this editor.");
        Json values=Json::object();
        for(size_t i=0;i<fresh.fields.size();++i) {
            auto& target=fresh.fields[i];
            const auto& edited=config.fields[i];
            require(target.key==edited.key && target.custom==edited.custom && target.kind==edited.kind &&
                target.defaultValue==edited.defaultValue && validValue(target,edited.value),"Invalid setting or changed package.");
            target.value=edited.value;
            if(target.value!=target.defaultValue) values[target.custom?"custom."+target.key:target.key]=value(target);
        }
        auto path=settingsPath(root,id);
        ensureDirectory(root/".slyforge");
        ensureDirectory(path.parent_path());
        Json doc={{"schema",1},{"id",id},{"version",fresh.version},{"values",values}};
        writeAtomic(path,doc.dump(2));
        return true;
    } catch (const std::exception& e) { error=e.what(); return false; }
}
// Use only data keys already present in an approved definition. Re-run the
// normal engine parser, including all range and compatibility checks.
inline void apply(Json& object,const fs::path& home,bool vehicle) {
    auto package=home.parent_path();
    if(package.parent_path().filename()!="Packages") return;
    Config settings;
    std::string error;
    if(!load(package.parent_path().parent_path(),package,package.filename().string(),settings,error)) return;
    for(const auto& f:settings.fields) {
        if(f.custom || f.value==f.defaultValue) continue;
        auto pos=f.key.find('.');
        if(vehicle && pos!=f.key.npos) object.at(f.key.substr(0,pos)).at(f.key.substr(pos+1))=value(f);
        else if(!vehicle && pos==f.key.npos) object.at(f.key)=value(f);
    }
}
} // namespace cane::mods::config
