#include "level_api.h"
#include "world_map.h"
#include "level_api_payload.h"
#include "command_session.h"
#include "scene_api_box.h"
#include "../activate.h"
#include "../actor.h"
#include "../brx.h"
#include "../cls.h"
#include "../cmworld.h"
#include "../cplcy.h"
#include "../game/sly3.h"
#include "../glob.h"
#include "../po.h"
#include "../render.h"
#include "../shd.h"
#include "../so.h"
#include "../sw.h"
#include "../player3.h"
#include "../gadget.h"
#include "actor_motion_impl.h"
#include "../../platform/mod_config.h"

void InvalidateSceneLookups();

namespace slyforge::commands::levelApi {
namespace config = cane::mods::config;

namespace {
// The engine owns ALO storage until SW teardown. Recycle the same four slots
// across activations and module reloads, invalidating them on world changes.
struct Body { SW* world{}; uint32_t serial{}; ALO* alo{}; };
std::array<Body,api::MaxZones> bodies;
State* active{};

// Static GPU arenas cannot release individual uploads. Reuse an identical
// cooked zone after streaming or hot reload, and bound distinct uploads.
struct CachedGeometry {
    api::Zone zone;
    Patch patch;
    std::shared_ptr<GLOBSET> model;
    bool same(const api::Zone& z,const Patch& p) const {
        return zone.x==z.x && zone.y==z.y && zone.z==z.z && zone.cellSize==z.cellSize && zone.rgb==z.rgb &&
               std::equal(std::begin(patch.heights),std::end(patch.heights),p.heights) &&
               std::equal(std::begin(patch.rgb),std::end(patch.rgb),p.rgb);
    }
};
std::vector<CachedGeometry> pool;

ALO* bodyFor(unsigned zone) {
    auto& saved=bodies[zone];
    if (saved.world==g_psw && saved.serial==g_psw->serial) return saved.alo;
    OID oid=0x7ffd0000+zone;
    while (PloFindSwObjectByOid(g_psw,oid)) {
        if (oid>=0x7ffdffff) return nullptr;
        ++oid;
    }
    auto* a=static_cast<ALO*>(PloNew(S3CID(0x30),g_psw,nullptr,oid,-1));
    if (!a) return nullptr;
    InitAloPhys(a);
    saved={g_psw,g_psw->serial,a};
    return a;
}

struct ZoneData {
    std::shared_ptr<GLOBSET> model;
    std::vector<SOE> colliders;
};

// Generate the mesh and the collision planes from exactly the same vertices.
// A solid base below every valid height avoids floating tiles after lowering.
ZoneData cook(const api::Zone& zone,const Patch& p,ALO* body) {
    static SHD shader=[] {
        SHD result;
        SHDPASS pass;
        pass.test=0x50000;
        pass.fTextured=false;
        pass.fBlend=false;
        result.apass.push_back(pass);
        result.cregs=1;
        return result;
    }();
    ZoneData data{std::make_shared<GLOBSET>(),{}};
    data.model->palo=body;
    auto& g=data.model->aglob.emplace_back();
    g.rp3=2;
    g.rp=Rp2FromRp3(g.rp3);
    g.rtck=-1;
    g.uFog=1.f;
    g.sMRD=1e10f;
    g.fDraw=true;
    data.colliders.resize(api::Cells);
    const float step=zone.cellSize;
    for (unsigned i=0;i<api::Cells;++i) {
        const float x=zone.x+(i%api::Side)*step, y=zone.y+(i/api::Side)*step;
        const unsigned color=p.rgb[i] ? p.rgb[i] : zone.rgb;
        auto& e=data.colliders[i];
        sceneApi::buildBox(e,{x,y,zone.z-240},{x+step,y+step,zone.z+p.heights[i]});
        e.palo=body;
        g.sRadius=std::max(g.sRadius,e.sRadius);
        for (const auto& face:e.geomWorld.asurf) {
            const unsigned first=unsigned(g.avtx.size());
            const float light=face.normal.z>.8f ? 1.f : .68f;
            const auto channel=[&](unsigned shift) { return unsigned(((color>>shift)&255)*light); };
            const unsigned rgba=0x80000000u | (channel(0)<<16) | (channel(8)<<8) | channel(16);
            int k=face.iedgeFirst;
            for (int j=0;j<4;++j) {
                const auto& edge=e.geomWorld.aedge[k];
                auto& v=g.avtx.emplace_back();
                v.pos=e.geomWorld.apos[edge.ipos0];
                v.normal=face.normal;
                v.rgbaA=v.rgbaB=v.rgbaSrc=rgba;
                k=edge.iedgeNextInSurf;
            }
            g.aindex.insert(g.aindex.end(),{first,first+1,first+2,first,first+2,first+3});
        }
    }
    data.model->sRadius=g.sRadius;
    auto& part=g.asubglob.emplace_back();
    part.pshd=&shader;
    part.cvtx=uint32_t(g.avtx.size());
    part.indexCount=uint32_t(g.aindex.size());
    return data;
}

bool activate(ALO* a) {
    SetLoSt(g_psw,a,1);
    AddLo(g_psw,a);
    CheckLoRootNow(g_psw,a);
    return Poxa(a) && FLoActive(a) &&
        std::all_of(a->asoe.begin(),a->asoe.end(),[](auto& e){ return e.fInOxa; });
}

bool playerPose(glm::vec3& feet, float& yaw) {
    auto* player=g_psw ? PloPoCurrent(g_psw) : nullptr;
    auto* actor=player && player->fInWorld ? PactorFromLo(player) : nullptr;
    if (!actor || !actor->palo || !PxfObj(actor->palo)) return false;
    const auto& pose=PxfObj(actor->palo)->matWorld;
    feet=glm::vec3(pose*glm::vec4(glm::vec3(actor->vecBase),1));
    yaw=std::atan2(pose[0].y,pose[0].x);
    return spatialApi::valid(spatialApi::point(feet)) && std::isfinite(yaw);
}
bool standingIn(const api::Zone& z,glm::vec3 feet) {
    auto span=api::Side*z.cellSize;
    return feet.x>=z.x-40 && feet.y>=z.y-40 && feet.x<=z.x+span+40 && feet.y<=z.y+span+40 &&
           feet.z>=z.z-440 && feet.z<z.z+800;
}
struct Move { api::Request request{}; uint64_t actor{}; };
}
struct State {
    SW* world{};
    uint32_t serial{};
    uint64_t handle{};
    api::Descriptor map{};
    api::State current{0,0,api::NoSpawn,api::NoSpawn,0,{}};

    bool validWorld() const { return world && world==g_psw && world->serial==serial; }
    void readCheckpoint(const Session& s) {
        if (!(s.rights&SaveRead) || s.storage.empty()) return;
        auto path=s.storage/"level-v1.json";
        if (!std::filesystem::exists(path)) return;
        const auto data=config::read(path);
        if (!data.is_object() || !data.contains("level") || data["level"]!=map.id ||
            !data.contains("index") || !data.contains("value") || !data["index"].is_number_unsigned() ||
            !data["value"].is_number_unsigned() || data["value"]>UINT32_MAX || data["index"]>=map.spawns) return;
        current.checkpoint=data["index"].get<unsigned>();
        current.savedValue=data["value"].get<unsigned>();
    }

    std::array<Patch,api::MaxZones> patch{};
    std::array<std::shared_ptr<GLOBSET>,api::MaxZones> tiles{};
    actorMotion::Request previous{};
    bool loaded(unsigned zone) const { return (current.loadedMask & (1u<<zone))!=0; }
    glm::vec3 landing(unsigned index) const {
        const auto& p=map.spawn[index];
        const auto& z=map.zone[p.zone];
        return {z.x+p.x,z.y+p.y,z.z+patch[p.zone].heights[cellIndex(z,p.x,p.y)]};
    }

    void retire(unsigned zone) {
        if (!loaded(zone)) return;
        if (validWorld()) RemoveLo(g_psw,bodies[zone].alo);
        tiles[zone].reset();
        current.loadedMask&=~(1u<<zone);
        if (!current.loadedMask && active==this) active=nullptr;
    }

    void release() {
        for (unsigned i=0;i<map.zones;++i) retire(i);
        current.spawn=api::NoSpawn;
        current.inside=0;
        previous={};
    }

    Status stream(unsigned i,const Patch& p) {
        if (active && active!=this) return Status::Busy;
        auto* body=bodyFor(i);
        if (!body) return Status::Limit;
        auto next=cook(map.zone[i],p,body);
        std::erase_if(pool,[](const CachedGeometry& e) {
            return e.model.use_count()==1 && !e.model->aglob.front().pgl;
        });
        auto same=std::find_if(pool.begin(),pool.end(),[&](const auto& e){ return e.same(map.zone[i],p); });
        if (same!=pool.end()) {
            next.model=same->model;
            next.model->palo=body;
        } else {
            if (pool.size()>=256) return Status::Limit;
            pool.push_back({map.zone[i],p,next.model});
        }
        if (!body->fRemoved) RemoveLo(g_psw,body);
        body->asoe.swap(next.colliders);
        if (!activate(body)) {
            RemoveLo(g_psw,body);
            body->asoe.swap(next.colliders);
            if (loaded(i) && !activate(body)) retire(i);
            return Status::NotReady;
        }
        active=this;
        tiles[i]=std::move(next.model);
        current.loadedMask|=1u<<i;
        return Status::Ok;
    }

    Status travel(Session& s,const Move& m,unsigned op) {
        const auto& r=m.request;
        auto* player=PloPoCurrent(g_psw);
        if (!player || !player->fInWorld) return Status::NotReady;
        if (auto result=s.host->checkActivation(s.who,m.actor,player->nAdd); result!=Status::Ok) return result;
        glm::vec3 feet;
        float yaw;
        if (!playerPose(feet,yaw)) return Status::NotReady;
        unsigned destination=r.index;
        if (op==api::Enter) {
            if (current.inside) return Status::Conflict;
            // Do not save an exit point on terrain that will be retired.
            for (unsigned i=0;i<map.zones;++i)
                if (standingIn(map.zone[i],feet)) return Status::Conflict;
            spatialApi::Hit hit{};
            auto status=spatialApi::rayExcept({spatialApi::point(feet+glm::vec3(0,0,60)),{0,0,-1},120},hit,
                                               PactorFromLo(player)->palo);
            if (status!=Status::Ok) return status;
            if (!hit.hit || hit.normal.z<.75f) return Status::Conflict;
            feet=spatialApi::vec(hit.position);
        } else {
            if (!current.inside || previous.actor!=m.actor) return Status::Stale;
            if (op==api::Exit) {
                auto result=actorMotion::commit(*s.host,s.who,previous,62);
                if (result==Status::Ok) release();
                return result;
            }
            const auto& portal=map.portal[r.index];
            if (!loaded(map.spawn[portal.from].zone) ||
                glm::distance(feet,landing(portal.from))>portal.radius) return Status::Conflict;
            destination=portal.to;
        }
        const unsigned zone=map.spawn[destination].zone;
        const bool needLoad=!loaded(zone);
        if (needLoad) {
            if (standingIn(map.zone[zone],feet)) return Status::Conflict;
            if (auto st=stream(zone,patch[zone]); st!=Status::Ok) return st;
        }
        auto p=landing(destination);
        actorMotion::Request target{m.actor,{p.x,p.y,p.z},map.spawn[destination].yaw};
        auto status=actorMotion::commit(*s.host,s.who,target,62);
        if (status!=Status::Ok) {
            if (needLoad) retire(zone);
            return status;
        }
        if (op==api::Enter) previous={m.actor,{feet.x,feet.y,feet.z},yaw};
        current.inside=1;
        current.spawn=destination;
        return Status::Ok;
    }
};

Store::Store()=default;
Store::~Store() { clear(); }
void Store::clear() {
    atlasApi::release(this);
    if (state) state->release();
    state.reset();
}
void Store::tick(Session& s, float) {
    atlasApi::tick(this);
    if (!state) return;
    if (!state->validWorld()) { clear(); return; }
    if (state->current.inside) {
        auto* player=PloPoCurrent(g_psw);
        if (player && player->fInWorld &&
            s.host->checkActivation(s.who,state->previous.actor,player->nAdd)==Status::Stale)
            state->release();
    }
}

Status Store::query(Session& s,uint32_t op,const void* in,uint32_t n,void* out,uint32_t m) {
    if (!(s.rights&LevelWrite)) return Status::Denied;
    if (op==sly::atlas::Inspect || op==sly::ship::Inspect) return atlasApi::inspect(this,s,op,in,n,out,m);
    if (op!=api::Inspect) return Status::Unsupported;
    if (n!=sizeof(api::Handle) || m!=sizeof(api::State)) return Status::Invalid;
    api::Handle h;
    std::memcpy(&h,in,n);
    if (!state || !state->validWorld() || state->handle!=h) return Status::Stale;
    std::memcpy(out,&state->current,m);
    return Status::Ok;
}

Status Store::prepare(Session& s,uint32_t op,const void* in,uint32_t n,uint32_t m,std::vector<uint8_t>& bytes) {
    if (!(s.rights&LevelWrite)) return Status::Denied;
    if (!g_psw) return Status::NotReady;
    if (m!=sizeof(uint64_t)) return Status::Invalid;
    if (op==sly::atlas::Mount || op==sly::atlas::Unmount || op==sly::atlas::Draw || op==sly::ship::Control) return atlasApi::prepare(this,s,op,in,n,bytes);
    if (op==api::Register) {
        if (state && state->validWorld()) return Status::Conflict;
        api::Descriptor map;
        if (n!=sizeof map) return Status::Invalid;
        std::memcpy(&map,in,n);
        if (!valid(map)) return Status::Invalid;
    } else if (op==api::ApplyPatch) {
        if ((s.rights&(PhysicsWrite|TerrainWrite))!=(PhysicsWrite|TerrainWrite)) return Status::Denied;
        Patch p;
        if (n!=sizeof p) return Status::Invalid;
        std::memcpy(&p,in,n);
        if (!state || !state->validWorld() || state->handle!=p.level) return Status::Stale;
        if (p.zone>=state->map.zones || !valid(p)) return Status::Invalid;
        if (state->current.revision[p.zone]!=p.revision) return Status::Stale;
    } else if (op>=api::Enter && op<=api::Exit) {
        const bool travel=op==api::Enter || op==api::Exit || op==api::UsePortal;
        if (op==api::SetCheckpoint) {
            if (!(s.rights&SaveWrite) || s.storage.empty()) return Status::Denied;
        } else if (!(s.rights&PhysicsWrite) || (travel && !(s.rights&PlayerWrite))) return Status::Denied;
        Move next{};
        auto& r=next.request;
        if (n!=sizeof r) return Status::Invalid;
        std::memcpy(&r,in,n);
        if (!state || !state->validWorld() || state->handle!=r.level) return Status::Stale;
        const auto& d=state->map;
        const unsigned limit=op==api::UsePortal ? d.portals : op==api::Exit ? 1 :
                             op==api::LoadZone || op==api::UnloadZone ? d.zones : d.spawns;
        if (r.index>=limit || (op!=api::SetCheckpoint && r.value)) return Status::Invalid;
        if (travel) {
            auto result=s.host->getPlayer(s.who,next.actor);
            if (result!=Status::Ok) return result;
            EntityState actor{};
            result=s.host->getEntityState(s.who,next.actor,actor);
            if (result!=Status::Ok) return result;
            if (actor.flags&EntityState::DrivenVehicle) return Status::Conflict;
        }
        bytes.resize(sizeof next);
        std::memcpy(bytes.data(),&next,sizeof next);
        return Status::Ok;
    } else return Status::Unsupported;
    bytes.assign(static_cast<const uint8_t*>(in),static_cast<const uint8_t*>(in)+n);
    return Status::Ok;
}
Status Store::commit(Session& s,uint32_t op,const std::vector<uint8_t>& bytes,uint64_t ticket) {
    if (!g_psw) return Status::Stale;
    if (op==sly::atlas::Mount || op==sly::atlas::Unmount || op==sly::atlas::Draw || op==sly::ship::Control) return atlasApi::commit(this,s,op,bytes,ticket);
    if (op==api::Register) {
        auto level=std::make_unique<State>();
        level->handle=ticket;
        level->world=g_psw;
        level->serial=g_psw->serial;
        std::memcpy(&level->map,bytes.data(),sizeof(level->map));
        level->readCheckpoint(s);
        state=std::move(level);
        return Status::Ok;
    }
    if (!state || !state->validWorld()) return Status::Stale;
    auto& level=*state;
    auto& current=level.current;
    auto inUse=[&](unsigned zone) {
        glm::vec3 feet;
        float yaw;
        return (current.inside && level.map.spawn[current.spawn].zone==zone) ||
            !playerPose(feet,yaw) || standingIn(level.map.zone[zone],feet);
    };
    if (op==api::ApplyPatch) {
        Patch p;
        std::memcpy(&p,bytes.data(),sizeof p);
        if (p.level!=level.handle || p.revision!=current.revision[p.zone]) return Status::Stale;
        if (level.loaded(p.zone)) {
            if (inUse(p.zone)) return Status::Conflict;
            auto status=level.stream(p.zone,p);
            if (status!=Status::Ok) return status;
        }
        level.patch[p.zone]=p;
        ++current.revision[p.zone];
        return Status::Ok;
    }
    Move move;
    std::memcpy(&move,bytes.data(),sizeof move);
    const auto i=move.request.index;
    if (move.request.level!=level.handle) return Status::Stale;
    switch (op) {
    case api::Enter: case api::UsePortal: case api::Exit:
        return level.travel(s,move,op);
    case api::LoadZone:
        if (level.loaded(i)) return Status::Ok;
        if (inUse(i)) return Status::Conflict;
        return level.stream(i,level.patch[i]);
    case api::UnloadZone:
        if (!level.loaded(i)) return Status::Stale;
        if (inUse(i)) return Status::Conflict;
        level.retire(i);
        return Status::Ok;
    case api::SetCheckpoint: {
        if (!current.inside || !level.loaded(level.map.spawn[i].zone)) return Status::Conflict;
        config::ensureDirectory(s.storage.parent_path());
        config::ensureDirectory(s.storage);
        config::Json data={{"level",level.map.id},{"index",i},{"value",move.request.value}};
        config::writeAtomic(s.storage/"level-v1.json",data.dump());
        current.checkpoint=i;
        current.savedValue=move.request.value;
        return Status::Ok;
    }
    default: return Status::Unsupported;
    }
}

DrawScope::DrawScope(SCENE& scene,SW* world) : scene(scene),initial(scene.aglobset.size()) {
    atlasApi::append(scene,world);
    if (!active || active->world!=world || !active->validWorld()) return;
    for (const auto& model:active->tiles) {
        if (!model) continue;
        SCENEGLOBSET draw;
        draw.pglobset=model;
        draw.fTransform=true;
        draw.apglInst.resize(1);
        draw.afVisible.assign(1,1);
        draw.amatGlob.assign(1,glm::mat4(1.f));
        if (!model->aglob.front().pgl) {
            SCENE upload;
            upload.aglobset.push_back(draw);
            BuildSceneGpu(upload);
        }
        if (!model->aglob.front().pgl) continue;
        if (scene.aglobset.size()==scene.aglobset.capacity()) InvalidateSceneLookups();
        scene.aglobset.push_back(std::move(draw));
    }
}
DrawScope::~DrawScope() {
    scene.aglobset.resize(initial);
}
} // namespace slyforge::commands::levelApi
