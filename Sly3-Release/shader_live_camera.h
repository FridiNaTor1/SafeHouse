#pragma once

// Windows live authoring, called once after guest and test-world views.
#include "shader_live_options.h"
#include "shader_live_view.h"
#include "bone.h"
#include "game/cond3.h"
#include "game/guru3.h"
#include "mod_test_inventory.h"
#include "mod_vehicle_ragdoll.h"
#include "xf.h"
#include <cstdio>
#include <cstdlib>

namespace slyforge::live::view {

// Normal player-controlled movement only. The native camera owns special
// stances, boat, vehicle, turret, scripted animations and guest objects.
inline bool movingFreely(const ACTOR& a) {
    if (a.nSubDF4>=0 || a.dmg.fDeathSent || a.n4C8>=0 || a.ploPair3 || a.psoPair3) return false;
    if (const auto* s=dynamic_cast<const SLY*>(&a))
        return s->jts==jts::Stand || s->jts==jts::Walk || s->jts==jts::Run ||
               s->jts==jts::Sneak || s->jts==jts::Jump;
    if (const auto* b=dynamic_cast<const BENTLEY*>(&a))
        return b->state==BS3_Idle || b->state==BS3_Walk || b->state==BS3_Run || b->state==BS3_Jump;
    if (const auto* m=dynamic_cast<const MURRAY*>(&a))
        return m->state==0 || m->state==1 || m->state==2 || m->state==10;
    if (const auto* g=dynamic_cast<const sly3::GURU*>(&a))
        return g->state>=0 && g->state<=2 && !g->ploRide;
    return false;
}

inline const ACTOR* onFoot(SW* world) {
    if (!world || !g_transition.fWorldDataLoaded || g_transition.fPending ||
        g_transition.wipes!=WIPES_Idle || world->ploExitPending ||
        g_fMoviePlaying || FMoviesQueued() || FDialogPlaying(-1) || FCutsceneActive() ||
        FSkipCutFastForward() || FDanceActive() || FPhotoCapturePending() ||
        FAnimatedOverlayNeedsFrame() || !FAnimatedOverlayDrawNormal() ||
        split3::FActive() || (g_grfGame3 & 2) || FDebugFreezeCamera() || FDebugNoclipCamera() ||
        !(g_grfjoyt & 2) || !FPadHasPlayer3(world) || FPlayerSeatPaused3(0) ||
        FTitleShown() || FMenuShown() || FShopShown() || FGadgetMenuShown() || FJobHelpShown() ||
        (!FDebugMenuOpen() && FPcMenuMode()) || FNoticeShown3() ||
        ModLoader::uiModal() || sly3::FModVehicleMenuOpen() || sly3::FTestInventoryView() ||
        sly3::PloModVehicleDriver(world) || sly3::occupant::Player(world) ||
        currentTestObject(world)) return nullptr;
    LO* player=PloPoCurrent(world);
    if (!player || player->fRemoved || !player->fInWorld || player->paloParent ||
        NPoEnabled(player)!=1 || g_cm.ccpr<=0 || g_cm.acpr[0].pcplcy!=&g_cmpolicies.cpfollow ||
        g_cm.acpr[0].psoFocus!=player || NBinocMode3(player)>=0 ||
        PloPasswordGuard3(player) || PloMapHolder3()==player) return nullptr;
    // No implicit actor creation during a draw. PactorFromLo can create one.
    const auto* actor=dynamic_cast<const ACTOR*>(PstepFromLo(player));
    if (!actor || actor->palo!=player || !PxfObj(actor->palo) || !movingFreely(*actor) ||
        sly3::NModVehicleDriverDrawOverride(actor->palo)>=0) return nullptr;
    CMINSET3 inset;
    if (FGetCmInset3(&inset,0)) return nullptr;
    return actor;
}

inline glm::vec3 jointPosition(const ALO* body,const XF& joint,const SCENEGLOBSET& entry) {
    // Undo just the bind matrix, as the gadget draw path does. Do not copy
    // head rotation or roll into the native player-controlled view basis.
    if (const auto* binds=PaabindOfAlo(body)) {
        for (size_t i=0;i<binds->size() && i<entry.aamatBone.size();++i) {
            const auto& group=(*binds)[i];
            const auto& poses=entry.aamatBone[i];
            for (size_t j=0;j<group.size() && j<poses.size();++j)
                if (group[j].pxfBone==&joint && std::abs(glm::determinant(group[j].matBind))>1.e-5f)
                    return glm::vec3((poses[j]*glm::inverse(group[j].matBind))[3]);
        }
    }
    return glm::vec3(joint.matWorld[3]);
}

inline bool place(const ACTOR& actor,const SCENEGLOBSET& entry,CAMERA& camera) {
    const auto* body=actor.palo;
    const auto* look=actor.pctrlLook;
    const XF* joint=look && look->palo==body ? look->pxf : nullptr;
    // Same head marker and centimetre offset used by the vehicle fall rig.
    if (dynamic_cast<const SLY*>(&actor))
        for (const auto& xf:body->axf)
            if (xf && xf->tag==0x1e9f && xf->kind==13) { joint=xf.get(); break; }
    if (!joint) return false;
    const auto centre=glm::vec3(PxfObj(actor.palo)->matWorld[3]);
    const auto head=jointPosition(body,*joint,entry)+glm::vec3(0,0,7);
    if (!finitePoint(centre) || !finitePoint(head) || !(glm::distance(head,centre)<250.f)) return false;
    const auto projection=ProjectionForDisplay(glm::radians(camera.fovY));
    const auto margin=glm::vec3(8.f+4.f*(1.f+projection.rAspect)*std::tan(.5f*projection.radFovY));
    const auto solids=AsolidCm(glm::min(head,centre)-margin,glm::max(head,centre)+margin);
    if (solids.size()>=256) return false; // native collection may have been truncated
    const auto clear=[&](glm::vec3 from,glm::vec3 to) {
        float a{},b{};
        return FFindCmClearInterval(0.f,solids,from,to,&a,&b) && a==0.f && b==1.f;
    };
    return eye(camera,centre,head,projection.radFovY,projection.rAspect,clear);
}

inline void apply(SW* world,CAMERA& camera,const CAMERA& nativeCamera,const SCENE& scene,
                  const std::vector<ALO*>& owners,Visibility& visibility,size_t beforeGadget,
                  size_t afterGadget,bool reserved) {
    const int requested=cameraFov();
    const bool first=firstPerson();
    const auto* actor=!reserved && followView(camera,nativeCamera) ? onFoot(world) : nullptr;
    bool applied=false;
    if (actor) {
        const float scale=g_display.aspect==DISPASPECT_PS2_16_9 ? (512.f/394.24f)/(16.f/9.f) : 1.f;
        lens(camera,requested,scale);
        if (first) {
            const auto it=std::find(owners.begin(),owners.end(),actor->palo);
            const size_t index=size_t(it-owners.begin());
            if (it!=owners.end() && index<scene.aglobset.size() &&
                place(*actor,scene.aglobset[index],camera)) {
                const auto* sly=dynamic_cast<const SLY*>(actor);
                for (size_t i=0;i<owners.size() && i<scene.aglobset.size();++i) {
                    const auto* part=owners[i];
                    if (FLoInParentChain(part,actor->palo) ||
                        (sly && (FLoInParentChain(part,sly->plo19A0) || FLoInParentChain(part,sly->plo19A4) ||
                                 FLoInParentChain(part,sly->plo19A8)))) visibility.hide(i);
                }
                // Only additions made by the equipped gadget belong to the
                // actor. Leave later vehicle, sandbox and guest meshes alone.
                for (size_t i=beforeGadget;i<afterGadget;++i) visibility.hide(i);
                applied=true;
            }
        }
    }
    cameraState(actor!=nullptr,applied);
    if (static const bool trace=std::getenv("SLY3_STUDIO_VIEW_TRACE")!=nullptr; trace) {
        const auto actual=ProjectionForDisplay(glm::radians(camera.fovY));
        std::printf("studio-view: eligible=%d first=%d applied=%d oid=%d hidden=%zu fovy=%.3f near=%.2f eye=%.2f,%.2f,%.2f\n",
            int(actor!=nullptr),int(first),int(applied),actor ? actor->palo->oid : -1,visibility.count(),
            glm::degrees(actual.radFovY),camera.sNear,camera.pos.x,camera.pos.y,camera.pos.z);
    }
}
}
