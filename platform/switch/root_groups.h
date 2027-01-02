#pragma once

#include <algorithm>
#include <cstdint>
#include <vector>

namespace CaneXf
{
// Connected roots run in their original order, including backwards links
// that must see last step's matrices. Unrelated groups can be walked at once.
struct RootGroups
{
    std::vector<uint32_t> parent, next, heads;

    template<class Deps>
    void Build(const Deps& deps, uint32_t count)
    {
        parent.resize(count);
        next.resize(count);
        heads.clear();
        for (uint32_t i = 0; i < count; ++i) parent[i] = i;
        auto find = [&](uint32_t i) {
            while (i != parent[i])
            {
                parent[i] = parent[parent[i]];
                i = parent[i];
            }
            return i;
        };
        for (uint32_t i = 0; i < count; ++i)
            for (uint32_t j : deps[i].airoot)
            {
                const uint32_t a = find(i), b = find(j);
                parent[std::max(a, b)] = std::min(a, b);
            }

        // Reuse parent as the tail of each chain once all lookups are done.
        for (uint32_t i = 0; i < count; ++i) parent[i] = find(i);
        for (uint32_t i = 0; i < count; ++i)
        {
            next[i] = count;
            const uint32_t head = parent[i];
            if (i == head) heads.push_back(i);
            else next[parent[head]] = i;
            parent[head] = i;
        }
    }

    struct Step { XF* xf; const XF* ref; };
    std::vector<std::vector<Step>> plans;

    // Record the actual matrix writes, including the local copy that breaks
    // a cycle. Same-object forward references are evaluated recursively once.
    static void Record(ALO* owner, XF* xf, uint64_t gen, std::vector<Step>& steps)
    {
        if (xf->genWorld == 2 * gen + 1) return;
        if (xf->genWorld == 2 * gen)
        {
            steps.push_back({xf, nullptr});
            return;
        }
        xf->genWorld = 2 * gen;
        XF* ref = xf->pxfRef;
        if (ref && ref->palo == owner) Record(owner, ref, gen, steps);
        steps.push_back({xf, ref});
        xf->genWorld = 2 * gen + 1;
    }

    template<class NextGen, class IsAlo>
    static void Collect(ALO* owner, std::vector<Step>& steps, NextGen nextGen, IsAlo isAlo)
    {
        if (!owner->axf.empty())
        {
            const uint64_t gen = nextGen();
            for (const auto& xf : owner->axf) Record(owner, xf.get(), gen, steps);
        }
        for (LO* child : owner->aploChild)
            if (isAlo(child)) Collect(static_cast<ALO*>(child), steps, nextGen, isAlo);
    }

    template<class Pool, class NextGen, class IsAlo>
    void Update(Pool& pool, const std::vector<ALO*>& roots, bool rebuild, NextGen nextGen, IsAlo isAlo)
    {
        if (plans.size() < heads.size()) plans.resize(heads.size());
        pool.ForBlocks(heads.size(), 4, [&](size_t first, size_t limit) {
            for (size_t group = first; group < limit; ++group)
            {
                auto& steps = plans[group];
                if (rebuild)
                {
                    steps.clear();
                    for (uint32_t i = heads[group]; i < roots.size(); i = next[i])
                        Collect(roots[i], steps, nextGen, isAlo);
                }
                // Read the current local and reference matrices every frame.
                for (size_t i = 0; i < steps.size(); ++i)
                {
#if defined(__GNUC__) || defined(__clang__)
                    if (i + 6 < steps.size())
                    {
                        __builtin_prefetch(&steps[i + 6].xf->mat);
                        __builtin_prefetch(&steps[i + 6].xf->matWorld, 1);
                    }
#endif
                    const auto [xf, ref] = steps[i];
                    xf->matWorld = ref ? MulMat4(ref->matWorld, xf->mat) : xf->mat;
                }
            }
        });
    }
};
}
