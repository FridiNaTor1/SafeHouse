// Bentley's Hackpack physics: the world step. Havok's step order is kept: integrate (solve the contacts found by
// the previous collide, then move the bodies), collide (new contacts within the collision tolerance), then the
// time-of-impact pass for MOVING-quality bodies. Solver: Havok's stepped scheme as measured (solverIterations
// substeps with gravity per substep, virtual contact distances, positions from the substeps' mean velocity),
// sequential impulses, tau penetration recovery, restitution for new impacts above contactRestingVelocity, friction
// limited by mu times the last step's normal impulse. Our own code (behaviour and measurements: notes/PHYSICS.md).
#include <cstdio>
#include <cstring>
#include <algorithm>
#include <array>
#include <cstdlib>
#include <limits>

#if defined(__ARM_NEON)
#include <arm_neon.h>
#endif

#include "bphys.h"

namespace bphys {

template <class F> void World::overlapping(const Aabb& q, F&& f) const {
    const size_t n = boxes_.size();
#if defined(__ARM_NEON)
    constexpr float inf = std::numeric_limits<float>::infinity();
    const float lo[4] = {q.lo.x, q.lo.y, q.lo.z, -inf}, hi[4] = {q.hi.x, q.hi.y, q.hi.z, inf};
    const float32x4_t qlo = vld1q_f32(lo), qhi = vld1q_f32(hi);
    for (size_t k = 0; k < n; ++k)
        if (vminvq_u32(vandq_u32(vcleq_f32(vld1q_f32(boxes_[k].lo), qhi), vcgeq_f32(vld1q_f32(boxes_[k].hi), qlo)))) f(uint32_t(k));
#else
    for (size_t k = 0; k < n; ++k) {
        const Box& b = boxes_[k];
        if (b.lo[0] <= q.hi.x && b.hi[0] >= q.lo.x && b.lo[1] <= q.hi.y && b.hi[1] >= q.lo.y && b.lo[2] <= q.hi.z && b.hi[2] >= q.lo.z) f(uint32_t(k));
    }
#endif
}

bool GroupFilter::isCollisionEnabled(uint32_t a, uint32_t b) const {
    // hkpGroupFilter: same non-zero system group -> only if neither sub system ignores the other
    const uint32_t ga = a >> 16, gb = b >> 16;
    if (ga == gb && ga != 0) {
        const uint32_t ida = (a >> 5) & 31, idb = (b >> 5) & 31, dca = (a >> 10) & 31, dcb = (b >> 10) & 31;
        return dca != idb && dcb != ida;
    }
    return (layerMask[a & 31] >> (b & 31)) & 1;
}

World::World(const WorldCinfo& ci) : ci_(ci) {}
World::~World() = default;

BodyId World::addBody(const BodyCinfo& c) {
    auto b = std::make_unique<Body>();
    b->id = BodyId(bodies_.size());
    b->name = c.name;
    b->shape = c.shape;
    b->motion = c.motion;
    b->quality = c.quality;
    b->xf = {normalized(c.rotation), c.position};
    b->comLocal = c.centerOfMassLocal;
    b->com = b->xf.apply(b->comLocal);
    b->com0 = b->com, b->rot0 = b->xf.r;
    if (b->isDynamic() && c.mass > 0) {
        b->invMass = 1 / c.mass;
        b->invInertiaLocal = b->motion == MotionType::Character ? Vec3{} : c.inertiaInvLocal;
    }
    b->linVel = c.linearVelocity, b->angVel = c.angularVelocity;
    b->linearDamping = c.linearDamping, b->angularDamping = c.angularDamping;
    b->maxLinVel = c.maxLinearVelocity, b->maxAngVel = c.maxAngularVelocity, b->gravityFactor = c.gravityFactor;
    b->deactivationClass = c.deactivationClass;
    b->material = c.material;
    b->filterInfo = c.collisionFilterInfo;
    b->allowedPenetration = c.allowedPenetrationDepth >= 0 ? c.allowedPenetrationDepth : (b->isFixed() ? 3.40282e38f : 0.1f);
    b->trigger = c.trigger;
    b->active = !b->isFixed();
    b->deactRefPos = b->com, b->deactRefRot = b->xf.r;
    enlist(*b);
    updateAabb(*b);
    const BodyId id = b->id;
    bodies_.push_back(std::move(b));
    return id;
}

void World::enlist(Body& b) {
    b.slot = uint32_t(std::lower_bound(live_.begin(), live_.end(), b.id, [](const Body* o, BodyId id) { return o->id < id; }) - live_.begin());
    live_.insert(live_.begin() + long(b.slot), &b);
    fixed_.insert(fixed_.begin() + long(b.slot), b.isFixed());
    boxes_.insert(boxes_.begin() + long(b.slot), Box{});
    b.aabbShape = nullptr;   // (its box is not worked out: updateAabb)
    for (uint32_t k = b.slot + 1; k < live_.size(); ++k) live_[k]->slot = k;
}

void World::delist(Body& b) {
    live_.erase(live_.begin() + long(b.slot));
    fixed_.erase(fixed_.begin() + long(b.slot));
    boxes_.erase(boxes_.begin() + long(b.slot));
    for (uint32_t k = b.slot; k < live_.size(); ++k) live_[k]->slot = k;
}

void World::removeBody(BodyId id) {
    if (Body* b = body(id)) delist(*b);
    else if (!suspendedBodies_.erase(id)) return;
    clearBodyContacts(id);
    std::erase_if(hinges_, [id](const auto& entry) {
        return entry.first == id || entry.second.parent == id;
    });
    std::erase_if(pointToPaths_, [id](const auto& joint) {
        const auto& data = joint.second;
        return data.pointBody == id || data.pathBody == id;
    });
    bodies_[id].reset();
}

void World::suspendBody(BodyId id) {
    if (!body(id)) return;
    clearBodyContacts(id);
    const auto usesBody = [id](const auto& key) { return key[0] == id || key[1] == id; };
    std::erase_if(usedKeys_, usesBody);
    std::erase_if(lastImpulse_, [&usesBody](const auto& entry) { return usesBody(entry.first); });
    delist(*bodies_[id]);
    suspendedBodies_.emplace(id, std::move(bodies_[id]));
}

void World::restoreBody(BodyId id, const Transform& pose) {
    auto suspended = suspendedBodies_.extract(id);
    if (suspended.empty()) return;
    bodies_[id] = std::move(suspended.mapped());
    enlist(*bodies_[id]);
    setTransform(id, pose);
}

void World::clearBodyContacts(BodyId id) {
    manifolds_.erase(std::remove_if(manifolds_.begin(), manifolds_.end(), [&](const Manifold& m) { return m.a == id || m.b == id; }), manifolds_.end());
    std::erase_if(pairFilterResults_, [id](const auto& result) {
        return result.first.first == id || result.first.second == id;
    });
}

PointToPathId World::addPointToPath(const PointToPathCinfo& data) {
    if (data.pointBody == data.pathBody || !body(data.pointBody) || !body(data.pathBody))
        return kNoPointToPath;
    const PointToPathId id = nextPointToPath_++;
    pointToPaths_.emplace(id, data);
    return id;
}

void World::setPointToPathSegment(PointToPathId id, const Vec3& start, const Vec3& end) {
    const auto it = pointToPaths_.find(id);
    if (it == pointToPaths_.end()) return;
    it->second.start = start;
    it->second.end = end;
}

BodyId World::findBody(const std::string& name) const {
    for (const Body* b : live_)
        if (b->name == name) return b->id;
    return kNoBody;
}
size_t World::bodyCount() const { return live_.size(); }

void World::updateAabb(Body& b) const {
    if (b.shape && b.aabbShape == b.shape.get() && !std::memcmp(&b.aabbXf, &b.xf, sizeof b.xf)) return;
    b.aabbShape = b.shape.get(), b.aabbXf = b.xf;
    b.aabb = b.shape ? b.shape->aabb(b.xf, ci_.collisionTolerance) : Aabb{};
    boxes_[b.slot] = {{b.aabb.lo.x, b.aabb.lo.y, b.aabb.lo.z, 0}, {b.aabb.hi.x, b.aabb.hi.y, b.aabb.hi.z, 0}};
}

// ---- setters ----------------------------------------------------------------------------------------------------
void World::setPosition(BodyId id, const Vec3& p) {
    if (Body* b = body(id)) {
        b->xf.t = p, b->com = b->xf.apply(b->comLocal), b->com0 = b->com;
        updateAabb(*b), activate(id);
    }
}
void World::setRotation(BodyId id, const Quat& q) {
    if (Body* b = body(id)) {
        b->xf.r = normalized(q), b->com = b->xf.apply(b->comLocal), b->rot0 = b->xf.r;
        updateAabb(*b), activate(id);
    }
}
void World::setTransform(BodyId id, const Transform& xf) {
    if (Body* b = body(id)) {
        b->xf = {normalized(xf.r), xf.t}, b->com = b->xf.apply(b->comLocal), b->com0 = b->com, b->rot0 = b->xf.r;
        updateAabb(*b), activate(id);
    }
}
void World::setLinearVelocity(BodyId id, const Vec3& v) {
    if (Body* b = body(id); b && !b->isFixed()) b->linVel = v, activate(id);
}
void World::setAngularVelocity(BodyId id, const Vec3& w) {
    if (Body* b = body(id); b && !b->isFixed()) b->angVel = w, activate(id);
}
void World::applyLinearImpulse(BodyId id, const Vec3& j) {
    if (Body* b = body(id); b && b->isDynamic()) b->linVel += j * b->invMass, activate(id);
}
void World::applyPointImpulse(BodyId id, const Vec3& j, const Vec3& p) {
    if (Body* b = body(id); b && b->isDynamic()) {
        b->linVel += j * b->invMass;
        b->angVel += b->invInertiaWorld() * cross(p - b->com, j);
        activate(id);
    }
}
void World::applyForce(BodyId id, float dt, const Vec3& f) { applyLinearImpulse(id, f * dt); }
void World::setMotionType(BodyId id, MotionType m) {
    if (Body* b = body(id)) {
        const bool wasDyn = b->isDynamic();
        b->motion = m;
        fixed_[b->slot] = b->isFixed();
        if (!b->isDynamic()) {
            // like Havok's stored dynamic motion: switching back to dynamic restores the mass properties
            if (wasDyn) b->savedInvMass = b->invMass, b->savedInvInertia = b->invInertiaLocal, b->invMass = 0, b->invInertiaLocal = {};
            if (b->isFixed()) b->linVel = {}, b->angVel = {};
        } else if (!wasDyn && b->invMass == 0)
            b->invMass = b->savedInvMass, b->invInertiaLocal = b->savedInvInertia;
        b->active = !b->isFixed();
    }
}
void World::setMass(BodyId id, float mass) {
    if (Body* b = body(id); b && b->isDynamic() && mass > 0) {
        const float s = b->invMass > 0 ? (1 / mass) / b->invMass : 1;
        b->invMass = 1 / mass, b->invInertiaLocal *= s;
    }
}
void World::setFriction(BodyId id, float f) { if (Body* b = body(id)) b->material.friction = f; }
void World::setRestitution(BodyId id, float r) { if (Body* b = body(id)) b->material.restitution = r; }
void World::setFilterInfo(BodyId id, uint32_t info) { if (Body* b = body(id)) b->filterInfo = info; }
void World::setGravityFactor(BodyId id, float f) { if (Body* b = body(id)) b->gravityFactor = f; }
void World::setCenterOfMassLocal(BodyId id, const Vec3& local) {
    if (Body* b = body(id)) {
        b->comLocal = local;
        b->com = b->xf.apply(local);
        b->com0 = b->com;
    }
}
void World::setMaxVelocities(BodyId id, float maxLinear, float maxAngular) {
    if (Body* b = body(id)) b->maxLinVel = maxLinear, b->maxAngVel = maxAngular;
}
void World::applyHardKeyFrame(BodyId id, const Vec3& pos, const Quat& rot, float invDt) {
    Body* b = body(id);
    if (!b) return;
    const Vec3 targetCom = Transform{rot, pos}.apply(b->comLocal);
    b->linVel = (targetCom - b->com) * invDt;
    Quat dq = rot * conj(b->xf.r);
    if (dq.w < 0) dq = {-dq.x, -dq.y, -dq.z, -dq.w};
    const float s = len(dq.v());
    b->angVel = s > 1e-9f ? dq.v() * (2 * std::atan2(s, dq.w) / s * invDt) : Vec3{};
    activate(id);
}
void World::activate(BodyId id) {
    if (Body* b = body(id); b && !b->isFixed() && !b->active) {
        b->active = true, b->inactiveFrames[0] = b->inactiveFrames[1] = 0;
        b->deactRefPos = b->com, b->deactRefRot = b->xf.r;
    } else if (b)
        b->inactiveFrames[0] = b->inactiveFrames[1] = 0;
}
void World::deactivate(BodyId id) {
    if (Body* b = body(id); b && !b->isFixed()) b->active = false, b->linVel = {}, b->angVel = {};
}

void World::setLimitedHinge(BodyId parentId, BodyId childId, const Vec3& pivot, const Vec3& direction,
                            float maxAngle, float stiffness, float damping) {
    const Body* parent = body(parentId);
    const Body* child = body(childId);
    if (!parent || !child || parent == child || !child->isDynamic() || len2(direction) <= 1e-8f) return;
    const Vec3 axis = normalized(direction);
    const Vec3 side = perpendicular(axis);
    hinges_.insert_or_assign(childId, Hinge{
        parentId, parent->xf.applyInv(pivot), child->xf.applyInv(pivot),
        rotateInv(parent->xf.r, axis), rotateInv(child->xf.r, axis),
        rotateInv(parent->xf.r, side), rotateInv(child->xf.r, side),
        maxAngle, stiffness, damping
    });
    activate(childId);
    if (parent->isDynamic()) activate(parentId);
}

// ---- step -------------------------------------------------------------------------------------------------------
void World::stepFrame(float frameDt) {
    if (!(frameDt >= 1e-5f)) return;
    const double ratio = double(frameDt) / 0.06666667014360428;
    uint32_t n = uint32_t(ratio);
    if (1e-5 < double(float(ratio) - float(n))) ++n;
    const float h = float(double(float(double(frameDt) / double(n))) + 1e-5);
    float rem = frameDt;
    while (rem > 0) {
        const float s = h <= rem ? h : rem;
        step(s);
        rem = float(rem - s);
    }
}

void World::step(float dt) {
    if (dt <= 0) return;
    ++steps_;
    integrate(dt);
    collide();
    if (ci_.continuous) continuousToi(dt);
    if (ci_.enableDeactivation) updateDeactivation(dt);
    fireTriggers();
}

namespace {
inline float invDt(float dt) { return 1 / dt; }
constexpr float kMaxRecoverySpeed = 1.0f;  // m/s, Havok's gentle push-out of deep penetrations (RPCS3 sr1c spawn)
Quat integrateRotation(const Quat& rotation, Vec3 velocity, float dt) {
    const Vec3 w = velocity * (0.5f * dt);
    const Quat dq = Quat{w.x, w.y, w.z, 0} * rotation;
    return normalized(Quat{rotation.x + dq.x, rotation.y + dq.y, rotation.z + dq.z, rotation.w + dq.w});
}
std::array<uint32_t, 5> pointKey(const World::Manifold& m, size_t i) {
    const ContactPoint& p = m.points[i];
    return {m.a, m.b, p.keyA, p.keyB == 0xFFFFFFFFu ? uint32_t(i) : p.keyB,
            m.compoundB ? uint32_t(i) : 0u};
}
struct Row {
    Body* a;
    Body* b;
    Vec3 n, ra, rb;       // direction (from B to A), lever arms from the centres of mass
    Vec3 iaRa, ibRb;      // inverse inertia * (r x n)
    float invEff = 0;
    float target = 0;     // wanted relative velocity along n
    float acc = 0;        // accumulated impulse
    float vn0 = 0;
    float rest = 0;       // an impact's bounce velocity (new point approaching faster than the resting velocity)
    float dist = 0;       // the contact distance (virtual: advanced by the substeps)
    bool fresh = true;    // a contact point that did not exist at the last step
    float total = 0;      // normal impulse over all substeps
    std::array<uint32_t, 5> key{};
};
inline float relVel(const Row& r) {
    float v = dot(r.n, r.a->linVel) + dot(cross(r.ra, r.n), r.a->angVel);
    if (r.b) v -= dot(r.n, r.b->linVel) + dot(cross(r.rb, r.n), r.b->angVel);
    return v;
}
inline void applyRow(Row& r, float j) {
    if (r.a->isDynamic() && r.a->active) r.a->linVel += r.n * (j * r.a->invMass), r.a->angVel += r.iaRa * j;
    if (r.b && r.b->isDynamic() && r.b->active) r.b->linVel -= r.n * (j * r.b->invMass), r.b->angVel -= r.ibRb * j;
}
Row makeRow(Body* a, Body* b, const Vec3& n, const Vec3& pa, const Vec3& pb, const Mat3& ia, const Mat3& ib) {
    Row r;
    r.a = a, r.b = b, r.n = n, r.ra = pa - a->com, r.rb = b ? pb - b->com : Vec3{};
    const bool da = a->isDynamic() && a->active, db = b && b->isDynamic() && b->active;
    float k = 0;
    if (da) {
        r.iaRa = ia * cross(r.ra, n);
        k += a->invMass + dot(cross(r.ra, n), r.iaRa);
    }
    if (db) {
        r.ibRb = ib * cross(r.rb, n);
        k += b->invMass + dot(cross(r.rb, n), r.ibRb);
    }
    r.invEff = k > 0 ? 1 / k : 0;
    return r;
}
Row makeRow(Body* a, Body* b, const Vec3& n, const Vec3& p, const Mat3& ia, const Mat3& ib) {
    return makeRow(a, b, n, p, p, ia, ib);
}
struct PathRows {
    std::array<Row, 4> rows;
};

struct AngularRow {
    Vec3 axis, inertiaA, inertiaB;
    float invEff;

    AngularRow(const Vec3& direction, const Mat3& ia, const Mat3& ib)
        : axis(direction), inertiaA(ia * axis), inertiaB(ib * axis) {
        const float effective = dot(axis, inertiaA + inertiaB);
        invEff = effective > 0 ? 1 / effective : 0;
    }
    float velocity(const Body& a, const Body& b) const {
        return dot(axis, a.angVel - b.angVel);
    }
    void apply(Body& a, Body& b, float impulse) const {
        a.angVel += inertiaA * impulse;
        b.angVel -= inertiaB * impulse;
    }
};

struct HingeRows {
    Body& child;
    Body& parent;
    AngularRow motor, align1, align2;
    std::array<Row, 3> pivot;
    float angle, error1, error2;
    float limit, stiffness, damping;

    void solve(float h, float recovery, float velocityDamping) {
        float speed = motor.velocity(child, parent);
        motor.apply(child, parent, -h * (stiffness * angle + damping * speed));
        speed = motor.velocity(child, parent);
        const float bound = std::clamp(angle + speed * h, -limit, limit);
        if (bound != angle + speed * h)
            motor.apply(child, parent, ((bound - angle) / h - speed) * motor.invEff);
        align1.apply(child, parent, (-error1 * recovery - align1.velocity(child, parent)) * align1.invEff);
        align2.apply(child, parent, (-error2 * recovery - align2.velocity(child, parent)) * align2.invEff);
        for (Row& row : pivot)
            applyRow(row, (-row.dist * recovery - relVel(row)) * row.invEff * velocityDamping);
    }

    void advance(float h) {
        angle += motor.velocity(child, parent) * h;
        error1 += align1.velocity(child, parent) * h;
        error2 += align2.velocity(child, parent) * h;
        for (Row& row : pivot) row.dist += relVel(row) * h;
    }
};

Mat3 solverInertia(const Body& body) {
    return body.isDynamic() ? body.invInertiaWorld() : Mat3{{{0, 0, 0}, {0, 0, 0}, {0, 0, 0}}};
}

struct ManifoldRows {
    size_t first, count;       // normal rows
    Row t1, t2;                // friction at the centre
    Row twist;                 // angular friction about n (2+ points)
    bool hasTwist = false;
    float mu, twistArm = 0;
    float prevN = 0;           // the group's normal impulse at the last step (Havok's friction limit)
    size_t manifold;
};
}  // namespace

void World::integrate(float dt) {
    static thread_local std::vector<Body*> moving;   // the bodies that are not fixed
    moving.clear();
    for (size_t k = 0; k < live_.size(); ++k)
        if (!fixed_[k]) moving.push_back(live_[k]);
    for (Body* bp : moving) bp->com0 = bp->com, bp->rot0 = bp->xf.r;
    // the contact points this step solves: the next collide's points not among them are new (restitution)
    usedKeys_.clear();
    for (const auto& m : manifolds_)
        for (size_t i = 0; i < m.points.size(); ++i) usedKeys_.push_back(pointKey(m, i));
    std::sort(usedKeys_.begin(), usedKeys_.end());
    // constraints from the last collide
    static thread_local std::vector<Row> rows;
    static thread_local std::vector<size_t> rowPoint;  // the manifold point of each normal row
    static thread_local std::vector<ManifoldRows> mrows;
    static thread_local std::vector<std::vector<size_t>> groups;
    rows.clear(), rowPoint.clear(), mrows.clear();
    for (size_t mi = 0; mi < manifolds_.size(); ++mi) {
        const Manifold& m = manifolds_[mi];
        Body* a = body(m.a);
        Body* b = body(m.b);
        if (!a || !b || m.points.empty() || m.disabled) continue;
        if (a->trigger || b->trigger || a->material.responseType != 1 || b->material.responseType != 1) continue;
        const bool da = a->isDynamic() && a->active, db = b->isDynamic() && b->active;
        if (!da && !db) continue;
        const Mat3 ia = a->invInertiaWorld(), ib = b->invInertiaWorld();
        // points with (nearly) the same normal share one friction constraint at their centre; a body touching
        // several differently oriented surfaces (mesh triangles at an angle) gets one per surface
        size_t groupCount = 0;
        for (size_t i = 0; i < m.points.size(); ++i) {
            bool placed = false;
            for (size_t k = 0; k < groupCount; ++k)
                if (auto& g = groups[k]; dot(m.points[g[0]].normal, m.points[i].normal) > 0.9995f) g.push_back(i), placed = true;
            if (placed) continue;
            if (groups.size() == groupCount) groups.emplace_back();
            groups[groupCount].clear();
            groups[groupCount++].push_back(i);
        }
        for (size_t group = 0; group < groupCount; ++group) {
            const auto& g = groups[group];
            ManifoldRows mr;
            mr.first = rows.size(), mr.count = g.size(), mr.mu = m.friction, mr.manifold = mi;
            float dmin = 1e30f;
            for (size_t i : g) {
                const ContactPoint& cp = m.points[i];
                Row r = makeRow(a, b, cp.normal, cp.position, ia, ib);
                r.vn0 = relVel(r);
                r.dist = cp.distance;
                r.key = pointKey(m, i);
                // restitution only for a point new this step that approaches faster than the resting velocity
                // (measured: a persistent contact hit at 3.3 m/s does not bounce); the bounce velocity is e x the
                // approach at the start of the step, held through the substeps (the best fit over the captures; one
                // free drop onto the floor under 191 m/s^2 bounces higher in the game, 5.18 m/s for e x 6.38 = 2.55)
                if (cp.fresh && -r.vn0 > ci_.contactRestingVelocity) r.rest = -m.restitution * r.vn0;
                // Havok's friction limit: mu times the normal impulse this point took at the last step
                if (auto it = std::lower_bound(lastImpulse_.begin(), lastImpulse_.end(), r.key, [](const auto& e, const PointKey& k) { return e.first < k; });
                    it != lastImpulse_.end() && it->first == r.key)
                    mr.prevN += it->second;
                rows.push_back(r);
                rowPoint.push_back(i);
                dmin = std::min(dmin, cp.distance);
            }
            // friction acts at the centre of the touching points (speculative ones further than 1 cm are left out)
            Vec3 centre;
            int nc = 0;
            for (size_t i : g)
                if (m.points[i].distance <= dmin + 0.01f) centre += m.points[i].position, ++nc;
            centre = centre / float(nc);
            const Vec3 n = m.points[g[0]].normal;
            const Vec3 t1 = perpendicular(n), t2 = cross(n, t1);
            mr.t1 = makeRow(a, b, t1, centre, ia, ib);
            mr.t2 = makeRow(a, b, t2, centre, ia, ib);
            if (nc >= 2) {
                mr.hasTwist = true;
                for (size_t i : g)
                    if (m.points[i].distance <= dmin + 0.01f) mr.twistArm += len(m.points[i].position - centre);
                mr.twistArm /= float(nc);
                Row tw;
                tw.a = a, tw.b = b, tw.n = n;
                float k = 0;
                if (da) tw.iaRa = ia * n, k += dot(n, tw.iaRa);
                if (db) tw.ibRb = ib * n, k += dot(n, tw.ibRb);
                tw.invEff = k > 0 ? 1 / k : 0;
                mr.twist = tw;
            }
            mrows.push_back(mr);
        }
    }
    std::vector<PathRows> paths;
    for (const auto& [id, data] : pointToPaths_) {
        Body* a = body(data.pointBody);
        Body* b = body(data.pathBody);
        if (!a || !b) continue;
        if ((!a->isDynamic() || !a->active) && (!b->isDynamic() || !b->active)) continue;
        const Vec3 pivot = a->xf.apply(data.pivot);
        const Vec3 start = b->xf.apply(data.start), end = b->xf.apply(data.end);
        const float length = len(end - start);
        const Vec3 tangent = length > 1e-6f ? (end - start) / length : rotate(b->xf.r, {0, 0, 1});
        const float along = dot(pivot - start, tangent);
        const float pathPosition = std::clamp(along, 0.0f, length);
        const Vec3 closest = start + tangent * pathPosition;
        const Vec3 normal = perpendicular(tangent), binormal = cross(tangent, normal);
        const Mat3 ia = a->invInertiaWorld(), ib = b->invInertiaWorld();
        PathRows& path = paths.emplace_back();
        path.rows[0] = makeRow(a, b, normal, pivot, closest, ia, ib);
        path.rows[1] = makeRow(a, b, binormal, pivot, closest, ia, ib);
        path.rows[2] = makeRow(a, b, tangent, pivot, start, ia, ib);
        path.rows[3] = makeRow(a, b, -tangent, pivot, end, ia, ib);
        path.rows[0].dist = dot(pivot - closest, normal);
        path.rows[1].dist = dot(pivot - closest, binormal);
        path.rows[2].dist = along;
        path.rows[3].dist = length - along;
    }
    // Bodies in no constraint integrate in one go (v += g dt, x += v dt: exact against free falls in the
    // captures). Bodies in contact go through Havok's stepped solver: solverIterations substeps of h = dt / n,
    // each applying gravity for h, solving every contact once (solverMicrosteps passes) against its distance
    // advanced by the substeps so far (a gap may close within the substep, a penetration recovers by tau), and
    // the position moves by the average of the substeps' velocities (measured: a contact that turns the ball
    // mid-step moves it along a path between the old and new velocities).
    const int S = std::max(1, ci_.solverIterations);
    const float h = dt / float(S), invH = 1 / h;
    // (by the bodies' slots)
    static thread_local std::vector<uint8_t> inSolver;
    static thread_local std::vector<Body*> solved;   // the bodies of the rows, each once
    inSolver.assign(live_.size(), 0), solved.clear();
    const auto solves = [](Body* b) {
        if (b && !inSolver[b->slot]) inSolver[b->slot] = 1, solved.push_back(b);
    };
    for (const auto& r : rows) solves(r.a), solves(r.b);
    std::vector<HingeRows> hingeRows;
    hingeRows.reserve(hinges_.size());
    for (const auto& [childId, joint] : hinges_) {
        Body* childBody = body(childId);
        Body* parentBody = body(joint.parent);
        if (!childBody || !parentBody) continue;
        Body& child = *childBody;
        Body& parent = *parentBody;
        if (!child.isDynamic() || (!child.active && !parent.active)) continue;
        if (!child.active) activate(childId);
        if (parent.isDynamic() && !parent.active) activate(joint.parent);
        solves(&child), solves(&parent);

        const Vec3 axis = rotate(parent.xf.r, joint.parentAxis);
        const Vec3 side = rotate(parent.xf.r, joint.parentSide);
        const Vec3 across = cross(axis, side);
        const Vec3 childSide = rotate(child.xf.r, joint.childSide);
        const Vec3 alignment = cross(axis, rotate(child.xf.r, joint.childAxis));
        const Vec3 pointA = child.xf.apply(joint.childPivot);
        const Vec3 pointB = parent.xf.apply(joint.parentPivot);
        const Mat3 ia = solverInertia(child), ib = solverInertia(parent);
        std::array<Row, 3> pivot{
            makeRow(&child, &parent, {1, 0, 0}, pointA, pointB, ia, ib),
            makeRow(&child, &parent, {0, 1, 0}, pointA, pointB, ia, ib),
            makeRow(&child, &parent, {0, 0, 1}, pointA, pointB, ia, ib)
        };
        for (Row& row : pivot) row.dist = dot(pointA - pointB, row.n);
        hingeRows.push_back({child, parent, {axis, ia, ib}, {side, ia, ib}, {across, ia, ib}, pivot,
                             std::atan2(dot(childSide, across), dot(childSide, side)),
                             dot(alignment, side), dot(alignment, across),
                             joint.maxAngle, joint.stiffness, joint.damping});
    }
    for (const auto& path : paths) solves(path.rows[0].a), solves(path.rows[0].b);
    for (Body* bp : moving) {
        Body& b = *bp;
        if (!b.isDynamic() || !b.active) continue;
        if (!inSolver[b.slot]) b.linVel += ci_.gravity * (b.gravityFactor * dt);
        b.linVel *= std::max(0.0f, 1 - b.linearDamping * dt);
        b.angVel *= std::max(0.0f, 1 - b.angularDamping * dt);
    }
    auto angRel = [](const Row& r) { return dot(r.n, r.a->angVel) - (r.b ? dot(r.n, r.b->angVel) : 0); };
    auto angApply = [](Row& r, float j) {
        if (r.a->isDynamic() && r.a->active) r.a->angVel += r.iaRa * j;
        if (r.b && r.b->isDynamic() && r.b->active) r.b->angVel -= r.ibRb * j;
    };
    const float damp = ci_.solverDamp;
    const int micro = std::max(1, ci_.solverMicrosteps);
    static thread_local std::vector<Vec3> sumLin, sumAng;   // of the solved bodies
    sumLin.assign(live_.size(), Vec3{}), sumAng.assign(live_.size(), Vec3{});
    for (int sub = 0; sub < S; ++sub) {
        for (Body* b : solved)
            if (b->isDynamic() && b->active) b->linVel += ci_.gravity * (b->gravityFactor * h);
        for (auto& r : rows) {
            // penetration recovery: tau of the depth per step, at most kMaxRecoverySpeed (measured: a ball
            // placed 2.1 m deep in the floor moves out at 1.0 m/s, not tau * depth / dt = 38 m/s)
            float target = r.dist >= 0 ? -r.dist * invH : std::min(-r.dist * ci_.solverTau * invDt(dt), kMaxRecoverySpeed);
            target = std::min(target, ci_.maxConstraintViolation * invH);
            r.target = r.rest > 0 ? std::max(target, r.rest) : target;
            r.total += r.acc, r.acc = 0;
        }
        for (auto& path : paths) {
            for (size_t i = 0; i < path.rows.size(); ++i) {
                Row& r = path.rows[i];
                r.target = i < 2 || r.dist < 0 ? -r.dist * ci_.solverTau * invDt(dt) : -r.dist * invH;
                r.acc = 0;
            }
        }
        for (auto& mr : mrows) mr.t1.acc = mr.t2.acc = mr.twist.acc = 0;
        for (HingeRows& hinge : hingeRows) hinge.solve(h, ci_.solverTau / dt, damp);
        for (int it = 0; it < micro; ++it) {
            for (auto& path : paths) {
                for (size_t i = 0; i < path.rows.size(); ++i) {
                    Row& r = path.rows[i];
                    const float old = r.acc;
                    r.acc += damp * (r.target - relVel(r)) * r.invEff;
                    if (i >= 2) r.acc = std::max(r.acc, 0.0f);
                    applyRow(r, r.acc - old);
                }
            }
            for (auto& mr : mrows) {
                float sumN = 0;
                for (size_t i = mr.first; i < mr.first + mr.count; ++i) {
                    Row& r = rows[i];
                    const float vn = relVel(r);
                    const float j = damp * (r.target - vn) * r.invEff;
                    const float old = r.acc;
                    r.acc = std::max(0.0f, old + j);
                    applyRow(r, r.acc - old);
                    sumN += r.acc;
                }
                // 2D friction: a circular cone of mu * (the group's normal impulse at the last step), spread over
                // the substeps (measured: the friction impulse per step equals mu times the previous step's
                // normal impulse, whatever this step's length; a new contact has none, nor one that is not pushing
                // in this substep: a ball leaving a board's edge keeps its speed)
                const float lim = sumN > 0 ? mr.mu * mr.prevN / float(S) : 0.0f;
                const float v1 = relVel(mr.t1), v2 = relVel(mr.t2);
                float a1 = mr.t1.acc - v1 * mr.t1.invEff, a2 = mr.t2.acc - v2 * mr.t2.invEff;
                const float l2 = a1 * a1 + a2 * a2;
                if (l2 > lim * lim) {
                    const float s = lim / std::sqrt(l2);
                    a1 *= s, a2 *= s;
                }
                applyRow(mr.t1, a1 - mr.t1.acc), mr.t1.acc = a1;
                applyRow(mr.t2, a2 - mr.t2.acc), mr.t2.acc = a2;
                if (mr.hasTwist) {
                    const float tl = lim * mr.twistArm;
                    float a = mr.twist.acc - angRel(mr.twist) * mr.twist.invEff;
                    a = std::clamp(a, -tl, tl);
                    angApply(mr.twist, a - mr.twist.acc), mr.twist.acc = a;
                }
            }
        }
        for (Body* b : solved) sumLin[b->slot] += b->linVel, sumAng[b->slot] += b->angVel;
        for (auto& r : rows) r.dist += relVel(r) * h;
        for (HingeRows& hinge : hingeRows) hinge.advance(h);
        for (auto& path : paths)
            for (Row& r : path.rows) r.dist += relVel(r) * h;
    }
    lastImpulse_.clear();
    for (auto& r : rows) lastImpulse_.emplace_back(r.key, r.total + r.acc);
    std::stable_sort(lastImpulse_.begin(), lastImpulse_.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    size_t kept = 0;   // the same point from several rows is added up, in the rows' order
    for (size_t i = 0; i < lastImpulse_.size(); ++i) {
        if (kept && lastImpulse_[kept - 1].first == lastImpulse_[i].first) lastImpulse_[kept - 1].second += lastImpulse_[i].second;
        else lastImpulse_[kept++] = {lastImpulse_[i].first, 0.0f + lastImpulse_[i].second};
    }
    lastImpulse_.resize(kept);
    // clamp and integrate
    for (Body* bp : moving) {
        Body& b = *bp;
        if (!b.active) continue;
        const float lv = len(b.linVel), av = len(b.angVel);
        if (lv > b.maxLinVel) b.linVel *= b.maxLinVel / lv;
        if (av > b.maxAngVel) b.angVel *= b.maxAngVel / av;
        const bool avg = inSolver[b.slot];
        b.com += (avg ? sumLin[b.slot] * (1.0f / float(S)) : b.linVel) * dt;
        Vec3 wm = avg ? sumAng[b.slot] * (1.0f / float(S)) : b.angVel;
        if (const float am = len(wm); am > b.maxAngVel) wm *= am > 0 ? b.maxAngVel / am : 0.0f;  // (max 0: never turns)
        b.xf.r = integrateRotation(b.xf.r, wm, dt);
        b.xf.t = b.com - rotate(b.xf.r, b.comLocal);
    }
    if (onContact)
        for (const auto& mr : mrows) {
            const Manifold& m = manifolds_[mr.manifold];
            for (size_t i = 0; i < mr.count; ++i) {
                const Row& r = rows[mr.first + i];
                const ContactPoint& cp = m.points[rowPoint[mr.first + i]];
                onContact({m.a, m.b, cp.position, cp.normal, r.vn0, r.total + r.acc, cp.keyB});
            }
        }
    // (the disabled contacts: listed with the others, never solved)
    if (onContact)
        for (const auto& m : manifolds_) {
            if (!m.disabled) continue;
            const Body* a = body(m.a);
            const Body* b = body(m.b);
            if (!a || !b) continue;
            for (const ContactPoint& cp : m.points)
                onContact({m.a, m.b, cp.position, cp.normal, dot(cp.normal, a->linVel - b->linVel), 0, cp.keyB});
        }
}

bool World::canCollide(const Body& a, const Body& b) {
    if (&a == &b || !a.shape || !b.shape) return false;
    if (!a.isDynamic() && !b.isDynamic() && !a.trigger && !b.trigger) return false;
    if (a.isFixed() && b.isFixed()) return false;
    if (!a.active && !b.active) return false;
    if (!filter_.isCollisionEnabled(a.filterInfo, b.filterInfo)) return false;
    if (!onPairFilter) return true;
    const std::pair<BodyId, BodyId> ids = std::minmax(a.id, b.id);
    const auto [result, added] = pairFilterResults_.try_emplace(ids, true);
    if (added) result->second = onPairFilter(a, b);
    return result->second;
}

void World::collide() {
    for (size_t k = 0; k < live_.size(); ++k)
        if (!fixed_[k]) updateAabb(*live_[k]);
    std::erase_if(pairFilterResults_, [this](const auto& result) {
        const auto [a, b] = result.first;
        return !body(a)->aabb.overlaps(body(b)->aabb);
    });
    for (auto& m : manifolds_) spare_.push_back(std::move(m.points));
    manifolds_.clear();
    newTriggerOverlaps_.clear();
    // a trigger pair only feeds the overlaps onTrigger reports (it keeps no manifold and moves nothing): with no
    // listener (Sly 4 and the Hackpack ask their triggers with getClosestPoints instead) the trigger bodies take no
    // pairs, as a Havok trigger volume is its listener. Arabia's village had ~860 trigger pairs (triggers against the
    // overlapping fixed and keyframed meshes) per step: ~4 ms of every frame
    const bool triggers = bool(onTrigger);
    // The pairs whose boxes overlap, in the order of the ids. One of a pair that can collide is dynamic or a trigger
    // (canCollide), so only those are tested against all.
    pairs_.clear();
    auto seeks = [](const Body& b) { return b.isDynamic() || b.trigger; };
    for (uint32_t i = 0; i < live_.size(); ++i) {
        const Body& a = *live_[i];
        if (!seeks(a) || (!triggers && a.trigger)) continue;
        overlapping(a.aabb, [&](uint32_t j) {
            if (j == i || (fixed_[i] && fixed_[j])) return;
            const Body& b = *live_[j];
            if (!triggers && b.trigger) return;
            if (j < i && seeks(b)) return;   // once, at the lower
            pairs_.emplace_back(std::min(a.id, b.id), std::max(a.id, b.id));
        });
    }
    std::sort(pairs_.begin(), pairs_.end());
    for (const auto& [i, j] : pairs_) {
        Body *a = body(i), *b = body(j);
        if (!a || !b || !canCollide(*a, *b)) continue;
        // A = the dynamic (or the moving) one
        if (b->isDynamic() && !a->isDynamic()) collidePair(*b, *a);
        else if (a->shape->type == ShapeType::Mesh && b->shape->type != ShapeType::Mesh) collidePair(*b, *a);
        else collidePair(*a, *b);
    }
    for (auto& m : manifolds_)
        for (size_t i = 0; i < m.points.size(); ++i)
            m.points[i].fresh = !std::binary_search(usedKeys_.begin(), usedKeys_.end(), pointKey(m, i));
}

namespace {
constexpr uint32_t kNoShapeKey = 0xFFFFFFFFu;

template <class Visit>
void visitConvex(const Shape& shape, const Transform& xf, Visit&& visit) {
    if (shape.convex()) {
        visit(static_cast<const ConvexShape&>(shape), xf, kNoShapeKey);
    } else if (shape.type == ShapeType::Compound) {
        const auto& compound = static_cast<const CompoundShape&>(shape);
        for (uint32_t i = 0; i < compound.children.size(); ++i) {
            const auto& child = compound.children[i];
            visit(*child.shape, xf * child.local, i);
        }
    }
}

// touchOnly: the caller wants only whether a point touches (a trigger pair: collidePair keeps no manifold for it), so
// the mesh's remaining triangles are skipped once one touches; the touching answer stays the same
// (m: an empty manifold, whose points' memory may come from the last collide; pts: scratch)
void buildManifold(World::Manifold& m, std::vector<ContactPoint>& pts, const Body& a, const Body& b,
                   const ConvexShape& ca, const Transform& xa, const ConvexShape* cb, const Transform& xb, float tol,
                   bool touchOnly = false) {
    m.a = a.id, m.b = b.id;
    m.friction = std::sqrt(a.material.friction * b.material.friction);
    m.restitution = std::sqrt(a.material.restitution * b.material.restitution);
    if (cb) {
        convexManifold(ca, xa, *cb, xb, tol, pts);
        m.points.assign(pts.begin(), pts.end());
        m.friction = ufloat8Round(m.friction);  // a contact point's friction is an hkUFloat8 (bphys.h)
        m.restitution = restitutionRound(m.restitution);
    } else {
        const auto& mesh = static_cast<const MeshShape&>(*b.shape);
        // A in the mesh's space
        const Transform rel = xb.inverse() * xa;
        const Aabb q = ca.aabb(rel, tol);
        float fsum = 0, rsum = 0;
        int nmat = 0;
        bool touched = false;
        mesh.query(q, [&](uint32_t t) {
            if (touched) return;
            const TriangleShape tri = mesh.triangle(t);
            convexManifold(ca, rel, tri, Transform{}, tol, pts);
            if (pts.empty()) return;
            // welding (the data's weldingInfo: MeshShape::weldNormal)
            const Vec3 fn = mesh.faceNormal(t);
            for (auto& p : pts) {
                if (dot(p.normal, fn) < 0) continue;  // the back side: one-sided like the game's anticlockwise welding
                const Vec3 n = mesh.weldNormal(t, p.position - p.normal * mesh.radius, p.normal);
                ContactPoint w = p;
                if (ca.type == ShapeType::Sphere && n == fn && !(p.normal == fn)) {
                    // a sphere welded onto the face: the face's contact under the centre (plane distance); when the
                    // centre is not over this triangle, a coplanar neighbour owns the contact
                    bool over = true;
                    for (int e = 0; e < 3; ++e)
                        if (dot(cross(tri.v[(e + 1) % 3] - tri.v[e], fn), rel.t - tri.v[e]) > 1e-5f) over = false;
                    if (!over) continue;
                    const float pd = dot(rel.t - tri.v[0], fn);
                    w.distance = pd - ca.radius - mesh.radius;
                    w.position = rel.t - fn * (pd - mesh.radius);
                }
                w.normal = rotate(xb.r, n);
                w.position = xb.apply(w.position);
                w.keyB = t;
                m.points.push_back(w);
                if (touchOnly && w.distance <= 0) touched = true;
            }
            if (t < mesh.triMaterial.size() && mesh.triMaterial[t] != 0xFFFF && mesh.triMaterial[t] < mesh.materials.size()) {
                fsum += mesh.materials[mesh.triMaterial[t]].friction, rsum += mesh.materials[mesh.triMaterial[t]].restitution, ++nmat;
            }
        });
        if (nmat) {
            m.friction = std::sqrt(a.material.friction * fsum / float(nmat));
            m.restitution = std::sqrt(a.material.restitution * rsum / float(nmat));
        }
        m.friction = ufloat8Round(m.friction), m.restitution = restitutionRound(m.restitution);
        // the same point from several triangles (a welded sphere on a shared edge / corner) counts once
        for (size_t i = 0; i < m.points.size(); ++i)
            for (size_t j = i + 1; j < m.points.size();)
                if (len2(m.points[i].position - m.points[j].position) < 1e-6f && dot(m.points[i].normal, m.points[j].normal) > 0.9999f) {
                    if (m.points[j].distance < m.points[i].distance) m.points[i] = m.points[j];
                    m.points.erase(m.points.begin() + long(j));
                } else
                    ++j;
    }
}
}  // namespace

void World::collidePair(Body& a, Body& b) {
    const float tolerance = ci_.collisionTolerance;
    const bool trigger = a.trigger || b.trigger;
    bool touching = false;
    const size_t first = manifolds_.size();
    const auto perConvexA = [&](const ConvexShape& ca, const Transform& xa, uint32_t keyA) {
        const auto collect = [&](const ConvexShape* cb, const Transform& xb, uint32_t keyB) {
            if (trigger && touching) return;  // a trigger pair's answer is already known
            Manifold m;
            // (reuses the last collide's memory)
            if (!spare_.empty()) m.points = std::move(spare_.back()), m.points.clear(), spare_.pop_back();
            struct Return {
                World& w;
                Manifold& m;
                ~Return() { if (m.points.capacity()) w.spare_.push_back(std::move(m.points)); }
            } giveBack{*this, m};
            buildManifold(m, points_, a, b, ca, xa, cb, xb, tolerance, trigger);
            if (m.points.empty()) return;
            if (trigger) {
                touching |= std::any_of(m.points.begin(), m.points.end(),
                                       [](const ContactPoint& p) { return p.distance <= 0; });
                return;
            }
            m.compoundB = keyB != kNoShapeKey;
            for (auto& p : m.points) {
                p.keyA = keyA;
                if (cb) p.keyB = keyB;
            }
            manifolds_.push_back(std::move(m));
        };
        if (b.shape->type == ShapeType::Mesh) {
            collect(nullptr, b.xf, kNoShapeKey);
        } else {
            visitConvex(*b.shape, b.xf, [&](const ConvexShape& cb, const Transform& xb, uint32_t keyB) {
                collect(&cb, xb, keyB);
            });
        }
    };
    if (a.shape->type == ShapeType::Mesh) {
        // a moving mesh (a dynamic body whose collision is a triangle mesh: Sly 4's barrels and chairs): its triangles
        // near B, each as a convex triangle (hkpBvTreeAgent: the bv-tree's children against the other shape)
        const auto& mesh = static_cast<const MeshShape&>(*a.shape);
        mesh.query(b.shape->aabb(a.xf.inverse() * b.xf, tolerance), [&](uint32_t t) {
            if (trigger && touching) return;
            const TriangleShape tri = mesh.triangle(t);
            perConvexA(tri, a.xf, t);
        });
    } else {
        visitConvex(*a.shape, a.xf, perConvexA);
    }
    if (touching)
        newTriggerOverlaps_.emplace_back(a.trigger ? a.id : b.id, a.trigger ? b.id : a.id);
    if (first == manifolds_.size()) return;
    if (onContactDisable && onContactDisable(a, b)) {
        for (size_t i = first; i < manifolds_.size(); ++i)
            manifolds_[i].disabled = true;
        return;
    }
    if (a.active && !b.active && b.isDynamic()) activate(b.id);
    if (b.active && !a.active && a.isDynamic()) activate(a.id);
}

namespace {
struct SweptBody {
    Vec3 centre, displacement, localCentre;
    Quat startRotation, endRotation;
    float angularTravel;

    explicit SweptBody(const Body& body, float start = 0)
        : centre(body.com0), displacement(body.com - body.com0), localCentre(body.comLocal),
          startRotation(body.rot0), endRotation(body.xf.r) {
        if (dot(startRotation.v(), endRotation.v()) + startRotation.w * endRotation.w < 0)
            endRotation = {-endRotation.x, -endRotation.y, -endRotation.z, -endRotation.w};
        startRotation = rotationAt(start);
        centre += displacement * start;
        displacement *= 1 - start;
        // Bound the angular speed of the normalized quaternion interpolation.
        const auto distance = [](const Quat& a, const Quat& b) {
            return std::hypot(len(a.v() - b.v()), a.w - b.w);
        };
        const Quat opposite{-endRotation.x, -endRotation.y, -endRotation.z, -endRotation.w};
        angularTravel = 4 * distance(startRotation, endRotation) / distance(startRotation, opposite);
    }

    Quat rotationAt(float t) const {
        return normalized(Quat{std::lerp(startRotation.x, endRotation.x, t),
                               std::lerp(startRotation.y, endRotation.y, t),
                               std::lerp(startRotation.z, endRotation.z, t),
                               std::lerp(startRotation.w, endRotation.w, t)});
    }

    Transform at(float t) const {
        const Quat rotation = rotationAt(t);
        return {rotation, centre + displacement * t - rotate(rotation, localCentre)};
    }

    float radius(const Shape& shape, const Transform& local) const {
        if (shape.type == ShapeType::Sphere) return len(local.t - localCentre);
        const auto extent = shape.aabb({local.r, local.t - localCentre}, 0);
        return len(vmax(vabs(extent.lo), vabs(extent.hi)));
    }

    Aabb bounds(const Shape& shape) const {
        if (angularTravel == 0) {
            Aabb box = shape.aabb(at(0), 0);
            box.add(shape.aabb(at(1), 0));
            return box;
        }
        Aabb box;
        box.add(centre);
        box.add(centre + displacement);
        box.expand(radius(shape, {}) + (shape.type == ShapeType::Sphere ? shape.radius : 0));
        return box;
    }

    Aabb localBounds(const Aabb& swept) const {
        if (angularTravel == 0) {
            Aabb box = transformAabb(swept, at(0).inverse());
            box.add(transformAabb(swept, at(1).inverse()));
            return box;
        }
        const Vec3 start = vmax(vabs(swept.lo - centre), vabs(swept.hi - centre));
        const Vec3 end = vmax(vabs(swept.lo - centre - displacement), vabs(swept.hi - centre - displacement));
        Aabb box{localCentre, localCentre};
        box.expand(len(vmax(start, end)));
        return box;
    }
};

bool predictiveBulletCast(const ConvexShape& a, const SweptBody& motionA, const Transform& localA,
                          const ConvexShape& b, const SweptBody& motionB, const Transform& localB,
                          float allowedDepth, bool fixed, float& fraction, ContactPoint& hit) {
    ContactPoint point;
    if (!closestPoint(a, motionA.at(0) * localA, b, motionB.at(0) * localB, 1e30f, point)) return false;
    // FUN_00880b48 and FUN_008cae28: Bullet pairs select the higher quality
    // against fixed bodies (20 TOIs), and the usual continuous quality (4) against keyframes.
    const float minDepth = fixed ? -0.4f : -0.5f;
    const float nextMin = fixed ? -0.6f / 19 : -0.5f / 3;
    const float toiDepth = fixed ? -0.2f : -0.25f;
    const float nextToi = fixed ? -0.42f / 19 : -0.35f / 3;
    const float minimum = std::min(allowedDepth * minDepth, point.distance + allowedDepth * nextMin);
    const float target = std::min(allowedDepth * toiDepth, point.distance + allowedDepth * nextToi);
    const Vec3 relativeTravel = motionA.displacement - motionB.displacement;
    const float rotationTravel = (motionA.angularTravel > 0 ? motionA.angularTravel * motionA.radius(a, localA) : 0) +
                                 (motionB.angularTravel > 0 ? motionB.angularTravel * motionB.radius(b, localB) : 0);
    if (point.distance + dot(relativeTravel, point.normal) - rotationTravel >= minimum) return false;

    // Advance using a separating plane of the swept cores. A triangle can
    // overlap neither endpoint (or only the first) even when the sweep hits it.
    const float limit = fraction;
    float t = 0;
    for (int i = 0; i < 40; ++i) {
        const float gap = point.distance - target;
        if (gap <= 1e-5f) {
            fraction = t;
            hit = point;
            return true;
        }
        const float closing = rotationTravel - dot(relativeTravel, point.normal);
        if (closing <= 0) break;
        t += gap / closing;
        if (t >= limit || !closestPoint(a, motionA.at(t) * localA, b, motionB.at(t) * localB, 1e30f, point))
            break;
    }
    return false;
}

bool invert3(const Mat3& a, Mat3& out) {
    const auto& m = a.m;
    const float c00 = m[1][1] * m[2][2] - m[1][2] * m[2][1], c01 = m[1][2] * m[2][0] - m[1][0] * m[2][2], c02 = m[1][0] * m[2][1] - m[1][1] * m[2][0];
    const float det = m[0][0] * c00 + m[0][1] * c01 + m[0][2] * c02;
    if (!(std::fabs(det) > 1e-12f)) return false;
    const float id = 1 / det;
    out.m[0][0] = c00 * id, out.m[1][0] = c01 * id, out.m[2][0] = c02 * id;
    out.m[0][1] = (m[0][2] * m[2][1] - m[0][1] * m[2][2]) * id, out.m[1][1] = (m[0][0] * m[2][2] - m[0][2] * m[2][0]) * id,
    out.m[2][1] = (m[0][1] * m[2][0] - m[0][0] * m[2][1]) * id;
    out.m[0][2] = (m[0][1] * m[1][2] - m[0][2] * m[1][1]) * id, out.m[1][2] = (m[0][2] * m[1][0] - m[0][0] * m[1][2]) * id,
    out.m[2][2] = (m[0][0] * m[1][1] - m[0][1] * m[1][0]) * id;
    return true;
}
}  // namespace

// Havok's TOI handling as measured (RPCS3: the response hkpSimpleConstraintContactMgr::processToi -> 0x762de4 calls
// the motion's setLinearVelocity / setAngularVelocity inside the step): the body goes back to the time of impact, one
// contact point is solved with restitution (above the resting velocity) and friction that stops the sliding of the
// contact point within the friction cone (a Spark Runner wall hit at 44 m/s leaves with exactly the upward velocity
// and spin that stop the ball's surface at the wall), and the body moves on with the new velocity for the rest of
// the step (the System Cracker ship keeps its horizontal speed through its floor TOIs); up to kMaxToiPasses impacts
// per step. The response uses the body's full inertia: a body that never turns (max angular velocity 0, the System
// Cracker ship) gets most of an off-centre impulse as spin that the integration then clamps away (RPCS3, sc1t: a wall
// hit at 22 m/s leaves the ship's centre at 0.4 m/s along the normal, its contact point at e x 22 + 0.1).
void World::continuousToi(float dt) {
    constexpr int kMaxToiPasses = 32;  // (RPCS3: the ship takes up to ~30 TOIs in one step in a corner)
    constexpr float kToiSeparatingVelocity = 0.1f;  // the TOI response's extra separating velocity (traced: 0.1)
    bool any = false;
    for (size_t slot = 0; slot < live_.size(); ++slot) {
        if (fixed_[slot]) continue;
        Body& a = *live_[slot];
        if (!a.isDynamic() || !a.active || !a.shape || a.shape->type == ShapeType::Mesh) continue;
        // (CHARACTER: the System Cracker ship and its enemies, continuous against fixed bodies like MOVING)
        if (a.quality != Quality::Moving && a.quality != Quality::Critical && a.quality != Quality::Bullet && a.quality != Quality::Character) continue;
        const bool bullet = a.quality == Quality::Bullet;
        float remaining = 1;  // of the step
        for (int pass = 0; pass < kMaxToiPasses; ++pass) {
            const Vec3 delta = a.com - a.com0;
            if (!bullet && len2(delta) < 1e-12f) break;
            // the start of the (rest of the) step, at the end rotation (rotation is small per step)
            Transform from{a.xf.r, a.com0 - rotate(a.xf.r, a.comLocal)};
            float best = 1;
            ContactPoint bestCp;
            BodyId hitId = kNoBody;
            ShapeType impactShape = a.shape->type;
            Transform targetPose;
            if (bullet) {
                const SweptBody motionA(a);
                const Aabb sweep = motionA.bounds(*a.shape);
                for (const Body* ptr : live_) {
                    if (!ptr->shape || ptr->trigger ||
                        (!ptr->isFixed() && ptr->motion != MotionType::Keyframed)) continue;
                    const Body& b = *ptr;
                    const SweptBody motionB(b, 1 - remaining);
                    if (!sweep.overlaps(b.isFixed() ? b.aabb : motionB.bounds(*b.shape)) ||
                        a.material.responseType != 1 || b.material.responseType != 1 ||
                        !canCollide(a, b) || (onContactDisable && onContactDisable(a, b))) continue;
                    visitConvex(*a.shape, {}, [&](const ConvexShape& ca, const Transform& localA, uint32_t) {
                        const auto cast = [&](const ConvexShape& cb, const Transform& localB, uint32_t key,
                                              const MeshShape* mesh) {
                            float f = best;
                            ContactPoint cp;
                            if (!predictiveBulletCast(ca, motionA, localA, cb, motionB, localB,
                                                      a.allowedPenetration, b.isFixed(), f, cp)) return;
                            const Transform at = motionB.at(f);
                            if (mesh) {
                                const Vec3 normal = rotateInv(at.r, cp.normal);
                                if (dot(normal, mesh->faceNormal(key)) < 0) return;
                                const Vec3 witness = at.applyInv(cp.position) - normal * mesh->radius;
                                cp.normal = rotate(at.r, mesh->weldNormal(key, witness, normal));
                            }
                            best = f;
                            bestCp = cp;
                            bestCp.keyB = key;
                            hitId = b.id;
                            targetPose = at;
                            impactShape = ca.type;
                        };
                        if (b.shape->type == ShapeType::Mesh) {
                            const auto& mesh = static_cast<const MeshShape&>(*b.shape);
                            mesh.query(motionB.localBounds(sweep), [&](uint32_t triangle) {
                                cast(mesh.triangle(triangle), {}, triangle, &mesh);
                            });
                        } else {
                            visitConvex(*b.shape, {}, [&](const ConvexShape& cb, const Transform& localB, uint32_t key) {
                                cast(cb, localB, key, nullptr);
                            });
                        }
                    });
                }
                if (hitId != kNoBody) a.xf.r = motionA.rotationAt(best);
            } else {
                Aabb sweep = a.shape->aabb(from, 0);
                sweep.add(a.shape->aabb(a.xf, 0));
                overlapping(sweep, [&](uint32_t other) {
                    if (!fixed_[other]) return;
                    const Body& b = *live_[other];
                    if (b.trigger || !b.shape) return;
                    if (onContactDisable && onContactDisable(a, b)) return;  // (a disabled contact takes no TOI)
                    if (!canCollide(a, b)) return;
                    visitConvex(*a.shape, from, [&](const ConvexShape& ca, const Transform& childStart, uint32_t) {
                        const Transform childEnd{childStart.r, childStart.t + delta};
                        auto castTo = [&](const ConvexShape& s, const Transform& xs, uint32_t key) {
                            // a TOI only when the end of the step is deeper than the allowed penetration, or when the body
                            // passed through the shape (no contact at the start or the end of a step longer than that depth)
                            ContactPoint endCp;
                            const bool touchingAtEnd = closestPoint(ca, childEnd, s, xs, 0, endCp);
                            ContactPoint startCp;
                            if (closestPoint(ca, childStart, s, xs, 0, startCp)) {
                                // already touching (resting on it, or after an earlier TOI of this step): the impact is when the
                                // penetration passes the allowed depth, or goes a quarter of it deeper when it already has
                                // (RPCS3: a ship pushed along a wall takes a row of TOIs, each a little deeper, and keeps sliding)
                                if (!touchingAtEnd) return;
                                const float d0 = startCp.distance, d1 = endCp.distance;
                                const float target = std::min(-a.allowedPenetration, d0 - 0.25f * a.allowedPenetration);
                                if (d1 >= target) return;
                                const float f = std::clamp((d0 - target) / (d0 - d1), 0.0f, 1.0f);
                                if (f < best) best = f, bestCp = endCp, bestCp.keyB = key, hitId = b.id, impactShape = ca.type;
                                return;
                            }
                            // not touching at the start: a TOI when the end is deeper than the allowed penetration, or when the
                            // body passed through the shape in a step longer than that depth
                            if (!(touchingAtEnd && endCp.distance < -a.allowedPenetration) && (touchingAtEnd || len(delta) <= a.allowedPenetration)) return;
                            float f;
                            ContactPoint cp;
                            // only a real impact: the rest of the step must drive the body deeper into the surface than the
                            // allowed penetration (a ball rolling along a floor it touches is no TOI)
                            if (linearCastConvex(ca, childStart, delta, s, xs, 0, f, cp) && f < best && -dot(delta, cp.normal) * (1 - f) > a.allowedPenetration)
                                best = f, bestCp = cp, bestCp.keyB = key, hitId = b.id, impactShape = ca.type;
                        };
                        if (b.shape->type == ShapeType::Mesh) {
                            const auto& mesh = static_cast<const MeshShape&>(*b.shape);
                            mesh.query(transformAabb(sweep, b.xf.inverse()), [&](uint32_t t) {
                                const TriangleShape tri = mesh.triangle(t);
                                const Vec3 fn = rotate(b.xf.r, normalized(cross(tri.v[1] - tri.v[0], tri.v[2] - tri.v[0])));
                                if (dot(fn, delta) >= 0) return;  // one-sided
                                TriangleShape wt(b.xf.apply(tri.v[0]), b.xf.apply(tri.v[1]), b.xf.apply(tri.v[2]), tri.radius);
                                castTo(wt, Transform{}, t);
                            });
                        } else {
                            visitConvex(*b.shape, b.xf, castTo);
                        }
                    });
                });
            }
            if (hitId == kNoBody) break;
            any = true;
            if (onToiContact) onToiContact(a.id, hitId);
            const Vec3 n = bestCp.normal;
            a.com = a.com0 + delta * best;
            a.xf.t = a.com - rotate(a.xf.r, a.comLocal);
            remaining *= 1 - best;
            // the contact point's velocity; one point impulse: restitution along n, the tangential sliding stopped
            const Body* b = body(hitId);
            // A locked capsule still uses its inertia for an off-centre
            // impulse. The next sweep starts with angular velocity clamped.
            const bool noSpin = a.maxAngVel <= 0;
            const bool lockedCapsule = noSpin && impactShape == ShapeType::Capsule;
            const Mat3 ii = !noSpin || lockedCapsule ? a.invInertiaWorld() : Mat3{{}};
            if (noSpin) a.angVel = Vec3{};
            const Vec3 r = bestCp.position - a.com;
            Vec3 u = a.linVel + cross(a.angVel, r);
            if (bullet && !b->isFixed())
                u -= b->linVel + cross(b->angVel, bestCp.position - targetPose.apply(b->comLocal));
            const float vn = dot(u, n);
            static const bool toiDbg = std::getenv("BPHYS_TOI_DEBUG") != nullptr;
            if (toiDbg) std::fprintf(stderr, "toi %s pass %d f %.3f key %u n (%.3f %.3f %.3f) d %.4f vn %.3f v (%.2f %.2f %.2f)\n", a.name.c_str(), pass, best,
                                     bestCp.keyB, n.x, n.y, n.z, bestCp.distance, vn, a.linVel.x, a.linVel.y, a.linVel.z);
            if (vn < kToiSeparatingVelocity) {
                const float e = restitutionRound(std::sqrt(a.material.restitution * b->material.restitution));
                const float mu = ufloat8Round(std::sqrt(a.material.friction * b->material.friction));
                auto du = [&](const Vec3& j) { return j * a.invMass + cross(ii * cross(r, j), r); };
                Mat3 k, kinv;
                const Vec3 ex{1, 0, 0}, ey{0, 1, 0}, ez{0, 0, 1};
                const Vec3 c0 = du(ex), c1 = du(ey), c2 = du(ez);
                for (int q = 0; q < 3; ++q) k.m[q][0] = (&c0.x)[q], k.m[q][1] = (&c1.x)[q], k.m[q][2] = (&c2.x)[q];
                // the contact point leaves at e x its approach + 0.1 m/s (RPCS3, sr1t: the ball's TOI responses
                // (projected velocity -9.564 -> 3.911, -44.0 -> 17.63 ...) and the ship's floor TOI (-3.189 -> 1.371))
                const Vec3 tangent = u - n * vn;
                // The frictionless response in FUN_00867c74 also separates
                // continuously sliding hulls by 0.2 times the tangent speed.
                const float slideSeparation = lockedCapsule && mu == 0 ? 0.2f * len(tangent) : 0.0f;
                const float vnAfter = e * std::max(0.0f, -vn) + kToiSeparatingVelocity + slideSeparation;
                const Vec3 target = n * (vnAfter - vn) - tangent;  // wanted change of the point velocity
                Vec3 j;
                bool ok = invert3(k, kinv);
                if (ok) {
                    j = kinv * target;
                    const float jn = dot(j, n);
                    const Vec3 jt = j - n * jn;
                    if (jn <= 0 || len(jt) > mu * jn) ok = false;
                }
                if (!ok) {
                    // sliding: the normal impulse alone, then friction mu x it against the sliding direction
                    const float kn = dot(n, du(n));
                    const float jn = kn > 0 ? (vnAfter - vn) / kn : 0;
                    const float lt = len(tangent);
                    j = n * jn;
                    if (lt > 1e-6f) {
                        const Vec3 t = tangent * (1 / lt);
                        const float kt = dot(t, du(t));
                        j -= t * std::min(mu * jn, kt > 0 ? lt / kt : 0.0f);
                    }
                }
                a.linVel += j * a.invMass;
                if (!noSpin) a.angVel += ii * cross(r, j);
                if (bullet && onToiContactPoint)
                    onToiContactPoint({a.id, hitId, bestCp.position, n, vn, dot(j, n), bestCp.keyB}, targetPose);
            }
            // the rest of the step with the new velocity (on the last pass the body stays at the time of impact)
            if (pass == kMaxToiPasses - 1) {
                updateAabb(a);
                break;
            }
            a.com0 = a.com;
            a.com = a.com + a.linVel * (remaining * dt);
            if (bullet) {
                a.rot0 = a.xf.r;
                const float spin = len(a.angVel);
                if (spin > a.maxAngVel) a.angVel *= a.maxAngVel / spin;
                a.xf.r = integrateRotation(a.rot0, a.angVel, remaining * dt);
            }
            a.xf.t = a.com - rotate(a.xf.r, a.comLocal);
            updateAabb(a);
        }
    }
    if (any) collide();  // the moved bodies' contacts (Havok collides the TOI bodies again)
}

void World::updateDeactivation(float dt) {
    // Havok's deactivation classes with the game's hkpWorld values (RPCS3, the world's solver info read in sr1t):
    // class 1 OFF never sleeps; classes 2..5 (LOW .. FAST) sleep below a linear / angular velocity threshold (1 /
    // the stored inverses 10.204 / 10.412, 6.0024 / 6.1249, 5.102 / 5.2062, 4.0816 / 4.1649) when the centre of mass
    // stays within 0.02 m and the orientation within 0.04 rad (maxDistSqrd 0.0004 / maxRotSqrd 0.0016, the
    // high-frequency check) for ~0.5 s. Contacts with active bodies, setters and activate() wake it. (The two-frequency
    // counters at hkpMotion + 0xa / + 0xc are not decoded; the Spark Runner ball never came to rest in a capture.)
    static const float linThr[6] = {0, 0, 1 / 10.204082f, 1 / 6.0024f, 1 / 5.102041f, 1 / 4.081633f};
    static const float angThr[6] = {0, 0, 1 / 10.412328f, 1 / 6.124898f, 1 / 5.206164f, 1 / 4.164931f};
    constexpr float maxDist = 0.02f, maxRot = 0.04f;
    for (size_t slot = 0; slot < live_.size(); ++slot) {
        if (fixed_[slot]) continue;
        Body& b = *live_[slot];
        if (!b.isDynamic() || !b.active || b.deactivationClass <= 1) continue;
        const int c = std::min<int>(b.deactivationClass, 5);
        const float lin = len(b.com - b.deactRefPos);
        Quat dq = b.xf.r * conj(b.deactRefRot);
        const float ang = 2 * std::fabs(len(dq.v()));
        if (len(b.linVel) < linThr[c] && len(b.angVel) < angThr[c] && lin < maxDist && ang < maxRot) {
            if (++b.inactiveFrames[0] >= uint16_t(0.5f / std::max(dt, 1e-3f))) deactivate(b.id), b.inactiveFrames[0] = 0;
        } else {
            b.inactiveFrames[0] = 0, b.deactRefPos = b.com, b.deactRefRot = b.xf.r;
        }
    }
}

void World::fireTriggers() {
    std::sort(newTriggerOverlaps_.begin(), newTriggerOverlaps_.end());
    if (onTrigger) {
        for (const auto& p : newTriggerOverlaps_)
            if (!std::binary_search(triggerOverlaps_.begin(), triggerOverlaps_.end(), p)) onTrigger(p.first, p.second, TriggerEvent::Entered);
        for (const auto& p : triggerOverlaps_)
            if (!std::binary_search(newTriggerOverlaps_.begin(), newTriggerOverlaps_.end(), p)) onTrigger(p.first, p.second, TriggerEvent::Left);
    }
    triggerOverlaps_.swap(newTriggerOverlaps_);
}

// ---- queries ----------------------------------------------------------------------------------------------------
bool World::castRay(const Vec3& from, const Vec3& to, RayHit& hit, uint32_t filterInfo, BodyId ignore, uint32_t layers,
                    bool (*accept)(const Body&)) const {
    hit = RayHit{};
    Aabb ray;
    ray.add(from), ray.add(to);
    overlapping(ray, [&](uint32_t slot) {
        const Body* bp = live_[slot];
        if (bp->id == ignore || !bp->shape || bp->trigger) return;
        if (!(layers & (1u << (bp->filterInfo & 31)))) return;
        if (!filter_.isCollisionEnabled(filterInfo, bp->filterInfo)) return;
        if (accept && !accept(*bp)) return;
        float f = hit.fraction;
        Vec3 n;
        uint32_t key = 0xFFFFFFFFu;
        if (rayShape(*bp->shape, bp->xf.applyInv(from), bp->xf.applyInv(to), f, n, key) && f < hit.fraction)
            hit.fraction = f, hit.normal = rotate(bp->xf.r, n), hit.body = bp->id, hit.shapeKey = key;
    });
    return hit.body != kNoBody;
}

bool World::linearCast(const Shape& shape, const Transform& from, const Vec3& to, CastHit& hit, uint32_t filterInfo, BodyId ignore,
                       float tolerance, bool skipInitialBackfaces, const std::function<bool(const Body&)>& accept,
                       bool skipNonBlockingInitialHits) const {
    hit = CastHit{};
    const Vec3 delta = to - from.t;
    // The slide projection and world-space endpoints are rounded independently.
    const float approachEpsilon = skipNonBlockingInitialHits ? len(delta) * 1e-5f : 0.0f;
    Transform end = from;
    end.t = to;
    Aabb sweep = shape.aabb(from, tolerance);
    sweep.add(shape.aabb(end, tolerance));
    overlapping(sweep, [&](uint32_t slot) {
        const Body* bp = live_[slot];
        if (bp->id == ignore || !bp->shape || bp->trigger) return;
        if (!filter_.isCollisionEnabled(filterInfo, bp->filterInfo) || (accept && !accept(*bp))) return;
        visitConvex(shape, from, [&](const ConvexShape& moving, const Transform& start, uint32_t) {
            const auto test = [&](const ConvexShape& target, const Transform& pose, uint32_t key, bool backface = false) {
                float fraction;
                ContactPoint point;
                if (!linearCastConvex(moving, start, delta, target, pose, tolerance, fraction, point) ||
                    fraction >= hit.fraction) return;
                if (fraction == 0 && (backface ||
                    (skipNonBlockingInitialHits && dot(delta, point.normal) >= -approachEpsilon))) return;
                hit = {bp->id, fraction, point.position, point.normal, key};
            };
            if (bp->shape->type == ShapeType::Mesh) {
                const auto& mesh = static_cast<const MeshShape&>(*bp->shape);
                Aabb childSweep = moving.aabb(start, tolerance);
                childSweep.add(moving.aabb({start.r, start.t + delta}, tolerance));
                mesh.query(transformAabb(childSweep, bp->xf.inverse()), [&](uint32_t t) {
                    const bool backface = skipInitialBackfaces && dot(rotate(bp->xf.r, mesh.faceNormal(t)), delta) >= 0;
                    const TriangleShape tri = mesh.triangle(t);
                    const TriangleShape wt(bp->xf.apply(tri.v[0]), bp->xf.apply(tri.v[1]), bp->xf.apply(tri.v[2]), tri.radius);
                    test(wt, {}, t, backface);
                });
            } else {
                visitConvex(*bp->shape, bp->xf, [&](const ConvexShape& target, const Transform& pose, uint32_t key) {
                    test(target, pose, key);
                });
            }
        });
    });
    return hit.body != kNoBody;
}

void World::getClosestPoints(BodyId id, float tolerance, std::vector<std::pair<BodyId, ContactPoint>>& out,
                             uint32_t layers) const {
    out.clear();
    const Body* a = body(id);
    if (!a || !a->shape || a->shape->type == ShapeType::Mesh) return;
    const Aabb q = a->shape->aabb(a->xf, tolerance);
    overlapping(q, [&](uint32_t slot) {
        const Body* bp = live_[slot];
        if (bp == a || !bp->shape) return;
        if (!(layers & (1u << (bp->filterInfo & 31)))) return;
        if (!filter_.isCollisionEnabled(a->filterInfo, bp->filterInfo)) return;
        visitConvex(*a->shape, a->xf, [&](const ConvexShape& ca, const Transform& xa, uint32_t keyA) {
            if (bp->shape->type == ShapeType::Mesh) {
                const auto& mesh = static_cast<const MeshShape&>(*bp->shape);
                const Transform rel = bp->xf.inverse() * xa;
                mesh.query(ca.aabb(rel, tolerance), [&](uint32_t t) {
                    ContactPoint cp;
                    if (closestPoint(ca, rel, mesh.triangle(t), {}, tolerance, cp)) {
                        cp.position = bp->xf.apply(cp.position);
                        cp.normal = rotate(bp->xf.r, cp.normal);
                        cp.keyA = keyA;
                        cp.keyB = t;
                        out.emplace_back(bp->id, cp);
                    }
                });
            } else {
                visitConvex(*bp->shape, bp->xf, [&](const ConvexShape& cb, const Transform& xb, uint32_t keyB) {
                    ContactPoint cp;
                    if (closestPoint(ca, xa, cb, xb, tolerance, cp)) {
                        cp.keyA = keyA;
                        cp.keyB = keyB;
                        out.emplace_back(bp->id, cp);
                    }
                });
            }
        });
    });
}

void World::getPenetrations(BodyId id, std::vector<BodyId>& out) const {
    out.clear();
    std::vector<std::pair<BodyId, ContactPoint>> pts;
    getClosestPoints(id, 0, pts);
    for (const auto& [b, cp] : pts)
        if (cp.distance < 0 && (out.empty() || out.back() != b)) out.push_back(b);
}

void World::queryAabb(const Aabb& box, std::vector<BodyId>& out) const {
    out.clear();
    overlapping(box, [&](uint32_t slot) { out.push_back(live_[slot]->id); });
}

}  // namespace bphys
