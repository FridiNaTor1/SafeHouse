#pragma once

// Called by the authorized atlas command, then by the normal game loop.
// Only value data and immutable owned package geometry cross an unload.
// Never keep references to a guest, atlas or streamed source world.
#include "../activate.h"
#include "../../tools/SlyForgeSDK/guest/include/sly/atlas.h"
#include "../actor.h"
#include "../aijobs.h"
#include "../alo.h"
#include "../cm.h"
#include "../disc.h"
#include "../display.h"
#include "../game/scptgame3.h"
#include "../game/ship3.h"
#include "../game/sly3.h"
#include "../game/task3.h"
#include "../guard.h"
#include "../hud.h"
#include "../joy.h"
#include "../jump.h"
#include "../menu.h"
#include "../mod_test_world.h"
#include "../player3.h"
#include "../po.h"
#include "../physworld.h"
#include "../porttext.h"
#include "../promptglyph.h"
#include "../region.h"
#include "../render.h"
#include "../screenrt.h"
#include "../savedata.h"
#include "../jt.h"
#include "../shop.h"
#include "../sly.h"
#include "../so.h"
#include "../sw.h"
#include "../transition.h"
#include "../update.h"
#include "crew.h"
#include "voyage.h"
#include "voyage_end.h"
#include "world_tile.h"
#include "spatial_api.h"
#include "ui_game.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <optional>

extern int g_iframeMain;
extern LO* g_ploStartPlaced3;
extern int g_iframeStartPlaced3;
extern bool g_fSpawnersPaused;

namespace slyforge::port {
// All positions are in the destination's original centimetres. The local
// ship +X is forward, +Y points to the pier and +Z points up.
struct Berth {
    int record = -1;
    glm::vec3 centreLocal{}, shoreLocal{};
    glm::vec2 outward{}, forward{};
    glm::vec3 landingLocal{};
    int skipper = crew::sly;
    sly::atlas::Harbour design{};
    sly::atlas::Passage passage{};
    commands::atlasApi::HarbourArt art{};
};

namespace detail {
enum class Phase { Idle, Docking, Ashore, Returning };
struct Trip {
    Phase phase = Phase::Idle;
    int sea = -1;
    Berth dock;
    std::optional<glm::vec3> wheel;
    uint32_t serial = 0;
    unsigned ticks = 0;
    unsigned retryMoorAt = 0;
    bool revisiting = false;
    bool nativeEntry = false;
    bool byCode = false;
    bool returningAfterFinale = false;
    bool grounded = false;
    bool nearWheel = false;
    bool boarding = false;
};
inline Trip trip;
inline std::array<Berth,sly3::EP_Max> harbours{};
inline std::array<Berth,sly3::EP_Max> linked{};
inline uint32_t harbourSerial = 0;
inline std::optional<Berth> pendingReturn;
inline uint32_t returnSerial = 0;

inline bool trace() {
    static const bool enabled = [] {
        const auto* value = std::getenv("SLY3_PORT_TRACE");
        return value && *value && *value != '0';
    }();
    return enabled;
}

inline bool lookup(int record) {
    const auto name = g_disc.SzWorldElf(record);
    return name == "p_ext" || name == "v_ext" || name == "h_ext" ||
           name == "c_ext" || name == "o_ext" || name == "m_ext";
}

inline bool warp(SW* world, int target) {
    if (target <= 0 || g_transition.fPending || g_transition.fWipeReq) return false;
    RequestWorldWarp(world, target, sly3::POINT_DEFAULT, -1);
    return g_transition.fPending && IworldOfChk(g_transition.req.abChk) == target;
}

inline bool depart(SW* world, const char* reason) {
    if (!warp(world, trip.sea)) return false;
    voyage::leavingHub();
    g_ploStartPlaced3 = nullptr;
    trip.phase = Phase::Returning;
    if (trace()) std::printf("mod port: return from=%d world=%d frame=%d reason=%s\n",
                             trip.dock.record, trip.sea, g_iframeMain, reason);
    return true;
}

inline void report(SW* world, const char* event) {
    if (!trace()) return;
    int guards = 0, active = 0;
    for (const auto& item : world->aploAll) {
        auto* lo = item.get();
        if (!lo || !lo->fInWorld || lo->fRemoved || !FLoGuard(lo)) continue;
        auto* guard = PguardFromLo(lo);
        if (!guard || guard->n33C <= 0) continue;
        ++guards;
        if (FLoActive(lo)) ++active;
    }
    auto* player = PloPoCurrent(world);
    auto* actor = player ? PactorFromLo(player) : nullptr;
    auto p = player ? PosLoWorld(player) : glm::vec3(0.f);
    std::printf("mod port: %s world=%d frame=%d tick=%u player=%d position=%.1f,%.1f,%.1f "
                "floor=%d control=%d guards=%d active=%d aiPause=%d spawnPause=%d\n",
                event, g_transition.iwrecCur, g_iframeMain, trip.ticks, player ? player->oid : -1,
                p.x,p.y,p.z, int(actor && actor->pxpFloor), int(player && NPoEnabled(player)==1 && (g_grfjoyt&2)),
                guards, active, g_gamepause.c84, int(g_fSpawnersPaused));
    std::fflush(stdout);
}

// Match the native water sweep over the player. A volume's broad-phase
// sphere can include a whole dry pier. Clip the actual BSP first.
inline ALO* waterAt(glm::vec3 floor, const ACTOR& actor) {
    const glm::vec3 feet = floor + glm::vec3(0,0,2);
    const glm::vec3 centre = floor - glm::vec3(0,0,actor.vecBase.z);
    const glm::vec3 head = centre + glm::vec3(0,0,std::max(5.f,actor.sWaterHeight));
    for (auto* box : g_physw.apoxaActive) {
        if (!box || (box->grf & 4) || !box->pso || !box->pso->fInWorld
            || !FCidDerivedFrom(box->pso->Cid(), S3CID(0x59))) continue;
        if (!(box->grf & 1) && (floor.x < box->posMin.x || floor.x > box->posMax.x
            || floor.y < box->posMin.y || floor.y > box->posMax.y
            || feet.z > box->posMax.z || head.z < box->posMin.z)) continue;
        for (const auto& entry : box->pso->asoe) {
            if (entry.f50) continue;
            LSG span{};
            if (ClipSegmentEntry(&entry,feet,head,1,&span) && span.t1>span.t0) return box->pso;
        }
    }
    return nullptr;
}

inline bool landing(SW* world, const ACTOR& actor, glm::vec3 origin, glm::vec3& floor) {
    // The projected pier endpoint is on the original level collision.
    // Activate that neighbourhood once, then try the join and successively
    // wider rings along eight short connected paths (at most six metres).
    g_actview.posCm = origin;
    g_actview.grfCm = static_cast<uint32_t>(g_cm.nCur);
    UpdateSwActivation(world);
    const glm::vec2 directions[] = {{1,0},{-1,0},{0,1},{0,-1},
        {.7071f,.7071f},{-.7071f,.7071f},{.7071f,-.7071f},{-.7071f,-.7071f}};
    const glm::vec2 along = -trip.dock.outward;
    const glm::vec2 side(-along.y, along.x);
    float z[8]{};
    bool blocked[8]{};
    for (int step=0; step<=8; ++step) {
        for (int d=0; d<(step ? 8 : 1); ++d) {
            if (blocked[d]) continue;
            const auto delta = directions[d].x * along + directions[d].y * side;
            const auto xy = glm::vec2(origin) + delta * (75.f * step);
            glm::vec3 p(xy, step ? z[d] : origin.z);
            const bool hit = FDropOnGround(&p, step ? 65.f : 125.f, step ? -65.f : -250.f, false)
                && spatialApi::finite(p);
            if (!step) {
                for (auto& h : z) h = hit ? p.z : origin.z;
            } else if (hit) z[d] = p.z;
            if (!hit) {
                if (step) blocked[d] = true;
                else if (trace()) std::printf("mod port: no ground at %.1f,%.1f,%.1f\n",
                                              origin.x,origin.y,origin.z);
                continue;
            }
            if (auto* water = waterAt(p, actor)) {
                if (!step && trace()) std::printf("mod port: wet floor at %.1f,%.1f,%.1f water=%d\n",
                                                  p.x,p.y,p.z,water->oid);
                continue;
            }
            // Avoid the underside of an overhang and roofs with no room
            // above the character. Ignore the actor being repositioned.
            // This trusted placement already has the destination active.
            // Use the nearby solid entries like FDropOnGround. A guest ray
            // may hit its mesh budget scanning an entire hub (m_ext).
            ALO* ceiling=nullptr;
            const auto from=p+glm::vec3(0,0,8),to=p+glm::vec3(0,0,158);
            for (const auto* box:g_physw.apoxaActive) {
                if (!box || !box->pso || box->pso==actor.palo || !box->pso->fInWorld ||
                    (box->grf&4) || glm::any(glm::lessThan(box->posMax,from)) ||
                    glm::any(glm::greaterThan(box->posMin,to))) continue;
                for (const auto* entry:box->apsoe) {
                    if (!entry || entry->f48 || entry->f50 || !entry->palo || entry->palo==actor.palo ||
                        !FAloStill(entry->palo) || entry->bsp.abspn.empty()) continue;
                    LSG span{};
                    if (ClipSegmentEntry(entry,from,to,1,&span)) { ceiling=entry->palo; break; }
                }
                if (ceiling) break;
            }
            if (ceiling) {
                if (step) blocked[d] = true;
                else if (trace()) std::printf("mod port: blocked floor at %.1f,%.1f,%.1f object=%d\n",
                                              p.x,p.y,p.z,ceiling->oid);
                continue;
            }
            if (trace()) std::printf("mod port: dry join=%.1f,%.1f,%.1f floor=%.1f,%.1f,%.1f offset=%.0fcm\n",
                                     origin.x,origin.y,origin.z,p.x,p.y,p.z,75.f*step);
            floor = p + glm::vec3(0,0,10);
            return true;
        }
    }
    return false;
}

inline bool place(SW* world) {
    // The destination is a live hub. Keep its tasks, script listeners and
    // deferred events intact when moving the player to the landing.
    sly3::InstallPlayerHooks3();
    auto* player = crew::resolve(world, trip.dock.skipper);
    auto* actor = player ? PactorFromLo(player) : nullptr;
    if (!actor || actor->palo != player || !PxfObj(actor->palo) || !PxfPos(actor->palo)) return false;
    if (player->paloParent) SetAloParent(actor->palo, nullptr, nullptr, 15);
    if (player->fRemoved) AddLo(world, player);
    if (!player->fInWorld || player->fRemoved || player->paloParent) return false;

    // This landing runs before the first normal physics update. The water
    // and ground entries must already be in their final world transforms.
    RefreshSwPhysWorldNow(world);
    glm::vec3 floor;
    if (!landing(world,*actor,trip.dock.landingLocal,floor) &&
        !landing(world,*actor,trip.dock.shoreLocal,floor)) return false;
    const auto inland = -trip.dock.outward;
    const float turn = glm::radians(float(trip.dock.design.landingTurnDegrees));
    const auto along = inland*std::cos(turn) + glm::vec2(-inland.y,inland.x)*std::sin(turn);
    const glm::mat4 pose(glm::vec4(along,0,0), glm::vec4(-along.y,along.x,0,0),
                         glm::vec4(0,0,1,0), glm::vec4(floor,1));
    ReleaseActorForTeleport3(actor);
    TeleportAloMat(player, pose, nullptr);
    WakeAlo(actor->palo);
    // m_ext's attract script selects Sly after startup has already enabled
    // the skipper. EnablePo(1) skips the handoff if that pad still reads 1.
    // Release just that stale binding so the native switch also takes the
    // pad away from the intro actor and moves the camera to the skipper.
    if (PloPoCurrent(world) != player && NPoEnabled(player) == 1) {
        if (trace()) {
            const auto* previous = PloPoCurrent(world);
            std::printf("mod port: rebind world=%d previous=%d skipper=%d\n",
                        trip.dock.record, previous ? previous->oid : -1, player->oid);
        }
        EnablePo(world, player, 0);
    }
    EnablePo(world, player, 1);
    if (PloPoCurrent(world) != player || NPoEnabled(player) != 1) {
        const auto* current = PloPoCurrent(world);
        std::fprintf(stderr, "mod port: controller rejected world=%d skipper=%d current=%d control=%d slots=%d\n",
                     trip.dock.record, player->oid, current ? current->oid : -1, NPoEnabled(player), CpoRegistered());
        return false;
    }
    NotifyActorJumpKind(actor, 0); // Dispatch to this character's own ground state.
    g_transition.ploPlayer = player;
    // Ignore water contacts left over from the file's spawn for two
    // frames, exactly like FStartPlayer3 and UpdateActorWater.
    g_ploStartPlaced3 = player;
    g_iframeStartPlaced3 = g_iframeMain;
    g_cm.fCut = 2;
    g_cm.radCutPan = std::atan2(-along.y, -along.x);
    g_cm.radCutTilt = .1974f + std::atan(-.25f * g_cm.yScreenRange);
    return true;
}
} // namespace detail

// Codes can reach an island long before its scenery has streamed in. Keep
// the validated harbour values in local coordinates across the world unload.
inline void registerHarbour(int record, const sly::atlas::Region& region, const sly::atlas::Harbour& plan,
                            const sly::atlas::Passage& passage,const commands::atlasApi::HarbourArt& art) {
    using namespace detail;
    const int chapter=voyage::episodeFor(region.source);
    if (!g_psw || !sly3::FModTestWorld(g_psw) || chapter<0 || !lookup(record)) return;
    if (harbourSerial!=g_psw->serial) {
        harbours={};
        linked={};
        harbourSerial=g_psw->serial;
    }
    commands::atlasApi::DockPlacement dock{float(region.centerX),float(region.centerY),0.f,0.f};
    dock.design=&plan;
    dock.orient(region.source);
    const auto inverse=glm::transpose(commands::atlasApi::islandBasis(&plan));
    const auto centre=inverse*glm::vec3(region.centerX-region.x,region.centerY-region.y,-region.z)*100.f;
    const glm::vec2 out(inverse*glm::vec3(dock.outX,dock.outY,0.f));
    const auto shore=centre+glm::vec3(-out*dock.landing,dock.height)*100.f;
    // The usual arrival projects the quay and steps inland. place() validates
    // the actual native floor, clearance and water even on an unvisited island.
    auto& berth=harbours[chapter];
    berth={record,centre,shore,out,{-out.y,out.x},shore-glm::vec3(out*110.f,0.f),crew::sly,plan};
    berth.design.owner=0;
    berth.art=art;
    auto& other=linked[chapter];
    other={};
    if (!passage.level[0]) return;
    // Keep the hub's return coordinates independent of its interior berth.
    const auto d=glm::normalize(glm::vec2(passage.axisX,passage.axisY));
    const auto f=glm::vec2(-d.y,d.x);
    const auto p=glm::vec2(passage.mouthX,passage.mouthY);
    other.record=g_disc.IworldFromName(passage.level);
    other.shoreLocal={p+d*float(passage.quayDistance),float(passage.quayZ)};
    other.centreLocal={p+d*float(passage.shipDistance)-f*float(passage.shipRight),float(passage.waterZ)};
    other.outward=d;
    other.forward=f;
    other.passage=passage;
    other.art=art;
}

// An empty result leaves the game's own code path in charge.
inline std::optional<bool> episodeCheat(SW* world, int chapter) {
    using namespace detail;
    if (!voyage::active() && !(voyage::practice && harbourSerial)) return {};
    if (chapter==sly3::EP_Intro) chapter=sly3::EP_Isle; // Both land on Kaine.
    if (chapter<sly3::EP_Venice || chapter>=sly3::EP_Max || !world || world!=g_psw ||
        !g_transition.fWorldDataLoaded || world->ploExitPending || g_transition.fPending ||
        g_transition.fWipeReq || trip.phase==Phase::Docking || trip.phase==Phase::Returning) return false;
    const int sea=g_disc.IworldFromName("p_at_sea");
    Berth dock=harbours[chapter];
    if (dock.record<=0 || sea<=0) return false;
    auto* player=PloPoCurrent(world);
    if (trip.phase==Phase::Idle) {
        // Only the free sailing world owns a trial ship. A native Pirate
        // mission can use this same record while our trip remains Ashore.
        if (!player || !sly3::FModTestWorld(world) || g_transition.iwrecCur!=sea ||
            world->serial!=harbourSerial) return false;
        bool captured=false;
        for (auto* ship:world->mpcidaplo[0x58]) {
            if (!ship || !ship->fInWorld || ship->fRemoved) continue;
            auto* owner=PloShipOwner3(ship);
            if (!owner || (ship!=player && owner!=player && TrialCabin3(ship)!=player) ||
                owner!=crew::resolve(world,owner->oid)) continue;
            auto* actor=PactorFromLo(owner);
            if (!actor || !commands::atlasApi::holdPose(world,static_cast<ALO*>(ship),actor->palo)) return false;
            player=owner;
            captured=true;
            break;
        }
        if (!captured) return false;
    } else if (trip.serial!=world->serial) return false;
    const int skipper=player && player==crew::resolve(world,player->oid) ? int(player->oid) : trip.dock.skipper;
    bool nativeEntry=false;
    if (!voyage::changeEpisode(world,chapter,dock.record,nativeEntry)) return false;
    if (crew::available(skipper)) dock.skipper=skipper;
    pendingReturn.reset();
    trip={};
    trip.phase=Phase::Docking;
    trip.byCode=true;
    trip.nativeEntry=nativeEntry;
    trip.sea=sea;
    trip.dock=dock;
    if (trace()) std::printf("mod port: episode code chapter=%d berth=%d target=%d native=%d skipper=%d\n",
        chapter,dock.record,IworldOfChk(g_transition.req.abChk),int(nativeEntry),dock.skipper);
    return true;
}

inline bool request(SW* world, int record, glm::vec3 localLandingCm, glm::vec2 inland,
                    glm::vec3 centreLocal,glm::vec3 apron,const sly::atlas::Harbour& design,
                    const commands::atlasApi::HarbourArt& art) {
    using namespace detail;
    if (trip.phase != Phase::Idle || !world || world != g_psw || !sly3::FModTestWorld(world)
        || !g_transition.fWorldDataLoaded || g_transition.wipes != WIPES_Idle
        || g_transition.iwrecCur != g_disc.IworldFromName("p_at_sea") || !lookup(record)
        || !spatialApi::valid(spatialApi::point(localLandingCm))
        || !spatialApi::valid(spatialApi::point(centreLocal))
        || !spatialApi::valid(spatialApi::point(apron))) return false;
    const float length = glm::length(inland);
    if (!(length > .001f) || !std::isfinite(length)) return false;
    const auto out = -inland / length;
    // GetShipHelm3 validates the live trial owner and the controlled PO
    // both while steering and while walking the deck.
    float helm[3], forward[3];
    for (auto* ship : world->mpcidaplo[0x58]) {
        if (!ship || !GetShipHelm3(ship, helm, forward)) continue;
        auto* skipper = PloShipOwner3(ship);
        if (!skipper || skipper != crew::resolve(world, skipper->oid) ||
            !skipper->fInWorld || skipper->fRemoved) return false;
        if (!crew::available(skipper->oid)) return false;
        const int chapter=voyage::episodeFor(g_disc.SzWorldElf(record));
        const bool start=voyage::nativeStart(chapter);
        voyage::visit(chapter);
        if (!(start ? voyage::startEpisode(world,chapter) : warp(world,record))) {
            voyage::cancelVisit();
            return false;
        }
        pendingReturn.reset();
        trip = {};
        trip.phase = Phase::Docking;
        trip.nativeEntry=start;
        trip.sea = g_transition.iwrecCur;
        trip.dock = {record, centreLocal, localLandingCm, out, {-out.y,out.x},apron,skipper->oid};
        trip.dock.design=design;
        trip.dock.art=art;
        trip.dock.design.owner=0;
        if (trace()) std::printf("mod port: requested from=%d world=%d ship=%d frame=%d skipper=%d\n",
                                 trip.sea, trip.dock.record, ship->oid, g_iframeMain, trip.dock.skipper);
        return true;
    }
    return false;
}

inline bool venicePlaytest() {
    using namespace detail;
    // Called just before PswUpdateTransition, including checkpoint reloads.
    if (voyage::active() && trip.phase==Phase::Ashore && !voyage::exploring() &&
        voyage::redirectEnding(g_psw,trip.dock.record)) {
        trip.phase=Phase::Docking;
        trip.nativeEntry=false;
        trip.returningAfterFinale=true;
        trip.dock.skipper=crew::sly;
        voyage::save();
    }
    const bool arriving = trip.phase == Phase::Docking && !trip.nativeEntry
        && g_transition.fPending && IworldOfChk(g_transition.req.abChk) == trip.dock.record;
    crew::arriveAtIsle=arriving && trip.dock.record==g_disc.IworldFromName("m_ext");
    crew::loadMurrayAtPrologue = arriving && trip.dock.skipper == crew::murray
        && trip.dock.record == g_disc.IworldFromName("m_ext");
    // Real chapter entry and ordinary revisits keep the native movie,
    // task state and player. Only the disposable free visit is primed.
    if (voyage::active() && !voyage::exploring()) return false;
    // Prime the isolated sea trial before reading the destination's
    // option sets. A fresh chapter's opening would otherwise repossess
    // the camera, the player and the AI at the end of the gangway.
    if (arriving) {
        const auto level=g_disc.SzWorldElf(trip.dock.record);
        const char* intro=level=="o_ext"?"t2_intro":level=="h_ext"?"t3_intro":
                          level=="m_ext"?"t6_intro":nullptr;
        if (intro) {
            CRef done;
            done.SetS32(3);
            const bool primed=FSetProgress({intro,"state"},done);
            if (crew::arriveAtIsle) {
                // Kaine shares its world with the title sequence. Finish
                // the presentation tasks only in this temporary record.
                FSetProgress({"t0_intro","state"},done);
                FSetProgress({"t0_attract_mode","state"},done);
                CRef prologue;
                prologue.SetBool(true);
                FSetProgress({"m0_jbintro","is_complete"},prologue);
            }
            if (trace()) std::printf("mod port: %s prepared=%d\n",intro,int(primed));
        }
    }
    return arriving && trip.dock.record == g_disc.IworldFromName("v_ext");
}

// Skip guest worldReady on land and on a failed arrival queued back to sea.
inline bool ashore(const SW* world) {
    using namespace detail;
    return (trip.phase == Phase::Ashore || trip.phase == Phase::Returning)
        && world && world == g_psw && world->serial == trip.serial;
}

inline bool finish(SW* world) {
    using namespace detail;
    crew::arriveAtIsle=false;
    crew::loadMurrayAtPrologue = false;
    pendingReturn.reset();
    if (trip.phase == Phase::Idle) return true;
    if (!world || world != g_psw) return false;
    if (trip.phase == Phase::Returning) {
        if (!g_transition.fWorldDataLoaded || g_transition.iwrecCur != trip.sea
            || !sly3::StartModTestWorld(world)) {
            std::fprintf(stderr, "mod port: could not restart the sea trial\n");
            return false;
        }
        voyage::restoreAtSea();
        pendingReturn = trip.dock;
        returnSerial = world->serial;
        trip = {};
        if (trace()) std::printf("mod port: returned world=%d frame=%d\n", g_transition.iwrecCur, g_iframeMain);
        return true;
    }
    // Let native checkpoints, missions and interior exits keep their own
    // entry points. Recreate the ship when the original hub is revisited.
    trip.revisiting = trip.phase == Phase::Ashore;
    trip.serial = world->serial;
    trip.wheel.reset();
    trip.retryMoorAt = 0;
    trip.boarding = trip.nearWheel = trip.grounded = false;
    trip.ticks = 0;
    voyage::enteredHub();
    if (trip.nativeEntry) {
        // The native intro can take us to another world, e.g. c_intro.
        // Leave the scripted camera, job and player placement intact.
        trip.phase=Phase::Ashore;
        trip.nativeEntry=false;
        trip.revisiting=true;
        return true;
    }
    if (trip.revisiting) return true;
    if (trip.returningAfterFinale && g_transition.fWorldDataLoaded && g_transition.iwrecCur==trip.dock.record) {
        trip.phase=Phase::Ashore;
        trip.revisiting=true;
        trip.returningAfterFinale=false;
        report(world,"episode complete");
        return true;
    }
    if (!g_transition.fWorldDataLoaded || g_transition.iwrecCur != trip.dock.record || !place(world)) {
        std::fprintf(stderr, "mod port: no valid landing in world %d, returning to sea\n", trip.dock.record);
        return depart(world, "landing");
    }
    trip.phase = Phase::Ashore;
    if (trip.byCode) trip.revisiting=true; // Retry missing geometry without undoing a code.
    report(world, "ready");
    return true;
}

inline const Berth* berth(const SW* world) {
    using namespace detail;
    if (trip.phase!=Phase::Ashore || !ashore(world) || !g_transition.fWorldDataLoaded) return nullptr;
    if (g_transition.iwrecCur==trip.dock.record) return &trip.dock;
    for (size_t i=0;i<linked.size();++i)
        if (linked[i].record>0 && linked[i].record==g_transition.iwrecCur && harbours[i].record==trip.dock.record)
            return &linked[i];
    return nullptr;
}

// The moored vessel can finish loading after the hub. Only the shore can
// offer a recall while the actual wheel is missing.
inline bool bindWheel(SW* world, glm::vec3 wheelLocal) {
    using namespace detail;
    if (!berth(world) || !spatialApi::valid(spatialApi::point(wheelLocal))) return false;
    if (trace() && (!trip.wheel || glm::distance(*trip.wheel,wheelLocal) > 1.f))
        std::printf("mod port: wheel world=%d position=%.1f,%.1f,%.1f frame=%d\n",
                    g_transition.iwrecCur,wheelLocal.x,wheelLocal.y,wheelLocal.z,g_iframeMain);
    trip.wheel = wheelLocal;
    return true;
}

inline void unbindWheel(const SW* world) {
    if (berth(world)) detail::trip.wheel.reset();
}

inline std::optional<Berth> takeReturn(const SW* world) {
    using namespace detail;
    if (!pendingReturn || !world || world != g_psw || !sly3::FModTestWorld(world)
        || returnSerial != world->serial || g_transition.iwrecCur != g_disc.IworldFromName("p_at_sea")) return {};
    auto dock = pendingReturn;
    pendingReturn.reset();
    return dock;
}

namespace detail {
inline LO* wheelPlayer(SW* world,bool fromShore=false) {
    if (trip.boarding || g_tasks3.pjobCur || g_gametasks3.fQueued || g_transition.fPending ||
        g_transition.fWipeReq || !world || world->ploExitPending) return nullptr;
    if (voyage::active()) for (const auto& job:g_tasks3.ajob)
        if (job && job->nEnd && job->nEnd!=8) return nullptr;
    if (!trip.wheel && (!fromShore || (!voyage::active() && !(voyage::practice && harbourSerial)) ||
                        (!trip.retryMoorAt && trip.ticks<30))) return nullptr;
    const auto* local=berth(world);
    if (!local || !(g_grfjoyt & 2) || FMenuShown() || FTitleShown()
        || FDebugMenuOpen() || FShopShown() || FGadgetMenuShown() || FJobHelpShown()
        || !game_ui::available(world)) return nullptr;
    auto* player = PloPoCurrent(world);
    // A job or a safehouse visit can hand control to a different crew member.
    // Validate the live root, never a proxy, passenger or scripted vehicle.
    if (!player || !crew::available(player->oid) || player != crew::resolve(world, player->oid) || NPoEnabled(player) != 1
        || !player->fInWorld || player->fRemoved
        || !PpadctlOfSo3(player) || !FLoActive(player)) return nullptr;
    auto* actor = PactorFromLo(player);
    if (!actor || !actor->pxpFloor || actor->palo != player) return nullptr;
    if (g_jttrack.c>0 && g_jttrack.ae[0].dist<=250.f && g_jttrack.idShown>=0) return nullptr;
    // Same physical scale as AtTrialHelm, allowing for the static deck's
    // different floor and the height of the wheel's pivot.
    const glm::vec3 d = PosAloCenter(actor->palo) - (fromShore ? local->shoreLocal : *trip.wheel);
    const float range=fromShore ? 275.f : 200.f;
    return d.x*d.x+d.y*d.y <= range*range && std::abs(d.z) <= (fromShore?220.f:165.f) ? player : nullptr;
}

inline std::string sailLabel(bool board) {
    static constexpr const char* recall[] = {
        "Call ship", "Appeler le bateau", "Chiama la nave", "Schiff rufen", "Llamar al barco", "Schip oproepen",
        "Chamar o navio", "Tilkald skibet", "Kutsu laiva", "Tilkall skipet", "Kalla på skeppet", "船を呼ぶ"
    };
    static constexpr const char* boarding[] = {
        "Board ship", "Embarquer", "Sali a bordo", "An Bord gehen", "Embarcar", "Ga aan boord",
        "Embarcar", "Gå om bord", "Nouse laivaan", "Gå om bord", "Gå ombord", "のる"
    };
    static constexpr const char* labels[] = {
        "Set sail", "Prendre la mer", "Salpa", "Segel setzen", "Zarpar", "Vaar uit",
        "Zarpar", "Sæt sejl", "Lähde merelle", "Sett seil", "Sätt segel", "しゅっこう"
    };
    const auto* actions=!trip.wheel ? recall : board ? boarding : labels;
    return StrToGameText(actions[g_nLang >= LANG_English && g_nLang <= LANG_Japanese ? g_nLang : LANG_English]);
}
} // namespace detail

// After JoyBeginFrame and the guest input filter, before stock actions.
inline void input(SW* world) {
    using namespace detail;
    if (!berth(world)) return;
    auto* player = wheelPlayer(world);
    if (trace() && player && !trip.nearWheel) report(world, "at-wheel");
    trip.nearWheel = player != nullptr;
    if (!player) player=wheelPlayer(world,true);
    if (!player || !(g_joy.grfbtnPressed & BTN_Circle)) return;
    const uint32_t press = GrfbtnTakePressed(GrfbtnPs2FromLibpad(BTN_Circle));
    if (!press) return;
    if (!trip.wheel) {
        // Wake the normal mooring loader immediately. The next press boards
        // only after it has supplied a real hull, walk surfaces and wheel.
        trip.revisiting=true;
        trip.retryMoorAt=trip.ticks;
        if (trace()) report(world,"recall");
    } else if (trip.nearWheel) {
        if (!depart(world, "wheel")) return;
    } else {
        trip.boarding=true;
        if (trace()) report(world,"boarding");
    }
    // Commit a crew change only on accepted input. The ramp and the next
    // sea trial both use this OID, never a pointer into the previous hub.
    trip.dock.skipper = player->oid;
    SetJoyPs2BtnHandled(&g_joyps2, press);
    g_joyps2.grfbtnPressed &= ~press;
    ForgetPadctlPresses(PpadctlOfSo3(player), press);
    g_joy.grfbtnPressed &= ~BTN_Circle;
}

namespace detail {
// Use the final boarding camera, including free look and aspect correction.
inline std::optional<glm::vec2> wheelPoint(CAMERA camera) {
    if (!trip.wheel || camera.sEyeShift3!=0.f) return {};
    const glm::vec3 hub=*trip.wheel+glm::vec3(trip.dock.forward*69.84f,74.f);
    const auto projection=ProjectionForDisplay(glm::radians(camera.fovY));
    camera.fovY=glm::degrees(projection.radFovY);
    const auto clip=camera.MatWorldToClip(projection.rAspect)*glm::vec4(hub,1.f);
    if (!(clip.w>camera.sNear) || !(g_display.uiScale.x>0.f && g_display.uiScale.y>0.f)) return {};
    const auto ndc=(glm::vec2(clip)/clip.w-g_display.uiOffset)/g_display.uiScale;
    const glm::vec2 p(320.f*(1.f+ndc.x),224.f*(1.f-ndc.y));
    if (!(p.x>=17 && p.x<=623 && p.y>=17 && p.y<=431)) return {};
    return p;
}

inline void wheelSpark(glm::vec2 p) {
    constexpr float z=16749000.f/16777216.f;
    const float t=std::abs(float(trip.ticks%72)/36.f-1.f);
    const float pulse=t*t*(3.f-2.f*t);
    const float h=8.f+7.f*pulse, w=h*.73f;
    auto star=[&](float x,float y,float a,glm::vec4 color,float depth) {
        const glm::vec2 l=p-glm::vec2(a,0),r=p+glm::vec2(a,0),u=p-glm::vec2(0,a),d=p+glm::vec2(0,a);
        const glm::vec2 tips[]={l,r,p-glm::vec2(0,y),r,l,p+glm::vec2(0,y),
                               u,d,p+glm::vec2(x,0),d,u,p-glm::vec2(x,0)};
        g_hud.FillScreenTris(tips,12,color,depth);
    };
    star(w+2,h+1,4,glm::vec4(255,176,52,80),z);
    star(w,h,2,glm::vec4(255,249,203,127),z+.00001f);
    const glm::vec2 q=p+glm::vec2(11,-9);
    const float r=3.f-1.6f*pulse;
    g_hud.FillScreenLine(q-glm::vec2(r,0),q+glm::vec2(r,0),1.5f,glm::vec4(255,223,126,126),z);
    g_hud.FillScreenLine(q-glm::vec2(0,r),q+glm::vec2(0,r),1.5f,glm::vec4(255,223,126,126),z);
}
} // namespace detail

inline void draw(SW* world, int width, int height, const CAMERA& camera) {
    auto* player = detail::wheelPlayer(world);
    const bool board=!player;
    if (board) player=detail::wheelPlayer(world,true);
    if (!player || width <= 0 || height <= 0) return;
    const auto* font = PfontHud();
    const auto* icons = PfontHudIcons();
    if (!font || !icons) return;
    const int key = sly2actions::Binding(PCA_Circle, false, player);
    const int pad = sly2actions::Binding(PCA_Circle, true, player);
    const PROMPTKEYGLYPH binding('O', key, pad);
    const bool bound = (PromptFamily() == cane::input::Family::Keyboard ? key : pad) >= 0;
    const std::string label = (bound ? "" : "[" + StrPort(PTX_KeyUnbound) + "] ") + detail::sailLabel(board);
    const std::string text = (bound ? "&2O&. " : "") + label;
    constexpr float size = 16.f, depth = 16750000.f;
    float dx = bound ? 30.f : 0.f;
    for (size_t i = 0, bytes = 1; i < label.size(); i += bytes)
        dx += font->DxFromCh(ChDecode(label,i,&bytes)) * size / 51.2f;
    const float scale = dx > 235.f ? 235.f/dx : 1.f;
    const float half = std::clamp(dx*scale*.5f + 22.f,72.f,145.f);
    g_hud.Begin();
    float top=351.f;
    if (!board && bound) if (auto point=detail::wheelPoint(camera)) {
        detail::wheelSpark(*point);
        if (std::abs(point->x-320.f)<half+17.f && point->y>=334.f && point->y<=397.f)
            top=284.f;
    }
    g_hud.FillScreenRect(320.f-half,top,320.f+half,top+29.f,glm::vec4(12,26,42,195),depth/16777216.f);
    g_hud.DrawTextBox(*font,icons,text,0,(top+6.f-224.f)*1.1f,size,scale,1,0,0,1,0,
                      glm::vec4(247,229,183,0),glm::vec4(1),glm::vec4(0),depth+100.f,false);
    g_hud.Flush(width,height);
}

inline void tick(SW* world) {
    using namespace detail;
    if (trip.phase != Phase::Ashore || !ashore(world) || g_transition.fPending) return;
    ++trip.ticks;
    if (!trip.grounded) {
        auto* player = PloPoCurrent(world);
        auto* actor = player ? PactorFromLo(player) : nullptr;
        if (actor && actor->pxpFloor) {
            trip.grounded = true;
            report(world, "grounded");
        } else if (trip.ticks == 120) report(world, "no-floor");
    }
    if (trip.ticks == 15 || trip.ticks % 120 == 0) report(world, "sample");
}
} // namespace slyforge::port
