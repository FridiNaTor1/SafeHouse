#include "mod_vehicle_ragdoll.h"

#ifdef SLY_RUNTIME_BEHAVIOR
#include "vehicle_ragdoll.h"
#include "actor.h"
#include "alo.h"
#include "bone.h"
#include "glob.h"
#include "clock.h"
#include "game/sly3.h"
#include "po.h"
#include "so.h"
#include "step.h"
#include "sw.h"
#include "runtime/spatial_api.h"
#include <glm/gtc/quaternion.hpp>
#include <cstdio>
#include <cstdlib>
#include <vector>

extern int g_iframeHarness;

namespace sly3::occupant
{
namespace
{
constexpr int Trunk = Body::Sternum;
constexpr int Tail = Body::Count;
struct Limb
{
    XF *upper, *lower, *end;
    glm::vec3 offset;
};
struct Joint
{
    XF* xf;
    size_t index;
    int pivot;
    glm::mat4 start;
    glm::mat4 displayed;
    glm::mat4 native;
};

struct Motion
{
    SW* world = nullptr;
    uint32_t serial = 0;
    ALO* player = nullptr;
    Body body;
    glm::mat3 initialBasis{1.f};
    std::array<glm::vec3, Body::Count> initial{};
    std::vector<Joint> joints;
    size_t chest = 0;
    std::array<Limb, 4> limbs{};
    XF* tail = nullptr;
    std::vector<std::vector<int>> owners;
    std::vector<glm::mat4> palette;
    glm::vec2 carry{};
    glm::vec3 previous{};
    float age = 0, drop = 0, rise = 0;
    float releaseSpeed = 0;
    bool trace = false;
};
Motion state;

glm::mat3 Turn(glm::vec3 a, glm::vec3 b)
{
    a = Unit(a);
    b = Unit(b);
    const float cos = glm::dot(a, b);
    if (cos < -.9999f)
    {
        const auto axis = Unit(glm::cross(a, std::abs(a.z) < .7f ? glm::vec3(0,0,1) : glm::vec3(0,1,0)));
        return glm::mat3_cast(glm::quat(0.f, axis));
    }
    return glm::mat3_cast(glm::normalize(glm::quat(1.f + cos, glm::cross(a, b))));
}

float Ease(float u)
{
    u = std::clamp(u, 0.f, 1.f);
    return u * u * (3.f - 2.f * u);
}

// The IK endpoint may be in the lower bone's local space. The actual
// glove or shoe lives in a separate branch under the IK target.
int Pivot(const XF* xf, const std::array<ALOPAIR*, 4>& limbs)
{
    for (int n = 0; xf && n < 64; ++n, xf = xf->pxfRef)
    {
        if (xf->tag == 0x1e9f || xf->tag == 0x2f) return Body::Head;
        if (xf->tag == 0x10e) return Tail;
        for (int i = 0; i < 4; ++i)
        {
            const auto* pair = limbs[i];
            if (xf == pair->apxf[1]) return i;
            if (xf == pair->apxf[2] || xf == pair->apxf[3]) return i + 4;
            if (xf == pair->apxf[0] || xf->tag == pair->apxf[0]->tag) return i + 8;
        }
    }
    return Trunk;
}

bool Bind(Motion& motion, const std::array<ALOPAIR*, 4>& limbs, glm::vec3 offset)
{
    auto* actor = motion.player;
    if (!actor || !Finite(offset) || glm::length(offset) > 85.f || actor->axf.size() > 2048) return false;
    auto& nodes = motion.body.nodes;
    for (int i = 0; i < 4; ++i)
    {
        const auto* pair = limbs[i];
        if (!pair) return false;
        for (auto* xf : pair->apxf) if (!xf) return false;
        motion.limbs[i] = {pair->apxf[1], pair->apxf[2], pair->apxf[3], pair->vecB0};
        nodes[i].p = glm::vec3(pair->apxf[1]->matWorld[3]) + offset;
        nodes[i+4].p = glm::vec3(pair->apxf[2]->matWorld[3]) + offset;
        nodes[i+8].p = glm::vec3(pair->apxf[3]->matWorld * glm::vec4(pair->vecB0,1)) + offset;
        nodes[i].radius = i < 2 ? 14.f : 13.f;
        nodes[i+4].radius = i < 2 ? 10.f : 9.f;
        nodes[i+8].radius = i < 2 ? 19.f : 14.f;
    }
    nodes[Body::Pelvis].radius = 18.f;
    nodes[Trunk].radius = 19.f;
    nodes[Body::Head].radius = 32.f;
    bool head = false, chest = false;
    motion.joints.reserve(actor->axf.size());
    for (size_t i = 0; i < actor->axf.size(); ++i)
    {
        auto* xf = actor->axf[i].get();
        if (!xf || !xf->pxfRef || xf == PxfPos(actor) || xf == PxfRot(actor) || xf == PxfObj(actor)) continue;
        auto pose = xf->matWorld;
        pose[3] += glm::vec4(offset, 0);
        if (!Finite(glm::vec3(pose[3]))) return false;
        if (xf->tag == 0x1e9f && xf->kind == 13)
        {
            head = true;
            nodes[Body::Head].p = glm::vec3(pose[3]) + glm::vec3(0,0,7);
        }
        if (xf->kind == 6 && xf->tag == 0x1e95)
        {
            chest = true;
            motion.chest = motion.joints.size();
        }
        if (xf->tag == 0x10e) motion.tail = xf;
        motion.joints.push_back({xf, i, Pivot(xf, limbs), pose, pose, pose});
    }
    if (const auto* binds = PaabindOfAlo(actor))
    {
        motion.owners.reserve(binds->size());
        for (const auto& group : *binds)
        {
            auto& owner = motion.owners.emplace_back();
            for (const auto& b : group) owner.push_back(b.pxfBone ? Pivot(b.pxfBone, limbs) : Body::Pelvis);
        }
    }
    return head && chest;
}

bool Terrain(Body& body, float dt)
{
    namespace geo = slyforge::spatialApi;
    using slyforge::Status;
    glm::vec3 low = body.center, high = body.center;
    for (auto& node : body.nodes)
    {
        node.count = 0;
        low = glm::min(low, node.p - node.radius);
        high = glm::max(high, node.p + node.radius);
    }
    const float margin = std::min(70.f, 5.f + 1350.f * dt);
    std::vector<glm::vec3> positions;
    std::vector<glm::vec4> planes;
    std::vector<int> kinds;
    std::vector<const void*> tags;
    const auto solid = [](const ALO* part) {
        return part && !FCidDerivedFrom(part->Cid(), S3CID(0x34)) && !FCidDerivedFrom(part->Cid(), S3CID(0x38)) &&
            !FCidDerivedFrom(part->Cid(), S3CID(0x59)) && !FCidDerivedFrom(part->Cid(), S3CID(0x62));
    };
    // A single broad phase per game tick. entries() gives us private copies
    // of the geometry marks. Only solid world geometry supports the body.
    const auto result = geo::entries(low, high, margin, false, [&](const SOE& entry) {
        if (entry.bsp.abspn.empty() || !solid(entry.palo) || FLoInParentChain(entry.palo, state.player))
            return Status::Ok;
        auto* root = PaloPhysRoot(entry.palo);
        if (root && (!solid(root) || !FAloStill(root))) return Status::Ok;
        for (auto& node : body.nodes)
        {
            positions.clear(); planes.clear(); kinds.clear(); tags.clear();
            const auto r = node.radius + margin;
            CsbiSphereEntry(node.p, &entry, nullptr, 6, r, &positions, &planes, &kinds, &tags);
            for (size_t j = 0; j < planes.size(); ++j)
            {
                if (kinds[j] != 4 && kinds[j] != 5 && kinds[j] != 6 && kinds[j] != 12) continue;
                const auto normal = glm::vec3(planes[j]);
                const float length = glm::length(normal);
                if (!(length > .001f)) continue;
                const glm::vec3 n = normal / length;
                const float h = planes[j].w / length;
                const float d = glm::dot(n, node.p) - h;
                if (d >= -node.radius && d <= r + .5f) node.Surface(n, h);
            }
        }
        return Status::Ok;
    });
    if (result != Status::Ok)
    {
        if (state.trace) std::printf("vehicle fall: geometry unavailable code=%d\n", int(result));
        return false;
    }
    // At a seam the swept player capsule can already have a floor while
    // none of the small joint probes touch it. Use the actual contact plane
    // in that case. Never extend a floor across a drop or a moving platform.
    const auto* step = PstepFromLo(state.player);
    if (!step || !step->pxpFloor) return true;
    const auto& floor = *step->pxpFloor;
    if (floor.normal.z < .6f) return true;
    auto* root = floor.axpd[1].paloRoot;
    if (root && (!solid(root) || !FAloStill(root))) return false;
    for (const auto& node : body.nodes)
        for (unsigned j = 0; j < node.count; ++j)
            if (node.planes[j].z >= .6f) return true;
    const auto n = Unit(floor.normal);
    const float h = glm::dot(n, glm::vec3(step->posFloor));
    if (!std::isfinite(h) || n.z < .6f) return false;
    for (auto& node : body.nodes) node.Surface(n, h);
    return true;
}

void Pose(Motion& f)
{
    const auto& b = f.body;
    const auto root = b.basis * glm::transpose(f.initialBasis);
    std::array<glm::mat3, Body::Count> rotations;
    const auto align = [&](int a, int end) {
        return Turn(root * (f.initial[end] - f.initial[a]), b.nodes[end].p - b.nodes[a].p) * root;
    };
    for (int i = 0; i < 4; ++i)
    {
        rotations[i] = align(i, i + 4);
        rotations[i+4] = rotations[i+8] = align(i + 4, i + 8);
    }
    rotations[Trunk] = root;
    rotations[Body::Head] = align(Trunk, Body::Head);
    for (auto& joint : f.joints)
    {
        const auto k = joint.pivot == Tail ? Trunk : joint.pivot;
        const auto& r = rotations[k];
        joint.displayed = glm::mat4(r) * joint.start;
        joint.displayed[3] = glm::vec4(b.nodes[k].p + r * (glm::vec3(joint.start[3]) - f.initial[k]), 1);
    }
}

// Blend the live posture in a moving chest frame. Interpolating every joint
// straight through the ground pose would collapse the skeleton mid-turn.
glm::mat3 Axes(const glm::mat4& m)
{
    const auto x = Unit(glm::vec3(m[0]), {1,0,0});
    const auto z = Unit(glm::cross(x, glm::vec3(m[1])), {0,0,1});
    return {x, glm::cross(z,x), z};
}

void Stand(Motion& f, float advance)
{
    const auto* chest = &f.joints[f.chest];
    const auto from = glm::vec3(chest->displayed[3]);
    const auto to = glm::vec3(chest->native[3]);
    const auto a = Axes(chest->displayed);
    const auto b = Axes(chest->native);
    const auto frame = glm::mat3_cast(glm::slerp(glm::quat_cast(a), glm::quat_cast(b), advance));
    const auto origin = glm::mix(from, to, advance);
    for (auto& joint : f.joints)
    {
        const auto src = glm::transpose(a) * (glm::vec3(joint.displayed[3]) - from);
        const auto dst = glm::transpose(b) * (glm::vec3(joint.native[3]) - to);
        const auto r0 = glm::transpose(a) * Axes(joint.displayed);
        const auto r1 = glm::transpose(b) * Axes(joint.native);
        const auto r = glm::mat3_cast(glm::slerp(glm::quat_cast(r0), glm::quat_cast(r1), advance));
        joint.displayed = glm::mat4(frame * r * glm::transpose(Axes(joint.native)) * glm::mat3(joint.native));
        joint.displayed[3] = glm::vec4(origin + frame * glm::mix(src, dst, advance), 1);
    }
}
// Support is measured at the visible surface. An ankle can satisfy its
// sphere constraint while the tip of a long shoe is inside the pavement.
struct Contacts
{
    std::array<float, Tail + 1> clearance;
    glm::vec3 tailTip{};
    size_t vertices = 0;
    float minimum = 1000.f;
    int group = -1;
    Contacts() { clearance.fill(1000.f); }
};

Contacts Measure(Motion& f, glm::vec3 n, float h)
{
    Contacts out;
    const auto* binds = PaabindOfAlo(f.player);
    if (!binds || !f.player->pglobset) return out;
    const auto& groups = f.player->pglobset->aglob;
    auto& palette = f.palette;
    for (size_t i = 0; i < groups.size() && i < binds->size() && i < f.owners.size(); ++i)
    {
        const auto& g = groups[i];
        const auto& owners = f.owners[i];
        if (g.avtx.empty() || owners.size() != (*binds)[i].size() ||
            !FAloGlobShown(f.player, g.n0, !(g.grfGroup & 0x800)) ||
            !FGlobBoneMatricesOf(binds, int(i), &palette)) continue;
        for (const auto& v : g.avtx)
        {
            float sum = 0;
            glm::vec3 point(0);
            int maxWeight = 0, part = Body::Pelvis;
            for (int j = 0; j < 4; ++j)
            {
                if (!v.aw[j] || v.abone[j] >= palette.size()) continue;
                if (maxWeight < v.aw[j]) { maxWeight = v.aw[j]; part = owners[v.abone[j]]; }
                point += float(v.aw[j]) * glm::vec3(palette[v.abone[j]] * glm::vec4(v.pos,1));
                sum += v.aw[j];
            }
            if (!sum) continue;
            const float distance = glm::dot(n, point) / sum - h;
            ++out.vertices;
            if (part == Tail && distance < out.clearance[Tail]) out.tailTip = point / sum;
            out.clearance[part] = std::min(out.clearance[part], distance);
            if (distance < out.minimum) { out.group = int(i); out.minimum = distance; }
        }
    }
    return out;
}

void PlacePart(Motion& f, int part, glm::vec3 from, glm::vec3 to, const glm::mat3& rotation)
{
    for (auto& j : f.joints)
    {
        if (j.pivot != part) continue;
        auto& m = j.xf->matWorld;
        const auto p = to + rotation * (glm::vec3(m[3]) - from);
        m = glm::mat4(rotation) * m;
        m[3] = {p, 1};
    }
}

// Corrections only touch this draw. Neither the live collision capsule nor
// the solved pose for the next tick inherits any of these adjustments.
void GroundPose(Motion& f, glm::vec3 center)
{
    const auto* step = PstepFromLo(f.player);
    if (!step) return;
    glm::vec3 n(0,0,1);
    float h = center.z + step->vecBase.z;
    if (step->pxpFloor && step->pxpFloor->normal.z >= .6f)
    {
        n = Unit(step->pxpFloor->normal);
        h = glm::dot(n, glm::vec3(step->posFloor));
    }
    if (!std::isfinite(h)) return;
    // The animation blend moves the skeleton back to the native pose, but its
    // shoe soles and tail must stay supported until control actually returns.
    constexpr float clearance = .5f, tailClearance = 1.25f;
    const auto contacts = Measure(f, n, h);
    const auto& gap = contacts.clearance;
    // The projected torso is rigid. Preserve shoulder and hip spacing.
    const float torsoGap = std::min({gap[Body::Head], gap[Trunk], gap[0], gap[1], gap[2], gap[3]});
    const float lift = std::clamp(clearance - torsoGap, 0.f, 4.f);
    if (lift > 0.f)
        for (auto& joint : f.joints) joint.xf->matWorld[3] += glm::vec4(n * lift, 0);
    for (int i = 0; i < 4; ++i)
    {
        const auto correction = [&](float distance) {
            return std::clamp(clearance - lift - distance, 0.f, 38.f);
        };
        const float foot = correction(gap[i+8]);
        const float knee = correction(std::min(gap[i+4], gap[i]));
        if (foot <= 0.f && knee <= 0.f) continue;
        const auto& limb = f.limbs[i];
        const glm::vec3 a(limb.upper->matWorld[3]), b(limb.lower->matWorld[3]);
        const glm::vec3 c(limb.end->matWorld * glm::vec4(limb.offset, 1));
        const auto dst = Plant(a, b, c + n * foot, f.body.upper[i], f.body.lower[i], n, glm::dot(b,n) + knee);
        PlacePart(f, i, a, a, Turn(b-a, dst.mid-a));
        PlacePart(f, i+4, b, dst.mid, Turn(c-b, dst.tip-dst.mid));
        PlacePart(f, i+8, c, dst.tip, glm::mat3(1));
    }
    if (f.tail && gap[Tail] + lift < tailClearance)
    {
        const glm::vec3 root(f.tail->matWorld[3]);
        const auto v = contacts.tailTip + n * lift - root;
        const float length = glm::length(v);
        if (length > 1.f)
        {
            const float z = std::clamp(h + tailClearance - glm::dot(root,n), -length, length);
            const auto across = Unit(v - n * glm::dot(v, n), f.body.basis[1]);
            const auto goal = across * std::sqrt(std::max(0.f, length * length - z * z)) + n * z;
            PlacePart(f, Tail, root, root, Turn(v, goal));
        }
    }
    if (!f.trace) return;
    const auto measured = Measure(f, n, h);
    std::printf("vehicle skin: t=%d points=%zu ground=%.3f distance=%.2f group=%d", g_iframeHarness,
                measured.vertices, h, measured.minimum, measured.group);
    for (int i = 0; i <= Tail; ++i)
        if (measured.clearance[i] < 999.f) std::printf(" %d=%.2f", i, measured.clearance[i]);
    std::printf("\n");
}
} // namespace

void Clear() { state = {}; }

ALO* Player(const SW* world)
{
    return state.player && world && state.world == world && world->serial == state.serial ? state.player : nullptr;
}

void Release(SW* world, ALO* actor, const std::array<ALOPAIR*, 4>& limbs,
             glm::vec3 offset, glm::vec2 travel, glm::vec2 outward, glm::vec2 carry)
{
    Clear();
    Motion f;
    f.world = world;
    f.serial = world->serial;
    f.player = actor;
    f.carry = carry;
    f.releaseSpeed = glm::length(travel);
    f.trace = std::getenv("SLY3_VEHICLE_FALL_TRACE") != nullptr;
    if (!Bind(f, limbs, offset) || !f.body.Launch({travel,0}, {outward,0}))
    {
        if (f.trace) std::printf("vehicle fall: incompatible pose, retain ordinary exit\n");
        return;
    }
    f.initialBasis = f.body.basis;
    for (int i = 0; i < Body::Count; ++i) f.initial[i] = f.body.nodes[i].p;
    f.previous = f.body.center;
    f.drop = .64f + .24f * std::clamp((f.releaseSpeed - 550.f) / 650.f, 0.f, 1.f);
    if (f.trace)
    {
        std::printf("vehicle fall: launch frame=%d kmh=%.3f hold=%.3f joints=%zu offset=%.3f rig=%zu\n",
            g_iframeHarness, f.releaseSpeed * .036f, f.drop, f.joints.size(), glm::length(offset), actor->axf.size());
        for (int i = 0; i < 4; ++i)
        {
            const auto* pair = limbs[i];
            const auto start = pair->apxf[0]->matWorld;
            const glm::vec3 p = f.initial[i+8] - offset;
            std::printf("vehicle fall: limb=%d upper=%.2f lower=%.2f anchor=%.2f target=%.2f\n", i,
                f.body.upper[i], f.body.lower[i], glm::distance(p, glm::vec3(start * glm::vec4(pair->vecA0,1))),
                glm::distance(p, glm::vec3(start[3])));
        }
    }
    state = std::move(f);
}

void BeforeStep(SW* world)
{
    auto* player = Player(world);
    if (!player || player != PloPoCurrent(world) || !player->fInWorld) return;
    // Leave steering, braking and collisions to the unoccupied car. The
    // original player's swept collision keeps the get-up position reachable.
    const float t = state.age / state.drop;
    if (t >= 1.f || state.rise > 0) return;
    auto v = VelAloPos(player);
    if (!Finite(v) || std::abs(v.z) > 400.f) return;
    const auto drift = state.carry * (1.f - Ease(t));
    SetAloVelocityTo(player, glm::vec3(drift, v.z));
}

bool Draw(SW* world)
{
    if (!state.player) return false;
    auto& f = state;
    auto* actor = Player(world);
    const auto finish = [&](const char* reason) {
        if (f.trace) std::printf("vehicle fall: %s frame=%d time=%.4f\n", reason, g_iframeHarness, f.age);
        Clear();
        return false;
    };
    if (!actor || PloPoCurrent(world) != actor || !actor->fInWorld) return finish("interrupted");
    const auto* owner = dynamic_cast<const ACTOR*>(PstepFromLo(actor));
    if (!owner || owner->nSubDF4 >= 0 || owner->dmg.fDeathSent) return finish("hit");
    const auto center = PosAloCenter(actor);
    if (!Finite(center) || glm::distance(center, f.previous) > 190.f) return finish("relocated");
    const float dt = std::clamp(g_clock.dt, 0.f, .1f);
    if (!std::isfinite(dt)) return finish("clock");
    f.previous = center;
    for (auto& joint : f.joints)
    {
        // Position and rotation can share a record. Validate identities,
        // never infer the number of skipped records from the three roles.
        if (joint.index >= actor->axf.size() || actor->axf[joint.index].get() != joint.xf)
            return finish("rig changed");
        joint.native = joint.xf->matWorld;
    }
    f.age += dt;
    if (f.age <= f.drop && dt > 0.f)
    {
        if (Terrain(f.body, dt) && f.body.Advance(dt, center)) Pose(f);
        else
        {
            if (f.trace) std::printf("vehicle fall: lost surface at %.3f\n", f.age);
            f.drop = f.age;
        }
    }
    if (f.age > f.drop)
    {
        const float was = Ease(f.rise);
        f.rise = std::min(1.f, f.rise + dt / .66f);
        const float now = Ease(f.rise);
        if (now >= 1.f) return finish("recovered");
        Stand(f, (now - was) / (1.f - was));
    }
    for (const auto& joint : f.joints) joint.xf->matWorld = joint.displayed;
    GroundPose(f, center);
    if (f.trace)
        std::printf("vehicle fall: frame=%d time=%.4f ground=%u up=%.3f error=%.3f rise=%.3f anchor=%.2f,%.2f,%.2f torso=%.2f,%.2f,%.2f\n",
            g_iframeHarness, f.age, f.body.grounded, f.body.basis[2].z, f.body.maxError, f.rise, center.x, center.y,
            center.z, f.body.center.x, f.body.center.y, f.body.center.z);
    return true;
}
}
#endif
