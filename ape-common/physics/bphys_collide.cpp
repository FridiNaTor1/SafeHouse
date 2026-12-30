// Bentley's Hackpack physics: narrowphase. Convex cores are compared with GJK (closest points of the cores, then the
// convex radii are subtracted, like Havok's GSK collision routines use the core and radius); overlapping cores fall back to a
// separating-axis search over the polytopes' faces. Manifolds keep up to 4 points. Our own code (notes/PHYSICS.md).
#include "bphys.h"

namespace bphys {
namespace {

struct SupportPt {
    Vec3 w, a, b;  // w = a - b
};
struct Gjk {
    const ConvexShape& A;
    const Transform& xa;
    const ConvexShape& B;
    const Transform& xb;
    SupportPt support(const Vec3& d) const {
        SupportPt s;
        s.a = xa.apply(A.support(rotateInv(xa.r, d)));
        s.b = xb.apply(B.support(rotateInv(xb.r, -d)));
        s.w = s.a - s.b;
        return s;
    }
};

// closest point of a simplex to the origin; reduces the simplex to the supporting feature and returns barycentric
// weights for it
Vec3 closestOnSimplex(SupportPt* s, int& n, float* lam) {
    if (n == 1) {
        lam[0] = 1;
        return s[0].w;
    }
    if (n == 2) {
        const Vec3 ab = s[1].w - s[0].w;
        const float t = -dot(s[0].w, ab), d = dot(ab, ab);
        if (t <= 0 || d <= 0) { n = 1, lam[0] = 1; return s[0].w; }
        if (t >= d) { s[0] = s[1], n = 1, lam[0] = 1; return s[0].w; }
        lam[1] = t / d, lam[0] = 1 - lam[1];
        return s[0].w + ab * lam[1];
    }
    if (n == 3) {  // Ericson, ClosestPtPointTriangle with p = origin
        const Vec3 a = s[0].w, b = s[1].w, c = s[2].w;
        const Vec3 ab = b - a, ac = c - a, ap = -a;
        const float d1 = dot(ab, ap), d2 = dot(ac, ap);
        if (d1 <= 0 && d2 <= 0) { n = 1, lam[0] = 1; return a; }
        const Vec3 bp = -b;
        const float d3 = dot(ab, bp), d4 = dot(ac, bp);
        if (d3 >= 0 && d4 <= d3) { s[0] = s[1], n = 1, lam[0] = 1; return b; }
        const float vc = d1 * d4 - d3 * d2;
        if (vc <= 0 && d1 >= 0 && d3 <= 0) {
            const float v = d1 / (d1 - d3);
            n = 2, lam[0] = 1 - v, lam[1] = v;
            return a + ab * v;
        }
        const Vec3 cp = -c;
        const float d5 = dot(ab, cp), d6 = dot(ac, cp);
        if (d6 >= 0 && d5 <= d6) { s[0] = s[2], n = 1, lam[0] = 1; return c; }
        const float vb = d5 * d2 - d1 * d6;
        if (vb <= 0 && d2 >= 0 && d6 <= 0) {
            const float w = d2 / (d2 - d6);
            s[1] = s[2], n = 2, lam[0] = 1 - w, lam[1] = w;
            return a + ac * w;
        }
        const float va = d3 * d6 - d5 * d4;
        if (va <= 0 && (d4 - d3) >= 0 && (d5 - d6) >= 0) {
            const float w = (d4 - d3) / ((d4 - d3) + (d5 - d6));
            s[0] = s[1], s[1] = s[2], n = 2, lam[0] = 1 - w, lam[1] = w;
            return b + (c - b) * w;
        }
        const float den = 1 / (va + vb + vc);
        const float v = vb * den, w = vc * den;
        lam[0] = 1 - v - w, lam[1] = v, lam[2] = w;
        return a + ab * v + ac * w;
    }
    // tetrahedron: the origin inside -> overlap; else the closest face
    const int faces[4][3] = {{0, 1, 2}, {0, 3, 1}, {0, 2, 3}, {1, 3, 2}};
    const int opp[4] = {3, 2, 1, 0};
    bool inside = true;
    float best = 1e30f;
    Vec3 bestP;
    SupportPt bs[3];
    int bn = 0;
    float bl[3];
    for (int f = 0; f < 4; ++f) {
        const Vec3 a = s[faces[f][0]].w, b = s[faces[f][1]].w, c = s[faces[f][2]].w, d = s[opp[f]].w;
        Vec3 nrm = cross(b - a, c - a);
        if (dot(nrm, d - a) > 0) nrm = -nrm;
        if (dot(nrm, -a) > 0) {  // origin outside this face
            inside = false;
            SupportPt t[3] = {s[faces[f][0]], s[faces[f][1]], s[faces[f][2]]};
            int tn = 3;
            float tl[3];
            const Vec3 p = closestOnSimplex(t, tn, tl);
            if (len2(p) < best) {
                best = len2(p), bestP = p, bn = tn;
                for (int k = 0; k < tn; ++k) bs[k] = t[k], bl[k] = tl[k];
            }
        }
    }
    if (inside) {
        n = 4;
        return {};
    }
    n = bn;
    for (int k = 0; k < bn; ++k) s[k] = bs[k], lam[k] = bl[k];
    return bestP;
}

struct GjkResult {
    bool overlap = false;
    float dist = 0;
    Vec3 pa, pb;  // closest points of the cores
};
GjkResult gjk(const ConvexShape& A, const Transform& xa, const ConvexShape& B, const Transform& xb) {
    Gjk g{A, xa, B, xb};
    SupportPt s[4];
    int n = 1;
    float lam[4] = {1, 0, 0, 0};
    Vec3 d = xa.apply(A.anyPoint()) - xb.apply(B.anyPoint());
    if (len2(d) < 1e-12f) d = {1, 0, 0};
    s[0] = g.support(-d);
    Vec3 v = s[0].w;
    GjkResult r;
    for (int it = 0; it < 64; ++it) {
        const float vv = len2(v);
        if (vv < 1e-12f) { r.overlap = true; break; }
        const SupportPt p = g.support(-v);
        // no progress: v is the closest point
        if (vv - dot(v, p.w) <= 1e-6f * vv + 1e-9f) break;
        bool dup = false;
        for (int k = 0; k < n; ++k)
            if (len2(s[k].w - p.w) < 1e-12f) dup = true;
        if (dup) break;
        s[n++] = p;
        v = closestOnSimplex(s, n, lam);
        if (n == 4) { r.overlap = true; break; }
    }
    if (r.overlap) return r;
    Vec3 pa, pb;
    for (int k = 0; k < n; ++k) pa += s[k].a * lam[k], pb += s[k].b * lam[k];
    r.pa = pa, r.pb = pb, r.dist = len(pa - pb);
    if (r.dist < 1e-6f) r.overlap = true;
    return r;
}

// penetrating cores: the face axis of least overlap (normal from B to A)
bool satPenetration(const ConvexShape& A, const Transform& xa, const ConvexShape& B, const Transform& xb, ContactPoint& out) {
    static thread_local std::vector<Vec3> va, vb;
    static thread_local std::vector<float> pa, pb;
    A.polytope(va, pa);
    B.polytope(vb, pb);
    Gjk g{A, xa, B, xb};
    float best = -1e30f;
    Vec3 bn;
    auto test = [&](Vec3 n) {  // n from B to A
        const SupportPt lowA = g.support(-n);  // lowest point of A along n, highest point of B along n
        const float sep = dot(lowA.a, n) - dot(lowA.b, n);
        if (sep > best) best = sep, bn = n;
    };
    for (size_t i = 0; i + 4 <= pb.size(); i += 4) test(rotate(xb.r, Vec3{pb[i], pb[i + 1], pb[i + 2]}));
    for (size_t i = 0; i + 4 <= pa.size(); i += 4) test(-rotate(xa.r, Vec3{pa[i], pa[i + 1], pa[i + 2]}));
    if (best <= -1e29f) {  // no polytope (spheres / capsules / cylinders with coincident cores): centre direction
        Vec3 n = xa.apply(A.anyPoint()) - xb.apply(B.anyPoint());
        test(len2(n) > 1e-12f ? normalized(n) : Vec3{0, 1, 0});
    }
    const SupportPt s = g.support(-bn);
    out.normal = bn;
    out.distance = best - A.radius - B.radius;
    out.position = s.a - bn * (best + A.radius);  // on B's surface (core face + radius)
    return true;
}

}  // namespace

namespace {
// edge directions of a core polytope in world space (boxes, triangles and their transformed forms)
void edgeDirs(const ConvexShape& s, const Transform& x, std::vector<Vec3>& out) {
    if (s.type == ShapeType::Box) {
        for (int i = 0; i < 3; ++i) {
            Vec3 e{};
            e[i] = 1;
            out.push_back(rotate(x.r, e));
        }
    } else if (s.type == ShapeType::Triangle) {
        const auto& t = static_cast<const TriangleShape&>(s);
        for (int i = 0; i < 3; ++i) out.push_back(rotate(x.r, normalized(t.v[(i + 1) % 3] - t.v[i])));
    } else if (s.type == ShapeType::ConvexTranslate || s.type == ShapeType::ConvexTransform) {
        const auto& c = static_cast<const ConvexTransformShape&>(s);
        if (c.scale == Vec3{1, 1, 1}) edgeDirs(*c.child, x * c.xf, out);
    }
}
// exact closest point of a point to a triangle (Ericson)
Vec3 closestOnTriangle(const Vec3& p, const Vec3& a, const Vec3& b, const Vec3& c) {
    const Vec3 ab = b - a, ac = c - a, ap = p - a;
    const float d1 = dot(ab, ap), d2 = dot(ac, ap);
    if (d1 <= 0 && d2 <= 0) return a;
    const Vec3 bp = p - b;
    const float d3 = dot(ab, bp), d4 = dot(ac, bp);
    if (d3 >= 0 && d4 <= d3) return b;
    const float vc = d1 * d4 - d3 * d2;
    if (vc <= 0 && d1 >= 0 && d3 <= 0) return a + ab * (d1 / (d1 - d3));
    const Vec3 cp = p - c;
    const float d5 = dot(ab, cp), d6 = dot(ac, cp);
    if (d6 >= 0 && d5 <= d6) return c;
    const float vb = d5 * d2 - d1 * d6;
    if (vb <= 0 && d2 >= 0 && d6 <= 0) return a + ac * (d2 / (d2 - d6));
    const float va = d3 * d6 - d5 * d4;
    if (va <= 0 && (d4 - d3) >= 0 && (d5 - d6) >= 0) return b + (c - b) * ((d4 - d3) / ((d4 - d3) + (d5 - d6)));
    const float den = 1 / (va + vb + vc);
    return a + ab * (vb * den) + ac * (vc * den);
}
// a sphere (point core at pw, world) against simple shapes, exactly; false if not handled here
bool pointExact(const Vec3& pw, float ra, const ConvexShape& b, const Transform& xb, ContactPoint& out) {
    const Vec3 p = xb.applyInv(pw);
    Vec3 q, n;
    float d;
    if (b.type == ShapeType::Sphere) {
        q = {};
    } else if (b.type == ShapeType::Box) {
        const Vec3 h = static_cast<const BoxShape&>(b).half;
        q = vmax(vmin(p, h), -h);
        if (q == p) {  // inside the core: the nearest face
            float best = 1e30f;
            int ax = 0;
            float sg = 1;
            for (int i = 0; i < 3; ++i) {
                const float dp = h[i] - p[i], dn = p[i] + h[i];
                if (dp < best) best = dp, ax = i, sg = 1;
                if (dn < best) best = dn, ax = i, sg = -1;
            }
            n = {};
            n[ax] = sg;
            out.normal = rotate(xb.r, n);
            out.distance = -best - ra - b.radius;
            Vec3 f = p;
            f[ax] = sg * h[ax];
            out.position = xb.apply(f + n * b.radius);
            return true;
        }
    } else if (b.type == ShapeType::Triangle) {
        const auto& t = static_cast<const TriangleShape&>(b);
        q = closestOnTriangle(p, t.v[0], t.v[1], t.v[2]);
        if (len2(p - q) < 1e-12f) {  // in the triangle's plane: its normal
            n = normalized(cross(t.v[1] - t.v[0], t.v[2] - t.v[0]));
            out.normal = rotate(xb.r, n), out.distance = -ra - b.radius, out.position = xb.apply(q + n * b.radius);
            return true;
        }
    } else
        return false;
    d = len(p - q);
    if (d < 1e-12f) {
        n = {0, 1, 0};
    } else
        n = (p - q) / d;
    out.normal = rotate(xb.r, n);
    out.distance = d - ra - b.radius;
    out.position = xb.apply(q + n * b.radius);
    return true;
}
}  // namespace

bool closestPoint(const ConvexShape& a, const Transform& xa, const ConvexShape& b, const Transform& xb, float tolerance, ContactPoint& out) {
    if (a.type == ShapeType::Sphere && pointExact(xa.t, a.radius, b, xb, out)) return out.distance <= tolerance;
    if (b.type == ShapeType::Sphere && a.type != ShapeType::Sphere && pointExact(xb.t, b.radius, a, xa, out)) {
        out.normal = -out.normal;  // from B to A; the point on B's (the sphere's) surface
        out.position = xb.t + out.normal * b.radius;
        return out.distance <= tolerance;
    }
    const GjkResult r = gjk(a, xa, b, xb);
    static thread_local std::vector<Vec3> va, vb;
    static thread_local std::vector<float> pa, pb;
    a.polytope(va, pa);
    b.polytope(vb, pb);
    if (pa.empty() && pb.empty()) {  // capsules / cylinders / spheres: GJK alone
        if (r.overlap) {
            satPenetration(a, xa, b, xb, out);
            return out.distance <= tolerance;
        }
        const Vec3 n = (r.pa - r.pb) / r.dist;
        out.distance = r.dist - a.radius - b.radius;
        if (out.distance > tolerance) return false;
        out.normal = n, out.position = r.pb + n * b.radius;
        return true;
    }
    // the best separating axis among GJK's direction, the faces and the edge pairs (the largest separation
    // is the distance for separated convex shapes, and the least penetration when they overlap)
    Gjk g{a, xa, b, xb};
    float best = -1e30f;
    Vec3 bn;
    auto test = [&](const Vec3& n) {
        const SupportPt lowA = g.support(-n);
        const float sep = dot(lowA.a, n) - dot(lowA.b, n);
        if (sep > best) best = sep, bn = n;
    };
    if (!r.overlap) {
        test((r.pa - r.pb) / r.dist);
        // (the axes below only raise `best`)
        if (best - a.radius - b.radius > tolerance) return false;
    }
    for (size_t i = 0; i + 4 <= pb.size(); i += 4) test(rotate(xb.r, Vec3{pb[i], pb[i + 1], pb[i + 2]}));
    for (size_t i = 0; i + 4 <= pa.size(); i += 4) test(-rotate(xa.r, Vec3{pa[i], pa[i + 1], pa[i + 2]}));
    static thread_local std::vector<Vec3> ea, eb;
    ea.clear(), eb.clear();
    edgeDirs(a, xa, ea);
    edgeDirs(b, xb, eb);
    const Vec3 ca = xa.apply(a.anyPoint()), cb = xb.apply(b.anyPoint());
    for (const auto& e1 : ea)
        for (const auto& e2 : eb) {
            Vec3 n = cross(e1, e2);
            if (len2(n) < 1e-6f) continue;
            n = normalized(n);
            if (dot(n, ca - cb) < 0) n = -n;
            test(n);
        }
    if (best <= -1e29f) return false;
    out.distance = best - a.radius - b.radius;
    if (out.distance > tolerance) return false;
    const SupportPt s = g.support(-bn);
    out.normal = bn;
    out.position = s.a - bn * (best - b.radius);
    return true;
}

namespace {
float polytopeDistance(const std::vector<float>& planes, const Vec3& p, Vec3* normal) {
    float best = -1e30f;
    for (size_t i = 0; i + 4 <= planes.size(); i += 4) {
        const float d = planes[i] * p.x + planes[i + 1] * p.y + planes[i + 2] * p.z + planes[i + 3];
        if (d > best) {
            best = d;
            if (normal) *normal = {planes[i], planes[i + 1], planes[i + 2]};
        }
    }
    return best;
}
}  // namespace

void convexManifold(const ConvexShape& a, const Transform& xa, const ConvexShape& b, const Transform& xb, float tolerance,
                    std::vector<ContactPoint>& out) {
    out.clear();
    ContactPoint cp;
    if (!closestPoint(a, xa, b, xb, tolerance, cp)) return;
    out.push_back(cp);
    if (a.type == ShapeType::Capsule) {
        // a capsule lying along a face or against a wall touches along a line: the end spheres' points too (one
        // point at one end would turn the impulses into spin; the System Cracker ship, a capsule that never turns,
        // then sinks into the arena's walls)
        const auto& cap = static_cast<const CapsuleShape&>(a);
        for (const Vec3& e : {cap.a, cap.b}) {
            const SphereShape end(cap.radius);
            ContactPoint c;
            if (!closestPoint(end, Transform{xa.r, xa.apply(e)}, b, xb, tolerance, c) || dot(c.normal, cp.normal) < 0.7f) continue;
            bool dup = false;
            for (const auto& o : out) dup |= len2(o.position - c.position) < 1e-4f;
            if (!dup) out.push_back(c);
        }
        return;
    }
    static thread_local std::vector<Vec3> va, vb;
    static thread_local std::vector<float> pa, pb;
    a.polytope(va, pa);
    b.polytope(vb, pb);
    if (va.empty() || vb.empty()) return;  // spheres / capsules / cylinders: one point
    const Vec3 n = cp.normal;
    // A's vertices against B's faces, and B's vertices against A's faces, with the manifold normal
    static thread_local std::vector<ContactPoint> cand;
    cand.clear();
    for (const auto& v : va) {
        const Vec3 w = xa.apply(v);
        Vec3 fn;
        const float d = polytopeDistance(pb, xb.applyInv(w), &fn);
        if (d - a.radius - b.radius > tolerance || dot(rotate(xb.r, fn), n) < 0.7f) continue;
        ContactPoint c;
        c.normal = n, c.distance = d - a.radius - b.radius;
        c.position = w - n * (d - b.radius);  // on B's surface below the vertex
        cand.push_back(c);
    }
    for (const auto& v : vb) {
        const Vec3 w = xb.apply(v);
        Vec3 fn;
        const float d = polytopeDistance(pa, xa.applyInv(w), &fn);
        if (d - a.radius - b.radius > tolerance || dot(rotate(xa.r, fn), -n) < 0.7f) continue;
        ContactPoint c;
        c.normal = n, c.distance = d - a.radius - b.radius, c.position = w + n * b.radius;
        cand.push_back(c);
    }
    // reduce: the deepest first, then the farthest from the chosen ones, up to 4 points
    for (int k = 0; k < 3 && !cand.empty(); ++k) {
        size_t bi = 0;
        float bs = -1;
        for (size_t i = 0; i < cand.size(); ++i) {
            float md = 1e30f;
            for (const auto& o : out) md = std::min(md, len2(cand[i].position - o.position));
            if (md > bs) bs = md, bi = i;
        }
        if (bs < 1e-4f) break;
        out.push_back(cand[bi]);
        cand.erase(cand.begin() + long(bi));
    }
}

bool linearCastConvex(const ConvexShape& a, const Transform& from, const Vec3& delta, const ConvexShape& b, const Transform& xb,
                      float tolerance, float& fraction, ContactPoint& cp) {
    float t = 0;
    Transform x = from;
    for (int it = 0; it < 40; ++it) {
        x.t = from.t + delta * t;
        ContactPoint c;
        if (!closestPoint(a, x, b, xb, 1e30f, c)) return false;
        if (c.distance <= tolerance + 1e-5f) {
            if (it == 0 && c.distance < 0 && dot(delta, c.normal) >= 0) return false;  // starting inside, leaving
            fraction = t, cp = c;
            return true;
        }
        const float closing = -dot(delta, c.normal);
        if (closing <= 1e-12f) return false;
        const float target = tolerance < 0 ? tolerance : tolerance * 0.5f;
        t += (c.distance - target) / closing;
        if (t > 1) return false;
    }
    return false;
}

bool rayShape(const Shape& s, const Vec3& from, const Vec3& to, float& fraction, Vec3& normal, uint32_t& key) {
    const Vec3 d = to - from;
    switch (s.type) {
        case ShapeType::Sphere: {
            const float r = s.radius;
            const float a = dot(d, d), b = dot(from, d), c = dot(from, from) - r * r;
            if (c < 0 || a <= 0) return false;  // starting inside: no hit (Havok rays ignore start-inside)
            const float disc = b * b - a * c;
            if (disc < 0) return false;
            const float t = (-b - std::sqrt(disc)) / a;
            if (t < 0 || t > fraction) return false;
            fraction = t, normal = normalized(from + d * t), key = 0xFFFFFFFFu;
            return true;
        }
        case ShapeType::Box: {
            const BoxShape& bx = static_cast<const BoxShape&>(s);
            const Vec3 h = bx.half + Vec3{s.radius, s.radius, s.radius};
            float t0 = 0, t1 = fraction;
            int axis = -1;
            float sign = 0;
            for (int i = 0; i < 3; ++i) {
                if (std::fabs(d[i]) < 1e-12f) {
                    if (from[i] < -h[i] || from[i] > h[i]) return false;
                    continue;
                }
                float ta = (-h[i] - from[i]) / d[i], tb = (h[i] - from[i]) / d[i];
                float sg = -1;
                if (ta > tb) std::swap(ta, tb), sg = 1;
                if (ta > t0) t0 = ta, axis = i, sign = sg;
                t1 = std::min(t1, tb);
                if (t0 > t1) return false;
            }
            if (axis < 0) return false;  // starts inside
            fraction = t0, normal = {}, normal[axis] = sign, key = 0xFFFFFFFFu;
            return true;
        }
        case ShapeType::Triangle: {
            const TriangleShape& tr = static_cast<const TriangleShape&>(s);
            const Vec3 e1 = tr.v[1] - tr.v[0], e2 = tr.v[2] - tr.v[0];
            const Vec3 p = cross(d, e2);
            const float det = dot(e1, p);
            if (std::fabs(det) < 1e-12f) return false;
            const float inv = 1 / det;
            const Vec3 q = from - tr.v[0];
            const float u = dot(q, p) * inv;
            if (u < 0 || u > 1) return false;
            const Vec3 qq = cross(q, e1);
            const float v = dot(d, qq) * inv;
            if (v < 0 || u + v > 1) return false;
            const float t = dot(e2, qq) * inv;
            if (t < 0 || t > fraction) return false;
            Vec3 n = normalized(cross(e1, e2));
            if (dot(n, d) > 0) n = -n;  // two-sided
            fraction = t, normal = n;
            return true;
        }
        case ShapeType::Compound: {
            const auto& compound = static_cast<const CompoundShape&>(s);
            bool hit = false;
            for (uint32_t i = 0; i < compound.children.size(); ++i) {
                const auto& child = compound.children[i];
                Vec3 childNormal;
                uint32_t childKey;
                float childFraction = fraction;
                if (!rayShape(*child.shape, child.local.applyInv(from), child.local.applyInv(to),
                              childFraction, childNormal, childKey) || (hit && childFraction == fraction)) continue;
                fraction = childFraction;
                normal = rotate(child.local.r, childNormal);
                key = i;
                hit = true;
            }
            return hit;
        }
        case ShapeType::Mesh: {
            const MeshShape& m = static_cast<const MeshShape&>(s);
            Aabb q;
            q.add(from), q.add(to);
            bool hit = false;
            m.query(q, [&](uint32_t i) {
                const TriangleShape tr = m.triangle(i);
                uint32_t k;
                if (rayShape(tr, from, to, fraction, normal, k)) hit = true, key = i;
            });
            return hit;
        }
        case ShapeType::ConvexVertices: {
            const auto& cv = static_cast<const ConvexVerticesShape&>(s);
            float t0 = 0, t1 = fraction;
            Vec3 n0;
            bool entered = false;
            for (size_t i = 0; i + 4 <= cv.planes.size(); i += 4) {
                const Vec3 pn{cv.planes[i], cv.planes[i + 1], cv.planes[i + 2]};
                const float dist = dot(pn, from) + cv.planes[i + 3], dn = dot(pn, d);
                if (std::fabs(dn) < 1e-12f) {
                    if (dist > 0) return false;
                    continue;
                }
                const float t = -dist / dn;
                if (dn < 0) {
                    if (t > t0) t0 = t, n0 = pn, entered = true;
                } else
                    t1 = std::min(t1, t);
                if (t0 > t1) return false;
            }
            if (!entered) return false;
            fraction = t0, normal = n0, key = 0xFFFFFFFFu;
            return true;
        }
        case ShapeType::ConvexTranslate:
        case ShapeType::ConvexTransform: {
            const auto& ct = static_cast<const ConvexTransformShape&>(s);
            if (ct.scale == Vec3{1, 1, 1}) {
                Vec3 n;
                if (!rayShape(*ct.child, ct.xf.applyInv(from), ct.xf.applyInv(to), fraction, n, key)) return false;
                normal = rotate(ct.xf.r, n);
                return true;
            }
            [[fallthrough]];
        }
        default: {  // capsule / cylinder / scaled: cast a point
            const SphereShape pt(0);
            Transform x;
            x.t = from;
            ContactPoint cp;
            float f;
            if (!linearCastConvex(pt, x, d, static_cast<const ConvexShape&>(s), Transform{}, 0, f, cp) || f > fraction) return false;
            fraction = f, normal = cp.normal, key = 0xFFFFFFFFu;
            return true;
        }
    }
}

}  // namespace bphys
