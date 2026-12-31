#pragma once
// Shared by the level editor and the debug menu's native patrol copies.
#include "alo.h"
#include "pcloader.h"
#include "glob.h"
#include "bone.h"
#include "xf.h"
#include "shd.h"
#include <algorithm>
#include <map>

namespace guard_models {
// PloPcCloneIntoWorld skips children removed from the original mission.
// The Ecto head uses two bones on just such a child. Give each guard its
// own copy before moving it, preserving the original skin's bind matrices.
inline bool ownSkeleton(SW* world, ALO* actor, ALO* model, void (*beforeStart)(LO*) = nullptr)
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
            if (!child) child = dynamic_cast<ALO*>(PloPcCloneIntoWorld(world, owner, true, actor, beforeStart));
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

} // namespace guard_models
