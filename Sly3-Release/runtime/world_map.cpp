#include "world_map.h"
#include "world_tile.h"
#include "port_models.h"
#include "../../editor/core/model.h"
#include "sea_navigation.h"
#include "sea_clearance.h"
#include "port_arrival.h"
#include "../step.h"
#include "../clock.h"
#include "../cm.h"
#include "command_session.h"
#include "../disc.h"
#include "../cls.h"
#include "../po.h"
#include "../gl.h"
#include "../hud.h"
#include "../game/ship3.h"
#include "../../platform/draw_packet.h"
#include "../game/sly3.h"
#include "../so.h"
#include "../pcloader.h"
#include "../render.h"
#include "../sw.h"
#include "../transition.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstring>

void InvalidateSceneLookups();
int OidSafeHouseShown(const LO*, std::vector<OID>*);
void ApplyAloDisplacement(ALO*); // solve.cpp, preserves floor contacts

namespace slyforge::commands::atlasApi {
namespace {
namespace api = ::sly::atlas;
constexpr unsigned residentLimit = 2;
// The texture cache is scoped to this map. The guest supplies an approved
// package image handle only, never raw texture IDs or paths.
struct Art {
    uint64_t handle{};
    GLuint texture{};
    unsigned width{}, height{};
    assetApi::Bytes pixels;
    ~Art() { if (texture) GlDeleteTexture(texture); }

    bool upload() {
        if (texture) return true;
        if (pixels.empty()) return false;
        texture=GlNewTexture(width,height,GL_LINEAR,true);
        if (!texture) return false;
        if (const auto* packets=PpacketsTex()) {
            packets->uploadTexture(texture,0,0,0,0,width,height,pixels.data());
            packets->generateMipmaps(texture);
        } else {
            glTexSubImage2D(GL_TEXTURE_2D,0,0,0,width,height,GL_RGBA,GL_UNSIGNED_BYTE,pixels.data());
            glGenerateMipmap(GL_TEXTURE_2D);
        }
        assetApi::Bytes{}.swap(pixels);
        return true;
    }
};
struct Passage {
    unsigned phase{}, slot{};
    float time{}, duration{}, approach{}, yaw{};
    glm::vec2 start{}, tangent{};
    glm::vec3 from{};
    std::array<glm::vec3,5> walk{};
    float travelled{},length{};
};
struct MapInstance {
    sly::ship::Handling tuning{};
    unsigned patrols{}, registered{};
    api::Patrol lanes[api::MaxPatrols]{};
    Passage voyage;
    bool anchored{};
    bool repairButton{}, repairing{};
    bool refreshCrew{}, hasDeckView{};
    float deckPan{};
    LO* cabinShip{};
    LO* room{};
    int returningCaptain{}, previousCaptain{};
    int cabinFrame{};
    WorldTile crossing;
    float departure{};
    glm::vec2 outward{};
    DockPlacement berth[api::Capacity]{};
    api::Harbour designs[api::Capacity]{};
    std::array<HarbourArt,api::Capacity> art{};
    Clearance water[api::Capacity];
    Art images[5]; // two optional localized HUD sheets alongside the map art
    Owner owner{};
    SW* world{};
    uint32_t serial{};
    uint64_t handle{};
    api::Map map{};
    api::Plot plot{};
    ~MapInstance() {
        for (unsigned i=0;owner && i<map.count;++i) {
            tiles[i].clear();
            if (record[i]>0) ReleasePcGeometrySource(record[i]);
        }
    }
    api::State state{};
    int record[api::Capacity]{};
    WorldTile tiles[api::Capacity];
    bool current() const { return world && g_psw==world && world->serial==serial; }
};
// The scene and its collision tables are global. Only one reviewed module
// can own the map. A stale ticket from another session never grants access.
std::unique_ptr<MapInstance> current;
WorldTile moored;
int seaRecord=-1;
bool allowed(const Session& s) {
    constexpr uint32_t rights=LevelWrite|PhysicsWrite, base=WorldRead|PlayerRead|EntityRead;
    return (s.rights&rights)==rights && (s.base&base)==base;
}
bool code(const char (&name)[16]) {
    if (name[0]<'a' || name[0]>'z') return false;
    bool end=false;
    for (char c : name) {
        if (!c) { end=true; continue; }
        if (end || !((c>='a'&&c<='z') || (c>='0'&&c<='9') || c=='_')) return false;
    }
    return end;
}
bool valid(const api::Map& map) {
    if (map.version<1 || map.version>4 || !map.count || map.count>api::Capacity || !code(map.base)) return false;
    auto coord=[](int v){return v>=-20000 && v<=20000;};
    for (unsigned i=0;i<map.count;++i) {
        const auto& r=map.regions[i];
        if (!code(r.source) || !std::strcmp(r.source,map.base) ||
            !coord(r.x) || !coord(r.y) || !coord(r.centerX) || !coord(r.centerY) ||
            r.z < -1000 || r.z > 1000 || r.radius < 100 || r.radius > 5000) return false;
        for (unsigned j=0;j<i;++j)
            if (!std::strcmp(r.source,map.regions[j].source)) return false;
    }
    return true;
}
Status readMap(const void* p,size_t size,const Session& s,api::Map& map,unsigned& patrols) {
    if (size!=sizeof(api::Map) && size!=sizeof(api::PatrolMap)) return Status::Invalid;
    std::memcpy(&map,p,sizeof map);
    if (!valid(map)) return Status::Invalid;
    patrols=0;
    if (size==sizeof(api::PatrolMap)) {
        std::memcpy(&patrols,static_cast<const uint8_t*>(p)+sizeof map,sizeof patrols);
        if (!patrols || patrols>api::MaxPatrols || map.version!=4) return Status::Invalid;
        if (!(s.rights&AiWrite)) return Status::Denied;
    }
    return Status::Ok;
}
bool validPlot(const void* data, size_t size) {
    if (!data || size<24 || size>sizeof(api::Plot)) return false;
    api::Plot plot{};
    std::memcpy(&plot,data,size);
    if (plot.count>api::MaxMarks || plot.reserved || size!=24+sizeof(api::Mark)*plot.count) return false;
    unsigned images=0, sprites=0;
    auto point=[](int x,int y){return x>=0 && y>=0 && x<=640 && y<=448;};
    for (unsigned i=0;i<plot.count;++i) {
        const auto& m=plot.marks[i];
        if (!point(m.x,m.y) || !(m.rgba&255)) return false;
        if (m.c==-1 || m.c==-4 || m.c==-5) {
            if (m.c==-5) {
                unsigned columns=unsigned(m.d)>>10, rows=(m.d>>6)&15, frame=m.d&63;
                if (!plot.sheetHandle || columns>8 || rows>8 || frame>=columns*rows) return false;
                ++sprites;
            }
            if (m.c==-4 && (!plot.imageHandle || ++images!=1)) return false;
            if (m.a<=0 || m.b<=0 || !point(m.x+m.a,m.y+m.b)) return false;
        } else if (m.c==-2) {
            if (!point(m.a,m.b) || m.d<1 || m.d>48) return false;
        } else if (m.c==-3) {
            if (m.a<1 || m.a>224 || m.b<0 || m.b>m.a) return false;
        } else if (!point(m.a,m.b) || !point(m.c,m.d)) return false;
    }
    return images==unsigned(plot.imageHandle!=0) && bool(sprites)==bool(plot.sheetHandle);
}
bool owns(Owner owner, const void* p) {
    uint64_t handle{};
    std::memcpy(&handle,p,sizeof handle);
    return current && current->owner==owner && current->current() && current->handle==handle;
}
LO* trialShip() {
    // Look up the live player vessel again on every call. Ships can despawn
    // even while their world remains mounted.
    if (!g_psw) return nullptr;
    auto* player=PloPoCurrent(g_psw);
    if (!player) return nullptr;
    if (FShip3(player)) return player;
    for (auto* object:g_psw->mpcidaplo[0x58])
        if (object && object->fInWorld && PloShipOwner3(object)==player && NShipMode3(object)==4)
            return object;
    return nullptr;
}
unsigned nearby(const MapInstance& a, glm::vec2 pos, float& distance) {
    if (a.map.version<2) return 0;
    unsigned slot=0;
    float best=155.f;
    for (unsigned i=0;i<a.map.count;++i) {
        if (!(a.state.ready&(1u<<i))) continue;
        glm::vec3 shore;
        if (!a.tiles[i].shore(shore)) continue;
        const auto& b=a.berth[i];
        auto d=pos-glm::vec2(b.x,b.y);
        float len=glm::length(d);
        const auto radius=a.designs[i].dockRadiusCm;
        if (radius && len>radius*.01f) continue;
        if (len>=best || glm::dot(d,glm::vec2(b.outX,b.outY)) < -.5f) continue;
        best=len; slot=i+1;
    }
    if (slot) distance=best;
    return slot;
}
Status checkControl(Owner owner,const Session& s,const void* p,size_t size,bool apply) {
    if (!(s.rights&PlayerWrite)) return Status::Denied;
    if (size!=sizeof(sly::ship::Request) && size!=sizeof(sly::ship::Tune)) return Status::Invalid;
    if (!owns(owner,p)) return Status::Stale;
    if (size==sizeof(sly::ship::Tune)) {
        sly::ship::Tune input;
        std::memcpy(&input,p,sizeof input);
        const auto& h=input.handling;
        auto within=[](float x,float a,float b){return x>=a && x<=b;};
        if (input.request.deck!=9 || input.request.reserved ||
            !within(h.speed,4,30) || !within(h.reverse,0,10) ||
            !within(h.acceleration,.25f,2) || !within(h.brake,.25f,2) ||
            !within(h.drag,.25f,2) || !within(h.helm,.5f,1.5f) ||
            !within(h.roll,0,1.5f) || !within(h.reaction,.5f,3)) return Status::Invalid;
        if (!(s.rights&AiWrite) && h.reaction!=1.f) return Status::Denied;
        if (apply) {
            current->tuning=h;
            std::printf("atlas: ship handling speed=%.1f reverse=%.1f brake=%.2f helm=%.2f\n",
                        h.speed,h.reverse,h.brake,h.helm);
        }
        return Status::Ok;
    }
    sly::ship::Request req;
    std::memcpy(&req,p,sizeof req);
    if (req.deck>8 || (req.deck==4 ? req.reserved<24 || req.reserved>26 :
                       (req.deck==8 || req.deck==5) ? req.reserved>1 : req.reserved!=0))
        return Status::Invalid;
    auto* vessel=trialShip();
    float helm[3], forward[3];
    if (!vessel || !GetShipHelm3(vessel,helm,forward)) return Status::NotReady;
    auto& a=*current;
    auto& v=a.voyage;
    if (req.deck==8) {
        if (a.anchored || a.room || v.phase || a.departure>0.f || FMenuShown() ||
            FShopShown() || g_transition.fPending || NShipMode3(vessel)!=2)
            return Status::NotReady;
        return FireTrialBroadside3(vessel,req.reserved,apply) ? Status::Ok : Status::NotReady;
    }
    if (req.deck==7) {
        if (!a.anchored || a.room || v.phase || a.departure>0.f || FMenuShown() ||
            FShopShown() || g_transition.fPending || NShipMode3(vessel)!=4)
            return Status::NotReady;
        return RepairTrialShip3(vessel,apply) ? Status::Ok : Status::NotReady;
    }
    if (req.deck==5) {
        // The player can abandon an approach until the gangway is in use.
        if (v.phase>=2 || NShipMode3(vessel)!=2) return Status::Conflict;
        if (apply) {
            if (!SetShipDeckControl3(vessel,true)) return Status::Conflict;
            a.anchored=true;
            a.repairButton=req.reserved==1;
            a.repairing=false;
            a.hasDeckView=false;
            a.departure=0;
            v={};
        }
        return Status::Ok;
    }
    if (req.deck==6) {
        auto* room=TrialCabin3(vessel);
        auto* captain=PloShipOwner3(vessel);
        if (!room || !captain || a.room || v.phase || a.departure>0.f || !NearShipHelm3(vessel)
            || FMenuShown() || FShopShown() || g_transition.fPending) return Status::NotReady;
        if (apply) {
            a.room=room;
            a.cabinShip=vessel;
            a.previousCaptain=captain->oid;
            a.returningCaptain=0;
            a.cabinFrame=g_iframeMain;
            if (!EnterTrialCabin3(vessel,room)) {
                a.room=a.cabinShip=nullptr;
                return Status::Conflict;
            }
            a.anchored=true;
            a.refreshCrew=true;
            a.hasDeckView=false;
            std::printf("atlas: safehouse ship=%d room=%d captain=%d frame=%d\n",
                        vessel->oid,room->oid,captain->oid,g_iframeMain);
        }
        return Status::Ok;
    }
    if (req.deck==3) {
        if (v.phase!=1) return Status::Conflict;
        if (apply) v={};
        return Status::Ok;
    }
    // Let the reloaded module re-bind the wheel on the first frame.
    // Without this the native helm cannot execute the departure pilot.
    if (v.phase || (a.departure>0.f && req.deck!=0)) return Status::Conflict;
    if (req.deck==4) {
        if (!slyforge::crew::available(int(req.reserved))) return Status::Conflict;
        if (NShipMode3(vessel)!=2 || !NearShipHelm3(vessel)) return Status::NotReady;
        if (apply && !SwitchTrialHelm3(vessel,int(req.reserved))) return Status::Conflict;
        if (apply) a.refreshCrew=true;
        return Status::Ok;
    }
    if (req.deck==2) {
        if (NShipMode3(vessel)!=2 || !NearShipHelm3(vessel)) return Status::NotReady;
        const auto pos=glm::vec2(PxfObj(static_cast<ALO*>(vessel))->matWorld[3])*.01f;
        float dist{};
        unsigned slot=nearby(a,pos,dist);
        if (!slot || !slyforge::port::detail::lookup(a.record[slot-1])) return Status::NotReady;
        if (apply) {
            v={}; v.phase=1; v.slot=slot; v.start=pos;
            v.duration=std::clamp(dist*.049f,3.8f,7.6f);
            auto speed=glm::vec2(VelAloPos(static_cast<ALO*>(vessel)))*.01f;
            v.tangent=speed*std::min(v.duration,dist/std::max(1.f,glm::length(speed)));
            std::printf("atlas: approach %s distance=%.2f duration=%.2f\n",a.map.regions[slot-1].source,dist,v.duration);
        }
        return Status::Ok;
    }
    if (apply) {
        const auto* actor=PloShipOwner3(vessel);
        const bool joining=actor && (!actor->fInWorld || actor->fRemoved);
        if (!SetShipDeckControl3(vessel,req.deck!=0)) return Status::Conflict;
        if (joining) a.refreshCrew=true;
        a.anchored=false;
    }
    return Status::Ok;
}
Status bindImage(MapInstance& a,const Session& s,uint64_t id) {
    if (!(s.rights&AssetsRead)) return Status::Denied;
    const assetApi::Decoded* data;
    const sly::assets::Info* info;
    const assetApi::Bytes* file;
    if (!s.assets.view(id,data,info,file)) return Status::Stale;
    if (info->role!=sly::assets::Image || !info->width || !info->height ||
        info->width>1024 || info->height>1024 ||
        data->rgba.size()!=info->width*info->height*4) return Status::Invalid;
    for (auto& art:a.images) if (art.handle==id) return Status::Ok;
    for (auto& art:a.images) if (!art.handle) {
        art.width=info->width;
        art.height=info->height;
        art.pixels=data->rgba;
        art.handle=id;
        std::printf("atlas: chart image %ux%u\n",art.width,art.height);
        return Status::Ok;
    }
    return Status::Limit;
}
}
static Status route(Owner owner,const Session& s,const void* bytes,bool apply) {
    if (!(s.rights&AiWrite)) return Status::Denied;
    api::Patrol plan;
    std::memcpy(&plan,bytes,sizeof plan);
    if (!current || !current->current() || current->owner!=owner ||
        current->handle!=plan.owner) return Status::Stale;
    if (plan.slot>=current->patrols || plan.count<3 || plan.count>api::MaxWaypoints) return Status::Invalid;
    if (current->lanes[plan.slot].owner) return Status::Conflict;
    for (unsigned i=0;i<plan.count;++i) {
        const auto& p=plan.points[i];
        const auto& q=plan.points[(i+1)%plan.count];
        if (p.x < -5150 || p.x>5150 || p.y < -5150 || p.y>5150) return Status::Invalid;
        const float span=std::hypot(float(p.x)-q.x,float(p.y)-q.y);
        if (span<12.f || span>15000.f) return Status::Invalid;
    }
    if (apply) {
        current->lanes[plan.slot]=plan;
        if (++current->registered==current->patrols)
            std::printf("atlas: %u patrol routes registered\n",current->registered);
    }
    return Status::Ok;
}
// A kit can be bound once, before the first harbour. Validate both when
// enqueuing and committing. Never retain a handle or a guest-owned buffer.
static bool modelSize(size_t n) {
    return n==sizeof(api::HarbourModels) || n==sizeof(api::HarbourSurfaces);
}
static Status bindModels(Owner owner,const Session& session,const void* bytes,size_t size,bool apply) {
    if (!modelSize(size)) return Status::Invalid;
    api::HarbourSurfaces finish{};
    std::memcpy(&finish,bytes,size);
    const auto& models=finish.models;
    if (!(session.rights&AssetsRead) || !(session.rights&AssetsWrite)) return Status::Denied;
    if ((finish.rampSectionCm && (finish.rampSectionCm<100 || finish.rampSectionCm>2000)) ||
        finish.wetBandCm>500) return Status::Invalid;
    for (const auto rgb:finish.tint) if (rgb>0xffffff) return Status::Invalid;
    if (!current || !current->current() || current->owner!=owner ||
        current->handle!=models.owner) return Status::Stale;
    if (current->map.version<4) return Status::Invalid;
    if (current->art[0]) return Status::Conflict;
    for (const auto& design:current->designs) if (design.owner) return Status::Conflict;
    auto kit=apply?std::make_shared<harbour::Models>():nullptr;
    unsigned count=0;
    size_t pixelCount=0;
    for (unsigned i=0;i<=harbour::Models::Ramp;++i) {
        const auto id=i==harbour::Models::Ramp?models.gangway:models.piece[i];
        if (!id) continue;
        const assetApi::Decoded* data{};
        const sly::assets::Info* info{};
        const assetApi::Bytes* file{};
        if (!session.assets.view(id,data,info,file)) return Status::Stale;
        if (info->role!=sly::assets::Model || !info->parts || !info->triangles) return Status::Invalid;
        if (info->parts>32 || info->vertices>4096 || info->triangles>4096) return Status::Limit;
        for (int k=0;k<3;++k) if (!(info->min[k]>=-2.f && info->max[k]<=2.f)) return Status::Invalid;
        ++count;
        if (!apply) continue;
        try {
            cane::editor::model::Scene glb;
            std::vector<cane::editor::model::RestNode> nodes;
            std::string error;
            if (!cane::editor::model::loadPackageRestGlb(*file,glb,nodes,error)) return Status::Invalid;
            if (glb.materials.size()>32) return Status::Limit;
            for (const auto& image:glb.images) pixelCount+=image.rgba.size()/4;
            if (pixelCount>4*1024*1024) return Status::Limit;
            kit->entries[i]=sly3::BuildPackageModel(glb);
        } catch(const std::exception& e) {
            std::fprintf(stderr,"atlas: bad harbour model %u: %s\n",i,e.what());
            return Status::Invalid;
        }
    }
    if (!count) return Status::Invalid;
    if (apply) {
        kit->rampSectionCm=finish.rampSectionCm;
        kit->wetBandCm=finish.wetBandCm;
        for(unsigned i=0;i<current->map.count;++i) {
            // Share geometry and images. Each port keeps its own light
            // colour for both the streamed island and the native world.
            auto local=std::make_shared<harbour::Models>(*kit);
            if(finish.tint[i]) local->tint=finish.tint[i];
            current->art[i]=std::move(local);
        }
        std::printf("atlas: bound %u package models (%zu texels)\n",count,pixelCount);
    }
    return Status::Ok;
}
static bool harbourSize(size_t n) {
    return n==sizeof(api::Harbour) || n==sizeof(api::LinkedHarbour) ||
           n==offsetof(api::Harbour,yawDegrees);
}
static Status layout(Owner owner,const void* bytes,size_t size,bool apply) {
    api::Harbour plan{};
    if (!harbourSize(size)) return Status::Invalid;
    std::memcpy(&plan,bytes,std::min(size,sizeof plan));
    if (plan.yawDegrees < -180 || plan.yawDegrees > 180 ||
        plan.landingTurnDegrees < -180 || plan.landingTurnDegrees > 180 ||
        (plan.dockRadiusCm && (plan.dockRadiusCm<1000 || plan.dockRadiusCm>15500)))
        return Status::Invalid;
    if (!current || !current->current() || current->owner!=owner ||
        current->handle!=plan.owner) return Status::Stale;
    if (current->map.version<3 || plan.slot>=current->map.count || plan.count>40)
        return Status::Invalid;
    api::Passage approach{};
    if (size==sizeof(api::LinkedHarbour)) {
        std::memcpy(&approach,static_cast<const uint8_t*>(bytes)+sizeof plan,sizeof approach);
        const auto& a=approach;
        const auto& hub=current->map.regions[plan.slot];
        if (current->map.version<4 || !code(a.level) || a.level[0]!=hub.source[0] ||
            std::strcmp(a.level+1,"_intro") || !std::strcmp(a.level,hub.source) ||
            g_disc.IworldFromName(a.level)<=0 || a.mouthX < -1000000 || a.mouthX>1000000 ||
            a.mouthY < -1000000 || a.mouthY>1000000 || a.quayZ < -100000 || a.quayZ>100000 ||
            a.waterZ<a.quayZ-850 || a.waterZ>a.quayZ-100 ||
            std::hypot(float(a.axisX),float(a.axisY))<100.f ||
            a.cutStart<150 || a.cutEnd<a.cutStart+50 || a.cutEnd>a.cutStart+600 ||
            a.halfWidth<130 || a.halfWidth>430 || a.height<225 || a.height>600 ||
            a.quayDistance<a.cutEnd || a.quayDistance>3600 ||
            a.shipDistance<a.quayDistance+1650 || a.shipDistance>a.quayDistance+4000 ||
            a.shipRight < -1800 || a.shipRight>1800 || std::abs(int(a.floorRise))>a.cutStart/4 ||
            !a.seal || !a.cliff || !a.stone || a.seal==a.cliff) return Status::Invalid;
        if (a.pathHalfWidth) {
            const float length=std::hypot(float(a.endRight-a.pathRight),float(a.pathEnd-a.pathStart));
            if (a.pathHalfWidth<80 || a.pathHalfWidth>250 || a.apron<100 || a.apron>600 ||
                a.pathStart < -4200 || a.pathEnd>0 || a.pathEnd<a.pathStart+250 ||
                std::abs(int(a.pathRight))>2500 || std::abs(int(a.endRight))>1250 ||
                std::abs(a.endZ-a.quayZ)>100 || std::abs(int(a.endZ)-a.pathZ)>.70f*length)
                return Status::Invalid;
        }
    }
    // A natural deep-water quay may need a surveyed landing without
    // authorizing any changes to the island's terrain or collision.
    if(plan.halfWidth || plan.offshoreX || plan.offshoreY || plan.groundZ) {
        const float gap=std::hypot(float(plan.offshoreX),float(plan.offshoreY));
        if(gap<1400 || gap>6000 || plan.groundZ<40 || plan.groundZ>1200)
            return Status::Invalid;
        if(plan.halfWidth && (plan.halfWidth<1000 || plan.halfWidth>4000 ||
            plan.start < -gap+100.f || plan.length>45000 || plan.start>=int(plan.length) ||
            !plan.landscape[0]))
            return Status::Invalid;
    }
    if(plan.proxyMinX || plan.proxyMinY || plan.proxyMaxX || plan.proxyMaxY) {
        if(!plan.halfWidth || plan.proxyMinX < -int(plan.halfWidth) || plan.proxyMaxX>int(plan.halfWidth) ||
           plan.proxyMinY<std::max(int(plan.start),0) || plan.proxyMaxY>plan.length ||
           plan.proxyMinX>=plan.proxyMaxX || plan.proxyMinY>=plan.proxyMaxY ||
           plan.proxyMaxX-plan.proxyMinX>1500 || plan.proxyMaxY-plan.proxyMinY>1500) return Status::Invalid;
    }
    if (current->designs[plan.slot].owner) return Status::Conflict;
    for (unsigned j=0;j<plan.count;++j) {
        const auto& p=plan.pieces[j];
        if (p.kind>api::Beacon || p.degrees < -360 || p.degrees>360 ||
            !p.width || !p.depth || !p.height || p.width>25000 ||
            p.depth>25000 || p.height>15000) return Status::Invalid;
    }
    if (apply) {
        current->designs[plan.slot]=plan;
        if (current->map.version>=4)
            slyforge::port::registerHarbour(current->record[plan.slot],current->map.regions[plan.slot],plan,approach,current->art[plan.slot]);
        std::printf("atlas: harbour %s pieces=%u\n",current->map.regions[plan.slot].source,plan.count);
    }
    return Status::Ok;
}

bool inCabin(const LO* room) {
    return room && current && current->current() && current->room==room;
}
bool takeCrewRefresh(const SW* world) {
    if (!current || !current->refreshCrew || current->world!=world || !current->current()) return false;
    // The safehouse script removes the crew and seats them on the next step.
    // Wait for those actual objects rather than scanning the empty room.
    if (current->room) {
        for (int id : {slyforge::crew::sly,slyforge::crew::bentley,slyforge::crew::murray}) {
            if (!slyforge::crew::seated(id)) continue;
            const auto* actor=slyforge::crew::resolve(current->world,id);
            if (!actor || !actor->fInWorld || actor->paloParent!=current->room) return false;
        }
    }
    current->refreshCrew=false;
    return true;
}
void deckInput(const LO* player,float& pan,uint32_t& buttons) {
    if (!player || !current || !current->anchored || current->room || current->voyage.phase ||
        !current->current() || PloPoCurrent(current->world)!=player) return;
    auto* ship=trialShip();
    if (!ship || PloShipOwner3(ship)!=player || NShipMode3(ship)!=4) return;
    if (current->repairButton) {
        // Only filter the avatar's pad. The guest still reads the original
        // input. Swallow the entire hold even if the last plank is repaired.
        constexpr uint32_t triangle=0x10;
        if (!(buttons&triangle)) current->repairing=false;
        else {
            int port{},starboard{},maxPort{},maxStarboard{};
            if (FShipHp3(ship,&port,&starboard,&maxPort,&maxStarboard) &&
                (port<maxPort || starboard<maxStarboard)) current->repairing=true;
            if (current->repairing) buttons &= ~triangle;
        }
    }
    if (current->hasDeckView) pan=current->deckPan;
    else {
        float helm[3], forward[3];
        if (GetShipHelm3(ship,helm,forward)) pan=std::atan2(forward[1],forward[0]);
    }
}
bool chooseCabinCrew(const LO* room,int oid) {
    if (!inCabin(room) || !slyforge::crew::available(oid) || !slyforge::crew::resolve(current->world,oid)) return false;
    // Let the normal room state machine, including the computer, own input.
    // Complete the transfer after the native player iteration has finished.
    current->returningCaptain=oid;
    return true;
}

Status prepare(Owner owner, const Session& s, uint32_t op, const void* p, uint32_t size,
               std::vector<uint8_t>& bytes) {
    if (!allowed(s)) return Status::Denied;
    if (!p) return Status::Invalid;
    if (op==sly::ship::Control) {
        auto check=checkControl(owner,s,p,size,false);
        if (check!=Status::Ok) return check;
    } else if (op==api::Draw) {
        if (!(s.base&UiDraw)) return Status::Denied;
        if (!current || current->owner!=owner || !current->current()) return Status::Stale;
        if (!validPlot(p,size)) return Status::Invalid;
    } else if (op==api::Unmount) {
        if (size!=sizeof(uint64_t)) return Status::Invalid;
        if (!owns(owner,p)) return Status::Stale;
    } else if (op==api::Mount && modelSize(size)) {
        auto result=bindModels(owner,s,p,size,false);
        if (result!=Status::Ok) return result;
    } else if (op==api::Mount && size==sizeof(api::Patrol)) {
        auto result=route(owner,s,p,false);
        if (result!=Status::Ok) return result;
    } else if (op==api::Mount && harbourSize(size)) {
        auto result=layout(owner,p,size,false);
        if (result!=Status::Ok) return result;
    } else {
        if (op!=api::Mount) return Status::Invalid;
        api::Map map;
        unsigned patrols{};
        auto result=readMap(p,size,s,map,patrols);
        if (result!=Status::Ok) return result;
        if (g_disc.SzWorldElf(g_transition.iwrecCur)!=map.base) return Status::NotReady;
        if (current && current->current()) return Status::Conflict;
    }
    auto data=static_cast<const uint8_t*>(p);
    bytes.assign(data,data+size);
    return Status::Ok;
}
Status commit(Owner owner, const Session& s, uint32_t op, const std::vector<uint8_t>& bytes, uint64_t ticket) {
    if (!allowed(s)) return Status::Denied;
    if (op==sly::ship::Control) return checkControl(owner,s,bytes.data(),bytes.size(),true);
    if (op==api::Draw) {
        if (!(s.base&UiDraw)) return Status::Denied;
        if (!current || current->owner!=owner || !current->current()) return Status::Stale;
        if (!validPlot(bytes.data(),bytes.size())) return Status::Invalid;
        uint64_t handles[2]{};
        std::memcpy(handles,bytes.data()+8,sizeof handles);
        for (auto image:handles) if (image) {
            auto result=bindImage(*current,s,image);
            if (result!=Status::Ok) return result;
        }
        std::memcpy(&current->plot,bytes.data(),bytes.size());
        return Status::Ok;
    }
    if (op==api::Unmount) {
        if (bytes.size()!=sizeof(uint64_t) || !owns(owner,bytes.data())) return Status::Stale;
        release(owner);
        return Status::Ok;
    }
    if (op==api::Mount && modelSize(bytes.size())) return bindModels(owner,s,bytes.data(),bytes.size(),true);
    if (op==api::Mount && bytes.size()==sizeof(api::Patrol)) return route(owner,s,bytes.data(),true);
    if (op==api::Mount && harbourSize(bytes.size())) return layout(owner,bytes.data(),bytes.size(),true);
    if (op!=api::Mount) return Status::Invalid;
    if (current && current->current()) return Status::Conflict;
    auto next=std::make_unique<MapInstance>();
    auto result=readMap(bytes.data(),bytes.size(),s,next->map,next->patrols);
    if (result!=Status::Ok) return result;
    if (!g_psw || g_disc.SzWorldElf(g_transition.iwrecCur)!=next->map.base) return Status::Stale;
    next->world=g_psw;
    next->serial=g_psw->serial;
    next->handle=ticket;
    for (unsigned i=0;i<next->map.count;++i) {
        auto id=g_disc.IworldFromName(next->map.regions[i].source);
        if (id<=0 || id==g_transition.iwrecCur) return Status::Invalid;
        next->record[i]=id;
    }
    if (next->map.version==4) {
        constexpr uint32_t needed=PlayerWrite|SaveRead|SaveWrite;
        if ((s.rights&needed)!=needed || std::strcmp(next->map.base,"p_at_sea") ||
            !slyforge::voyage::begin(s.storage.filename().string())) return Status::Denied;
    }
    next->owner=owner;
    std::printf("atlas: mounted %u regions on %s\n",next->map.count,next->map.base);
    current=std::move(next);
    return Status::Ok;
}
Status inspect(Owner owner, const Session& s, uint32_t op, const void* p, uint32_t n, void* out, uint32_t m) {
    if (!allowed(s)) return Status::Denied;
    if (!p || !out || n!=sizeof(uint64_t)) return Status::Invalid;
    if (!owns(owner,p)) return Status::Stale;
    if (op==sly::ship::Inspect) {
        if (m!=sizeof(sly::ship::State) && m!=120 && m!=108 && m!=104 && m!=68) return Status::Invalid;
        auto* vessel=trialShip();
        sly::ship::State state{};
        for (unsigned i=0;i<current->map.count;++i) {
            const int chapter=slyforge::voyage::episodeFor(current->map.regions[i].source);
            if (slyforge::voyage::open(chapter)) state.openPorts|=1u<<i;
            if (chapter>=0 && chapter==slyforge::voyage::nextEpisode()) state.storyPort=i+1;
        }
        for (int id=24;id<=26;++id) if (slyforge::crew::available(id)) state.crewMask|=1u<<(id-24);
        if (current->room && PloPoCurrent(current->world)==current->room && m>=108) {
            state.mode=5;
            const int shown=OidSafeHouseShown(current->room,nullptr);
            state.skipper=shown>=24 && shown<=27 ? shown : current->previousCaptain;
            state.phase=(FShopShown() || FMenuShown())?1u:0u;
            std::memcpy(out,&state,m);
            return Status::Ok;
        }
        if (!vessel || !GetShipHelm3(vessel,state.helm,state.forward)) return Status::NotReady;
        auto* actor=static_cast<ALO*>(PloShipOwner3(vessel));
        auto* ship=static_cast<ALO*>(vessel);
        auto center=PosAloCenter(ship), velocity=VelAloPos(ship);
        auto player=actor && actor->fInWorld ? PosAloCenter(actor) : center;
        state.mode=unsigned(NShipMode3(vessel));
        state.skipper=actor ? actor->oid : 0;
        for (int i=0;i<3;++i) {
            state.center[i]=center[i];
            state.velocity[i]=velocity[i];
            state.player[i]=player[i];
        }
        state.nearHelm=NearShipHelm3(vessel);
        FShipHp3(vessel,&state.hull[0],&state.hull[1],&state.maxHull[0],&state.maxHull[1]);
        const auto& v=current->voyage;
        state.phase=v.phase;
        state.slot=v.phase?v.slot:current->departure>0.f?0:nearby(*current,glm::vec2(PxfObj(ship)->matWorld[3])*.01f,state.distance);
        if (state.slot) {
            const auto& b=current->berth[state.slot-1];
            state.out[0]=b.outX; state.out[1]=b.outY;
            state.dock[0]=b.x*100.f; state.dock[1]=b.y*100.f; state.dock[2]=b.height*100.f;
            state.progress=std::min(v.phase==1?v.approach:v.time,1.f);
        }
        std::memcpy(out,&state,m);
        return Status::Ok;
    }
    if (op==api::Inspect && m==sizeof(api::Edition)) {
        const auto region=g_disc.Region();
        const auto edition=region==DISCREGION::Usa ? api::Edition::Usa :
                           region==DISCREGION::Europe ? api::Edition::Europe : api::Edition::Unknown;
        std::memcpy(out,&edition,sizeof edition);
        return Status::Ok;
    }
    if (m!=sizeof(api::State)) return Status::Invalid;
    std::memcpy(out,&current->state,m);
    return Status::Ok;
}
bool ownsMap(Owner owner) {
    return current && current->owner == owner && current->current();
}
const sly::ship::Handling& handling() {
    static constexpr sly::ship::Handling standard{};
    return current && current->current() ? current->tuning : standard;
}
// A visual blend around the chart's actual harbours. It is independent of
// tile load latency, the resident limit and the ship's collision state.
int coastAt(float xCm, float yCm, float& influence) {
    influence=0.f;
    if (!current || !current->current()) return -1;
    int record=-1;
    float nearest=.76f;
    for (unsigned i=0;i<current->map.count;++i) {
        const auto& r=current->map.regions[i];
        const float dx=.01f*xCm-r.centerX, dy=.01f*yCm-r.centerY;
        const float d=std::sqrt(dx*dx+dy*dy)/r.radius;
        if (d<nearest) { nearest=d; record=current->record[i]; }
    }
    const float t=std::min(1.f,(.76f-nearest)/.41f);
    influence=t*t*(3.f-2.f*t);
    return record;
}
void release(Owner owner) {
    if (current && current->owner==owner) {
        if (current->patrols && current->current() && !g_transition.fPending)
            UpdateTrialPatrols3(current->world,true);
        if (current->current() && current->room && !g_transition.fPending &&
            PloPoCurrent(current->world)==current->room)
            LeaveTrialCabin3(current->cabinShip,current->room,current->previousCaptain);
        current.reset();
        std::printf("atlas: released\n");
    }
}
bool disembarking(LO* ship) {
    return current && current->current() && current->voyage.phase>=2 && ship==trialShip();
}
namespace {
// Metres, measured at the hull centre. While a tile is loading or has
// failed, its entire surveyed footprint stays closed to approaching AI.
float patrolRoom(const MapInstance& a,glm::vec2 p) {
    float room=500.f;
    for (unsigned i=0;i<a.map.count;++i) {
        const auto& r=a.map.regions[i];
        const float d=glm::length(p-glm::vec2(r.centerX,r.centerY));
        if (!(a.state.ready&(1u<<i))) {
            room=std::min(room,d-832.f);
            continue;
        }
        // Keep the arrival lane clear even at otherwise navigable berths.
        room=std::min(room,std::min(d-64.f,a.water[i].patrolRoom(p)));
    }
    return room;
}
}

bool clearPatrolStart(glm::vec2 p,glm::vec2 bow) {
    if (!current || !current->current() || !current->patrols || !(glm::length(bow)>.0001f)) return false;
    p*=.01f;
    if (!std::isfinite(p.x+p.y+bow.x+bow.y)) return false;
    bow=glm::normalize(bow);
    // Native paths are bidirectional. Keep enough room on both sides
    // of a new ship to put the rudder over before its first update.
    for (int i=-10;i<=10;++i)
        if (patrolRoom(*current,p+bow*(8.f*i))<48.f) return false;
    return true;
}

namespace {
glm::vec2 node(const api::Patrol& route,unsigned n) {
    const auto& p=route.points[n%route.count];
    return {float(p.x),float(p.y)};
}
}

// Original patrols still populate distant open water. Do not select an
// original loop that cuts through an island, even when it is off-screen.
bool patrolRouteClear(glm::vec2 p) {
    if (!current || !current->current()) return false;
    return patrolRoom(*current,p*.01f)>60.f;
}

bool patrolSpawn(glm::vec2 player, unsigned taken, glm::vec2& position,
                 glm::vec2& heading, Lookout& path) {
    if (!current || !current->current()) return false;
    auto& a=*current;
    float best=960.f;
    player*=.01f;
    for (unsigned i=0;i<a.patrols;++i) {
        if (taken&(1u<<i)) continue;
        const auto& lane=a.lanes[i];
        for (unsigned j=0;j<lane.count;++j) {
            const auto from=node(lane,j), delta=node(lane,j+1)-from;
            const int samples=std::max(1,int(glm::length(delta)/40.f));
            for (int k=0;k<samples;++k) {
                const auto p=from+delta*((float(k)+.5f)/samples);
                const float dist=glm::length(p-player);
                if (dist>=best || dist<180.f ||
                    (dist<320.f && FInsideCmPlanes(&g_cm,glm::vec3(p*100.f,0.f),4000.f))) continue;
                if (!clearPatrolStart(p*100.f,delta)) continue;
                bool crowded=false;
                for (auto* ship:a.world->mpcidaplo[0x58])
                    if (ship && ship->fInWorld && !ship->fRemoved &&
                        glm::length(glm::vec2(PosLoWorld(ship))*.01f-p)<130.f)
                        { crowded=true; break; }
                if (crowded) continue;
                best=dist;
                position=p*100.f;
                heading=glm::normalize(delta);
                path.route=int(i);
                path.leg=j;
            }
        }
    }
    return path.route>=0;
}

bool patrolCourse(Lookout& l,glm::vec2 p,glm::vec2& towards) {
    if (l.route<0 || !current || !current->current() || unsigned(l.route)>=current->patrols) return false;
    const auto& lane=current->lanes[l.route];
    if (!lane.count) return false;
    p*=.01f;
    // Keep progress local to the current leg. Only a pursuit or a long
    // detour warrants looking for the closest re-entry on the whole loop.
    float best=1e9f;
    auto project=[&](unsigned j) {
        const auto from=node(lane,j), leg=node(lane,j+1)-from;
        const float u=std::clamp(glm::dot(leg,p-from)/glm::dot(leg,leg),0.f,1.f);
        const auto aim=from+leg*u;
        const float dist=glm::length(p-aim);
        if (dist<best) { best=dist; l.leg=j; towards=aim; }
    };
    project(l.leg);
    if (best>90.f) for (unsigned j=0;j<lane.count;++j) project(j);
    const auto end=node(lane,l.leg+1);
    const float left=glm::length(end-towards);
    if (left<24.f && best<60.f) l.leg=(l.leg+1)%lane.count;
    const float look=std::clamp(68.f-best,20.f,68.f);
    if (left<look) {
        // Aim beyond a corner rather than stopping at each point.
        const auto next=node(lane,l.leg+(left<24.f && best<60.f ? 1 : 2))-end;
        towards=end+glm::normalize(next)*std::min(look-left,glm::length(next));
    } else towards+=glm::normalize(end-towards)*look;
    towards-=p;
    return true;
}

bool patrolChase(glm::vec2 start,glm::vec2 target) {
    if (!current || !current->current() || current->anchored || current->room ||
        current->voyage.phase || current->departure>0.f) return false;
    const auto delta=(target-start)*.01f;
    const float length=glm::length(delta);
    if (!(length<360.f)) return false;
    const int steps=std::max(1,int(std::ceil(length/8.f)));
    for (int k=1;k<=steps;++k)
        if (patrolRoom(*current,start*.01f+delta*(float(k)/steps))<42.f) return false;
    return true;
}

bool avoidShore(Lookout& l,glm::vec2 position,glm::vec2 forward,float length,
                float dt,glm::vec2& velocity,float& yaw) {
    if (!current || !current->current() || !current->patrols) return false;
    if (!(dt>0.f && dt<=.25f) || !std::isfinite(position.x+position.y+velocity.x+velocity.y+yaw+length)) {
        velocity={}; yaw=0.f; return true;
    }
    const auto& a=*current;
    const auto p=position*.01f;
    const float speed=glm::length(velocity)*.01f;
    const float hull=std::clamp(.005f*length+4.f,24.f,44.f);
    const float room=patrolRoom(a,p);
    const float range=std::clamp(speed*2.6f+42.f,105.f,360.f);
    l.hold-=dt;
    l.nextScan-=dt;
    if (room>range+hull+16.f && l.hold<=0.f) { l.turn=l.nextScan=0.f; return false; }
    if (l.nextScan<=0.f) {
        l.nextScan=.10f;
        const glm::vec2 side(-forward.y,forward.x);
        auto reach=[&](float angle) {
            const auto v=forward*std::cos(angle)+side*std::sin(angle);
            for (float d=6.f;d<=range;d+=6.f) {
                const float remaining=patrolRoom(a,p+v*d);
                if (remaining<hull+8.f && remaining<=room) return d-6.f;
            }
            return range;
        };
        const float clear=reach(0.f);
        if (clear<range) {
            if (l.hold<=0.f || l.turn==0.f) {
                // Commit to one side so the AI cannot oscillate between
                // equally short detours when its target is behind an island.
                auto score=[&](float sign) {
                    return reach(sign*.52f)+.72f*reach(sign*1.05f)+.4f*reach(sign*1.70f);
                };
                l.turn=score(1.f)>=score(-1.f) ? 1.f : -1.f;
            }
            l.hold=.50f;
            l.speed=std::max(0.f,clear-4.f)*.38f;
        } else if (l.hold<=0.f) l.turn=0.f;
        else l.speed=std::max(l.speed,12.f);
    }
    if (l.turn!=0.f) {
        yaw=l.turn*.66f;
        velocity=forward*(100.f*std::min(speed,l.speed));
    }
    // A final swept check, every physics update, also covers motion between
    // steering scans. The guarded disc encloses the rotating bow and stern.
    const auto step=velocity*(.01f*dt);
    const float span=glm::length(step);
    if (!std::isfinite(span) || span>128.f) { velocity={}; return true; }
    const int steps=std::max(1,int(std::ceil(span)));
    for (int k=1;k<=steps;++k) {
        const float d=patrolRoom(a,p+step*(float(k)/steps));
        if (d<hull+2.f && d<=room) {
            velocity={};
            l.nextScan=0.f;
            return true;
        }
    }
    return l.turn!=0.f;
}

// A fast ship can cross a small docking zone in less than half a second.
// Slow only a vessel headed into the marked channel. Keep the rudder,
// reverse, cross traffic and the choice to dock under player control.
static bool fairwaySpeed(const MapInstance& a, glm::vec2 pos, glm::vec2& velocity) {
    const float speed=glm::length(velocity);
    if (speed<=450.f) return false;
    for (unsigned i=0;i<a.map.count;++i) {
        const auto radius=a.designs[i].dockRadiusCm;
        if (!radius || !(a.state.ready&(1u<<i))) continue;
        const auto& b=a.berth[i];
        const glm::vec2 out(b.outX,b.outY), d=pos-glm::vec2(b.x,b.y);
        const float along=glm::dot(d,out);
        if (along<0.f || along>radius*.01f+135.f ||
            std::abs(d.x*out.y-d.y*out.x)>24.f+.14f*along ||
            glm::dot(velocity,out)>-.5f*speed) continue;
        glm::vec3 floor;
        if (!a.tiles[i].shore(floor)) continue;
        const float range=glm::length(d);
        const float limit=450.f+10.f*range+75.f*std::max(0.f,range-radius*.01f);
        if (speed>limit) {
            velocity*=limit/speed;
            return true;
        }
    }
    return false;
}

bool pilot(LO* ship, glm::vec2 position, glm::vec2 bow, float dt, glm::vec2& velocity,float& yaw) {
    if (!current || !current->current() || current->map.version<2 ||
        ship!=trialShip() || !(dt>0.f && dt<=.25f)) return false;
    auto& a=*current;
    auto& v=a.voyage;
    const glm::vec2 pos=position*.01f;
    if (v.phase>=2) { velocity={}; yaw=0.f; return true; }
    const bool departing=a.departure>0.f;
    const bool slowed=!departing && !a.anchored && !v.phase && fairwaySpeed(a,pos,velocity);
    if (a.anchored) {
        // Ease the real velocity out. Wind and the gun controls must not
        // carry the ship away from someone exploring a streamed shoreline.
        const auto drift=glm::vec2(VelAloPos(static_cast<ALO*>(ship)));
        velocity=glm::length(drift)<4.f ? glm::vec2(0.f) : drift*std::exp(-dt*5.5f);
        yaw=0.f;
    }
    if (departing) {
        const auto out=a.outward;
        const float angle=std::atan2(bow.x*out.y-bow.y*out.x,glm::dot(bow,out));
        yaw=std::clamp(angle*1.6f,-.79f,.79f);
        const float t=1.f-a.departure/3.f;
        velocity=out*(200.f+t*1100.f);
        a.departure=std::max(0.f,a.departure-dt);
    }
    if (v.phase==1) {
        const auto& b=a.berth[v.slot-1];
        const glm::vec2 end(b.x,b.y), out(b.outX,b.outY), axis(-b.outY,b.outX);
        v.time+=dt;
        const float u=std::min(1.f,v.time/v.duration);
        v.approach=u;
        // Ease the last few metres to rest without pushing a close vessel
        // backwards or carrying forward speed into the boarding animation.
        const float bend=a.designs[v.slot-1].dockRadiusCm ?
            std::min(30.f,glm::length(v.start-end)*.6f)*(1.f-u) : 36.f;
        const auto target=glm::mix(v.start,end,u*u*(3.f-2.f*u)) +
            v.tangent*(u*(1.f-u)*(1.f-u)) + out*(bend*u*u*(1.f-u));
        auto drive=target-pos;
        velocity=drive*(100.f/std::max({dt,.08f,glm::length(drive)/42.f}));
        const float angle=std::atan2(bow.x*axis.y-bow.y*axis.x,glm::dot(bow,axis));
        const float goal=std::clamp(angle*2.7f,-.79f,.79f);
        v.yaw+=std::clamp(goal-v.yaw,-dt*1.35f,dt*1.35f);
        yaw=v.yaw;
        if (v.time>v.duration+4.f) {
            std::printf("atlas: interrupted approach %s distance=%.2f angle=%.2f\n",
                        a.map.regions[v.slot-1].source,glm::length(end-pos),angle);
            v={}; velocity={}; yaw=0.f; return true;
        }
        if (u>=1.f && glm::length(end-pos)<.55f && std::abs(angle)<.045f) {
            v.approach=1.1f;
            velocity={}; yaw=0.f; return true;
        }
    }
    // The guest may release the wheel anywhere. Apply identical coast
    // constraints to the coasting hull and an actively steered vessel.
    const auto step=velocity*(.01f*dt);
    for (unsigned i=0;i<a.map.count;++i) {
        if (!(a.state.ready&(1u<<i))) {
            // Do not race a pending coastline upload on a slow disk. Always
            // allow retreat, including after a failed tile load.
            const auto& r=a.map.regions[i];
            const auto offset=pos-glm::vec2(r.centerX,r.centerY);
            const float radius=std::min(832.f,.70f*r.radius);
            if (glm::length(offset+step)<radius && glm::dot(offset,step)<0.f) {
                velocity={};
                return true;
            }
            continue;
        }
        const auto& grid=a.water[i];
        glm::vec2 normal{};
        const float hit=grid.sweep(pos,bow,step,yaw*dt,normal);
        if (hit<=0.f) continue;
        const float towards=glm::dot(velocity,normal);
        if (towards<0.f) velocity-=normal*towards;
        velocity=velocity*.3f+normal*(135.f+hit*55.f);
        // A slide safe against one wall can still drive into the adjacent
        // bank. Check the corrected motion, including yaw, before applying it.
        for (unsigned k=0;k<a.map.count;++k) {
            if (!(a.state.ready&(1u<<k))) continue;
            const auto& other=a.water[k];
            if (other.sweep(pos,bow,{},yaw*dt,normal)>0.f) yaw=0.f;
            if (other.sweep(pos,bow,velocity*(.01f*dt),yaw*dt,normal)>0.f) {
                velocity={}; yaw=0.f; break;
            }
        }
        if (v.phase==1) {
            std::printf("atlas: unsafe approach %s at %.2f %.2f\n",a.map.regions[i].source,pos.x,pos.y);
            v={};
        } else if (std::getenv("SLY3_PORT_TRACE") && towards< -1000.f)
            std::printf("atlas: stopped hull %s at %.2f %.2f\n",a.map.regions[i].source,pos.x,pos.y);
        return true;
    }
    return slowed || a.anchored || departing || v.phase!=0;
}

// Feed the regular movement controller before the physics step. The
// choreography supplies a centre line, each rig owns its gait and stride.
static glm::vec3 footAt(const Passage& v,float distance) {
    for (unsigned j=1;j<v.walk.size();++j) {
        const auto d=v.walk[j]-v.walk[j-1];
        const float span=glm::length(d);
        if (span>0.f && distance<=span) return v.walk[j-1]+d*(distance/span);
        distance-=span;
    }
    return v.walk.back();
}
static bool walkDeck(Passage& v,ACTOR* actor,LO* owner,float dt) {
    // Accelerate out of the helm stance, then brake into the last
    // stride. Anticipate both bends without cutting across the rail.
    const float remaining=std::max(0.f,v.length-v.travelled);
    const float speed=std::min({485.f,115.f+v.time*1280.f,55.f+remaining*4.8f});
    v.travelled=std::min(v.length,v.travelled+speed*dt);
    const auto foot=footAt(v,v.travelled);
    if (slyforge::port::detail::trace() && (g_iframeMain%15==0 || !actor->pxpFloor))
        std::printf("atlas: step frame=%d actor=%d floor=%d kind=%d d=%.1f/%.1f z=%.1f target=%.1f\n",
            g_iframeMain,owner->oid,int(actor->pxpFloor!=nullptr),ActorJumpKind(actor),v.travelled,
            v.length,PosLoWorld(owner).z+actor->vecBase.z,foot.z);
    // The native walk owns heading and gait. Absolute SetStepPos and
    // SetStepRotation detach contacts and repeatedly enter the air pose.
    // Correct just the drift along the surveyed boards like a moving floor.
    const auto p=foot+glm::vec3(0,0,1.f-actor->vecBase.z);
    const glm::vec3 offset=p-PosLoWorld(owner);
    auto& motion=Sort(actor->palo);
    const auto translation=motion.dpos, rotation=motion.drot;
    motion.dpos=offset;
    motion.drot=glm::vec3(0.f);
    ApplyAloDisplacement(actor->palo);
    motion.dpos=translation;
    motion.drot=rotation;
    actor->posFloor+=glm::vec4(offset,0.f);
    SetAloVelocityTo(actor->palo,(footAt(v,std::min(v.length,v.travelled+5.f))-foot)*(speed*.2f));
    if (v.travelled<v.length) return false;
    if (auto* hero=PslyFromLo(owner)) SetSlyState(hero,jts::Stand,-1);
    return true;
}

static Passage uphill;
static uint32_t uphillWorld{};
static LO* boardingOwner(SW* world) {
    auto* b=slyforge::port::berth(world);
    auto* p=b?PloPoCurrent(world):nullptr;
    auto* actor=p?PactorFromLo(p):nullptr;
    if (actor && actor->palo==p && p->oid==b->skipper && p->fInWorld && !p->fRemoved &&
        !g_tasks3.pjobCur && NPoEnabled(p)==1 && !g_transition.fPending) return p;
    uphill={};
    slyforge::port::detail::trip.boarding=false;
    return nullptr;
}
void finishBoarding(SW* world) {
    if (!slyforge::port::detail::trip.boarding || !world || world->serial!=uphillWorld || uphill.length<=0.f) return;
    auto* p=boardingOwner(world);
    if (!p) return;
    const auto dt=std::clamp(g_clock.dt,0.f,.1f);
    uphill.time+=dt;
    auto* actor=PactorFromLo(p);
    if (walkDeck(uphill,actor,p,dt)) {
        SetAloVelocityTo(actor->palo,glm::vec3(0));
        slyforge::port::detail::trip.boarding=false;
        uphill={};
    }
}
void guideActor(SW* world) {
    if (slyforge::port::detail::trip.boarding && !FMenuShown()) {
        auto* p=boardingOwner(world);
        if (!p) return;
        auto& v=uphill;
        if (uphillWorld!=world->serial || v.length<=0.f) {
            v={};
            uphillWorld=world->serial;
            auto* b=slyforge::port::berth(world);
            glm::vec3 unused{};
            if (!moored.walkRoute(v.walk[3],v.walk[2],unused)) {
                slyforge::port::detail::trip.boarding=false;
                return;
            }
            v.walk[0]=PosLoWorld(p)+glm::vec3(0,0,PactorFromLo(p)->vecBase.z);
            v.walk[1]=b->shoreLocal;
            v.walk[4]=mooredWheel(b->centreLocal,b->outward)-glm::vec3(0,0,4.f);
            for (unsigned j=1;j<v.walk.size();++j)
                v.length+=glm::distance(v.walk[j-1],v.walk[j]);
        }
        const auto at=footAt(v,v.travelled+165.f);
        const float goal[3]{at.x,at.y,at.z};
        sly3::ActorWalkToward3(p,goal,.88f,false);
        return;
    }
    if (!current || current->world!=world || !current->current()) return;
    auto& v=current->voyage;
    if (v.phase!=2) return;
    auto* player=PloPoCurrent(world);
    auto* ship=trialShip();
    if (!player || !PactorFromLo(player) || !ship || PloShipOwner3(ship)!=player || NShipMode3(ship)!=4) return;
    const auto p=footAt(v,v.travelled+165.f);
    const float goal[3]{p.x,p.y,p.z};
    sly3::ActorWalkToward3(player,goal,.88f,false);
}

void land(MapInstance& a) {
    auto& v=a.voyage;
    if (!v.phase || (v.phase==1 && v.approach<1.05f)) return;
    auto* ship=trialShip();
    auto* owner=ship?PloShipOwner3(ship):nullptr;
    auto* actor=owner?PactorFromLo(owner):nullptr;
    if (!actor || !actor->palo || !owner->fInWorld) { v={}; return; }
    const unsigned i=v.slot-1;
    const auto& r=a.map.regions[i];
    const auto& b=a.berth[i];
    const glm::vec2 out(b.outX,b.outY);
    if (v.phase==1) {
        if (!a.tiles[i].shore(v.walk[3]) ||
            !a.tiles[i].walkRoute(v.walk[1],v.walk[2],v.walk[4]) ||
            !SetShipDeckControl3(ship,true)) { v={}; return; }
        if (!holdPose(a.world,static_cast<ALO*>(ship),actor->palo) ||
            !a.crossing.crossing(a.world,{b.x*100.f,b.y*100.f,0.f},out,v.walk[3])) {
            SetShipDeckControl3(ship,false); v={}; return;
        }
        v.from=PosLoWorld(owner);
        v.walk[0]=glm::vec3(glm::vec2(v.from),v.walk[1].z);
        for (unsigned j=1;j<v.walk.size();++j)
            v.length+=glm::distance(v.walk[j-1],v.walk[j]);
        v.time=0; v.phase=2;
        std::printf("atlas: walking %s deck to quay %.1fcm\n",r.source,v.length);
    }
    const float dt=std::clamp(g_clock.dt,0.f,.1f);
    v.time+=dt;
    if (v.phase==2) {
        if (!walkDeck(v,actor,owner,dt)) return;
        const auto p=PosLoWorld(owner);
        v.phase=3; v.time=0;
        std::printf("atlas: landed %s at %.1f %.1f %.1f\n",r.source,p.x,p.y,p.z);
    }
    if (v.phase!=3) return;
    SetAloVelocityTo(actor->palo,glm::vec3(0));
    if (v.time>.44f) {
        const auto delta=glm::vec3(r.x,r.y,r.z)*100.f;
        const auto inverse=glm::transpose(islandBasis(&a.designs[i]));
        const auto local=[&](glm::vec3 p){ return inverse*(p-delta); };
        if (slyforge::port::request(a.world,a.record[i],local(v.walk[3]),glm::vec2(inverse*glm::vec3(-out,0.f)),
                                    local({b.x*100.f,b.y*100.f,0.f}),local(v.walk[4]),a.designs[i],a.art[i])) v.phase=4;
        else if (v.time>2.f) {
            a.crossing.clear();
            SetStepPos(actor,v.from);
            SetShipDeckControl3(ship,false);
            std::fprintf(stderr,"atlas: arrival refused, returned to the helm\n");
            v={};
        }
    }
}
static bool streamCoast(MapInstance& a);
void preload(Owner owner) {
    if (!ownsMap(owner) || g_transition.fPending) return;
    auto& a=*current;
    // Each pass can attach one region. Wait only at startup and only for
    // nearby scenery. The normal tick will retry a delayed source.
    for (unsigned pass=0; pass<=residentLimit; ++pass) {
        if (!streamCoast(a) || !a.state.loading || pass==residentLimit || !FWaitForPcKeptReads()) break;
    }
    std::printf("atlas: startup coast ready=%x pending=%x failed=%x\n",
                a.state.ready,a.state.loading,a.state.failed);
}
void tick(Owner owner) {
    if (!current || current->owner!=owner) return;
    if (!current->current()) { release(owner); return; }
    auto& a=*current;
    if (a.room) {
        if (PloPoCurrent(a.world)!=a.room) {
            a.room=a.cabinShip=nullptr;
            a.anchored=false;
        } else {
            if (FShopShown() || FMenuShown() || g_transition.fPending) {
                a.cabinFrame=g_iframeMain;
                return;
            }
            if (g_iframeMain>a.cabinFrame+5 && (g_joy.grfbtnPressed & BTN_Circle) &&
                GrfbtnTakePressed(GrfbtnPs2FromLibpad(BTN_Circle))) a.returningCaptain=a.previousCaptain;
            if (a.returningCaptain) {
                const int captain=a.returningCaptain;
                a.returningCaptain=0;
                if (LeaveTrialCabin3(a.cabinShip,a.room,captain)) {
                    std::printf("atlas: safehouse to deck captain=%d frame=%d\n",captain,g_iframeMain);
                    a.room=a.cabinShip=nullptr;
                }
            }
            return;
        }
    }
    auto* vessel=trialShip();
    if (vessel && NShipMode3(vessel)==2) {
        if (auto b=slyforge::port::takeReturn(a.world)) {
            for (unsigned i=0;i<a.map.count;++i) {
                if (a.record[i]!=b->record) continue;
                const auto& r=a.map.regions[i];
                // The guest registers the new designs over the next few frames.
                const auto basis=islandBasis(&b->design);
                const glm::vec3 pos=basis*b->centreLocal+glm::vec3(r.x,r.y,r.z)*100.f;
                auto* ship=static_cast<ALO*>(vessel);
                SetAloRotation(ship,basis*glm::mat3(glm::vec3(b->forward,0.f),
                               glm::vec3(-b->outward,0.f),glm::vec3(0,0,1)));
                SetAloPos(ship,pos);
                SetAloVelocityTo(ship,glm::vec3(0));
                if (b->skipper!=slyforge::crew::sly) {
                    if (SwitchTrialHelm3(vessel,b->skipper)) a.refreshCrew=true;
                    else std::fprintf(stderr,"atlas: captain %d unavailable after departure\n",b->skipper);
                }
                a.departure=3.f;
                a.outward=glm::vec2(basis*glm::vec3(b->outward,0.f));
                std::printf("atlas: set sail %s at %.1f %.1f %.1f\n",r.source,pos.x,pos.y,pos.z);
                break;
            }
        }
    }
    land(a);
    if (g_transition.fPending || !streamCoast(a)) return;
    if (a.patrols && a.registered==a.patrols && !a.voyage.phase && !a.anchored && a.departure<=0.f &&
        !FMenuShown() && !g_transition.fPending) UpdateTrialPatrols3(a.world,false);
}
static bool streamCoast(MapInstance& a) {
    auto& state=a.state;
    auto* player=PloPoCurrent(a.world);
    if (!player || !player->fInWorld || !FCidDerivedFrom(player->Cid(),S3CID(0x30))) return false;
    const auto position=PosAloCenter(static_cast<ALO*>(player));
    const float x=position.x*0.01f, y=position.y*0.01f;
    if (!std::isfinite(x) || !std::isfinite(y)) return false;
    // Keep an extra band around mounted scenery. This avoids tearing down
    // and recreating the same collision bodies when sailing on a boundary.
    std::array<float,api::Capacity> distance{};
    unsigned candidates=0;
    for (unsigned i=0;i<a.map.count;++i) {
        const auto& r=a.map.regions[i];
        float dx=x-r.centerX, dy=y-r.centerY;
        distance[i]=std::sqrt(dx*dx+dy*dy);
        if (state.ready&(1u<<i)) distance[i]-=90;
        if (distance[i]<=r.radius && !(state.failed&(1u<<i))) candidates|=1u<<i;
    }
    unsigned keep=0;
    for (unsigned k=0;k<residentLimit && candidates;++k) {
        unsigned nearest=api::Capacity;
        for (unsigned i=0;i<a.map.count;++i)
            if ((candidates&(1u<<i)) && (nearest==api::Capacity || distance[i]<distance[nearest])) nearest=i;
        keep|=1u<<nearest;
        candidates&=~(1u<<nearest);
    }
    for (unsigned i=0;i<a.map.count;++i) {
        const unsigned bit=1u<<i;
        if ((state.ready&bit) && !(keep&bit)) {
            a.tiles[i].clear();
            a.water[i].clear();
            ReleasePcGeometrySource(a.record[i]);
            state.ready&=~bit;
            state.meshes[i]=state.colliders[i]=0;
            std::printf("atlas: out %s\n",a.map.regions[i].source);
        }
    }
    bool attached=false;
    for (unsigned i=0;i<a.map.count;++i) {
        const auto& r=a.map.regions[i];
        const unsigned bit=1u<<i;
        if ((state.ready|state.failed)&bit || !((keep|state.loading)&bit)) continue;
        if (a.map.version>=3 && !a.designs[i].owner) continue;
        SW* source=nullptr;
        auto load=PcGeometrySource(a.record[i],source,(keep&bit)!=0,!attached);
        if (load==PCKWS_Loading) { state.loading|=bit; continue; }
        state.loading&=~bit;
        if (!(keep&bit)) { ReleasePcGeometrySource(a.record[i]); continue; }
        if (attached) { state.loading|=bit; continue; }
        attached=true;
        DockPlacement* dock=nullptr;
        if (a.map.version>=2) {
            auto out=glm::vec2(r.centerX-r.x,r.centerY-r.y);
            if (glm::length(out)<1.f) out={0,-1};
            out=glm::normalize(out);
            a.berth[i]={float(r.centerX),float(r.centerY),out.x,out.y};
            a.berth[i].design=&a.designs[i];
            a.berth[i].art=a.art[i];
            a.berth[i].orient(r.source);
            dock=&a.berth[i];
        }
        if (!source || !a.tiles[i].attach(a.world,source,r.source,r.x*100.f,r.y*100.f,r.z*100.f,dock)) {
            a.tiles[i].clear();
            ReleasePcGeometrySource(a.record[i]);
            state.failed|=bit;
            std::fprintf(stderr,"atlas: unavailable %s\n",r.source);
            continue;
        }
        state.meshes[i]=a.tiles[i].meshes();
        if (dock) a.water[i].bake(a.tiles[i],*dock);
        if (a.patrols) a.water[i].preparePatrols();
        state.colliders[i]=a.tiles[i].colliders();
        state.ready|=bit;
        std::printf("atlas: in %s meshes=%u colliders=%u\n",r.source,state.meshes[i],state.colliders[i]);
    }
    return true;
}
void drawPlot() {
    if (!current || !current->current()) return;
    const auto& plot=current->plot;
    using P=glm::vec2;
    static const auto ring=[]{
        std::array<P,33> p{};
        for (int j=0;j<=32;++j) {
            float a=6.28318530718f*j/32.f;
            p[j]={std::cos(a),std::sin(a)};
        }
        return p;
    }();
    for (unsigned i=0;i<plot.count;++i) {
        const auto& m=plot.marks[i];
        const auto c=m.rgba;
        const glm::vec4 ink(c>>24,(c>>16)&255,(c>>8)&255,(c&255)*(128.f/255.f));
        const float z=(16738000.f+176.f*i)/16777216.f;
        const P origin(m.x,m.y);
        if (m.c==-4 || m.c==-5) {
            const bool tile=m.c==-5;
            const auto handle=tile ? plot.sheetHandle : plot.imageHandle;
            for (auto& art:current->images) if (art.handle==handle && art.upload()) {
                const int cols=tile ? m.d>>10 : 1, rows=tile ? (m.d>>6)&15 : 1;
                const int frame=tile ? m.d&63 : 0;
                const float u=float(frame%cols)/cols, v=float(frame/cols)/rows;
                // DrawTexQuad takes bottom V first. The approved PNG rows
                // run from top to bottom on both rendering backends.
                g_hud.DrawTexQuad(art.texture,m.x,m.y,m.x+m.a,m.y+m.b,
                                  u,v+1.f/rows,u+1.f/cols,v,glm::vec4(128.f),z);
                break;
            }
        } else if (m.c==-1) g_hud.FillScreenRect(m.x,m.y,m.x+m.a,m.y+m.b,ink,z);
        else if (m.c==-2) g_hud.FillScreenLine(origin,P(m.a,m.b),m.d,ink,z);
        else if (m.c==-3) {
            std::array<P,6*32> points;
            int n=0;
            const float outer=m.a, inner=m.b ? m.a-m.b : 0;
            for (int j=0;j<32;++j) {
                points[n++]=origin+inner*ring[j];
                points[n++]=origin+outer*ring[j];
                points[n++]=origin+outer*ring[j+1];
                if (inner>0) {
                    points[n++]=origin+inner*ring[j];
                    points[n++]=origin+outer*ring[j+1];
                    points[n++]=origin+inner*ring[j+1];
                }
            }
            g_hud.FillScreenTris(points.data(),n,ink,z);
        } else {
            const P tri[]={origin,P(m.a,m.b),P(m.c,m.d)};
            g_hud.FillScreenTris(tri,3,ink,z);
        }
    }
}
// Only the wheel's low guard rail is in the boarding path. The wheel
// (group 29), hull, cannons and other ships retain their original draws.
void filterRail(SW* world,SCENE& scene,const std::vector<ALO*>& owners) {
    if (const auto* berth=slyforge::port::berth(world)) {
        moored.filterShore(scene);
        // Pirate Harbour has two copies of the same ship. Only the near
        // stern crosses the gangway and helm camera. Suppress its draw
        // tree while boarding or at the helm, never its physics or jobs.
        if (moored.meshes() && !g_tasks3.pjobCur && !g_gametasks3.fQueued &&
            g_disc.SzWorldElf(berth->record)=="p_ext") {
            auto* player=PloPoCurrent(world);
            const auto wheel=mooredWheel(berth->centreLocal,berth->outward);
            if (slyforge::port::detail::trip.boarding ||
                (player && glm::distance(PosAloCenter(static_cast<ALO*>(player)),wheel)<1330.f)) {
                for (size_t j=0;j<std::min(owners.size(),scene.aglobset.size());++j) {
                    auto* ship=owners[j];
                    while (ship && ship->oid!=44989) ship=ship->paloParent;
                    if (!ship || ship->paloParent ||
                        glm::distance(glm::vec2(PosAloCenter(ship)),glm::vec2(berth->shoreLocal))>2700.f) continue;
                    auto& visible=scene.aglobset[j].afVisible;
                    std::fill(visible.begin(),visible.end(),0);
                }
            }
        }
    }
    if (!current || !current->current() || current->world!=world) return;
    auto* ship=trialShip();
    if (!ship) return;
    auto* owner=PloShipOwner3(ship);
    if (!owner || !owner->fInWorld) return;
    for (size_t j=0;j<std::min(owners.size(),scene.aglobset.size());++j) {
        ALO* part=owners[j];
        if (!part || part->oid!=26725) continue;
        auto& v=scene.aglobset[j].afVisible;
        while (part && part!=ship) part=part->paloParent;
        if (part==ship && v.size()>29) v[26]=0;
    }
}
static float boardingWeight(SW* world,const slyforge::port::Berth& b,glm::vec3& actor) {
    auto* player=PloPoCurrent(world);
    if (!player || !PactorFromLo(player)) return 0.f;
    actor=PosAloCenter(static_cast<ALO*>(player));
    const auto w=mooredWheel(b.centreLocal,b.outward);
    const auto path=w-b.shoreLocal;
    const float u=std::clamp(glm::dot(actor-b.shoreLocal,path)/std::max(1.f,glm::dot(path,path)),0.f,1.f);
    const float d=glm::distance(actor,b.shoreLocal+path*u);
    return 1.f-glm::smoothstep(710.f,1190.f,d);
}
bool openPassage(const ALO* actor,const glm::vec3& pos,const glm::vec3& normal) {
    if (!g_psw || !moored.meshes() || std::abs(normal.z)>.15f) return false;
    const auto* b=slyforge::port::berth(g_psw);
    if (!b || !b->passage.level[0] || PloPoCurrent(g_psw)!=actor) return false;
    const auto& p=b->passage;
    const auto delta=glm::vec2(pos)-glm::vec2(p.mouthX,p.mouthY);
    const float s=glm::dot(delta,b->outward);
    // The blocking plane can be recessed inside the tunnel, ahead of the
    // visible seal. Keep its jambs, the ground and the vault collidable.
    return s>=p.cutStart-320.f && s<=p.cutEnd && std::abs(glm::dot(delta,b->forward))<p.halfWidth-36.f &&
        pos.z>=p.quayZ-12.f && pos.z<=p.quayZ+p.height &&
        std::abs(glm::dot(glm::vec2(normal),b->outward))>.97f;
}
void berthView(SW* world,CAMERA& camera) {
    if (current && current->world==world && current->anchored && !current->room &&
        current->current() && camera.fMat && glm::length(glm::vec2(camera.mat[0]))>.001f) {
        current->deckPan=std::atan2(camera.mat[0].y,camera.mat[0].x);
        current->hasDeckView=true;
    }
    auto* b=slyforge::port::berth(world);
    if (!b || !moored.meshes() || FMenuShown()) return;
    glm::vec3 p{};
    float t=boardingWeight(world,*b,p);
    float tunnel=0.f;
    if (b->passage.level[0]) {
        // Keep authored cameras while the party is talking or switching.
        if (g_gamepause.c84 || !PloPoCurrent(world) || NPoEnabled(PloPoCurrent(world))!=1) return;
        const auto& door=b->passage;
        const auto delta=glm::vec2(p)-glm::vec2(door.mouthX,door.mouthY);
        const float along=glm::dot(delta,b->outward);
        const float across=std::abs(glm::dot(delta,b->forward));
        tunnel=glm::smoothstep(-425.f,0.f,along)*
            (1.f-glm::smoothstep(float(door.quayDistance),door.quayDistance+395.f,along))*
            (1.f-glm::smoothstep(float(door.halfWidth),door.halfWidth+235.f,across))*
            glm::smoothstep(door.quayZ-95.f,float(door.quayZ),p.z);
        t=std::max(t,tunnel);
    }
    if (!(t>0.f)) return;
    // Keep the native heading during free movement. When boarding is
    // assisted, track the actual bends of the gangway instead. The native
    // camera can still be pointing ashore and put the eye inside a hull.
    auto heading=glm::vec2(camera.Dir());
    if (glm::length(heading)<.001f) return;
    heading=glm::normalize(heading);
    const auto old=camera.Dir();
    float back=525.f;
    if (slyforge::port::detail::trip.boarding && uphillWorld==world->serial && uphill.length>0.f) {
        const float d=uphill.travelled;
        const auto trail=footAt(uphill,std::max(0.f,d-450.f));
        const auto lead=footAt(uphill,std::min(uphill.length,d+75.f));
        const auto ramp=glm::vec2(lead-trail);
        if (glm::length(ramp)>1.f) {
            const float blend=glm::smoothstep(0.f,550.f,std::min(d,uphill.length-d));
            const float turn=std::atan2(heading.x*ramp.y-heading.y*ramp.x,glm::dot(heading,ramp))*blend;
            heading=heading*std::cos(turn)+glm::vec2(-heading.y,heading.x)*std::sin(turn);
            back-=100.f*blend;
        }
    }
    auto eye=p-glm::vec3(heading*back,-455.f);
    if (tunnel>0.f) {
        // The tall boarding view would travel above the ceiling. Keep the
        // eye inside the arch, allowing the camera to turn back toward land.
        const auto& door=b->passage;
        const auto mouth=glm::vec2(door.mouthX,door.mouthY);
        const auto rel=glm::vec2(p)-heading*435.f-mouth;
        const float depth=glm::dot(rel,b->outward);
        const float outside=glm::smoothstep(float(door.cutEnd),door.quayDistance+395.f,depth);
        const float limit=(.46f+outside)*door.halfWidth;
        const float side=std::clamp(glm::dot(rel,b->forward),-limit,limit);
        const auto xy=mouth+b->outward*depth+b->forward*side;
        // Looking inland from the quay, clear the inclined plank behind
        // the character before descending through the arch.
        const float height=glm::mix(door.quayZ+162.f,p.z+385.f,outside);
        eye=glm::mix(eye,glm::vec3(xy,height),tunnel);
    }
    const auto dir=glm::normalize(glm::mix(old,glm::normalize(p+glm::vec3(0,0,43)-eye),t));
    camera.fMat=false;
    camera.pos=glm::mix(camera.pos,eye,t);
    camera.yaw=glm::degrees(std::atan2(dir.y,dir.x));
    camera.pitch=glm::degrees(std::asin(std::clamp(dir.z,-1.f,1.f)));
}
void clearBerth(SW* world) {
    uphill={};
    uphillWorld=0;
    slyforge::port::unbindWheel(world);
    moored.clear();
    if (seaRecord>0) ReleasePcGeometrySource(seaRecord);
    seaRecord=-1;
}
void updateBerth(SW* world) {
    const auto* b=slyforge::port::berth(world);
    auto& trip=slyforge::port::detail::trip;
    if (!b || trip.ticks<trip.retryMoorAt) return;
    if (moored.meshes()) {
        if (trip.wheel) return;
        clearBerth(world);
    }
    if (seaRecord<=0) seaRecord=g_disc.IworldFromName("p_at_sea");
    SW* src=nullptr;
    if (seaRecord>0 && PcGeometrySource(seaRecord,src,true,true)==PCKWS_Loading) return;
    if (src && moored.moor(world,src,b->centreLocal,b->outward,b->shoreLocal,b->design,b->passage,b->art) &&
        slyforge::port::bindWheel(world,mooredWheel(b->centreLocal,b->outward))) return;
    clearBerth(world);
    // A failed geometry load after a native checkpoint or an interior exit
    // must not take the player out of the mission. Retry without relocating.
    if (trip.revisiting || slyforge::voyage::active() || slyforge::voyage::practice) {
        if (!trip.retryMoorAt)
            std::fprintf(stderr,"atlas: berth unavailable in world %d, retrying on shore\n",b->record);
        trip.retryMoorAt=trip.ticks+120;
        return;
    }
    std::fprintf(stderr,"atlas: berth unavailable in world %d, rolling back arrival\n",b->record);
    slyforge::port::detail::depart(world,"berth");
}
void append(SCENE& scene, SW* world) {
    const auto capacity=scene.aglobset.capacity();
    if (const auto* b=slyforge::port::berth(world); b && moored.meshes()) {
        glm::vec3 p{};
        const bool aboard=boardingWeight(world,*b,p)>0.f &&
            glm::distance(p,mooredWheel(b->centreLocal,b->outward))<1330.f;
        moored.append(scene,aboard);
    }
    if (capacity!=scene.aglobset.capacity()) InvalidateSceneLookups();
    if (!current || current->world!=world || !current->current() || !current->state.ready) return;
    // p_at_sea's low-detail sand strips can cross a streamed quay. Test
    // real projected triangles, since adjacent strips have overlapping bounds.
    if (current->map.version>=3 && !std::strcmp(current->map.base,"p_at_sea")) {
        std::array<glm::vec2,residentLimit> shores{};
        unsigned n=0;
        for (unsigned i=0;i<current->map.count && n<shores.size();++i) {
            glm::vec3 p{};
            if ((current->state.ready&(1u<<i)) && current->tiles[i].shore(p))
                shores[n++]=glm::vec2(p);
        }
        auto touches=[](glm::vec2 a,glm::vec2 b,glm::vec2 c) {
            // One ship length plus 15 m around the actual landing, in cm.
            auto edge=[](glm::vec2 p,glm::vec2 q) {
                const auto e=q-p;
                const auto v=p+e*std::clamp(-glm::dot(p,e)/std::max(glm::dot(e,e),.001f),0.f,1.f);
                return glm::dot(v,v)<=5500.f*5500.f;
            };
            const float u=a.x*b.y-a.y*b.x,v=b.x*c.y-b.y*c.x,w=c.x*a.y-c.y*a.x;
            return (u>0 && v>0 && w>0) || (u<0 && v<0 && w<0) ||
                   edge(a,b) || edge(b,c) || edge(c,a);
        };
        for (auto& draw:scene.aglobset) {
            if (!n || draw.oid!=1 || !draw.pglobset) continue;
            const auto& groups=draw.pglobset->aglob;
            const auto count=std::min({groups.size(),draw.amatGlob.size(),draw.afVisible.size()});
            for (size_t j=0;j<count;++j) {
                if (!draw.afVisible[j]) continue;
                const int t=groups[j].iglobTemplate;
                if (t>=0 && size_t(t)>=groups.size()) continue;
                const auto& g=groups[t<0?j:size_t(t)];
                if (g.meshk!=MESHK_Strips || g.asubglob.empty() ||
                    !g.asubglob.front().pshd || g.asubglob.front().pshd->id!=57390) continue;
                const auto& indices=g.aindex;
                auto point=[&](size_t k) {
                    return glm::vec2(draw.amatGlob[j]*glm::vec4(g.avtx[indices[k]].pos,1.f));
                };
                for (size_t k=0;k+2<indices.size() && draw.afVisible[j];k+=3) {
                    if (std::max({indices[k],indices[k+1],indices[k+2]})>=g.avtx.size()) continue;
                    const auto a=point(k),b=point(k+1),c=point(k+2);
                    for (unsigned i=0;i<n;++i) {
                        auto p=shores[i];
                        if (touches(a-p,b-p,c-p)) { draw.afVisible[j]=0; break; }
                    }
                }
            }
        }
    }
    auto before=scene.aglobset.capacity();
    const auto& v=current->voyage;
    for (unsigned i=0;i<current->map.count;++i)
        if (current->state.ready&(1u<<i)) current->tiles[i].append(scene,v.slot==i+1 && v.phase>=2);
    if (before!=scene.aglobset.capacity()) InvalidateSceneLookups();
}
} // namespace slyforge::commands::atlasApi
