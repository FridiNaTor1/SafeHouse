#ifdef SLY_RUNTIME_BEHAVIOR
#include "mod_test_objects.h"
#include "mod_test_inventory.h"
#include "mod_test_world.h"
#include "mod_test_object.h"
#include "runtime/scene_api_box.h"
#include "activate.h"
#include "brx.h"
#include "cmworld.h"
#include "game/sly3.h"
#include "joy.h"
#include "menu.h"
#include "shop.h"
#include "so.h"
#include "scenesw.h"
#include "step.h"
#include "sw.h"
#include "transition.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <glm/gtc/matrix_transform.hpp>

void InvalidateSceneLookups();

namespace sly3 {
namespace {
using glm::vec2;
using glm::vec3;
using glm::mat4;
constexpr vec3 up(0,0,1);
constexpr float edge = kModTestFloorHalfSize;
constexpr size_t capacity = 128;
enum Kind { Crate, Platform, Crystal, Spring, Companion, Guard, Boss, Count };

const std::vector<TestInventoryItem> examples{
    {"Kist",       "Bouwen", "Stapelen en beklimmen", Crate},
    {"Platform",   "Bouwen", "Brede, stevige ondergrond", Platform},
    {"Kristal",    "Items",  "Loop erdoor om te verzamelen", Crystal},
    {"Springmat",  "Items",  "Stap erop om hoog te springen", Spring},
    {"Maatje",     "NPC",    "Volgt je over de testvloer", Companion},
    {"Wachter",    "NPC",    "Kom dichtbij en sla twee keer", Guard},
    {"Oefenbaas",  "NPC",    "Zes treffers. Wordt sneller", Boss},
};
constexpr int life(int kind) { return kind == Boss ? 6 : kind == Guard ? 2 : 1; }
constexpr bool npc(int kind) { return kind >= Companion && kind < Count; }
// Horizontal half extents and full height above the placement plane, in cm.
constexpr vec3 exampleSize[Count]{
    {66,66,132}, {230,144,42}, {30,30,104}, {95,95,12},
    {43,54,164}, {46,58,150}, {86,100,296}
};
bool trace() {
    static const bool enabled = std::getenv("SLY3_INVENTORY_TRACE") != nullptr;
    return enabled;
}

struct Placement {
    int kind{};
    vec3 pos{};
    float yaw{};
    mat4 matrix() const { return glm::rotate(glm::translate(mat4(1),pos),yaw,up); }
    vec2 local(vec3 point) const {
        const vec2 d(point-pos);
        const float c = std::cos(yaw), s = std::sin(yaw);
        return {c*d.x+s*d.y, c*d.y-s*d.x};
    }
};
struct Object : Placement {
    unsigned id{};
    int hp{};
    float cooldown{}, flash{}, walk{};
    ALO* body{}; // SW owns the collider slot, even while removed.
};

// Only detached, rigid set dressing from the current floor. Use the group
// names, because several object IDs differ between the two editions.
enum class Support { None, Box, Stage, Bridge };
struct Decor {
    const char* group;
    const char* name;
    Support support = Support::None;
    bool upright = false, hideBeacon = false;
};
constexpr Decor decor[] {
    {"FK$Xv_canal_planter", "Plantenbak"},
    {"FK$Xv_canal_cart", "Marktkar"},
    {"FK$Xv_canal_box_metal", "Metalen kist", Support::Box},
    {"FK$Xv_canal_box_wood", "Stelling", Support::Stage},
    {"FK$Xv_canal_box_metal_tall", "Afzethek"},
    {"FK$Xv_canal_box_wood_tall", "Houten hek"},
    {"FK$Xv_canal_bridge", "Kanaalbrug", Support::Bridge},
    {"FK$Xv_canal_gondola", "Gondel"},
    {"FK$Xantenna", "Dakantenne"},
    {"FK$Xalarm_clock", "Wekker"},
    {"FK$Xdrinking_mug", "Drinkbeker", Support::None, true},
    {"FK$Xv_canal_boat_police_art", "Politieboot", Support::None, false, true},
    {"FK$Xv_boat_enemy", "Roeiboot"},
    {"FK$Xv_canal_box_metal_hanging", "Hangende kist"},
};

struct DeckSpan {
    float x,y0,y1,z0,z1,depth;
    float height(float y) const { return std::lerp(z0,z1,std::clamp((y-y0)/(y1-y0),0.f,1.f)); }
    bool covers(vec2 pt, float margin=0) const {
        return std::abs(pt.x)<=x+margin && pt.y>=y0-margin && pt.y<=y1+margin;
    }
    void build(SOE& entry) const {
        slyforge::commands::sceneApi::buildBox(entry,{-x,y0,z0-depth},{x,y1,z0});
        if (z0 == z1) return;
        // Shear the convex box along its length so adjacent spans meet
        // without stair steps. The BSP still references the same six faces.
        auto& geom = entry.geomLocal;
        const float slope = (z1-z0)/(y1-y0);
        for (auto& pos : geom.apos) {
            pos.z += slope*(pos.y-y0);
            entry.sRadius = std::max(entry.sRadius,glm::length(pos));
        }
        for (auto& f : geom.asurf) {
            f.normal.y -= slope*f.normal.z;
            f.normal = glm::normalize(f.normal);
            f.gDot = glm::dot(f.normal,geom.apos[f.ipos0]);
        }
        entry.geomWorld = geom;
    }
};

struct ItemModel {
    SCENEGLOBSET draw;
    vec3 dimensions{};
    std::vector<DeckSpan> deck;
    void box() {
        const auto d = dimensions;
        deck.push_back({d.x,-d.y,d.y,d.z,d.z,d.z});
    }
};

// Sample the visible deck down the middle, clear of the posts and rails.
// No collision or script state from the mission is reactivated.
float deckHeight(const SCENEGLOBSET& model, float y) {
    float top = 0;
    for (size_t i=0; i<model.amatGlob.size(); ++i) {
        const auto& g = model.pglobset->aglob[i];
        if (!model.afVisible[i] || g.meshk != MESHK_Strips || !g.fDraw) continue;
        auto vertex = [&](size_t j) {
            return vec3(model.amatGlob[i]*glm::vec4(g.avtx[g.aindex[j]].pos,1.f));
        };
        for (size_t j=0; j+2<g.aindex.size(); j+=3) {
            if (g.aindex[j] >= g.avtx.size() || g.aindex[j+1] >= g.avtx.size() || g.aindex[j+2] >= g.avtx.size()) continue;
            const auto a = vertex(j), u = vertex(j+1)-a, v = vertex(j+2)-a;
            const glm::mat2 basis{vec2(u),vec2(v)};
            if (std::abs(glm::determinant(basis)) < .001f) continue;
            const auto s = glm::inverse(basis)*(vec2(0,y)-vec2(a));
            if (s.x >= -.001f && s.y >= -.001f && s.x+s.y <= 1.001f)
                top = std::max(top,a.z+s.x*u.z+s.y*v.z);
        }
    }
    return top;
}

void addDeck(ItemModel& m, Support type) {
    const auto d = m.dimensions;
    if (type == Support::Box) m.box();
    if (type == Support::Stage) {
        const float z = deckHeight(m.draw,0);
        if (z>30) m.deck.push_back({d.x*.85f,-d.y*.87f,d.y*.85f,z,z,22.f});
    }
    if (type == Support::Bridge) {
        // The protruding handrails extend past both ends of the deck.
        const float end = d.y*.84f;
        float y = -end, z = deckHeight(m.draw,y);
        for (int i=1;i<=8;++i) {
            const float next = end*(float(i)*.25f-1.f);
            const float height = deckHeight(m.draw,next);
            if (z < 1.f || height < 1.f || std::abs(height-z)>next-y) {
                m.deck.clear();
                return;
            }
            m.deck.push_back({d.x*.79f,y,next,z,height,std::min(40.f,std::min(z,height))});
            y = next;
            z = height;
        }
    }
}

void finishModel(ItemModel& m) {
    auto& draw = m.draw;
    draw.fTransform = draw.fBounds = draw.fPosLight = true;
    draw.posBounds = draw.posLight = up*(m.dimensions.z*.5f);
    draw.sBoundsRadius = draw.sRadiusLight = glm::length(vec3(vec2(m.dimensions),m.dimensions.z*.5f));
    draw.apglInst.resize(draw.pglobset->aglob.size());
}

bool localModel(ALO* alo, const Decor& def, ItemModel& model) {
    const auto& mesh = alo->pglobset;
    if (alo->fInWorld || !mesh || mesh->aglob.empty() || mesh->aglob.size() > 48 || mesh->fNoDraw)
        return false;
    for (const auto& g : mesh->aglob)
        if (!g.abone.empty() || g.pwrbg || g.fHistoryWorld || g.iglobTemplate >= int(mesh->aglob.size()))
            return false;
    SCENEGLOBSET source;
    source.pglobset = mesh;
    PlaceSceneEntry(alo,source);
    // The mug is normally held sideways. The boat's flashing cones
    // belong to its siren effect, not to the parked model.
    if (def.upright) for (auto& m : source.amatGlob) m = mat4(1);
    vec3 lo(1e9f), hi(-1e9f);
    size_t vertices = 0;
    for (size_t i = 0; i < mesh->aglob.size(); ++i) {
        const auto& g = mesh->aglob[i];
        if (!source.afVisible[i] || !g.fDraw || g.meshk != MESHK_Strips) continue;
        const auto& geom = g.iglobTemplate < 0 ? g : mesh->aglob[g.iglobTemplate];
        // The two beacon meshes have different slot numbers in PAL and USA.
        // Identify them within this specific boat before measuring its hull.
        if (def.hideBeacon && mesh->aglob.size()==7 && (geom.avtx.size()==64 || geom.avtx.size()==88)) {
            source.afVisible[i] = 0;
            continue;
        }
        vertices += geom.avtx.size();
        if (vertices > 8192) return false;
        for (const auto& v : geom.avtx) {
            const vec3 p(source.amatGlob[i]*glm::vec4(v.pos,1.f));
            if (!glm::all(glm::lessThan(glm::abs(p),vec3(1e6f)))) return false;
            lo = glm::min(lo,p);
            hi = glm::max(hi,p);
        }
    }
    const auto extent = hi-lo;
    if (!vertices || !glm::all(glm::greaterThan(extent,vec3(1.f)))) return false;
    // Keep an object within reach of the floor camera and preserve its
    // proportions. Pivot at the centre of its base, not its level origin.
    const float longest = std::max({extent.x,extent.y,extent.z});
    const float scale = std::min(320.f/extent.z, std::clamp(longest,125.f,700.f)/longest);
    const auto base = vec3(vec2((hi+lo)*.5f),lo.z);
    const auto centered = glm::scale(mat4(1),vec3(scale)) * glm::translate(mat4(1),-base);
    auto& draw = model.draw;
    // SW owns this mesh, its materials and GPU resources. Neither the
    // inventory nor its ghost may clone, export or retain the world.
    draw.pglobset = std::shared_ptr<GLOBSET>(std::shared_ptr<GLOBSET>{},mesh.get());
    draw.afVisible = std::move(source.afVisible);
    draw.amatGlob = std::move(source.amatGlob);
    for (auto& m : draw.amatGlob) m = centered*m;
    draw.sDrawScale = scale;
    model.dimensions = extent*vec3(.5f,.5f,1.f)*scale;
    finishModel(model);
    return true;
}

struct Workshop {
    std::vector<TestInventoryItem> catalog;
    std::vector<ItemModel> models;
    SW* world{};
    uint32_t serial{};
    std::array<Object, capacity> slots{};
    unsigned next{}, gathered{};
    bool fly{}, holding{}, blocked{};
    vec3 eye{};
    float pan{}, tilt{}, distance{}, clock{};
    Placement ghost{};
    bool current(SW* sw) const {
        return FModTestFloor(sw) && sw == world && sw->serial == serial;
    }
} room;

std::shared_ptr<GLOBSET> makeModel(Kind kind, bool ghost);
void buildCatalog(SW* world) {
    room.catalog = examples;
    auto& models = room.models;
    models.reserve(Count + std::size(decor));
    for (int i=0; i<Count; ++i) {
        auto& m = models.emplace_back();
        m.dimensions = exampleSize[i];
        if (i == Crate || i == Platform) m.box();
        m.draw.pglobset = makeModel(Kind(i),false);
        const size_t groups = m.draw.pglobset->aglob.size();
        m.draw.amatGlob.assign(groups,mat4(1));
        m.draw.afVisible.assign(groups,1);
        finishModel(m);
        room.catalog[i].preview = &m.draw;
    }
    for (const auto& def : decor) {
        const auto it = std::find_if(world->awe.begin(),world->awe.end(),[&](const WE& w) {
            return w.StrName() == def.group;
        });
        if (it == world->awe.end()) continue;
        for (auto* object : it->aplo) {
            if (!object || object->iclone || !FCidDerivedFrom(object->Cid(),S3CID(0x30))) continue;
            ItemModel model;
            if (!localModel(static_cast<ALO*>(object),def,model)) continue;
            addDeck(model,def.support);
            const int index = int(models.size());
            const auto& m = models.emplace_back(std::move(model));
            room.catalog.push_back({def.name,"Decor",m.deck.empty() ? "Venetië  /  Decorstuk" : "Venetië  /  Beloopbaar",
                                    index,&m.draw});
            if (trace()) std::printf("inventory: decor index=%d group=%s oid=%d size=%.1fx%.1fx%.1f\n",
                                    index,def.group,object->oid,2*m.dimensions.x,2*m.dimensions.y,m.dimensions.z);
            if (trace()) for (const auto& span : m.deck)
                std::printf("inventory: support index=%d y=%.1f..%.1f top=%.1f..%.1f\n",index,span.y0,span.y1,span.z0,span.z1);
            break;
        }
    }
}
bool solid(int kind) { return !room.models[kind].deck.empty(); }
vec3 sizeOf(int kind) { return room.models[kind].dimensions; }

// Reuse a single SW-owned collider per slot. Never replace an entry while
// attached to the sweep list, even when undoing and respawning in one tick.
bool bind(Object& o, SW* world) {
    if (!o.body) {
        OID oid = 0x7ffd0000;
        while (PloFindSwObjectByOid(world,oid)) {
            if (oid == 0x7ffdffff) return false;
            ++oid;
        }
        o.body = static_cast<ALO*>(PloNew(S3CID(0x30),world,nullptr,oid,-1));
        InitAloPhys(o.body);
        auto xf = std::make_unique<XF>();
        xf->palo = o.body;
        for (auto& ref : o.body->apxfRef) ref = xf.get();
        o.body->axf.push_back(std::move(xf));
    }
    auto* body = o.body;
    if (!body->fRemoved) RemoveLo(world,body);
    auto* xf = PxfObj(body);
    xf->mat = xf->matWorld = xf->matLoad = o.matrix();
    const auto& deck = room.models[o.kind].deck;
    body->asoe.clear();
    body->asoe.reserve(deck.size());
    for (const auto& span : deck) {
        auto& entry = body->asoe.emplace_back();
        span.build(entry);
        entry.pxf = xf;
        entry.palo = body;
    }
    SetLoSt(world,body,1);
    AddLo(world,body);
    CheckLoRootNow(world,body);
    if (Poxa(body) && FLoActive(body) && std::all_of(body->asoe.begin(),body->asoe.end(),
            [](const SOE& entry){return entry.fInOxa;})) return true;
    RemoveLo(world,body);
    return false;
}

void erase(Object& o) {
    if (o.body && !o.body->fRemoved) RemoveLo(room.world,o.body);
    if (trace()) std::printf("inventory: remove index=%d id=%u\n",int(o.kind),o.id);
    o.id = 0;
}

void place() {
    if (room.blocked) return TestInventoryFeedback("Houd de plek van je personage vrij",true);
    auto& slots = room.slots;
    auto it = std::find_if(slots.begin(),slots.end(),[](const Object& o){return !o.id;});
    if (it == slots.end()) return TestInventoryFeedback("Limiet bereikt (128). Gebruik Ctrl+Z",true);
    Object& o = *it;
    static_cast<Placement&>(o) = room.ghost;
    if (solid(o.kind) && !bind(o,room.world)) return TestInventoryFeedback("Plaatsen mislukt",true);
    o.id = ++room.next;
    o.hp = life(o.kind);
    o.cooldown = o.flash = o.walk = 0.f;
    if (trace()) std::printf("inventory: place index=%d id=%u xyz=%.1f,%.1f,%.1f yaw=%.1f solid=%d\n",
                             int(o.kind),o.id,o.pos.x,o.pos.y,o.pos.z,glm::degrees(o.yaw),int(solid(o.kind)));
    TestInventoryFeedback((room.catalog[o.kind].name + " geplaatst").c_str());
}

void undo() {
    auto& slots = room.slots;
    auto& last = *std::max_element(slots.begin(),slots.end(),[](auto& a,auto& b){return a.id < b.id;});
    if (!last.id) return TestInventoryFeedback("Er valt niets terug te draaien",true);
    erase(last);
    TestInventoryFeedback("Laatste plaatsing verwijderd");
}

vec3 forward(float pan) { return {std::cos(pan),std::sin(pan),0}; }

void beginFlight(vec3 feet) {
    // Look past the player at a free point on the floor, retaining the
    // native camera's horizontal heading. No change to the player or CM.
    const auto dir = g_cm.mat[0];
    room.pan = std::atan2(dir.y,dir.x);
    room.tilt = glm::radians(-27.f);
    // At 56 degrees FOV leave the lower fifth free for the placement HUD.
    room.eye = feet - 650.f*forward(room.pan) + 568.f*up;
    room.distance = 1300.f;
}

void navigate(const TestInventoryInput& in, float dt) {
    room.pan = std::remainder(room.pan - in.lookX*.003f,glm::radians(360.f));
    room.tilt = std::clamp(room.tilt - in.lookY*.003f,-1.52f,1.52f);
    const auto f = forward(room.pan);
    const auto move = f*in.forward + glm::cross(f,up)*in.right + up*in.up;
    room.eye += (dt * (in.fast ? 2600.f : 780.f) / std::max(1.f,glm::length(move))) * move;
    room.eye = glm::clamp(room.eye,vec3(-edge,-edge,40),vec3(edge,edge,12500));
}

// Keep the held object on the aiming ray. Below the horizon the ray stops
// at the floor. Looking higher or reducing reach supports floating builds.
void preview(const TestInventoryInput& in, float dt, vec3 feet) {
    const int kind = in.selected;
    const bool changed = !room.holding || room.ghost.kind != kind;
    auto& p = room.ghost;
    if (changed) {
        p.kind = kind;
        p.yaw = room.pan + glm::radians(180.f);
    }
    p.yaw = std::remainder(p.yaw + dt*in.rotate*glm::radians(90.f),glm::radians(360.f));
    room.distance = std::clamp(room.distance + in.wheel*90.f,240.f,6000.f);
    const auto ray = std::cos(room.tilt)*forward(room.pan) + up*std::sin(room.tilt);
    const float ground = ray.z < -.001f ? -room.eye.z/ray.z : room.distance;
    p.pos = room.eye + ray*std::min(room.distance,ground);
    const vec3 d = sizeOf(kind);
    const float c = std::abs(std::cos(p.yaw)), s = std::abs(std::sin(p.yaw));
    const vec2 limit = vec2(edge) - vec2(c*d.x+s*d.y,c*d.y+s*d.x);
    p.pos = glm::clamp(p.pos,vec3(-limit,0.f),vec3(limit,12000.f-d.z));
    if (p.pos.z < 1.f || npc(kind)) p.pos.z = 0;
    for (const auto& o : room.slots) {
        if (!o.id || !solid(o.kind)) continue;
        const auto pt = o.local(p.pos);
        for (const auto& span : room.models[o.kind].deck) {
            const float top = o.pos.z+span.height(pt.y);
            if (span.covers(pt) && p.pos.z+d.z > o.pos.z-.01f && p.pos.z < top) p.pos.z = top;
        }
    }
    room.blocked = solid(kind) && p.pos.z < feet.z+170 && p.pos.z+d.z > feet.z &&
        glm::all(glm::lessThan(glm::abs(p.local(feet)),vec2(d)+35.f));
    if (trace() && (changed || in.place || in.wheel || in.rotate || in.lookX || in.lookY))
        std::printf("inventory: ghost index=%d xyz=%.1f,%.1f,%.1f yaw=%.1f blocked=%d\n",
                    int(kind),p.pos.x,p.pos.y,p.pos.z,glm::degrees(p.yaw),int(room.blocked));
    room.holding = true;
}

// The playtest robots keep their own health and respond to the mapped
// action. No campaign damage, mission flags, currency or saves are touched.
bool canWalk(const Object& actor, vec3 next) {
    const auto d = sizeOf(actor.kind);
    if (std::max(std::abs(next.x),std::abs(next.y)) > edge-d.y) return false;
    bool supported = next.z <= 1;
    for (const auto& other : room.slots) {
        if (!other.id || &other == &actor) continue;
        if (solid(other.kind)) {
            const auto pt = other.local(next);
            for (const auto& span : room.models[other.kind].deck) {
                const float top = other.pos.z+span.height(pt.y);
                if (std::abs(next.z-top) < 1.f && span.covers(pt)) supported = true;
                if (top > next.z+1 && top-span.depth < next.z+d.z && span.covers(pt,d.x)) return false;
            }
        } else if (npc(other.kind) && std::abs(next.z-other.pos.z)<100.f) {
            const auto separation = [&](vec3 p){return glm::length(vec2(other.pos-p));};
            if (separation(next) < d.x+sizeOf(other.kind).x && separation(next) <= separation(actor.pos)) return false;
        }
    }
    return supported;
}

void play(STEP& player, vec3 feet, float dt) {
    const auto body = player.palo;
    Object* target = nullptr;
    float nearest = 1e6f;
    const bool strike = (g_joy.grfbtnPressed & BTN_Square) != 0;
    for (auto& o : room.slots) {
        if (!o.id || solid(o.kind) || o.kind >= Count) continue;
        o.cooldown = std::max(o.cooldown-dt,0.f);
        o.flash = std::max(o.flash-dt,0.f);
        const auto delta = feet-o.pos;
        const float gap = glm::length(vec2(delta));
        if (o.kind == Crystal) {
            if (gap < 74.f && delta.z > -122.f && delta.z < 104.f) {
                erase(o);
                ++room.gathered;
                TestInventoryFeedback(("Kristallen verzameld  " + std::to_string(room.gathered)).c_str());
                if (trace()) std::printf("inventory: collect count=%u\n",room.gathered);
            }
            continue;
        }
        if (o.kind == Spring) {
            if (o.cooldown == 0 && gap < 97.f && delta.z > -22.f && delta.z < 34.f && PxfPos(body)->kind == 1) {
                auto vel = VelAloPos(body);
                if (vel.z <= 60.f) {
                    vel.z = 1140.f;
                    SetAloVelocityTo(body,vel);
                    o.cooldown = .45f;
                    if (trace()) std::printf("inventory: spring id=%u vz=%.1f\n",o.id,vel.z);
                }
            }
            continue;
        }
        const bool ally = o.kind == Companion;
        const bool boss = o.kind == Boss;
        if (gap > (ally ? 5000.f : boss ? 1400.f : 940.f)) continue;
        const vec3 axis = gap > .01f ? vec3(vec2(delta)/gap,0) : forward(o.yaw);
        o.yaw = std::atan2(axis.y,axis.x);
        const float reach = boss ? 215.f : 162.f;
        const bool close = std::abs(delta.z)<135.f && gap < reach;
        if (strike && close && !ally && o.flash == 0 && gap < nearest) {
            target = &o;
            nearest = gap;
        }
        const float stop = ally ? 170.f : boss ? 135.f : 83.f;
        if (gap > stop && o.flash == 0) {
            float speed = ally ? 340.f : boss ? (o.hp <= 3 ? 295.f : 185.f) : 152.f;
            const auto step = std::min(speed*dt,gap-stop);
            auto next = o.pos + axis*step;
            if (canWalk(o,next)) {
                o.pos = next;
                o.walk += step*.047f;
            }
        } else if (boss && close && !strike && o.cooldown == 0 && o.flash == 0 && PxfPos(body)->kind == 1) {
            SetAloVelocityTo(body,axis*405.f + up*310.f);
            o.cooldown = 1.65f;
            if (trace()) std::printf("inventory: boss push id=%u\n",o.id);
        }
    }
    if (!target) return;
    auto& o = *target;
    --o.hp;
    o.flash = .22f;
    o.cooldown = 1.15f;
    if (trace()) std::printf("inventory: hit index=%d id=%u hp=%d\n",int(o.kind),o.id,o.hp);
    const auto& name = room.catalog[o.kind].name;
    if (o.hp > 0) {
        TestInventoryFeedback((name+"  "+std::to_string(o.hp)+" / "+std::to_string(life(o.kind))).c_str());
    } else {
        TestInventoryFeedback((name+" verslagen").c_str());
        erase(o);
    }
}
} // namespace

void UpdateModTestObjects(SW* world, float dt) {
    if (!FModTestFloor(world) || slyforge::privateObjectRequested() || !g_transition.fWorldDataLoaded ||
        g_transition.fPending || FMenuShown() || FShopShown() || FGadgetMenuShown() || FJobHelpShown() ||
        !(dt > 0.f)) return;
    auto* player = PstepFromLo(PloPoCurrent(world));
    if (!player || !player->palo || !player->palo->fInWorld || !PxfObj(player->palo) || !PxfPos(player->palo)) return;
    if (!room.current(world)) {
        room = {};
        room.world = world;
        room.serial = world->serial;
        buildCatalog(world);
    }
    dt = std::min(dt,.1f);
    const auto feet = vec3(PxfObj(player->palo)->matWorld * glm::vec4(vec3(player->vecBase),1));
    const auto& in = UpdateTestInventory(world,room.catalog);
    if (in.fly != room.fly) {
        room.fly = in.fly;
        if (room.fly) beginFlight(feet);
        if (trace()) std::printf("inventory: mode=%s\n",room.fly ? "fly" : "play");
    }
    if (in.open) return;
    room.clock += dt;
    if (in.undo) undo();
    if (room.fly) {
        navigate(in,dt);
        if (in.selected >= 0 && in.selected < int(room.catalog.size())) {
            preview(in,dt,feet);
            if (in.place) place();
            return;
        }
    } else if (room.next && !FTestInventoryCapture()) {
        play(*player,feet,dt);
    }
    room.holding = false;
}

void ApplyModTestCamera(SW* world, CAMERA& camera) {
    if (!room.current(world) || !room.fly || !FTestInventoryView() || g_transition.fPending || FMenuShown()) return;
    camera.pos = room.eye;
    camera.yaw = glm::degrees(room.pan);
    camera.pitch = glm::degrees(room.tilt);
    camera.fMat = false;
    camera.fovY = 56.f;
    camera.sNear = 7.f;
}

namespace {
// Original, tiled materials. The preview and solid passes sample the same
// bitmap. Stable addresses let the renderer share each image across copies.
enum Surface { Paint, Planks, Steel, Stripes };
struct Material {
    BMP bmp;
    SHD shader[2];
    void init(Surface style) {
        constexpr int size = 128;
        if (style != Paint) {
            std::vector<uint8_t> pixels;
            pixels.reserve(size*size*4);
            for (int y=0; y<size; ++y) for (int x=0; x<size; ++x) {
                const int noise = int((x*419u+y*373u+x*y*367u)%17u)-8;
                if (style == Planks) {
                    const float knot = std::sin(x*.049f+y*.074f)+std::sin(x*.147f-y*.043f);
                    int light = int(12.f*std::sin(y*1.1f+knot)+8.f*std::sin(y*2.7f+knot))+noise;
                    if (y%32 < 2) light = -62;
                    if (y%32 == 2) light = 31;
                    for (int channel : {189,113,61})
                        pixels.push_back(uint8_t(std::clamp(channel+light,15,255)));
                } else if (style == Steel) {
                    int light = noise + ((((x+y)%32)<3 || ((x-y+size)%32)<3) ? 18 : 0);
                    if (x%64 < 2 || y%64 < 2) light = -24;
                    for (int channel : {80,105,133}) pixels.push_back(uint8_t(channel+light));
                } else {
                    const bool yellow = (x+y)%32<16;
                    for (int channel : {yellow?244:29,yellow?183:39,51})
                        pixels.push_back(uint8_t(channel+noise));
                }
                pixels.push_back(128);
            }
            bmp.dx = bmp.dy = size;
            bmp.cb = uint32_t(pixels.size());
            bmp.pab = std::make_shared<const std::vector<uint8_t>>(std::move(pixels));
        }
        for (auto& sh : shader) {
            auto& pass = sh.apass.emplace_back();
            pass.fTextured = style != Paint;
            pass.fBlend = &sh == &shader[1];
            pass.test = 0x50000;
            pass.alpha = 0x44;
            sh.cregs = sh.cframe = 1;
            if (pass.fTextured) {
                auto& tex = sh.atex.emplace_back();
                tex.pshd = &sh;
                tex.apbmp.push_back(&bmp);
                tex.apclut.push_back(nullptr);
            }
        }
    }
};

SHD* shader(Surface surface, bool preview) {
    static std::array<Material,4> materials;
    auto& mat = materials[surface];
    if (mat.shader[0].apass.empty()) mat.init(surface);
    return &mat.shader[preview];
}

// Chamfered prisms and tapered rings give the props and robots distinct
// silhouettes. Colours in the catalog below are conventional 0xRRGGBB.
struct Model {
    bool ghost;
    std::shared_ptr<GLOBSET> data = std::make_shared<GLOBSET>();
    float scale = 1;
    void batch() {
        auto& glob = data->aglob.emplace_back();
        glob.rp3 = 2;
        glob.rp = Rp2FromRp3(glob.rp3);
        glob.rtck = -1;
        glob.sMRD = 1e10f;
        glob.fDraw = true;
    }
    void prism(vec3 center, vec3 half, unsigned rgb, float chamfer = .18f,
               float top = 1.f, Surface material = Paint, float angle = 0.f) {
        auto& g = data->aglob.back();
        auto* sh = shader(material,ghost);
        if (g.asubglob.empty() || g.asubglob.back().pshd != sh) {
            auto& s = g.asubglob.emplace_back();
            s.pshd = sh;
            s.ivtxFirst = uint32_t(g.avtx.size());
            s.firstIndex = uint32_t(g.aindex.size());
        }
        auto& sub = g.asubglob.back();
        const float k = 1.f-chamfer;
        const vec2 loop[]{{k,1},{-k,1},{-1,k},{-1,-k},{-k,-1},{k,-1},{1,-k},{1,k}};
        auto point = [&](int i, bool upper) {
            const auto v = loop[i%8] * vec2(half) * (upper ? top : 1.f);
            const float c = std::cos(angle), s = std::sin(angle);
            return (center + vec3(c*v.x-s*v.y,s*v.x+c*v.y,upper ? half.z : -half.z))*scale;
        };
        auto face = [&](vec3 a,vec3 b,vec3 c,vec3 d,bool cap) {
            const auto normal = glm::normalize(glm::cross(b-a,c-a));
            const float lighting = std::min(1.f,.77f + .23f*normal.z + .12f*normal.x - .09f*normal.y);
            vec3 tint((rgb>>16)&255,(rgb>>8)&255,rgb&255);
            if (ghost) tint = glm::mix(tint,vec3(94,235,255),.44f);
            tint *= lighting * (material == Paint ? 1.f : 128.f/255.f);
            const uint32_t rgba = uint32_t(tint.x) | (uint32_t(tint.y)<<8) | (uint32_t(tint.z)<<16)
                | (ghost ? 0x46000000u : 0x80000000u);
            const auto first = uint32_t(g.avtx.size());
            for (const auto& p : {a,b,c,d}) {
                auto& v = g.avtx.emplace_back();
                v.pos = p;
                v.normal = normal;
                const auto uv = cap ? vec2(p) : vec2(std::abs(normal.x)>.7f ? p.y : p.x,p.z);
                v.uv = uv / (material == Stripes ? 168.f : 132.f);
                v.rgbaA = v.rgbaSrc = v.rgbaB = rgba;
                g.sRadius = std::max(g.sRadius,glm::length(p));
            }
            g.aindex.insert(g.aindex.end(),{first,first+1,first+2,first,first+2,first+3});
        };
        for (int i=0; i<8; ++i) face(point(i,false),point(i+1,false),point(i+1,true),point(i,true),false);
        for (int i=1; i<=5; i+=2) {
            face(point(0,true),point(i,true),point(i+1,true),point(i+2,true),true);
            face(point(0,false),point(i+2,false),point(i+1,false),point(i,false),true);
        }
        sub.cvtx = uint32_t(g.avtx.size())-sub.ivtxFirst;
        sub.indexCount = uint32_t(g.aindex.size())-sub.firstIndex;
        data->sRadius = std::max(data->sRadius,g.sRadius+12.f);
    }
};

constexpr unsigned ink = 0x18283c, slate = 0x344c6b, gold = 0xffc553, white = 0xf2fbff;
std::shared_ptr<GLOBSET> makeModel(Kind kind, bool ghost) {
    Model m{ghost};
    m.batch();
    switch (kind) {
    case Crate:
        m.prism({0,0,66},{64,64,65},0xffffff,.07f,1,Planks);
        for (int i : {-1,1}) {
            m.prism({0,0,66+i*59.f},{66,66,7},ink,.09f);
            m.prism({i*47.f,0,66},{6,65,66},slate);
            m.prism({0,i*47.f,66},{65,6,66},slate);
            for (int j : {-1,1}) {
                m.prism({i*64.f,0,79},{3,11,13},gold);
                m.prism({i*65.f,j*47.f,116},{2,3,3},gold);
            }
        }
        break;
    case Platform:
        m.prism({0,0,21},{228,142,21},0xffffff,.05f,1,Steel);
        m.prism({0,0,21},{230,144,9},0xffffff,.05f,1,Stripes);
        for (int i : {-1,1}) {
            m.prism({0,i*138.f,41},{216,4,1.3f},gold);
            m.prism({i*223.f,0,41},{4,128,1.3f},gold);
        }
        break;
    case Crystal:
        m.prism({0,0,50},{1,1,27},0x36ccf1,.58f,30);
        m.prism({0,0,87},{30,30,10},0x91f6ff,.58f,.52f);
        m.prism({0,0,76},{31,31,2},white,.58f);
        break;
    case Spring:
        m.prism({0,0,5},{95,95,5},ink,.58f);
        m.prism({0,0,9},{89,89,2},gold,.58f);
        m.prism({0,0,10},{77,77,2},slate,.58f);
        for (int i : {-1,1}) for (int j : {-1,1})
            m.prism({i*21.f,j*18.f,12},{7,23,1},0x59efbc,.06f,1,Paint,j*.62f);
        break;
    default: {
        const auto color = kind == Companion ? 0x47d9bc : kind == Guard ? 0xf06a45 : 0xa375ed;
        if (kind == Boss) m.scale = 1.74f;
        m.prism({0,0,66},{20,26,27},ink);
        m.prism({0,0,73},{23,31,19},color,.22f,1.08f);
        m.prism({24,0,76},{3,13,9},slate);
        m.prism({27,0,76},{1,8,4},kind == Boss ? gold : white);
        m.prism({0,0,114},{26,34,21},color,.26f);
        m.prism({23,0,112},{6,30,13},ink,.17f);
        for (int i : {-1,1}) m.prism({29,i*13.f,113},{2,4,6},white);
        if (kind == Companion) {
            m.prism({0,0,145},{2,2,11},ink);
            m.prism({0,0,157},{7,7,7},gold,.58f);
        } else if (kind == Guard) {
            m.prism({3,0,132},{33,37,5},ink);
            m.prism({0,0,140},{28,34,10},0xce392f,.22f,.77f);
        } else {
            m.prism({0,0,137},{28,36,6},gold);
            for (int i : {-1,0,1}) m.prism({15,i*26.f,152},{10,9,16},gold,.18f,.15f);
        }
        for (int i : {-1,1}) {
            m.batch();
            m.prism({0,i*15.f,28},{11,10,20},slate);
            m.prism({5,i*15.f,10},{19,12,10},ink);
            m.prism({0,-i*41.f,72},{12,12,16},color);
            m.prism({4,-i*41.f,51},{13,13,12},ink);
        }
        break;
    }
    }
    return m.data;
}

void append(SCENE& scene, const Placement& p, const Object* object) {
    const auto& model = room.models[p.kind];
    SCENEGLOBSET draw = model.draw;
    if (!object) {
        if (p.kind < Count) {
            static std::shared_ptr<GLOBSET> ghosts[Count];
            if (!ghosts[p.kind]) ghosts[p.kind] = makeModel(Kind(p.kind),true);
            draw.pglobset = ghosts[p.kind];
        } else {
            draw.gAlpha = draw.gAlpha2 = .52f;
        }
    }
    auto transform = p.matrix();
    if (object && p.kind == Crystal) {
        transform = glm::rotate(transform,room.clock*1.7f,up);
        transform[3].z += 9.f*std::sin(room.clock*3.f);
    }
    for (auto& m : draw.amatGlob) m = transform*m;
    draw.posBounds = draw.posLight = vec3(transform*glm::vec4(draw.posBounds,1));
    if (object && npc(p.kind)) {
        const float delta = std::sin(object->walk);
        draw.amatGlob[0][3].z += 2.f*std::sin(room.clock*3.f + float(object->id)) + 18.f*object->flash;
        draw.gFlash = std::min(object->flash*8.f,1.f);
        for (int i=1; i<=2; ++i) {
            const float stride = i == 1 ? delta : -delta;
            draw.amatGlob[i] = glm::translate(transform,vec3(stride*10.f,0,std::max(0.f,stride)*6.f));
        }
    }
    const auto& mesh = draw.pglobset;
    if (!mesh->aglob.front().pgl) {
        SCENE upload;
        upload.aglobset.push_back(draw);
        BuildSceneGpu(upload);
        if (!mesh->aglob.front().pgl) return;
    }
    if (scene.aglobset.size() == scene.aglobset.capacity()) InvalidateSceneLookups();
    scene.aglobset.push_back(std::move(draw));
}
} // namespace

ModTestObjectsDrawScope::ModTestObjectsDrawScope(SCENE& target, SW* world)
    : scene(target), initial(target.aglobset.size()) {
    if (!room.current(world)) return;
    for (const auto& o : room.slots) if (o.id) append(scene,o,&o);
    if (room.holding && room.fly && FTestInventoryView() && !FTestInventoryOpen()) append(scene,room.ghost,nullptr);
}
ModTestObjectsDrawScope::~ModTestObjectsDrawScope() {
    while (scene.aglobset.size() > initial) scene.aglobset.pop_back();
}
} // namespace sly3
#endif
