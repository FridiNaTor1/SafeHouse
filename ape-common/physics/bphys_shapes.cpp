// Bentley's Hackpack physics: shapes (support mappings, polytopes, the mesh tree). Our own code (notes/PHYSICS.md).
#include <array>
#include <map>
#include <numeric>

#include "bphys.h"

namespace bphys {

Aabb CompoundShape::aabb(const Transform& xf, float tolerance) const {
    Aabb bounds;
    for (const Child& child : children)
        bounds.add(child.shape->aabb(xf * child.local, tolerance));
    return bounds;
}

Aabb ConvexShape::aabb(const Transform& xf, float tolerance) const {
    Aabb b;
    for (int i = 0; i < 3; ++i) {
        Vec3 ax{};
        ax[i] = 1;
        const Vec3 la = rotateInv(xf.r, ax);
        b.hi[i] = dot(xf.apply(support(la)), ax);
        b.lo[i] = dot(xf.apply(support(-la)), ax);
    }
    b.expand(radius + tolerance);
    return b;
}

void BoxShape::polytope(std::vector<Vec3>& v, std::vector<float>& p) const {
    v.clear(), p.clear();
    for (int i = 0; i < 8; ++i) v.push_back({(i & 1) ? half.x : -half.x, (i & 2) ? half.y : -half.y, (i & 4) ? half.z : -half.z});
    const float pl[6][4] = {{1, 0, 0, -half.x}, {-1, 0, 0, -half.x}, {0, 1, 0, -half.y}, {0, -1, 0, -half.y}, {0, 0, 1, -half.z}, {0, 0, -1, -half.z}};
    for (auto& q : pl) p.insert(p.end(), q, q + 4);
}

Vec3 CylinderShape::support(const Vec3& d) const {
    const Vec3 ax = b - a;
    const float l2 = len2(ax);
    const Vec3 end = dot(d, ax) >= 0 ? b : a;
    if (l2 <= 0) return end;
    const Vec3 dp = d - ax * (dot(d, ax) / l2);  // d without the axis part
    const float l = len(dp);
    // a direction along the axis leaves only rounding across it (~1e-8 of |d| in floats): the cap's centre, not
    // the rim in that noise's direction -- with 1e-12 an upright cylinder's world box along its axis came out a radius
    // off, inverted (lo > hi), and the broadphase never paired it (Sly 4's COL_BasketTrampolineA, upright in Arabia
    // TaxiShop / Village: the player fell through the basket)
    return l > 1e-5f * len(d) ? end + dp * (cylRadius / l) : end;
}

Vec3 ConvexVerticesShape::support(const Vec3& d) const {
    Vec3 best;
    float bd = -1e30f;
    for (const auto& v : verts) {
        const float x = dot(v, d);
        if (x > bd) bd = x, best = v;
    }
    return best;
}

void ConvexTransformShape::polytope(std::vector<Vec3>& v, std::vector<float>& p) const {
    child->polytope(v, p);
    for (auto& x : v) x = xf.apply(mul(x, scale));
    for (size_t i = 0; i + 4 <= p.size(); i += 4) {
        // plane n.x + d = 0 under x' = R (S x) + t: n' = R (n / S) normalised
        Vec3 n{p[i] / scale.x, p[i + 1] / scale.y, p[i + 2] / scale.z};
        const float l = len(n);
        n = rotate(xf.r, n / l);
        const float d = p[i + 3] / l - dot(n, xf.t);
        p[i] = n.x, p[i + 1] = n.y, p[i + 2] = n.z, p[i + 3] = d;
    }
}

void TriangleShape::polytope(std::vector<Vec3>& vv, std::vector<float>& p) const {
    vv.assign(v, v + 3);
    p.clear();
    const Vec3 n = normalized(cross(v[1] - v[0], v[2] - v[0]));
    p.insert(p.end(), {n.x, n.y, n.z, -dot(n, v[0])});
    p.insert(p.end(), {-n.x, -n.y, -n.z, dot(n, v[0])});
    for (int e = 0; e < 3; ++e) {
        const Vec3 a = v[e], b = v[(e + 1) % 3];
        const Vec3 en = normalized(cross(b - a, n));  // outward for a counter-clockwise triangle
        p.insert(p.end(), {en.x, en.y, en.z, -dot(en, a)});
    }
}

TriangleShape MeshShape::triangle(uint32_t i) const {
    return TriangleShape(verts[tris[i * 3]], verts[tris[i * 3 + 1]], verts[tris[i * 3 + 2]], radius);
}

Vec3 MeshShape::faceNormal(uint32_t t) const {
    const Vec3 a = verts[tris[t * 3]], b = verts[tris[t * 3 + 1]], c = verts[tris[t * 3 + 2]];
    return normalized(cross(b - a, c - a));
}

int MeshShape::weldCode(uint32_t t, int e) const {
    if (t < weldingInfo.size()) return (weldingInfo[t] >> (5 * e)) & 31;
    // no data: the same code from the neighbour (12 degree sectors around 15 = coplanar; + convex, - concave;
    // 30 = no neighbour)
    const int32_t nb = neighbour.empty() ? -1 : neighbour[t * 3 + uint32_t(e)];
    if (nb < 0) return 30;
    const Vec3 f = faceNormal(t), g = faceNormal(uint32_t(nb));
    Vec3 far;
    const Vec3 a = verts[tris[t * 3 + uint32_t(e)]], c = verts[tris[t * 3 + uint32_t(e + 1) % 3]];
    for (int k = 0; k < 3; ++k) {
        const Vec3 v = verts[tris[uint32_t(nb) * 3 + uint32_t(k)]];
        if (len2(v - a) > 1e-8f && len2(v - c) > 1e-8f) far = v;
    }
    float ang = std::acos(std::clamp(dot(f, g), -1.0f, 1.0f)) * 57.29578f;
    if (dot(far - a, f) > 0) ang = -ang;
    return std::clamp(int(std::lround(ang / 12.0f)) + 15, 0, 29);
}

Vec3 MeshShape::weldNormal(uint32_t t, const Vec3& q, const Vec3& n) const {
    const Vec3 f = faceNormal(t);
    if (dot(n, f) > 0.99999f) return n;
    const Vec3 v[3] = {verts[tris[t * 3]], verts[tris[t * 3 + 1]], verts[tris[t * 3 + 2]]};
    // the edges q lies on (two for a corner)
    bool onEdge[3];
    int edges = 0;
    for (int e = 0; e < 3; ++e) {
        const Vec3 a = v[e], b = v[(e + 1) % 3], ab = b - a;
        const float l2 = len2(ab);
        const float s = l2 > 0 ? std::clamp(dot(q - a, ab) / l2, 0.0f, 1.0f) : 0;
        onEdge[e] = len2(a + ab * s - q) < 1e-8f + 1e-10f * l2;
        edges += onEdge[e];
    }
    if (edges == 0) return f;  // interior: the face
    // Havok's anticlockwise welding with the data's weldingInfo (5 bits per edge: the dihedral angle to the
    // neighbour in 12 degree sectors, 15 = coplanar, above = convex, below = concave; 30 = open edge, measured
    // over all the game's meshes with `bentley-physics-tool welding`): an edge contact's normal may only turn from
    // the face normal towards the edge's outside by up to the neighbour's angle. Coplanar and concave edges give
    // the face normal (no internal-edge bumps), a convex ridge keeps normals inside its real angle.
    Vec3 out = n;
    for (int e = 0; e < 3; ++e) {
        if (!onEdge[e]) continue;
        const int code = weldCode(t, e);
        if (code >= 30) continue;  // open edge: no welding
        const float maxAng = std::max(0, code - 15) * (12.0f / 57.29578f);
        const Vec3 a = v[e], b = v[(e + 1) % 3];
        const Vec3 dir = normalized(b - a);
        Vec3 side = normalized(cross(dir, f));  // in the face plane, pointing away from the triangle
        if (dot(side, v[(e + 2) % 3] - a) > 0) side = side * -1.0f;
        const float x = dot(out, f), y = dot(out, side);
        const float ang = std::atan2(y, x);
        if (ang >= 0 && ang <= maxAng) continue;
        const float cl = std::clamp(ang, 0.0f, maxAng);
        out = normalized(f * std::cos(cl) + side * std::sin(cl));
    }
    return out;
}

void MeshShape::build() {
    const uint32_t n = uint32_t(triangleCount());
    // edge neighbours by vertex position (subparts do not share indices)
    neighbour.assign(size_t(n) * 3, -1);
    {
        std::map<std::array<int64_t, 6>, uint32_t> open;  // directed edge (b -> a) wanted -> triangle edge
        auto key = [&](const Vec3& p) {
            return std::array<int64_t, 3>{int64_t(std::llround(p.x * 1e4)), int64_t(std::llround(p.y * 1e4)), int64_t(std::llround(p.z * 1e4))};
        };
        for (uint32_t t = 0; t < n; ++t)
            for (uint32_t e = 0; e < 3; ++e) {
                const auto a = key(verts[tris[t * 3 + e]]), b = key(verts[tris[t * 3 + (e + 1) % 3]]);
                const std::array<int64_t, 6> fwd{a[0], a[1], a[2], b[0], b[1], b[2]}, rev{b[0], b[1], b[2], a[0], a[1], a[2]};
                if (auto it = open.find(rev); it != open.end()) {
                    neighbour[size_t(t) * 3 + e] = int32_t(it->second / 3);
                    neighbour[it->second] = int32_t(t);
                    open.erase(it);
                } else
                    open.emplace(fwd, t * 3 + e);
            }
    }
    order.resize(n);
    std::iota(order.begin(), order.end(), 0u);
    nodes.clear();
    if (triMaterial.size() < n) triMaterial.resize(n, 0xFFFF);
    std::vector<Vec3> centre(n);
    std::vector<Aabb> box(n);
    for (uint32_t i = 0; i < n; ++i) {
        for (int k = 0; k < 3; ++k) box[i].add(verts[tris[i * 3 + k]]);
        centre[i] = box[i].centre();
    }
    // top-down median split, leaves of up to 4 triangles
    std::function<int32_t(uint32_t, uint32_t)> make = [&](uint32_t first, uint32_t count) -> int32_t {
        Node nd;
        for (uint32_t i = first; i < first + count; ++i) nd.box.add(box[order[i]]);
        const int32_t idx = int32_t(nodes.size());
        nodes.push_back(nd);
        if (count <= 4) {
            nodes[size_t(idx)].first = first, nodes[size_t(idx)].count = count;
            return idx;
        }
        const Vec3 ext = nd.box.hi - nd.box.lo;
        const int axis = ext.x >= ext.y && ext.x >= ext.z ? 0 : ext.y >= ext.z ? 1 : 2;
        const uint32_t mid = first + count / 2;
        std::nth_element(order.begin() + first, order.begin() + mid, order.begin() + first + count,
                         [&](uint32_t a, uint32_t b) { return centre[a][axis] < centre[b][axis]; });
        const int32_t l = make(first, mid - first);
        const int32_t r = make(mid, first + count - mid);
        nodes[size_t(idx)].left = l, nodes[size_t(idx)].right = r;
        return idx;
    };
    if (n) make(0, n);
}

void MeshShape::query(const Aabb& q, const std::function<void(uint32_t)>& fn) const {
    if (nodes.empty()) return;
    int32_t stack[64];
    int sp = 0;
    stack[sp++] = 0;
    while (sp) {
        const Node& nd = nodes[size_t(stack[--sp])];
        if (!nd.box.overlaps(q)) continue;
        if (nd.left < 0) {
            for (uint32_t i = nd.first; i < nd.first + nd.count; ++i) {
                const uint32_t t = order[i];
                Aabb tb;
                for (int k = 0; k < 3; ++k) tb.add(verts[tris[t * 3 + size_t(k)]]);
                if (tb.overlaps(q)) fn(t);
            }
        } else if (sp < 62) {
            stack[sp++] = nd.right, stack[sp++] = nd.left;
        }
    }
}

Aabb MeshShape::aabb(const Transform& xf, float tolerance) const {
    Aabb b = nodes.empty() ? Aabb{} : transformAabb(nodes[0].box, xf);
    if (b.valid()) b.expand(radius + tolerance);
    return b;
}

Mat3 Body::invInertiaWorld() const {
    Mat3 o;
    const Mat3 r = fromQuat(xf.r);
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 3; ++j)
            o.m[i][j] = r.m[i][0] * invInertiaLocal.x * r.m[j][0] + r.m[i][1] * invInertiaLocal.y * r.m[j][1] + r.m[i][2] * invInertiaLocal.z * r.m[j][2];
    return o;
}

}  // namespace bphys
