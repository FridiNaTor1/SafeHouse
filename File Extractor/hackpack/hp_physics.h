#pragma once
// Bentley's Hackpack: Havok physics data from hk::Doc objects (hkpPhysicsData -> systems -> rigid bodies, their
// shapes, materials and motions) as a readable summary and an OBJ of every collision shape in world space, for
// checking and as the reference for our own physics. Everything the game's files use (all 1,329 physics files):
// hkpRigidBody; hkpBoxShape, hkpSphereShape, hkpCylinderShape, hkpConvexVerticesShape, hkpConvexTranslateShape,
// hkpConvexTransformShape, hkpMoppBvTreeShape (+ hkpMoppCode) over hkpStorageExtendedMeshShape; hkpWorldCinfo;
// hkpConstraintCollisionFilter. No constraints, actions or phantoms occur.
#include "hp_anim.h"

namespace hp::hk {

inline const char* motionTypeName(int t) {
    static const char* n[] = {"invalid", "dynamic", "sphere inertia", "box inertia", "keyframed", "fixed", "thin box inertia", "character"};
    return t >= 0 && t < 8 ? n[t] : "?";
}
inline const char* qualityTypeName(int t) {
    static const char* n[] = {"fixed", "keyframed", "debris", "debris simple toi", "moving", "critical", "bullet", "user", "character", "keyframed reporting"};
    return t >= 0 && t < 10 ? n[t] : "?";
}

struct Mesh {
    std::vector<std::array<float, 3>> v;
    std::vector<std::array<uint32_t, 3>> tri;
    void add(const Mesh& m) {
        const uint32_t base = uint32_t(v.size());
        v.insert(v.end(), m.v.begin(), m.v.end());
        for (auto t : m.tri) tri.push_back({t[0] + base, t[1] + base, t[2] + base});
    }
};
struct Xf {  // rotation (quaternion) + translation + scale
    std::array<float, 4> r{0, 0, 0, 1};
    std::array<float, 3> t{0, 0, 0}, s{1, 1, 1};
    std::array<float, 3> apply(const std::array<float, 3>& p) const {
        const auto q = qrot(r, {p[0] * s[0], p[1] * s[1], p[2] * s[2]});
        return {q[0] + t[0], q[1] + t[1], q[2] + t[2]};
    }
    Xf then(const Xf& inner) const {  // this * inner
        Xf o;
        o.r = qmul(r, inner.r);
        o.t = apply(inner.t);
        o.s = {s[0] * inner.s[0], s[1] * inner.s[1], s[2] * inner.s[2]};
        return o;
    }
};
// hkTransform (4x4 column-major: rotation columns + translation) -> Xf
inline Xf fromTransform(const std::vector<float>& m) {
    Xf x;
    if (m.size() < 16) return x;
    // rotation matrix columns c0 = m[0..2], c1 = m[4..6], c2 = m[8..10]
    const float r00 = m[0], r10 = m[1], r20 = m[2], r01 = m[4], r11 = m[5], r21 = m[6], r02 = m[8], r12 = m[9], r22 = m[10];
    const float tr = r00 + r11 + r22;
    std::array<float, 4> q;
    if (tr > 0) {
        const float s = std::sqrt(tr + 1.0f) * 2;
        q = {(r21 - r12) / s, (r02 - r20) / s, (r10 - r01) / s, 0.25f * s};
    } else if (r00 > r11 && r00 > r22) {
        const float s = std::sqrt(1.0f + r00 - r11 - r22) * 2;
        q = {0.25f * s, (r01 + r10) / s, (r02 + r20) / s, (r21 - r12) / s};
    } else if (r11 > r22) {
        const float s = std::sqrt(1.0f + r11 - r00 - r22) * 2;
        q = {(r01 + r10) / s, 0.25f * s, (r12 + r21) / s, (r02 - r20) / s};
    } else {
        const float s = std::sqrt(1.0f + r22 - r00 - r11) * 2;
        q = {(r02 + r20) / s, (r12 + r21) / s, 0.25f * s, (r10 - r01) / s};
    }
    x.r = q;
    x.t = {m[12], m[13], m[14]};
    return x;
}

inline Mesh boxMesh(const std::array<float, 3>& h) {
    Mesh m;
    for (int i = 0; i < 8; ++i) m.v.push_back({(i & 1) ? h[0] : -h[0], (i & 2) ? h[1] : -h[1], (i & 4) ? h[2] : -h[2]});
    const uint32_t f[12][3] = {{0, 2, 1}, {1, 2, 3}, {4, 5, 6}, {5, 7, 6}, {0, 1, 4}, {1, 5, 4}, {2, 6, 3}, {3, 6, 7}, {0, 4, 2}, {2, 4, 6}, {1, 3, 5}, {3, 7, 5}};
    for (auto& t : f) m.tri.push_back({t[0], t[1], t[2]});
    return m;
}
inline Mesh sphereMesh(float r, std::array<float, 3> c = {0, 0, 0}) {
    Mesh m;
    const int S = 12, R = 8;
    for (int i = 0; i <= R; ++i)
        for (int j = 0; j < S; ++j) {
            const float th = 3.14159265f * float(i) / R, ph = 2 * 3.14159265f * float(j) / S;
            m.v.push_back({c[0] + r * std::sin(th) * std::cos(ph), c[1] + r * std::cos(th), c[2] + r * std::sin(th) * std::sin(ph)});
        }
    for (int i = 0; i < R; ++i)
        for (int j = 0; j < S; ++j) {
            const uint32_t a = uint32_t(i * S + j), b = uint32_t(i * S + (j + 1) % S), c2 = a + S, d = b + S;
            m.tri.push_back({a, c2, b}), m.tri.push_back({b, c2, d});
        }
    return m;
}
inline Mesh cylinderMesh(const std::array<float, 3>& a, const std::array<float, 3>& b, float r) {
    Mesh m;
    std::array<float, 3> ax{b[0] - a[0], b[1] - a[1], b[2] - a[2]};
    const float len = std::sqrt(ax[0] * ax[0] + ax[1] * ax[1] + ax[2] * ax[2]);
    if (len <= 0) return sphereMesh(r, a);
    for (auto& c : ax) c /= len;
    std::array<float, 3> u = std::fabs(ax[0]) < 0.9f ? std::array<float, 3>{1, 0, 0} : std::array<float, 3>{0, 1, 0};
    std::array<float, 3> p{ax[1] * u[2] - ax[2] * u[1], ax[2] * u[0] - ax[0] * u[2], ax[0] * u[1] - ax[1] * u[0]};
    const float pl = std::sqrt(p[0] * p[0] + p[1] * p[1] + p[2] * p[2]);
    for (auto& c : p) c /= pl;
    const std::array<float, 3> q{ax[1] * p[2] - ax[2] * p[1], ax[2] * p[0] - ax[0] * p[2], ax[0] * p[1] - ax[1] * p[0]};
    const int S = 16;
    for (int e = 0; e < 2; ++e)
        for (int j = 0; j < S; ++j) {
            const float ph = 2 * 3.14159265f * float(j) / S, cs = std::cos(ph) * r, sn = std::sin(ph) * r;
            const auto& o = e ? b : a;
            m.v.push_back({o[0] + p[0] * cs + q[0] * sn, o[1] + p[1] * cs + q[1] * sn, o[2] + p[2] * cs + q[2] * sn});
        }
    for (int j = 0; j < S; ++j) {
        const uint32_t a0 = uint32_t(j), a1 = uint32_t((j + 1) % S), b0 = a0 + S, b1 = a1 + S;
        m.tri.push_back({a0, b0, a1}), m.tri.push_back({a1, b0, b1});
        if (j >= 1 && j + 1 < S) m.tri.push_back({0, a0, a1}), m.tri.push_back({S, b1, b0});
    }
    return m;
}
// a convex hull of points (gift wrapping is overkill for a check view: the points' triangle fan from the
// plane equations would need the connectivity; we emit the points as tiny tetrahedra-free point cloud faces)
inline Mesh hullMesh(const std::vector<std::array<float, 3>>& pts, const std::vector<float>& planes) {
    Mesh m;
    // for each plane, the points on it, ordered around their centroid -> a polygon fan
    for (size_t p = 0; p + 4 <= planes.size(); p += 4) {
        const std::array<float, 3> n{planes[p], planes[p + 1], planes[p + 2]};
        const float d = planes[p + 3];
        std::vector<std::array<float, 3>> on;
        for (const auto& v : pts)
            if (std::fabs(n[0] * v[0] + n[1] * v[1] + n[2] * v[2] + d) < 1e-3f * (1 + std::fabs(d))) on.push_back(v);
        if (on.size() < 3) continue;
        std::array<float, 3> c{0, 0, 0};
        for (auto& v : on)
            for (int k = 0; k < 3; ++k) c[size_t(k)] += v[size_t(k)] / float(on.size());
        std::array<float, 3> u{on[0][0] - c[0], on[0][1] - c[1], on[0][2] - c[2]};
        const std::array<float, 3> w{n[1] * u[2] - n[2] * u[1], n[2] * u[0] - n[0] * u[2], n[0] * u[1] - n[1] * u[0]};
        std::sort(on.begin(), on.end(), [&](const auto& A, const auto& B) {
            auto ang = [&](const std::array<float, 3>& v) {
                const std::array<float, 3> e{v[0] - c[0], v[1] - c[1], v[2] - c[2]};
                return std::atan2(e[0] * w[0] + e[1] * w[1] + e[2] * w[2], e[0] * u[0] + e[1] * u[1] + e[2] * u[2]);
            };
            return ang(A) < ang(B);
        });
        const uint32_t base = uint32_t(m.v.size());
        m.v.insert(m.v.end(), on.begin(), on.end());
        for (uint32_t i = 1; i + 1 < on.size(); ++i) m.tri.push_back({base, base + i, base + i + 1});
    }
    return m;
}

struct PhysicsDump {
    const Doc& d;
    std::ostringstream text;
    Mesh world;
    size_t shapes = 0, triangles = 0;
    std::map<std::string, size_t> shapeKinds;

    static std::array<float, 3> v3(const Object& o, std::string_view n) {
        const auto* v = o.vec(n);
        return v && v->size() >= 3 ? std::array<float, 3>{(*v)[0], (*v)[1], (*v)[2]} : std::array<float, 3>{0, 0, 0};
    }
    static std::string f3(const std::array<float, 3>& a) { return "(" + fmtFloat(a[0]) + " " + fmtFloat(a[1]) + " " + fmtFloat(a[2]) + ")"; }
    static const Object* st(const Object& o, std::string_view n) {
        const Value* v = o.get(n);
        return v && v->k == Value::Struct ? v->st.get() : nullptr;
    }
    const Object* child(const Object& o, std::string_view container) {
        if (const Object* c = st(o, container)) return d.obj(c->get("childShape"));
        return nullptr;
    }
    void shape(const Object* s, const Xf& xf, int depth) {
        if (!s) return;
        ++shapes, ++shapeKinds[s->cls];
        const std::string ind(size_t(depth) * 2, ' ');
        text << ind << s->cls;
        const float radius = s->r("radius");
        Mesh m;
        if (s->cls == "hkpBoxShape") {
            const auto h = v3(*s, "halfExtents");
            text << " halfExtents " << f3(h) << " radius " << fmtFloat(radius) << "\n";
            m = boxMesh(h);
        } else if (s->cls == "hkpSphereShape") {
            text << " radius " << fmtFloat(radius) << "\n";
            m = sphereMesh(radius);
        } else if (s->cls == "hkpCylinderShape") {
            text << " A " << f3(v3(*s, "vertexA")) << " B " << f3(v3(*s, "vertexB")) << " cylRadius " << fmtFloat(s->r("cylRadius")) << " radius "
                 << fmtFloat(radius) << "\n";
            m = cylinderMesh(v3(*s, "vertexA"), v3(*s, "vertexB"), s->r("cylRadius"));
        } else if (s->cls == "hkpConvexVerticesShape") {
            std::vector<std::array<float, 3>> pts;
            if (const Value* rv = s->get("rotatedVertices"))  // hkFourTransposedPoints: x[4] y[4] z[4]
                for (const auto& e : rv->a)
                    if (e.st)
                        if (const auto* f = e.st->vec("vertices"); f && f->size() >= 12)
                            for (int k = 0; k < 4; ++k) pts.push_back({(*f)[size_t(k)], (*f)[size_t(4 + k)], (*f)[size_t(8 + k)]});
            pts.resize(std::min<size_t>(pts.size(), size_t(std::max<int64_t>(0, s->i("numVertices")))));
            const auto* planes = s->vec("planeEquations");
            text << " " << pts.size() << " vertices, " << (planes ? planes->size() / 4 : 0) << " planes, radius " << fmtFloat(radius) << ", aabb centre "
                 << f3(v3(*s, "aabbCenter")) << " half " << f3(v3(*s, "aabbHalfExtents")) << "\n";
            m = hullMesh(pts, planes ? *planes : std::vector<float>{});
        } else if (s->cls == "hkpConvexTranslateShape") {
            Xf t;
            t.t = v3(*s, "translation");
            text << " translation " << f3(t.t) << " radius " << fmtFloat(radius) << "\n";
            shape(child(*s, "childShape"), xf.then(t), depth + 1);
        } else if (s->cls == "hkpConvexTransformShape") {
            Xf t;
            if (const auto* q = s->vec("transform"); q && q->size() >= 12) t.t = {(*q)[0], (*q)[1], (*q)[2]}, t.r = {(*q)[4], (*q)[5], (*q)[6], (*q)[7]}, t.s = {(*q)[8], (*q)[9], (*q)[10]};
            text << " translation " << f3(t.t) << " rotation (" << fmtFloat(t.r[0]) << " " << fmtFloat(t.r[1]) << " " << fmtFloat(t.r[2]) << " "
                 << fmtFloat(t.r[3]) << ") scale " << f3(t.s) << "\n";
            shape(child(*s, "childShape"), xf.then(t), depth + 1);
        } else if (s->cls == "hkpMoppBvTreeShape") {
            const Object* code = d.obj(s->get("code"));
            text << " MOPP code " << (code && code->get("data") ? code->get("data")->size() : 0) << " bytes, offset "
                 << (code && st(*code, "info") ? f3(v3(*st(*code, "info"), "offset")) : std::string("?")) << ", build type "
                 << (code ? code->i("buildType") : -1) << "\n";
            shape(child(*s, "child"), xf, depth + 1);
        } else if (s->cls == "hkpStorageExtendedMeshShape") {
            const Value* subs = s->get("trianglesSubparts");
            const Value* stor = s->get("meshstorage");
            text << " " << (subs ? subs->size() : 0) << " triangle subparts, " << (s->get("shapesSubparts") ? s->get("shapesSubparts")->size() : 0)
                 << " shape subparts, welding " << s->i("weldingType") << ", triangle radius " << fmtFloat(s->r("triangleRadius")) << ", filter 0x"
                 << std::hex << s->i("defaultCollisionFilterInfo") << std::dec << "\n";
            for (size_t i = 0; subs && stor && i < subs->size() && i < stor->size(); ++i) {
                const Object* sp = subs->a[i].st.get();
                const Object* ms = d.obj(&stor->a[i]);
                if (!sp || !ms) continue;
                Xf t;
                if (const auto* q = sp->vec("transform"); q && q->size() >= 12) t.t = {(*q)[0], (*q)[1], (*q)[2]}, t.r = {(*q)[4], (*q)[5], (*q)[6], (*q)[7]}, t.s = {(*q)[8], (*q)[9], (*q)[10]};
                Mesh mm;
                if (const auto* vv = ms->vec("vertices"))
                    for (size_t k = 0; k + 4 <= vv->size(); k += 4) mm.v.push_back({(*vv)[k], (*vv)[k + 1], (*vv)[k + 2]});
                const int64_t n = sp->i("numTriangleShapes");
                const Value* idx = ms->get("indices16");
                int per = 3;
                if (!idx || idx->size() == 0) idx = ms->get("indices32");
                else per = std::max(3, int(sp->i("indexStriding")) / 2);
                if (idx == ms->get("indices32")) per = std::max(3, int(sp->i("indexStriding")) / 4);
                if (!idx || idx->size() == 0) idx = ms->get("indices8"), per = std::max(3, int(sp->i("indexStriding")));
                auto at = [&](size_t k) -> uint32_t {
                    if (idx->k == Value::Ints) return uint32_t(idx->ints[k]);
                    if (idx->k == Value::Bytes_) return idx->bytes[k];
                    return 0;
                };
                for (int64_t t3 = 0; idx && t3 < n && size_t(t3 * per + 2) < idx->size(); ++t3) {
                    const uint32_t a = at(size_t(t3 * per)), b = at(size_t(t3 * per + 1)), c = at(size_t(t3 * per + 2));
                    if (a < mm.v.size() && b < mm.v.size() && c < mm.v.size()) mm.tri.push_back({a, b, c});
                }
                const Value* mats = ms->get("materials");
                text << ind << "  subpart " << i << ": " << mm.v.size() << " vertices, " << mm.tri.size() << " triangles, striding type "
                     << sp->i("stridingType") << ", " << (mats ? mats->size() : 0) << " materials";
                if (mats)
                    for (size_t k = 0; k < std::min<size_t>(mats->size(), 4); ++k)
                        if (const Object* mo = mats->a[k].st.get())
                            text << " [friction " << fmtFloat(mo->r("friction")) << " restitution " << fmtFloat(mo->r("restitution")) << " filter 0x" << std::hex
                                 << mo->i("filterInfo") << std::dec << "]";
                text << "\n";
                triangles += mm.tri.size();
                for (auto& p : mm.v) p = t.apply(p);
                m.add(mm);
            }
        } else
            text << " (not decoded)\n";
        for (auto& p : m.v) p = xf.apply(p);
        world.add(m);
    }
    void run() {
        for (const Object* pd : d.all("hkpPhysicsData", hackpackClassLayout())) {
            if (const Object* wc = d.obj(pd->get("worldCinfo")))
                text << "world: gravity " << f3(v3(*wc, "gravity")) << ", collision tolerance " << fmtFloat(wc->r("collisionTolerance")) << ", solver "
                     << wc->i("solverIterations") << " iterations / tau " << fmtFloat(wc->r("solverTau")) << " damp " << fmtFloat(wc->r("solverDamp"))
                     << ", simulation type " << wc->i("simulationType") << "\n";
            const Value* systems = pd->get("systems");
            for (size_t si = 0; systems && si < systems->size(); ++si) {
                const Object* sys = d.obj(&systems->a[si]);
                if (!sys) continue;
                text << "system " << si << " \"" << sys->s("name") << "\"\n";
                const Value* bodies = sys->get("rigidBodies");
                for (size_t bi = 0; bodies && bi < bodies->size(); ++bi) {
                    const Object* b = d.obj(&bodies->a[bi]);
                    if (!b) continue;
                    const Object* coll = st(*b, "collidable");
                    const Object* mat = st(*b, "material");
                    const Object* mot = st(*b, "motion");
                    const Object* ms = mot ? st(*mot, "motionState") : nullptr;
                    const Object* bp = coll ? st(*coll, "broadPhaseHandle") : nullptr;
                    Xf xf;
                    if (ms)
                        if (const auto* t = ms->vec("transform")) xf = fromTransform(*t);
                    const auto* im = mot ? mot->vec("inertiaAndMassInv") : nullptr;
                    const float invMass = im && im->size() >= 4 ? (*im)[3] : 0;
                    text << "  body \"" << b->s("name") << "\": motion " << (mot ? motionTypeName(int(mot->i("type"))) : "?") << ", quality "
                         << (bp ? qualityTypeName(int(bp->i("objectQualityType"))) : "?") << ", mass " << (invMass > 0 ? fmtFloat(1.0f / invMass) : std::string("infinite"))
                         << ", inverse inertia " << (im ? "(" + fmtFloat((*im)[0]) + " " + fmtFloat((*im)[1]) + " " + fmtFloat((*im)[2]) + ")" : std::string("?"))
                         << "\n    position " << f3(xf.t) << " rotation (" << fmtFloat(xf.r[0]) << " " << fmtFloat(xf.r[1]) << " " << fmtFloat(xf.r[2]) << " "
                         << fmtFloat(xf.r[3]) << ")";
                    if (ms) {
                        const Object* sw = st(*ms, "sweptTransform");
                        text << " centre of mass " << (sw ? f3(v3(*sw, "centerOfMassLocal")) : std::string("?")) << "\n    damping linear "
                             << fmtFloat(ms->r("linearDamping")) << " angular " << fmtFloat(ms->r("angularDamping")) << ", max velocity linear "
                             << ms->i("maxLinearVelocity") << " angular " << ms->i("maxAngularVelocity") << " (packed), deactivation class "
                             << ms->i("deactivationClass") << ", gravity factor " << fmtFloat(mot->r("gravityFactor"));
                    }
                    if (mat)
                        text << "\n    material: friction " << fmtFloat(mat->r("friction")) << " restitution " << fmtFloat(mat->r("restitution"))
                             << " rolling friction x" << fmtFloat(mat->r("rollingFrictionMultiplier")) << " response " << mat->i("responseType");
                    text << "\n    collision filter 0x" << std::hex << (bp ? bp->i("collisionFilterInfo") : 0) << std::dec << ", allowed penetration "
                         << (coll ? fmtFloat(coll->r("allowedPenetrationDepth")) : "?") << ", velocity " << f3(mot ? v3(*mot, "linearVelocity") : std::array<float, 3>{})
                         << "\n";
                    shape(coll ? d.obj(coll->get("shape")) : nullptr, xf, 2);
                }
            }
        }
    }
    std::string obj() const {
        std::ostringstream o;
        o << "# Havok collision shapes in world space (cane-extractor --hackpack-dump physics)\n";
        for (const auto& v : world.v) o << "v " << v[0] << " " << v[1] << " " << v[2] << "\n";
        for (const auto& t : world.tri) o << "f " << t[0] + 1 << " " << t[1] + 1 << " " << t[2] + 1 << "\n";
        return o.str();
    }
};

}  // namespace hp::hk
