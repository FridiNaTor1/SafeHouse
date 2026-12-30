#pragma once
// Bentley's Hackpack physics: our own rigid-body library, built to behave like the Havok 2011.3 (hkpWorld) the game
// uses, for the features the Hackpack uses (notes/PHYSICS.md). Clean-room: written from the behaviour (the game's call
// sites, its data and RPCS3 measurements), not from Havok code or headers. Names follow the game's use so the engine's
// call sites map one to one (hkpWorld::stepMultithreaded -> World::step, hkpWorld::setGravity -> World::setGravity ...).
#include <algorithm>
#include <array>
#include <cmath>
#include <functional>
#include <map>
#include <set>
#include <memory>
#include <string>
#include <vector>

#include "bphys_math.h"

namespace bphys {

// ---- shapes -----------------------------------------------------------------------------------------------------
enum class ShapeType : uint8_t { Sphere, Box, Capsule, Cylinder, ConvexVertices, ConvexTranslate, ConvexTransform, Triangle, Mesh, Compound };

struct Shape {
    ShapeType type;
    float radius = 0;  // the convex radius (added around the core)
    explicit Shape(ShapeType t) : type(t) {}
    virtual ~Shape() = default;
    bool convex() const { return type != ShapeType::Mesh && type != ShapeType::Compound; }
    virtual Aabb aabb(const Transform& xf, float tolerance) const = 0;
};
using ShapeRef = std::shared_ptr<const Shape>;

// convex shapes expose the support point of their core (without the radius)
struct ConvexShape : Shape {
    using Shape::Shape;
    virtual Vec3 support(const Vec3& dir) const = 0;  // local space
    virtual Vec3 anyPoint() const = 0;
    // the core as a polytope (faces: outward planes n.p + d = 0), when it is one; used for manifolds / penetration
    virtual void polytope(std::vector<Vec3>& verts, std::vector<float>& planes) const { verts.clear(), planes.clear(); }
    Aabb aabb(const Transform& xf, float tolerance) const override;
};
struct SphereShape : ConvexShape {
    explicit SphereShape(float r) : ConvexShape(ShapeType::Sphere) { radius = r; }
    Vec3 support(const Vec3&) const override { return {}; }
    Vec3 anyPoint() const override { return {}; }
};
struct BoxShape : ConvexShape {
    Vec3 half;
    BoxShape(const Vec3& h, float r) : ConvexShape(ShapeType::Box), half(h) { radius = r; }
    Vec3 support(const Vec3& d) const override { return {d.x >= 0 ? half.x : -half.x, d.y >= 0 ? half.y : -half.y, d.z >= 0 ? half.z : -half.z}; }
    Vec3 anyPoint() const override { return {}; }
    void polytope(std::vector<Vec3>& v, std::vector<float>& p) const override;
};
struct CapsuleShape : ConvexShape {
    Vec3 a, b;
    CapsuleShape(const Vec3& a_, const Vec3& b_, float r) : ConvexShape(ShapeType::Capsule), a(a_), b(b_) { radius = r; }
    Vec3 support(const Vec3& d) const override { return dot(a, d) >= dot(b, d) ? a : b; }
    Vec3 anyPoint() const override { return (a + b) * 0.5f; }
};
struct CylinderShape : ConvexShape {
    Vec3 a, b;
    float cylRadius;
    CylinderShape(const Vec3& a_, const Vec3& b_, float cr, float r) : ConvexShape(ShapeType::Cylinder), a(a_), b(b_), cylRadius(cr) { radius = r; }
    Vec3 support(const Vec3& d) const override;
    Vec3 anyPoint() const override { return (a + b) * 0.5f; }
};
struct ConvexVerticesShape : ConvexShape {
    std::vector<Vec3> verts;
    std::vector<float> planes;  // (nx, ny, nz, d) per face: n.p + d <= 0 inside the core
    ConvexVerticesShape(std::vector<Vec3> v, std::vector<float> p, float r)
        : ConvexShape(ShapeType::ConvexVertices), verts(std::move(v)), planes(std::move(p)) { radius = r; }
    Vec3 support(const Vec3& d) const override;
    Vec3 anyPoint() const override { return verts.empty() ? Vec3{} : verts[0]; }
    void polytope(std::vector<Vec3>& v, std::vector<float>& p) const override { v = verts, p = planes; }
};
// hkpConvexTranslateShape / hkpConvexTransformShape: a convex child under a transform (the child's radius is used)
struct ConvexTransformShape : ConvexShape {
    std::shared_ptr<const ConvexShape> child;
    Transform xf;
    Vec3 scale{1, 1, 1};
    ConvexTransformShape(ShapeType t, std::shared_ptr<const ConvexShape> c, const Transform& x, const Vec3& s = {1, 1, 1})
        : ConvexShape(t), child(std::move(c)), xf(x), scale(s) { radius = child->radius; }
    Vec3 support(const Vec3& d) const override {
        const Vec3 ld = mul(rotateInv(xf.r, d), scale);
        return xf.apply(mul(child->support(ld), scale));
    }
    Vec3 anyPoint() const override { return xf.apply(mul(child->anyPoint(), scale)); }
    void polytope(std::vector<Vec3>& v, std::vector<float>& p) const override;
};
struct TriangleShape : ConvexShape {
    Vec3 v[3];
    TriangleShape() : ConvexShape(ShapeType::Triangle) {}
    TriangleShape(const Vec3& a, const Vec3& b, const Vec3& c, float r) : ConvexShape(ShapeType::Triangle) { v[0] = a, v[1] = b, v[2] = c, radius = r; }
    Vec3 support(const Vec3& d) const override {
        const float a = dot(v[0], d), b = dot(v[1], d), c = dot(v[2], d);
        return a >= b && a >= c ? v[0] : b >= c ? v[1] : v[2];
    }
    Vec3 anyPoint() const override { return v[0]; }
    void polytope(std::vector<Vec3>& vv, std::vector<float>& p) const override;
};
// A list of convex collidables with stable child keys and a single parent body.
struct CompoundShape : Shape {
    struct Child {
        std::shared_ptr<const ConvexShape> shape;
        Transform local;
    };
    const std::vector<Child> children;
    explicit CompoundShape(std::vector<Child> parts) : Shape(ShapeType::Compound), children(std::move(parts)) {}
    Aabb aabb(const Transform& xf, float tolerance) const override;
};
// a static triangle mesh (hkpMoppBvTreeShape over hkpStorageExtendedMeshShape): triangles with per-triangle
// materials, queried through our own AABB tree (the MOPP code only selects candidates; the triangles decide)
struct MeshMaterial {
    float friction = 0.5f, restitution = 0.4f;
    uint32_t filterInfo = 0;
};
struct MeshShape : Shape {
    std::vector<Vec3> verts;
    std::vector<uint32_t> tris;      // 3 per triangle
    std::vector<uint16_t> triMaterial;  // per triangle (index into materials; 0xFFFF = the body's material)
    std::vector<MeshMaterial> materials;
    struct Node {
        Aabb box;
        int32_t left = -1, right = -1;  // children, or -1 and [first, first + count) of order
        uint32_t first = 0, count = 0;
    };
    std::vector<Node> nodes;
    std::vector<uint32_t> order;  // triangle indices in tree order
    std::vector<Aabb> orderBox;   // their boxes
    std::vector<int32_t> neighbour;  // 3 per triangle: the triangle across edge (v[i], v[i+1]), -1 for an open edge
    std::vector<uint16_t> weldingInfo;  // the data's per-triangle welding codes (hkpExtendedMeshShape::m_weldingInfo)
    uint8_t weldingType = 6;            // 0 anticlockwise, 4 clockwise, 5 two-sided, 6 none
    MeshShape() : Shape(ShapeType::Mesh) {}
    Vec3 faceNormal(uint32_t t) const;
    // welding: a contact normal n at point q (on triangle t, local space) on an edge / corner is limited to the
    // angle range the edge's welding code allows (coplanar / concave neighbours: the face normal)
    Vec3 weldNormal(uint32_t t, const Vec3& q, const Vec3& n) const;
    int weldCode(uint32_t t, int e) const;  // the edge's welding code (from weldingInfo, else from the neighbour)
    void build();                 // the tree; call after filling verts / tris
    size_t triangleCount() const { return tris.size() / 3; }
    TriangleShape triangle(uint32_t i) const;
    void query(const Aabb& local, const std::function<void(uint32_t)>& fn) const;
    Aabb aabb(const Transform& xf, float tolerance) const override;
};

// ---- bodies -----------------------------------------------------------------------------------------------------
enum class MotionType : uint8_t { Invalid, Dynamic, SphereInertia, BoxInertia, Keyframed, Fixed, ThinBoxInertia, Character };
enum class Quality : int8_t { Invalid = -1, Fixed, Keyframed, Debris, DebrisSimpleToi, Moving, Critical, Bullet, User, Character, KeyframedReporting };

// hkUFloat8: Havok's one-byte unsigned float (max velocities in the motion state, the friction of a contact point).
// Logarithmic, 1e6 at code 255; measured: code 72 = 5.251953 (the Spark Runner ball's angular speed saturates there
// exactly), the friction 0.5 of every Spark Runner contact acts as 0.51346 (code 37: the ball's sliding friction per
// step is 0.5134 x the normal impulse in all 171 sliding steps of the sr1e capture), 127 (the data's default) = 202.9
inline float ufloat8Decode(int code) {
    return code <= 0 ? 0.0f : 1e6f * std::exp(-0.0664324f * float(255 - std::min(code, 255)));
}
inline int ufloat8Encode(float v) {
    if (!(v > 0)) return 0;
    const float c = 255.0f - std::log(1e6f / v) / 0.0664324f;
    return int(std::clamp(std::lround(c), 1L, 255L));
}
inline float ufloat8Round(float v) { return ufloat8Decode(ufloat8Encode(v)); }
// a contact point's restitution is a byte, 1/128 steps (RPCS3: the combined 0.4 of the Spark Runner ball and boards
// reaches the TOI response as 0.3984 = 51/128)
inline float restitutionRound(float r) { return float(std::clamp(std::lround(r * 128.0f), 0L, 255L)) / 128.0f; }

struct Material {
    float friction = 0.5f, restitution = 0.4f, rollingFrictionMultiplier = 0;
    uint8_t responseType = 1;  // 0 invalid, 1 simple contact, 2 reporting (no response), 3 none
};

struct BodyCinfo {
    std::string name;
    ShapeRef shape;
    MotionType motion = MotionType::Fixed;
    Quality quality = Quality::Fixed;
    Vec3 position;
    Quat rotation;
    Vec3 centerOfMassLocal;
    float mass = 0;              // 0 for fixed / keyframed
    Vec3 inertiaInvLocal;        // the diagonal (inertiaAndMassInv.xyz)
    Vec3 linearVelocity, angularVelocity;
    float linearDamping = 0, angularDamping = 0.05f;
    float maxLinearVelocity = 200, maxAngularVelocity = 200;
    float gravityFactor = 1;
    uint8_t deactivationClass = 1;
    Material material;
    uint32_t collisionFilterInfo = 0;
    float allowedPenetrationDepth = -1;  // < 0: Havok's default (computed from the shape)
    bool trigger = false;        // hkpTriggerVolume: overlap events, no collision response
};

using BodyId = uint32_t;
inline constexpr BodyId kNoBody = 0xFFFFFFFFu;

// A point in one rigid body's frame constrained to a segment in another's.
using PointToPathId = uint32_t;
inline constexpr PointToPathId kNoPointToPath = 0xFFFFFFFFu;
struct PointToPathCinfo {
    BodyId pointBody = kNoBody;
    BodyId pathBody = kNoBody;
    Vec3 pivot;
    Vec3 start;
    Vec3 end;
};

struct Body {
    BodyId id = kNoBody;
    std::string name;
    ShapeRef shape;
    MotionType motion = MotionType::Fixed;
    Quality quality = Quality::Fixed;
    Transform xf;                // body frame (hkMotionState::m_transform)
    Vec3 comLocal;
    Vec3 com;                    // world centre of mass (sweptTransform centerOfMass1)
    Vec3 com0;                   // at the start of the step (centerOfMass0)
    Quat rot0;
    float invMass = 0;
    Vec3 invInertiaLocal;
    float savedInvMass = 0;      // the dynamic mass properties while the motion type is fixed / keyframed
    Vec3 savedInvInertia;
    Vec3 linVel, angVel;
    float linearDamping = 0, angularDamping = 0, maxLinVel = 200, maxAngVel = 200, gravityFactor = 1;
    uint8_t deactivationClass = 1;
    Material material;
    uint32_t filterInfo = 0;
    float allowedPenetration = 0.1f;
    bool trigger = false;
    bool active = true;
    // deactivation bookkeeping (see World::updateDeactivation)
    Vec3 deactRefPos;
    Quat deactRefRot;
    uint16_t inactiveFrames[2] = {0, 0};
    uint8_t deactCounter = 0;
    Aabb aabb;                   // world, expanded by the collision tolerance (World keeps a copy: updateAabb)
    Transform aabbXf;            // the transform it was worked out for
    const Shape* aabbShape = nullptr;
    uint32_t slot = 0;           // its place among the world's bodies (World::live_)
    void* userData = nullptr;

    bool isFixed() const { return motion == MotionType::Fixed; }
    bool isDynamic() const { return motion != MotionType::Fixed && motion != MotionType::Keyframed && motion != MotionType::Invalid; }
    Mat3 invInertiaWorld() const;
    Vec3 velocityAt(const Vec3& p) const { return linVel + cross(angVel, p - com); }
};

// ---- world ------------------------------------------------------------------------------------------------------
// hkpWorldCinfo as the game builds it (FUN_00268970: defaults + setupSolverInfo(SOLVER_TYPE_4ITERS_MEDIUM) +
// setBroadPhaseWorldSize(Havok.Default.WorldSize) + gravity Havok.Default.Gravity); see notes/PHYSICS.md
struct WorldCinfo {
    Vec3 gravity{0, -9.8f, 0};
    float collisionTolerance = 0.1f;
    float solverTau = 0.6f, solverDamp = 1.0f;
    int solverIterations = 4, solverMicrosteps = 1;
    float contactRestingVelocity = 1.0f;
    float maxConstraintViolation = 3.40282e38f;
    float worldSize = 1000.0f;   // broad-phase cube (outside: removed / reported)
    bool enableDeactivation = true;
    bool continuous = true;      // TOI for MOVING-quality bodies against FIXED (hkpContinuousSimulation behaviour)
    float expectedMinPsiDeltaTime = 1.0f / 30.0f;
};

struct ContactPoint {
    Vec3 position;   // on B
    Vec3 normal;     // from B to A
    float distance;  // negative = penetration
    uint32_t keyA = 0xFFFFFFFFu, keyB = 0xFFFFFFFFu;  // compound child or mesh triangle index
    bool fresh = true;  // not present at the previous collide (World::manifolds)
};

struct RayHit {
    BodyId body = kNoBody;
    float fraction = 1;
    Vec3 normal;
    uint32_t shapeKey = 0xFFFFFFFFu;
};
struct CastHit {
    BodyId body = kNoBody;
    float fraction = 1;
    Vec3 position, normal;
    uint32_t shapeKey = 0xFFFFFFFFu;
};

// hkpContactListener::contactPointCallback after the solver (impact effects, damage)
struct ContactEvent {
    BodyId a, b;
    Vec3 position, normal;
    float separatingVelocity;  // before the solve (negative = approaching)
    float impulse;             // the normal impulse the solver applied
    uint32_t shapeKeyB;
};
// hkpTriggerVolume events
enum class TriggerEvent : uint8_t { Entered, Left };

// hkpConstraintCollisionFilter (hkpGroupFilter rules): filter info = layer (bits 0-4) | subSystemId (5-9) |
// subSystemDontCollideWith (10-14) | systemGroup (16-31); a 32x32 layer matrix
struct GroupFilter {
    uint32_t layerMask[32];
    GroupFilter() { for (auto& m : layerMask) m = 0xFFFFFFFFu; }
    void enableCollisionsBetween(int a, int b) { layerMask[a] |= 1u << b, layerMask[b] |= 1u << a; }
    void disableCollisionsBetween(int a, int b) { layerMask[a] &= ~(1u << b), layerMask[b] &= ~(1u << a); }
    bool isCollisionEnabled(uint32_t infoA, uint32_t infoB) const;
    static uint32_t calcFilterInfo(int layer, int systemGroup = 0, int subId = 0, int dontCollideWith = 0) {
        return uint32_t(layer & 31) | uint32_t(subId & 31) << 5 | uint32_t(dontCollideWith & 31) << 10 | uint32_t(systemGroup & 0xFFFF) << 16;
    }
};

class World {
public:
    explicit World(const WorldCinfo& ci = {});
    ~World();
    World(const World&) = delete;
    World& operator=(const World&) = delete;

    const WorldCinfo& cinfo() const { return ci_; }
    BodyId addBody(const BodyCinfo& b);
    void removeBody(BodyId id);
    // Keep an off-world body and its id so it can be registered again at a new pose.
    void suspendBody(BodyId id);
    void restoreBody(BodyId id, const Transform& pose);
    Body* body(BodyId id) { return id < bodies_.size() ? bodies_[id].get() : nullptr; }
    const Body* body(BodyId id) const { return id < bodies_.size() ? bodies_[id].get() : nullptr; }
    BodyId findBody(const std::string& name) const;
    size_t bodyCount() const;
    PointToPathId addPointToPath(const PointToPathCinfo& cinfo);
    void setPointToPathSegment(PointToPathId id, const Vec3& start, const Vec3& end);
    template <class F> void forEachBody(F&& f) {
        for (auto& b : bodies_)
            if (b) f(*b);
    }

    // hkpWorld::setGravity / getGravity (Spark Runner tilts the board by setting the gravity every frame)
    void setGravity(const Vec3& g) { ci_.gravity = g; }
    const Vec3& gravity() const { return ci_.gravity; }
    GroupFilter& filter() { return filter_; }

    // hkpRigidBody setters (they activate the body, as Havok's do)
    void setPosition(BodyId id, const Vec3& p);
    void setRotation(BodyId id, const Quat& q);
    void setTransform(BodyId id, const Transform& xf);
    void setLinearVelocity(BodyId id, const Vec3& v);
    void setAngularVelocity(BodyId id, const Vec3& w);
    void applyLinearImpulse(BodyId id, const Vec3& j);
    void applyPointImpulse(BodyId id, const Vec3& j, const Vec3& p);
    void applyForce(BodyId id, float dt, const Vec3& f);  // = impulse f * dt (hkpRigidBody::applyForce)
    void setMotionType(BodyId id, MotionType m);
    void setMass(BodyId id, float mass);
    void setFriction(BodyId id, float f);
    void setRestitution(BodyId id, float r);
    void setFilterInfo(BodyId id, uint32_t info);
    // the game's direct writes into hkpMotion: the gravity factor (hkHalf at motion + 0x11e: the Spark Runner ball
    // 0 during the countdown, 9.75 while playing) and the hkUFloat8 maximum velocities (motion state + 0xaa / 0xab:
    // the ball 117 / 72 while playing, its angular speed saturates at 5.25 rad/s); unpackMaxVelocity decodes those
    void setGravityFactor(BodyId id, float f);
    void setCenterOfMassLocal(BodyId id, const Vec3& local);
    void setMaxVelocities(BodyId id, float maxLinear, float maxAngular);
    // hkpRigidBody::setPositionAndRotation for keyframed bodies driven by animation: velocities that reach the
    // target in dt (hkpKeyFrameUtility::applyHardKeyFrame)
    void applyHardKeyFrame(BodyId id, const Vec3& pos, const Quat& rot, float invDt);
    void activate(BodyId id);
    void deactivate(BodyId id);

    // Replace the child's hinge. The pivot, axis and zero angle are defined by the current body poses.
    void setLimitedHinge(BodyId parent, BodyId child, const Vec3& pivot, const Vec3& axis,
                         float maxAngle, float stiffness, float damping);

    // one hkpWorld::stepDeltaTime / stepMultithreaded: integrate (solve with last step's contacts), collide, TOIs
    void step(float dt);
    // recompute the contacts now (after moving bodies outside a step; Havok's reintegrateAndRecollideEntities)
    void recollide() { collide(); }
    // the game's frame step (FUN_0026bdf8): n = ceil(dt / (1/15)) substeps of dt / n (+1e-5), skipped below 1e-5
    void stepFrame(float frameDt);

    // queries (hkpWorld::castRay / linearCast / getClosestPoints / getPenetrations); filterInfo selects by the filter
    bool castRay(const Vec3& from, const Vec3& to, RayHit& hit, uint32_t filterInfo = 0, BodyId ignore = kNoBody,
                 uint32_t layers = ~0u, bool (*accept)(const Body&) = nullptr) const;
    bool linearCast(const Shape& shape, const Transform& from, const Vec3& to, CastHit& hit, uint32_t filterInfo = 0,
                    BodyId ignore = kNoBody, float tolerance = 0, bool skipInitialBackfaces = false,
                    const std::function<bool(const Body&)>& accept = nullptr, bool skipNonBlockingInitialHits = false) const;
    void getClosestPoints(BodyId id, float tolerance, std::vector<std::pair<BodyId, ContactPoint>>& out,
                          uint32_t layers = ~0u) const;
    void getPenetrations(BodyId id, std::vector<BodyId>& out) const;
    void queryAabb(const Aabb& box, std::vector<BodyId>& out) const;

    // callbacks
    // The game may reject a body pair when it first meets in the broad phase.
    std::function<bool(const Body&, const Body&)> onPairFilter;
    // hkpContactListener::contactPointCallback before the solve, asked for every contact of a pair the filter let
    // through: true = the game sets hkContactPointMaterial::CONTACT_IS_DISABLED (properties +0xf |= 8): the contact is
    // not solved and takes no TOI, but stays in the manifold and is still reported through onContact (impulse 0)
    std::function<bool(const Body&, const Body&)> onContactDisable;
    std::function<void(const ContactEvent&)> onContact;                  // every contact point after the solve
    std::function<void(BodyId moving, BodyId fixed)> onToiContact;      // continuous contact, even if the bodies separate within the step
    // Bullet contact after solving the impulse. The moving body is at impact and the argument supplies the target pose.
    std::function<void(const ContactEvent&, const Transform& targetPose)> onToiContactPoint;
    std::function<void(BodyId trigger, BodyId other, TriggerEvent)> onTrigger;

    // the contact manifolds of the last collide (for debugging / tests)
    struct Manifold {
        BodyId a, b;  // a: the dynamic one when only one is
        std::vector<ContactPoint> points;
        float friction, restitution;
        bool disabled = false;  // onContactDisable: reported, not solved
        bool compoundB = false;
    };
    const std::vector<Manifold>& manifolds() const { return manifolds_; }
    uint64_t stepCount() const { return steps_; }

private:
    void integrate(float dt);
    void collide();
    void continuousToi(float dt);
    void updateAabb(Body& b) const;
    void updateDeactivation(float dt);
    void collidePair(Body& a, Body& b);
    bool canCollide(const Body& a, const Body& b);
    void fireTriggers();
    void clearBodyContacts(BodyId id);
    void enlist(Body& b);   // into live_, fixed_ and boxes_, at its id's place
    void delist(Body& b);

    // The bodies that exist, in the order of their ids (bodies_ keeps an empty place for each one removed), with their
    // boxes (updateAabb) and whether they are fixed.
    struct alignas(16) Box {
        float lo[4], hi[4];   // (the fourth: 0)
    };
    // f(slot) for each body whose box overlaps q, in the order of the ids; f must not move or remove bodies
    template <class F> void overlapping(const Aabb& q, F&& f) const;

    WorldCinfo ci_;
    GroupFilter filter_;
    std::vector<std::unique_ptr<Body>> bodies_;
    std::vector<Body*> live_;
    std::vector<uint8_t> fixed_;
    mutable std::vector<Box> boxes_;
    std::map<BodyId, std::unique_ptr<Body>> suspendedBodies_;   // (not in live_)
    struct Hinge {
        BodyId parent;
        Vec3 parentPivot, childPivot;
        Vec3 parentAxis, childAxis;
        Vec3 parentSide, childSide;
        float maxAngle, stiffness, damping;
    };
    std::map<BodyId, Hinge> hinges_;
    std::map<PointToPathId, PointToPathCinfo> pointToPaths_;
    PointToPathId nextPointToPath_ = 0;
    std::vector<Manifold> manifolds_;
    std::map<std::pair<BodyId, BodyId>, bool> pairFilterResults_;
    using PointKey = std::array<uint32_t, 5>;   // (a, b, keyA, keyB, a compound's point)
    std::vector<PointKey> usedKeys_;                          // the points the last integrate solved, sorted
    std::vector<std::pair<PointKey, float>> lastImpulse_;     // normal impulse per contact point at the last step, sorted
    // (kept between steps)
    std::vector<std::pair<BodyId, BodyId>> pairs_;
    std::vector<std::vector<ContactPoint>> spare_;
    std::vector<ContactPoint> points_;
    std::vector<std::pair<BodyId, BodyId>> triggerOverlaps_, newTriggerOverlaps_;
    uint64_t steps_ = 0;
};

// ---- narrowphase (bphys_collide.cpp), usable on its own ------------------------------------------------------
// closest points between two convex shapes in world space within tolerance; false if farther apart
bool closestPoint(const ConvexShape& a, const Transform& xa, const ConvexShape& b, const Transform& xb, float tolerance, ContactPoint& out);
// a contact manifold (up to 4 points) between two convex shapes
void convexManifold(const ConvexShape& a, const Transform& xa, const ConvexShape& b, const Transform& xb, float tolerance,
                    std::vector<ContactPoint>& out);
// ray vs a shape in its local space: fraction along [from, to]
bool rayShape(const Shape& s, const Vec3& from, const Vec3& to, float& fraction, Vec3& normal, uint32_t& key);
// linear cast of a convex shape against another (conservative advancement); fraction of the motion at first contact
bool linearCastConvex(const ConvexShape& a, const Transform& from, const Vec3& delta, const ConvexShape& b, const Transform& xb,
                      float tolerance, float& fraction, ContactPoint& cp);

}  // namespace bphys
