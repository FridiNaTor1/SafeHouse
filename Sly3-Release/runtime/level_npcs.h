#pragma once
#include "level_npc_nav.h"
#include "activate.h"
#include "ai.h"
#include "aijobs.h"
#include "alo.h"
#include "brx.h"
#include "game/sly3.h"
#include "guard.h"
#include "mod_test_world.h"
#include "pcloader.h"
#include "glob.h"
#include "bone.h"
#include "xf.h"
#include "shd.h"
#include <algorithm>
#include <map>
#include "step.h"
#include "sw.h"
#include <cstdio>
#include <cstdlib>

namespace level_npcs {
namespace detail {
struct Instance {
    LO* actor = nullptr;
    int id = 0;
    // CMD::ppos8 holds a pointer, so never move, resize or discard this array
    // while a guard can refer to it, including during world teardown.
    std::array<glm::vec4, maxStops + 1> points{};
};
inline std::array<Instance, maxActors> instances;
inline const SW* activeWorld = nullptr;
inline uint32_t serial = 0;
inline unsigned frame = 0;
inline bool trace = false;

inline LO* source(SW* world, const std::string& kind)
{
    // The local PAL and USA copies name these groups identically but their
    // object numbers differ. Do not copy a boss or a mission-specific proxy.
    const char* name = kind == "guard" ? "FK$Xdoberman_guard" :
                       kind == "endo" ? "FK$Xendo_swarmer" : "FK$Xecto_swarmer";
    for (const auto& group : world->awe) {
        if (!group.x60 || group.cloLoaded != 1 || group.aplo.empty() || group.StrName() != name) continue;
        LO* object = group.aplo.front();
        if (object && !object->paloParent && PguardFromLo(object)) return object;
    }
    return nullptr;
}

// PloPcCloneIntoWorld skips children removed from the original mission.
// The Ecto head uses two bones on just such a child. Give each guard its
// own copy before moving it, preserving the original skin's bind matrices.
inline bool ownSkeleton(SW* world, ALO* actor, ALO* model)
{
    // Always use the unplaced template. A later clone may have resolved a
    // bone to an earlier guard whose world transform is no longer at rest.
    const auto* original = PaabindOfAlo(model);
    if (!original) return false;
    auto bindings = *original;
    std::map<ALO*,ALO*> copies{{model, actor}};
    for (auto& group : bindings) {
        for (auto& bone : group) {
            ALO* owner = bone.pxfBone ? bone.pxfBone->palo : nullptr;
            if (!owner) continue;
            if (owner != model && owner->paloParent != model) return false;
            auto& child = copies[owner];
            if (!child) child = dynamic_cast<ALO*>(PloPcCloneIntoWorld(world, owner, true, actor));
            if (!child || owner->axf.size() != child->axf.size()) return false;
            const auto part = std::find_if(owner->axf.begin(), owner->axf.end(),
                [&](const auto& xf) { return xf.get() == bone.pxfBone; });
            if (part == owner->axf.end()) return false;
            bone.pxfBone = child->axf[size_t(part - owner->axf.begin())].get();
        }
    }
    SetAloBoneBindings(actor, bindings);
    return true;
}

// Without the mission proxy, a swarmer can expose just its hat, pouch or
// shadow. Match the editor's choice of one textured body variant. Changes to
// the clone's group mask leave the local asset and other instances untouched.
inline bool showBody(ALO* actor)
{
    if (!actor->pglobset) return false;
    const auto& groups = actor->pglobset->aglob;
    auto mesh = [&](const GLOB& g) -> const GLOB& {
        return g.iglobTemplate >= 0 && g.iglobTemplate < int(groups.size()) ? groups[g.iglobTemplate] : g;
    };
    auto colour = [&](const GLOB& g) {
        const auto& m = mesh(g);
        return (g.rp & 31) == 4 && g.fDraw && g.sRadius > 0 && m.meshk == MESHK_Strips &&
               !m.fNoMesh && !m.aindex.empty();
    };
    const GLOB* main = nullptr;
    for (const auto& g : groups) {
        if (!colour(g)) continue;
        if (FAloGlobShown(actor, g.n0, !(g.grfGroup & 0x800)) && !g.abone.empty()) return true;
        if (!main || mesh(g).aindex.size() > mesh(*main).aindex.size()) main = &g;
    }
    if (!main) return false;
    std::map<const SHD*,size_t> skin;
    for (const auto& g : groups)
        if (g.n0 == main->n0 && colour(g))
            for (const auto& part : mesh(g).asubglob)
                if (part.pshd && part.pshd->shdk == 1 && !(part.pshd->grfshd & 1) && part.indexCount)
                    skin[part.pshd] += part.indexCount;
    const auto material = std::max_element(skin.begin(), skin.end(),
        [](const auto& a, const auto& b) { return a.second < b.second; });
    ShowAloGlobs(actor, main->n0, true);
    for (const auto& g : groups) {
        if (!colour(g) || material == skin.end()) continue;
        const auto& parts = mesh(g).asubglob;
        if (!parts.empty() && std::all_of(parts.begin(), parts.end(),
                [&](const auto& p) { return p.pshd == material->first; }))
            ShowAloGlobs(actor, g.n0, true);
    }
    return true;
}

inline bool spawn(SW* world, const Patrol& spec, size_t index)
{
    auto& instance = instances[index];
    auto* model = source(world, spec.kind);
    LO* actor = model ? PloPcCloneIntoWorld(world, model, false) : nullptr;
    auto* guard = actor ? PguardFromLo(actor) : nullptr;
    auto* step = actor ? PstepFromLo(actor) : nullptr;
    if (!guard || !step || !guard->pdet || spec.path.empty() || spec.path.size() > instance.points.size()) return false;
    for (size_t i = 0; i < spec.path.size(); ++i) {
        Cell p = spec.path[i];
        instance.points[i] = glm::vec4(centre(p), 1.f);
    }
    if (spec.kind == "ecto" && !ownSkeleton(world, guard->palo, static_cast<ALO*>(model))) return false;
    SetStepRotation(step, glm::mat3(1.f));
    SetStepPos(step, glm::vec3(instance.points[0]) - glm::vec3(step->vecBase) + glm::vec3(0, 0, 5));
    SetLoSt(world, actor, 1);
    AddLo(world, actor);
    CheckLoRootNow(world, actor);
    if (!actor->fInWorld || !FLoActive(actor)) return false;

    // A native JOBREACT owns the detector, combat, animations, locomotion and
    // return to patrol. Each clone has a private command list, even when two
    // actors use the very same local model. A stationary guard keeps its home.
    CMDLIST* list = nullptr;
    if (spec.path.size() > 1) {
        list = static_cast<CMDLIST*>(PloNew(S3CID(0x71), world, nullptr, 0x7fff1200 + int(index), -1));
        if (!list) return false;
        RemoveLo(world, list);
        PcmdAppend(list, 9, 1); // loop label
        auto moveTo = [&](size_t i) {
            auto* command = PcmdAppend(list, 7, -1);
            command->ppos8 = &instance.points[i];
            command->g14 = 30.f;
            command->n10 = -1;
            command->fDirect3 = 0; // route and avoid on the new level's own region
        };
        for (size_t i = 1; i < spec.path.size(); ++i) moveTo(i);
        for (size_t i = spec.path.size() - 1; i > 0; --i) moveTo(i - 1);
        PcmdAppend(list, 10, 1); // jump to label
    }
    // Home also belongs to this grid. The original navmesh can otherwise
    // send an idle guard looking for an unrelated Venice street.
    if (guard->pcmdHome) guard->pcmdHome->fDirect3 = 1;
    guard->pcmdlistPatrol = list;
    ResetGuard(actor, nullptr);
    if (spec.kind != "guard" && !showBody(guard->palo)) return false;
    if (!PjobFind(guard, 0x9C)) return false;
    instance.actor = actor;
    instance.id = spec.id;
    if (trace) std::printf("Level NPC born id=%d kind=%s oid=%d stops=%zu hp=%d\n",
                          spec.id, spec.kind.c_str(), actor->oid, spec.path.size() - 1, guard->n33C);
    return true;
}
} // namespace detail

inline void unload()
{
    // The world owns all actors and command lists. Drop references without
    // touching them so shutdown is safe even if the world was already freed.
    detail::activeWorld = nullptr;
    detail::frame = 0;
    for (auto& i : detail::instances) i.actor = nullptr;
}

inline bool start(const Plan& plan)
{
    if (!sly3::FModTestWorld(g_psw) || plan.actors.size() > maxActors) return false;
    if (detail::activeWorld == g_psw && detail::serial == g_psw->serial) return true;
    unload();
    if (!plan.actors.empty() && !detail::makeNavigation(g_psw, plan)) return false;
    detail::trace = std::getenv("SLY3_LEVEL_NPC_TRACE") != nullptr;
    for (size_t i = 0; i < plan.actors.size(); ++i) {
        if (!detail::spawn(g_psw, plan.actors[i], i)) {
            std::fprintf(stderr, "Unable to initialize level NPC %d (%s)\n",
                         plan.actors[i].id, plan.actors[i].kind.c_str());
            return false;
        }
    }
    detail::activeWorld = g_psw;
    detail::serial = g_psw->serial;
    return true;
}

// The existing AI update owns movement. Sample it only on request, never
// overwrite a live guard's transform or cancel its reactions each frame.
inline void tick(float)
{
    using namespace detail;
    if (!g_psw || activeWorld != g_psw || serial != g_psw->serial) return;
    const bool sample = trace && frame++ % 15 == 0;
    for (const auto& instance : instances) {
        auto* actor = instance.actor;
        if (!actor) continue;
        auto* guard = PguardFromLo(actor);
        if (!guard) continue;
        // The stock 100 cm arrival radius can consume both ends of a
        // one-cell (200 cm) route. Tighten only this guard's patrol follower.
        if (actor->fInWorld && guard->pcmdlistPatrol) {
            const auto* script = static_cast<JOBSCRIPT*>(PjobFind(guard, 0xA9));
            if (script && script->pcmdlist == guard->pcmdlistPatrol)
                if (auto* follower = static_cast<JOBFOLLOW*>(PjobFind(guard, 0xA7)))
                    follower->sArrive = 25.f;
        }
        if (!sample) continue;
        auto* job = static_cast<JOBREACT*>(PjobFind(guard, 0x9C));
        const auto pos = PosAi(actor);
        std::printf("Level NPC t=%u id=%d x=%.1f y=%.1f z=%.1f active=%d drawn=%d floor=%d ai=%d target=%d hp=%d\n",
            frame - 1, instance.id, pos.x, pos.y, pos.z, int(FLoActive(actor)),
            int(FAloDrawn(g_psw, guard->palo)), int(FGuardFloor(guard)), job ? job->msg.k : -1,
            job && job->msg.k == 4 && job->msg.plo ? job->msg.plo->oid : -1, guard->n33C);
    }
}
} // namespace level_npcs
