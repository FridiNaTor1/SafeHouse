// Bentley's Hackpack physics: native physics records -> bphys bodies (see bphys_native.h). Field meanings follow the
// game's class layouts (havok_ps3_2011_classes.inc) and Bentley-Release/notes/FORMATS.md (Physics, Native Havok).
#include "bphys_native.h"

#include "../havok_native.h"

namespace bphys {
namespace {

using namespace hp::hkn;

Vec3 v3(const float* f) { return {f[0], f[1], f[2]}; }
// hkTransform: rotation columns then translation
Transform fromHkTransform(const float* m, size_t n) {
    Transform x;
    if (n < 16) return x;
    Mat3 r;
    for (int c = 0; c < 3; ++c)
        for (int rr = 0; rr < 3; ++rr) r.m[rr][c] = m[size_t(c * 4 + rr)];
    x.r = toQuat(r), x.t = {m[12], m[13], m[14]};
    return x;
}

struct Converter {
    const PhysRecords& r;
    std::string err;

    const float* f(uint32_t at, uint64_t count) const {
        if (uint64_t(at) + count > r.f32.size()) throw std::runtime_error("physics records: float range");
        return r.f32.data() + at;
    }
    const uint32_t* u(uint32_t at, uint64_t count) const {
        if (uint64_t(at) + count > r.u32.size()) throw std::runtime_error("physics records: index range");
        return r.u32.data() + at;
    }
    std::shared_ptr<const ConvexShape> convex(int32_t s) {
        auto sh = shape(s);
        if (!sh || !sh->convex()) return nullptr;
        return std::static_pointer_cast<const ConvexShape>(sh);
    }
    ShapeRef shape(int32_t id) {
        if (id < 0 || size_t(id) >= r.shapes.size()) return nullptr;
        const PhysShapeRec& s = r.shapes[size_t(id)];
        const float radius = s.radius;
        switch (s.kind) {
        case ShapeSphere: return std::make_shared<SphereShape>(radius);
        case ShapeBox: return std::make_shared<BoxShape>(v3(s.a), radius);
        case ShapeCapsule: return std::make_shared<CapsuleShape>(v3(s.a), v3(s.b), radius);
        case ShapeCylinder: return std::make_shared<CylinderShape>(v3(s.a), v3(s.b), s.cylRadius, radius);
        case ShapeConvexVertices: {
            std::vector<Vec3> pts;
            const float* p = f(s.points, uint64_t(s.pointCount) * 3);
            for (uint32_t k = 0; k < s.pointCount; ++k) pts.push_back({p[k * 3], p[k * 3 + 1], p[k * 3 + 2]});
            const float* pl = f(s.planes, s.planeCount);
            return std::make_shared<ConvexVerticesShape>(std::move(pts), std::vector<float>(pl, pl + s.planeCount), radius);
        }
        case ShapeConvexTranslate:
        case ShapeConvexTransform: {
            auto child = convex(s.child);
            if (!child) return nullptr;
            Transform x;
            Vec3 scale{1, 1, 1};
            const float* q = s.transform;
            if (s.kind == ShapeConvexTranslate) x.t = v3(s.a);
            else if (s.transformCount >= 12)
                x.t = {q[0], q[1], q[2]}, x.r = normalized(Quat{q[4], q[5], q[6], q[7]}), scale = {q[8], q[9], q[10]};
            return std::make_shared<ConvexTransformShape>(s.kind == ShapeConvexTranslate ? ShapeType::ConvexTranslate : ShapeType::ConvexTransform, child,
                                                          x, scale);
        }
        case ShapeMopp: return shape(s.child);
        case ShapeMesh: return mesh(s);
        default:
            err = std::string("unsupported shape ") + r.s(s.className);
            return nullptr;
        }
    }
    ShapeRef mesh(const PhysShapeRec& s) {
        auto m = std::make_shared<MeshShape>();
        m->radius = s.triangleRadius;
        if (uint64_t(s.subparts) + s.subpartCount > r.subparts.size()) throw std::runtime_error("physics records: subparts");
        for (uint32_t i = 0; i < s.subpartCount; ++i) {
            const PhysSubpartRec& sp = r.subparts[s.subparts + i];
            Transform t;
            Vec3 scale{1, 1, 1};
            const float* q = sp.transform;
            if (sp.transformCount >= 12) t.t = {q[0], q[1], q[2]}, t.r = normalized(Quat{q[4], q[5], q[6], q[7]}), scale = {q[8], q[9], q[10]};
            const uint32_t base = uint32_t(m->verts.size());
            const float* vv = f(sp.vertices, sp.vertexFloats);
            for (uint32_t k = 0; k + 4 <= sp.vertexFloats; k += 4) m->verts.push_back(t.apply(mul(Vec3{vv[k], vv[k + 1], vv[k + 2]}, scale)));
            const uint32_t nv = uint32_t(m->verts.size()) - base;
            // materials of this subpart
            const uint16_t matBase = uint16_t(m->materials.size());
            if (uint64_t(sp.materials) + sp.materialCount > r.materials.size()) throw std::runtime_error("physics records: materials");
            for (uint32_t k = 0; k < sp.materialCount; ++k) {
                const PhysMaterialRec& mr = r.materials[sp.materials + k];
                m->materials.push_back({mr.friction, mr.restitution, mr.filterInfo});
            }
            const uint32_t* mi = u(sp.materialIndices, sp.materialIndexCount);
            const uint32_t* idx = u(sp.indices, sp.indexCount);
            const int64_t n = sp.numTriangleShapes;
            const int per = sp.per;
            for (int64_t k = 0; k < n && uint64_t(k * per + 2) < sp.indexCount; ++k) {
                uint32_t a = idx[k * per], b = idx[k * per + 1], c = idx[k * per + 2];
                if (a >= nv || b >= nv || c >= nv) continue;
                if (sp.flip && (k & 1)) std::swap(b, c);
                m->tris.insert(m->tris.end(), {base + a, base + b, base + c});
                uint16_t mat = 0xFFFF;
                if (uint64_t(k) < sp.materialIndexCount && m->materials.size() > matBase) mat = uint16_t(matBase + mi[k]);
                m->triMaterial.push_back(mat);
            }
        }
        if (s.hasShapeSubparts) err = "mesh shape subparts are not converted";
        m->weldingType = uint8_t(s.weldingType);
        if (s.hasWeldingInfo) {
            const uint32_t* wi = u(s.weldingInfo, s.weldingInfoCount);
            for (uint32_t k = 0; k < s.weldingInfoCount; ++k) m->weldingInfo.push_back(uint16_t(wi[k]));
        }
        if (m->weldingInfo.size() != m->tris.size() / 3) m->weldingInfo.clear();  // (skipped triangles: computed instead)
        m->build();
        return m;
    }
};

}  // namespace

float unpackMaxVelocity(int packed) {
    // hkUFloat8 (bphys.h: ufloat8Decode). Measured: 127 (every body in the data: Havok's default 200 m/s / 200 rad/s,
    // stored as 202.9) and 72 (the Spark Runner ball's maximum angular velocity while playing: its |w| saturates at
    // 5.251953 rad/s in the RPCS3 captures)
    return ufloat8Decode(packed);
}

bool convertPhysics(const PhysRecords& r, HkxPhysics& out, std::string* err) {
    out = HkxPhysics{};
    if (r.data.empty()) {
        if (err) *err = "no hkpPhysicsData";
        return false;
    }
    Converter cv{r, {}};
    try {
        for (const PhysDataRec& pd : r.data) {
            if (pd.hasWorld) {
                out.hasWorldCinfo = true;
                out.world.gravity = v3(pd.gravity);
                out.world.collisionTolerance = pd.collisionTolerance;
                out.world.solverTau = pd.solverTau, out.world.solverDamp = pd.solverDamp;
                out.world.solverIterations = pd.solverIterations, out.world.solverMicrosteps = pd.solverMicrosteps;
                out.world.contactRestingVelocity = pd.contactRestingVelocity;
                out.world.enableDeactivation = pd.enableDeactivation != 0;
                out.simulationType = pd.simulationType;
            }
            if (uint64_t(pd.systemFirst) + pd.systemCount > r.systems.size()) throw std::runtime_error("physics records: systems");
            for (uint32_t si = 0; si < pd.systemCount; ++si) {
                const PhysSystemRec& sys = r.systems[pd.systemFirst + si];
                out.systems.push_back(r.s(sys.name));
                if (uint64_t(sys.bodyFirst) + sys.bodyCount > r.bodies.size()) throw std::runtime_error("physics records: bodies");
                for (uint32_t bi = 0; bi < sys.bodyCount; ++bi) {
                    const PhysBodyRec& b = r.bodies[sys.bodyFirst + bi];
                    BodyCinfo c;
                    c.name = r.s(b.name);
                    c.shape = cv.shape(b.shape);
                    c.motion = MotionType(b.motionType);
                    c.quality = Quality(int8_t(b.quality));
                    if (b.flags & BodyMotionState) {
                        if (b.flags & BodyTransform) {
                            const Transform x = fromHkTransform(b.transform, b.transformCount);
                            c.position = x.t, c.rotation = x.r;
                        }
                        if (b.flags & BodySwept) c.centerOfMassLocal = v3(b.centerOfMassLocal);
                        c.linearDamping = b.linearDamping, c.angularDamping = b.angularDamping;
                        c.maxLinearVelocity = unpackMaxVelocity(b.maxLinearVelocity);
                        c.maxAngularVelocity = unpackMaxVelocity(b.maxAngularVelocity);
                        c.deactivationClass = uint8_t(b.deactivationClass);
                    }
                    if (b.flags & BodyMotion) {
                        if (b.flags & BodyInertia) {
                            c.inertiaInvLocal = v3(b.inertiaAndMassInv);
                            c.mass = b.inertiaAndMassInv[3] > 0 ? 1 / b.inertiaAndMassInv[3] : 0;
                        }
                        c.linearVelocity = v3(b.linearVelocity), c.angularVelocity = v3(b.angularVelocity);
                        c.gravityFactor = b.gravityFactor;
                    }
                    if (b.flags & BodyMaterial) {
                        c.material.friction = b.friction, c.material.restitution = b.restitution;
                        c.material.rollingFrictionMultiplier = b.rollingFrictionMultiplier;
                        c.material.responseType = uint8_t(b.responseType);
                    }
                    if (b.flags & BodyBroadPhase) c.collisionFilterInfo = b.collisionFilterInfo;
                    if (b.flags & BodyCollidable) c.allowedPenetrationDepth = b.allowedPenetrationDepth;
                    out.bodies.push_back(std::move(c));
                    out.bodySystem.push_back(out.systems.size() - 1);
                }
            }
        }
    } catch (const std::exception& e) {
        if (err) *err = e.what();
        return false;
    }
    if (err) *err = cv.err;
    return true;
}

bool loadNativePhysics(const uint8_t* data, size_t size, HkxPhysics& out, std::string* err) {
    out = HkxPhysics{};
    if (!isNative(data, size)) {
        if (err) *err = "not in the native form (reinstall)";
        return false;
    }
    const auto r = readPhysics(data, size);
    if (!r) {
        if (err) *err = header(data, size) ? "no hkpPhysicsData" : "damaged native physics";
        return false;
    }
    return convertPhysics(*r, out, err);
}

}  // namespace bphys
