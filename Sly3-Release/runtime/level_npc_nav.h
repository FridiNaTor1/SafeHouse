#pragma once
#include "level_npc_plan.h"
#include "brx.h"
#include "game/sly3.h"
#include "nav.h"
#include "navlink.h"
#include "sw.h"

namespace level_npcs::detail {
inline glm::vec3 centre(Cell p) { return {(p.x - 32) * 200.f, (32 - p.y) * 200.f, 0.f}; }

// The test world keeps the local character assets but has none of Venice's
// streets. Give the engine's own path search and avoidance a replacement
// region. Connect only cardinal neighbours to keep diagonal islands separate.
inline bool makeNavigation(SW* world, const Plan& plan)
{
    auto* mesh = static_cast<LOXMESH*>(PloNew(S3CID(0x11), world, nullptr, 0x7fff1210, -1));
    if (!mesh) return false;
    constexpr int n = gridSize;
    std::array<int, n * n> triangle;
    triangle.fill(-1);
    std::vector<int> queue;
    auto edge = [&](int a, int b) {
        mesh->avtx[a].aivtx.push_back(b);
        mesh->avtx[b].aivtx.push_back(a);
    };
    for (int i = 0; i < n * n; ++i) {
        if (!plan.ground[i]) continue;
        const int x = i % n, y = i / n;
        const glm::vec3 c = centre({x, y});
        const int v = int(mesh->avtx.size());
        triangle[i] = int(mesh->atri.size());
        queue.push_back(i);
        // Keep the vertices inside land so corner turns clear a crate or edge.
        const float l = x && plan.ground[i-1] ? -100.f : -50.f;
        const float r = x+1<n && plan.ground[i+1] ? 100.f : 50.f;
        const float b = y+1<n && plan.ground[i+n] ? -100.f : -50.f;
        const float t = y && plan.ground[i-n] ? 100.f : 50.f;
        for (auto off : {glm::vec3(l, b, 0), glm::vec3(r, b, 0),
                         glm::vec3(r, t, 0), glm::vec3(l, t, 0)})
            mesh->avtx.push_back({c + off, {}});
        mesh->atri.push_back({v, v+1, v+2});
        mesh->atri.push_back({v, v+2, v+3});
        for (int k = 0; k < 4; ++k) edge(v+k, v+(k+1)%4);
        edge(v, v+2);
        if (x && plan.ground[i-1]) {
            const int left = triangle[i-1] * 2;
            edge(v, left+1);
            edge(v+3, left+2);
        }
        if (y && plan.ground[i-n]) {
            const int above = triangle[i-n] * 2;
            edge(v+2, above+1);
            edge(v+3, above);
        }
    }
    if (queue.empty()) return false;
    // Blocked leaves still need a valid nearest triangle for the engine's
    // projection queries. They never receive the walkable bit (0x4000).
    for (size_t j = 0; j < queue.size(); ++j) {
        const int i = queue[j];
        auto visit = [&](int next) {
            if (triangle[next] < 0) { triangle[next] = triangle[i]; queue.push_back(next); }
        };
        if (i % n > 0) visit(i-1);
        if (i % n < n-1) visit(i+1);
        if (i >= n) visit(i-n);
        if (i < n*(n-1)) visit(i+n);
    }
    // A balanced tree first finds the cell and then the side of its diagonal.
    auto split = [&](auto&& self, int l, int t, int r, int b) -> uint16_t {
        const uint16_t k = uint16_t(mesh->apt.size());
        if (r-l == 1 && b-t == 1) {
            const int i = t*n+l;
            if (!plan.ground[i]) return uint16_t(0x8000 | triangle[i]);
            const auto a = mesh->avtx[triangle[i]*2].pos;
            const auto d = mesh->avtx[triangle[i]*2+2].pos - a;
            const auto leaf = uint16_t(0xc000 | triangle[i]);
            mesh->apt.push_back({d.y,-d.x,d.y*a.x-d.x*a.y,uint16_t(leaf+1),leaf});
        } else {
            mesh->apt.emplace_back();
            const bool x = r-l >= b-t;
            const int mid = x ? (l+r)/2 : (t+b)/2;
            const auto a = self(self,l,t,x ? mid : r,x ? b : mid);
            const auto d = self(self,x ? mid : l,x ? t : mid,r,b);
            mesh->apt[k] = {x ? 1.f : 0.f,x ? 0.f : -1.f,(mid-32)*200.f-100.f,a,d};
        }
        return k;
    };
    split(split,0,0,n,n);
    // Select this one region in the disposable test world. ResetNav advances
    // the generation, so even the already spawned player gets new neighbours.
    DeleteSwNavLinks(world);
    ResetNav();
    world->acmesh.emplace_back(std::make_unique<CMESH>());
    world->ploMesh2CA = mesh;
    auto* region = PregionAt(centre(plan.actors.front().path.front()), false);
    return region && region->pmesh == mesh;
}
} // namespace level_npcs::detail
