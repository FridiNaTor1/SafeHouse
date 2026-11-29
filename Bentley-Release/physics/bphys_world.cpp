// Bentley's Hackpack physics: the world step. Havok's step order is kept: integrate (solve the contacts found by
// the previous collide, then move the bodies), collide (new contacts within the collision tolerance), then the
// time-of-impact pass for MOVING-quality bodies. Solver: Havok's stepped scheme as measured (solverIterations
// substeps with gravity per substep, virtual contact distances, positions from the substeps' mean velocity),
// sequential impulses, tau penetration recovery, restitution for new impacts above contactRestingVelocity, friction
// limited by mu times the last step's normal impulse. Our own code (behaviour and measurements: notes/PHYSICS.md).
#include <cstdio>
#include <algorithm>
#include <array>
#include <cstdlib>
#include <set>

#include "bphys.h"

namespace bphys {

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
    updateAabb(*b);
    const BodyId id = b->id;
    bodies_.push_back(std::move(b));
    return id;
}

void World::removeBody(BodyId id) {
    if (id >= bodies_.size() || !bodies_[id]) return;
    manifolds_.erase(std::remove_if(manifolds_.begin(), manifolds_.end(), [&](const Manifold& m) { return m.a == id || m.b == id; }), manifolds_.end());
    std::erase_if(pairFilterResults_, [id](const auto& result) {
        return result.first.first == id || result.first.second == id;
    });
    bodies_[id].reset();
}

BodyId World::findBody(const std::string& name) const {
    for (const auto& b : bodies_)
        if (b && b->name == name) return b->id;
    return kNoBody;
}
size_t World::bodyCount() const {
    size_t n = 0;
    for (const auto& b : bodies_) n += b ? 1 : 0;
    return n;
}

void World::updateAabb(Body& b) const { b.aabb = b.shape ? b.shape->aabb(b.xf, ci_.collisionTolerance) : Aabb{}; }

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
std::array<uint32_t, 4> pointKey(const World::Manifold& m, size_t i) {
    const ContactPoint& p = m.points[i];
    return {m.a, m.b, p.keyA, p.keyB == 0xFFFFFFFFu ? uint32_t(i) : p.keyB};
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
    std::array<uint32_t, 4> key{};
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
Row makeRow(Body* a, Body* b, const Vec3& n, const Vec3& p, const Mat3& ia, const Mat3& ib) {
    Row r;
    r.a = a, r.b = b, r.n = n, r.ra = p - a->com, r.rb = b ? p - b->com : Vec3{};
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
    for (auto& bp : bodies_)
        if (bp) bp->com0 = bp->com, bp->rot0 = bp->xf.r;
    // the contact points this step solves: the next collide's points not among them are new (restitution)
    usedKeys_.clear();
    for (const auto& m : manifolds_)
        for (size_t i = 0; i < m.points.size(); ++i) usedKeys_.insert(pointKey(m, i));
    // constraints from the last collide
    std::vector<Row> rows;
    std::vector<size_t> rowPoint;  // the manifold point of each normal row
    std::vector<ManifoldRows> mrows;
    for (size_t mi = 0; mi < manifolds_.size(); ++mi) {
        const Manifold& m = manifolds_[mi];
        Body* a = body(m.a);
        Body* b = body(m.b);
        if (!a || !b || m.points.empty()) continue;
        if (a->trigger || b->trigger || a->material.responseType != 1 || b->material.responseType != 1) continue;
        const bool da = a->isDynamic() && a->active, db = b->isDynamic() && b->active;
        if (!da && !db) continue;
        const Mat3 ia = a->invInertiaWorld(), ib = b->invInertiaWorld();
        // points with (nearly) the same normal share one friction constraint at their centre; a body touching
        // several differently oriented surfaces (mesh triangles at an angle) gets one per surface
        std::vector<std::vector<size_t>> groups;
        for (size_t i = 0; i < m.points.size(); ++i) {
            bool placed = false;
            for (auto& g : groups)
                if (dot(m.points[g[0]].normal, m.points[i].normal) > 0.9995f) g.push_back(i), placed = true;
            if (!placed) groups.push_back({i});
        }
        for (const auto& g : groups) {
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
                if (auto it = lastImpulse_.find(r.key); it != lastImpulse_.end()) mr.prevN += it->second;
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
    // Bodies in no constraint integrate in one go (v += g dt, x += v dt: exact against free falls in the
    // captures). Bodies in contact go through Havok's stepped solver: solverIterations substeps of h = dt / n,
    // each applying gravity for h, solving every contact once (solverMicrosteps passes) against its distance
    // advanced by the substeps so far (a gap may close within the substep, a penetration recovers by tau), and
    // the position moves by the average of the substeps' velocities (measured: a contact that turns the ball
    // mid-step moves it along a path between the old and new velocities).
    const int S = std::max(1, ci_.solverIterations);
    const float h = dt / float(S), invH = 1 / h;
    std::vector<uint8_t> inSolver(bodies_.size(), 0);
    for (const auto& r : rows) {
        inSolver[r.a->id] = 1;
        if (r.b) inSolver[r.b->id] = 1;
    }
    for (auto& bp : bodies_) {
        if (!bp) continue;
        Body& b = *bp;
        if (!b.isDynamic() || !b.active) continue;
        if (!inSolver[b.id]) b.linVel += ci_.gravity * (b.gravityFactor * dt);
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
    std::vector<Vec3> sumLin(bodies_.size()), sumAng(bodies_.size());
    for (int sub = 0; sub < S; ++sub) {
        for (size_t i = 0; i < bodies_.size(); ++i)
            if (inSolver[i] && bodies_[i]->isDynamic() && bodies_[i]->active) bodies_[i]->linVel += ci_.gravity * (bodies_[i]->gravityFactor * h);
        for (auto& r : rows) {
            // penetration recovery: tau of the depth per step, at most kMaxRecoverySpeed (measured: a ball
            // placed 2.1 m deep in the floor moves out at 1.0 m/s, not tau * depth / dt = 38 m/s)
            float target = r.dist >= 0 ? -r.dist * invH : std::min(-r.dist * ci_.solverTau * invDt(dt), kMaxRecoverySpeed);
            target = std::min(target, ci_.maxConstraintViolation * invH);
            r.target = r.rest > 0 ? std::max(target, r.rest) : target;
            r.total += r.acc, r.acc = 0;
        }
        for (auto& mr : mrows) mr.t1.acc = mr.t2.acc = mr.twist.acc = 0;
        for (int it = 0; it < micro; ++it) {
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
        for (size_t i = 0; i < bodies_.size(); ++i)
            if (bodies_[i]) sumLin[i] += bodies_[i]->linVel, sumAng[i] += bodies_[i]->angVel;
        for (auto& r : rows) r.dist += relVel(r) * h;
    }
    lastImpulse_.clear();
    for (auto& r : rows) lastImpulse_[r.key] += r.total + r.acc;
    // clamp and integrate
    for (auto& bp : bodies_) {
        if (!bp) continue;
        Body& b = *bp;
        if (b.isFixed() || !b.active) continue;
        const float lv = len(b.linVel), av = len(b.angVel);
        if (lv > b.maxLinVel) b.linVel *= b.maxLinVel / lv;
        if (av > b.maxAngVel) b.angVel *= b.maxAngVel / av;
        const bool avg = inSolver[b.id];
        b.com += (avg ? sumLin[b.id] * (1.0f / float(S)) : b.linVel) * dt;
        Vec3 wm = avg ? sumAng[b.id] * (1.0f / float(S)) : b.angVel;
        if (const float am = len(wm); am > b.maxAngVel) wm *= am > 0 ? b.maxAngVel / am : 0.0f;  // (max 0: never turns)
        const Vec3 w = wm * (0.5f * dt);
        const Quat dq = Quat{w.x, w.y, w.z, 0} * b.xf.r;
        b.xf.r = normalized(Quat{b.xf.r.x + dq.x, b.xf.r.y + dq.y, b.xf.r.z + dq.z, b.xf.r.w + dq.w});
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
    for (auto& b : bodies_)
        if (b && !b->isFixed()) updateAabb(*b);
    std::erase_if(pairFilterResults_, [this](const auto& result) {
        const auto [a, b] = result.first;
        return !body(a)->aabb.overlaps(body(b)->aabb);
    });
    manifolds_.clear();
    newTriggerOverlaps_.clear();
    for (size_t i = 0; i < bodies_.size(); ++i) {
        Body* a = bodies_[i].get();
        if (!a) continue;
        for (size_t j = i + 1; j < bodies_.size(); ++j) {
            Body* b = bodies_[j].get();
            if (!b || !a->aabb.overlaps(b->aabb) || !canCollide(*a, *b)) continue;
            // A = the dynamic (or the moving) one
            if (b->isDynamic() && !a->isDynamic()) collidePair(*b, *a);
            else if (!a->shape->convex() && b->shape->convex()) collidePair(*b, *a);
            else collidePair(*a, *b);
        }
    }
    for (auto& m : manifolds_)
        for (size_t i = 0; i < m.points.size(); ++i)
            m.points[i].fresh = !usedKeys_.count(pointKey(m, i));
}

void World::collidePair(Body& a, Body& b) {
    Manifold m;
    m.a = a.id, m.b = b.id;
    m.friction = std::sqrt(a.material.friction * b.material.friction);
    m.restitution = std::sqrt(a.material.restitution * b.material.restitution);
    const float tol = ci_.collisionTolerance;
    if (!a.shape->convex()) return;  // mesh vs mesh does not collide (both are fixed in the game's data)
    const auto& ca = static_cast<const ConvexShape&>(*a.shape);
    std::vector<ContactPoint> pts;
    if (b.shape->convex()) {
        convexManifold(ca, a.xf, static_cast<const ConvexShape&>(*b.shape), b.xf, tol, pts);
        m.points = pts;
        m.friction = ufloat8Round(m.friction);  // a contact point's friction is an hkUFloat8 (bphys.h)
        m.restitution = restitutionRound(m.restitution);
    } else {
        const auto& mesh = static_cast<const MeshShape&>(*b.shape);
        // A in the mesh's space
        const Transform rel = b.xf.inverse() * a.xf;
        const Aabb q = ca.aabb(rel, tol);
        float fsum = 0, rsum = 0;
        int nmat = 0;
        mesh.query(q, [&](uint32_t t) {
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
                w.normal = rotate(b.xf.r, n);
                w.position = b.xf.apply(w.position);
                w.keyB = t;
                m.points.push_back(w);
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
    if (m.points.empty()) return;
    if (a.trigger || b.trigger) {
        bool touching = false;
        for (const auto& p : m.points) touching |= p.distance <= 0;
        if (touching) newTriggerOverlaps_.push_back(a.trigger ? std::make_pair(a.id, b.id) : std::make_pair(b.id, a.id));
        return;
    }
    // an active dynamic body wakes what it touches
    if (a.active && !b.active && b.isDynamic()) activate(b.id);
    if (b.active && !a.active && a.isDynamic()) activate(a.id);
    manifolds_.push_back(std::move(m));
}

namespace {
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
    for (auto& bp : bodies_) {
        if (!bp) continue;
        Body& a = *bp;
        if (!a.isDynamic() || !a.active || !a.shape || !a.shape->convex()) continue;
        // (CHARACTER: the System Cracker ship and its enemies, continuous against fixed bodies like MOVING)
        if (a.quality != Quality::Moving && a.quality != Quality::Critical && a.quality != Quality::Bullet && a.quality != Quality::Character) continue;
        const auto& ca = static_cast<const ConvexShape&>(*a.shape);
        float remaining = 1;  // of the step
        for (int pass = 0; pass < kMaxToiPasses; ++pass) {
            const Vec3 delta = a.com - a.com0;
            if (len2(delta) < 1e-12f) break;
            // the start of the (rest of the) step, at the end rotation (rotation is small per step)
            Transform from{a.xf.r, a.com0 - rotate(a.xf.r, a.comLocal)};
            float best = 1;
            ContactPoint bestCp;
            BodyId hitId = kNoBody;
            Aabb sweep = ca.aabb(from, 0);
            sweep.add(ca.aabb(a.xf, 0));
            for (auto& op : bodies_) {
                if (!op || op.get() == &a || !op->isFixed() || op->trigger || !op->shape || !sweep.overlaps(op->aabb)) continue;
                if (!canCollide(a, *op)) continue;
                const Body& b = *op;
                auto castTo = [&](const ConvexShape& s, const Transform& xs, uint32_t key) {
                    // a TOI only when the end of the step is deeper than the allowed penetration, or when the body
                    // passed through the shape (no contact at the start or the end of a step longer than that depth)
                    ContactPoint endCp;
                    const bool touchingAtEnd = closestPoint(ca, a.xf, s, xs, 0, endCp);
                    ContactPoint startCp;
                    if (closestPoint(ca, from, s, xs, 0, startCp)) {
                        // already touching (resting on it, or after an earlier TOI of this step): the impact is when the
                        // penetration passes the allowed depth, or goes a quarter of it deeper when it already has
                        // (RPCS3: a ship pushed along a wall takes a row of TOIs, each a little deeper, and keeps sliding)
                        if (!touchingAtEnd) return;
                        const float d0 = startCp.distance, d1 = endCp.distance;
                        const float target = std::min(-a.allowedPenetration, d0 - 0.25f * a.allowedPenetration);
                        if (d1 >= target) return;
                        const float f = std::clamp((d0 - target) / (d0 - d1), 0.0f, 1.0f);
                        if (f < best) best = f, bestCp = endCp, bestCp.keyB = key, hitId = b.id;
                        return;
                    }
                    // not touching at the start: a TOI when the end is deeper than the allowed penetration, or when the
                    // body passed through the shape in a step longer than that depth
                    if (!(touchingAtEnd && endCp.distance < -a.allowedPenetration) && (touchingAtEnd || len(delta) <= a.allowedPenetration)) return;
                    float f;
                    ContactPoint cp;
                    // only a real impact: the rest of the step must drive the body deeper into the surface than the
                    // allowed penetration (a ball rolling along a floor it touches is no TOI)
                    if (linearCastConvex(ca, from, delta, s, xs, 0, f, cp) && f < best && -dot(delta, cp.normal) * (1 - f) > a.allowedPenetration)
                        best = f, bestCp = cp, bestCp.keyB = key, hitId = b.id;
                };
                if (b.shape->convex()) castTo(static_cast<const ConvexShape&>(*b.shape), b.xf, 0xFFFFFFFFu);
                else {
                    const auto& mesh = static_cast<const MeshShape&>(*b.shape);
                    mesh.query(transformAabb(sweep, b.xf.inverse()), [&](uint32_t t) {
                        const TriangleShape tri = mesh.triangle(t);
                        const Vec3 fn = rotate(b.xf.r, normalized(cross(tri.v[1] - tri.v[0], tri.v[2] - tri.v[0])));
                        if (dot(fn, delta) >= 0) return;  // one-sided
                        TriangleShape wt(b.xf.apply(tri.v[0]), b.xf.apply(tri.v[1]), b.xf.apply(tri.v[2]), tri.radius);
                        castTo(wt, Transform{}, t);
                    });
                }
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
            const bool lockedCapsule = noSpin && ca.type == ShapeType::Capsule;
            const Mat3 ii = !noSpin || lockedCapsule ? a.invInertiaWorld() : Mat3{{}};
            if (noSpin) a.angVel = Vec3{};
            const Vec3 r = bestCp.position - a.com;
            const Vec3 u = a.linVel + cross(a.angVel, r);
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
            }
            // the rest of the step with the new velocity (on the last pass the body stays at the time of impact)
            if (pass == kMaxToiPasses - 1) {
                updateAabb(a);
                break;
            }
            a.com0 = a.com;
            a.com = a.com + a.linVel * (remaining * dt);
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
    for (auto& bp : bodies_) {
        if (!bp) continue;
        Body& b = *bp;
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
    for (const auto& bp : bodies_) {
        if (!bp || bp->id == ignore || !bp->shape || bp->trigger || !bp->aabb.overlaps(ray)) continue;
        if (!(layers & (1u << (bp->filterInfo & 31)))) continue;
        if (!filter_.isCollisionEnabled(filterInfo, bp->filterInfo)) continue;
        if (accept && !accept(*bp)) continue;
        float f = hit.fraction;
        Vec3 n;
        uint32_t key = 0xFFFFFFFFu;
        if (rayShape(*bp->shape, bp->xf.applyInv(from), bp->xf.applyInv(to), f, n, key) && f < hit.fraction)
            hit.fraction = f, hit.normal = rotate(bp->xf.r, n), hit.body = bp->id, hit.shapeKey = key;
    }
    return hit.body != kNoBody;
}

bool World::linearCast(const ConvexShape& shape, const Transform& from, const Vec3& to, CastHit& hit, uint32_t filterInfo, BodyId ignore,
                       float tolerance, bool skipInitialBackfaces) const {
    hit = CastHit{};
    const Vec3 delta = to - from.t;
    Transform end = from;
    end.t = to;
    Aabb sweep = shape.aabb(from, tolerance);
    sweep.add(shape.aabb(end, tolerance));
    for (const auto& bp : bodies_) {
        if (!bp || bp->id == ignore || !bp->shape || bp->trigger || !bp->aabb.overlaps(sweep)) continue;
        if (!filter_.isCollisionEnabled(filterInfo, bp->filterInfo)) continue;
        auto test = [&](const ConvexShape& s, const Transform& xs, uint32_t key, bool backface = false) {
            float f;
            ContactPoint cp;
            if (linearCastConvex(shape, from, delta, s, xs, tolerance, f, cp) && f < hit.fraction && !(backface && f == 0))
                hit.fraction = f, hit.position = cp.position, hit.normal = cp.normal, hit.body = bp->id, hit.shapeKey = key;
        };
        if (bp->shape->convex()) test(static_cast<const ConvexShape&>(*bp->shape), bp->xf, 0xFFFFFFFFu);
        else {
            const auto& mesh = static_cast<const MeshShape&>(*bp->shape);
            mesh.query(transformAabb(sweep, bp->xf.inverse()), [&](uint32_t t) {
                const bool backface = skipInitialBackfaces && dot(rotate(bp->xf.r, mesh.faceNormal(t)), delta) >= 0;
                const TriangleShape tri = mesh.triangle(t);
                const TriangleShape wt(bp->xf.apply(tri.v[0]), bp->xf.apply(tri.v[1]), bp->xf.apply(tri.v[2]), tri.radius);
                test(wt, Transform{}, t, backface);
            });
        }
    }
    return hit.body != kNoBody;
}

void World::getClosestPoints(BodyId id, float tolerance, std::vector<std::pair<BodyId, ContactPoint>>& out) const {
    out.clear();
    const Body* a = body(id);
    if (!a || !a->shape || !a->shape->convex()) return;
    const auto& ca = static_cast<const ConvexShape&>(*a->shape);
    Aabb q = ca.aabb(a->xf, tolerance);
    for (const auto& bp : bodies_) {
        if (!bp || bp.get() == a || !bp->shape || !bp->aabb.overlaps(q)) continue;
        if (!filter_.isCollisionEnabled(a->filterInfo, bp->filterInfo)) continue;
        if (bp->shape->convex()) {
            ContactPoint cp;
            if (closestPoint(ca, a->xf, static_cast<const ConvexShape&>(*bp->shape), bp->xf, tolerance, cp)) out.push_back({bp->id, cp});
        } else {
            const auto& mesh = static_cast<const MeshShape&>(*bp->shape);
            const Transform rel = bp->xf.inverse() * a->xf;
            mesh.query(ca.aabb(rel, tolerance), [&](uint32_t t) {
                ContactPoint cp;
                if (closestPoint(ca, rel, mesh.triangle(t), Transform{}, tolerance, cp)) {
                    cp.position = bp->xf.apply(cp.position), cp.normal = rotate(bp->xf.r, cp.normal), cp.keyB = t;
                    out.push_back({bp->id, cp});
                }
            });
        }
    }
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
    for (const auto& bp : bodies_)
        if (bp && bp->aabb.overlaps(box)) out.push_back(bp->id);
}

}  // namespace bphys
