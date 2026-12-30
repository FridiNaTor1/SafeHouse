#pragma once

// Included by scenesw.cpp after the engine's XF, ASEGA, scene and bone types.
// PlaceGlobsetFinish runs on the game thread after all placement workers join.
#include "modmotion_pose.h"
#include <unordered_map>

namespace sly3::motion {
inline unsigned draw(const Overlay& o, const ALO* actor, SCENEGLOBSET& scene,
                     const glm::mat4* display, const ASEGA* clock, float tick)
{
    const auto& rig = actor->axf;
    std::unordered_map<const XF*, int> index;
    index.reserve(rig.size());
    for (int i = 0; i < o.slots; ++i) index.emplace(rig[i].get(), i);
    const auto slot = [&](const XF* xf) {
        const auto it = index.find(xf);
        return it == index.end() ? -1 : it->second;
    };
    if (!compatibleSet(o, rig.size(), [&](int i) { return slot(rig[i]->pxfRef); })) return 0;
    struct Joint {
        Change change;
        glm::mat4 delta{1.f};
        bool moved = false;
    };
    std::vector<Joint> joints(rig.size());
    for (const auto& track : o.tracks) {
        const auto* joint = rig[track.slot].get();
        if (slot(joint->pxfRef) != track.parent) return 0;
        // A higher-priority live animation can take ownership of an individual joint.
        if (const auto* other = dynamic_cast<const CTRLASEG*>(joint->pctrlFirst);
            other && other->pasega != clock) continue;
        sample(track, tick, joints[track.slot].change);
    }
    for (int i = 0; i < o.slots; ++i) {
        auto& j = joints[i];
        const auto& xf = *rig[i];
        const auto parent = slot(xf.pxfRef);
        if (parent >= i) return 0;
        if (parent >= 0 && joints[parent].moved) {
            j.moved = true;
            j.delta = joints[parent].delta;
        }
        if (j.change.edited) {
            glm::mat4 d(1.f);
            if (!correction(xf.mat, xf.matWorld, j.change, d)) return 0;
            j.delta *= d;
            j.moved = true;
        }
    }
    const auto inverseDisplay = display ? glm::inverse(*display) : glm::mat4(1.f);
    float radius = scene.sBoundsRadius;
    for (auto& j : joints) {
        if (!j.moved) continue;
        if (display) j.delta = *display * j.delta * inverseDisplay;
        if (!valid(j.delta)) return 0;
        const glm::vec3 centre(j.delta * glm::vec4(scene.posBounds, 1.f));
        const auto stretch = std::max({glm::length(glm::vec3(j.delta[0])), glm::length(glm::vec3(j.delta[1])),
                                       glm::length(glm::vec3(j.delta[2]))});
        radius = std::max(radius, glm::distance(centre, scene.posBounds) + stretch * scene.sBoundsRadius);
    }
    // Stage edits. An invalid group or transform cannot leave half the pose applied.
    struct Write { glm::mat4* where; glm::mat4 value; };
    std::vector<Write> edits;
    const auto stage = [&](const XF* xf, glm::mat4& m) {
        const int i = slot(xf);
        if (i < 0 || !joints[i].moved) return true;
        auto& edit = edits.emplace_back(Write{&m, joints[i].delta * m});
        return valid(edit.value);
    };
    const auto* bindings = PaabindOfAlo(actor);
    const auto& groups = scene.pglobset->aglob;
    for (size_t i = 0; i < groups.size(); ++i) {
        auto& bones = scene.aamatBone[i];
        if (bones.empty()) {
            const XF* owner = scene.apxfOwner[i] ? scene.apxfOwner[i] : rig.front().get();
            if (!stage(owner, scene.amatGlob[i])) return 0;
            continue;
        }
        const auto& g = groups[i];
        const auto k = g.iglobTemplate >= 0 && g.abone.empty() ? size_t(g.iglobTemplate) : i;
        if (!bindings || k >= bindings->size() || (*bindings)[k].size() != bones.size()) return 0;
        for (size_t b = 0; b < bones.size(); ++b)
            if (!stage((*bindings)[k][b].pxfBone, bones[b])) return 0;
    }
    if (!edits.empty()) scene.sBoundsRadius = radius;
    for (const auto& e : edits) *e.where = e.value;
    return unsigned(edits.size());
}

inline void apply(uint32_t serial, int world, const ALO* actor, SCENEGLOBSET& scene, const glm::mat4* display)
{
    for (auto& o : active) {
        auto& b = o.binding;
        if (b.serial != serial || !b.segment || b.rejected || b.actor != static_cast<const LO*>(actor) ||
            o.target.world != world || o.target.oid != actor->oid || actor->ichannel != o.target.group ||
            int(actor->axf.size()) != o.slots) continue;
        const ASEGA* clock = nullptr;
        bool ambiguous = false;
        for (const auto& xf : actor->axf) {
            if (!xf) { ambiguous = true; break; }
            const auto* control = dynamic_cast<const CTRLASEG*>(xf->pctrlFirst);
            if (!control || control->palo != actor) continue;
            const auto* play = control->pasega;
            if (!play || play->fRetracted || !play->paseg || static_cast<const LO*>(play->paseg) != b.segment) continue;
            if (clock && clock != play) { ambiguous = true; break; }
            clock = play;
        }
        if (!clock || ambiguous || !std::isfinite(clock->t) || !std::isfinite(clock->paseg->asegd.tMax) ||
            std::abs(clock->paseg->asegd.tMax * 60.f - o.ticks) > .02f) continue;
        const auto tick = std::clamp(clock->t * 60.f, 0.f, float(o.ticks));
        if (!b.seen) { trace("playing", o, tick); b.seen = true; }
        const auto written = draw(o, actor, scene, display, clock, tick);
        if (written && !b.reported) { trace("applied", o, tick, written); b.reported = true; }
    }
}
} // namespace sly3::motion
