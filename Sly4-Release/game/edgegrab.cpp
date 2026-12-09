#include "edgegrab.h"
#include "player.h"

#include "havok_native.h"
#include "havok_ps3_2011.h"
#include "hkx.h"
#include "name_hash.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <limits>
#include <stdexcept>
#include <unordered_map>

namespace cane::sly4 {
namespace {

using namespace bphys;

constexpr uint32_t kEdgeGrab = ape::HashName("EdgeGrab");
constexpr uint32_t kExcludeEdgeGrab = 0xb96d7a4a;  // TagMode 0 exclusion in FUN_0026b670
constexpr Vec3 kUp{0, 1, 0};
constexpr float kPi = 3.14159265358979323846f;

Vec3 vec(const V3& v) { return {v[0], v[1], v[2]}; }

void store(float dst[3], const Vec3& src) {
    dst[0] = src.x;
    dst[1] = src.y;
    dst[2] = src.z;
}

bool hasPropertyKey(std::span<const uint8_t> bytes, uint32_t key) {
    const std::array<uint8_t, 4> encoded{uint8_t(key), uint8_t(key >> 8), uint8_t(key >> 16), uint8_t(key >> 24)};
    return std::search(bytes.begin(), bytes.end(), encoded.begin(), encoded.end()) != bytes.end() ||
           std::search(bytes.begin(), bytes.end(), encoded.rbegin(), encoded.rend()) != bytes.end();
}

struct PropertyTags {
    bool edge = false, excluded = false;
};

std::unordered_map<std::string, PropertyTags> loadTags(const hp::Bytes& native) {
    // HKN1's physics table omits the body's hkpProperty array. Read the
    // retained packfile when it contains either tag that the edge query uses.
    const auto header = hp::hkn::header(native.data(), native.size());
    if (!header) return {};
    const auto tail = std::span(native).subspan(header->nativeSize, header->tailSize);
    if (!hasPropertyKey(tail, kEdgeGrab) && !hasPropertyKey(tail, kExcludeEdgeGrab)) return {};

    uint32_t codec = 0;
    const auto file = hp::hkn::tailForm(native, &codec);
    const auto& layout = hp::hk::ps3Havok2011Layout();
    const auto doc = hp::hk::read(file, layout);
    std::unordered_map<std::string, PropertyTags> tags;
    for (const auto* body : doc.all("hkpRigidBody", layout)) {
        if (const auto* props = body->get("properties")) {
            for (const auto& prop : props->a) {
                if (!prop.st) continue;
                const auto key = uint32_t(prop.st->i("key"));
                if (key != kEdgeGrab && key != kExcludeEdgeGrab) continue;
                const auto* value = prop.st->get("value");
                if (!value || !value->st || !uint32_t(value->st->i("data"))) continue;
                auto& tag = tags[body->s("name")];
                if (key == kEdgeGrab) tag.edge = true;
                else tag.excluded = true;
            }
        }
    }
    return tags;
}

struct Reader {
    std::span<const uint8_t> data;

    uint32_t word() {
        if (data.size() < 4) throw std::runtime_error("GBED: truncated word");
        const uint32_t value = hp::le32(data.data());
        data = data.subspan(4);
        return value;
    }
    unsigned mask() {
        if (data.size() < 3) throw std::runtime_error("GBED: truncated edge flags");
        const unsigned value = unsigned(data[0] != 0) | (unsigned(data[1] != 0) << 1) | (unsigned(data[2] != 0) << 2);
        data = data.subspan(3);
        return value;
    }
    std::string_view name() {
        const uint32_t length = word();
        if (length > data.size()) throw std::runtime_error("GBED: truncated body name");
        const std::string_view value(reinterpret_cast<const char*>(data.data()), length);
        data = data.subspan(length);
        return value;
    }
};

}  // namespace

void EdgeGrabGeometry::Load(const hp::Bytes& native, std::span<const uint8_t> bytes,
                            const std::vector<BodyCinfo>& bodies) {
    if (bodies.empty()) return;
    const auto tags = loadTags(native);
    std::unordered_map<std::string_view, std::vector<Face>> tables;
    if (!bytes.empty()) {
        Reader reader{bytes};
        if (reader.word() != 1) throw std::runtime_error("GBED: unsupported version");
        const uint32_t count = reader.word();
        for (uint32_t i = 0; i < count; ++i) {
            const auto name = reader.name();
            reader.word();  // total valid edges
            const uint32_t faces = reader.word();
            constexpr size_t faceSize = 4 + 3 + 3 * 4;
            if (faces > reader.data.size() / faceSize) throw std::runtime_error("GBED: truncated face table");
            auto& table = tables[name];
            table.reserve(faces);
            for (uint32_t j = 0; j < faces; ++j) {
                const uint32_t key = reader.word();
                const unsigned mask = reader.mask();
                table.push_back({key, mask, {reader.word(), reader.word(), reader.word()}});
            }
            std::sort(table.begin(), table.end(), [](const Face& a, const Face& b) { return a.key < b.key; });
        }
    }
    for (const auto& body : bodies) {
        if (!body.shape || body.trigger) continue;
        const auto tag = tags.find(body.name);
        auto table = tables.find(body.name);
        if (tag == tags.end() && table == tables.end()) continue;
        auto& surface = m_surfaces[body.shape];
        if (tag != tags.end()) {
            surface.tagged = tag->second.edge;
            surface.ignored = tag->second.excluded;
        }
        if (table != tables.end() && body.shape->type == ShapeType::Mesh) surface.faces = std::move(table->second);
    }
}

bool EdgeGrabGeometry::Find(const World& world, const CapsuleShape& capsule, const Transform& from,
                            const Vec3& delta, float tolerance, int tagMode, float supportRadius, float normalYCosMax,
                            EdgeContact& result) const {
    if (tagMode == 3 || (tagMode == 1 && m_surfaces.empty())) return false;
    Aabb query = capsule.aabb(from, tolerance);
    query.add(capsule.aabb({from.r, from.t + delta}, tolerance));
    std::vector<BodyId> bodies;
    world.queryAabb(query, bodies);

    float bestFraction = 1.0f;
    float bestDistance = std::numeric_limits<float>::infinity();
    for (const BodyId id : bodies) {
        const auto* body = world.body(id);
        if (!body || !body->shape || body->trigger || body->material.friction <= 0) continue;
        const auto found = m_surfaces.find(body->shape);
        const Surface* surface = found == m_surfaces.end() ? nullptr : &found->second;
        if ((tagMode == 1 && (!surface || !surface->tagged)) || (tagMode == 0 && surface && surface->ignored)) continue;

        const Transform localFrom = body->xf.inverse() * from;
        const Vec3 localDelta = rotateInv(body->xf.r, delta);
        const Vec3 up = rotateInv(body->xf.r, kUp);
        // FUN_0026b670 filters airborne contacts against the bottom of the
        // proxy before looking up any of their edges.
        auto supports = [&](const Vec3& contact) {
            const Vec3 relative = contact - localFrom.t;
            const float height = dot(relative, up);
            return height < supportRadius && len2(relative - up * height) < supportRadius * supportRadius;
        };
        auto candidate = [&](float fraction, float distance, const Vec3& point, const Vec3& tangent, const Vec3& forward) {
            if (fraction > bestFraction || (fraction == bestFraction && distance >= bestDistance)) return;
            bestFraction = fraction;
            bestDistance = distance;
            result = {id, point, tangent, forward};
        };
        if (body->shape->convex()) {
            const auto& shape = static_cast<const ConvexShape&>(*body->shape);
            ContactPoint hit;
            float fraction;
            if (!linearCastConvex(capsule, localFrom, localDelta, shape, {}, tolerance, fraction, hit)) continue;
            if (!supports(hit.position)) continue;
            const float y = dot(hit.normal, up);
            if (y > normalYCosMax || y < -normalYCosMax) continue;
            const Vec3 normal = normalized(hit.normal - up * y);
            const float support = dot(shape.support(normal), normal) + shape.radius;
            const Vec3 point = hit.position + normal * (support - dot(hit.position, normal));
            if (dot(point - localFrom.t, up) <= 0) continue;
            candidate(fraction, len2(point - hit.position), point, normalized(cross(up, normal)), -normal);
            continue;
        }
        if (!surface || surface->faces.empty()) continue;
        const auto& mesh = static_cast<const MeshShape&>(*body->shape);
        const Aabb localQuery = transformAabb(query, body->xf.inverse());
        mesh.query(localQuery, [&](uint32_t key) {
            const auto it = std::lower_bound(surface->faces.begin(), surface->faces.end(), key,
                                             [](const Face& face, uint32_t key) { return face.key < key; });
            if (it == surface->faces.end() || it->key != key) return;
            const TriangleShape tri = mesh.triangle(key);
            ContactPoint hit;
            float fraction;
            if (!linearCastConvex(capsule, localFrom, localDelta, tri, {}, tolerance, fraction, hit) ||
                fraction > bestFraction || !supports(hit.position))
                return;

            // FUN_0026b670 projects the contact onto the nearest valid side
            // of this face. The neighboring face determines the inward direction.
            for (unsigned edge = 0; edge < 3; ++edge) {
                if (!(it->mask & (1u << edge))) continue;
                const Vec3 a = tri.v[edge], b = tri.v[(edge + 1) % 3];
                const Vec3 side = b - a;
                if (len2(side) < 1e-8f) continue;
                const Vec3 point = a + side * std::clamp(dot(hit.position - a, side) / len2(side), 0.0f, 1.0f);
                if (dot(point - localFrom.t, up) <= 0) continue;
                const Vec3 across = cross(side, up);
                if (len2(across) < 1e-8f) continue;
                Vec3 forward = normalized(across);
                if (it->adjacent[edge] < mesh.triangleCount()) {
                    const Vec3 normals = mesh.faceNormal(key) + mesh.faceNormal(it->adjacent[edge]);
                    if (dot(forward, normals) > 0) forward = -forward;
                } else if (dot(forward, tri.v[(edge + 2) % 3] - point) < 0) {
                    forward = -forward;
                }
                if (dot(forward, point - localFrom.t) <= 0) continue;
                candidate(fraction, len2(point - hit.position), point, normalized(side), forward);
            }
        });
    }
    return std::isfinite(bestDistance);
}

bool Player::tryGrabEdge(const Vec3& pos, const Vec3& step, float verticalSpeed) {
    const Tuning& t = *m_tuning;
    if (!m_edgeGeometry || m_edgeCool > 0 || m_arcTime > 0 || m_hovering ||
        !HasAbility(0x26) || !t.Float("Entity.Character.EdgeGrab.Enabled", 1) ||
        verticalSpeed > t.Float("Entity.Character.EdgeGrab.VelMax", 5.0f))
        return false;

    const float halfHeight = m_proxySize[1];
    const float radius = std::min(halfHeight, m_proxySize[0]);
    if (radius <= 0) return false;
    const Quat rotation = axisAngle(kUp, m_yaw);
    const CapsuleShape capsule({0, radius, 0}, {0, 2 * halfHeight - radius, 0}, radius);
    const Transform from{rotation, pos + rotate(rotation, vec(m_proxyOffset))};
    EdgeContact contact;
    const float supportAngle = t.Float("EntityComp.Physics.SupportSlopeMax", 75.0f) * kPi / 180.0f;
    if (!m_edgeGeometry->Find(*m_phys, capsule, from, step, t.Float("EntityComp.Physics.KeepDistance", 0.02f),
                              int(t.Float("Entity.Character.EdgeGrab.TagMode", 1)), radius * std::sin(supportAngle),
                              t.Float("Entity.Character.EdgeGrab.NormalYCosMax", 0.995f), contact))
        return false;
    float ground;
    if (GroundAt(pos.x, pos.z, pos.y, &ground) &&
        pos.y - ground < t.Float("Entity.Character.EdgeGrab.HeightMin", 1.75f))
        return false;
    const Body* body = m_phys->body(contact.body);
    if (!body) return false;
    m_hang = {contact.body, contact.point, contact.tangent, contact.forward, pos, m_yaw};
    m_mode = Mode::Hang;
    m_grounded = m_climbJump = false;
    m_attachQueue = m_speed = 0;
    m_vel[0] = m_vel[1] = m_vel[2] = 0;
    m_fight.Cancel();
    m_used = "EdgeGrab";
    m_clip.clear();
    play("Attach_Edge_Land", false, 0.25f);
    if (std::getenv("SLY4_CLIMB_DEBUG")) {
        const Vec3 point = body->xf.apply(contact.point);
        std::fprintf(stderr, "edge grab: %s point %.4f %.4f %.4f\n", body->name.c_str(), point.x, point.y, point.z);
    }
    return true;
}

// FUN_004a87f8 travels at the initial rate, then decelerates to the terminal
// rate. The third parameter is the time allowed to decelerate.
float Player::motionBlend(float time, const V3& rates, float distance) {
    const float initial = rates[0], terminal = rates[1], brakeTime = rates[2];
    if (initial <= 0 || distance <= 0) return 0;
    if (brakeTime <= 0 || terminal >= initial) return std::min(distance, time * initial);
    const float brakeDistance = 0.5f * (initial + terminal) * brakeTime;
    const float linearTime = std::max(0.0f, (distance - brakeDistance) / initial);
    if (time <= linearTime) return time * initial;
    const float decel = (initial - terminal) / brakeTime;
    const float braking = std::min(distance, brakeDistance);
    const float duration = (std::sqrt(terminal * terminal + 2 * decel * braking) - terminal) / decel;
    const float remaining = std::max(0.0f, duration - (time - linearTime));
    return distance - remaining * (terminal + 0.5f * decel * remaining);
}

void Player::hang(float dt, const PlayerInput& in) {
    const Tuning& t = *m_tuning;
    const Body* body = m_phys->body(m_hang.body);
    m_hang.time += dt;
    auto endHang = [&](const Vec3& impulse) {
        m_edgeCool = t.Float("Entity.Character.EdgeGrab.ResetTimeMin", 0.1f);
        m_mode = Mode::Air;
        m_airTime = 0;
        m_doubleJumped = m_hoverOut = false;
        store(m_vel, impulse);
    };
    if (!body) {
        endHang({});
        return;
    }

    const Vec3 point = body->xf.apply(m_hang.point);
    Vec3 forward = rotate(body->xf.r, m_hang.forward);
    forward = normalized(Vec3{forward.x, 0, forward.z});
    const Vec3 right = cross(kUp, forward);
    auto local = [&](const V3& v) { return right * v[0] + kUp * v[1] + forward * v[2]; };
    const float yaw = std::atan2(forward.x, forward.z);
    const auto* entity = m_world->Get(m_entity);
    const bool clipDone = !entity || !entity->player.clip || entity->player.done;
    auto tune = [&](const char* key, const V3& fallback) { return t.Has(key) ? t.Vec3(key) : fallback; };
    const float slopeLimit = t.Float("Entity.Character.EdgeGrab.AngleMax", 40.0f) * kPi / 180.0f;
    if (std::abs(rotate(body->xf.r, m_hang.tangent).y) >= std::sin(slopeLimit)) {
        // FUN_0015cb78 drops the player when the body's edge tilts past the limit.
        endHang(local(tune("Entity.Character.EdgeGrab.DetachImpulse", {0, 2.25f, -7.5f})));
        return;
    }
    const V3 interp = tune("Entity.Character.EdgeGrab.InterpParams", {5, 0, 0.325f});
    if (m_hang.climbing) {
        const float elapsed = m_hang.time - m_hang.climbStart;
        const float maxTime = t.Float("Entity.Character.EdgeGrab.ExitTimeMax", -1.0f);
        if (clipDone || (maxTime >= 0 && elapsed >= maxTime)) {
            endHang(local(tune("Entity.Character.EdgeGrab.ExitImpulse", {0, 0, 3.5f})));
            return;
        }
        // FUN_0015cb78 uses FUN_004a89d0 to move through ExitOffset at the
        // authored interpolation rates. The clip only determines when to exit.
        const Vec3 offset = local(tune("Entity.Character.EdgeGrab.ExitOffset", {0, 0.075f, 0.05f}));
        const float distance = len(offset);
        const float fraction = distance > 1e-5f ? motionBlend(elapsed, interp, distance) / distance : 1.0f;
        store(m_pos, point + offset * fraction);
        return;
    }

    const float blend = motionBlend(m_hang.time, interp);
    store(m_pos, m_hang.from + (point - m_hang.from) * blend);
    m_yaw = m_hang.fromYaw + std::remainder(yaw - m_hang.fromYaw, 2 * kPi) * blend;
    if (m_clip != "Attach_Edge_Idle" && clipDone) play("Attach_Edge_Idle", true, 0.25f);
    float dx, dz, magnitude;
    stickDir(in, &dx, &dz, &magnitude);
    const float joyMin = t.Float("Entity.Character.EdgeGrab.ExitJoyMin", 0.5f);
    const float exitAngle = t.Float("Entity.Character.EdgeGrab.ExitAngleMax", 60.0f) * kPi / 180.0f;
    const int exitMode = int(t.Float("Entity.Character.EdgeGrab.ExitMode", 1));
    m_hang.releasedStick |= magnitude < joyMin;
    m_hang.jumpQueued |= in.jump;
    if (m_hang.time < t.Float("Entity.Character.EdgeGrab.TimeMin", 0.35f)) return;
    if ((exitMode == 1 || (exitMode == 2 && m_hang.releasedStick)) &&
        magnitude >= joyMin && dot({dx, 0, dz}, forward) >= std::cos(exitAngle)) {
        m_hang.climbing = play("Attach_Edge_Climb", false, 0.25f);
        m_hang.climbStart = m_hang.time;
        return;
    }
    if (m_hang.jumpQueued && HasAbility(3)) {
        // FUN_0015cb78 transfers the Cross press to the ordinary jump.
        // The animation anchor is the lip and the airborne proxy uses its
        // authored offset from the character's origin again.
        store(m_pos, point - local(m_proxyOffset));
        const float speed = magnitude >= t.Float("Entity.Character.Move.Air.JumpDirJoyMin", 0.5f)
            ? t.Float("Entity.Character.Move.Air.SpeedMaxDefault", 7.5f) * magnitude : 0.0f;
        endHang({dx * speed, t.Float("Entity.Character.Move.Jump.PowerMaxDefault", 9.25f), dz * speed});
        m_climbJump = play("Attach_Edge_Jump", false, 0.25f);
        m_used = "Jump";
    }
}

}  // namespace cane::sly4
