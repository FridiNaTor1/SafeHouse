#pragma once
#include "actor_motion.h"
#include "spatial_api.h"
#include "ui_game.h"
#include "../menu.h"
#include "../shop.h"
#include "../step.h"

namespace slyforge::commands::actorMotion {
namespace geo = slyforge::spatialApi;

inline glm::vec3 vector(Position p) { return {p.x,p.y,p.z}; }

inline Status prepare(Host& host, Context who, unsigned op, const void* input, unsigned bytes,
                      unsigned output, Request& req) {
    if (bytes != sizeof req || output != sizeof(uint64_t)) return Status::Invalid;
    std::memcpy(&req,input,sizeof req);
    const auto v = vector(req.vector);
    if (!geo::valid(geo::point(v)) || !(std::abs(req.yaw) <= 6.283186f) ||
        ((op==60 || op==63) && req.yaw!=0.f)) return Status::Invalid;
    if (op==63 && !(glm::length(v) <= 900.f)) return Status::Invalid;
    // Teleport always targets the player at submission. It cannot transfer to
    // a different character between the WASM callback and the engine commit.
    if (op==62) {
        if (req.actor) return Status::Invalid;
        if (auto s=host.getPlayer(who,req.actor); s!=Status::Ok) return s;
    }
    EntityState state{};
    if (auto s=host.getEntityState(who,req.actor,state); s!=Status::Ok) return s;
    if (state.flags & EntityState::DrivenVehicle) return Status::Conflict;
    if (glm::distance(vector(state.position),v)>2000.f && (op==60 || op==61)) return Status::Invalid;
    return Status::Ok;
}

// Test the actor's body along the entire move. Ignore only the mover's own
// collision entry. For a teleport, test clearance at the landing site alone.
inline Status clearance(ALO* actor, glm::vec3 from, glm::vec3 to, bool teleport) {
    if (teleport || from==to) {
        return geo::entries(to,to,30.f,false,[&](const SOE& entry) {
            geo::Contact contact{};
            if (entry.palo!=actor && geo::contact(entry,to,30.f,contact)) return Status::Conflict;
            return Status::Ok;
        });
    }
    geo::Hit hit{};
    auto status=geo::sweepExcept({geo::point(from),geo::point(to),30.f},hit,actor);
    return status!=Status::Ok ? status : hit.hit ? Status::Conflict : Status::Ok;
}

inline Status commit(Host& host, Context who, const Request& req, unsigned op) {
    LO* player = g_psw ? PloPoCurrent(g_psw) : nullptr;
    if (!player || !player->fInWorld) return Status::Stale;
    if (auto s=host.checkActivation(who,req.actor,player->nAdd); s!=Status::Ok) return s;
    ACTOR* actor=PactorFromLo(player);
    if (!actor || player->paloParent || !(g_grfjoyt & 2) || !game_ui::available(g_psw) ||
        FTitleShown() || FMenuShown() || FShopShown() || FGadgetMenuShown() || FJobHelpShown() ||
        FDebugMenuOpen() || !actor->palo || !PxfObj(actor->palo) || !PxfPos(actor->palo) ||
        !PxfRot(actor->palo)) return Status::Conflict;
    ALO* body=actor->palo;
    auto target=vector(req.vector);
    if (op==63) {
        const auto v = VelAloPos(body) + target;
        if (!(glm::length(v)<=3000.f) || PxfPos(body)->kind!=1) return Status::Conflict;
        SetAloVelocityTo(body,v);
        return Status::Ok;
    }

    auto pose=PxfObj(body)->matWorld;
    const auto from=glm::vec3(pose[3]);
    if (op!=60) {
        const float c=std::cos(req.yaw), s=std::sin(req.yaw);
        pose=glm::mat4(glm::vec4(c,s,0,0),glm::vec4(-s,c,0,0),glm::vec4(0,0,1,0),glm::vec4(0,0,0,1));
    }
    const auto offset=glm::mat3(pose)*glm::vec3(actor->vecBase);
    if (op==62) {
        geo::Hit support{};
        auto origin=target+glm::vec3(0,0,60.f);
        auto s=geo::rayExcept({geo::point(origin),{0,0,-1},120.f},support,body);
        if (s!=Status::Ok) return s;
        if (!support.hit || support.normal.z<.75f) return Status::Conflict;
        target=geo::vec(support.position)-offset+glm::vec3(0,0,2.f);
        geo::Depth water{};
        if (auto d=geo::depth(geo::point(target),water); d!=Status::Ok) return d;
        if (water.submerged) return Status::Conflict;
    } else if (!(glm::distance(from,target)<=2000.f)) return Status::Conflict;
    if (!geo::valid(geo::point(target))) return Status::Invalid;
    for (float height : {-36.f,0.f,36.f}) {
        const glm::vec3 z{0,0,height};
        if (auto s=clearance(body,from+z,target+z,op==62); s!=Status::Ok) return s;
    }
    if (op==62) {
        pose[3]=glm::vec4(target+offset,1.f);
        TeleportAloMat(player,pose,nullptr);
    } else {
        if (op==61) SetStepRotation(actor,glm::mat3(pose));
        SetStepPos(actor,target);
        actor->safe.c=0;
        actor->pxpFloor=nullptr;
    }
    return Status::Ok;
}
}
