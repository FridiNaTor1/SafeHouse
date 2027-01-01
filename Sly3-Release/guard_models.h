#pragma once
// Shared by the level editor and the debug menu's native patrol copies.
#include "activate.h"
#include "alo.h"
#include "sw.h"
#include "pcloader.h"
#include "glob.h"
#include "bone.h"
#include "xf.h"
#include "shd.h"
#include <algorithm>
#include <map>

namespace guard_models {
// PAL and USA use 7913 for the looping whack trail (stars and smoke),
// 8777 and 8792 for the knockout birds and stars.
// A placed proxy has the ID as an alias, a streaming one as its own OID.
inline bool dazeEffect(const LO* part)
{
    auto effect = [](OID oid) { return oid == 7913 || oid == 8777 || oid == 8792; };
    return effect(part->oid) || effect(part->oidInstance);
}

// Only on debug entry, while the actor is parked. Some donors leave the
// stars enabled until a mission script or an animation event removes them.
// RemoveLo moves a child to the end. Walk backwards to keep siblings stable.
inline void resetDebugDaze(SW* world, ALO* actor)
{
    for (size_t i = actor->aploChild.size(); i > 0; --i) {
        LO* child = actor->aploChild[i - 1];
        if (dazeEffect(child)) RemoveLo(world, child);
    }
}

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

// Match every skinned part by source identity. Cross-world models keep their
// bindings outside the active animation tables. Resolve even removed children
// when a skin uses them as bones, without binding to a different guard by OID.
inline bool bindCopy(SW* world, size_t first, ALO* actor, ALO* model, void (*prepare)(LO*))
{
    std::map<const LO*, LO*> copies{{model, actor}};
    size_t modelCount = 1;
    auto collect = [&](size_t start) {
        for (size_t i = start; i < world->aploAll.size(); ++i) {
            auto* p = world->aploAll[i].get();
            if (p && p->ploCloneOf && copies.emplace(p->ploCloneOf,p).second && dynamic_cast<ALO*>(p))
                ++modelCount;
        }
    };
    collect(first);
    // Missing bones can be children of another removed part. Walk back to a
    // copied ancestor and restore its missing subtree, never another root.
    auto ensureOwner = [&](auto&& self, ALO* owner, int depth) -> ALO* {
        if (!owner || depth > 32) return nullptr;
        if (auto match = copies.find(owner); match != copies.end())
            return dynamic_cast<ALO*>(match->second);
        auto* parent = self(self, owner->paloParent, depth + 1);
        if (!parent) return nullptr;
        // Cloning the parent may already have copied this part.
        if (auto match = copies.find(owner); match != copies.end())
            return dynamic_cast<ALO*>(match->second);
        const auto n = world->aploAll.size();
        if (modelCount >= 512) return nullptr;
        auto* copy = dynamic_cast<ALO*>(PloPcCloneIntoWorld(world,owner,true,parent,prepare));
        if (copy) collect(n);
        return copy;
    };
    for (size_t i = first; i < world->aploAll.size(); ++i) {
        auto* p = dynamic_cast<ALO*>(world->aploAll[i].get());
        if (!p || !p->ploCloneOf) continue;
        const auto* source = dynamic_cast<const ALO*>(p->ploCloneOf);
        if (!source) continue;
        const auto* orig = PaabindKept(source);
        if (!orig) orig = PaabindOfAlo(source);
        if (!orig) continue;
        auto bind = *orig;
        for (auto& group : bind) for (auto& bone : group) {
            auto* owner = bone.pxfBone ? bone.pxfBone->palo : nullptr;
            if (!owner) continue;
            auto* match = ensureOwner(ensureOwner, owner, 0);
            auto it = std::find_if(owner->axf.begin(),owner->axf.end(),
                [&](const auto& xf) { return xf.get() == bone.pxfBone; });
            if (!match || it == owner->axf.end() || match->axf.size() != owner->axf.size()) return false;
            bone.pxfBone = match->axf[size_t(it-owner->axf.begin())].get();
        }
        SetAloBoneBindings(p,bind);
    }
    // Named clips and attachments also resolve by identity. Wait until all
    // additional bone owners have joined the hierarchy before mapping them.
    for (const auto& [original, copy] : copies) {
        const auto* source = dynamic_cast<const ALO*>(original);
        auto* target = dynamic_cast<ALO*>(copy);
        if (!source || !target) continue;
        for (const auto& [slot, owner] : source->apart) {
            auto linked = copies.find(owner);
            if (linked == copies.end()) continue;
            auto part = std::find_if(target->apart.begin(), target->apart.end(),
                [&](const auto& pair) { return pair.first == slot; });
            if (part != target->apart.end()) part->second = linked->second;
            else target->apart.emplace_back(slot, linked->second);
        }
    }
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
