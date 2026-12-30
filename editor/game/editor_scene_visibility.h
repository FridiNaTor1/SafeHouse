#pragma once

// Sly 3's editor, shared with the standalone regression test. The loader
// stores the proxy ID on the first member only, and reuses child OIDs.
#include <cstdint>

namespace edimpl::sceneview
{
template<class Object>
std::uint64_t PlacementKey(const Object* object)
{
    const auto pair = [](int oid, int instance) {
        return (std::uint64_t(std::uint32_t(oid)) << 32) | std::uint32_t(instance);
    };
    const auto original = pair(object->oid, object->oidInstance);
    // Keep existing top-level keys, including plain level geometry. A member
    // of a placed group can have a namespace owner but no transform parent.
    if (!object->paloParent && (object->oidInstance >= 0 || !object->ploNs ||
        object->ploNs->oidInstance < 0)) return original;

    // A tile can itself contain two placements of the same planter. Both the
    // planter and the tile therefore belong in a child's persisted view key.
    // The top bit separates these paths from the game's non-negative OIDs.
    std::uint64_t path = 14695981039346656037ull;
    for (const Object* p = object; p; p = p->paloParent)
    {
        const int instance = p->oidInstance >= 0 || !p->ploNs ? p->oidInstance : p->ploNs->oidInstance;
        path = (path ^ std::uint32_t(p->oid)) * 1099511628211ull;
        path = (path ^ std::uint32_t(instance)) * 1099511628211ull;
    }
    return path | (std::uint64_t(1) << 63);
}

// An ancestor can be outside an isolation without being explicitly hidden.
// Evaluate isolation once for this path, after honouring every explicit veto.
template<class Object, class Hidden, class Isolated>
bool HiddenInView(const Object* object, bool isolating, Hidden hidden, Isolated isolated)
{
    bool included = !isolating;
    for (const Object* p = object; p; p = p->paloParent)
    {
        if (hidden(p)) return true;
        included = included || isolated(p);
        if (!p->paloParent && p->ploNs && p->ploNs != p && p->ploNs->oidInstance >= 0)
        {
            // The other roots of one group share its placement, not a parent.
            if (hidden(p->ploNs)) return true;
            included = included || isolated(p->ploNs);
        }
    }
    return !included;
}

template<class Entry>
bool WorldModel(const Entry& entry)
{
    return entry.pglobset && entry.fTransform && entry.irtgt < 0 && entry.gAlpha > 0.f;
}
} // namespace edimpl::sceneview
