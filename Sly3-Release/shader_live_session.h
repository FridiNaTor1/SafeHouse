#pragma once
#include "shader_live_options.h"
#include "shader_live_profile.h"
#include "../platform/sly3_settings.h"
#include <charconv>

// This header is private to game.cpp, below the pack loader and shader menu.
namespace slyforge::live {
namespace settings=cane::settings;
inline constexpr char section[]="Shader Studio";
enum class Notice { Ready, Pending, Saved, SaveFailed, Rejected, Ignored, Restored };
struct View {
    int fov=0;
    bool first=false;
    bool operator==(const View&) const = default;
};
struct Session {
    View camera,savedCamera;
    bool eligible{},userEye{},resolves=true,worldReady{},hasAir{},bypassed{};
    Tuning next,accepted,saved;
    Pipeline base;
    bool v2{},pending{},saveRequested{},trace{};
    int candidate=-1;
    float strength=1.f,roughness=.4f,metallic=.1f,keyLight=1.25f;
    string identity;
    Notice notice=Notice::Ready;
    bool active() const { return !identity.empty(); }
    bool dirty() const {
        auto compare=next;
        compare.inspection=Tuning::off;
        return compare!=saved || camera!=savedCamera;
    }
    void request() {pending=true;notice=Notice::Pending;}
    void readCamera() {
        settings::Sly3Settings cfg;
        if(settings::loadSly3(cane::userDirectory(),cfg)==settings::Sly2Load::Unreadable) return;
        auto get=[&](string_view key) {
            const auto v=cfg.unknown.find(section,key);
            if(!v) return 0;
            int n=0;
            const auto last=v->data()+v->size();
            const auto r=std::from_chars(v->data(),last,n);
            return r.ec==std::errc{} && r.ptr==last ? n : 0;
        };
        auto fov=get("Vertical FOV");
        camera=savedCamera={fov>=40 && fov<=100?fov:0,get("First Person")==1};
    }
    // An endorsement and a Settings.ini override have different lifetimes.
    // Key by all bytes of the *active* source, including parameter defaults.
    // Never use a mod name as a file name or carry data to another revision.
    static string key(const packs::Sources& files,const string& name) {
        if(name.empty()) return {};
        cane::Sha256 hash;
        auto text=[&](const string& bytes){
            hash.update(bytes.data(),bytes.size());
            hash.update("\0",1);
        };
        text(name);text(files.vertex);text(files.fragment);text(files.common);text(files.pipeline);
        if(!files.skyRgb.empty()) { text("sky.rgb"); hash.update(files.skyRgb.data(),files.skyRgb.size()); }
        if(!files.waterRgb.empty()) { text("water.rgb"); hash.update(files.waterRgb.data(),files.waterRgb.size()); }
        return "Look "+hash.hex();
    }
    void selected(const packs::Sources& files,const string& name) {
        const string id=key(files,name);
        if(id==identity) return;
        candidate=-1;pending=false;saveRequested=false;
        identity=id;v2=!files.pipeline.empty();base=v2?packs::parsePipeline(files.pipeline):Pipeline{};
        next=accepted=saved={};bypassed=false;
        notice=Notice::Ready;
        if(!active()) return;
        // A newly selected diagnostic may need a final-image fallback even
        // if the native resolve mode has been unchanged since application start.
        if(v2 && base.debug!="final")request();
        settings::Sly3Settings cfg;
        if(settings::loadSly3(cane::userDirectory(),cfg)!=settings::Sly2Load::Unreadable)
            if(const auto* raw=cfg.unknown.find(section,id)) {
                if(auto profile=Tuning::decode(*raw)){
                    next=saved=*profile;
                    if(next!=accepted) request();
                } else notice=Notice::Ignored;
            }
        if(trace) std::printf("studio-menu: bound v%d %s\n",v2?2:1,identity.c_str());
    }
    bool save() {
        // Re-read to preserve changes from other native pages and the launcher.
        settings::Sly3Settings cfg;
        const auto root=cane::userDirectory();
        if(settings::loadSly3(root,cfg)==settings::Sly2Load::Unreadable) return false;
        cfg.unknown.set(section,"First Person",camera.first?"1":"0");
        cfg.unknown.set(section,"Vertical FOV",std::to_string(camera.fov));
        if(active()) cfg.unknown.set(section,identity,accepted.encode());
        if(!settings::saveSly3(root,cfg)) return false;
        savedCamera=camera;
        saved=accepted;saved.inspection=Tuning::off;
        return true;
    }
    void finishSave() {
        if(!saveRequested || pending) return;
        saveRequested=false;
        try {notice=save()?Notice::Saved:Notice::SaveFailed;}
        catch(const std::exception&){notice=Notice::SaveFailed;}
        if(trace)std::printf("studio-menu: save=%d fov=%d first=%d\n",notice==Notice::Saved,camera.fov,camera.first);
    }
};
inline Session session;
inline void start(float strength,float roughness,float metallic,float light) {
    session={};
    const char* trace=std::getenv("SLY3_MENULOG");
    session.trace=trace && *trace=='1';
    session.strength=strength;session.roughness=roughness;
    session.metallic=metallic;session.keyLight=light;
    session.readCamera();
}
}
