#pragma once
#include "actor_binding_records.h"
#include "command_session.h"
#include "../activate.h"
#include "../detect.h"
#include "../guard.h"
#include "../po.h"
#include "../sw.h"
#include "../transition.h"
#include "../../platform/platform.h"
#include <cmath>

namespace slyforge::commands::actorBinding {
inline void Store::bind(const library::Package& pkg, int loadedRecord) {
    rules.clear();
    serial=0;
    record=-1;
    if (!g_psw || !g_disc.FConverted()) return;
    for (const auto& part : pkg.levelParts) {
        if (part.record!=loadedRecord || part.group==-1) continue;
        try {
            // Read only the original converted index, once per world.
            const auto path=cane::path(g_disc.Path())/part.index;
            const auto index=GuestJson(ReadGuestFile(path,library::levelFileLimit));
            rules=collectRules(pkg,library::enabled,part,index);
            record=loadedRecord;
            serial=g_psw->serial;
        } catch (...) {
            // Losing the optional binding must not invalidate unrelated code.
            rules.clear();
        }
        break;
    }
}

// Staged commands carry only values. Recheck both activation serials at
// commit, including when a native actor was removed and added in one frame.
struct Store::Action {
    Notice notice;
    uint64_t guardAdd{}, playerAdd{};
};

inline bool matchesSource(const SW& world, LO* actor, const Rule& rule) {
    if (!rule.sourceGroup)
        return actor->Cid()==rule.cid && actor->ichannel==rule.group && !actor->iclone;
    if (actor->ichannel<0 || size_t(actor->ichannel)>=world.awe.size()) return false;
    const auto& group=world.awe[actor->ichannel];
    if (group.x10!=rule.sourceGroup || group.cloLoaded<=0) return false;
    // LoadProxyFromBrx assigns oidInstance to the first LO of one row.
    for (size_t i=0;i<group.aplo.size();i+=size_t(group.cloLoaded))
        if (group.aplo[i]==actor) return true;
    return false;
}

inline Status Store::resolve(Session& session, Key key, Snapshot* snapshot, Action* action) {
    constexpr uint32_t read=WorldRead|EntityRead;
    if ((session.base&read)!=read || (action && (!(session.rights&AiWrite) || !(session.base&PlayerRead))))
        return Status::Denied;
    if (key.record<=0 || key.oid<=0 || (key.oidInstance!=-1 && key.oidInstance<=0)) return Status::Invalid;
    if (!serial) return Status::Denied;
    auto* world=g_psw;
    World current;
    if (auto s=session.host->world(session.who,current); s!=Status::Ok) return s;
    if (!world || world->serial!=serial || current.record!=record || key.record!=record ||
        g_transition.iwrecCur!=record || !g_transition.fWorldDataLoaded || g_transition.fPending)
        return Status::Stale;
    const auto it=rules.find(key.id());
    if (it==rules.end()) return Status::Denied;
    const Rule& rule=it->second;
    if ((key.oidInstance!=-1)!=(rule.sourceGroup!=0) || (action && !rule.added)) return Status::Denied;

    LO* actor=nullptr;
    for (auto* object : AploOfOid(world,key.id())) {
        if (!object->fInWorld || object->fRemoved) continue;
        if (actor) return Status::Conflict;
        actor=object;
    }
    if (!actor || actor->oid!=key.oid || actor->oidInstance!=key.oidInstance || !matchesSource(*world,actor,rule))
        return Status::Stale;
    auto* player=PloPoCurrent(world);
    if (actor==player || FCidDerivedFrom(actor->Cid(),sly3::CID_PLAYER)) return Status::Denied;
    if (!FCidDerivedFrom(actor->Cid(),sly3::CID_ALO) && !FCidDerivedFrom(actor->Cid(),sly3::CID_LOX))
        return Status::Unsupported;
    auto* guard=PguardFromLo(actor);
    const auto pos=PosAi(actor);
    if (!std::isfinite(pos.x) || !std::isfinite(pos.y) || !std::isfinite(pos.z)) return Status::NotReady;
    const bool active=FLoActive(actor);
    if (snapshot) {
        *snapshot={pos.x,pos.y,pos.z,-1,-1,active,guard!=nullptr,-1,-1};
        if (guard) {
            snapshot->hp=guard->n33C;
            snapshot->hpMax=guard->n338;
            auto* target=guard->plo38C;
            if (!target || !target->fInWorld) target=guard->ploTarget;
            if ((!target || !target->fInWorld) && guard->pdet)
                for (const auto& entry : guard->pdet->ae)
                    if (entry.st==1 && entry.plo && entry.plo->fInWorld) { target=entry.plo; break; }
            snapshot->alert=target && target->fInWorld;
            if (snapshot->alert) snapshot->targetOid=target->oid;
        }
        return Status::Ok;
    }

    if (!guard || guard->palo!=actor || !FLoGuard(actor)) return Status::Unsupported;
    if (!player || !player->fInWorld || !FCidDerivedFrom(player->Cid(),sly3::CID_PLAYER) ||
        !player->nAdd || !actor->nAdd || !active || guard->n33C<=0) return Status::NotReady;
    const bool commit=action->guardAdd!=0;
    if (commit && (actor->nAdd!=action->guardAdd || player->nAdd!=action->playerAdd)) return Status::Stale;
    auto* detector=guard->pdet;
    if (!detector || detector->ploOwner!=actor || !detector->plo || detector->fNever) return Status::NotReady;
    auto* entry=PdetentryFind(detector,player);
    if (!entry || KGuardRelation3(guard,player)<=0) return Status::Conflict;
    const float distance=glm::length(pos-PosAi(player));
    if (!(distance<=action->notice.radiusCm)) return Status::Conflict;
    if (commit) {
        // Use the existing native sight event, once. Never modify a shared
        // guard template or force the next AI state after the event.
        if (entry->st!=1) SetDetentryState(detector,entry,1);
    } else {
        action->guardAdd=actor->nAdd;
        action->playerAdd=player->nAdd;
    }
    return Status::Ok;
}

inline Status Store::query(Session& session,uint32_t op,const void* in,uint32_t n,void* out,uint32_t m) {
    if (op!=355) return Status::Unsupported;
    Key key;
    Snapshot result;
    if (!in || !out || n!=sizeof key || m!=sizeof result) return Status::Invalid;
    std::memcpy(&key,in,sizeof key);
    auto status=resolve(session,key,&result,nullptr);
    if (status==Status::Ok) std::memcpy(out,&result,sizeof result);
    return status;
}
inline Status Store::prepare(Session& session,uint32_t op,const void* in,uint32_t n,uint32_t m,std::vector<uint8_t>& bytes) {
    if (op!=340) return Status::Unsupported;
    Action action{};
    if (!in || n!=sizeof(Notice) || m!=sizeof(uint64_t)) return Status::Invalid;
    std::memcpy(&action.notice,in,sizeof(Notice));
    if (!(action.notice.radiusCm>=1 && action.notice.radiusCm<=5000)) return Status::Invalid;
    auto status=resolve(session,action.notice.key,nullptr,&action);
    if (status!=Status::Ok) return status;
    bytes.resize(sizeof action);
    std::memcpy(bytes.data(),&action,sizeof action);
    return Status::Ok;
}
inline Status Store::commit(Session& session,uint32_t op,const std::vector<uint8_t>& bytes,uint64_t) {
    if (op!=340 || bytes.size()!=sizeof(Action)) return Status::Invalid;
    Action action;
    std::memcpy(&action,bytes.data(),sizeof action);
    if (!action.guardAdd || !action.playerAdd) return Status::Stale;
    return resolve(session,action.notice.key,nullptr,&action);
}
}
