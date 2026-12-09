// The level's navigation graph (NavGraph.bfx_res) and the navigators' paths over it. See navgraph.h.
#include "navgraph.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>
#include <queue>

namespace cane::sly4 {
namespace {

uint32_t be32(const uint8_t* p) { return uint32_t(p[0]) << 24 | uint32_t(p[1]) << 16 | uint32_t(p[2]) << 8 | p[3]; }
float bef(const uint8_t* p) {
    const uint32_t u = be32(p);
    float f;
    std::memcpy(&f, &u, 4);
    return f;
}
float cross2(float ax, float az, float bx, float bz) { return ax * bz - az * bx; }

}  // namespace

bool NavGraph::Load(const std::vector<uint8_t>& d) {
    Clear();
    if (d.size() < 0x200 || be32(d.data()) != 0xffffffffu || be32(d.data() + 4) != 2) return false;
    m_radius = bef(d.data() + 0x4c), m_height = bef(d.data() + 0x50);
    // the polygons from 0x17c to the tree (a record without the ffffffff / 0 marker)
    std::vector<size_t> offsets;
    size_t o = 0x17c;
    while (o + 0x28 <= d.size()) {
        if (be32(d.data() + o + 0x10) != 0xffffffffu || be32(d.data() + o + 0x14) != 0) break;
        const uint32_t n = be32(d.data() + o + 0x18) & 0x7f;
        if (n < 3 || o + 0x28 + n * 0x18 > d.size()) break;
        offsets.push_back(o);
        o += 0x28 + n * 0x18 + 0x10;
    }
    if (offsets.empty()) return false;
    auto indexOf = [&](uint32_t rel) -> int {
        const size_t at = size_t(rel) + 0x40;
        const auto it = std::lower_bound(offsets.begin(), offsets.end(), at);
        return it != offsets.end() && *it == at ? int(it - offsets.begin()) : -1;
    };
    m_polys.resize(offsets.size());
    for (size_t i = 0; i < offsets.size(); ++i) {
        const uint8_t* p = d.data() + offsets[i];
        Poly& q = m_polys[i];
        q.c[0] = bef(p), q.c[1] = bef(p + 4), q.c[2] = bef(p + 8), q.r = bef(p + 12);
        const uint32_t n = be32(p + 0x18) & 0x7f;
        q.minX = q.minZ = std::numeric_limits<float>::max();
        q.maxX = q.maxZ = -std::numeric_limits<float>::max();
        for (uint32_t k = 0; k < n; ++k) {
            const uint8_t* v = p + 0x28 + k * 0x18;
            const uint32_t link = be32(v);
            q.v.push_back({bef(v + 4), bef(v + 8), bef(v + 12)});
            q.link.push_back(link ? indexOf(link) : -1);
            q.minX = std::min(q.minX, q.v.back()[0]), q.maxX = std::max(q.maxX, q.v.back()[0]);
            q.minZ = std::min(q.minZ, q.v.back()[2]), q.maxZ = std::max(q.maxZ, q.v.back()[2]);
        }
    }
    // the grid
    float maxX = -1e30f, maxZ = -1e30f;
    m_minX = m_minZ = 1e30f;
    for (const Poly& q : m_polys)
        m_minX = std::min(m_minX, q.minX), m_minZ = std::min(m_minZ, q.minZ), maxX = std::max(maxX, q.maxX), maxZ = std::max(maxZ, q.maxZ);
    m_nx = std::max(1, int((maxX - m_minX) / m_cell) + 1), m_nz = std::max(1, int((maxZ - m_minZ) / m_cell) + 1);
    m_grid.assign(size_t(m_nx) * size_t(m_nz), {});
    for (size_t i = 0; i < m_polys.size(); ++i) {
        const Poly& q = m_polys[i];
        const int x0 = int((q.minX - m_minX) / m_cell), x1 = int((q.maxX - m_minX) / m_cell);
        const int z0 = int((q.minZ - m_minZ) / m_cell), z1 = int((q.maxZ - m_minZ) / m_cell);
        for (int z = z0; z <= z1; ++z)
            for (int x = x0; x <= x1; ++x) m_grid[size_t(z) * size_t(m_nx) + size_t(x)].push_back(int(i));
    }
    return true;
}

// inside the convex polygon in x / z (either winding)
bool NavGraph::inside(const Poly& p, float x, float z) const {
    if (x < p.minX - 1e-3f || x > p.maxX + 1e-3f || z < p.minZ - 1e-3f || z > p.maxZ + 1e-3f) return false;
    int sign = 0;
    const size_t n = p.v.size();
    for (size_t i = 0; i < n; ++i) {
        const auto& a = p.v[i];
        const auto& b = p.v[(i + 1) % n];
        const float c = cross2(b[0] - a[0], b[2] - a[2], x - a[0], z - a[2]);
        if (std::fabs(c) < 1e-6f) continue;
        const int s = c > 0 ? 1 : -1;
        if (sign && s != sign) return false;
        sign = s;
    }
    return true;
}

// the polygon's plane (through its first three vertices) at x / z
float NavGraph::heightAt(const Poly& p, float x, float z) const {
    const auto &a = p.v[0], &b = p.v[1], &c = p.v[2];
    const float ux = b[0] - a[0], uy = b[1] - a[1], uz = b[2] - a[2], vx = c[0] - a[0], vy = c[1] - a[1], vz = c[2] - a[2];
    const float nx = uy * vz - uz * vy, ny = uz * vx - ux * vz, nz = ux * vy - uy * vx;
    if (std::fabs(ny) < 1e-6f) return p.c[1];
    return a[1] - (nx * (x - a[0]) + nz * (z - a[2])) / ny;
}

int NavGraph::Locate(const float p[3], float maxDy) const {
    if (m_polys.empty()) return -1;
    const int x = int((p[0] - m_minX) / m_cell), z = int((p[2] - m_minZ) / m_cell);
    if (x < 0 || z < 0 || x >= m_nx || z >= m_nz) return -1;
    int best = -1;
    float bestDy = maxDy;
    for (int i : m_grid[size_t(z) * size_t(m_nx) + size_t(x)]) {
        const Poly& q = m_polys[size_t(i)];
        if (!inside(q, p[0], p[2])) continue;
        const float dy = std::fabs(heightAt(q, p[0], p[2]) - p[1]);
        if (dy < bestDy) bestDy = dy, best = i;
    }
    return best;
}

bool NavGraph::Closest(const float p[3], float out[3], float maxDist, float maxDy) const {
    const int at = Locate(p, maxDy);
    if (at >= 0) {
        out[0] = p[0], out[2] = p[2], out[1] = heightAt(m_polys[size_t(at)], p[0], p[2]);
        return true;
    }
    float best = maxDist * maxDist;
    bool found = false;
    const int r = int(maxDist / m_cell) + 1, cx = int((p[0] - m_minX) / m_cell), cz = int((p[2] - m_minZ) / m_cell);
    for (int z = std::max(0, cz - r); z <= std::min(m_nz - 1, cz + r); ++z)
        for (int x = std::max(0, cx - r); x <= std::min(m_nx - 1, cx + r); ++x)
            for (int i : m_grid[size_t(z) * size_t(m_nx) + size_t(x)]) {
                const Poly& q = m_polys[size_t(i)];
                if (std::fabs(q.c[1] - p[1]) > maxDy + q.r) continue;
                const size_t n = q.v.size();
                for (size_t k = 0; k < n; ++k) {
                    const auto& a = q.v[k];
                    const auto& b = q.v[(k + 1) % n];
                    const float ex = b[0] - a[0], ez = b[2] - a[2], l2 = ex * ex + ez * ez;
                    float t = l2 > 0 ? ((p[0] - a[0]) * ex + (p[2] - a[2]) * ez) / l2 : 0;
                    t = std::clamp(t, 0.0f, 1.0f);
                    const float qx = a[0] + ex * t, qz = a[2] + ez * t, qy = a[1] + (b[1] - a[1]) * t;
                    if (std::fabs(qy - p[1]) > maxDy) continue;
                    const float d = (qx - p[0]) * (qx - p[0]) + (qz - p[2]) * (qz - p[2]);
                    if (d < best) best = d, out[0] = qx, out[1] = qy, out[2] = qz, found = true;
                }
            }
    return found;
}

bool NavGraph::Walkable(const float a[3], const float b[3]) const {
    int at = Locate(a);
    if (at < 0) return false;
    const float dx = b[0] - a[0], dz = b[2] - a[2];
    // walk the polygons the segment crosses (through the edge it leaves by)
    for (int guard = 0; guard < 256; ++guard) {
        const Poly& q = m_polys[size_t(at)];
        if (inside(q, b[0], b[2])) return std::fabs(heightAt(q, b[0], b[2]) - b[1]) < 2.5f;
        int next = -2;
        float bestT = -1;
        const size_t n = q.v.size();
        for (size_t k = 0; k < n; ++k) {
            const auto& p0 = q.v[k];
            const auto& p1 = q.v[(k + 1) % n];
            const float ex = p1[0] - p0[0], ez = p1[2] - p0[2];
            const float den = cross2(dx, dz, ex, ez);
            if (std::fabs(den) < 1e-9f) continue;
            const float t = cross2(p0[0] - a[0], p0[2] - a[2], ex, ez) / den;   // along a -> b
            const float u = cross2(p0[0] - a[0], p0[2] - a[2], dx, dz) / den;   // along the edge
            if (u < -1e-4f || u > 1 + 1e-4f || t <= 1e-5f) continue;
            if (t > bestT) bestT = t, next = q.link[k];
        }
        if (next < 0) return false;
        at = next;
    }
    return false;
}

bool NavGraph::AddJumpLink(const float a[3], const float b[3]) {
    float pa[3], pb[3];
    if (!Closest(a, pa, 1.5f, 4.0f) || !Closest(b, pb, 1.5f, 4.0f)) return false;
    const int ia = Locate(pa), ib = Locate(pb);
    if (ia < 0 || ib < 0 || ia == ib) return false;
    if (m_polyLinks.size() < m_polys.size()) m_polyLinks.resize(m_polys.size());
    for (int k = 0; k < 2; ++k) {
        Link l;
        l.from = k ? ib : ia, l.to = k ? ia : ib;
        std::copy(k ? pb : pa, (k ? pb : pa) + 3, l.a);
        std::copy(k ? pa : pb, (k ? pa : pb) + 3, l.b);
        m_polyLinks[size_t(l.from)].push_back(int(m_links.size()));
        m_links.push_back(l);
    }
    return true;
}

bool NavGraph::FindPath(const float from[3], const float to[3], std::vector<V3>* corners, std::vector<uint8_t>* jumps, bool withJumps) const {
    corners->clear();
    if (jumps) jumps->clear();
    float a[3], b[3];
    if (!Closest(from, a) || !Closest(to, b)) return false;
    const int start = Locate(a), goal = Locate(b);
    if (start < 0 || goal < 0) return false;
    if (start == goal) {
        corners->push_back({b[0], b[1], b[2]});
        if (jumps) jumps->push_back(0);
        return true;
    }
    // A* over the polygons (the cost: the distance between the shared edges' midpoints)
    struct Node {
        float g = std::numeric_limits<float>::max();
        int from = -1, edge = -1;
        float at[3]{};
        bool closed = false;
    };
    std::vector<Node> nodes(m_polys.size());
    using QE = std::pair<float, int>;
    std::priority_queue<QE, std::vector<QE>, std::greater<QE>> open;
    nodes[size_t(start)].g = 0;
    std::copy(a, a + 3, nodes[size_t(start)].at);
    auto h = [&](const float p[3]) { return std::sqrt((p[0] - b[0]) * (p[0] - b[0]) + (p[1] - b[1]) * (p[1] - b[1]) + (p[2] - b[2]) * (p[2] - b[2])); };
    open.push({h(a), start});
    bool found = false;
    while (!open.empty()) {
        const int cur = open.top().second;
        open.pop();
        Node& c = nodes[size_t(cur)];
        if (c.closed) continue;
        c.closed = true;
        if (cur == goal) {
            found = true;
            break;
        }
        const Poly& q = m_polys[size_t(cur)];
        const size_t n = q.v.size();
        for (size_t k = 0; k < n; ++k) {
            const int nb = q.link[k];
            if (nb < 0 || nodes[size_t(nb)].closed) continue;
            const auto& p0 = q.v[k];
            const auto& p1 = q.v[(k + 1) % n];
            float m[3]{(p0[0] + p1[0]) * 0.5f, (p0[1] + p1[1]) * 0.5f, (p0[2] + p1[2]) * 0.5f};
            if (nb == goal) std::copy(b, b + 3, m);
            const float g = c.g + std::sqrt((m[0] - c.at[0]) * (m[0] - c.at[0]) + (m[1] - c.at[1]) * (m[1] - c.at[1]) + (m[2] - c.at[2]) * (m[2] - c.at[2]));
            Node& t = nodes[size_t(nb)];
            if (g >= t.g) continue;
            t.g = g, t.from = cur, t.edge = int(k);
            std::copy(m, m + 3, t.at);
            open.push({g + h(m), nb});
        }
        // (the jump links out of this polygon: the walk to the take-off, the jump to the landing; edge -1 - link)
        if (withJumps && size_t(cur) < m_polyLinks.size())
            for (int li : m_polyLinks[size_t(cur)]) {
                const Link& l = m_links[size_t(li)];
                if (nodes[size_t(l.to)].closed) continue;
                auto d3 = [](const float* p, const float* q) { return std::sqrt((p[0] - q[0]) * (p[0] - q[0]) + (p[1] - q[1]) * (p[1] - q[1]) + (p[2] - q[2]) * (p[2] - q[2])); };
                const float g = c.g + d3(c.at, l.a) + d3(l.a, l.b);
                Node& t = nodes[size_t(l.to)];
                if (g >= t.g) continue;
                t.g = g, t.from = cur, t.edge = -1 - li;
                std::copy(l.b, l.b + 3, t.at);
                open.push({g + h(l.b), l.to});
            }
    }
    if (!found) return false;
    // the chain of polygons, cut at the jumps: each piece is funnelled from its start (the start, a landing) to its end
    // (a take-off, the goal)
    std::vector<int> chain;
    for (int cur = goal; cur >= 0; cur = nodes[size_t(cur)].from) chain.push_back(cur);
    std::reverse(chain.begin(), chain.end());
    float pieceFrom[3]{a[0], a[1], a[2]};
    std::vector<std::pair<V3, V3>> portals;
    for (size_t i = 1; i <= chain.size(); ++i) {
        const bool end = i == chain.size();
        const int edge = end ? 0 : nodes[size_t(chain[i])].edge;
        if (!end && edge >= 0) {
            const Poly& q = m_polys[size_t(chain[i - 1])];
            portals.push_back({q.v[size_t(edge)], q.v[(size_t(edge) + 1) % q.v.size()]});
            continue;
        }
        const Link* l = end ? nullptr : &m_links[size_t(-1 - edge)];
        funnel(portals, pieceFrom, l ? l->a : b, corners);
        portals.clear();
        if (jumps) jumps->resize(corners->size(), 0);
        if (l) {
            // (the take-off, flagged, then the landing)
            if (jumps) jumps->back() = 1;
            corners->push_back({l->b[0], l->b[1], l->b[2]});
            if (jumps) jumps->push_back(0);
            std::copy(l->b, l->b + 3, pieceFrom);
        }
    }
    return true;
}

// the funnel over the portals from a to b (the corners after a, ending at b)
void NavGraph::funnel(std::vector<std::pair<V3, V3>> portals, const float a[3], const float b[3], std::vector<V3>* corners) {
    // the portals (left / right as seen walking from start to goal), then the funnel
    // orient each portal: "left" is the one on the left of the walking direction (from the previous portal's middle)
    V3 prev{a[0], a[1], a[2]};
    for (auto& [l, r] : portals) {
        const float mx = (l[0] + r[0]) * 0.5f, mz = (l[2] + r[2]) * 0.5f;
        // (the funnel's convention: cross(left - from, right - from) < 0 in x / z)
        if (cross2(l[0] - prev[0], l[2] - prev[2], r[0] - prev[0], r[2] - prev[2]) > 0) std::swap(l, r);
        prev = {mx, (l[1] + r[1]) * 0.5f, mz};
    }
    portals.push_back({V3{b[0], b[1], b[2]}, V3{b[0], b[1], b[2]}});
    // the simple stupid funnel
    V3 apex{a[0], a[1], a[2]}, left = portals[0].first, right = portals[0].second;
    size_t apexI = 0, leftI = 0, rightI = 0;
    auto area = [](const V3& o, const V3& p, const V3& q) { return cross2(p[0] - o[0], p[2] - o[2], q[0] - o[0], q[2] - o[2]); };
    auto same = [](const V3& p, const V3& q) { return std::fabs(p[0] - q[0]) < 1e-4f && std::fabs(p[2] - q[2]) < 1e-4f; };
    const size_t before = corners->size();
    for (size_t i = 1; i < portals.size() && corners->size() < before + 512; ++i) {
        const V3& l = portals[i].first;
        const V3& r = portals[i].second;
        // the right side
        if (area(apex, right, r) >= 0) {
            if (same(apex, right) || area(apex, left, r) < 0) {
                right = r, rightI = i;
            } else {
                corners->push_back(left);
                apex = left, apexI = leftI;
                left = right = apex, leftI = rightI = apexI;
                i = apexI;
                continue;
            }
        }
        // the left side
        if (area(apex, left, l) <= 0) {
            if (same(apex, left) || area(apex, right, l) > 0) {
                left = l, leftI = i;
            } else {
                corners->push_back(right);
                apex = right, apexI = rightI;
                left = right = apex, leftI = rightI = apexI;
                i = apexI;
                continue;
            }
        }
    }
    if (corners->size() == before || !same(corners->back(), V3{b[0], b[1], b[2]})) corners->push_back({b[0], b[1], b[2]});
}

void NavPath::Steer(const NavGraph* g, const float pos[3], const float goal[3], float out[3]) {
    std::copy(goal, goal + 3, out);
    if (!g || g->Empty()) return;
    const float gd = (goal[0] - m_goal[0]) * (goal[0] - m_goal[0]) + (goal[2] - m_goal[2]) * (goal[2] - m_goal[2]);
    // replan when the goal moved (half a metre) or the navigator left the path
    if (!m_valid || gd > 0.25f || m_next >= m_corners.size()) {
        std::copy(goal, goal + 3, m_goal);
        m_valid = g->FindPath(pos, goal, &m_corners, &m_jumps);
        m_next = 0;
        if (!m_valid) return;
    }
    // past a corner (within the navigator's radius of it, or it is behind the next one's way): the next
    while (m_next + 1 < m_corners.size()) {
        if (m_next < m_jumps.size() && m_jumps[m_next]) break;   // (a take-off: TakeOff passes it)
        const V3& c = m_corners[m_next];
        const float dx = c[0] - pos[0], dz = c[2] - pos[2];
        if (dx * dx + dz * dz > 0.3f * 0.3f) break;
        ++m_next;
    }
    const V3& c = m_corners[m_next];
    out[0] = c[0], out[1] = c[1], out[2] = c[2];
}

bool NavPath::TakeOff(const float pos[3], float landing[3]) {
    if (!m_valid || m_next + 1 >= m_corners.size() || m_next >= m_jumps.size() || !m_jumps[m_next]) return false;
    const V3& c = m_corners[m_next];
    const float dx = c[0] - pos[0], dz = c[2] - pos[2];
    if (dx * dx + dz * dz > 0.3f * 0.3f) return false;
    ++m_next;
    const V3& l = m_corners[m_next];
    landing[0] = l[0], landing[1] = l[1], landing[2] = l[2];
    return true;
}

float NavPath::Remaining(const float pos[3]) const {
    if (!m_valid || m_next >= m_corners.size()) return std::hypot(m_goal[0] - pos[0], m_goal[2] - pos[2]);
    float d = std::hypot(m_corners[m_next][0] - pos[0], m_corners[m_next][2] - pos[2]);
    for (size_t i = m_next + 1; i < m_corners.size(); ++i)
        d += std::hypot(m_corners[i][0] - m_corners[i - 1][0], m_corners[i][2] - m_corners[i - 1][2]);
    return d;
}

}  // namespace cane::sly4
