#include "player.h"
#include "progress.h"
#include "hackpack-engine/game/collision_layers.h"

#include "hackpack/hp_hknative_build.h"
#include "bphys.h"
#include "bphys_native.h"
#include "world/world.h"
#include "agl/agl_internal.h"
#include "director.h"
#include "edgegrab.h"
#include "surfacetype.h"
#include "scene.h"
#include "name_hash.h"

#include <algorithm>
#include <limits>
#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace cane::sly4 {
namespace {
// the queries written before the characters had bodies (the ground rays, the lines of sight, the sweeps of a
// point) leave the enemy layer's bodies out; the proxies' own sweeps meet them
constexpr uint32_t kNoCharacterBodies = ~(1u << 9);
}  // namespace
namespace {

constexpr float kPi = 3.14159265f;
// Entity.Character.Move.Ground.PoisonJumpTime (FUN_0019fed0; not in the level's tuning): 0.35 peeked in RPCS3 g1 (0x0103d038)
constexpr float kPoisonJumpTime = 0.35f;
constexpr float kStep = 0.35f;

bphys::Vec3 v3(const float* p) { return {p[0], p[1], p[2]}; }

// FUN_00261fe0's upright proxy about its centre (Size.y above the feet): the BottomRadius sphere at the feet and the
// capsule of radius max(Size.x, Size.z) above it
std::vector<bphys::CompoundShape::Child> uprightParts(const bphys::Vec3& size, float bottom) {
    using namespace bphys;
    const float radius = std::max(size.x, size.z);
    return std::vector<CompoundShape::Child>{
        {std::make_shared<SphereShape>(bottom), {{}, {0, bottom - size.y, 0}}},
        {std::make_shared<CapsuleShape>(Vec3{0, size.y - radius, 0},
                                       Vec3{0, radius + bottom - size.y, 0}, radius), {}},
    };
}

float wrapPi(float a) {
    while (a > kPi) a -= 2 * kPi;
    while (a < -kPi) a += 2 * kPi;
    return a;
}

// FUN_00153a28 builds the frame at the upper end of the capsule span.
bphys::Vec3 poleUp(const ClimbPath& path, float s, float halfHeight, bphys::Vec3* top = nullptr) {
    auto a = v3(path.Pos(s - halfHeight).data()), b = v3(path.Pos(s + halfHeight).data());
    if (b.y < a.y) std::swap(a, b);
    if (top) *top = b;
    const auto line = b - a;
    if (len2(line) <= 1e-8f) return {0, 1, 0};
    return normalized(line);
}

bphys::Vec3 poleForward(const bphys::Vec3& up, float yaw) {
    return normalized(cross(cross(up, {std::sin(yaw), 0, std::cos(yaw)}), up));
}

bphys::Vec3 polePose(const bphys::Vec3& anchor, const bphys::Vec3& up, float yaw, const V3& offset) {
    const auto forward = poleForward(up, yaw);
    const auto right = cross(up, forward);
    return anchor - up * offset[1] - right * offset[0] - forward * offset[2];
}

bphys::Quat poleRotation(const bphys::Vec3& up, float yaw) {
    const auto forward = poleForward(up, yaw);
    const auto right = cross(up, forward);
    return bphys::toQuat({{{right.x, up.x, forward.x},
                          {right.y, up.y, forward.y},
                          {right.z, up.z, forward.z}}});
}

// FUN_00153a28's frames: up = the pole axis, forward = `toward` across it (the right row is up x toward); a toward
// along the axis falls back to `fallback`
bphys::Quat poleFrame(const bphys::Vec3& up, const bphys::Vec3& toward, const bphys::Vec3& fallback) {
    auto right = cross(up, toward);
    if (len2(right) < 1e-10f) right = cross(up, fallback);
    if (len2(right) < 1e-10f) right = cross(up, bphys::Vec3{0, 0, 1});
    right = normalized(right);
    const auto forward = cross(right, up);
    return bphys::toQuat({{{right.x, up.x, forward.x},
                          {right.y, up.y, forward.y},
                          {right.z, up.z, forward.z}}});
}

// FUN_0074c0c8: the slerp, a lerp when the two are within acos 0.99
bphys::Quat slerpRotation(const bphys::Quat& from, bphys::Quat to, float weight) {
    float d = from.x * to.x + from.y * to.y + from.z * to.z + from.w * to.w;
    if (d < 0) d = -d, to = {-to.x, -to.y, -to.z, -to.w};
    float a = 1 - weight, b = weight;
    if (d <= 0.99f) {
        const float angle = std::acos(std::min(d, 1.0f)), sine = std::sin(angle);
        a = std::sin(a * angle) / sine;
        b = std::sin(b * angle) / sine;
    }
    return bphys::normalized({from.x * a + to.x * b, from.y * a + to.y * b, from.z * a + to.z * b, from.w * a + to.w * b});
}

bphys::Quat blendApproachRotation(const bphys::Quat& from, const bphys::Quat& to, float weight) {
    const float dot = from.x * to.x + from.y * to.y + from.z * to.z + from.w * to.w;
    const float target = dot < 0 ? -weight : weight;
    const float current = 1 - weight;
    return bphys::normalized({from.x * current + to.x * target, from.y * current + to.y * target,
                              from.z * current + to.z * target, from.w * current + to.w * target});
}

bphys::Vec3 springUp(const ClimbPath& path) {
    auto up = path.Length() > 1e-5f ? v3(path.Tangent(0).data())
                                    : normalized(cross(v3(path.forward.data()), v3(path.right.data())));
    return up.y < 0 ? -up : up;
}

bphys::Quat springRotation(const ClimbPath& path, float turn = 0) {
    // FUN_0015a898 uses the upward spline tangent and the reversed authored forward.
    const auto up = springUp(path);
    const auto right = normalized(cross(up, -v3(path.forward.data())));
    const auto forward = cross(right, up);
    return bphys::axisAngle(up, turn) * bphys::toQuat({{{right.x, up.x, forward.x},
                                                      {right.y, up.y, forward.y},
                                                      {right.z, up.z, forward.z}}});
}

float poleFacing(const ClimbPath& path, float s, float halfHeight) {
    const auto up = poleUp(path, s, halfHeight);
    const auto axis = v3(path.right.data());
    const auto forward = axis - up * dot(axis, up);
    return std::atan2(forward.x, forward.z);
}

bphys::Vec3 ziplineOffset(float yaw, float roll, const V3& offset) {
    const bphys::Vec3 forward{std::sin(yaw), 0, std::cos(yaw)};
    const bphys::Vec3 right = cross({0, 1, 0}, forward);
    return rotate(bphys::axisAngle(forward, roll), right * offset[0] + bphys::Vec3{0, offset[1], 0}) + forward * offset[2];
}

V3 ziplineSwingFactors(const Tuning& tuning) {
    constexpr const char* key = "Entity.Character.Move.Climb.Zipline.SwingFactorIGC";
    return tuning.Has(key) ? tuning.Vec3(key) : V3{10.0f, 12.5f, 31.5f};
}

struct SidleFrame {
    bphys::Vec3 position, tangent, right, forward;

    float Yaw() const { return std::atan2(forward.x, forward.z); }
};

SidleFrame sidleFrame(const ClimbSet& climbs, const ClimbPath& path, float s, float halfWidth) {
    const float length = path.Length();
    const float lo = std::max(0.0f, s - halfWidth);
    const float hi = std::min(length, s + halfWidth);
    SidleFrame frame;
    frame.position = v3(path.Pos(s).data());
    frame.tangent = v3(path.Tangent(s).data());
    // FUN_0015bc18 bridges the width of the proxy with two samples so
    // the pose turns with the ledge across a bend.
    if (hi - lo >= 0.0001f * length && hi > lo) {
        const auto a = v3(path.Pos(lo).data()), b = v3(path.Pos(hi).data());
        if (len2(b - a) > 0) {
            frame.position = a + (b - a) * ((s - lo) / (hi - lo));
            frame.tangent = normalized(b - a);
        }
    }
    frame.right = frame.tangent;
    frame.forward = normalized(cross(frame.right, {0, 1, 0}));
    auto outward = v3(path.forward.data());
    if (path.sidleGuide >= 0 && length > 0) {
        const auto& guide = climbs.Path(path.sidleGuide);
        outward = v3(guide.Pos(s / length * guide.Length()).data()) - frame.position;
    }
    if (dot(frame.forward, outward) < 0) {
        frame.right = -frame.right;
        frame.forward = -frame.forward;
    }
    return frame;
}

float sidleMotion(const world::AnimPlayer& anim, float dt) {
    if (!anim.clip || anim.clip->duration <= 0 || anim.clip->motion.empty()) return 0;
    const auto& clip = *anim.clip;
    const float next = anim.time + anim.speed * dt;
    const float loops = std::floor(next / clip.duration);
    const auto from = clip.Motion(anim.time), to = clip.Motion(next - loops * clip.duration);
    const auto first = clip.Motion(0), last = clip.Motion(clip.duration);
    return len(v3(to.data()) - v3(from.data()) + (v3(last.data()) - v3(first.data())) * loops);
}

// FUN_00128230 takes the local physics offset, adds the proxy half-height on Y, then adds CamPosOffset.
V3 cameraAnchor(const world::World& w, const world::EntityDef* def,
                const std::vector<const ape::XmblDocument*>& docs, const Tuning* tuning,
                V3& proxySize, V3& proxyOffset, float& proxyMass) {
    const uint32_t nameKey = ape::HashName("Name");
    for (int depth = 0; def && depth < 8; ++depth) {
        for (auto list = def->node.FirstChild("components"); list; list = list.NextSibling("components")) {
            for (auto ref = list.FirstChild("component"); ref; ref = ref.NextSibling("component")) {
                const char* id = ref.GetString(nameKey);
                if (!id) continue;
                const uint32_t hash = ape::HashName(id);
                for (const ape::XmblDocument* doc : docs) {
                    const auto entities = doc->FindRoot("ENTITIES");
                    for (auto components = entities.FirstChild("components"); components; components = components.NextSibling("components")) {
                        for (auto physics = components.FirstChild("PHYSICS"); physics; physics = physics.NextSibling("PHYSICS")) {
                            const char* name = physics.GetString(nameKey);
                            if (!name || ape::HashName(name) != hash) continue;
                            V3 size, offset;
                            const V3 defaultSize{0.65f, 1.0f, 0.5f}, zero{};
                            physics.GetVec3(ape::HashName("Size"), size.data(), defaultSize.data());
                            physics.GetVec3(ape::HashName("Offset"), offset.data(), zero.data());
                            proxySize = size;
                            proxyOffset = offset;
                            physics.GetFloat(ape::HashName("Mass"), &proxyMass, 100.0f);
                            const V3 camera = tuning && tuning->Has("Entity.Character.CamPosOffset")
                                ? tuning->Vec3("Entity.Character.CamPosOffset") : V3{0.0f, 0.1f, 0.0f};
                            return {offset[0] + camera[0], offset[1] + size[1] + camera[1], offset[2] + camera[2]};
                        }
                    }
                }
            }
        }
        const char* parent = def->node.GetString("FROM");
        def = parent ? w.Def(parent) : nullptr;
    }
    return {};
}

}  // namespace

Player::Player() = default;
Player::~Player() { removeProxy(); }

void Player::LoadCollision(const hp::Cooked& cooked, std::function<void(const std::string&)> log) {
    removeProxy();
    bphys::WorldCinfo ci;
    if (m_tuning) ci.gravity.y = m_tuning->Float("Havok.Default.Gravity", ci.gravity.y);
    m_phys = std::make_shared<bphys::World>(ci);
    // the layers' table: FUN_00341e24 builds the same hkpGroupFilter table as the Hackpack's (computed from
    // its calls: identical to game::kCollisionLayers, RPCS3-read there); before, every layer met every other
    for (int layer = 0; layer < 32; ++layer) m_phys->filter().layerMask[layer] = game::kCollisionLayers[layer];
    m_colParts.clear();
    m_stepColParts = false;
    m_dynamicItems = 0;
    m_landing.clear();
    // FUN_001fd7d8, the ItemCollect's contact point callback: an item with h_7a3fbffb that meets a fixed or
    // keyframed body while not rising (its body's linear velocity y <= 0) disables that contact (CONTACT_IS_DISABLED)
    // and is flagged to land; the item update then rays down for the ground (Player::landItem)
    m_phys->onContactDisable = [this](const bphys::Body& a, const bphys::Body& b) {
        if (m_landing.empty()) return false;
        for (const auto& [item, other] : {std::pair{&a, &b}, std::pair{&b, &a}}) {
            const auto it = m_landing.find(item->id);
            if (it == m_landing.end() || it->second) continue;
            if (other->motion != bphys::MotionType::Fixed && other->motion != bphys::MotionType::Keyframed) continue;
            if (item->linVel.y > 0) continue;
            it->second = true;
            return true;
        }
        return false;
    };
    m_nextColGroup = 0x200;
    m_edgeGeometry = std::make_shared<EdgeGrabGeometry>();
    m_surfaceTypes = std::make_shared<SurfaceTypes>();
    m_groundBody = bphys::kNoBody;
    m_climbFx = nullptr, m_climbFxPath = -1;
    m_triggerNames.clear();
    m_audioVolumes.clear();
    m_statics = 0;
    m_colStatic.clear();
    size_t files = 0, failed = 0;
    // (the HVKF files: HVKH header, HVKD data and, on the big art files, a GBED block: Cooked::resources lists only
    // the two-part ones, so read them from the chunks)
    struct File {
        std::string path;
        hp::Bytes data, edges;
    };
    std::vector<File> sources;
    for (const auto& [profile, it] : cooked.items()) {
        if (it->name() != "HVKF" || it->children.size() < 2) continue;
        const hp::CookedChunk* header = nullptr;
        const hp::CookedChunk* data = nullptr;
        const hp::CookedChunk* edges = nullptr;
        for (const auto& c : it->children) {
            if (c.name() == "HVKH") header = &c;
            if (c.name() == "HVKD") data = &c;
            if (c.name() == "GBED") edges = &c;
        }
        if (!header || !data) continue;
        hp::Bytes storage;
        const auto view = cooked.payloadView(*data, storage);
        File& source = sources.emplace_back(File{hp::Cooked::headerPath(cooked.raw, *header), hp::Bytes(view.begin(), view.end()), {}});
        if (edges) {
            const auto edgeData = cooked.payloadView(*edges, storage);
            source.edges.assign(edgeData.begin(), edgeData.end());
        }
    }
    for (const File& r : sources) {
        // the level's own files (Levels\<Episode>\<Level>\*.hkx: the art's collision, the gameplay file's triggers);
        // the props' files are per-instance shapes their entities stand in for (not yet placed)
        std::string path = r.path;
        std::replace(path.begin(), path.end(), '\\', '/');
        if (std::getenv("SLY4_COLLISION_DEBUG")) std::fprintf(stderr, "resource %s %zu\n", path.c_str(), r.data.size());
        // the props' files (Props/<Episode>/<Name>/<Name>.hkx: COL_<Name> and its breakable chunks): kept as
        // templates, placed at the level's instances of STATIC_<Name> (PlaceProps)
        const bool prop = path.starts_with("Props/");
        // the other world files' trigger bodies too (the original makes an instance of every body a definition's
        // objPrefix names, whatever file holds it: Effects/WeatherSystems/Rain.hkx's TriggerWeather_LightRain01, a 381 m
        // sphere about the origin, is Japan Rooftops' rain (RPCS3: its TriggerWeather object, vtable 0xb1afc0); the
        // iProps' files are per-instance templates like the props')
        const bool level = path.starts_with("Levels/");
        // the iProps' files (iProps/<Episode>/<Name>/<Name>.hkx) hold the bodies their definitions' colObjName
        // name (PARCratePalletA: COL_PARCratePalletA): a placed instance gets its own copy, as the props' (RPCS3
        // ref/memscan: the 18 INST_PARCratePalletA*, 10 INST_FireHydrantA*, 4 INST_MailboxA*, 2
        // INST_PARExhaustVent*, INST_PARFenceRamp bodies on layer 2; a guard stands on INST_PARCratePalletA013)
        const bool iprop = path.starts_with("iProps/");
        const bool vehicle = path.starts_with("Vehicles/");
        // (the level's <Level>_Audio.hkx: the ambient / sound zone trigger volumes; not the player's triggers)
        const bool audio = path.ends_with("_Audio.hkx");
        std::optional<hp::Bytes> native;
        if (hp::hkn::isNative(r.data.data(), r.data.size())) {
            native = r.data;
        } else {
            try {
                native = hp::hkn::buildNative(r.data);
            } catch (const std::bad_alloc&) {
                throw;
            } catch (const std::exception&) {
            }
        }
        bphys::HkxPhysics hk;
        std::string err;
        if (!native || !bphys::loadNativePhysics(native->data(), native->size(), hk, &err)) {
            ++failed;
            if (log) log("collision " + path + ": " + (native ? err : "not converted"));
            if (std::getenv("SLY4_COLLISION_DEBUG")) std::fprintf(stderr, "file %s failed: %s\n", path.c_str(), err.c_str());
            continue;
        }
        ++files;
        if (audio) {
            for (const bphys::BodyCinfo& b : hk.bodies)
                if (b.shape) {
                    const bphys::Aabb box = b.shape->aabb(bphys::Transform{}, 0);
                    m_audioVolumes.push_back({b.name, {b.rotation.x, b.rotation.y, b.rotation.z, b.rotation.w},
                                              {b.position.x, b.position.y, b.position.z}, {box.lo.x, box.lo.y, box.lo.z},
                                              {box.hi.x, box.hi.y, box.hi.z}});
                }
            continue;
        }
        if (level || prop || iprop || vehicle) {
            try {
                m_edgeGeometry->Load(*native, r.edges, hk.bodies);
            } catch (const std::bad_alloc&) {
                throw;
            } catch (const std::exception& e) {
                if (log) log("edge grab " + path + ": " + e.what());
            }
            try {
                m_surfaceTypes->Load(*native, hk.bodies);
            } catch (const std::bad_alloc&) {
                throw;
            } catch (const std::exception& e) {
                if (log) log("surface types " + path + ": " + e.what());
            }
        }
        // the props' static collision (FUN_003451c0, the level's set-up): every loaded file's COLSTATIC_<Name>
        // body by name; each level geometry instance of STATIC_<Name> gets a copy at its own transform (PlaceProps)
        if (prop || iprop || vehicle)
            for (const bphys::BodyCinfo& b : hk.bodies)
                if (b.shape && !b.trigger && b.name.starts_with("COLSTATIC_"))
                    m_colStatic.emplace(ape::HashName("STATIC_" + b.name.substr(10)), b);
        if (iprop || vehicle) {
            // Entity definitions use these bodies by colObjName, including
            // collision attached to moving vehicle parts.
            for (const bphys::BodyCinfo& b : hk.bodies)
                if (b.shape && !b.trigger) m_propBodyByName.emplace(ape::HashName(b.name), b);
            if (iprop) continue;
        }
        if (prop) {
            const std::string name = path.substr(path.rfind('/') + 1, path.size() - path.rfind('/') - 5);
            if (std::getenv("SLY4_COLLISION_DEBUG"))
                for (const bphys::BodyCinfo& b : hk.bodies)
                    if (b.shape) {
                        bphys::Transform xf{b.rotation, b.position};
                        const bphys::Aabb box = b.shape->aabb(xf, 0);
                        std::fprintf(stderr, "propbody %s %s type %d trig %d filter %#x (%.1f %.1f %.1f)-(%.1f %.1f %.1f)\n", path.c_str(), b.name.c_str(),
                                     int(b.shape->type), int(b.trigger), b.collisionFilterInfo, box.lo.x, box.lo.y, box.lo.z, box.hi.x, box.hi.y, box.hi.z);
                    }
            // every solid body by its own name: an item definition's colObjName picks it (PlaceProps)
            for (const bphys::BodyCinfo& b : hk.bodies)
                if (b.shape && !b.trigger) m_propBodyByName.emplace(ape::HashName(b.name), b);
            for (bphys::BodyCinfo& b : hk.bodies)
                if (b.shape && b.name == "COL_" + name) m_propTemplates.emplace(ape::HashName("STATIC_" + name), b);
            // a file of a family of props (Props/Japan/PlatformsA/PlatformsA.hkx: COL_PlatformAA, COL_PlatformAB
            // ...; El Jefe's tower floors): each COL_<X> named like the file is STATIC_<X>'s (its breakable chunks are not)
            for (bphys::BodyCinfo& b : hk.bodies)
                if (b.shape && !b.trigger && b.name.starts_with("COL_") && b.name.find("Chunk") == std::string::npos && b.name != "COL_" + name &&
                    name.size() > 5 && b.name.compare(4, name.size() - 2, name, 0, name.size() - 2) == 0)
                    m_propTemplates.emplace(ape::HashName("STATIC_" + b.name.substr(4)), b);
            continue;
        }
        if (std::getenv("SLY4_COLLISION_DEBUG")) std::fprintf(stderr, "file %s: %zu bodies (%s)\n", path.c_str(), hk.bodies.size(), err.c_str());
        if (std::getenv("SLY4_COLLISION_DEBUG"))
            for (const bphys::BodyCinfo& b : hk.bodies)
                if (b.shape) {
                    bphys::Transform xf{b.rotation, b.position};
                    const bphys::Aabb box = b.shape->aabb(xf, 0);
                    std::fprintf(stderr, "body %s %s type %d trig %d filter %#x (%.1f %.1f %.1f)-(%.1f %.1f %.1f)\n", path.c_str(), b.name.c_str(),
                                 int(b.shape->type), int(b.trigger), b.collisionFilterInfo, box.lo.x, box.lo.y, box.lo.z, box.hi.x, box.hi.y, box.hi.z);
                }
        // an actor's effect bodies (Actors/CarmelitaFox/CarmelitaFox_Effects.hkx: COL_Camilita_Projectile, a
        // 0.1 m sphere): the bodies its projectiles' colObjName name, made per shot by FUN_000ede30 (ItemShape)
        // and the shared effect files' (Effects/Common/FireBalls.hkx: COL_FireBallProjA, the fireballs of
        // DragonGateButtonA_Projectile and the turrets')
        if (path.starts_with("Actors/") || path.starts_with("Effects/"))
            for (const bphys::BodyCinfo& b : hk.bodies)
                if (b.shape && !b.trigger) m_actorBodyByName.emplace(ape::HashName(b.name), b);
        for (bphys::BodyCinfo& b : hk.bodies) {
            if (!b.shape) continue;
            if (!level && !b.trigger && !b.name.starts_with("Trigger")) continue;   // (another file's: only its triggers)
            // (the sewer's metro cars are static scene geometry with their static collision, as the original:
            // RPCS3 build/ref/metro3 lands Bentley on a car's roof had left their bodies out)
            const bool trigger = b.trigger || b.name.starts_with("Trigger");
            std::string name = b.name;
            b.motion = bphys::MotionType::Fixed;
            b.trigger = trigger;
            // the collision layer the original's level loader gives (RPCS3 memscan, hkpRigidBody
            // +0x2c: the level art's bodies 1, the trigger volumes 0)
            b.collisionFilterInfo = bphys::GroupFilter::calcFilterInfo(trigger ? kLayerTrigger : kLayerLevel);
            const bphys::BodyId id = m_phys->addBody(b);
            if (m_triggerNames.size() <= id) m_triggerNames.resize(id + 1);
            m_triggerNames[id] = trigger ? name : std::string();
            m_statics += trigger ? 0 : 1;
        }
    }
    size_t triggers = 0;
    for (const auto& n : m_triggerNames) triggers += n.empty() ? 0 : 1;
    if (log)
        log("collision: " + std::to_string(files) + " files, " + std::to_string(m_statics) + " solid bodies, " +
            std::to_string(triggers) + " triggers, " + std::to_string(failed) + " failed");
}

// a prop's collision at a world frame (scale-free): the body its definition's colObjName names (the definition reader
// FUN_000c4020 keeps colObjName at +0x90), else the STATIC_<Name> -> COL_<Name> template of a prop without one.
// Where the body goes, measured in RPCS3's rigid bodies' motion states:
// - a geometry definition's entity (objDefName: the Items) has its body at the instance's frame itself; the prop file's
//   pose of the body is the art file's layout (PlanksA.hkx: COL_PlankAB / AC / AD at x 25 / 50 / 75, PlatformsA.hkx:
//   COL_PlatformAB at (25, 0, 0)). ref/j1 (Rooftops): INST_PlankAB3 / AC4 / AD5 / AD7 and INST_PlatformAB4
//   exactly at their instances; ours stood 25-75 m away (no collision where the planks are, El Jefe's boxes missed them)
// - a prefab's entity (objInstName: EntitySimple PARWinEroof) keeps the body's pose in the prefab
//   ref/memscan A (Streets): INST_PARWinEroof55 / 56's bodies are 6.99 m above their instances (COL_PARWinEroof's pose)
bool Player::placeProp(uint32_t geomHash, const world::Mat4& m, uint32_t key, bool placed) {
    const bphys::BodyCinfo* src = nullptr;
    bool keepPose = true;
    if (const auto c = m_propCollision.find(geomHash); c != m_propCollision.end()) {
        // (only the level's own placed instances (flags bit 0: INST_PlankAC4 0x411; the prop's art template STATIC_PlankAC
        // at (50, 0, 0) is 0x410) get the definition's body)
        if (!placed) return false;
        if (const auto t = m_propBodyByName.find(c->second.col); t != m_propBodyByName.end()) src = &t->second, keepPose = c->second.keepPose;
    }
    if (!src)
        if (const auto t = m_propTemplates.find(geomHash); t != m_propTemplates.end()) src = &t->second;
    if (!src) return false;
    bphys::BodyCinfo b = *src;
    bphys::Mat3 r;
    for (int col = 0; col < 3; ++col) {
        const float l = std::sqrt(m.at(0, col) * m.at(0, col) + m.at(1, col) * m.at(1, col) + m.at(2, col) * m.at(2, col));
        for (int row = 0; row < 3; ++row) r.m[row][col] = l > 0 ? m.at(row, col) / l : 0.0f;
    }
    const bphys::Quat q = bphys::toQuat(r);
    if (keepPose) {
        b.position = bphys::rotate(q, b.position) + bphys::Vec3{m.at(0, 3), m.at(1, 3), m.at(2, 3)};
        b.rotation = q * b.rotation;
    } else {
        b.position = bphys::Vec3{m.at(0, 3), m.at(1, 3), m.at(2, 3)};
        b.rotation = q;
    }
    b.motion = bphys::MotionType::Fixed;
    // a placed entity's physics component: layer 2 (RPCS3: the INST_ / EntitySpawner_ props' bodies)
    b.collisionFilterInfo = bphys::GroupFilter::calcFilterInfo(kLayerProp);
    const bphys::BodyId id = m_phys->addBody(b);
    if (m_triggerNames.size() <= id) m_triggerNames.resize(id + 1);
    m_propBodies[key] = id;
    return true;
}

// FUN_003451c0: after the level's files are in, every geometry instance whose geometry is STATIC_<Name> and a
// loaded COLSTATIC_<Name> body exists gets that body cloned, put at the instance's transform (FUN_0091eb58
// setTransform: the instance's frame without scale; the file's own pose of the body is replaced), on layer 1 (+0x2c =
// 1), fixed, into the world (FUN_0092f348). Japan Village's 44 such props (FootbridgeA, the chimneys, the trees,
// statues, lamp posts, doors ...) had no collision before. A parked template (0x400 without the placed bit, hidden by
// World::Load at its art layout place) is not a live instance.
bool Player::placeColStatic(const hp::Instance& in, const world::Mat4& m) {
    if ((in.flags & 0x401) == 0x400) return false;
    const auto it = m_colStatic.find(in.defHash);
    if (it == m_colStatic.end()) return false;
    bphys::BodyCinfo b = it->second;
    bphys::Mat3 r;
    for (int col = 0; col < 3; ++col) {
        const float l = std::sqrt(m.at(0, col) * m.at(0, col) + m.at(1, col) * m.at(1, col) + m.at(2, col) * m.at(2, col));
        for (int row = 0; row < 3; ++row) r.m[row][col] = l > 0 ? m.at(row, col) / l : 0.0f;
    }
    b.name = in.name;
    b.rotation = bphys::toQuat(r);
    b.position = bphys::Vec3{m.at(0, 3), m.at(1, 3), m.at(2, 3)};
    b.motion = bphys::MotionType::Fixed;
    b.collisionFilterInfo = bphys::GroupFilter::calcFilterInfo(kLayerLevel);
    const bphys::BodyId id = m_phys->addBody(b);
    if (m_triggerNames.size() <= id) m_triggerNames.resize(id + 1);
    return true;
}

void Player::PlaceProps(world::World& w) {
    if (!m_phys || m_propsPlaced) return;
    const hp::Level& scene = w.Scene();
    size_t placed = 0, colParts = 0;
    for (const hp::Instance& in : scene.instances) {
        if (in.kind != "GINS") continue;
        // (G1) a placed iProp (flags bit 0: the level's own instance of a definition's geometry; its template
        // STATIC_<Name> lacks it) whose definition has <ColPart>s / <EntityChildren>: their bodies (the original's entity
        // set-up), not the geometry's own rule
        if (in.flags & 1)
            if (const auto d = m_propDefs.find(in.defHash); d != m_propDefs.end())
                if (const world::EntityDef* def = w.Def(d->second); def && AddColParts(w, *def, w.InstanceWorld(in), in.name)) {
                    ++colParts;
                    continue;
                }
        if (placeProp(in.defHash, w.InstanceWorld(in), in.nameHash, (in.flags & 1) != 0)) ++placed;
        if (placeColStatic(in, w.InstanceWorld(in))) ++placed;
    }
    m_statics += placed + colParts;
    m_propsPlaced = placed + colParts;
    if (std::getenv("SLY4_COLLISION_DEBUG")) std::fprintf(stderr, "props: %zu by their geometry, %zu ColPart entities\n", placed, colParts);
}

bool Player::AddColParts(world::World& w, const world::EntityDef& def, const world::Mat4& at, const std::string& name) {
    if (!m_phys || !def.node) return false;
    static const bool debug = std::getenv("SLY4_COLLISION_DEBUG") != nullptr;
    const uint32_t key = ape::HashName(name);
    ColPartSet set;
    set.key = key, set.name = name;
    if (const world::Entity* e = w.Find(name)) set.entity = e->id;
    const world::Entity* e = set.entity >= 0 ? w.Get(set.entity) : nullptr;
    const auto& scene = w.Scene();
    uint32_t geom = ape::HashName(def.objDefName);
    if (def.objDefName.empty()) {
        const auto source = scene.instanceByName.find(ape::HashName(def.objInstName));
        if (source != scene.instanceByName.end()) geom = scene.instances[size_t(source->second)].defHash;
    }
    const auto geometry = scene.geoms.find(geom);
    uint32_t group = 0;
    bool any = false;
    for (ape::XmbNode node = def.node.FirstChild("ColPart"); node; node = node.NextSibling("ColPart")) {
        any = true;
        const char* col = node.GetString("colObjName");
        const auto shape = col && *col ? m_propBodyByName.find(ape::HashName(col)) : m_propBodyByName.end();
        if (shape == m_propBodyByName.end()) continue;
        if (!group) group = m_nextColGroup++;
        world::ColPartBody part;
        const char* partName = node.GetString("PartName");
        part.partName = partName && *partName ? ape::HashName(partName) : 0;
        // the body takes its node's turn and the COL_ file's offset in that frame, not the file's own turn:
        // RPCS3 (ref/gate) has the PARsecurityGate doors' bodies unturned against their bones although
        // COL_PARsecurityGateDoor's file pose is turned 180 degrees about Y, and the RatTrooperTruck's / AntennaA pole's
        // at their file offsets (y +1.96 / +0.30) -- with the file's turn both open doors lay across the opening
        part.local = bphys::Transform{bphys::Quat{}, shape->second.position};
        bool keyframed = false;
        node.GetBool(ape::HashName("IsKeyframed"), &keyframed, false);
        part.keyframed = keyframed;
        float mass = 0;
        node.GetFloat(ape::HashName("Mass"), &mass, 0.0f);
        bphys::BodyCinfo body = shape->second;
        const world::Mat4 frame = e ? world::ColPartNodeFrame(*e, part.partName, w.Render()) : at;
        const bphys::Transform pose = bphys::Transform{world::RigidQuat(frame), {frame.at(0, 3), frame.at(1, 3), frame.at(2, 3)}} * part.local;
        body.name = name;
        body.position = pose.t, body.rotation = pose.r;
        int layer = world::kColPartFixedLayer;
        if (keyframed) {
            body.motion = bphys::MotionType::Keyframed, body.quality = bphys::Quality::Keyframed;
            layer = world::kColPartKeyframedLayer;
        } else if (mass > 0) {
            body.motion = bphys::MotionType::Dynamic, body.quality = bphys::Quality::Moving;
            body.mass = mass;
            node.GetFloat(ape::HashName("angularDamping"), &body.angularDamping, body.angularDamping);
            node.GetFloat(ape::HashName("gravityFactor"), &body.gravityFactor, body.gravityFactor);
            layer = world::kColPartMassLayer;
        } else {
            body.motion = bphys::MotionType::Fixed, body.quality = bphys::Quality::Fixed;
        }
        body.collisionFilterInfo = bphys::GroupFilter::calcFilterInfo(layer, int(group));
        part.body = m_phys->addBody(body);
        if (m_triggerNames.size() <= part.body) m_triggerNames.resize(part.body + 1);
        bool springEnabled = false;
        node.GetBool(0x306b6e24, &springEnabled, false);
        if (springEnabled && mass > 0 && !keyframed) {
            // FUN_000c85a8 reads the hinge and motor parameters from ColPart.
            ColPartSpring spring;
            spring.body = part.body;
            spring.partName = part.partName;
            spring.rest = pose;
            float pivot[3]{};
            node.GetVec3(0x07a80994, pivot, pivot);
            spring.localPivot = v3(pivot);
            node.GetFloat(0x46206b53, &spring.frequency, 1.0f);
            node.GetFloat(0xe3e14c49, &spring.damping, 0.0f);
            float fallback = -1.0f, angleLimit = -1.0f;
            node.GetFloat(0x471281ef, &fallback, -1.0f);
            node.GetFloat(0x9533ab5a, &angleLimit, -1.0f);
            node.GetFloat(0x9538de99, &spring.deflectAngle, fallback);
            if (spring.deflectAngle < 0) spring.deflectAngle = fallback;
            node.GetFloat(0x040c1d75, &spring.impulseScale, 1.0f);
            node.GetFloat(0x69fe7274, &spring.maxAngularImpulse, -1.0f);
            const float limit = angleLimit >= 0 ? angleLimit : fallback * 1.25f;
            spring.maxAngle = limit >= 0 ? limit * kPi / 180.0f : kPi;
            set.springs.push_back(spring);
        }
        if (debug) {
            const bphys::Aabb box = body.shape ? body.shape->aabb(bphys::Transform{pose.r, pose.t}, 0) : bphys::Aabb{};
            std::fprintf(stderr, "colpart %s %s layer %d group 0x%x %s type %d at (%.2f %.2f %.2f) box (%.2f %.2f %.2f)-(%.2f %.2f %.2f)\n", name.c_str(), col, layer, group,
                         keyframed ? "keyframed" : mass > 0 ? "dynamic" : "fixed", body.shape ? int(body.shape->type) : -1, pose.t.x, pose.t.y, pose.t.z, box.lo.x, box.lo.y,
                         box.lo.z, box.hi.x, box.hi.y, box.hi.z);
        }
        set.parts.push_back(part);
    }
    // the EntityChildren (AntennaA's AntennaAPlayer, ChimSpireB's ChimSpireBPlayer: EntitySimple with a colObjName of
    // their own): the child's body at the entity, under the body's own name, layer 23 (RPCS3 layers_paris: COL_AntennaAPlayer,
    // COL_ChimSpire?Player; the child's class setting that layer is not found yet)
    for (ape::XmbNode list = def.node.FirstChild("EntityChildren"); list; list = list.NextSibling("EntityChildren"))
        for (ape::XmbNode child = list.FirstChild("EntityChild"); child; child = child.NextSibling("EntityChild")) {
            const char* childName = child.GetString("Name");
            const world::EntityDef* cd = childName && *childName ? w.Def(childName) : nullptr;
            // (an EntitySimple child; the others are entities of their own kinds: PARFloorGrateAFrame's breakable grate)
            if (!cd || !cd->node || cd->node.NameHash() != ape::HashName("EntitySimple")) continue;
            const char* col = cd && cd->node ? cd->node.GetString("colObjName") : nullptr;
            const auto shape = col && *col ? m_propBodyByName.find(ape::HashName(col)) : m_propBodyByName.end();
            if (shape == m_propBodyByName.end()) continue;
            any = true;
            bphys::BodyCinfo body = shape->second;
            const bphys::Transform pose = world::ColliderPose(body, at);
            body.position = pose.t, body.rotation = pose.r;
            body.motion = bphys::MotionType::Fixed, body.quality = bphys::Quality::Fixed;
            body.collisionFilterInfo = bphys::GroupFilter::calcFilterInfo(kLayerEntityChild);
            const bphys::BodyId id = m_phys->addBody(body);
            if (m_triggerNames.size() <= id) m_triggerNames.resize(id + 1);
            if (debug) std::fprintf(stderr, "colchild %s %s layer %d at (%.2f %.2f %.2f)\n", name.c_str(), col, kLayerEntityChild, pose.t.x, pose.t.y, pose.t.z);
            set.children.push_back(id);
        }
    if (!any) return false;
    if (geometry != scene.geoms.end()) {
        const auto& bones = geometry->second.bones;
        for (ColPartSpring& spring : set.springs) {
            const auto bone = std::find_if(bones.begin(), bones.end(), [&](const hp::Bone& candidate) {
                return candidate.nameHash == spring.partName;
            });
            if (bone == bones.end() || !bone->parentNameHash) continue;
            const auto parent = std::find_if(set.parts.begin(), set.parts.end(), [&](const world::ColPartBody& candidate) {
                return candidate.partName == bone->parentNameHash;
            });
            if (parent == set.parts.end()) continue;
            spring.parent = parent->body;
            setColPartHinge(spring, {1, 0, 0});
            m_stepColParts = true;
        }
    }
    std::erase_if(set.springs, [](const ColPartSpring& spring) { return spring.parent == bphys::kNoBody; });
    m_colParts.push_back(std::move(set));
    return true;
}

bphys::BodyId Player::ColPartBody(const std::string& entity, uint32_t partName) const {
    const auto& sets = m_collisionOwner ? m_collisionOwner->m_colParts : m_colParts;
    const uint32_t key = ape::HashName(entity);
    for (const ColPartSet& set : sets)
        if (set.key == key)
            for (const world::ColPartBody& part : set.parts)
                if (part.partName == partName) return part.body;
    return bphys::kNoBody;
}

void Player::FollowColParts(world::World& w, float dt) {
    if (!m_phys || dt <= 0) return;
    for (ColPartSet& set : m_colParts) {
        bool keyframed = false;
        for (const world::ColPartBody& part : set.parts) keyframed |= part.keyframed;
        if (!keyframed) continue;
        const world::Entity* e = set.entity >= 0 ? w.Get(set.entity) : nullptr;
        if (!e || e->name != set.name) {
            // (an iProp is adopted when a script first names it: its parts follow from then on). The name can
            // only appear with a new entity, so a set whose entity is not there searches again only once another
            // entity came in: World::Find hashes every entity's name, and the 71 sets of Japan Village's unadopted
            // iProps searched the ~960 entities every frame (~1.4-3 ms)
            if (e || set.searched != w.NextEntityId()) {
                e = w.Find(set.name);
                set.entity = e ? e->id : -1;
                set.searched = e ? -1 : w.NextEntityId();
            }
        }
        if (!e) continue;
        static const bool debugFind = std::getenv("SLY4_COLLISION_DEBUG") != nullptr;
        if (debugFind && !set.reported) {
            set.reported = true;
            for (const world::ColPartBody& part : set.parts) {
                int bone = -1, inst = -1;
                if (e->skeleton)
                    for (size_t b = 0; b < e->skeleton->bones.size(); ++b)
                        if (ape::HashName(e->skeleton->bones[b]) == part.partName) bone = int(b);
                if (const agl::Level* r = w.Render())
                    for (size_t i = 0; i < e->parts.size(); ++i) {
                        const world::Part& p = e->parts[i];
                        const int index = p.templ >= 0 ? p.templ : p.instance;
                        if (index >= 0 && size_t(index) < r->instances.size() && r->instances[size_t(index)].nameHash == part.partName) inst = int(i);
                    }
                std::fprintf(stderr, "colpart entity %s part %#x: bone %d (of %zu) part %d (of %zu, its bone %d) model %zu invBind %zu bones %s %s %s\n", set.name.c_str(), part.partName, bone,
                             e->skeleton ? e->skeleton->bones.size() : 0, inst, e->parts.size(), inst >= 0 ? e->parts[size_t(inst)].bone : -9, e->model.size(), e->invBind.size(),
                             e->skeleton && e->skeleton->bones.size() > 0 ? e->skeleton->bones[0].c_str() : "", e->skeleton && e->skeleton->bones.size() > 1 ? e->skeleton->bones[1].c_str() : "",
                             e->skeleton && e->skeleton->bones.size() > 2 ? e->skeleton->bones[2].c_str() : "");
            }
        }
        for (const world::ColPartBody& part : set.parts) {
            if (!part.keyframed) continue;
            const bphys::Body* body = m_phys->body(part.body);
            if (!body) continue;
            // (Sly 4 steps no physics world: its queries read the bodies where they are, so the keyframe is set directly)
            const world::Mat4 frame = world::ColPartNodeFrame(*e, part.partName, w.Render());
            const bphys::Transform pose = bphys::Transform{world::RigidQuat(frame), {frame.at(0, 3), frame.at(1, 3), frame.at(2, 3)}} * part.local;
            const bphys::Vec3 dp = pose.t - body->xf.t;
            const float turn = pose.r.x * body->xf.r.x + pose.r.y * body->xf.r.y + pose.r.z * body->xf.r.z + pose.r.w * body->xf.r.w;
            if (bphys::dot(dp, dp) < 1e-10f && std::fabs(turn) > 1 - 1e-7f) continue;
            m_phys->setTransform(part.body, pose);
            static const bool debug = std::getenv("SLY4_COLLISION_DEBUG") != nullptr;
            if (debug && (bphys::dot(dp, dp) > 0.01f || std::fabs(turn) < 0.999f))
            {
                const bphys::Aabb box = body->shape->aabb(pose, 0);
                std::fprintf(stderr, "colpart follow %s -> (%.2f %.2f %.2f) box (%.2f %.2f %.2f)-(%.2f %.2f %.2f) local (%.2f %.2f %.2f)\n", set.name.c_str(), pose.t.x, pose.t.y, pose.t.z,
                             box.lo.x, box.lo.y, box.lo.z, box.hi.x, box.hi.y, box.hi.z, part.local.t.x, part.local.t.y, part.local.t.z);
            }
        }
    }
}

void Player::setColPartHinge(const ColPartSpring& spring, const bphys::Vec3& axis) {
    const auto* body = m_phys->body(spring.body);
    const auto* parent = m_phys->body(spring.parent);
    if (!body || !parent) return;
    // FUN_000e2ab0 uses the inertia around the new axis and halves it for a dynamic parent.
    const auto localAxis = rotateInv(body->xf.r, axis);
    const auto inverse = body->invInertiaLocal;
    const float inertia = dot(localAxis, {
        inverse.x > 0 ? localAxis.x / inverse.x : 0,
        inverse.y > 0 ? localAxis.y / inverse.y : 0,
        inverse.z > 0 ? localAxis.z / inverse.z : 0
    }) * (parent->isDynamic() ? 0.5f : 1.0f);
    m_phys->setLimitedHinge(spring.parent, spring.body, body->xf.apply(spring.localPivot), axis,
                            spring.maxAngle, spring.frequency * spring.frequency * inertia,
                            2.0f * spring.frequency * spring.damping * inertia);
}

void Player::loadClimbPart(const ClimbPath& path, const bphys::Vec3& point, const bphys::Vec3& velocity) {
    if (!path.colPartName || !m_phys) return;
    const auto& sets = m_collisionOwner ? m_collisionOwner->m_colParts : m_colParts;
    const auto set = std::find_if(sets.begin(), sets.end(), [&](const ColPartSet& entry) {
        return entry.key == path.colPartOwner;
    });
    if (set == sets.end()) return;
    const auto spring = std::find_if(set->springs.begin(), set->springs.end(), [&](const ColPartSpring& entry) {
        return entry.partName == path.colPartName;
    });
    if (spring == set->springs.end()) return;
    // FUN_000e8e48 rebuilds each hinge in the load direction and applies one point impulse.
    float scale = 1;
    int joints = 0;
    for (auto current = spring; current != set->springs.end() && joints < int(set->springs.size());) {
        const auto* body = m_phys->body(current->body);
        if (!body) break;
        const auto lever = point - body->xf.apply(current->localPivot);
        const float radiusSq = len2(lever);
        if (radiusSq <= 1e-8f) break;
        const auto turn = cross(lever, velocity) / radiusSq;
        const float speed = len(turn);
        if (speed <= 0.01f) break;
        setColPartHinge(*current, turn / speed);
        ++joints;
        if (current->deflectAngle >= 0)
            scale = std::min(scale, current->deflectAngle * (kPi / 180.0f) * current->frequency / speed);
        if (current->maxAngularImpulse >= 0)
            scale = std::min(scale, current->maxAngularImpulse / speed);
        const auto parent = current->parent;
        current = std::find_if(set->springs.begin(), set->springs.end(), [&](const ColPartSpring& entry) {
            return entry.body == parent;
        });
    }
    if (!joints) return;
    const auto impulse = velocity * (m_proxyMass * spring->impulseScale * (joints == 1 ? scale : 1));
    m_phys->applyPointImpulse(spring->body, impulse, point);
    if (std::getenv("SLY4_CLIMB_DEBUG"))
        std::fprintf(stderr, "climb spring %s impulse (%.4f %.4f %.4f) at (%.4f %.4f %.4f) scale %.5f\n",
                     set->name.c_str(), impulse.x, impulse.y, impulse.z, point.x, point.y, point.z, scale);
}

world::Mat4 Player::colPartMotion(const ColPartSpring& spring) const {
    if (const auto* body = m_phys->body(spring.body)) {
        const auto motion = body->xf * spring.rest.inverse();
        const auto basis = bphys::fromQuat(motion.r);
        world::Mat4 result;
        for (int r = 0; r < 3; ++r) {
            for (int c = 0; c < 3; ++c) result.at(r, c) = basis.m[r][c];
            result.at(r, 3) = motion.t[r];
        }
        return result;
    }
    return {};
}

void Player::CarryClimb() {
    // The original's attached character keeps its place in the live spline frame of the same frame while its
    // rotation is the pose's, built from the frame before (RPCS3, the bending drain pipe: Sly's position in the
    // clone's world matrix is constant to 1.5 cm through DrainPipeA_BendA/B, his rows lag it one frame).
    if (m_mode != Mode::Climb || m_climb < 0 || !m_climbs || !m_world) return;
    const ClimbPath& c = m_climbs->Path(m_climb);
    const V3 p = c.Moved({m_pos[0], m_pos[1], m_pos[2]});
    if (p[0] == m_pos[0] && p[1] == m_pos[1] && p[2] == m_pos[2]) return;
    std::copy(p.begin(), p.end(), m_pos);
    // (the drawn entity moves with it; a clip with extracted root motion is placed by the next pose instead, as
    // SetTransform restarts its motion)
    world::Entity* e = m_world->Get(m_entity);
    if (e && !(e->player.clip && e->player.extractMotion)) {
        auto transform = e->base;
        for (int i = 0; i < 3; ++i) transform.at(i, 3) = m_pos[i];
        m_world->SetTransform(*e, transform);
    }
}

world::Mat4 Player::ClimbPartMotion(uint32_t owner, uint32_t part) const {
    const auto set = std::find_if(m_colParts.begin(), m_colParts.end(), [owner](const ColPartSet& entry) {
        return entry.key == owner;
    });
    if (set != m_colParts.end())
        for (const ColPartSpring& spring : set->springs)
            if (spring.partName == part) return colPartMotion(spring);
    return {};
}

void Player::StepColParts(world::World& w, float dt, bool dynamicBodies) {
    if (!m_phys || (!m_stepColParts && !dynamicBodies && !m_dynamicItems && !m_car) || dt <= 0) return;
    // Retail FUN_00345eb8 uses the shared frame step for the entire world.
    m_phys->stepFrame(dt);
    auto* render = w.Render();
    if (!render) return;
    for (const ColPartSet& set : m_colParts) {
        if (set.springs.empty()) continue;
        const auto* entity = w.Get(set.entity);
        if (!entity || entity->name != set.name || entity->skeleton) continue;
        for (const world::Part& part : entity->parts) {
            if (part.instance < 0 || size_t(part.instance) >= render->instances.size()) continue;
            const auto& instance = render->instances[size_t(part.instance)];
            if (instance.model < 0 || size_t(instance.model) >= render->models.size()) continue;
            const auto geometry = w.Scene().geoms.find(render->models[size_t(instance.model)].geomHash);
            if (geometry == w.Scene().geoms.end() || geometry->second.bones.empty()) continue;
            // Models without a clip skeleton still have a BONS palette.
            const auto& bones = geometry->second.bones;
            const auto invWorld = instance.world.inverse();
            std::vector<float> rows(bones.size() * 12);
            bool driven = false;
            for (size_t i = 0; i < bones.size(); ++i) {
                world::Mat4 motion;
                const hp::Bone* bone = &bones[i];
                for (size_t depth = 0; bone && depth < bones.size(); ++depth) {
                    const uint32_t name = bone->nameHash;
                    const auto spring = std::find_if(set.springs.begin(), set.springs.end(),
                                                     [name](const ColPartSpring& entry) { return entry.partName == name; });
                    if (spring != set.springs.end()) {
                        motion = invWorld * colPartMotion(*spring) * instance.world;
                        driven = true;
                        break;
                    }
                    const auto parent = std::find_if(bones.begin(), bones.end(), [bone](const hp::Bone& candidate) {
                        return candidate.nameHash == bone->parentNameHash;
                    });
                    bone = parent == bones.end() ? nullptr : &*parent;
                }
                for (int r = 0; r < 3; ++r)
                    for (int c = 0; c < 4; ++c) rows[i * 12 + size_t(r * 4 + c)] = motion.at(r, c);
            }
            if (driven) agl::SetBones(*render, part.instance, rows.data(), int(bones.size()));
        }
    }
}

void Player::PlacePropAt(const std::string& geom, const world::Mat4& where, const std::string& key) {
    if (m_phys) placeProp(ape::HashName(geom), where, ape::HashName(key));
}

bool Player::AddFixedItemBody(const world::Entity& entity) {
    if (!m_phys || !entity.def || !entity.def->node) return false;
    const char* name = entity.def->node.GetString("colObjName");
    if (!name) return false;
    const auto source = m_propBodyByName.find(ape::HashName(name));
    if (source == m_propBodyByName.end()) return false;
    const uint32_t key = ape::HashName(entity.name);
    if (m_propBodies.contains(key)) return true;

    // FUN_001fa238 places the cloned Item body at the entity's frame before registration.
    bphys::BodyCinfo body = source->second;
    body.name = entity.name;
    body.position = {entity.world.at(0, 3), entity.world.at(1, 3), entity.world.at(2, 3)};
    body.rotation = world::RigidQuat(entity.world);
    body.motion = bphys::MotionType::Fixed;
    body.quality = bphys::Quality::Fixed;
    body.collisionFilterInfo = bphys::GroupFilter::calcFilterInfo(kLayerProp, int(m_nextColGroup++));
    const bphys::BodyId id = m_phys->addBody(body);
    m_propBodies.emplace(key, id);
    if (m_triggerNames.size() <= id) m_triggerNames.resize(id + 1);
    if (std::getenv("SLY4_COLLISION_DEBUG"))
        std::fprintf(stderr, "item body %s %s at (%.4f %.4f %.4f)\n",
                     entity.name.c_str(), name, body.position.x, body.position.y, body.position.z);
    return true;
}

bphys::BodyId Player::LaunchItem(const world::Entity& entity, const bphys::Vec3& velocity, const bphys::Vec3& spin, float gravityScale,
                                 float mass, float gravityFactor) {
    if (!m_phys || !entity.def || !entity.def->node) return bphys::kNoBody;
    std::array<ape::XmbNode, 8> definitions;
    size_t count = 0;
    for (const world::EntityDef* def = entity.def; def && count < definitions.size();) {
        definitions[count++] = def->node;
        const char* from = def->node.GetString("FROM");
        def = from && m_world ? m_world->Def(from) : nullptr;
    }
    const char* name = nullptr;
    for (size_t i = 0; i < count && !name; ++i) name = definitions[i].GetString("colObjName");
    if (!name) return bphys::kNoBody;
    const auto source = m_propBodyByName.find(ape::HashName(name));
    if (source == m_propBodyByName.end()) return bphys::kNoBody;
    bphys::BodyCinfo body = source->second;
    body.name = entity.name;
    body.position = {entity.world.at(0, 3), entity.world.at(1, 3), entity.world.at(2, 3)};
    body.rotation = world::RigidQuat(entity.world);
    body.linearVelocity = velocity;
    body.angularVelocity = spin;
    body.motion = bphys::MotionType::Dynamic;
    body.quality = bphys::Quality::Debris;
    const auto read = [&](const char* attr, float& value) {
        const uint32_t hash = ape::HashName(attr);
        for (size_t i = 0; i < count; ++i)
            if (definitions[i].GetFloat(hash, &value, value) == 0) break;
    };
    read("Mass", body.mass);
    read("linearDamping", body.linearDamping);
    read("angularDamping", body.angularDamping);
    read("GravityScalar", body.gravityFactor);
    if (mass > 0) body.mass = mass;
    if (gravityFactor >= 0) body.gravityFactor = gravityFactor;
    body.gravityFactor *= gravityScale;
    read("Friction", body.material.friction);
    read("restitution", body.material.restitution);
    bool noCollide = false;
    for (size_t i = 0; i < count; ++i)
        if (definitions[i].GetBool(ape::HashName("NoCollide"), &noCollide, false) == 0) break;
    // RPCS3 layer 4 holds CoinDynamic and colliding chunks. Layer 5 holds
    // NoCollide items, including chunks sharing the layer-4 pieces' geometry.
    body.collisionFilterInfo = bphys::GroupFilter::calcFilterInfo(noCollide ? kLayerNonCollidingItem : kLayerItem);
    if (noCollide) body.material.responseType = 3;
    ++m_dynamicItems;
    const bphys::BodyId id = m_phys->addBody(body);
    bool lands = false;
    for (size_t i = 0; i < count; ++i)
        if (definitions[i].GetBool(0x7a3fbffbu, &lands, false) == 0) break;
    if (lands && id != bphys::kNoBody) m_landing[id] = false;
    return id;
}

// FUN_00200d98, an ItemCollect's update in its moving state with +0x1b0 bit 0x800: a ray 1 m down from the
// item (FUN_004a5080, length DAT_010546c0 = 1.0 from FUN_002096f4, filter info 0x01050000: layer 0, group 0x105); on a
// hit the item is put there, raised by half its shape's box height (0.5 x (max - min), DAT_00b2c3e0), set there
// (FUN_0091eb58) and goes to its resting state (vtable +0x18c, state 2); no ground: the flag is cleared and it falls on
void Player::landItem(bphys::BodyId id) {
    const auto it = m_landing.find(id);
    if (it == m_landing.end() || !it->second) return;
    const bphys::Body* body = m_phys->body(id);
    if (!body) return;
    const bphys::Vec3 from = body->xf.t;
    bphys::RayHit hit;
    const auto solid = [](const bphys::Body& b) { return !b.trigger; };
    if (!m_phys->castRay(from, from - bphys::Vec3{0, 1.0f, 0}, hit, bphys::GroupFilter::calcFilterInfo(0, 0x105), id, ~0u, +solid)) {
        it->second = false;
        return;
    }
    const bphys::Aabb box = body->shape->aabb(bphys::Transform{}, 0);
    bphys::Vec3 at = from - bphys::Vec3{0, hit.fraction, 0};
    at.y += 0.5f * (box.hi.y - box.lo.y);
    // TODO: what the resting state (vtable +0x18c, 2) does with the body is not read yet; held still here, keyframed
    m_phys->setLinearVelocity(id, {});
    m_phys->setAngularVelocity(id, {});
    m_phys->setMotionType(id, bphys::MotionType::Keyframed);
    m_phys->setTransform(id, bphys::Transform{body->xf.r, at});
    m_landing.erase(it);
    static const bool debug = std::getenv("SLY4_LOOT_DEBUG") != nullptr;
    if (debug) std::fprintf(stderr, "loot landed %s at (%.2f %.2f %.2f)\n", body->name.c_str(), at.x, at.y, at.z);
}

void Player::CharacterPoint(float out[3]) const {
    float up = m_proxySize[1];
    if (MoveKind() == 4 && m_tuning && m_tuning->Has("Entity.Character.Move.Ground.Crawl.ColSize"))
        up = m_tuning->Vec3("Entity.Character.Move.Ground.Crawl.ColSize")[1];
    out[0] = m_pos[0], out[1] = m_pos[1] + up, out[2] = m_pos[2];
}

bool Player::CharacterProxy(const world::EntityDef* def, float size[3], float offset[3]) const {
    if (!m_world || !m_entityDocs || !def) return false;
    V3 sz{}, off{};
    float mass = 0;
    cameraAnchor(*m_world, def, *m_entityDocs, m_tuning, sz, off, mass);
    if (!(sz[1] > 0)) return false;
    for (int i = 0; i < 3; ++i) size[i] = sz[i], offset[i] = off[i];
    return true;
}

bool Player::MoveCharacterBody(const world::EntityDef* def, float yaw, float feet[3], float dx, float dz, bphys::BodyId self) const {
    if (!m_phys || !m_tuning || !def) return false;
    using namespace bphys;
    auto it = m_aiBodies.find(def);
    if (it == m_aiBodies.end()) {
        AiBody body;
        float size[3], offset[3];
        if (CharacterProxy(def, size, offset)) {
            body.shape = std::make_shared<CompoundShape>(uprightParts(v3(size), m_tuning->Float("EntityComp.Physics.BottomRadius", 0.45f)));
            body.offset = v3(offset) + Vec3{0, size[1], 0};
        }
        it = m_aiBodies.emplace(def, std::move(body)).first;
    }
    const AiBody& body = it->second;
    if (!body.shape) return false;
    const auto rotation = axisAngle({0, 1, 0}, yaw);
    const uint32_t filter = GroupFilter::calcFilterInfo(kLayerEnemy);
    const float keepDistance = m_tuning->Float("EntityComp.Physics.KeepDistance", 0.02f);
    const auto solid = [](const Body& b) { return !b.trigger; };
    // (the player's ground move: the body lifted by the same step, swept, slid along a wall's flattened normal)
    Vec3 pos = v3(feet), horiz{dx, 0, dz};
    for (int i = 0; i < 3 && len2(horiz) > 1e-10f; ++i) {
        const Transform from{rotation, pos + Vec3{0, kStep, 0} + rotate(rotation, body.offset)};
        CastHit hit;
        if (!m_phys->linearCast(*body.shape, from, from.t + horiz, hit, filter, self, keepDistance, true, solid, true)) {
            pos = pos + horiz;
            break;
        }
        const float f = std::max(0.0f, hit.fraction - 0.01f);
        pos = pos + horiz * f;
        Vec3 n{hit.normal.x, 0, hit.normal.z};
        if (len2(n) < 1e-6f) break;
        n = normalized(n);
        horiz = horiz * (1 - f);
        horiz = horiz - n * dot(horiz, n);
    }
    feet[0] = pos.x, feet[2] = pos.z;
    return true;
}

const Player::AiBody* Player::aiBody(const world::EntityDef* def) const {
    if (!m_tuning || !def) return nullptr;
    using namespace bphys;
    auto it = m_aiBodies.find(def);
    if (it == m_aiBodies.end()) {
        AiBody body;
        float size[3], offset[3];
        if (CharacterProxy(def, size, offset)) {
            body.shape = std::make_shared<CompoundShape>(uprightParts(v3(size), m_tuning->Float("EntityComp.Physics.BottomRadius", 0.45f)));
            body.offset = v3(offset) + Vec3{0, size[1], 0};
        }
        it = m_aiBodies.emplace(def, std::move(body)).first;
    }
    return it->second.shape ? &it->second : nullptr;
}

bphys::BodyId Player::AddCharacterBody(const world::EntityDef* def, const world::Mat4& at) {
    const AiBody* body = m_phys ? aiBody(def) : nullptr;
    if (!body) return bphys::kNoBody;
    bphys::BodyCinfo ci;
    ci.name = def->name;
    ci.shape = body->shape;
    ci.motion = bphys::MotionType::Keyframed;
    ci.quality = bphys::Quality::Character;
    ci.collisionFilterInfo = bphys::GroupFilter::calcFilterInfo(kLayerEnemy, int(m_nextColGroup++));
    const bphys::Quat rotation = world::RigidQuat(at);
    ci.rotation = rotation;
    ci.position = bphys::Vec3{at.at(0, 3), at.at(1, 3), at.at(2, 3)} + bphys::rotate(rotation, body->offset);
    const bphys::BodyId id = m_phys->addBody(ci);
    if (m_triggerNames.size() <= id) m_triggerNames.resize(id + 1);
    return id;
}

void Player::PlaceCharacterBody(bphys::BodyId id, const world::EntityDef* def, const world::Mat4& at) {
    const AiBody* body = m_phys && id != bphys::kNoBody ? aiBody(def) : nullptr;
    if (!body) return;
    const bphys::Quat rotation = world::RigidQuat(at);
    const bphys::Transform pose{rotation, bphys::Vec3{at.at(0, 3), at.at(1, 3), at.at(2, 3)} + bphys::rotate(rotation, body->offset)};
    if (!m_phys->body(id)) m_phys->restoreBody(id, pose);   // (a suspended one comes back; a removed one stays gone)
    else m_phys->setTransform(id, pose);
}

void Player::SuspendCharacterBody(bphys::BodyId id) {
    if (m_phys && m_phys->body(id)) m_phys->suspendBody(id);
}

void Player::RemoveCharacterBody(bphys::BodyId id) {
    if (m_phys && id != bphys::kNoBody) m_phys->removeBody(id);
}

bool Player::CharacterTouches(const world::EntityDef* def, const world::Mat4& at, const bphys::ConvexShape& shape,
                              const bphys::Transform& xf) const {
    if (!m_phys || !m_tuning || !def) return false;
    using namespace bphys;
    auto it = m_aiBodies.find(def);
    if (it == m_aiBodies.end()) {
        AiBody body;
        float size[3], offset[3];
        if (CharacterProxy(def, size, offset)) {
            body.shape = std::make_shared<CompoundShape>(uprightParts(v3(size), m_tuning->Float("EntityComp.Physics.BottomRadius", 0.45f)));
            body.offset = v3(offset) + Vec3{0, size[1], 0};
        }
        it = m_aiBodies.emplace(def, std::move(body)).first;
    }
    const AiBody& body = it->second;
    const auto* compound = dynamic_cast<const CompoundShape*>(body.shape.get());
    if (!compound) return false;
    const Quat rotation = world::RigidQuat(at);
    const Transform proxy{rotation, Vec3{at.at(0, 3), at.at(1, 3), at.at(2, 3)} + rotate(rotation, body.offset)};
    const float tolerance = m_phys->cinfo().collisionTolerance;
    for (const auto& child : compound->children) {
        ContactPoint cp;
        if (closestPoint(*child.shape, proxy * child.local, shape, xf, tolerance, cp)) return true;
    }
    return false;
}

int Player::CharacterSwept(const world::EntityDef* def, const world::Mat4& at, const bphys::ConvexShape& shape, const bphys::Quat& rotation,
                            const float a[3], const float b[3], float* frac) const {
    if (!m_phys || !m_tuning || !def) return -1;
    using namespace bphys;
    auto it = m_aiBodies.find(def);
    if (it == m_aiBodies.end()) {
        AiBody body;
        float size[3], offset[3];
        if (CharacterProxy(def, size, offset)) {
            body.shape = std::make_shared<CompoundShape>(uprightParts(v3(size), m_tuning->Float("EntityComp.Physics.BottomRadius", 0.45f)));
            body.offset = v3(offset) + Vec3{0, size[1], 0};
        }
        it = m_aiBodies.emplace(def, std::move(body)).first;
    }
    const auto* compound = dynamic_cast<const CompoundShape*>(it->second.shape.get());
    if (!compound) return -1;
    const Quat turn = world::RigidQuat(at);
    const Transform proxy{turn, Vec3{at.at(0, 3), at.at(1, 3), at.at(2, 3)} + rotate(turn, it->second.offset)};
    const float tolerance = m_phys->cinfo().collisionTolerance;
    const Transform from{rotation, v3(a)};
    const Vec3 delta = v3(b) - v3(a);
    bool hit = false;
    float best = 1;
    for (const auto& child : compound->children) {
        float f = 1;
        ContactPoint cp;
        if (linearCastConvex(shape, from, delta, *child.shape, proxy * child.local, tolerance, f, cp) && f <= best) hit = true, best = f;
    }
    if (hit && frac) *frac = best;
    return hit;
}

const bphys::ConvexShape* Player::ItemShape(const std::string& colObjName) const {
    const uint32_t key = ape::HashName(colObjName);
    auto it = m_propBodyByName.find(key);
    if (it == m_propBodyByName.end() && (it = m_actorBodyByName.find(key)) == m_actorBodyByName.end()) return nullptr;
    return it->second.shape ? dynamic_cast<const bphys::ConvexShape*>(it->second.shape.get()) : nullptr;
}

uint32_t Player::PropOfBody(bphys::BodyId id) const {
    for (const auto& [key, body] : m_propBodies)
        if (body == id) return key;
    return 0;
}

bool Player::ItemCentre(const world::Entity& entity, float out[3]) const {
    for (const world::EntityDef* def = entity.def; def && def->node; ) {
        if (const char* name = def->node.GetString("colObjName")) {
            const auto source = m_propBodyByName.find(ape::HashName(name));
            if (source == m_propBodyByName.end()) return false;
            const bphys::Vec3 c = source->second.position + bphys::rotate(source->second.rotation, source->second.centerOfMassLocal);
            for (int i = 0; i < 3; ++i)
                out[i] = entity.world.at(i, 0) * c.x + entity.world.at(i, 1) * c.y + entity.world.at(i, 2) * c.z + entity.world.at(i, 3);
            return true;
        }
        const char* from = def->node.GetString("FROM");
        def = from && m_world ? m_world->Def(from) : nullptr;
    }
    return false;
}

bool Player::ItemLocalBox(const world::Entity& entity, float lo[3], float hi[3], const float* rotation) const {
    for (const world::EntityDef* def = entity.def; def && def->node; ) {
        if (const char* name = def->node.GetString("colObjName")) {
            const auto source = m_propBodyByName.find(ape::HashName(name));
            if (source == m_propBodyByName.end() || !source->second.shape) return false;
            bphys::Transform xf{};
            if (rotation) xf.r = bphys::Quat{rotation[0], rotation[1], rotation[2], rotation[3]};
            const bphys::Aabb box = source->second.shape->aabb(xf, 0);
            lo[0] = box.lo.x, lo[1] = box.lo.y, lo[2] = box.lo.z;
            hi[0] = box.hi.x, hi[1] = box.hi.y, hi[2] = box.hi.z;
            return true;
        }
        const char* from = def->node.GetString("FROM");
        def = from && m_world ? m_world->Def(from) : nullptr;
    }
    return false;
}

bool Player::UpdateItemTransform(world::World& world, world::Entity& entity, bphys::BodyId id) {
    if (!m_phys || id == bphys::kNoBody) return false;
    landItem(id);
    const bphys::Body* body = m_phys->body(id);
    if (!body) return false;
    const bphys::Quat q = body->xf.r;
    world::Qs pose;
    pose.t = {body->xf.t.x, body->xf.t.y, body->xf.t.z};
    pose.r = {q.x, q.y, q.z, q.w};
    world.SetTransform(entity, world::FromQs(pose));
    return true;
}

void Player::RemoveItemBody(bphys::BodyId id) {
    if (!m_phys || id == bphys::kNoBody || !m_phys->body(id)) return;
    m_landing.erase(id);
    m_phys->removeBody(id);
    --m_dynamicItems;
}

float Player::ItemCollectRadiusSquared() const {
    const float radius = std::min({std::fabs(m_proxySize[0]), std::fabs(m_proxySize[1]), std::fabs(m_proxySize[2])});
    return radius > 0 ? radius * radius : 1.0f;
}

bool Player::EnableBody(const std::string& name, bool on) {
    if (!m_phys) return false;
    const uint32_t h = ape::HashName(name);
    if (!on) {
        for (size_t id = 0; id < m_triggerNames.size(); ++id) {
            const bphys::Body* b = m_phys->body(bphys::BodyId(id));
            if (!b || ape::HashName(b->name) != h) continue;
            bphys::BodyCinfo ci;
            ci.name = b->name, ci.shape = b->shape, ci.position = b->xf.t, ci.rotation = b->xf.r;
            ci.motion = bphys::MotionType::Fixed, ci.trigger = b->trigger, ci.collisionFilterInfo = b->filterInfo;
            m_disabledBodies[h] = ci;
            m_phys->removeBody(bphys::BodyId(id));
            return true;
        }
        return false;
    }
    const auto it = m_disabledBodies.find(h);
    if (it == m_disabledBodies.end()) return false;
    const bphys::BodyId id = m_phys->addBody(it->second);
    if (m_triggerNames.size() <= id) m_triggerNames.resize(id + 1);
    m_disabledBodies.erase(it);
    return true;
}

bool Player::EnableEntityCollision(const std::string& instance, bool on) {
    if (!m_phys) return false;
    const uint32_t key = ape::HashName(instance);
    const auto prop = m_propBodies.find(key);
    ColPartSet* set = nullptr;
    for (ColPartSet& s : m_colParts)
        if (s.key == key) set = &s;
    if (!on) {
        if (m_disabledEntities.contains(key)) return true;
        std::vector<bphys::BodyCinfo> saved;
        auto take = [&](bphys::BodyId id) {
            const bphys::Body* b = m_phys->body(id);
            if (!b) return;
            bphys::BodyCinfo ci;
            ci.name = b->name, ci.shape = b->shape, ci.position = b->xf.t, ci.rotation = b->xf.r;
            ci.motion = b->motion, ci.trigger = b->trigger, ci.collisionFilterInfo = b->filterInfo;
            saved.push_back(ci);
            m_phys->removeBody(id);
        };
        // (the order kept: the entity's own body, its ColParts, its children; re-added in that order)
        if (prop != m_propBodies.end()) take(prop->second);
        // (a set with hinge springs keeps its bodies: their constraints hold the ids; the padlocks have none)
        if (set && !set->springs.empty()) set = nullptr;
        if (set) {
            for (const world::ColPartBody& part : set->parts) take(part.body);
            for (bphys::BodyId id : set->children) take(id);
        }
        if (saved.empty()) return false;
        m_disabledEntities[key] = std::move(saved);
        return true;
    }
    const auto it = m_disabledEntities.find(key);
    if (it == m_disabledEntities.end()) return false;
    size_t next = 0;
    auto give = [&](bphys::BodyId& id) {
        if (next >= it->second.size()) return;
        id = m_phys->addBody(it->second[next++]);
        if (m_triggerNames.size() <= id) m_triggerNames.resize(id + 1);
    };
    if (prop != m_propBodies.end()) give(prop->second);
    if (set && !set->springs.empty()) set = nullptr;
    if (set) {
        for (world::ColPartBody& part : set->parts) give(part.body);
        for (bphys::BodyId& id : set->children) give(id);
    }
    m_disabledEntities.erase(it);
    return true;
}

void Player::RemoveProp(const std::string& instance) {
    if (!m_phys) return;
    const uint32_t key = ape::HashName(instance);
    // (G1) an entity's ColPart / EntityChildren bodies go with it (the Hackpack's FUN_000a0930 states 3 / 4)
    for (auto set = m_colParts.begin(); set != m_colParts.end(); ++set)
        if (set->key == key) {
            for (const world::ColPartBody& part : set->parts) m_phys->removeBody(part.body);
            for (bphys::BodyId id : set->children) m_phys->removeBody(id);
            m_colParts.erase(set);
            break;
        }
    const auto it = m_propBodies.find(key);
    if (it == m_propBodies.end()) return;
    m_phys->removeBody(it->second);
    m_propBodies.erase(it);
}

std::vector<uint32_t> Player::PropsInBox(const float lo[3], const float hi[3]) const {
    std::vector<uint32_t> out;
    if (!m_phys) return out;
    bphys::Aabb box;
    box.lo = {lo[0], lo[1], lo[2]}, box.hi = {hi[0], hi[1], hi[2]};
    std::vector<bphys::BodyId> ids;
    m_phys->queryAabb(box, ids);
    for (const auto& [key, id] : m_propBodies)
        if (std::find(ids.begin(), ids.end(), id) != ids.end()) out.push_back(key);
    for (const ColPartSet& set : m_colParts)
        for (const world::ColPartBody& part : set.parts)
            if (std::find(ids.begin(), ids.end(), part.body) != ids.end()) {
                out.push_back(set.key);
                break;
            }
    return out;
}

std::optional<bool> Player::PropTouched(uint32_t key, const std::vector<std::pair<bphys::BodyId, bphys::ContactPoint>>& hits) const {
    const auto touched = [&](bphys::BodyId body) {
        return std::any_of(hits.begin(), hits.end(), [body](const auto& hit) { return hit.first == body; });
    };
    if (const auto it = m_propBodies.find(key); it != m_propBodies.end()) return touched(it->second);
    for (const ColPartSet& set : m_colParts)
        if (set.key == key)
            return std::any_of(set.parts.begin(), set.parts.end(), [&](const world::ColPartBody& part) { return touched(part.body); });
    return std::nullopt;
}

bool Player::TouchedProp(uint32_t instance) const {
    if (m_touched.empty()) return false;
    const Player& collisionOwner = m_collisionOwner ? *m_collisionOwner : *this;
    const auto touched = [&](bphys::BodyId body) { return std::find(m_touched.begin(), m_touched.end(), body) != m_touched.end(); };
    if (const auto prop = collisionOwner.m_propBodies.find(instance); prop != collisionOwner.m_propBodies.end() && touched(prop->second))
        return true;
    for (const ColPartSet& set : collisionOwner.m_colParts)
        if (set.key == instance)
            for (const world::ColPartBody& part : set.parts)
                if (touched(part.body)) return true;
    return false;
}

float Player::SpringImpactSpeed(uint32_t instance) const {
    const Player& collisionOwner = m_collisionOwner ? *m_collisionOwner : *this;
    float speed = -1.0f;
    const auto record = [&](bphys::BodyId body) {
        for (const auto& [target, velocity] : m_springImpacts)
            if (target == body) speed = std::max(speed, velocity);
    };
    if (const auto prop = collisionOwner.m_propBodies.find(instance); prop != collisionOwner.m_propBodies.end()) record(prop->second);
    for (const ColPartSet& set : collisionOwner.m_colParts)
        if (set.key == instance)
            for (const world::ColPartBody& part : set.parts) record(part.body);
    return speed;
}

void Player::Attach(world::World& w, int entity) {
    if (m_world == &w) {
        endGlide();
        clearCombatAnimation();
    }
    m_combatLayer = 0;
    m_combatBaseClip = false;
    m_glideTime = -1;
    m_glider = -1;
    m_world = &w;
    m_entity = entity;
    m_outlineInit = false;   // (the new entity's own outline colour)
    m_clip.clear();   // (a new entity plays nothing yet)
    // the character: its definition's animPrefix (Sly, Bentley, Murray) and HealthMax (Murray 150; Sly / Bentley have
    // none: the Character default 100)
    m_kind = Kind::Other;
    m_prefix = "Sly";
    m_healthMax = 100;
    m_cameraAnchor = {};
    m_proxySize = {0.65f, 1.0f, 0.5f};
    m_proxyOffset = {};
    m_proxyMass = 100.0f;
    if (world::Entity* e = w.Get(entity); e && e->def) {
        if (m_entityDocs) m_cameraAnchor = cameraAnchor(w, e->def, *m_entityDocs, m_tuning, m_proxySize, m_proxyOffset, m_proxyMass);
        if (!e->def->animPrefix.empty()) m_prefix = e->def->animPrefix;
        m_kind = m_prefix == "Sly" ? Kind::Sly : m_prefix == "Bentley" ? Kind::Bentley : m_prefix == "Murray" ? Kind::Murray : Kind::Other;
        // Rioichi (animPrefix "Rioichi"): Sly's moves and clips (Rioichi_AnimSet_Default inherits Sly's set
        // through SKELMAP_SlyToRioichi: the world plays Sly's clips on his skeleton), his own on top (the super spire)
        if (m_prefix == "Rioichi") m_kind = Kind::Rioichi, m_prefix = "Sly";
        // Sly in the samurai armor (Sly_SamuraiArmor: animPrefix SlySam, its own clips Idle / Walk / Fall ...)
        if (m_prefix == "SlySam") m_kind = Kind::Samurai;
        if (e->def->node) e->def->node.GetFloat(ape::HashName("HealthMax"), &m_healthMax, 100.0f);
        m_abilitySet = abilities::ForPlayer(e->def->node);
        // (developers, the RPCS3 comparisons poke the same abilities on) SLY4_TEST_ABILITIES="SmokeBomb,..."
        if (const char* env = std::getenv("SLY4_TEST_ABILITIES"))
            for (std::string list = env, name; !list.empty();) {
                const size_t c = list.find(',');
                name = list.substr(0, c);
                list = c == std::string::npos ? std::string() : list.substr(c + 1);
                if (const int i = abilities::Find(name); i >= 0) m_abilitySet[size_t(i)] = true;
            }
        // the power's recharge: the definition's h_ab72696c (Sly, Murray 25, SlySinbad 20), else the
        // Character default 25 (FUN_00119ff0's fourth argument); the player block takes it when the character attaches
        // (FUN_00238270: block +0x68 = definition +0x53c). RPCS3: Kid and Salim recharge at 25 / s
        m_powerRecharge = 25.0f;
        if (e->def->node) e->def->node.GetFloat(0xab72696cu, &m_powerRecharge, 25.0f);
    }
    m_health = m_healthMax;
    Placed();
    buildProxy();
    attachCar();
}

// the RC car: a player entity of the class h_a273e6e4 (FUN_00245a30) drives instead of walking
void Player::attachCar() {
    const world::Entity* e = m_world ? m_world->Get(m_entity) : nullptr;
    const bool car = e && e->def && e->def->node && e->def->node.NameHash() == 0xa273e6e4u;
    if (!car) {
        if (m_car) m_cam.SetBehavior({});
        m_car.reset();
        return;
    }
    m_car = std::make_unique<RcCar>();
    RcCar::Host host;
    host.lifetime = [this](const char* st) { if (m_scripts.lifetime) m_scripts.lifetime(st); };
    host.start = [this](const std::string& s) -> void* { return m_scripts.start ? m_scripts.start(s, nullptr) : nullptr; };
    host.state = [this](void* h, const char* st) { if (m_scripts.state) m_scripts.state(h, st); };
    host.end = [this](void* h) { if (m_scripts.end) m_scripts.end(h); };
    host.inState = [this](void* h, const char* st) { return m_scripts.inState && m_scripts.inState(h, st); };
    host.ready = [this] { return bool(m_scripts.start); };
    host.power = [this] { return m_power; };
    host.spend = [this](float a) { SpendPower(a); };
    if (!m_phys || !m_car->Create(*m_phys, e->def->node, m_pos, m_yaw, queryFilter(), std::move(host))) {
        m_car.reset();
        return;
    }
    setProxyMode(ProxyMode::Disabled);
    // the player definition's camera behaviour (FUN_00226fa8 <Camera>) and its OffsetPos (camera block +0x280) as the
    // camera's anchor (the car has no PHYSICS component for FUN_00128230's offset; which field the retail camera adds
    // OffsetPos to is not traced: RPCS3 frames the car somewhat higher, PROGRESS)
    const ape::XmbNode cam = e->def->node.FirstChild(ape::HashName("Camera"));
    m_cam.SetBehavior(cam);
    if (cam) {
        const float zero[3]{0, 0, 0};
        cam.GetVec3(ape::HashName("OffsetPos"), m_cameraAnchor.data(), zero);
    }
    // the Weapon component (CompWeapon_OffroadTruck: its rate h_ba5f6fb1, the part's ProjDefName / bone / offset / flash)
    m_carWeapon = {};
    m_carGunInterval = 0;
    std::vector<uint32_t> names;
    for (auto cs = e->def->node.FirstChild("components"); cs; cs = cs.NextSibling("components"))
        for (auto c = cs.FirstChild("component"); c; c = c.NextSibling("component"))
            if (const char* n = c.GetString("Name")) names.push_back(ape::HashName(n));
    std::function<void(ape::XmbNode)> walk = [&](ape::XmbNode n) {
        for (ape::XmbNode c = n.FirstChild(); c && !m_carWeapon; c = c.NextSibling()) {
            if (c.NameHash() == ape::HashName("Weapon"))
                if (const char* name = c.GetString("Name"); name && std::find(names.begin(), names.end(), ape::HashName(name)) != names.end()) {
                    m_carWeapon = c;
                    return;
                }
            walk(c);
        }
    };
    if (m_entityDocs)
        for (const ape::XmblDocument* doc : *m_entityDocs)
            for (auto root = doc->Root(0); root && !m_carWeapon; root = root.NextSibling()) walk(root);
    float rate = 0;
    if (m_carWeapon) m_carWeapon.GetFloat(0xba5f6fb1u, &rate, 0);
    m_carGunInterval = rate > 0 ? 1.0f / rate : 0;
    m_carGunT = m_carGunInterval;
    m_carReticle = false;
}

void Player::updateCar(float dt, const PlayerInput& in, bool control) {
    m_car->Update(dt, in, control, m_phys->gravity());
    const bphys::Vec3 p = m_car->Position(), v = m_car->Velocity(), f = m_car->Forward();
    m_pos[0] = p.x, m_pos[1] = p.y, m_pos[2] = p.z;
    m_vel[0] = v.x, m_vel[1] = v.y, m_vel[2] = v.z;
    if (f.x != 0 || f.z != 0) m_yaw = std::atan2(f.x, f.z);
    m_grounded = m_car->Supported() || m_car->Sliding();
    m_mode = m_grounded ? Mode::Ground : Mode::Air;
    if (m_grounded) std::copy(m_pos, m_pos + 3, m_safe);
    if (world::Entity* e = m_world->Get(m_entity)) {
        float m[16];
        m_car->Matrix(m);
        world::Mat4 w;
        std::copy(m, m + 16, w.m.begin());
        m_world->SetTransform(*e, w);
    }
    // the gun (CompWeapon: its timer up to the interval; a fire request at a full timer shoots)
    m_carGunT = std::min(m_carGunT + dt, m_carGunInterval);
    if (m_car->FireRequest() && m_carGunInterval > 0 && m_carGunT >= m_carGunInterval) {
        m_carGunT = 0;
        carFire();
    }
    // the reticle (FUN_00249c18: FX_RCCarReticle shown at the targeting's first Visual target)
    float at[3];
    int id = -1;
    const bool target = control && carTarget(at, &id);
    if (target != m_carReticle && m_shots.reticle) m_shots.reticle(m_car->Def().reticle, target ? 1 : 0);
    m_carReticle = target;
    if (target) std::copy(at, at + 3, m_target), m_targetId = id;
    m_hasTarget = target;
}

// FUN_0024a2e0's target: the targeting component's first Visual target that is not the car (from the car)
bool Player::carTarget(float out[3], int* entity) const {
    if (!m_shots.visualTargets) return false;
    const world::VisualTargeting* visual = TargetChannel(ape::HashName("Visual"));
    if (!visual || visual->maxTargets <= 0 || visual->radius <= 0) return false;
    const world::TargetFrame local{{m_pos[0], m_pos[1], m_pos[2]}, {std::sin(m_yaw), 0, std::cos(m_yaw)}};
    const auto ranked = world::RankVisualTargets(*visual, local, m_shots.visualTargets());
    for (const auto& t : ranked) {
        if (t.entityId == m_entity) continue;
        std::copy(t.position.begin(), t.position.end(), out);
        if (entity) *entity = t.entityId;
        return true;
    }
    return false;
}

// the Weapon's shot (FUN_00295268): the muzzle flash, the projectile from the gun part (+ its offset) at the target
void Player::carFire() {
    if (!m_carWeapon || !m_shots.fire) return;
    const ape::XmbNode part = m_carWeapon.FirstChild("Part");
    if (!part) return;
    const char* proj = part.GetString("ProjDefName");
    if (!proj) return;
    float off[3]{0, 0, 0};
    const float zero[3]{0, 0, 0};
    part.GetVec3(0x04849810u, off, zero);
    float m[16];
    m_car->Matrix(m);
    float from[3]{m[12], m[13], m[14]};
    if (const char* bone = part.GetString(0x69acf13bu)) bonePosition(bone, from);
    for (int k = 0; k < 3; ++k) from[k] += m[k] * off[0] + m[4 + k] * off[1] + m[8 + k] * off[2];
    float dir[3]{m[8], m[9], m[10]};
    int target = -1;
    if (m_hasTarget) {
        for (int k = 0; k < 3; ++k) dir[k] = m_target[k] - from[k];
        target = m_targetId;
    }
    const float len = std::max(1e-6f, std::sqrt(dir[0] * dir[0] + dir[1] * dir[1] + dir[2] * dir[2]));
    for (float& d : dir) d /= len;
    m_shots.fire(proj, from, dir, target);
    if (const char* flash = part.GetString(0xe3d1d420u); flash && m_shots.script) m_shots.script(flash);
    m_used = "Shoot";
}

void Player::buildProxy() {
    removeProxy();
    if (!m_phys || !m_tuning) return;
    const Tuning& tuning = *m_tuning;
    using namespace bphys;
    const auto tunedVector = [&](const char* key, const V3& fallback) {
        return v3((tuning.Has(key) ? tuning.Vec3(key) : fallback).data());
    };
    const float bottom = tuning.Float("EntityComp.Physics.BottomRadius", 0.45f);
    const auto upright = [&](Vec3 size) { return uprightParts(size, bottom); };
    // FUN_00261fe0 stores one rigid body per proxy shape and a shared ground phantom.
    const auto build = [&](ProxyMode mode, std::vector<CompoundShape::Child> parts, const Vec3& offset, float supportHeight) {
        BodyCinfo ci;
        ci.shape = std::make_shared<CompoundShape>(std::move(parts));
        ci.motion = MotionType::Keyframed;
        ci.quality = Quality::Character;
        ci.collisionFilterInfo = queryFilter();
        const BodyId id = m_phys->addBody(ci);
        m_phys->suspendBody(id);
        m_proxies[size_t(mode)] = {id, offset, supportHeight};
    };
    const Vec3 standingSize = v3(m_proxySize.data());
    const Vec3 standingOffset = v3(m_proxyOffset.data());
    build(ProxyMode::Standing, upright(standingSize), standingOffset + Vec3{0, standingSize.y, 0}, standingSize.y);

    const Vec3 crawl = tunedVector("Entity.Character.Move.Ground.Crawl.ColSize", {0.25f, 0.10f, 0.75f});
    const Vec3 crawlOffset = tunedVector("Entity.Character.Move.Ground.Crawl.ColOffset", {0, -0.05f, 1});
    const Vec3 span{0, 0, crawl.z - crawl.x};
    const auto crawlEnd = std::make_shared<SphereShape>(crawl.x);
    build(ProxyMode::Crawl, {{crawlEnd, {{}, span}}, {crawlEnd, {{}, -span}},
                            {std::make_shared<CapsuleShape>(span, -span, crawl.y), {}}},
          crawlOffset + Vec3{0, crawl.x, 0}, crawl.y);

    const Vec3 playDead = tunedVector("Entity.Character.Move.Ground.PlayDead.ColSize", {0.75f, 0.85f, 0.75f});
    build(ProxyMode::PlayDead, upright(playDead), standingOffset + Vec3{0, playDead.y, 0}, playDead.y);

    const Vec3 ground = tunedVector("EntityComp.Physics.GroundPhantomSize", {1.5f, 1.5f, -0.05f});
    BodyCinfo phantom;
    phantom.shape = std::make_shared<BoxShape>(Vec3{ground.x, ground.y, ground.x}, 0);
    phantom.motion = MotionType::Keyframed;
    phantom.collisionFilterInfo = queryFilter();
    phantom.trigger = true;
    m_groundPhantom = m_phys->addBody(phantom);
    m_groundPhantomOffset = {0, -ground.z, 0};
    m_phys->suspendBody(m_groundPhantom);
    setProxyMode(ProxyMode::Standing);
}

void Player::removeProxy() {
    if (m_phys) {
        for (const Proxy& proxy : m_proxies) m_phys->removeBody(proxy.body);
        m_phys->removeBody(m_groundPhantom);
    }
    m_proxies = {};
    m_groundPhantom = bphys::kNoBody;
    m_proxyMode = ProxyMode::Disabled;
}

bphys::BodyId Player::proxyBody() const { return m_proxies[size_t(m_proxyMode)].body; }

bphys::Transform Player::proxyPose(const bphys::Vec3& feet) const {
    const auto rotation = bphys::axisAngle({0, 1, 0}, m_yaw);
    return {rotation, feet + rotate(rotation, m_proxies[size_t(m_proxyMode)].offset)};
}

void Player::setProxyMode(ProxyMode mode) {
    if (!m_phys || m_proxyMode == mode) return;
    m_phys->suspendBody(proxyBody());
    m_phys->suspendBody(m_groundPhantom);
    m_proxyMode = mode;
    if (std::getenv("SLY4_COLLISION_DEBUG"))
        std::fprintf(stderr, "player %d collision mode %u body %u phantom %u\n",
                     m_entity, unsigned(mode), proxyBody(), m_groundPhantom);
    if (mode == ProxyMode::Disabled) return;
    const auto feet = v3(m_pos);
    m_phys->restoreBody(proxyBody(), proxyPose(feet));
    m_phys->restoreBody(m_groundPhantom, {{}, feet + m_groundPhantomOffset});
}

void Player::syncProxy() {
    if (!m_phys) return;
    const auto feet = v3(m_pos);
    m_phys->setTransform(proxyBody(), proxyPose(feet));
    m_phys->setPosition(m_groundPhantom, feet + m_groundPhantomOffset);
}

void Player::SuspendCollision() { setProxyMode(ProxyMode::Disabled); }

bool Player::sweepProxy(const bphys::Vec3& feet, const bphys::Vec3& delta, bphys::CastHit& hit, float tolerance, bool slide) const {
    const bphys::Body* proxy = m_phys->body(proxyBody());
    if (!proxy) return false;
    const auto pose = proxyPose(feet);
    return m_phys->linearCast(*proxy->shape, pose, pose.t + delta, hit, proxy->filterInfo, proxy->id, tolerance, true, nullptr, slide);
}

bphys::Vec3 Player::snapPostureToSupport(bphys::Vec3& feet) const {
    using namespace bphys;
    const Vec3 up{0, 1, 0};
    const Body* proxy = m_phys->body(proxyBody());
    const Body* phantom = m_phys->body(m_groundPhantom);
    if (!proxy || !m_tuning->Float("EntityComp.Physics.RaycastEnable", 1)) return up;

    // FUN_0026a678 casts the active shape down from the mode's Size.y. The
    // ground phantom bounds the candidate bodies and limits the initial lift.
    const bool usePhantom = phantom && m_tuning->Float("EntityComp.Physics.GroundPhantomMode", 1);
    float lift = m_proxies[size_t(m_proxyMode)].supportHeight;
    Aabb bounds;
    if (usePhantom) {
        bounds = phantom->shape->aabb({{}, feet + m_groundPhantomOffset}, 0);
        lift = std::min(lift, bounds.hi.y - feet.y - 0.05f);
    }
    const float range = m_tuning->Float("EntityComp.Physics.WalkRayRange", 0.5f);
    const float distance = lift + range;
    if (range <= 0 || distance <= 0) return up;
    const Transform from = proxyPose(feet + lift * up);
    const Vec3 to = from.t - distance * up;
    const auto accept = [&](const Body& body) { return !usePhantom || bounds.overlaps(body.aabb); };
    CastHit hit;
    if (!m_phys->linearCast(*proxy->shape, from, to, hit, proxy->filterInfo, proxy->id, 0, true, accept)) return up;
    const float slope = m_tuning->Float("EntityComp.Physics.SupportSlopeMax", 75.0f);
    if (hit.normal.y < std::cos(slope * kPi / 180.0f)) return up;
    const float clearance = m_tuning->Float("EntityComp.Physics.KeepDistance", 0.02f);
    feet.y += lift - distance * hit.fraction + clearance;
    return hit.normal;
}

bool Player::tryCrawl(bool approach) {
    if (!m_climbs || !HasAbility("Crawl")) return false;
    const float radius = m_tuning->Float("Entity.Character.Attach.CrawlRadiusMax", 1.75f);
    const auto origin = v3(m_pos) + rotate(bphys::axisAngle({0, 1, 0}, m_yaw), v3(m_proxyOffset.data()));
    float parameter;
    const int path = m_climbs->Nearest({origin.x, origin.y, origin.z}, ClimbMask(ClimbType::Crawl),
                                       radius, radius, radius, &parameter);
    if (path < 0) return false;
    const ClimbPath& crawl = m_climbs->Path(path);
    const auto anchor = crawl.Pos(parameter);
    if (len2(v3(anchor.data()) - origin) > radius * radius) return false;
    if (approach && !play("Crawl_Start", false, 0.25f)) return false;

    // FUN_001415f0, substate 0: snap to the authored spline frame with both collidables removed.
    const auto facing = cross(v3(crawl.Tangent(parameter).data()), bphys::Vec3{0, 1, 0});
    m_yaw = std::atan2(facing.x, facing.z);
    std::copy(anchor.begin(), anchor.end(), m_pos);
    m_climb = path;
    m_mode = Mode::Crawl;
    m_grounded = true, m_airJump = false;
    m_posturePhase = approach ? PosturePhase::Entering : PosturePhase::Active;
    m_speed = m_postureTurnRate = 0;
    std::fill_n(m_vel, 3, 0);
    setProxyMode(approach ? ProxyMode::Disabled : ProxyMode::Crawl);
    m_used = "Crawl";
    return true;
}

bool Player::tryPlayDead(const PlayerInput& in) {
    if (!in.r2 || !HasAbility("PlayDead") || m_fight.Attacking() || !play("PlayDead_Start", false, 0.25f)) return false;
    m_mode = Mode::PlayDead;
    m_posturePhase = PosturePhase::Entering;
    m_speed = m_postureTurnRate = 0;
    std::fill_n(m_vel, 3, 0);
    m_used = "PlayDead";
    return true;
}

void Player::updatePosture(float dt, const PlayerInput& in) {
    const bool crawl = m_mode == Mode::Crawl;
    auto* entity = m_world->Get(m_entity);
    const bool clipDone = !entity->player.clip || entity->player.done;
    if (m_posturePhase == PosturePhase::Leaving || (crawl && !m_climbs->Path(m_climb).enabled)) {
        if (clipDone || crawl) {
            m_climb = -1;
            m_mode = Mode::Ground;
            setProxyMode(ProxyMode::Standing);
        }
        return;
    }
    if (m_posturePhase == PosturePhase::Entering) {
        if (!clipDone) return;
        // FUN_001415f0 and FUN_00148130 register the replacement after the entry clip.
        setProxyMode(crawl ? ProxyMode::Crawl : ProxyMode::PlayDead);
        m_posturePhase = PosturePhase::Active;
    }
    if (!crawl && in.r2 && play("PlayDead_Stand", false, 0.25f)) {
        m_posturePhase = PosturePhase::Leaving;
        return;
    }

    const char* prefix = crawl ? "Crawl_" : "PlayDead_";
    const std::string tuning = crawl ? "Entity.Character.Move.Ground.Crawl." : "Entity.Character.PlayDead.";
    const auto scalar = [&](const char* key, float fallback) { return m_tuning->Float((tuning + key).c_str(), fallback); };
    float dx, dz, magnitude;
    stickDir(in, &dx, &dz, &magnitude);
    float wanted = 0, wantedTurn = 0;
    const char* clip = "Idle";
    float speedMax = m_tuning->Float("Entity.Character.Move.Ground.Crawl.SpeedmaxDefault", 2.0f);
    float turnMax = m_tuning->Float("Entity.Character.Move.Ground.Crawl.TurnmaxDefault", 90.0f);
    if (entity->def) {
        const auto movement = entity->def->node.FirstChild("movement");
        // FUN_0011bd90 copies the character's overrides to definition +0x168 and +0x170.
        movement.GetFloat(0x5d3530e4, &speedMax, speedMax);
        movement.GetFloat(0x68f6377a, &turnMax, turnMax);
    }
    constexpr float rad = kPi / 180.0f;
    if (magnitude >= scalar("JoyMin", crawl ? 0.5f : 0.35f)) {
        float angle = wrapPi(std::atan2(dx, dz) - m_yaw);
        if (std::fabs(angle) <= scalar("MoveAngleFwd", 25.0f) * rad) {
            clip = "F";
            wanted = magnitude * speedMax;
            angle *= scalar("AngleScalarFwd", 0.05f);
        } else if (std::fabs(angle) >= kPi - scalar("MoveAngleBack", 20.0f) * rad) {
            clip = "B";
            wanted = -magnitude * speedMax;
            angle = 0;
        } else {
            clip = angle < 0 ? "R" : "L";
        }
        const float rateMax = magnitude * turnMax * rad;
        if (dt > 1e-5f) wantedTurn = std::clamp(magnitude * angle / dt, -rateMax, rateMax);
    }
    const std::string accelKey = tuning + "Accel";
    const V3 accel = m_tuning->Has(accelKey.c_str()) ? m_tuning->Vec3(accelKey.c_str()) : V3{270, 15, 0};
    m_postureTurnRate += std::clamp(wantedTurn - m_postureTurnRate, -accel[0] * rad * dt, accel[0] * rad * dt);
    m_speed += std::clamp(wanted - m_speed, -accel[1] * dt, accel[1] * dt);
    m_yaw = wrapPi(m_yaw + m_postureTurnRate * dt);
    auto feet = v3(m_pos);
    const auto up = snapPostureToSupport(feet);
    bphys::Vec3 velocity{std::sin(m_yaw) * m_speed, 0, std::cos(m_yaw) * m_speed};
    velocity -= up * dot(velocity, up);
    const auto step = velocity * dt;
    if (len2(step) > 0) {
        // The support cast has already applied the clearance. Sweep the
        // actual body so that the supporting slope does not consume the step.
        bphys::CastHit hit;
        feet += step * (sweepProxy(feet, step, hit, 0) ? hit.fraction : 1.0f);
        snapPostureToSupport(feet);
    }
    m_pos[0] = feet.x;
    m_pos[1] = feet.y;
    m_pos[2] = feet.z;
    m_vel[0] = velocity.x;
    m_vel[2] = velocity.z;
    if (!m_fight.Attacking() && play(std::string(prefix) + clip, true, 0.25f)) {
        if (wanted != 0 && speedMax > 0) entity->player.speed = std::fabs(m_speed) / speedMax;
        else if (wantedTurn != 0 && turnMax > 0) entity->player.speed = std::fabs(m_postureTurnRate) / (turnMax * rad);
    }
}

void Player::Reattach(world::World& w, int entity) {
    const float health = m_health, yaw = m_camYaw;
    FollowCamera cam = std::move(m_cam);
    Attach(w, entity);
    m_health = std::min(health, m_healthMax);
    m_camYaw = yaw, m_cam = std::move(cam);
    m_fight.Cancel();
}

// FUN_0012a71c builds the spline type mask from the character's abilities.
Player::ClimbTarget Player::superTarget() const {
    if (!m_climbs || !m_tuning) return {};
    unsigned types = 0;
    if (HasAbility("ClimbPoint")) types |= ClimbMask(ClimbType::Point);
    if (HasAbility("ClimbPole")) types |= ClimbMask(ClimbType::Pole);
    if (HasAbility("ClimbRail") || HasAbility("SuperRail")) types |= ClimbMask(ClimbType::Rail);
    if (HasAbility("ClimbZipline")) types |= ClimbMask(ClimbType::Zipline);
    if (HasAbility("ClimbSidle")) types |= ClimbMask(ClimbType::Sidle);
    if (HasAbility("ClimbSwing")) types |= ClimbMask(ClimbType::Swing);
    if (HasAbility("ClimbSpring")) types |= ClimbMask(ClimbType::Spring);
    if (HasAbility("ClimbGrind")) types |= ClimbMask(ClimbType::Grind) | ClimbMask(ClimbType::Track);

    const float nearRange = m_tuning->Float("Entity.Character.ClimbHighlights.SSpire.HLDistMinWorld", 10.0f);
    const float worldRange = m_tuning->Float("Entity.Character.ClimbHighlights.SSpire.HLDistMaxWorld", 20.0f);
    if (worldRange <= 0) return {};
    const float reach = std::max(nearRange, worldRange);
    const float height = m_tuning->Float("Entity.Character.ClimbHighlights.SSpire.HLDistYLimit", 7.0f);
    const float maxAngle = m_tuning->Float("Entity.Character.ClimbHighlights.SSpire.HLAngleMax", 60.0f) * (kPi / 180.0f);
    const float weight = m_tuning->Float("Entity.Character.ClimbHighlights.SSpire.HLWeighting", 0.75f);
    const V3 origin{m_pos[0], m_pos[1], m_pos[2]};

    // FUN_0012d3b0 keeps eight nearest path locations, then selects by world-space score.
    struct RankedPath {
        ClimbTarget target;
        float distance;
        V3 position;
    };
    std::vector<RankedPath> nearest;
    nearest.reserve(8);
    for (size_t i = 0; i < m_climbs->Paths().size(); ++i) {
        const ClimbPath& path = m_climbs->Path(int(i));
        if (int(i) == m_climb || !path.IsEnabled() || path.pts.empty() || !(types & ClimbMask(path.type))) continue;
        float distance;
        const float along = path.Closest(origin, &distance);
        if (distance > reach) continue;
        const auto slot = std::upper_bound(nearest.begin(), nearest.end(), distance,
                                           [](float value, const RankedPath& candidate) { return value < candidate.distance; });
        if (nearest.size() == 8 && slot == nearest.end()) continue;
        nearest.insert(slot, {{int(i), along}, distance, path.Pos(along)});
        if (nearest.size() > 8) nearest.pop_back();
    }

    const float fx = std::sin(m_yaw), fz = std::cos(m_yaw);
    const RankedPath* best = nullptr;
    float bestScore = std::numeric_limits<float>::max();
    for (const RankedPath& candidate : nearest) {
        const V3& q = candidate.position;
        if (q[1] - origin[1] > height) continue;
        const float dot = (q[0] - origin[0]) * fx + (q[2] - origin[2]) * fz;
        const float angle = candidate.distance < 1.0e-5f ? 0.0f
            : std::acos(std::clamp(dot / candidate.distance, -1.0f, 1.0f));
        if (angle > maxAngle) continue;
        const float score = (candidate.distance / worldRange) * (1.0f - weight) + (angle / kPi) * weight;
        if (score < bestScore) {
            best = &candidate;
            bestScore = score;
        }
    }
    if (!best) return {};

    // FUN_0012eb80 stops its occlusion ray short of the selected attach location.
    const int raycast = int(m_tuning->Float("Entity.Character.ClimbHighlights.Raycast", 7.0f));
    const ClimbPath& selected = m_climbs->Path(best->target.path);
    if ((raycast & 3) && (!(raycast & 4) || selected.raycastHighlight)) {
        const float margin = m_tuning->Float("Entity.Character.ClimbHighlights.OccludeDistMin", 0.5f);
        if (best->distance > margin) {
            const float t = 1.0f - margin / best->distance;
            const V3 end{std::lerp(origin[0], best->position[0], t), std::lerp(origin[1], best->position[1], t),
                         std::lerp(origin[2], best->position[2], t)};
            if (RayHit(origin.data(), end.data(), nullptr, nullptr)) return {};
        }
    }
    return best->target;
}

void Player::setSuperCharging(bool charging) {
    if (m_superCharging == charging) return;
    m_superCharging = charging;
    if (charging) play("Super_Spire_Charge_Start", false, 0.25f);
    if (world::Entity* entity = m_world ? m_world->Get(m_entity) : nullptr; entity && entity->lifetime)
        entity->lifetime->ChangeState(charging ? "Super_Spire_FX_On" : "Super_Spire_FX_Off");
}

bool Player::SuperSpireTarget(float out[3]) const {
    if (!m_superCharging || m_superTarget.path < 0 || !m_climbs) return false;
    const V3 q = m_climbs->Path(m_superTarget.path).Pos(m_superTarget.along);
    out[0] = q[0], out[1] = q[1], out[2] = q[2];
    return true;
}

void Player::SetViewOverride(const float* m16, float fovY) {
    m_viewOverride = m16 != nullptr;
    if (!m16) return;
    std::copy(m16, m16 + 16, m_view);
    m_viewFov = fovY;
    // (the stick moves along the view: its look direction, -z, projected)
    m_camYaw = std::atan2(-m16[8], -m16[10]);
    if (m_cam.Valid()) m_cam.SetYaw(m_camYaw);
}

void Player::Placed() {
    endGlide();
    m_superSpringFlight = false;
    m_springImpacts.clear();
    world::Entity* e = m_world ? m_world->Get(m_entity) : nullptr;
    if (!e) return;
    for (int i = 0; i < 3; ++i) m_pos[i] = e->base.at(i, 3), m_vel[i] = 0, m_safe[i] = m_pos[i];
    m_speed = 0;
    m_yaw = std::atan2(e->base.at(0, 2), e->base.at(2, 2));
    m_camYaw = m_yaw;
    ResetCamera();
    m_grounded = false;
    m_doubleJumped = false;
    m_hovering = m_hoverFalling = m_hoverOut = false;
    m_skidTime = -1;
    m_groundTime = 0;
    m_climbJump = false;
    m_edgeCool = 0;
    m_mode = Mode::Air;
    m_climb = -1;
    m_superCharging = false;
    m_superTarget = {};
    m_arcTime = 0;
    m_fight.Cancel();
    clearCombatAnimation();
    m_invulnerable = 0;
    m_poisonTime = m_poisonRate = 0;
    m_flashTime = -1;
    m_reactFx = DamageType::Impact;
    m_deathFreeze = false;
    m_rewindDelay = 0;
    m_rewindT = -1;
    m_rewindRejected = false;
    m_inside.clear();
    // (placed on an attach point: perched on it, as the original's checkpoints on spires)
    if (m_climbs) {
        float s = 0;
        const int c = m_climbs->Nearest({m_pos[0], m_pos[1], m_pos[2]}, ClimbMask(ClimbType::Point), 0.6f, 0.8f, 0.8f, &s);
        if (c >= 0) m_climb = c, m_climbS = 0, m_climbSpeed = 0, m_mode = Mode::Climb;
    }
}

void Player::QueueCheckpointAttach() {
    // FUN_0012bf70 uses the Crawl body when a checkpoint has an authored Crawl spline.
    if (tryCrawl(false)) return;
    // Other checkpoints enter the airborne state with the attachment request pending.
    m_mode = Mode::Air;
    m_grounded = false;
    m_climb = -1;
    m_attachQueue = m_tuning->Float("Entity.Character.Attach.QueueTimeMax", 0.6f);
}

void Player::Fly(float dt, const PlayerInput& in, float up, float speed) {
    m_used.clear();
    if (!m_world || !m_tuning || !m_world->Get(m_entity)) return;
    SuspendCollision();
    endGlide();
    const float cy = std::cos(m_camYaw), sn = std::sin(m_camYaw);
    const float dx = -in.moveX * cy + in.moveY * sn, dz = in.moveX * sn + in.moveY * cy;
    const float v = 10.0f * speed;   // (m/s; R1 / Shift x4, L1 / Ctrl x0.25)
    m_pos[0] += dx * v * dt, m_pos[1] += up * v * dt, m_pos[2] += dz * v * dt;
    if (std::hypot(dx, dz) > 0.05f) m_yaw = std::atan2(dx, dz);
    m_vel[0] = dx * v, m_vel[1] = 0, m_vel[2] = dz * v;
    m_grounded = true, m_airJump = false, m_doubleJumped = false, m_airTime = 0;
    m_mode = Mode::Ground;
    updateCamera(dt, in.lookX, in.lookY, false);
    animate(in);
    m_vel[0] = m_vel[2] = 0;
}

bool Player::TriggerCentre(const std::string& name, float out[3]) const {
    if (!m_phys) return false;
    for (size_t id = 0; id < m_triggerNames.size(); ++id) {
        if (m_triggerNames[id] != name) continue;
        const bphys::Body* b = m_phys->body(bphys::BodyId(id));
        if (!b || !b->shape) continue;
        const bphys::Aabb box = b->shape->aabb(b->xf, 0);
        out[0] = box.centre().x, out[1] = box.centre().y, out[2] = box.centre().z;
        return true;
    }
    return false;
}

void Player::ForEachTrigger(const std::function<void(const std::string&, const float*, const float*, const float*, const float*)>& fn) const {
    for (const AudioVolume& v : m_audioVolumes) fn(v.name, v.rot, v.pos, v.lo, v.hi);
    if (!m_phys) return;
    for (size_t id = 0; id < m_triggerNames.size(); ++id) {
        if (m_triggerNames[id].empty()) continue;
        const bphys::Body* b = m_phys->body(bphys::BodyId(id));
        if (!b || !b->shape) continue;
        const bphys::Aabb box = b->shape->aabb(bphys::Transform{}, 0);
        const float rot[4] = {b->xf.r.x, b->xf.r.y, b->xf.r.z, b->xf.r.w}, pos[3] = {b->xf.t.x, b->xf.t.y, b->xf.t.z};
        const float lo[3] = {box.lo.x, box.lo.y, box.lo.z}, hi[3] = {box.hi.x, box.hi.y, box.hi.z};
        fn(m_triggerNames[id], rot, pos, lo, hi);
    }
}

bool Player::GroundAt(float x, float z, float fromY, float* y) const {
    if (!m_phys) return false;
    bphys::RayHit hit;
    auto solid = [](const bphys::Body& b) { return !b.trigger; };
    if (!m_phys->castRay({x, fromY, z}, {x, fromY - 200.0f, z}, hit, queryFilter(), proxyBody(), kNoCharacterBodies, +solid)) return false;
    *y = fromY - 200.0f * hit.fraction;
    return true;
}

std::string Player::RayBody(const float a[3], const float b[3]) const {
    if (!m_phys) return {};
    bphys::RayHit hit;
    auto solid = [](const bphys::Body& body) { return !body.trigger; };
    if (!m_phys->castRay(v3(a), v3(b), hit, queryFilter(), proxyBody(), kNoCharacterBodies, +solid)) return {};
    const bphys::Body* body = m_phys->body(hit.body);
    char at[64];
    std::snprintf(at, sizeof at, " at %.2f (layer %u)", hit.fraction, body ? body->filterInfo & 31 : 0u);
    return (body ? body->name : std::string("?")) + at;
}

void Player::DumpTriggers(FILE* f) const {
    if (!m_phys) return;
    for (size_t id = 0; id < m_triggerNames.size(); ++id) {
        if (m_triggerNames[id].empty()) continue;
        const bphys::Body* b = m_phys->body(bphys::BodyId(id));
        if (!b || !b->shape) continue;
        const bphys::Aabb box = b->shape->aabb(b->xf, 0);
        std::fprintf(f, "TRIGGER %s %.2f %.2f %.2f  %.2f %.2f %.2f\n", m_triggerNames[id].c_str(), box.lo.x, box.lo.y, box.lo.z, box.hi.x, box.hi.y, box.hi.z);
    }
}

bool Player::Inside(const std::string& trigger) const {
    for (bphys::BodyId id : m_inside)
        if (id < m_triggerNames.size() && m_triggerNames[id] == trigger) return true;
    return false;
}

std::vector<std::string> Player::TriggerNames(const std::string& prefix) const {
    std::vector<std::string> out;
    for (const std::string& n : m_triggerNames)
        if (!n.empty() && n.starts_with(prefix) && std::find(out.begin(), out.end(), n) == out.end()) out.push_back(n);
    return out;
}

bool Player::StandsOn(bphys::BodyId body) const {
    if (!m_grounded || body == bphys::kNoBody) return false;
    if (m_groundBody == body) return true;
    if (!m_phys || !m_phys->body(proxyBody())) return false;
    // (the character proxy's support contacts, as the Havok character's: a body under it within the keep distance)
    std::vector<std::pair<bphys::BodyId, bphys::ContactPoint>> contacts;
    m_phys->getClosestPoints(proxyBody(), 0.1f, contacts, 1u << world::kColPartFixedLayer);
    for (const auto& [id, point] : contacts)
        if (id == body && point.normal.y > 0.5f) return true;
    return false;
}

std::vector<std::string> Player::TriggersTouching(bphys::BodyId body) const {
    std::vector<std::string> out;
    if (!m_phys || !m_phys->body(body)) return out;
    std::vector<std::pair<bphys::BodyId, bphys::ContactPoint>> contacts;
    m_phys->getClosestPoints(body, 0, contacts, 1u << kLayerTrigger);
    for (const auto& [id, point] : contacts)
        if (point.distance <= 0 && id < m_triggerNames.size() && !m_triggerNames[id].empty()) out.push_back(m_triggerNames[id]);
    return out;
}

void Player::Teleport(const float pos[3], bool keepCamera) {
    endGlide();
    m_superSpringFlight = false;
    m_springImpacts.clear();
    for (int i = 0; i < 3; ++i) m_pos[i] = pos[i], m_vel[i] = 0;
    m_speed = 0;
    m_grounded = false;
    m_mode = Mode::Air;
    m_climb = -1;
    if (m_car) m_car->Place(m_pos, m_yaw);
    else {
        setProxyMode(ProxyMode::Standing);
        syncProxy();
    }
    if (!keepCamera) ResetCamera();
    if (world::Entity* e = m_world ? m_world->Get(m_entity) : nullptr)
        m_world->SetTransform(*e, world::Translate({m_pos[0], m_pos[1], m_pos[2]}) * world::RotateY(m_yaw));
}

void Player::Place(const float pos[3], float yaw) {
    m_yaw = m_camYaw = yaw;
    Teleport(pos);
}

void Player::Abilities(const std::string& ability, bool on) {
    if (on) m_disabled.erase(ability);
    else m_disabled.insert(ability);
}

bool Player::HasAbility(int index) const {
    if (index < 0 || index >= abilities::kCount || !m_abilitySet[size_t(index)]) return false;
    return !m_disabled.count(abilities::Get(index).name);
}

bool Player::PowerBarShown() const {
    for (int i = 0; i < abilities::kCount; ++i)
        if (abilities::Get(i).power && HasAbility(i)) return true;
    return false;
}

void Player::SpendPower(float amount) {
    m_power = std::max(0.0f, m_power - amount);
    m_powerSpent = true;
}

// the player block's recharge (FUN_00465cd8): the character's recharge per second up to Game.Player.Power.Max, none in
// a frame that spent power (Game.Player.Power.Recharge is only the block's value before a character attaches)
void Player::updatePower(float dt) {
    if (m_tuning) m_powerMax = m_tuning->Float("Game.Player.Power.Max", 100.0f);
    if (m_power < 0) m_power = m_powerMax;
    if (!m_powerSpent) m_power = std::min(m_powerMax, m_power + m_powerRecharge * dt);
    m_powerSpent = false;
}

void Player::stickDir(const PlayerInput& in, float* dx, float* dz, float* mag) const {
    *mag = std::min(1.0f, std::hypot(in.moveX, in.moveY));
    const float cy = std::cos(m_camYaw), sn = std::sin(m_camYaw);
    // world direction: the camera's forward (its look direction projected) and right
    float x = -in.moveX * cy + in.moveY * sn, z = in.moveX * sn + in.moveY * cy;
    const float l = std::hypot(x, z);
    if (l > 1e-4f) x /= l, z /= l;
    *dx = x, *dz = z;
}

bool Player::Blocked(const float a[3], const float b[3], uint32_t layers) const {
    if (!m_phys) return false;
    bphys::RayHit hit;
    auto solid = [](const bphys::Body& body) { return !body.trigger; };
    return m_phys->castRay(v3(a), v3(b), hit, queryFilter(), proxyBody(), layers & kNoCharacterBodies, +solid);
}

// the sprint's EBOOT defaults (not in Tuning.xmb; FUN_0019fed0, read in RPCS3's memory: build/ref/tv1, tv2):
// Ground.SprintDblTapTimeMax 0.3; SprintSuper1Cost (35 to start, 100 / s) and SprintSuper2Cost (50, 50 / s);
// SprintSuperSpeed (12.5, 12.5)
static constexpr float kSprintDblTap = 0.3f, kSprintSuperCost[2][2]{{35.0f, 100.0f}, {50.0f, 50.0f}}, kSprintSuperSpeed[2]{12.5f, 12.5f};

bool Player::RayHit(const float a[3], const float b[3], float* frac, float normal[3]) const {
    if (!m_phys) return false;
    bphys::RayHit hit;
    auto solid = [](const bphys::Body& body) { return !body.trigger; };
    // (the level's and the props' layers: the guards and players are the projectiles' targets, tested apart)
    if (!m_phys->castRay(v3(a), v3(b), hit, queryFilter(), bphys::kNoBody, (1u << kLayerLevel) | (1u << kLayerProp), +solid)) return false;
    if (frac) *frac = hit.fraction;
    if (normal) normal[0] = hit.normal.x, normal[1] = hit.normal.y, normal[2] = hit.normal.z;
    return true;
}

// FUN_0014de88 uses the character's glide clips and attaches a separate
// glider entity. Releasing it starts the entity's authored lifetime fade.
void Player::endGlide() {
    if (m_glideTime < 0) return;
    m_glideTime = -1;
    if (auto* glider = m_world->Get(m_glider)) {
        glider->attachTo = -1;
        glider->def->node.GetFloat(ape::HashName("LifetimeMax"), &glider->lifeRemaining, 1);
        m_world->PlayAnim(*glider, m_prefix + "Glider_Glide_Exit", 1, 0.25f, world::EndState::Hold, false);
        if (glider->lifetime) glider->lifetime->ChangeState("despawn");
    }
    m_glider = -1;
}

void Player::updateGlide(float dt, const PlayerInput& in) {
    auto* character = m_world->Get(m_entity);
    const Tuning& t = *m_tuning;
    const float maxTime = t.Float("Entity.Character.Move.Air.Glide.TimeMax", -1.0f);
    const bool starting = m_glideTime >= 0 && m_clip == "Glide_Start" && character->player.clip &&
        !character->player.done && m_glideTime < t.Float("Entity.Character.Move.Air.Glide.StartTimeMax", 0.5f);
    if ((!in.sprint && !starting) || !HasAbility("Glide") || (maxTime >= 0 && m_glideTime >= maxTime)) {
        endGlide();
        return;
    }
    if (m_glideTime < 0) {
        m_glideTime = 0;
        m_glideFalling = false;
        m_climbJump = false;
        m_used = "Glide";
        if (auto* glider = m_world->Spawn(m_prefix + "Glider", character->world)) {
            glider->lifeRemaining = -1;
            m_glider = glider->id;
            m_world->Attach(*glider, *character, "", "", world::Mat4{});
            m_world->PlayAnim(*glider, m_prefix + "Glider_Glide_Start", 1, 0, world::EndState::Hold, false);
        }
        play("Glide_Start", false, 0.25f);
    }
    m_glideTime += dt;
    m_glideFalling |= m_vel[1] <= 0;

    float dx, dz, mag;
    stickDir(in, &dx, &dz, &mag);
    m_glideTurn = mag >= t.Float("Entity.Character.Move.Air.TurnJoyMin", 0.25f) ?
        wrapPi(std::atan2(dx, dz) - m_yaw) : 0;
    const float turn = t.Vec3("Entity.Character.Move.Air.Glide.TurnParams")[0] * kPi / 180.0f * dt;
    m_yaw = wrapPi(m_yaw + std::clamp(m_glideTurn, -turn, turn));
    const float speed = t.Float("Entity.Character.Move.Air.SpeedMaxDefault", 7.5f);
    const float friction = t.Float("EntityComp.Physics.Input.AirFrictionXZ", 0.125f);
    const float blend = 1.0f - std::pow(1.0f - friction, dt * 60.0f);
    m_vel[0] = std::lerp(m_vel[0], speed * std::sin(m_yaw), blend);
    m_vel[2] = std::lerp(m_vel[2], speed * std::cos(m_yaw), blend);
}

void Player::move(float dt, const PlayerInput& in, bool control) {
    const Tuning& t = *m_tuning;
    // Matched with the original in RPCS3 (notes/PROGRESS.md: the player at 0x372c46e0 traced each frame on
    // the Paris rooftop): the ground speed ramps at Ground.AccelMax (22.5 m/s^2, the executable's default) up to
    // SpeedmaxDefault and stops at 50 m/s^2; the stick below JoyMinWalk does not move Sly; a jump sets the vertical
    // speed (PowerMaxDefault 9.25 / Doublejump.PowerMax 10.5) and the horizontal one to the stick times the air top speed
    // at once; gravity is Havok.Default.Gravity x EntityComp.Physics.GravityScalar (22.05 m/s^2), the position moved
    // by the speed before gravity changes it.
    PlayerInput stick = in;
    if (!control) stick.moveX = stick.moveY = 0;
    float dx, dz, mag;
    stickDir(stick, &dx, &dz, &mag);
    const float rawMag = mag;
    const AttackDef* attack = m_fight.Attacking() ? m_fight.Current() : nullptr;
    const bool fullBodyAttack = attack && !combatLayer(*attack);
    const bool charging = m_fight.state() == Combat::Charge;
    const bool attackMove = fullBodyAttack && (charging ? m_fight.ChargeMovable() : m_fight.Movable());
    const bool attackTurn = fullBodyAttack &&
        (attack->steerable || (m_grounded && attackMove) ||
         (m_fight.state() == Combat::Finish && !attack->finishLocked));
    const float walkMin = t.Float("Entity.Character.Move.Ground.JoyMinWalk", 0.5f),
                runMin = t.Float("Entity.Character.Move.Ground.JoyMinRun", 0.85f);
    if (mag < walkMin || (fullBodyAttack && !attackMove)) mag = 0;
    // MoveLimit selects the locomotion gait under a layered charge.
    int gait = 3;
    if (charging && attack) gait = attack->moveLimit;
    if (gait == 0) mag = 0;
    else if (gait == 1) mag = std::min(mag, runMin - 1e-3f);
    const float groundSpeed = t.Float("Entity.Character.Move.Ground.SpeedmaxDefault", 6.3f);
    float runSpeed = groundSpeed;
    // sneaking (an unaware guard near: Ground.Sneak.Speedmax) and R1's sprint (Ground.SpeedmaxSprint)
    if (in.sneak && SlyLike()) runSpeed = t.Float("Entity.Character.Move.Ground.Sneak.Speedmax", 4.5f);
    // (the samurai armor walks: its clips' Run is Samurai_Walk; its <movement> 4.0; slower still with the shield up)
    else if (m_kind == Kind::Samurai) runSpeed = 4.0f;
    // aiming: Ground.Aim.SpeedmaxRun, no sprint (R1 shoots)
    else if (m_shootState == 1) runSpeed = t.Float("Entity.Character.Move.Ground.Aim.SpeedmaxRun", 6.3f);
    else if (in.sprint && control && gait >= 3) runSpeed = t.Float("Entity.Character.Move.Ground.SpeedmaxSprint", 9.5f);
    // R1's double tap (FUN_001978f0: each press of action 3 restarts a timer; a press within
    // Ground.SprintDblTapTimeMax of the one before sets the sprint state's bit 25 until R1 is let go): on the sprint's
    // restart it starts the turbo (SprintTurbo2 / 1, 0x4c / 0x4b, when the power covers SprintSuper2 / 1Cost; Bentley's
    // burst upgrades) and the sprint attack (fight)
    m_r1DoubleTap = false;
    if (in.sprintPressed && control) {
        if (m_r1Since > 0 && ++m_r1Presses > 1 && m_r1Since <= t.Float("Entity.Character.Move.Ground.SprintDblTapTimeMax", kSprintDblTap))
            m_r1Double = m_r1DoubleTap = true;
        m_r1Since = 0;
    }
    if (!in.sprint) m_r1Double = false;
    m_r1Since += dt;
    if (m_r1DoubleTap && m_grounded && m_mode == Mode::Ground) {
        const int level = HasAbility(0x4c) && Power() >= kSprintSuperCost[1][0] ? 2 : HasAbility(0x4b) && Power() >= kSprintSuperCost[0][0] ? 1 : 0;
        if (level) m_turbo = level;
    }
    // the turbo: its cost per second from the power, SprintSuperSpeed while it lasts; it ends with the power or the sprint
    if (m_turbo && (!in.sprint || !m_grounded || m_mode != Mode::Ground)) m_turbo = 0;
    if (m_turbo) {
        SpendPower(kSprintSuperCost[m_turbo - 1][1] * dt);
        if (Power() <= 0) m_turbo = 0;
        else if (gait >= 3) runSpeed = kSprintSuperSpeed[m_turbo - 1];
    }
    // (the walk between JoyMinWalk and JoyMinRun: RPCS3 gives 2.07 m/s at a 0.61 deflection and 3.5 at 0.77, a line
    // through (0.388, 0) with 9.16 m/s per unit; from JoyMinRun the run speed)
    float target = 0;
    if (mag > 0) target = mag >= runMin ? runSpeed : std::clamp(9.16f * (mag - 0.388f), 0.0f, runSpeed);
    // FUN_0013c8c8 writes a speed request for full-body Movable attacks.
    if (attackMove) target = mag * mag * groundSpeed;
    if (m_mode == Mode::Action) target = 0;
    constexpr float kDegToRad = kPi / 180.0f;
    const bool turn = fullBodyAttack
        ? attackTurn && rawMag >= (m_grounded ? t.Float("Entity.Character.Move.Ground.JoyMinTurn", 0.35f)
                                             : t.Float("Entity.Character.Move.Air.TurnJoyMin", 0.25f))
        : mag > 0;
    // FUN_00149f98 enters Hover from the double jump after Hover.TimeMin.
    // FUN_0014f520 drains power while Cross is held and latches the descent
    // separately, so the jump keeps its normal gravity through the apex.
    if (m_doubleJumped && !in.jumpHeld) m_hoverOut = true;
    m_hovering = m_mode == Mode::Air && !m_grounded && m_doubleJumped && !m_hoverOut &&
                 control && HasAbility("Hover") &&
                 m_airTime >= t.Float("Entity.Character.Move.Air.Hover.TimeMin", 0.3f);
    if (m_hovering) {
        SpendPower(t.Float("Entity.Character.Move.Air.Hover.Cost", 100.0f) * dt);
        if (Power() <= 0) m_hovering = false, m_hoverOut = true;
        else {
            m_hoverFalling |= m_vel[1] <= 0;
            m_used = "Hover";
        }
    }
    if (m_grounded) {
        m_groundTime += dt;
        const float delta = turn ? wrapPi(std::atan2(dx, dz) - m_yaw) : 0.0f;
        const bool hardTurn = std::abs(delta) > t.Float("Entity.Character.Move.Ground.AnglemaxDefault", 75.0f) * kDegToRad;
        const auto* entity = m_world->Get(m_entity);
        if (m_skidTime >= 0 && (m_skidTime >= t.Float("Entity.Character.Move.Ground.SkidTimeMax", 0.45f) ||
                               (entity && entity->player.done)))
            m_skidTime = -1;
        if (m_skidTime < 0 && control && m_mode == Mode::Ground && !m_fight.Attacking() && HasAbility("Skid") &&
            t.Float("Entity.Character.Move.Ground.SkidEnable", 1) &&
            m_groundTime >= t.Float("Entity.Character.Move.Ground.SkidTimeMin", 0) &&
            m_speed >= t.Float("Entity.Character.Move.Ground.SkidSpeedMin", 7.8f) && (mag == 0 || hardTurn)) {
            // FUN_001978f0 ground substate 4 uses the Sprint_Stop clips
            // and the skid friction scalar while the stop is playing.
            if (play(!hardTurn ? "Sprint_Stop" : delta < 0 ? "Sprint_Stop_L" : "Sprint_Stop_R", false, 0))
                m_skidTime = 0;
        }
        if (m_skidTime >= 0) {
            m_skidTime += dt;
            m_speed = std::max(0.0f, m_speed - 50.0f * t.Float("Entity.Character.Move.Ground.SkidFrictionScalar", 0.5f) * dt);
            m_vel[0] = std::sin(m_yaw) * m_speed;
            m_vel[2] = std::cos(m_yaw) * m_speed;
        } else {
            // turn towards the stick (Ground.TurnMaxDefault 900 deg/s, TurnMaxRun 450 at run speed)
            if (m_shootState == 1 && m_mode != Mode::Action) {
                // aiming: she faces the aim and strafes along the stick
                const float want = mag > 0 ? std::atan2(dx, dz) : m_aimYaw;
                m_yaw = m_aimYaw;
                const float accel = t.Float("Entity.Character.Move.Ground.AccelMax", 22.5f), decel = 50.0f;
                if (m_speed < target) m_speed = std::min(target, m_speed + accel * dt);
                else m_speed = std::max(target, m_speed - decel * dt);
                m_vel[0] = std::sin(want) * m_speed;
                m_vel[2] = std::cos(want) * m_speed;
            } else if (in.sneakFace && in.sneak && control && m_mode == Mode::Ground && !fullBodyAttack) {
                // the sneak record's bit 29: he turns to the target (FUN_001978f0 753: the facing), moving
                // along the stick (the move direction)
                const float face = std::atan2(in.sneakFaceX, in.sneakFaceZ);
                const float turnMax = t.Float("Entity.Character.Move.Ground.TurnMaxDefault", 900.0f) * kDegToRad;
                const float want = mag > 0 ? std::atan2(dx, dz) : m_yaw;
                m_yaw = wrapPi(m_yaw + std::clamp(wrapPi(face - m_yaw), -turnMax * dt, turnMax * dt));
                const float accel = t.Float("Entity.Character.Move.Ground.AccelMax", 22.5f), decel = 50.0f;
                if (m_speed < target) m_speed = std::min(target, m_speed + accel * dt);
                else m_speed = std::max(target, m_speed - decel * dt);
                m_vel[0] = std::sin(want) * m_speed;
                m_vel[2] = std::cos(want) * m_speed;
            } else if (turn && m_mode != Mode::Action) {
                const float want = std::atan2(dx, dz);
                const float turnMax = (!fullBodyAttack && m_speed >= runSpeed * 0.95f ? t.Float("Entity.Character.Move.Ground.TurnMaxRun", 450.0f)
                                                                   : t.Float("Entity.Character.Move.Ground.TurnMaxDefault", 900.0f)) * kDegToRad;
                m_yaw = wrapPi(m_yaw + std::clamp(wrapPi(want - m_yaw), -turnMax * dt, turnMax * dt));
            }
            if ((m_shootState != 1 || m_mode == Mode::Action) && !(in.sneakFace && in.sneak && control && m_mode == Mode::Ground && !fullBodyAttack)) {
                const float accel = t.Float("Entity.Character.Move.Ground.AccelMax", 22.5f), decel = 50.0f;
                if (m_speed < target) m_speed = std::min(target, m_speed + accel * dt);
                else m_speed = std::max(target, m_speed - decel * dt);
                m_vel[0] = std::sin(m_yaw) * m_speed;
                m_vel[2] = std::cos(m_yaw) * m_speed;
            }
        }
    } else {
        m_groundTime = 0;
        m_skidTime = -1;
        // a springboard's bit 22: no glide (FUN_00149b08's 0xa6 request)
        if (control && m_mode == Mode::Air && !m_fight.Attacking() && !launchNoAirMoves()) updateGlide(dt, in);
        else endGlide();
        if (m_glideTime < 0) {
            if (m_hovering) {
                const float maxXZ = t.Float("Entity.Character.Move.Air.Hover.SpeedMaxXZ", 6.0f);
                const float acc = t.Float("Entity.Character.Move.Air.Hover.AccMaxXZ", 10.0f);
                const float dvx = dx * maxXZ * rawMag - m_vel[0];
                const float dvz = dz * maxXZ * rawMag - m_vel[2];
                const float delta = std::hypot(dvx, dvz);
                if (delta > 0) {
                    // FUN_00132ac0 caps the requested velocity change.
                    // FUN_00269860 blends towards it with the air friction.
                    const float friction = t.Float("EntityComp.Physics.Input.AirFrictionXZ", 0.125f);
                    const float blend = 1.0f - std::pow(1.0f - friction, dt * 60.0f);
                    const float step = std::min(1.0f, acc / delta) * blend;
                    m_vel[0] += dvx * step;
                    m_vel[2] += dvz * step;
                }
                if (rawMag >= t.Float("Entity.Character.Move.Air.TurnJoyMin", 0.25f)) {
                    // FUN_004a87f8 turns at the top rate and eases into the
                    // desired heading over the TurnParams braking interval.
                    const char* key = "Entity.Character.Move.Air.Hover.TurnParams";
                    const auto turn = t.Has(key) ? t.Vec3(key) : std::array{700.0f, 0.0f, 0.25f};
                    const float error = wrapPi(std::atan2(dx, dz) - m_yaw);
                    const float fastest = turn[0] * kDegToRad;
                    const float slowest = turn[1] * kDegToRad;
                    const float brakeTime = turn[2];
                    const float angle = std::abs(error);
                    float remaining = std::max(0.0f, angle - fastest * dt);
                    if (fastest > slowest && brakeTime > 0) {
                        const float acceleration = (fastest - slowest) / brakeTime;
                        const float brakeAngle = (fastest + slowest) * brakeTime * 0.5f;
                        const float cruiseTime = std::max(0.0f, (angle - brakeAngle) / fastest);
                        if (dt >= cruiseTime) {
                            const float speed = std::sqrt(slowest * slowest + 2 * acceleration * std::min(angle, brakeAngle));
                            const float left = std::max(0.0f, (speed - slowest) / acceleration + cruiseTime - dt);
                            remaining = left * (slowest + acceleration * left * 0.5f);
                        }
                    }
                    m_yaw = wrapPi(m_yaw + std::copysign(angle - remaining, error));
                }
            } else {
                const float airMax = t.Float(m_doubleJumped ? "Entity.Character.Move.Air.SpeedMaxDoublejump" : "Entity.Character.Move.Air.SpeedMaxDefault", 7.5f);
                const float acc = t.Float(m_doubleJumped ? "Entity.Character.Move.Air.AccDoublejump" : "Entity.Character.Move.Air.AccDefault", 1.5f);
                // (air control: towards the stick at AccDefault x the air top speed per second; none on the super spire's arc)
                // and none after a springboard with bit 30 (FUN_00132ac0 skips the input velocity and the facing)
                const float step = m_arcTime > 0 || launchNoControl() ? 0.0f : acc * airMax * dt;
                // the change as one vector, its length at most the step (FUN_00132ac0, 0x13418c: the stick's
                // velocity minus the controller's, FUN_00734e2c's length over +0x2c scaled down by FUN_00735a64): with the
                // stick let go a sideways launch slows along its direction (RPCS3 ref/cat1: x and z in proportion),
                // per axis the smaller component stopped first
                const float ddx = dx * airMax * mag - m_vel[0], ddz = dz * airMax * mag - m_vel[2];
                const float change = std::hypot(ddx, ddz);
                const float scale = change > step ? (change > 0 ? step / change : 0.0f) : 1.0f;
                m_vel[0] += ddx * scale;
                m_vel[2] += ddz * scale;
                if (turn && !launchNoControl()) {
                    const float delta = wrapPi(std::atan2(dx, dz) - m_yaw);
                    float amount = std::fabs(delta);
                    if (fullBodyAttack) {
                        // FUN_00132ac0 selects Air.Attack.TurnParams for the combat substate.
                        // FUN_004a87f8 uses a constant rate until the braking distance, then decelerates to the end rate.
                        constexpr const char* key = "Entity.Character.Move.Air.Attack.TurnParams";
                        const auto params = t.Has(key) ? t.Vec3(key) : V3{900, 0, 0.25f};
                        const float maxRate = params[0] * kDegToRad, endRate = params[1] * kDegToRad;
                        const float brakingTime = params[2];
                        if (maxRate > endRate && maxRate > 0 && brakingTime > 0) {
                            const float brakingDistance = (maxRate + endRate) * brakingTime * 0.5f;
                            const float atMax = std::clamp((amount - brakingDistance) / maxRate, 0.0f, dt);
                            if (atMax >= dt) {
                                amount = maxRate * dt;
                            } else {
                                const float deceleration = (maxRate - endRate) / brakingTime;
                                const float remaining = std::max(0.0f, amount - maxRate * atMax);
                                const float brakingRate = std::sqrt(endRate * endRate + 2.0f * deceleration * remaining);
                                const float timeLeft = std::max(0.0f, (brakingRate - endRate) / deceleration - (dt - atMax));
                                amount -= (endRate + 0.5f * deceleration * timeLeft) * timeLeft;
                            }
                        } else {
                            amount = std::min(amount, std::max(0.0f, maxRate) * dt);
                        }
                    } else {
                        amount = std::min(amount, t.Float("Entity.Character.Move.Air.TurnMaxDefault", 270.0f) * kDegToRad * dt);
                    }
                    m_yaw = wrapPi(m_yaw + std::copysign(amount, delta));
                }
            }
        }
        m_speed = std::hypot(m_vel[0], m_vel[2]);
        // a springboard's bit 11 (FUN_00132ac0): the body along the velocity -- the frame's z the velocity's
        // direction, its up tipped from the vertical by at most Air.OrientToVelAngleMax (about its x), slerped towards
        // that by 1 - (1 - Air.OrientToVelInterp) per 60th of a second (FUN_004a83a0)
        // TODO: as the heading and a pitch about x (same limit and rate), not the frame's slerp
        if (m_launched && m_launch.orientToVel) {
            const float maxPitch = t.Float("Entity.Character.Move.Air.OrientToVelAngleMax", 45.0f) * kDegToRad;
            const float k = 1.0f - std::pow(1.0f - t.Float("Entity.Character.Move.Air.OrientToVelInterp", 0.085f), dt * 60.0f);
            if (m_speed > 1e-3f) m_yaw = wrapPi(m_yaw + wrapPi(std::atan2(m_vel[0], m_vel[2]) - m_yaw) * k);
            const float pitch = std::clamp(std::atan2(m_vel[1], m_speed), -maxPitch, maxPitch);
            m_orientPitch += (pitch - m_orientPitch) * k;
        }
    }
    if (m_rootVel) {
        const float c = std::cos(m_yaw), s = std::sin(m_yaw);
        m_vel[0] = m_rootVelXZ[0] * c + m_rootVelXZ[1] * s;
        m_vel[2] = -m_rootVelXZ[0] * s + m_rootVelXZ[1] * c;
        m_speed = 0;
    }
    float g = t.Float("Havok.Default.Gravity", -9.8f) * t.Float("EntityComp.Physics.GravityScalar", 2.25f);
    // jumps: the vertical speed, and the stick's direction at the air top speed
    auto launch = [&](float power, const char* airKey, float airDef) {
        m_vel[1] = power;
        if (mag > 0) {
            const float airMax = t.Float(airKey, airDef) * mag;
            m_vel[0] = dx * airMax, m_vel[2] = dz * airMax;
            m_yaw = std::atan2(dx, dz);
        }
    };
    if (control && in.jump && m_glideTime < 0 && !m_disabled.count("Jump") && m_mode != Mode::Action) {
        if (m_grounded && Poisoned() && t.Bool("Entity.Character.Move.Ground.PoisonNoJump", true)) {
            // FUN_0013b768 (the jump state's start): poisoned (+0xb8 bit 0x40) with PoisonNoJump, no jump: its
            // substate 3 plays Damage_Poison (the cough, blend 0.25) until the clip ends or PoisonJumpTime passes
            m_used = "PoisonJump";
            m_speed = 0;
            m_vel[0] = m_vel[2] = 0;
            float hold = t.Float("Entity.Character.Move.Ground.PoisonJumpTime", kPoisonJumpTime);
            if (play("Damage_Poison", false, 0.25f)) {
                const world::AnimPlayer& anim = m_world->Get(m_entity)->player;
                if (anim.clip && anim.speed > 0) hold = std::min(hold, anim.clip->duration / anim.speed);
            }
            m_mode = Mode::Action;
            m_actionTime = 0;
            m_actionLen = std::max(0.0f, hold);
        } else if (m_grounded) {
            m_used = "Jump";
            m_airJump = true;
            launch(t.Float("Entity.Character.Move.Jump.PowerMaxDefault", 9.25f), "Entity.Character.Move.Air.SpeedMaxDefault", 7.5f);
            m_grounded = false;
            m_airTime = 0;
        } else if (!m_doubleJumped && HasAbility("DoubleJump") && !m_disabled.count("DoubleJump") && !launchNoAirMoves() &&
                   m_airTime >= t.Float("Entity.Character.Move.Doublejump.TimeMin", 0.15f) &&
                   m_airTime < t.Float("Entity.Character.Move.Doublejump.TimeMax", 7.0f)) {
            m_used = "DoubleJump";
            m_climbJump = false;
            m_superSpringFlight = false;
            // FUN_00149f98 (0x14a380–0x14ac08) measures progress along a
            // nominal ballistic jump. While rising it sets the speed for
            // the remaining height. While falling it finds the later root
            // of the second arc and solves the speed for that flight time.
            const float power = t.Float("Entity.Character.Move.Jump.PowerMaxDefault", 9.25f);
            const float doublePower = t.Float("Entity.Character.Move.Doublejump.PowerMax", 10.5f);
            if (g < -1e-5f && doublePower > power && power > 0) {
                const float nominal = std::sqrt(-2.0f * g * power);
                const float vy = std::min(m_vel[1], nominal);
                const float nominalTime = (vy - nominal) / g;
                const float height = std::max(0.0f, nominalTime * (nominal + g * nominalTime * 0.5f));
                const float boost = std::sqrt(-2.0f * g * (doublePower - power));
                if (vy > 0) {
                    m_vel[1] = std::sqrt(-2.0f * g * (doublePower - height));
                } else {
                    const float laterRoot = (-boost - std::sqrt(boost * boost - 2.0f * g * power)) / g;
                    const float flight = laterRoot - nominal / g - nominalTime;
                    if (flight > 1e-5f) m_vel[1] = -height / flight - 0.5f * g * flight;
                }
            }
            play("Jump_Double", false, 0.25f);
            m_doubleJumped = true;
            m_airJump = true;
            m_airTime = 0;
            m_hoverOut = m_hoverFalling = false;
        }
    }
    // (the original moves by this frame's speed, then gravity changes it: the first frame of a jump rises 9.25 / 60)
    float vyThisFrame = m_vel[1];
    if (!m_grounded) {
        if (m_hovering && m_hoverFalling) {
            g *= t.Float("Entity.Character.Move.Air.Hover.GravityScalar", 0.3f);
            const float friction = t.Float("Entity.Character.Move.Air.Hover.AirFrictionY", 0.185f);
            const float retain = 1.0f - friction;
            // FUN_00269860 / FUN_004a8458 apply gravity before damping.
            // Subdivide one 60 Hz update if rendering faster than the game.
            if (dt >= 1.0f / 60.0f || friction == 0) {
                m_vel[1] = (m_vel[1] + g * dt) * std::pow(retain, dt * 60.0f);
            } else {
                const float terminal = g * retain / (60.0f * friction);
                m_vel[1] = std::lerp(terminal, m_vel[1], std::pow(retain, dt * 60.0f));
            }
            vyThisFrame = m_vel[1];
        } else if (m_glideTime >= 0 && m_glideFalling) {
            g *= t.Float("Entity.Character.Move.Air.Glide.GravityScalar", 0.53f);
            const float friction = t.Float("Entity.Character.Move.Air.Glide.AirFrictionY", 0.04f);
            m_vel[1] = (m_vel[1] + g * dt) * std::pow(1.0f - friction, dt * 60.0f);
            // The original's glide advances by the damped velocity from this update.
            vyThisFrame = m_vel[1];
        } else {
            m_vel[1] += g * dt;
        }
        m_airTime += dt;
        if (m_vel[1] <= 0) m_fallTime += dt;
        m_fallSpeed = std::max(m_fallSpeed, -m_vel[1]);
    }

    bphys::Vec3 pos = v3(m_pos);
    // plus the push of a Roller's drum (AddPush), this move only
    bphys::Vec3 horiz{(m_vel[0] + m_push[0]) * dt, 0, (m_vel[2] + m_push[2]) * dt};
    m_push[0] = m_push[1] = m_push[2] = 0;
    // FUN_0026e6c0 adds the SuperSpring bit to the contact sent to an Item.
    const auto springImpact = [&](bphys::BodyId body, const bphys::Vec3& normal) {
        if (std::find(m_touched.begin(), m_touched.end(), body) == m_touched.end()) m_touched.push_back(body);
        if (!m_superSpringFlight) return;
        const bphys::Vec3 velocity{m_vel[0], vyThisFrame, m_vel[2]};
        m_springImpacts.emplace_back(body, std::max(0.0f, -dot(velocity, normal)));
    };
    if (control && !m_grounded && m_mode != Mode::Action &&
        tryGrabEdge(pos, {horiz.x, vyThisFrame * dt, horiz.z}, vyThisFrame))
        return;
    const float keepDistance = t.Float("EntityComp.Physics.KeepDistance", 0.02f);
    for (int i = 0; i < 3 && len2(horiz) > 1e-10f; ++i) {
        bphys::CastHit hit;
        const bphys::Vec3 lifted = pos + bphys::Vec3{0, kStep, 0};
        // A contact already within KeepDistance constrains movement into its normal.
        // The slide along that plane must still be tested against other contacts.
        if (!sweepProxy(lifted, horiz, hit, keepDistance, true)) {
            pos = pos + horiz;
            break;
        }
        springImpact(hit.body, hit.normal);
        const float f = std::max(0.0f, hit.fraction - 0.01f);
        pos = pos + horiz * f;
        // slide along the wall (its normal flattened)
        bphys::Vec3 n{hit.normal.x, 0, hit.normal.z};
        if (len2(n) < 1e-6f) break;
        n = normalized(n);
        horiz = horiz * (1 - f);
        horiz = horiz - n * dot(horiz, n);
        // (in the air the speed into the wall is lost, as the original's: it slides along it)
        if (!m_grounded) {
            const float into = m_vel[0] * n.x + m_vel[2] * n.z;
            if (into < 0) m_vel[0] -= n.x * into, m_vel[2] -= n.z * into;
        }
    }
    // vertical: the ground under the character (a ray from the step height: lands when falling onto it, follows it
    // down a step while grounded), or a ceiling when rising
    const float vy = vyThisFrame * dt;
    auto ground = [&](float below, float* height) {
        bphys::RayHit hit;
        const bphys::Vec3 from = pos + bphys::Vec3{0, kStep, 0}, to = pos - bphys::Vec3{0, below, 0};
        auto solid = [](const bphys::Body& b) { return !b.trigger; };
        if (!m_phys->castRay(from, to, hit, queryFilter(), proxyBody(), kNoCharacterBodies, +solid) || hit.normal.y < 0.6f) return false;
        springImpact(hit.body, hit.normal);
        m_groundBody = hit.body;
        *height = from.y + (to.y - from.y) * hit.fraction;
        return true;
    };
    float h = 0;
    if (vy <= 0 && ground(m_grounded ? kStep + 0.05f : -vy + 0.02f, &h)) {
        pos.y = h;
        if (!m_grounded) {
            // (landing: the ground speed carries on along the air velocity and stops at the ground's deceleration)
            m_speed = std::hypot(m_vel[0], m_vel[2]);
            if (m_speed > 0.05f) m_yaw = std::atan2(m_vel[0], m_vel[2]);
            // the land state: hard after the Fall_Long substate (FUN_00149b08 -> state 2 substate 1)
            m_land = 1;
            m_landHard = fallLong();
            m_launched = false, m_orientPitch = 0;
        }
        m_fallTime = m_fallSpeed = 0;
        m_grounded = true;
        m_doubleJumped = m_hovering = m_hoverFalling = m_hoverOut = false;
        m_climbJump = m_airJump = false;
        m_airTime = 0;
        m_vel[1] = 0;
    } else {
        if (vy > 0) {
            bphys::CastHit up;
            // (a ceiling: a surface facing down; the wall Sly slides up along does not stop the rise)
            const bool contact = sweepProxy(pos, {0, vy, 0}, up);
            if (contact) springImpact(up.body, up.normal);
            if (contact && up.normal.y < -0.3f) {
                pos.y += vy * std::max(0.0f, up.fraction - 0.01f);
                m_vel[1] = 0;
            } else {
                pos.y += vy;
            }
        } else {
            pos.y += vy;
        }
        if (m_grounded) m_airTime = 0, m_fallTime = m_fallSpeed = 0;
        m_grounded = false;
        m_land = 0;
    }
    m_pos[0] = pos.x, m_pos[1] = pos.y, m_pos[2] = pos.z;
    if (m_mode != Mode::Action) m_mode = m_grounded ? Mode::Ground : Mode::Air;
}

// ---------------------------------------------------------------- climbing
// FUN_0012a840 searches separate ballistic paths for feet and hands.
bool Player::tryAttach(const PlayerInput& in) {
    if (!m_climbs || m_disabled.count("Attach")) return false;
    const Tuning& t = *m_tuning;
    const bool canSidle = HasAbility("ClimbSidle");
    if (m_grounded && canSidle) {
        const auto center = v3(m_pos) + rotate(bphys::axisAngle({0, 1, 0}, m_yaw), v3(m_proxyOffset.data()));
        const float radius = t.Float("Entity.Character.Attach.SidleRadiusMax", 1.75f);
        float s = 0;
        const int path = m_climbs->Nearest({center.x, center.y, center.z}, ClimbMask(ClimbType::Sidle), radius, radius, radius, &s);
        if (path >= 0 && (path != m_lastClimb || m_detachCool <= 0) &&
            len2(v3(m_climbs->Path(path).Pos(s).data()) - center) <= radius * radius) {
            startClimb(path, s);
            return true;
        }
        if (!m_attachQueue) return false;    // AutoSidle only requests a ledge.
    }
    if (m_grounded) {
        float at = 0;
        const int pole = m_climbs->Nearest({m_pos[0], m_pos[1], m_pos[2]}, ClimbMask(ClimbType::Pole), 2, 1.5f, 3, &at);
        if (!HasAbility("ClimbPole") || pole < 0 || (pole == m_lastClimb && m_detachCool > 0)) return false;
        startClimb(pole, at);
        return true;
    }

    const auto types = [&](std::initializer_list<std::pair<ClimbType, const char*>> entries) {
        unsigned mask = 0;
        for (const auto& [type, ability] : entries)
            if (HasAbility(ability)) mask |= ClimbMask(type);
        return mask;
    };
    const unsigned feet = types({{ClimbType::Point, "ClimbPoint"}, {ClimbType::Rail, "ClimbRail"},
                                 {ClimbType::Sidle, "ClimbSidle"}, {ClimbType::Grind, "ClimbGrind"},
                                 {ClimbType::Track, "ClimbGrind"}});
    const unsigned hands = types({{ClimbType::Pole, "ClimbPole"}, {ClimbType::Zipline, "ClimbZipline"},
                                  {ClimbType::Swing, "ClimbSwing"}, {ClimbType::Spring, "ClimbSpring"}});
    const auto tuningVector = [&](const char* name, const V3& fallback) { return t.Has(name) ? t.Vec3(name) : fallback; };
    struct Projection {
        unsigned types;
        float height;
        V3 near, far;
    };
    const Projection groups[]{
        {feet, 0, tuningVector("Entity.Character.Attach.ProjectRadiusMinFeet", {1.5f, 0.95f, 1.5f}),
                  tuningVector("Entity.Character.Attach.ProjectRadiusMaxFeet", {3.5f, 1.75f, 3.5f})},
        {hands, 2 * m_proxySize[1], tuningVector("Entity.Character.Attach.ProjectRadiusMinHands", {2, 0.45f, 2}),
                                   tuningVector("Entity.Character.Attach.ProjectRadiusMaxHands", {2.5f, 1.75f, 2.5f})},
    };
    float dx, dz, mag;
    stickDir(in, &dx, &dz, &mag);
    const float stick = mag * t.Float("Entity.Character.Attach.ProjectStickVelXZ", 2.0f);
    bphys::Vec3 v = v3(m_vel) + bphys::Vec3{dx, 0, dz} * stick;
    const float horizontal = std::hypot(v.x, v.z);
    const float max = t.Float("Entity.Character.Move.Air.SpeedMaxDefault", 7.5f);
    if (horizontal > max) {
        v.x *= max / horizontal;
        v.z *= max / horizontal;
    }
    const float t0 = t.Float("Entity.Character.Attach.ProjectTimeMin", 0.1f);
    const float t1 = t.Float("Entity.Character.Attach.ProjectTimeMax", 0.85f);
    const int steps = std::max(1, int(t.Float("Entity.Character.Attach.ProjectNSteps", 9)));
    const float step = (t1 - t0) / float(std::max(1, steps - 1));
    const float g = t.Float("Havok.Default.Gravity", -9.8f) * t.Float("EntityComp.Physics.GravityScalar", 2.25f) *
                    t.Float("Entity.Character.Attach.GravityScalar", 0.8f);
    const float penalty = t.Float("Entity.Character.Attach.ProjectDistFactor", 1.1f);
    const float regrab = t.Float("Entity.Character.Attach.ProjectRegrabFactor", 2.5f);
    int best = -1;
    float bestS = 0, bestTime = 0, bestScore = 1e30f;
    for (const Projection& group : groups) {
        if (!group.types) continue;
        V3 p{m_pos[0] + v.x * t0, m_pos[1] + group.height + v.y * t0 + 0.5f * g * t0 * t0,
             m_pos[2] + v.z * t0};
        float vy = v.y + g * t0;
        for (int i = 0; i < steps; ++i) {
            const float f = float(i) / float(std::max(1, steps - 1));
            const V3 radius{std::lerp(group.near[0], group.far[0], f * f),
                            std::lerp(group.near[1], group.far[1], f * f),
                            std::lerp(group.near[2], group.far[2], f * f)};
            const float bound = *std::max_element(radius.begin(), radius.end());
            float at = 0;
            const int target = m_climbs->Nearest(p, group.types, bound, bound, bound, &at);
            if (target >= 0) {
                const auto delta = v3(m_climbs->Path(target).Pos(at).data()) - v3(p.data());
                const float distance2 = len2(delta);
                const float scaled2 = bphys::len2({delta.x * radius[0], delta.y * radius[1], delta.z * radius[2]});
                float score = std::sqrt(distance2) + penalty * f;
                if (target == m_lastClimb && m_detachCool > 0) score *= regrab;
                if (distance2 * distance2 <= scaled2 && score < bestScore) {
                    best = target;
                    bestS = at;
                    bestTime = t0 + step * float(i);
                    bestScore = score;
                }
            }
            // The original integrates its later samples using the current velocity.
            p[0] += v.x * step;
            p[1] += vy * step;
            p[2] += v.z * step;
            vy += g * step;
        }
    }
    if (best < 0) return false;
    startClimb(best, bestS, bestTime);
    return true;
}

void Player::startClimb(int path, float s, float projectionTime, bool chargedJump) {
    const ClimbPath& c = m_climbs->Path(path);
    m_climb = path;
    m_climbS = s;
    m_climbLength = c.Length();
    m_climbSpeed = 0;
    m_mode = Mode::Approach;
    m_approachStage = ApproachStage::Setup;
    m_approachT = 0;
    m_approachYaw = m_yaw;
    m_approachRotation = bphys::axisAngle({0, 1, 0}, m_yaw);
    m_poleRotation = m_approachRotation;
    m_sidleFromGround = c.type == ClimbType::Sidle && m_grounded;
    m_approachTime = projectionTime;
    if (!chargedJump) {
        // FUN_00132ac0 uses the chosen projection time, with a minimum per type.
        const std::string key = std::string("Entity.Character.Attach.ApproachTimeMin.") + ClimbTypeName(c.type);
        m_approachTime = std::max(projectionTime, m_tuning->Float(key.c_str(), 0.5f));
    }
    std::copy(m_pos, m_pos + 3, m_approachFrom);
    if (c.type == ClimbType::Pole) {
        float grip = s;
        if (m_grounded) {
            const auto up = poleUp(c, s, m_proxySize[1]);
            const float height = m_tuning->Vec3("Entity.Character.Move.Climb.Pole.Offset")[1];
            const auto hand = v3(c.Pos(s).data()) + up * height;
            float distance;
            grip = c.Closest({hand.x, hand.y, hand.z}, &distance);
        }
        const float end = std::min(m_proxySize[1], c.Length() * 0.5f);
        m_climbS = std::clamp(grip, end, c.Length() - end);
    }
    if (c.type == ClimbType::Zipline) {
        const V3 tangent = c.Tangent(s);
        m_climbSpeed = m_vel[0] * tangent[0] + m_vel[2] * tangent[2];
        m_ziplineRoll = 0;
        const float transverse = tangent[0] * m_vel[2] - tangent[2] * m_vel[0];
        const float span = m_tuning->Vec3("Entity.Character.Move.Climb.Zipline.Offset")[1];
        m_ziplineAngular = -ziplineSwingFactors(*m_tuning)[0] * transverse / (2 * kPi * std::max(0.001f, span));
    }
    if (c.type == ClimbType::Grind || c.type == ClimbType::Track) {
        const auto tangent = v3(c.Tangent(m_climbS).data());
        m_climbSpeed = m_vel[0] * tangent.x + m_vel[2] * tangent.z;
    }
    if (c.type == ClimbType::Spring) {
        // FUN_00132ac0 keeps the spring's first knot as its attach point.
        m_climbS = 0;
        m_springCharge = m_springTurn = 0;
        m_superSpringCharging = false;
    } else if (c.type == ClimbType::Swing) {
        const bphys::Vec3 pivot = v3(c.Pos(0).data());
        m_swingRadial = normalized(v3(m_pos) - pivot);
        m_swingVelocity = v3(m_vel) - m_swingRadial * dot(v3(m_vel), m_swingRadial);
        const float length = len(m_swingVelocity);
        if (length > 1e-5f) m_swingVelocity *= len(v3(m_vel)) / length;
        const bphys::Vec3 f{c.forward[0], 0, c.forward[2]};
        m_swingAxis = len2(f) > 1e-8f ? normalized(f) : bphys::Vec3{std::sin(m_yaw), 0, std::cos(m_yaw)};
        if (dot(m_swingAxis, {std::sin(m_yaw), 0, std::cos(m_yaw)}) < 0) m_swingAxis = -m_swingAxis;
        m_swingPhase = 0;
    }
    m_attachQueue = 0;
    m_used = "Attach";
    m_grounded = false;
    for (float& v : m_vel) v = 0;
    if (m_sidleFromGround) {
        m_approachTime = m_tuning->Float("Entity.Character.Attach.SidleInterpTimeMax", 0.35f);
        play("Attach_Sidle_Start", false, 0.25f);
    } else if (chargedJump) {
        play("Super_Spire_Launch", false, 0.0f);
    } else if (!play(std::string("Attach_") + ClimbTypeName(c.type) + "_ApproachStart", false, 0.25f)) {
        play(m_prefix + "_Attach_General_ApproachAir_Start", false, 0.25f);
    }
}

// leaves the climb path: power up, the direction's horizontal speed
void Player::detach(float power, const float dir[3]) {
    m_lastClimb = m_climb;
    m_climbJump = false;
    m_detachCool = 0.35f;
    m_climb = -1;
    m_mode = Mode::Air;
    m_grounded = false;
    m_doubleJumped = false;
    m_airTime = 0;
    m_vel[0] = dir[0], m_vel[1] = power, m_vel[2] = dir[2];
    if (std::hypot(dir[0], dir[2]) > 0.1f) m_yaw = std::atan2(dir[0], dir[2]);
}

RopeRider Player::RopeAttachment() const {
    if (m_mode != Mode::Climb || m_climb < 0 || m_climbLength <= 0) return {};
    return {m_climb, m_climbS / m_climbLength};
}

void Player::climb(float dt, const PlayerInput& in) {
    const Tuning& t = *m_tuning;
    const ClimbPath& c = m_climbs->Path(m_climb);
    const float length = c.Length();
    if (m_climbLength > 0 && m_climbLength != length) m_climbS *= length / m_climbLength;
    m_climbLength = length;
    float dx, dz, mag;
    stickDir(in, &dx, &dz, &mag);
    if (mag < t.Float("Entity.Character.Move.Climb.JoyMin", 0.25f)) mag = 0;
    const std::string type = ClimbTypeName(c.type);
    const float jumpPower = t.Float(("Entity.Character.Move.Climb.JumpPowerMax." + type).c_str(),
                                    c.type == ClimbType::Spring ? 18.5f : 9.25f);
    const float airMax = t.Float("Entity.Character.Move.Air.SpeedMaxDefault", 7.5f);
    const bool isRailRide = c.type == ClimbType::Grind || c.type == ClimbType::Track;
    bool poleLanding = false, railRideLanding = false;
    if (!c.IsEnabled() && (m_mode == Mode::Approach || c.type == ClimbType::Spring || isRailRide)) {
        const float stopped[3]{};
        detach(0, stopped);
        return;
    }
    if (m_mode == Mode::Approach) {
        const auto anchor = v3(c.Pos(m_climbS).data());
        auto from = v3(m_approachFrom);
        if (m_sidleFromGround) {
            // FUN_00140c18 moves the ground proxy to the spline pose.
            m_approachT += dt;
            const float elapsed = std::min(m_approachT / std::max(0.001f, m_approachTime), 1.0f);
            const float blend = 0.5f - 0.5f * std::cos(kPi * elapsed);
            const auto pos = from + (anchor - from) * blend;
            m_pos[0] = pos.x, m_pos[1] = pos.y, m_pos[2] = pos.z;
            m_yaw = wrapPi(m_approachYaw + wrapPi(sidleFrame(*m_climbs, c, m_climbS, 0).Yaw() - m_approachYaw) * blend);
            if (elapsed >= 1.0f) m_mode = Mode::Climb;
            return;
        }

        // FUN_0014aec8 plans the arc once and adds the spline's displacement
        // during flight. Snap has its own clock before the climb state starts.
        const auto poleAxis = [&] {
            auto axis = v3(c.Tangent(m_climbS).data());
            return axis.y < 0 ? -axis : axis;
        };
        const bool setup = m_approachStage == ApproachStage::Setup;
        const bool oriented = c.type == ClimbType::Pole || c.type == ClimbType::Spring;
        if (setup) {
            m_approachTargetYaw = m_approachYaw;
            if (c.type == ClimbType::Pole) {
                const auto axis = poleAxis();
                const auto delta = anchor - from;
                const auto normal = delta - axis * dot(delta, axis);
                const float facing = poleFacing(c, m_climbS, m_proxySize[1]);
                const float maxAngle = t.Float("Entity.Character.Attach.PoleAngleMax", 75.0f) * kPi / 180.0f;
                const float radial = len2(normal) > 1e-6f ? std::atan2(normal.x, normal.z) : m_approachYaw;
                m_approachTargetYaw = wrapPi(facing + std::clamp(wrapPi(radial - facing), -maxAngle, maxAngle));
                m_approachTargetRotation = poleRotation(axis, m_approachTargetYaw);
            } else if (c.type == ClimbType::Rail || c.type == ClimbType::Zipline || isRailRide) {
                const auto along = c.Tangent(m_climbS);
                m_approachTargetYaw = std::atan2(along[0], along[2]);
                if ((c.type == ClimbType::Rail || (c.type == ClimbType::Grind && !c.grindForwardOnly)) &&
                    std::cos(m_approachTargetYaw - m_approachYaw) < 0)
                    m_approachTargetYaw = wrapPi(m_approachTargetYaw + kPi);
            } else if (c.type == ClimbType::Sidle) {
                m_approachTargetYaw = sidleFrame(*m_climbs, c, m_climbS, 0).Yaw();
            } else if (c.type == ClimbType::Spring) {
                m_approachTargetRotation = springRotation(c);
            }
        }

        auto destination = anchor;
        bphys::Vec3 proxyOffset;
        if (oriented) {
            // FUN_0014aec8 uses the capsule centre and the target attachment frame.
            proxyOffset = v3(m_proxyOffset.data()) + bphys::Vec3{0, m_proxySize[1], 0};
            from += rotate(bphys::axisAngle({0, 1, 0}, m_approachYaw), proxyOffset);
            auto offset = t.Vec3(c.type == ClimbType::Pole ? "Entity.Character.Move.Climb.Pole.Offset"
                                                         : "Entity.Character.Move.Climb.Spring.Offset");
            if (c.type == ClimbType::Pole) {
                offset[1] -= m_proxySize[1];
                offset[2] += t.Float("Entity.Character.Attach.PoleOffset", 1.3f);
                destination = polePose(anchor, poleAxis(), m_approachTargetYaw, offset) +
                              rotate(m_approachTargetRotation, proxyOffset);
            } else {
                destination = anchor + rotate(m_approachTargetRotation, proxyOffset - v3(offset.data()));
            }
        } else if (c.type == ClimbType::Zipline) {
            destination -= ziplineOffset(m_approachTargetYaw, 0, t.Vec3("Entity.Character.Move.Climb.Zipline.Offset"));
        } else if (c.type == ClimbType::Swing) {
            const V3 offset = t.Vec3("Entity.Character.Move.Climb.HookSwing.Offset");
            destination = v3(c.Pos(0).data()) + m_swingRadial * offset[1] - m_swingAxis * offset[2];
        }

        if (setup) {
            m_approachSplinePoint = anchor;
            m_approachDestination = destination;
            m_approachStage = ApproachStage::Flight;
        }
        const float rotation = t.Float("Entity.Character.Attach.ApproachRotInterp", 0.11f);
        const float turn = 1.0f - std::pow(1.0f - rotation, dt * 60.0f);
        const auto previousOffset = rotate(m_approachRotation, proxyOffset);
        if (oriented) {
            if (!setup)
                m_approachRotation = blendApproachRotation(m_approachRotation, m_approachTargetRotation, turn);
            const auto forward = rotate(m_approachRotation, {0, 0, 1});
            m_yaw = std::atan2(forward.x, forward.z);
        } else {
            m_yaw = wrapPi(m_yaw + wrapPi(m_approachTargetYaw - m_yaw) * turn);
        }
        const auto currentOffset = rotate(m_approachRotation, proxyOffset);
        const float gravity = t.Float("Havok.Default.Gravity", -9.8f) * t.Float("EntityComp.Physics.GravityScalar", 2.25f);
        if (m_approachStage == ApproachStage::Flight) {
            const float remaining = m_approachTime - m_approachT;
            if (remaining > t.Float("Entity.Character.Attach.ApproachSnapTimeMin", 0.05f)) {
                const auto travel = (m_approachDestination - from) * (m_approachT / m_approachTime);
                auto pos = from + travel + (anchor - m_approachSplinePoint);
                pos.y -= 0.5f * gravity * m_approachT * remaining;
                pos -= currentOffset;
                m_pos[0] = pos.x, m_pos[1] = pos.y, m_pos[2] = pos.z;
                m_approachT += dt;
                return;
            }
            m_approachStage = ApproachStage::Snap;
            m_approachT = 0;
        }

        auto center = v3(m_pos) + previousOffset;
        const float rate = t.Float("Entity.Character.Attach.ApproachSnapInterp", 0.35f);
        center += (destination - center) * (1.0f - std::pow(1.0f - rate, dt * 60.0f));
        auto pos = center - currentOffset;
        if (len(destination - center) <= t.Float("Entity.Character.Attach.ApproachSnapDistMax", 0.125f) ||
            m_approachT >= t.Float("Entity.Character.Attach.ApproachSnapTimeMax", 0.1f)) {
            poleLanding = c.type == ClimbType::Pole;
            railRideLanding = isRailRide;
            if (poleLanding) {
                // FUN_00153a28 initializes the grip from the current proxy
                // after the snap blend, then writes the first pole pose.
                const auto forward = rotate(m_approachRotation, {0, 0, 1});
                m_poleTime = 0;
                m_poleLandOffset = dot(anchor - center, forward) -
                                   t.Vec3("Entity.Character.Move.Climb.Pole.Offset")[2];
            }
            if (c.colPartName && (c.type == ClimbType::Point || c.type == ClimbType::Pole)) {
                auto velocity = (m_approachDestination - from) / m_approachTime;
                velocity.y -= 0.5f * gravity * m_approachTime;
                loadClimbPart(c, anchor, velocity);
            }
            if (!poleLanding) pos = destination - rotate(m_approachTargetRotation, proxyOffset);
            if (c.type == ClimbType::Rail) {
                // FUN_00150710 keeps the attached proxy a half-depth inside either rail end.
                // ClimbPath stores distance along the rail in metres.
                const float end = std::min(m_proxySize[2], length * 0.5f);
                m_climbS = std::clamp(m_climbS, end, length - end);
                pos = v3(c.Pos(m_climbS).data());
            }
            m_mode = Mode::Climb;
            m_used = "Attach";
            if (c.type == ClimbType::Sidle) play("Attach_Sidle_Start", false, 0.25f);
            else if (c.type != ClimbType::Swing)
                play(std::string("Attach_") + (c.type == ClimbType::Track ? "Grind" : type) + "_Land",
                     false, t.Float("Entity.Character.Move.Climb.LandBlendTime", 0.05f));
        }
        m_approachT += dt;
        m_pos[0] = pos.x, m_pos[1] = pos.y, m_pos[2] = pos.z;
        if (!poleLanding && !railRideLanding) return;
    }
    if (c.type == ClimbType::Grind) {
        grind(c, dt, in, railRideLanding);
        return;
    }
    if (c.type == ClimbType::Track) {
        rideTrack(c, dt, in, railRideLanding);
        return;
    }
    if (c.type == ClimbType::Swing) {
        swing(c, dt, in);
        return;
    }
    // FUN_00151ca0 keeps the point in its focus state while action 13 (R2) is held.
    if (c.type == ClimbType::Point && HasAbility("SuperPoint") && in.r2Held && !m_disabled.count("Jump")) {
        setSuperCharging(true);
        m_superTarget = superTarget();
        if (!in.jump) {
            const world::Entity* e = m_world->Get(m_entity);
            if (m_clip != "Super_Spire_Charge_Loop" && (!e || !e->player.clip || e->player.done))
                play("Super_Spire_Charge_Loop", true, 0.25f);
            if (mag > 0) {
                const float rate = t.Vec3("Entity.Character.Move.Climb.Point.TurnParams")[0] * kPi / 180.0f;
                m_yaw = wrapPi(m_yaw + std::clamp(wrapPi(std::atan2(dx, dz) - m_yaw), -rate * dt, rate * dt));
            }
            return;
        }
        if (m_superTarget.path >= 0) {
            setSuperCharging(false);
            const ClimbPath& target = m_climbs->Path(m_superTarget.path);
            const V3 q = target.Pos(m_superTarget.along);
            if (std::getenv("SLY4_CLIMB_DEBUG"))
                std::fprintf(stderr, "super point: %s at %.3f m along (%.3f %.3f %.3f)\n",
                             target.name.c_str(), m_superTarget.along, q[0], q[1], q[2]);

            const float power = t.Float("Entity.Character.SuperSpire.PowerMaxDefault", 16.0f);
            const float minTime = t.Float("Entity.Character.SuperSpire.JumpTimeMin", 0.35f);
            const float maxTime = t.Float("Entity.Character.SuperSpire.JumpTimeMax", 0.55f);
            const float distance = std::hypot(q[0] - m_pos[0], q[2] - m_pos[2]);
            // The installed tuning sets the minimum above the maximum.
            const float duration = std::max(minTime, std::min(maxTime, distance / power));
            const int mode = int(t.Float("Entity.Character.SuperSpire.Mode", 0.0f));
            if ((mode & 4) == 0) {
                // FUN_0015e2d8 gives the selected curve parameter and flight time to FUN_0014aec8.
                startClimb(m_superTarget.path, m_superTarget.along, duration, true);
                m_superTarget = {};
            } else {
                const float g = t.Float("Havok.Default.Gravity", -9.8f) * t.Float("EntityComp.Physics.GravityScalar", 2.25f);
                const float dir[3]{(q[0] - m_pos[0]) / duration, 0, (q[2] - m_pos[2]) / duration};
                detach((q[1] - m_pos[1] - 0.5f * g * duration * duration) / duration, dir);
                m_doubleJumped = true;
                m_arcTime = duration;
                play("Super_Spire_Launch", false, 0.0f);
            }
            m_used = "SuperSpire";
            return;
        }
    }
    setSuperCharging(false);
    m_superTarget = {};
    if (c.type == ClimbType::Spring) {
        const auto forward = rotate(springRotation(c), {0, 0, 1});
        const float yaw = std::atan2(forward.x, forward.z);
        // FUN_0015a898 selects the charged substate and sets full charge while R2 is held.
        const bool super = HasAbility("SuperSpring") && in.r2Held;
        constexpr float superBlend = 0.25f;  // 0x15a88c and 0x15e2d4
        if (super && !m_superSpringCharging) play("Attach_Super_Spring_Start", false, superBlend);
        if (super && m_clip == "Attach_Super_Spring_Start") {
            const auto* entity = m_world->Get(m_entity);
            if (entity && entity->player.done) play("Attach_Super_Spring_Idle", true, superBlend);
        }
        m_superSpringCharging = super;
        // Ordinary SpringJump turns around the spline's up axis and scales the launch by stick deflection.
        float turn = 0, charge = 0;
        if (!super && HasAbility("SpringJump") && mag > 0) {
            const float limit = t.Float("Entity.Character.Move.Climb.Spring.AngleMax", 0) * kPi / 180.0f;
            const float requested = wrapPi(std::atan2(dx, dz) - yaw);
            turn = std::clamp(requested, -limit, limit);
            const float excess = std::max(0.0f, std::fabs(requested) - limit - kPi / 4);
            const float weight = limit > 0 ? 1 - std::min(1.0f, excess / limit) : float(excess == 0);
            turn *= weight;
            charge = mag * weight;
        }
        const float rate = t.Float("Entity.Character.Move.Climb.Spring.Interp", 0.1f);
        const float blend = 1 - std::pow(1 - rate, dt * 60);
        m_springTurn = super ? 0.0f : std::lerp(m_springTurn, turn, blend);
        m_springCharge = std::lerp(m_springCharge, charge, blend);
        const auto rotation = springRotation(c, m_springTurn);
        const auto facing = rotate(rotation, {0, 0, 1});
        m_yaw = std::atan2(facing.x, facing.z);
        if (in.jump && HasAbility("Jump") && (super || HasAbility("SpringJump")) && !c.lockExit) {
            // FUN_0015e2d8 turns a tagged height into ballistic speed before applying the spring charge.
            const float gravity = t.Float("Havok.Default.Gravity", -9.8f) *
                                  t.Float("EntityComp.Physics.GravityScalar", 2.25f);
            const float height = super ? c.superSpringHeight : c.jumpHeight;
            const float speed = height >= 0 ? std::sqrt(-2 * gravity * height) : jumpPower;
            const float min = t.Float("Entity.Character.Move.Climb.JumpChargeMin", 0.5f);
            const auto velocity = springUp(c) * (speed * std::lerp(min, 1.0f, super ? 1.0f : m_springCharge));
            const float direction[]{velocity.x, 0, velocity.z};
            const auto offset = rotate(rotation, v3(m_proxyOffset.data()));
            m_pos[0] -= offset.x;
            m_pos[1] -= offset.y;
            m_pos[2] -= offset.z;
            const float springFacing = m_yaw;
            detach(velocity.y, direction);
            m_yaw = springFacing;
            m_used = "Jump";
            m_superSpringFlight = super;
            m_climbJump = play(super ? "Attach_Super_Spring_Jump" : "Attach_Spring_Jump", false, super ? superBlend : 0.05f);
            return;
        }
        const auto pos = v3(c.Pos(m_climbS).data()) -
                         rotate(rotation, v3(t.Vec3("Entity.Character.Move.Climb.Spring.Offset").data()));
        m_pos[0] = pos.x;
        m_pos[1] = pos.y;
        m_pos[2] = pos.z;
        return;
    }
    // jump off: the type's JumpPowerMax and the stick's direction
    if (!poleLanding && in.jump && !m_disabled.count("Jump") && c.type != ClimbType::Zipline) {
        float dir[3]{dx * airMax * mag, 0, dz * airMax * mag};
        if (mag == 0 && c.type == ClimbType::Rail) {
            const V3 tangent = c.Tangent(m_climbS);
            dir[0] = tangent[0] * m_climbSpeed;
            dir[2] = tangent[2] * m_climbSpeed;
        }
        // The air physics proxy resumes its authored offset after the spline pose.
        const float sy = std::sin(m_yaw), cy = std::cos(m_yaw);
        m_pos[0] -= cy * m_proxyOffset[0] + sy * m_proxyOffset[2];
        m_pos[1] -= m_proxyOffset[1];
        m_pos[2] -= cy * m_proxyOffset[2] - sy * m_proxyOffset[0];
        detach(jumpPower, dir);
        m_used = "Jump";
        m_climbJump = play("Attach_" + type + "_Jump", false, 0.05f);
        return;
    }
    switch (c.type) {
        case ClimbType::Point: {
            const V3 q = c.Pos(0);
            std::copy(q.begin(), q.end(), m_pos);
            // (the stick turns Sly on the point: Climb.Point.TurnParams 632 deg/s)
            if (mag > 0) {
                const float rate = t.Vec3("Entity.Character.Move.Climb.Point.TurnParams")[0] * kPi / 180.0f;
                m_yaw = wrapPi(m_yaw + std::clamp(wrapPi(std::atan2(dx, dz) - m_yaw), -rate * dt, rate * dt));
            }
            break;
        }
        case ClimbType::Pole: {
            // FUN_00153a28 compares the stick to the spline tangent in
            // camera space, with a full-speed cone and an outer falloff.
            const auto up = poleUp(c, m_climbS, m_proxySize[1]);
            float view[16];
            m_cam.Matrix(view);
            const float x = dot(up, v3(view)), y = dot(up, v3(view + 4));
            const float projection = std::hypot(x, y);
            const float dotStick = mag > 0 && projection > 1e-5f ?
                (x * in.moveX + y * in.moveY) / (mag * projection) : 0.0f;
            const float angle = std::acos(std::clamp(std::fabs(dotStick), 0.0f, 1.0f)) * 180.0f / kPi;
            constexpr const char* angleKey = "Entity.Character.Move.Climb.Pole.InputAngleLimit";
            const V3 angles = t.Has(angleKey) ? t.Vec3(angleKey) : V3{50.0f, 80.0f, 0};
            const float weight = 1.0f - std::clamp((angle - angles[0]) / std::max(angles[1] - angles[0], 1e-3f), 0.0f, 1.0f);
            const float limit = t.Float("Entity.Character.Move.Climb.Pole.SpeedMax", 2.5f);
            const float joyMin = t.Float("Entity.Character.Move.Climb.JoyMin", 0.25f);
            const float input = std::max(0.0f, (mag * weight - joyMin) / std::max(1.0f - joyMin, 1e-3f));
            const float target = std::copysign(input * limit, dotStick);
            const float step = t.Float("Entity.Character.Move.Climb.Pole.Accel", 10.0f) * dt;
            // FUN_00153a28's land substate (0): no climbing; it ends when the Land clip has played or, from
            // 0x0103b528 (0.35 s, read from the running original) on, when the stick asks for the pole (the weighted
            // magnitude reaches JoyMin)
            constexpr float kPoleLandTimeMin = 0.35f;
            if (poleLanding) m_poleLand = true;
            else if (m_poleLand) {
                const world::Entity* e = m_world->Get(m_entity);
                const bool clipDone = m_clip != "Attach_Pole_Land" || !e || !e->player.clip || e->player.done;
                if (clipDone || (m_poleTime >= kPoleLandTimeMin && mag * weight >= joyMin)) m_poleLand = false;
            }
            if (m_poleLand) m_climbSpeed = 0;
            else m_climbSpeed += std::clamp(target - m_climbSpeed, -step, step);
            const bool rising = c.pts.back()[1] >= c.pts.front()[1];
            const float end = std::min(m_proxySize[1], c.Length() * 0.5f);
            const float next = m_climbS + (rising ? m_climbSpeed : -m_climbSpeed) * dt;
            m_climbS = std::clamp(next, end, c.Length() - end);
            if (m_climbS != next) m_climbSpeed = 0;
            constexpr const char* rotKey = "Entity.Character.Move.Climb.Pole.RotParams";
            const V3 turn = t.Has(rotKey) ? t.Vec3(rotKey) : V3{0.4f, 0, 0.25f};
            bphys::Vec3 top;
            const auto axis = poleUp(c, m_climbS, m_proxySize[1], &top);
            // FUN_00153a28 turns the character in full 3D: the target frame has the span's axis as up and the
            // spline's x row (its world transform, which follows the animated part it is attached to) across it as
            // forward; the current frame is the character's rotation with its up replaced by the axis; the two are
            // slerped (FUN_0074c0c8) by the RotParams blend.
            if (poleLanding) m_poleRotation = m_approachRotation;
            const auto aim = poleFrame(axis, v3(c.right.data()), rotate(m_poleRotation, {0, 0, 1}));
            const auto current = poleFrame(axis, rotate(m_poleRotation, {0, 0, 1}), {0, 0, 1});
            m_poleRotation = slerpRotation(current, aim, motionBlend(m_poleTime, turn));
            const auto facing = rotate(m_poleRotation, {0, 0, 1});
            m_yaw = std::atan2(facing.x, facing.z);
            constexpr const char* landKey = "Entity.Character.Move.Climb.Pole.LandInterp";
            const V3 land = t.Has(landKey) ? t.Vec3(landKey) : V3{7.0f, 0, 0.35f};
            const float distance = std::fabs(m_poleLandOffset);
            // (the land offset eases to the pole only in the land substate: after it the grip keeps what is left)
            if (!poleLanding && m_poleLand)
                m_poleLandOffset = std::copysign(distance - motionBlend(dt, land, distance), m_poleLandOffset);
            m_poleTime += dt;
            auto offset = t.Vec3("Entity.Character.Move.Climb.Pole.Offset");
            offset[2] += m_poleLandOffset;
            // the pose: the upper span end less the rotated Pole.Offset (+ the land offset along z)
            const auto q = top - rotate(m_poleRotation, v3(offset.data()));
            m_pos[0] = q.x;
            m_pos[1] = q.y;
            m_pos[2] = q.z;
            break;
        }
        case ClimbType::Sidle:
            sidle(c, dt, dx, dz, mag);
            break;
        case ClimbType::Rail: {
            const V3 tg = c.Tangent(m_climbS);
            const float th = std::hypot(tg[0], tg[2]);
            const float along = th > 1e-3f ? (dx * tg[0] + dz * tg[2]) / th : 0.0f;
            float speed = 0;
            // FUN_00150710 uses squared stick magnitude inside the rail's 60-degree cone.
            if (std::fabs(along) >= 0.5f && mag > 0) {
                speed = in.sprint ? t.Float("Entity.Character.Move.Climb.Rail.SpeedMaxSprint", 8.0f) :
                    mag * mag * t.Float("Entity.Character.Move.Climb.Rail.SpeedMaxRun", 5.5f);
            }
            const float accel = t.Float("Entity.Character.Move.Climb.Rail.Accel", 50.0f);
            const float target = std::copysign(speed, along);
            const float acc = accel * dt;
            m_climbSpeed += std::clamp(target - m_climbSpeed, -acc, acc);
            m_climbS += m_climbSpeed * dt;
            // off an end: walks off (Air at the end, carrying on)
            if (m_climbS < 0 || m_climbS > c.Length()) {
                const float sgn = m_climbS < 0 ? -1.0f : 1.0f;
                m_climbS = std::clamp(m_climbS, 0.0f, c.Length());
                const V3 q = c.Pos(m_climbS);
                std::copy(q.begin(), q.end(), m_pos);
                const float dir[3]{tg[0] * sgn * std::max(2.0f, std::fabs(m_climbSpeed)), 0, tg[2] * sgn * std::max(2.0f, std::fabs(m_climbSpeed))};
                detach(0, dir);
                return;
            }
            const V3 q = c.Pos(m_climbS);
            std::copy(q.begin(), q.end(), m_pos);
            if (std::fabs(m_climbSpeed) > 0.1f && th > 1e-3f)
                m_yaw = std::atan2(tg[0] * m_climbSpeed, tg[2] * m_climbSpeed);
            break;
        }
        case ClimbType::Swing:
        case ClimbType::Crawl:
        case ClimbType::Spring:
        case ClimbType::Grind:
        case ClimbType::Track:
        case ClimbType::Count:
            break;
        case ClimbType::Zipline: {
            // FUN_00155c68 integrates signed speed in the spline frame.
            const V3 tg = c.Tangent(m_climbS);
            const float min = t.Float("Entity.Character.Move.Climb.Zipline.SpeedMin", 7.5f);
            const float max = t.Float("Entity.Character.Move.Climb.Zipline.SpeedMax", 15.0f);
            const float g = t.Float("Havok.Default.Gravity", -9.8f) *
                            t.Float("EntityComp.Physics.GravityScalar", 2.25f) *
                            t.Float("Entity.Character.Move.Climb.Zipline.Gravity", 1.0f);
            const int mode = int(t.Float("Entity.Character.Move.Climb.Zipline.Mode", 2));
            if (mode == 0) m_climbSpeed = m_climbSpeed < 0 ? -max : max;
            else {
                m_climbSpeed += g * tg[1] * dt;
                if (mode == 1) m_climbSpeed = m_climbSpeed < 0 ? std::min(-min, m_climbSpeed) : std::max(min, m_climbSpeed);
                m_climbSpeed = std::clamp(m_climbSpeed, -max, max);
            }
            m_climbS += m_climbSpeed * dt;
            const bool end = m_climbS < 0 || m_climbS > c.Length();
            m_climbS = std::clamp(m_climbS, 0.0f, c.Length());
            const V3 q = c.Pos(m_climbS);
            const V3 offset = t.Vec3("Entity.Character.Move.Climb.Zipline.Offset");
            // The same move state swings around the cable's facing axis.
            const V3 along = c.Tangent(m_climbS);
            const float yaw = std::atan2(along[0], along[2]);
            const V3 factor = ziplineSwingFactors(t);
            const float damping = t.Float("Entity.Character.Move.Climb.Zipline.SwingDamping", 0.0075f);
            m_ziplineAngular += factor[1] * g * std::sin(m_ziplineRoll) * dt / (2 * kPi * std::max(0.001f, offset[1]));
            m_ziplineAngular *= std::pow(1.0f - damping, dt * 60.0f);
            m_ziplineRoll += m_ziplineAngular * dt;
            m_ziplineAngular -= factor[2] * std::sin(yaw - m_yaw) * m_climbSpeed * std::cos(m_ziplineRoll) * dt;
            m_yaw = yaw;
            const auto pos = v3(q.data()) - ziplineOffset(m_yaw, m_ziplineRoll, offset);
            m_pos[0] = pos.x;
            m_pos[1] = pos.y;
            m_pos[2] = pos.z;
            if (end) {
                const float dir[3]{tg[0] * m_climbSpeed, 0, tg[2] * m_climbSpeed};
                // The endpoint submits its AutoJumpCharge to FUN_0015e2d8.
                const float charge = t.Float("Entity.Character.Move.Climb.Zipline.AutoJumpCharge", 0.25f);
                const float minCharge = t.Float("Entity.Character.Move.Climb.JumpChargeMin", 0.5f);
                detach(jumpPower * std::lerp(minCharge, 1.0f, charge), dir);
                m_climbJump = play("Attach_Zipline_Jump", false, 0.25f);
            }
            break;
        }
    }
}

void Player::sidle(const ClimbPath& path, float dt, float dx, float dz, float magnitude) {
    // FUN_0015bc18 attenuates stick magnitude through an angular band,
    // then maps the surviving range above JoyMin to the two stride rates.
    const auto& tuning = *m_tuning;
    const auto frame = sidleFrame(*m_climbs, path, m_climbS, m_proxySize[0]);
    const float alignment = dot(frame.tangent, {dx, 0, dz});
    const float angle = std::acos(std::min(1.0f, std::fabs(alignment))) * (180.0f / kPi);
    constexpr const char* angleKey = "Entity.Character.Move.Climb.Sidle.InputAngleLimit";
    const V3 limits = tuning.Has(angleKey) ? tuning.Vec3(angleKey) : V3{50, 80, 0};
    const float angularWeight = limits[1] > limits[0]
        ? 1.0f - std::clamp((angle - limits[0]) / (limits[1] - limits[0]), 0.0f, 1.0f)
        : float(angle <= limits[0]);
    const float input = magnitude * angularWeight;
    const float deadZone = tuning.Float("Entity.Character.Move.Climb.JoyMin", 0.25f);
    const float length = path.Length();
    const bool forward = alignment >= 0;
    world::Entity* entity = m_world->Get(m_entity);
    m_climbSpeed = 0;

    if (input > deadZone && deadZone < 1 && length > 0) {
        if (!path.closed && (forward ? m_climbS >= length : m_climbS <= 0)) {
            const auto end = path.Pos(m_climbS);
            std::copy(end.begin(), end.end(), m_pos);
            const float stopped[3]{};
            detach(0, stopped);
            return;
        }
        const float speed = (input - deadZone) / (1 - deadZone) *
                            tuning.Float("Entity.Character.Move.Climb.Sidle.SpeedMax", 1.0f);
        const bool walk = speed >= tuning.Float("Entity.Character.Move.Climb.Sidle.SpeedHiMin", 0.6f);
        const float nominal = walk ? tuning.Float("Entity.Character.Move.Climb.Sidle.AnimSpeedHi", 1.0f)
                                   : tuning.Float("Entity.Character.Move.Climb.Sidle.AnimSpeedLo", 0.5f);
        const bool left = forward == (dot(frame.right, frame.tangent) >= 0);
        const char* clip = walk ? (left ? "Attach_Sidle_Walk_L" : "Attach_Sidle_Walk_R")
                                : (left ? "Attach_Sidle_Sneak_L" : "Attach_Sidle_Sneak_R");
        if (nominal > 0 && play(clip, true, 0.25f, speed / nominal)) {
            entity->player.speed = speed / nominal;
            const float step = std::copysign(sidleMotion(entity->player, dt), alignment);
            const float next = m_climbS + step;
            m_climbS = path.closed ? next - std::floor(next / length) * length
                                   : std::clamp(next, 0.0f, length);
            m_climbSpeed = dt > 0 ? step / dt : 0;
        }
    } else if (m_clip != "Attach_Sidle_Start" || !entity->player.clip || entity->player.done) {
        play("Attach_Sidle_Idle", true, 0.25f);
    }
    const auto pose = sidleFrame(*m_climbs, path, m_climbS, m_proxySize[0]);
    m_pos[0] = pose.position.x, m_pos[1] = pose.position.y, m_pos[2] = pose.position.z;
    m_yaw = pose.Yaw();
}

void Player::grind(const ClimbPath& path, float dt, const PlayerInput& in, bool landing) {
    const Tuning& t = *m_tuning;
    const auto tangent = v3(path.Tangent(m_climbS).data());
    const float minimum = t.Float("Entity.Character.Move.Climb.Grind.SpeedMin", 7.5f);
    const float maximum = t.Float("Entity.Character.Move.Climb.Grind.SpeedMax", 15.0f);
    const int mode = int(t.Float("Entity.Character.Move.Climb.Grind.Mode", 1));
    if (landing) {
        // FUN_00157958 projects horizontal approach velocity onto the grind path.
        m_grindForward = {std::sin(m_yaw), 0, std::cos(m_yaw)};
        m_grindFacing = !path.grindForwardOnly && dot(m_grindForward, tangent) < 0 ? -1 : 1;
        if (path.grindForwardOnly) m_climbSpeed = std::max(0.0f, m_climbSpeed);
        const float speed = mode == 0 ? maximum : std::clamp(std::fabs(m_climbSpeed), minimum, maximum);
        m_climbSpeed = std::copysign(speed, m_climbSpeed);
    }
    if (!landing && in.jump && HasAbility("Jump") && !path.lockExit) {
        const float gravity = t.Float("Havok.Default.Gravity", -9.8f) *
                              t.Float("EntityComp.Physics.GravityScalar", 2.25f);
        const float power = path.jumpHeight >= 0 ? std::sqrt(-2 * gravity * path.jumpHeight)
                                                  : t.Float("Entity.Character.Move.Climb.JumpPowerMax.Grind", 9.25f);
        const float direction[]{tangent.x * m_climbSpeed, 0, tangent.z * m_climbSpeed};
        detach(power, direction);
        m_used = "Jump";
        m_climbJump = play("Attach_Grind_Jump", false, 0.05f);
        return;
    }

    if (mode != 0) {
        const float gravity = t.Float("Havok.Default.Gravity", -9.8f) *
                              t.Float("EntityComp.Physics.GravityScalar", 2.25f) *
                              t.Float("Entity.Character.Move.Climb.Grind.Gravity", 1.0f);
        const float speed = m_climbSpeed + dt * gravity * tangent.y;
        const float floor = mode == 1 ? minimum : 0.0f;
        m_climbSpeed = m_climbSpeed < 0 ? std::clamp(speed, -maximum, -floor)
                                       : std::clamp(speed, floor, maximum);
    }
    const float next = m_climbS + m_climbSpeed * dt;
    m_climbS = std::clamp(next, 0.0f, path.Length());
    const V3 point = path.Pos(m_climbS);
    std::copy(point.begin(), point.end(), m_pos);
    if (next != m_climbS) {
        const auto velocity = v3(path.Tangent(m_climbS).data()) * m_climbSpeed;
        const float direction[]{velocity.x, 0, velocity.z};
        detach(velocity.y, direction);
        return;
    }
    const auto target = v3(path.Tangent(m_climbS).data()) * m_grindFacing;
    const float turn = 1 - std::pow(1 - 0.15f, dt * 60);
    m_grindForward = normalized(m_grindForward + (target - m_grindForward) * turn);
    m_yaw = std::atan2(m_grindForward.x, m_grindForward.z);
}

void Player::rideTrack(const ClimbPath& path, float dt, const PlayerInput& in, bool landing) {
    const Tuning& t = *m_tuning;
    const float gravity = t.Float("Havok.Default.Gravity", -9.8f) *
                          t.Float("EntityComp.Physics.GravityScalar", 2.25f);
    constexpr const char* speedKey = "Entity.Character.Move.Climb.Track.SpeedMinMaxJump";
    constexpr const char* gravityKey = "Entity.Character.Move.Climb.Track.Gravity";
    const V3 speeds = t.Has(speedKey) ? t.Vec3(speedKey) : V3{17.5f, 20, 12};
    const V3 gravityScale = t.Has(gravityKey) ? t.Vec3(gravityKey) : V3{2.5f, 1.5f, 0};
    const float hopGravity = gravity * gravityScale[1];
    constexpr const char* hopClips[][3] = {
        {"Attach_Grind_Jump", "Attach_Grind_Jump_L", "Attach_Grind_Jump_R"},
        {"Attach_Grind_DoubleJump", "Attach_Grind_DoubleJump_L", "Attach_Grind_DoubleJump_R"}
    };
    const auto currentTangent = v3(path.Tangent(m_climbS).data());
    const auto currentRight = normalized(cross({0, 1, 0}, currentTangent));
    const auto setSideSpeed = [&] {
        if (m_trackSide == 0) return;
        const float discriminant = m_trackVerticalSpeed * m_trackVerticalSpeed - 2 * hopGravity * m_trackHeight;
        const float airTime = (m_trackVerticalSpeed + std::sqrt(std::max(0.0f, discriminant))) / -hopGravity;
        m_trackSideSpeed = -m_trackSide / (airTime + dt);
    };
    if (landing) {
        m_grindForward = currentTangent;
        m_trackHopping = m_trackExtraHop = false;
        m_trackHeight = m_trackVerticalSpeed = 0;
        m_trackSide = m_trackSideSpeed = m_trackLean = 0;
    }

    if (!landing && !m_trackHopping && in.jump && HasAbility("Jump") && !path.lockExit) {
        // FUN_00158ad0 stays in the Track state during a hop and can select a
        // neighbouring track on the side the stick points towards.
        float dx, dz, magnitude;
        stickDir(in, &dx, &dz, &magnitude);
        const float towardSide = dot({dx, 0, dz}, currentRight) * magnitude;
        const auto origin = v3(m_pos);
        const ClimbPath* neighbour = nullptr;
        float nextAlong = 0;
        float bestDistance = t.Float("Entity.Character.Move.Climb.Track.TransferRadius", 7.5f);
        if (std::fabs(towardSide) >= 0.25f) {
            const float endMargin = t.Float("Entity.Character.Move.Climb.Track.TransferEndMin", 0.25f);
            const auto& paths = m_climbs->Paths();
            for (size_t i = 0; i < paths.size(); ++i) {
                const auto& candidate = paths[i];
                if (!candidate.IsEnabled() || candidate.type != ClimbType::Track || &candidate == &path) continue;
                float distance = 0;
                const float along = candidate.Closest({origin.x, origin.y, origin.z}, &distance);
                const auto delta = v3(candidate.Pos(along).data()) - origin;
                if (distance >= bestDistance || dot(delta, currentRight) * towardSide <= 0 ||
                    along + m_climbSpeed * endMargin >= candidate.Length())
                    continue;
                bestDistance = distance;
                neighbour = &candidate;
                nextAlong = along;
            }
        }
        m_trackHopSide = 0;
        m_trackExtraHop = false;
        if (neighbour) {
            m_climb = int(neighbour - m_climbs->Paths().data());
            m_climbLength = neighbour->Length();
            m_climbS = nextAlong;
            const auto delta = origin - v3(neighbour->Pos(nextAlong).data());
            const auto right = normalized(cross({0, 1, 0}, v3(neighbour->Tangent(nextAlong).data())));
            m_trackHeight = delta.y;
            m_trackSide = dot(delta, right);
            m_trackHopSide = m_trackSide < 0 ? 1 : 2;
        }
        const float height = t.Float("Entity.Character.Move.Climb.Track.JumpHeight.Single", 2.1f) +
                             std::max(0.0f, -m_trackHeight);
        m_trackVerticalSpeed = std::sqrt(-2 * hopGravity * height);
        setSideSpeed();
        m_trackHopping = true;
        m_used = "Jump";
        play(hopClips[0][m_trackHopSide], false, 0.25f);
    } else if (m_trackHopping) {
        const float extraHeight = t.Float("Entity.Character.Move.Climb.Track.JumpHeight.Double", 0.5f);
        if (in.jump && HasAbility("Jump") && !m_trackExtraHop && extraHeight > 0) {
            m_trackVerticalSpeed = std::sqrt(-2 * hopGravity * extraHeight) + std::max(0.0f, m_trackVerticalSpeed);
            m_trackExtraHop = true;
            setSideSpeed();
            m_used = "Jump";
            play(hopClips[1][m_trackHopSide], false, 0.25f);
        } else {
            m_trackHeight += m_trackVerticalSpeed * dt;
            m_trackVerticalSpeed += hopGravity * dt;
        }
        const float side = m_trackSide + m_trackSideSpeed * dt;
        if (side * m_trackSide <= 0) m_trackSide = m_trackSideSpeed = 0;
        else m_trackSide = side;
        if (m_trackHeight <= 0 && m_trackVerticalSpeed <= 0) m_trackHeight = m_trackVerticalSpeed = 0;
        if (m_trackHeight == 0 && m_trackSide == 0) {
            m_trackHopping = false;
            play("Attach_Grind_Land", false, 0.25f);
        }
    }

    const auto& active = m_climbs->Path(m_climb);
    const auto tangent = v3(active.Tangent(m_climbS).data());
    const float maximum = active.trackSpeed >= 0 ? active.trackSpeed : speeds[1];
    const float minimum = maximum < speeds[1] ? speeds[0] * maximum / speeds[1] : speeds[0];
    if (landing) m_climbSpeed = std::clamp(m_climbSpeed, minimum, maximum);
    m_climbSpeed = std::clamp(m_climbSpeed + gravity * gravityScale[0] * tangent.y * dt, minimum, maximum);
    if (m_trackHopping) m_climbSpeed = std::min(m_climbSpeed, speeds[2]);
    const float next = m_climbS + m_climbSpeed * dt;
    m_climbS = std::min(next, active.Length());
    const auto facing = v3(active.Pos(m_climbS + m_proxySize[2]).data()) -
                        v3(active.Pos(m_climbS - m_proxySize[2]).data());
    const auto forward = len2(facing) > 1e-8f ? normalized(facing) : tangent;
    const float leanLimit = t.Float("Entity.Character.Move.Climb.Track.LeanAngleMax", 45.0f) * kPi / 180.0f;
    const float leanFactor = t.Float("Entity.Character.Move.Climb.Track.LeanFactor", 1.75f);
    const float lean = m_trackHopping ? 0 : std::clamp(-leanFactor * cross(m_grindForward, forward).y * m_climbSpeed,
                                                     -leanLimit, leanLimit);
    const float leanRate = t.Float("Entity.Character.Move.Climb.Track.LeanInterp", 0.085f);
    m_trackLean = std::lerp(m_trackLean, lean, 1 - std::pow(1 - leanRate, dt * 60));
    m_grindForward = forward;
    m_yaw = std::atan2(forward.x, forward.z);
    const auto right = normalized(cross({0, 1, 0}, m_grindForward));
    const auto pos = v3(active.Pos(m_climbS).data()) + right * m_trackSide + bphys::Vec3{0, m_trackHeight, 0};
    m_pos[0] = pos.x;
    m_pos[1] = pos.y;
    m_pos[2] = pos.z;
    if (next > m_climbS && m_trackSide == 0 && !active.holdTrackEnd) {
        const auto velocity = m_grindForward * m_climbSpeed;
        const float direction[]{velocity.x, 0, velocity.z};
        detach(velocity.y + m_trackVerticalSpeed, direction);
        m_climbJump = play(hopClips[0][0], false, 0.05f);
    }
}

// FUN_00156ac8 constrains the player to a sphere around the hook. Forces
// and velocity stay tangent to that sphere while the pivot holds the cane.
void Player::swing(const ClimbPath& path, float dt, const PlayerInput& in) {
    const Tuning& t = *m_tuning;
    const V3 offset = t.Vec3("Entity.Character.Move.Climb.HookSwing.Offset");
    const float grav = t.Float("Havok.Default.Gravity", -9.8f) * t.Float("EntityComp.Physics.GravityScalar", 2.25f) *
                       t.Float("Entity.Character.Move.Climb.HookSwing.Gravity", 1.0f);
    const bphys::Vec3 authored{path.forward[0], 0, path.forward[2]};
    if (len2(authored) > 1e-8f) m_swingAxis = normalized(dot(m_swingAxis, authored) < 0 ? -authored : authored);
    const bphys::Vec3 right = cross({0, 1, 0}, m_swingAxis);
    auto tangent = [&](const bphys::Vec3& v) { return v - m_swingRadial * dot(v, m_swingRadial); };
    auto damping = [&](const char* key, float fallback) {
        return std::pow(1.0f - t.Float(key, fallback), dt * 60.0f);
    };
    const auto side = right * dot(m_swingVelocity, right);
    auto v = side * damping("Entity.Character.Move.Climb.HookSwing.FrictionX", 0.015f) +
             (m_swingVelocity - side) * damping("Entity.Character.Move.Climb.HookSwing.FrictionZ", 0.002f);
    const float limit = t.Float("Entity.Character.Move.Climb.HookSwing.AngleMax", 70.0f) * kPi / 180.0f;
    if (-m_swingRadial.y <= std::cos(limit) && v.y > 0)
        v *= damping("Entity.Character.Move.Climb.HookSwing.AngleFriction", 0.15f);
    float dx, dz, mag;
    stickDir(in, &dx, &dz, &mag);
    const float push = dot({dx, 0, dz}, m_swingAxis) * mag * t.Float("Entity.Character.Move.Climb.HookSwing.Push", 5.0f);
    v += tangent(bphys::Vec3{0, grav, 0} + m_swingAxis * push) * dt;
    m_swingRadial = normalized(m_swingRadial * offset[1] + v * dt);
    m_swingVelocity = tangent(v);
    if (const float length = len(m_swingVelocity); length > 1e-5f) m_swingVelocity *= len(v) / length;

    const bphys::Vec3 up = -m_swingRadial;
    const bphys::Vec3 frameRight = normalized(cross(up, m_swingAxis));
    const bphys::Vec3 forward = cross(frameRight, up);
    const auto pos = v3(path.Pos(0).data()) + m_swingRadial * offset[1] - frameRight * offset[0] - forward * offset[2];
    m_pos[0] = pos.x;
    m_pos[1] = pos.y;
    m_pos[2] = pos.z;
    m_yaw = std::atan2(forward.x, forward.z);
    if (in.jump && HasAbility("Jump") && !m_disabled.count("Jump")) {
        const float dir[3]{m_swingVelocity.x, 0, m_swingVelocity.z};
        const auto airPose = pos - frameRight * m_proxyOffset[0] - up * m_proxyOffset[1] - forward * m_proxyOffset[2];
        m_pos[0] = airPose.x;
        m_pos[1] = airPose.y;
        m_pos[2] = airPose.z;
        const float power = t.Float("Entity.Character.Move.Climb.JumpPowerMax.Swing", 5.75f);
        detach(power, dir);
        m_climbJump = play("Attach_Swing_Jump", false, 0.25f);
        m_used = "Jump";
        return;
    }

    const float energy = m_proxyMass * (0.5f * len2(v) - grav * offset[1] * (m_swingRadial.y + 1.0f));
    if (energy < t.Float("Entity.Character.Move.Climb.HookSwing.EnergyHiMin", 1300.0f)) {
        play("Attach_Swing_Idle", true);
        return;
    }
    const float angle = std::atan2(dot(m_swingRadial, m_swingAxis), -m_swingRadial.y);
    float phase = std::clamp(angle / limit, -1.0f, 1.0f) * (kPi * 0.5f);
    if (dot(m_swingVelocity, m_swingAxis) < 0) phase = kPi - phase;
    phase = std::fmod(phase + 2 * kPi, 2 * kPi);
    if (m_clip != "Attach_Swing_Cycle") {
        m_swingPhase = phase;
    } else {
        const float step = std::fmod(phase - m_swingPhase + 2 * kPi, 2 * kPi);
        const float cycle = t.Float("Entity.Character.Move.Climb.HookSwing.CycleTimeMin", 1.6f);
        m_swingPhase = std::fmod(m_swingPhase + std::min(step, dt * 2 * kPi / cycle), 2 * kPi);
    }
    if (play("Attach_Swing_Cycle", false, 0.25f, 0)) {
        auto* e = m_world->Get(m_entity);
        if (e && e->player.clip) e->player.time = e->player.clip->duration * m_swingPhase / (2 * kPi);
    }
}

// ---------------------------------------------------------------- attacks (game/combat.h)
// The character's Combat component (combat.h) gets the buttons: Square the primary, Triangle the secondary (the input's
// actions 4 / 5 -> the request's pressed bits 29 / 30 and held bits 26 / 27, FUN_001978f0), while the character is
// on the ground or in the air (not climbing, not in an action), with the Combat ability.
// the sprint attacks' power costs (Ground.SprintAttack1Cost / 2Cost: not in Tuning.xmb; the EBOOT's defaults read in RPCS3,
// ref/ri1: 0x103e720 / 0x103e770 = 50, 50; SprintSuper1 / 2Cost 35 / 50, SprintSuperSpeed 12.5)
static constexpr float kSprintAttackCost[2]{50.0f, 50.0f};

void Player::SetCombat(const AttackLib* attacks, const ape::XmbNode& combat,
                       const std::map<uint32_t, ape::XmbNode>& reactions) {
    clearCombatAnimation();
    m_fightDef = CombatDef{};
    if (combat) m_fightDef.Read(combat);
    m_fight.SetData(attacks && combat ? attacks : nullptr, &m_fightDef);

    m_damageReactions = {};
    auto find = [&](const char* name) {
        const auto it = name ? reactions.find(ape::HashName(name)) : reactions.end();
        return it != reactions.end() ? it->second : ape::XmbNode{};
    };
    constexpr std::array types{
        ape::HashName(""), ape::HashName("Electric"), ape::HashName("Fire"),
        ape::HashName("Poison"), ape::HashName("Ice")
    };
    for (auto ref = combat.FirstChild("Reaction"); ref; ref = ref.NextSibling("Reaction")) {
        const char* type = ref.GetString("Type");
        if (!type) continue;
        const auto it = std::find(types.begin() + 1, types.end(), ape::HashName(type));
        if (it == types.end()) continue;
        DamageReaction& reaction = m_damageReactions[size_t(it - types.begin())];
        reaction.hit = find(ref.GetString("Name"));
        reaction.death = find(reaction.hit.GetString("ReactionDeath"));
    }
}

uint32_t Player::combatLayer(const AttackDef& attack) const {
    const uint32_t layer = attack.additive ? ape::HashName("Additive") : ape::HashName(attack.layer);
    const auto* entity = m_world->Get(m_entity);
    return layer && entity && m_world->FindLayer(*entity, layer) ? layer : 0;
}

void Player::clearCombatAnimation() {
    if (m_combatLayer) {
        if (world::Entity* e = m_world->Get(m_entity)) m_world->StopLayer(*e, m_combatLayer, 0.1f);
        m_combatLayer = 0;
    }
    if (m_combatBaseClip) {
        m_clip.clear();
        m_combatBaseClip = false;
    }
}

void Player::fight(float dt, const PlayerInput& in) {
    m_hitNow = false;
    m_rootVel = false;
    if (!m_fight.HasData()) return;
    world::Entity* e = m_world->Get(m_entity);
    Combat::Request req;
    // the hover state FUN_0014f520: with HoverAttack (and Combat) the hover is itself an attack: on its first
    // frame it asks the combat for <character>_Attack_Hover (the request's pressed primary), then holds it every frame
    // (Bentley_Attack_Hover: LoopActive, the capsule under him) and cancels it when the hover ends; without it any attack
    // ends the hover (SetState(1, 3): the fall, no hover again before the next double jump)
    const bool hoverAttack = m_hovering && HasAbility("HoverAttack") && HasAbility("Combat");
    // (FUN_00132ac0's combat test needs the jump state's bit 22 clear -- a springboard's h_846b9da2)
    const bool free = (m_mode == Mode::Ground || m_mode == Mode::Air) && !hoverAttack && m_rewindT < 0 && !m_disabled.count("Combat") &&
                      !(m_mode == Mode::Air && launchNoAirMoves());
    if (free) {
        const bool pri = !m_disabled.count("AttackPri");
        req.pressed = uint8_t((in.square && pri ? Combat::Primary : 0) | (in.triangle ? Combat::Secondary : 0));
        req.held = uint8_t((in.squareHeld && pri ? Combat::Primary : 0) | (in.triangleHeld ? Combat::Secondary : 0));
    }
    if (m_mode == Mode::Crawl && m_posturePhase == PosturePhase::Active && HasAbility("Combat") && e && e->def) {
        if (in.square)
            if (const auto* attack = m_fight.Find(ape::HashName(e->def->name + "_Attack_Crawl")))
                req.attack = attack, req.pressed = Combat::Primary;
        if (in.squareHeld) req.held = Combat::Primary;
    }
    req.land = m_landed;
    if (hoverAttack && e && e->def) {
        if (!m_hoverAttack)
            if (const AttackDef* a = m_fight.Find(ape::HashName(e->def->name + "_Attack_Hover")))
                req.attack = a, req.pressed = Combat::Primary, m_hoverAttack = true;
        req.held = Combat::Primary;
    } else if (m_hoverAttack) {
        m_hoverAttack = false;
        m_fight.Cancel(), m_clip.clear();
    }
    // the sprint attack (FUN_001978f0, the sprint state restarted by R1's double tap, its first frame): with Combat
    // <character>_Attack_Sprint<1|2> for the ability SprintAttack1 / 2 (0x4d / 0x4e), paid from the power
    // (Ground.SprintAttack<N>Cost)
    {
        const int n = HasAbility(0x4e) ? 2 : HasAbility(0x4d) ? 1 : 0;
        if (free && n && m_r1DoubleTap && m_grounded && m_mode == Mode::Ground && !m_fight.Attacking() && e && e->def) {
            const float cost = m_tuning->Float(n == 2 ? "Entity.Character.Move.Ground.SprintAttack2Cost" : "Entity.Character.Move.Ground.SprintAttack1Cost", kSprintAttackCost[n - 1]);
            if (const AttackDef* a = m_fight.Find(ape::HashName(e->def->name + "_Attack_Sprint" + std::to_string(n))); a && Power() >= cost) {
                req.attack = a, req.pressed = Combat::Primary;
                SpendPower(cost);
            }
        }
    }
    // the roar (FUN_00149668: R2 with the Roar ability and the power at Roar.PowerThreshold): <character>_Attack_Roar
    // through the combat; its PowerUsage is taken once the attack is active, the power held (no recharge) while it runs
    if (free && in.r2 && !m_roar && !m_fight.Attacking() && m_grounded && HasAbility("Roar") && e && e->def &&
        Power() >= m_tuning->Float("Entity.Character.Roar.PowerThreshold", 100.0f))
        if (const AttackDef* a = m_fight.Find(ape::HashName(e->def->name + "_Attack_Roar")))
            req.attack = a, req.pressed = Combat::Primary, req.held = Combat::Primary, m_roar = 1;
    // the smoke bomb (FUN_001978f0's ground state: L1, input action 0x11, with SmokeBomb 0x4f or FlashBomb 0x50 and the
    // power at SmokeBomb.PowerCost): <character>_Attack_SmokeBomb<1 smoke | 2 flash>, the cost spent at once
    if (free && in.l1 && m_grounded && !m_fight.Attacking() && !req.attack && e && e->def && (HasAbility(0x4f) || HasAbility(0x50))) {
        const float cost = m_tuning->Float("Entity.Character.SmokeBomb.PowerCost", 100.0f);
        if (Power() >= cost)
            if (const AttackDef* a = m_fight.Find(ape::HashName(e->def->name + "_Attack_SmokeBomb" + (HasAbility(0x50) ? "2" : "1"))))
                req.attack = a, req.pressed = Combat::Primary, req.held = Combat::Primary, SpendPower(cost);
    }
    CombatHost host;
    host.air = !m_grounded;
    host.sneaking = in.sneakAttack;
    // the player's ability set (abilities.h: the definition's, the upgrades bought: CombatUp<N> = 0x5a + N) and power
    host.hasAbility = [this](int ability) { return HasAbility(ability); };
    host.power = [this]() { return Power(); };
    host.spendPower = [this](float amount) { SpendPower(amount); };
    host.play = [this, e](const std::string& clip, bool loop, float fit, float* duration) {
        if (!e) return false;
        // FUN_002775a8 plays the attack's phase on its AnimTree layer. FUN_001978f0 leaves
        // layered attacks in the normal locomotion state, which still drives the base animation.
        const uint32_t layer = combatLayer(*m_fight.Current());
        if (layer != m_combatLayer) clearCombatAnimation();
        m_motionT = -1;
        const auto end = loop ? world::EndState::Loop : world::EndState::Hold;
        const auto* authored = e->animSet ? e->animSet->Find(ape::HashName(clip)) : nullptr;
        const float blend = authored ? authored->blendIn : m_fight.state() == Combat::Finish ? 0.0f : 0.25f;
        // a positive fit: FUN_00276ec0 sets the clip control's speed to its duration / fit once it plays
        // (the clip's start offset is 0 here: the AnimSet's random start is not used by attack clips)
        auto fitSpeed = [fit, &clip](world::AnimPlayer& p) {
            if (fit > 0 && p.clip && p.clip->duration > 0) p.speed = p.clip->duration / fit;
            static const bool trace = std::getenv("SLY4_COMBAT_TRACE") != nullptr;
            if (trace && p.clip) std::fprintf(stderr, "combat: play %s len %.3f fit %.3f speed %.3f\n", clip.c_str(), p.clip->duration, fit, p.speed);
        };
        if (layer) {
            if (!m_world->PlayLayer(*e, layer, clip, 1.0f, blend, end, duration)) return false;
            for (world::Entity::Layer& l : e->layers)
                if (l.name == layer) {
                    fitSpeed(l.player);
                    if (duration) *duration /= l.player.speed;
                }
            m_combatLayer = layer;
            return true;
        }
        if (!m_world->PlayAnim(*e, clip, 1.0f, blend, end, false, duration)) {
            static const bool debug = std::getenv("SLY4_ANIM_DEBUG") != nullptr;
            if (debug) std::fprintf(stderr, "attack clip %s: not found\n", clip.c_str());
            m_clip.clear();
            return false;
        }
        fitSpeed(e->player);
        // FUN_002794f0 times a clip-derived phase using the AnimTree duration divided by playback speed.
        if (duration) *duration /= e->player.speed;
        m_clip = clip;
        m_combatBaseClip = true;
        return true;
    };
    host.stopLayer = [this, e](const std::string& layer) {
        if (e) m_world->StopLayer(*e, ape::HashName(layer), 0.1f);
    };
    host.clipDone = [this, e]() {
        if (!e || (!m_combatLayer && !m_combatBaseClip)) return true;
        const auto* layer = m_world->FindLayer(*e, m_combatLayer);
        const auto& player = layer ? layer->player : e->player;
        return !player.clip || player.done || player.time >= player.clip->duration;
    };
    host.scriptStart = [this](const std::string& name) { m_script = m_scripts.start ? m_scripts.start(name, nullptr) : nullptr; };
    host.scriptState = [this](const char* st) { if (m_script && m_scripts.state) m_scripts.state(m_script, st); };
    host.scriptEnd = [this]() {
        if (m_script && m_scripts.end) m_scripts.end(m_script);
        m_script = nullptr;
    };
    const Combat::State before = m_fight.state();
    m_fight.Update(dt, req, host);
    if (m_fight.StartedThisFrame() && m_fight.Current()) {
        // (the goals' ability buttons: a primary attack, else a secondary one)
        const int type = m_fight.Current()->type;
        m_used = type == 0 || type == 3 ? "AttackPri" : "AttackSec";
        static const bool trace = std::getenv("SLY4_COMBAT_TRACE") != nullptr;
        if (trace) std::fprintf(stderr, "combat: %s\n", m_fight.Current()->nameStr.c_str());
    }
    if (static const bool trace = std::getenv("SLY4_COMBAT_TRACE") != nullptr; trace && (before != m_fight.state() || req.pressed))
        std::fprintf(stderr, "combat: state %d -> %d (%s) t %.3f len %.3f clip %s pressed %d held %d\n", int(before), int(m_fight.state()),
                     m_fight.Current() ? m_fight.Current()->nameStr.c_str() : "-", m_fight.Time(), m_fight.PhaseLength(), m_clip.c_str(), req.pressed, req.held);
    // A layered attack can keep playing its finish while the character walks or runs.
    // A full-body finish hands control back once the combat component opens its exit window.
    if (m_fight.Current() && !combatLayer(*m_fight.Current()) && m_fight.MoveCancel() &&
        (in.jump || std::hypot(in.moveX, in.moveY) >= m_tuning->Float("Entity.Character.Move.Ground.JoyMinWalk", 0.5f)))
        m_fight.Cancel();
    if (!m_fight.Attacking()) clearCombatAnimation();
    if (m_roar) {
        if (!m_fight.Attacking() && !m_fight.StartedThisFrame()) m_roar = 0;
        else if (m_roar == 1 && m_fight.state() == Combat::Active)
            SpendPower(m_tuning->Float("Entity.Character.Roar.PowerUsage", 100.0f)), m_roar = 2;
        else SpendPower(0);
    }
    if (m_hovering && !hoverAttack && m_fight.Attacking()) m_hovering = false, m_hoverOut = true;
    if (const Combat::Collider* c = m_fight.Hit()) hitVolume(*c);
    // AnimVel: the attack's clip moves the character by its extracted motion (the clip's root, turned with him). The
    // original (the combat state FUN_0013c8c8 -> FUN_00298ac8 / FUN_00352f70, the attack's runtime flag +0x44 bit 31)
    // reads the clip control's motion between its time at the last read and now, as the frame's velocity through the
    // character proxy; a clip the combat has just started has already run one frame when it is first read, so that
    // first frame's motion is not applied. At the PS3's 30 frames a second that is the clip's first 1/30 s (:
    // RPCS3 ref/mu1 ran the game at ~15 frames a second and lost the first two of Murray's jab's six keys: 1.19 + 0.13
    // m applied of the clip's 1.94; ours keeps the PS3's 1/30 s at any frame rate: 1.70 m)
    constexpr float kPs3Frame = 1.0f / 30.0f;
    const AttackDef* a = m_fight.Current();
    const Combat::State st = m_fight.state();
    if (m_grounded && a && (a->animVel || a->animRot) && m_combatBaseClip && e && e->player.clip &&
        st >= Combat::Windup && st <= Combat::Finish && dt > 0) {
        const world::AnimClip& clip = *e->player.clip;
        const float t = std::min(e->player.time, clip.duration);
        if (m_motionT < 0) m_motionT = std::min(kPs3Frame * e->player.speed, clip.duration);
        const bool wrapped = e->player.end == world::EndState::Loop && t < m_motionT &&
                             m_motionT - t > dt * e->player.speed;
        if (t > m_motionT || wrapped) {
            const auto from = clip.Motion(m_motionT), to = clip.Motion(t);
            std::array<float, 4> delta;
            for (size_t i = 0; i < delta.size(); ++i) delta[i] = to[i] - from[i];
            if (wrapped) {
                const auto start = clip.Motion(0), end = clip.Motion(clip.duration);
                for (size_t i = 0; i < delta.size(); ++i) delta[i] += end[i] - start[i];
            }
            if (a->animVel) {
                m_rootVelXZ[0] = delta[0] / dt;
                m_rootVelXZ[1] = delta[2] / dt;
                m_rootVel = true;
            }
            if (a->animRot) m_yaw = wrapPi(m_yaw + delta[3]);
            if (static const bool dbg = std::getenv("SLY4_ANIMVEL_DEBUG") != nullptr; dbg)
                std::fprintf(stderr, "animvel %s t %.3f->%.3f d %.3f %.3f %.3f\n",
                             clip.name.c_str(), m_motionT, t, delta[0], delta[1], delta[2]);
            m_motionT = t;
        }
    } else {
        m_motionT = -1;
    }
}

// the collider in the world: its locator bone's frame (else the character's root turned with him), ColOffset in it,
// ColAngles (degrees), the shape from its size (FUN_00277c90: a sphere of radius x; a capsule of radius x along y,
// its segment's half max(0.001, (y - x) / 2); a box of half sizes x, y, z)
void Player::hitVolume(const Combat::Collider& c) {
    world::Mat4 frame = world::Translate({m_pos[0], m_pos[1], m_pos[2]}) * world::RotateY(m_yaw);
    if (const world::Entity* e = m_world->Get(m_entity); e && e->skeleton && !c.locator.empty()) {
        const std::string want = std::string(world::UnqualifiedBoneName(c.locator));
        for (size_t i = 0; i < e->skeleton->bones.size() && i < e->model.size(); ++i)
            if (ape::HashName(std::string(world::UnqualifiedBoneName(e->skeleton->bones[i]))) == ape::HashName(want)) {
                frame = world::Translate({m_pos[0], m_pos[1], m_pos[2]}) * world::RotateY(m_yaw) * e->model[i];
                static const bool dbg = std::getenv("SLY4_HIT_DEBUG") != nullptr;
                if (dbg) {
                    std::fprintf(stderr, "bone %zu/%zu %s model %.2f %.2f %.2f world %.2f %.2f %.2f\n", i, e->model.size(), e->skeleton->bones[i].c_str(),
                                 e->model[i].at(0, 3), e->model[i].at(1, 3), e->model[i].at(2, 3), e->world.at(0, 3), e->world.at(1, 3), e->world.at(2, 3));
                    for (size_t k = 0; k < e->skeleton->bones.size() && k < 6; ++k)
                        std::fprintf(stderr, "  %zu %s %.2f %.2f %.2f parent %d\n", k, e->skeleton->bones[k].c_str(), e->model[k].at(0, 3), e->model[k].at(1, 3), e->model[k].at(2, 3), e->skeleton->parents[k]);
                }
                break;
            }
    }
    // ColAngles: z, then x, then y (degrees)
    auto rot = [](float ax, float ay, float az) {
        const float d = kPi / 180.0f;
        world::Mat4 rx, ry = world::RotateY(ay * d), rz;
        const float cx = std::cos(ax * d), sx = std::sin(ax * d), cz = std::cos(az * d), sz = std::sin(az * d);
        rx.at(1, 1) = cx, rx.at(1, 2) = -sx, rx.at(2, 1) = sx, rx.at(2, 2) = cx;
        rz.at(0, 0) = cz, rz.at(0, 1) = -sz, rz.at(1, 0) = sz, rz.at(1, 1) = cz;
        return ry * rx * rz;
    };
    const world::Mat4 m = frame * world::Translate({c.offset[0], c.offset[1], c.offset[2]}) * rot(c.angles[0], c.angles[1], c.angles[2]);
    HitVolume& v = m_hitVol;
    v = HitVolume{};
    v.shape = c.shape;
    for (int i = 0; i < 3; ++i) {
        v.centre[i] = m.at(i, 3);
        for (int k = 0; k < 3; ++k) v.axes[k][i] = m.at(i, k);
    }
    for (int k = 0; k < 3; ++k) {   // (the bone's scale out of the axes)
        const float l = std::hypot(v.axes[k][0], v.axes[k][1], v.axes[k][2]);
        if (l > 1e-6f) for (float& x : v.axes[k]) x /= l;
    }
    v.radius = c.size[0];
    if (v.shape == AttackDef::Sphere) {
        v.sphereHalfAngle = c.size[1] * (kPi / 360.0f);
        v.sphereHeightLimit = c.size[2];
    }
    const float half = std::max(0.001f, (c.size[1] - c.size[0]) * 0.5f);
    for (int i = 0; i < 3; ++i) {
        v.half[i] = c.size[i];
        v.a[i] = v.centre[i] - v.axes[1][i] * half;
        v.b[i] = v.centre[i] + v.axes[1][i] * half;
    }
    v.damage = c.damage;
    v.damageTypes = c.damageTypes;
    v.id = c.attackId;
    v.multiHit = c.multiHit;
    v.reactType = c.reactType;
    v.hitStun = c.hitStun;
    v.attackType = c.type;
    m_hitNow = true;
    static const bool dbg = std::getenv("SLY4_HIT_DEBUG") != nullptr;
    if (dbg) std::fprintf(stderr, "hitvol shape %d centre %.2f %.2f %.2f r %.2f half %.2f %.2f %.2f locator '%s' player %.2f %.2f %.2f\n", v.shape, v.centre[0], v.centre[1], v.centre[2],
                          v.radius, v.half[0], v.half[1], v.half[2], c.locator.c_str(), m_pos[0], m_pos[1], m_pos[2]);
    std::copy(v.centre, v.centre + 3, m_hitCentre);
    m_hitRadius = v.Bound();
    m_hitDamage = v.damage;
}

// a bone's world position (its name without the skeleton's prefix); false: no such bone
bool Player::bonePosition(const std::string& bone, float out[3]) const {
    const world::Entity* e = m_world ? m_world->Get(m_entity) : nullptr;
    if (!e || !e->skeleton || bone.empty()) return false;
    const uint32_t want = ape::HashName(std::string(world::UnqualifiedBoneName(bone)));
    for (size_t i = 0; i < e->skeleton->bones.size() && i < e->model.size(); ++i)
        if (ape::HashName(std::string(world::UnqualifiedBoneName(e->skeleton->bones[i]))) == want) {
            const world::Mat4 m = world::Translate({m_pos[0], m_pos[1], m_pos[2]}) * world::RotateY(m_yaw) * e->model[i];
            for (int k = 0; k < 3; ++k) out[k] = m.at(k, 3);
            return true;
        }
    // a locator of the character's or its held items' geometry (GeomDef LCRD: quat, pos in its bone's space, boneName;
    // as World::Attach finds them): Carmelita's locator_CFGunMuzzle
    const hp::Level& S = m_world->Scene();
    agl::Level* L = m_world->Render();
    const uint32_t lh = ape::HashName(bone);
    auto search = [&](const world::Entity& c) {
        if (!L) return false;
        for (const world::Part& p : c.parts) {
            if (p.instance < 0) continue;
            const int mi = L->instances[size_t(p.instance)].model;
            if (mi < 0) continue;
            const auto g = S.geoms.find(L->models[size_t(mi)].geomHash);
            if (g == S.geoms.end()) continue;
            for (const hp::Record& l : g->second.locators) {
                if (l.u("nameHash") != lh && ape::HashName(l.str("name")) != lh) continue;
                const auto pos = l.v3("pos");
                // (the character's own: its frame as the attack colliders' (hitVolume); a held item: its world)
                const world::Mat4 root = c.id == m_entity ? world::Translate({m_pos[0], m_pos[1], m_pos[2]}) * world::RotateY(m_yaw) : c.world;
                world::Mat4 m = root;
                const std::string bn = l.str("boneName");
                if (c.skeleton && !bn.empty())
                    for (size_t b = 0; b < c.skeleton->bones.size() && b < c.model.size(); ++b)
                        if (ape::HashName(std::string(world::UnqualifiedBoneName(c.skeleton->bones[b]))) == ape::HashName(std::string(world::UnqualifiedBoneName(bn)))) {
                            m = root * c.model[b];
                            break;
                        }
                m = m * world::Translate({pos[0], pos[1], pos[2]});
                for (int k = 0; k < 3; ++k) out[k] = m.at(k, 3);
                return true;
            }
        }
        return false;
    };
    if (const world::Entity* me = m_world->Get(m_entity); me && search(*me)) return true;
    for (const auto& c : m_world->Entities())
        if (c && c->entityChild && c->attachTo == m_entity && search(*c)) return true;
    return false;
}

// the shooting component's frame, ported from the original (shooting.h):
//  - the +0x18 machine (FUN_002c7340): hip (0) <-> aim (1). Hip: L1 held ShootAim's aimEnter seconds (h_566b3a00) on the
//    ground (the character's main state 0 / 3) enters the aim: the shoulder camera (FUN_002c5780 / FUN_00107320),
//    "%s_OnEnterAim", the reticle; aim: L1 let go aimExit seconds (h_bfc64510), or leaving the ground, goes back. The
//    aim's direction (+0xd0) starts as the view's and turns with the right stick at yawRate / pitchRate (x onTargetScale
//    on a target), its pitch within the limits; a locked target within assistAngle x 0.5 pulls it at assistRate
//    (FUN_002c5e30). Hip shots aim at the target found when the shot is asked for (FUN_002c53e0), else her facing.
//  - the request (+0x13c): R1 pressed, or R1 held with ShootingAutoFire; with ShootingChargeShot R1 held chargeTime
//    (h_8833485d) starts the charge (FUN_002c2420: "%s_ChargeShotLifetime" chargeStart) and its release fires the
//    "charge" entry (+0x140); AutoFire stops asking while a charge is held.
//  - the shot's clips (FUN_002c3cd0): the mode's <attack> (ground / air, aimed or not): windup (AnimW), active (AnimA:
//    the weapon fires on its first frame, the clip fitted to the weapon's interval), finish (AnimF), on the attack's Layer
//    (UpperBody: over her legs' gait) or the Additive layer (ADDITIVE), else the base; a new request ends the finish.
//  - the weapon (FUN_002cb8a0 / FUN_002cb098): the entry's projectile (charge, upgrade1 with ShootingUpgrade1, default),
//    from the muzzle locator, then waits 60 / rate (/ autoFireScale with AutoFire); ShootingTripleShot adds two more
//    turned +-spread (h_7b3b035b) about the up axis.
void Player::shoot(float dt, const PlayerInput& in) {
    if (!m_shootDef.valid) return;
    world::Entity* e = m_world ? m_world->Get(m_entity) : nullptr;
    const float kPiF = 3.14159265f;
    const bool able = (m_mode == Mode::Ground || m_mode == Mode::Air) && m_rewindT < 0 && !m_fight.Attacking();
    // (the shoulder camera's blend: in over camIn, out over camOut)
    const float blendIn = m_shootDef.camIn > 0 ? m_shootDef.camIn : 0.3f, blendOut = m_shootDef.camOut > 0 ? m_shootDef.camOut : 0.4f;
    if (m_shootState == 1) m_aimBlend = std::min(1.0f, m_aimBlend + dt / blendIn);
    else m_aimBlend = std::max(0.0f, m_aimBlend - dt / blendOut);
    // the +0x18 machine
    if (m_shootState == 0) {
        m_l1T = in.l1Held ? m_l1T + dt : 0;
        if (able && m_grounded && m_mode == Mode::Ground && m_l1T >= m_shootDef.aimEnter && HasAbility("ShootAim")) enterAim();
    } else {
        m_l1T = !in.l1Held ? m_l1T + dt : 0;
        if (!able || !m_grounded || m_l1T >= m_shootDef.aimExit) leaveAim();
    }
    // the aim's turn (FUN_002c5e30)
    if (m_shootState == 1) {
        float k = m_hasTarget ? m_shootDef.onTargetScale : 1.0f;
        if (std::fabs(in.lookX) > 0.01f) m_aimYaw -= in.lookX * m_shootDef.yawRate * k * dt;
        if (std::fabs(in.lookY) > 0.01f) m_aimPitch += in.lookY * m_shootDef.pitchRate * k * dt;
        m_aimPitch = std::clamp(m_aimPitch, m_shootDef.pitchMin, m_shootDef.pitchMax);
        float eye[3]{m_pos[0], m_pos[1] + 1.0f, m_pos[2]};
        boneWorld(m_centreBone, eye);
        m_hasTarget = selectShotTarget(m_target, &m_targetId);
        if (m_hasTarget) {
            const float d[3]{m_target[0] - eye[0], m_target[1] - eye[1], m_target[2] - eye[2]};
            const float ty = std::atan2(d[0], d[2]), tp = std::atan2(d[1], std::hypot(d[0], d[2]));
            const float dy = std::remainder(ty - m_aimYaw, 2 * kPiF), dp = tp - m_aimPitch;
            if (std::hypot(dy, dp) < m_shootDef.assistAngle * 0.5f) {
                const float step = m_shootDef.assistRate * dt, len = std::max(1e-6f, std::hypot(dy, dp)), f = std::min(1.0f, step / len);
                m_aimYaw += dy * f, m_aimPitch += dp * f;
            }
        }
        if (m_onTarget != m_hasTarget && m_shots.reticle) m_shots.reticle(m_shootDef.reticle, m_hasTarget ? 2 : 3);
        m_onTarget = m_hasTarget;
    }
    // the request (+0x13c) and the charge (+0x144 / +0x140)
    // (RPCS3 ref/cm3: R1 tapped while she runs sprints and fires nothing; standing or aiming it fires: the ground state
    // hands R1 to the shooting component only then)
    const bool r1Shoots = m_shootState == 1 || std::hypot(in.moveX, in.moveY) < 0.25f;
    const bool pressed = able && r1Shoots && in.sprintPressed, held = able && r1Shoots && in.sprint;
    if (able && (m_shootDef.queueInShot || m_phase == 0))
        m_fireQ = m_fireQ || pressed || (held && HasAbility("ShootingAutoFire"));
    if (HasAbility("ShootingChargeShot")) {
        if (pressed && held) m_chargeT = 0;
        else if (held) {
            if (m_chargeT < m_shootDef.chargeTime && m_shootDef.chargeTime <= m_chargeT + dt && m_scripts.start && !m_chargeFx) {
                m_chargeFx = m_scripts.start(m_prefix + "_ChargeShotLifetime", nullptr);
                if (m_chargeFx && m_scripts.state) m_scripts.state(m_chargeFx, "chargeStart");
            }
            m_chargeT += dt;
            if (HasAbility("ShootingAutoFire") && m_shootDef.chargeTime < m_chargeT) m_fireQ = false;
        } else if (m_phase == 0 && m_shootDef.chargeTime < m_chargeT) {
            m_chargeT = 0, m_chargeShot = true, m_fireQ = true;
            if (m_chargeFx && m_scripts.end) m_scripts.end(m_chargeFx);
            m_chargeFx = nullptr;
        }
    }
    if (!able && m_chargeFx && m_scripts.end) m_scripts.end(m_chargeFx), m_chargeFx = nullptr, m_chargeT = 0;
    static const bool shotTrace = std::getenv("SLY4_SHOT_TRACE") != nullptr;
    static int shotFrame = 0;
    ++shotFrame;
    if (shotTrace && (pressed || m_phase || m_chargeT > 0))
        std::fprintf(stderr, "shot %d: st %d ph %d t %.2f/%.2f q %d w %d charge %.2f held %d\n", shotFrame, m_shootState, m_phase, m_phaseT, m_phaseLen, int(m_fireQ), m_weapon, m_chargeT, int(held));
    // the weapon's interval
    if (m_weapon == 2 && (m_weaponT += dt) >= m_weaponLen) m_weapon = 0;
    // the shot's clips (FUN_002c3cd0)
    auto playPhase = [&](int anim) -> float {
        if (!m_shotAtk || !e) return 0;
        const std::string& clip = m_shotAtk->anim[anim];
        if (clip.empty()) return 0;
        float len = 0;
        if (m_shotLayer) m_world->PlayLayer(*e, m_shotLayer, clip, 1.0f, 0.05f, world::EndState::Hold, &len);
        else if (play(clip, false, 0.05f)) {
            m_clip = clip;
            if (const world::AnimClip* c = e->player.clip) len = c->duration;
        }
        return len;
    };
    m_phaseT += dt;
    if (m_phase == 0 && m_fireQ && m_weapon == 0 && able) {
        m_fireQ = false;
        const int mode = (m_grounded ? ShootingDef::Ground : ShootingDef::Air) + (m_shootState == 1 ? 1 : 0);
        m_shotAtk = m_fight.Find(ape::HashName(m_shootDef.attack[mode]));
        m_shotLayer = 0;
        if (m_shotAtk) {
            if (m_shotAtk->additive) m_shotLayer = ape::HashName("Additive");
            else if (!m_shotAtk->layer.empty()) m_shotLayer = ape::HashName(m_shotAtk->layer);
            if (m_shotLayer && e && !m_world->FindLayer(*e, m_shotLayer)) m_shotLayer = 0;
        }
        m_phase = 1, m_phaseT = 0;
        m_phaseLen = playPhase(AttackDef::W);
        if (m_shotAtk && m_shotAtk->timeWindup >= 0) m_phaseLen = m_shotAtk->timeWindup;
    }
    if (m_phase == 1 && m_phaseT >= m_phaseLen) {
        shotFire();
        m_phase = 2, m_phaseT = 0;
        m_phaseLen = playPhase(AttackDef::A);
        if (m_shotAtk && m_shotAtk->timeActive >= 0) m_phaseLen = m_shotAtk->timeActive;
        // (the active clip fitted to the weapon's interval while the weapon waits: FUN_002c3cd0's 0x188 / 0x184)
        m_phaseLen = std::min(m_phaseLen, m_weaponLen);
    } else if (m_phase == 2 && m_phaseT >= m_phaseLen) {
        m_phase = 3, m_phaseT = 0;
        m_phaseLen = playPhase(AttackDef::F);
    } else if (m_phase == 3 && (m_phaseT >= m_phaseLen || m_fireQ)) {
        m_phase = 0;
        if (m_shotLayer && e && !m_fireQ) m_world->StopLayer(*e, m_shotLayer, 0.2f);
        if (!m_shotLayer) m_clip.clear();
    }
    if (!able && m_phase) {
        m_phase = 0;
        if (m_shotLayer && e) m_world->StopLayer(*e, m_shotLayer, 0.1f);
    }
    aimTwist();
    static const bool camTrace = std::getenv("SLY4_AIM_TRACE") != nullptr;
    if (camTrace && m_shootState == 1) {
        float v[16], f;
        shoulderView(v, &f);
        float pv[3]{0, 0, 0};
        boneWorld(m_centreBone, pv);
        std::fprintf(stderr, "aim: eye-feet %.2f %.2f %.2f pivot-feet %.2f %.2f %.2f yaw %.1f pitch %.1f\n", v[12] - m_pos[0], v[13] - m_pos[1], v[14] - m_pos[2],
                     pv[0] - m_pos[0], pv[1] - m_pos[1], pv[2] - m_pos[2], m_aimYaw * 57.29578f, m_aimPitch * 57.29578f);
    }
}

bool Player::selectShotTarget(float out[3], int* entity) const {
    if (!m_shots.visualTargets) return false;
    const auto& visual = m_shootDef.targeting;
    if (visual.maxTargets <= 0 || visual.radius <= 0) return false;

    float camera[16], fov;
    Camera(camera, &fov);
    const world::TargetFrame view{{camera[12], camera[13], camera[14]}, {-camera[8], -camera[9], -camera[10]}};
    const world::TargetFrame local{{m_pos[0], m_pos[1], m_pos[2]}, {std::sin(m_yaw), 0, std::cos(m_yaw)}};
    // FUN_0076177c makes the Targeting query camera-relative while aiming.
    const bool aiming = m_shootState == 1;
    const auto candidates = m_shots.visualTargets();
    const auto ranked = world::RankVisualTargets(visual, aiming ? view : local, candidates);

    // FUN_002c53e0 checks the ranked Visual slots against the view ray. Hip
    // shots pass a negative angle and can select outside the aim cone.
    const float angle = aiming ? m_shootDef.aimTargetAngle : -1.0f;
    static const bool shotTrace = std::getenv("SLY4_SHOT_TRACE") != nullptr;
    if (shotTrace) std::fprintf(stderr, "shoot: %zu candidates, %zu ranked\n", candidates.size(), ranked.size());
    for (const auto& target : ranked) {
        if (!world::InTargetView(view, target.position, angle) ||
            RayHit(view.position.data(), target.position.data(), nullptr, nullptr)) {
            if (shotTrace) std::fprintf(stderr, "shoot: target %d at %.2f %.2f %.2f not in view or hidden from %.2f %.2f %.2f\n", target.entityId,
                                        target.position[0], target.position[1], target.position[2], view.position[0], view.position[1], view.position[2]);
            continue;
        }
        std::copy(target.position.begin(), target.position.end(), out);
        if (entity) *entity = target.entityId;
        static const bool trace = std::getenv("SLY4_SHOT_TRACE") != nullptr;
        if (trace) std::fprintf(stderr, "shoot: %s target %d at %.3f %.3f %.3f\n",
                                aiming ? "aim" : "hip", target.entityId, out[0], out[1], out[2]);
        return true;
    }
    return false;
}

// the weapon's shot (FUN_002cb098)
void Player::shotFire() {
    const ShootingDef::Projectile* p = m_chargeShot ? m_shootDef.Find("charge") : nullptr;
    if (!p && HasAbility("ShootingUpgrade1")) p = m_shootDef.Find("upgrade1");
    if (!p) p = m_shootDef.Find("default");
    if (!p) p = &m_shootDef.projectiles.front();
    m_chargeShot = false;
    float from[3]{m_pos[0], m_pos[1] + 1.2f, m_pos[2]};
    bonePosition(m_shootDef.muzzle, from);
    float dir[3]{std::sin(m_yaw), 0, std::cos(m_yaw)};
    int target = -1;
    if (m_shootState == 1) {
        dir[0] = std::sin(m_aimYaw) * std::cos(m_aimPitch), dir[1] = std::sin(m_aimPitch), dir[2] = std::cos(m_aimYaw) * std::cos(m_aimPitch);
        // (the aim's line from the shoulder view's eye: the projectile goes where the reticle points)
        float view[16], fov;
        shoulderView(view, &fov);
        const float eye[3]{view[12], view[13], view[14]};
        float hit[3]{eye[0] + dir[0] * kAimProbeDistance, eye[1] + dir[1] * kAimProbeDistance, eye[2] + dir[2] * kAimProbeDistance};
        float f = 1, n[3];
        if (SweepSphere(eye, hit, 0.05f, &f, n)) for (int k = 0; k < 3; ++k) hit[k] = eye[k] + (hit[k] - eye[k]) * f;
        if (m_hasTarget) std::copy(m_target, m_target + 3, hit), target = m_targetId;
        for (int k = 0; k < 3; ++k) dir[k] = hit[k] - from[k];
    } else {
        float at[3];
        if (selectShotTarget(at, &target)) {
            for (int k = 0; k < 3; ++k) dir[k] = at[k] - from[k];
            if (m_grounded && std::hypot(dir[0], dir[2]) > 1e-3f) m_yaw = std::atan2(dir[0], dir[2]);
        }
    }
    const float len = std::max(1e-6f, std::sqrt(dir[0] * dir[0] + dir[1] * dir[1] + dir[2] * dir[2]));
    for (float& v : dir) v /= len;
    if (m_shots.fire) {
        m_shots.fire(p->def, from, dir, target);
        if (HasAbility("ShootingTripleShot") && m_shootDef.spread > 0)
            for (float s : {m_shootDef.spread, -m_shootDef.spread}) {
                const float c = std::cos(s), sn = std::sin(s);
                const float d2[3]{dir[0] * c + dir[2] * sn, dir[1], -dir[0] * sn + dir[2] * c};
                m_shots.fire(p->def, from, d2, target);
            }
    }
    if (m_shots.script && !p->muzzleScript.empty()) m_shots.script(p->muzzleScript);
    float rate = std::max(p->rate, 1.0f);
    m_weaponLen = 60.0f / rate;
    if (HasAbility("ShootingAutoFire")) m_weaponLen /= std::clamp(m_shootDef.autoFireScale, 0.001f, 1000.0f);
    m_weapon = 2, m_weaponT = 0;
    m_used = "Shoot";
    static const bool trace = std::getenv("SLY4_COMBAT_TRACE") != nullptr;
    if (trace) std::fprintf(stderr, "shoot: %s from %.2f %.2f %.2f dir %.2f %.2f %.2f%s%s\n", p->def.c_str(), from[0], from[1], from[2], dir[0], dir[1], dir[2], m_shootState == 1 ? " (aim)" : "", m_hasTarget ? " (target)" : "");
}

void Player::enterAim() {
    m_shootState = 1, m_l1T = 0;
    // (the aim starts along the view: FUN_002c5780 -> FUN_002c5140)
    float view[16], fov;
    if (m_cam.Valid()) {
        m_cam.Matrix(view);
        // (RPCS3 ref/cm2: the shoulder camera starts level - the view's heading, no pitch)
        m_aimYaw = std::atan2(-view[8], -view[10]);
        m_aimPitch = std::clamp(0.0f, m_shootDef.pitchMin, m_shootDef.pitchMax);
    } else {
        m_aimYaw = m_yaw, m_aimPitch = 0;
    }
    (void)fov;
    m_shoulderCol = 1;
    m_hasTarget = m_onTarget = false;
    if (m_shots.script) m_shots.script(m_prefix + "_OnEnterAim");
    if (m_shots.reticle && !m_shootDef.reticle.empty()) m_shots.reticle(m_shootDef.reticle, 1), m_reticleShown = true;
    // (the aim's AnimSet, "%s_Shoot": its Idle / Aim_Walk_* / Aim_Run_* clips)
    if (world::Entity* e = m_world ? m_world->Get(m_entity) : nullptr)
        if (const world::AnimSet* set = m_world->FindAnimSet(m_prefix + "_Shoot")) {
            if (!m_baseAnimSet) m_baseAnimSet = e->animSet;
            e->animSet = set, m_clip.clear();
        }
}

void Player::leaveAim() {
    if (m_shootState != 1) return;
    m_shootState = 0, m_l1T = 0;
    // (the shoulder view at the moment it is left: its blend out)
    float fov;
    shoulderView(m_aimCam, &fov);
    if (m_reticleShown && m_shots.reticle) m_shots.reticle(m_shootDef.reticle, 0);
    m_reticleShown = false, m_hasTarget = m_onTarget = false;
    if (m_scripts.start && !m_shootDef.onExit.empty())
        if (void* h = m_scripts.start(m_shootDef.onExit, nullptr)) {
            if (m_scripts.state) m_scripts.state(h, "OnExitAim");
            if (m_scripts.end) m_scripts.end(h);
        }
    if (world::Entity* e = m_world ? m_world->Get(m_entity) : nullptr)
        if (m_baseAnimSet) e->animSet = m_baseAnimSet, m_baseAnimSet = nullptr, m_clip.clear();
    if (world::Entity* e = m_world ? m_world->Get(m_entity) : nullptr) e->boneModelRotations.clear();
}

bool Player::boneWorld(const std::string& bone, float out[3]) const {
    const world::Entity* e = m_world ? m_world->Get(m_entity) : nullptr;
    if (!e || !e->skeleton || bone.empty()) return false;
    const uint32_t h = ape::HashName(bone);
    for (size_t b = 0; b < e->skeleton->bones.size() && b < e->model.size(); ++b)
        if (ape::HashName(std::string(world::UnqualifiedBoneName(e->skeleton->bones[b]))) == h) {
            const world::Mat4 m = world::Translate({m_pos[0], m_pos[1], m_pos[2]}) * world::RotateY(m_yaw) * e->model[b];
            for (int k = 0; k < 3; ++k) out[k] = m.at(k, 3);
            return true;
        }
    return false;
}

// the shoulder camera (FUN_00107890): its frame along the aim (z the aim, x its side, y up), the eye at the pivot (the
// character's centre bone) + Offset in that frame; the sphere (ColRadius) swept from ColOffset to the eye stops it
void Player::shoulderView(float out[16], float* fov) const {
    const float d[3]{std::sin(m_aimYaw) * std::cos(m_aimPitch), std::sin(m_aimPitch), std::cos(m_aimYaw) * std::cos(m_aimPitch)};
    // (r = up x d normalised: the original's x column; our view's x is its negative, our z the aim's negative)
    float r[3]{d[2], 0, -d[0]};
    const float rl = std::max(1e-6f, std::hypot(r[0], r[2]));
    r[0] /= rl, r[2] /= rl;
    const float u[3]{d[1] * r[2] - d[2] * r[1], d[2] * r[0] - d[0] * r[2], d[0] * r[1] - d[1] * r[0]};
    // (the pivot: the character's vtable +0x9c, FUN_00128230: its proxy's centre + Entity.Character.CamPosOffset
    // (0, 0.1, 0: the EBOOT default, RPCS3 ref/vt2) in her frame; the proxy's centre 0.85 m over her feet )
    const float pivot[3]{m_pos[0], m_pos[1] + kProxyCentre + (m_tuning && m_tuning->Has("Entity.Character.CamPosOffset") ? m_tuning->Vec3("Entity.Character.CamPosOffset")[1] : 0.1f), m_pos[2]};
    const float* o = m_shoulderOff;
    float eye[3], col[3];
    float colOff[3]{0.2f, 1.45f, -0.2f};
    float colRadius = 0.325f;
    if (m_tuning) {
        if (m_tuning->Has("Camera.Shoulder.ColOffset")) {
            const auto v = m_tuning->Vec3("Camera.Shoulder.ColOffset");
            std::copy(v.begin(), v.end(), colOff);
        }
        colRadius = m_tuning->Float("Camera.Shoulder.ColRadius", colRadius);
    }
    for (int k = 0; k < 3; ++k) {
        eye[k] = pivot[k] - r[k] * o[0] + u[k] * o[1] + d[k] * o[2];
        col[k] = m_pos[k] - r[k] * colOff[0] + u[k] * colOff[1] + d[k] * colOff[2];
    }
    float f = 1, n[3];
    if (SweepSphere(col, eye, colRadius, &f, n)) for (int k = 0; k < 3; ++k) eye[k] = col[k] + (eye[k] - col[k]) * f;
    // (our view: x right = -r, y up = u, z back = -d)
    const float m[16]{-r[0], -r[1], -r[2], 0, u[0], u[1], u[2], 0, -d[0], -d[1], -d[2], 0, eye[0], eye[1], eye[2], 1};
    std::copy(m, m + 16, out);
    *fov = m_shoulderFov;
}

// the spine twist (FUN_002ca150): the aim's turn from her facing, in the frame of the aim bone's grandparent, half on
// its parent and half on the aim bone (pose modifiers on the animation component)
void Player::aimTwist() {
    world::Entity* e = m_world ? m_world->Get(m_entity) : nullptr;
    if (!e || !e->skeleton) return;
    e->boneModelRotations.clear();
    if (m_shootState != 1 || m_shootDef.aimBone.empty()) return;
    const uint32_t h = ape::HashName(m_shootDef.aimBone);
    int b2 = -1;
    for (size_t b = 0; b < e->skeleton->bones.size(); ++b)
        if (ape::HashName(std::string(world::UnqualifiedBoneName(e->skeleton->bones[b]))) == h) b2 = int(b);
    if (b2 < 0) return;
    const int b1 = e->skeleton->parents[size_t(b2)];
    if (b1 < 0) return;
    const float yaw = std::remainder(m_aimYaw - m_yaw, 6.2831853f) * 0.5f, pitch = m_aimPitch * 0.5f;
    // (in her model frame: +z ahead, +y up; pitch up turns +z towards +y: about +x by -pitch)
    world::Mat4 rx;
    rx.at(1, 1) = std::cos(-pitch), rx.at(1, 2) = -std::sin(-pitch), rx.at(2, 1) = std::sin(-pitch), rx.at(2, 2) = std::cos(-pitch);
    const world::Mat4 rot = world::RotateY(yaw) * rx;
    e->boneModelRotations.push_back({size_t(b1), rot});
    e->boneModelRotations.push_back({size_t(b2), rot});
}

void Player::Impulse(const float v[3]) {
    for (int i = 0; i < 3; ++i) m_vel[i] += v[i];
    if (v[1] > 0 && m_grounded) m_grounded = false, m_mode = Mode::Air;
    m_speed = std::hypot(m_vel[0], m_vel[2]);
}

bphys::BodyId Player::EntityBody(const std::string& entity) const {
    const Player& owner = m_collisionOwner ? *m_collisionOwner : *this;
    const uint32_t key = ape::HashName(entity);
    for (const ColPartSet& set : owner.m_colParts)
        if (set.key == key && !set.parts.empty()) return set.parts.front().body;
    if (const auto it = owner.m_propBodies.find(key); it != owner.m_propBodies.end()) return it->second;
    return bphys::kNoBody;
}

bphys::BodyId Player::SupportBody() const {
    // (the standing proxy on the ground: not in the air, crawling, playing dead, on a climb path or hanging)
    if (!m_grounded || m_proxyMode != ProxyMode::Standing) return bphys::kNoBody;
    if (m_mode != Mode::Ground && m_mode != Mode::Action) return bphys::kNoBody;
    return m_groundBody;
}

// FUN_001be078's launch of the standing player (the springboard's half; its director's "activate" is the caller's)
void Player::Springboard(const Launch& l) {
    endGlide();
    m_superSpringFlight = false;
    for (int i = 0; i < 3; ++i) m_vel[i] = l.vel[i];
    m_speed = std::hypot(m_vel[0], m_vel[2]);
    // (the controller in the air: state 2; the machines' state 1, the jump: a fresh air state)
    m_grounded = false;
    m_mode = Mode::Air;
    m_airTime = m_fallTime = m_fallSpeed = 0;
    m_doubleJumped = m_hovering = m_hoverFalling = m_hoverOut = false;
    m_climbJump = false;
    m_land = 0;
    m_skidTime = -1;
    m_launch = l;
    m_launched = true;
    // FUN_002775a8(1.0, 0, ...) "Jump": the clip from its start, no blend
    m_clip.clear();
    play("Jump", false, 0.0f);
}

bool Player::HitVolume::Touches(const float p[3], float r) const {
    if (shape == AttackDef::Sphere) return std::hypot(p[0] - centre[0], p[1] - centre[1], p[2] - centre[2]) <= radius + r;
    if (shape == AttackDef::Capsule) {
        float ab[3], ap[3];
        for (int i = 0; i < 3; ++i) ab[i] = b[i] - a[i], ap[i] = p[i] - a[i];
        const float l2 = ab[0] * ab[0] + ab[1] * ab[1] + ab[2] * ab[2];
        const float t = l2 > 0 ? std::clamp((ap[0] * ab[0] + ap[1] * ab[1] + ap[2] * ab[2]) / l2, 0.0f, 1.0f) : 0.0f;
        return std::hypot(ap[0] - ab[0] * t, ap[1] - ab[1] * t, ap[2] - ab[2] * t) <= radius + r;
    }
    float d2 = 0;
    for (int k = 0; k < 3; ++k) {
        const float q = (p[0] - centre[0]) * axes[k][0] + (p[1] - centre[1]) * axes[k][1] + (p[2] - centre[2]) * axes[k][2];
        const float out = std::max(0.0f, std::fabs(q) - half[k]);
        d2 += out * out;
    }
    return d2 <= r * r;
}

float Player::HitVolume::Bound() const {
    if (shape == AttackDef::Sphere) return radius;
    if (shape == AttackDef::Capsule) return radius + std::hypot(b[0] - centre[0], b[1] - centre[1], b[2] - centre[2]);
    return std::hypot(half[0], half[1], half[2]);
}

bool Player::HitVolume::Touches(const bphys::Body& body) const {
    if (!body.shape) return false;
    // FUN_002d41f0 clips sphere contacts in phantom space using the authored arc and upper height.
    const auto withinSphereLimits = [&](const bphys::Vec3& position) {
        if (shape != AttackDef::Sphere || (sphereHalfAngle <= 0 && sphereHeightLimit <= 0)) return true;
        const bphys::Vec3 offset = position - v3(centre);
        if (sphereHeightLimit > 0 && dot(offset, v3(axes[1])) > sphereHeightLimit) return false;
        const float side = dot(offset, v3(axes[0]));
        const float forward = dot(offset, v3(axes[2]));
        constexpr float epsilon = 1e-5f;  // 0x2d41c4
        const float horizontal = std::hypot(side, forward);
        const float length = std::sqrt(dot(offset, offset));
        if (length < epsilon || horizontal < epsilon * length) return sphereHalfAngle >= 0;
        return std::atan2(std::fabs(side), forward) <= sphereHalfAngle;
    };
    const auto test = [&](const bphys::ConvexShape& attack, const bphys::Transform& pose) {
        if (!attack.aabb(pose, 0).overlaps(body.aabb)) return false;
        bphys::ContactPoint contact;
        if (body.shape->convex()) {
            const auto& collider = static_cast<const bphys::ConvexShape&>(*body.shape);
            return bphys::closestPoint(attack, pose, collider, body.xf, 0, contact) && withinSphereLimits(contact.position);
        }
        if (body.shape->type == bphys::ShapeType::Compound) {
            const auto& compound = static_cast<const bphys::CompoundShape&>(*body.shape);
            return std::any_of(compound.children.begin(), compound.children.end(), [&](const auto& child) {
                return child.shape && bphys::closestPoint(attack, pose, *child.shape, body.xf * child.local, 0, contact) &&
                       withinSphereLimits(contact.position);
            });
        }
        const auto& mesh = static_cast<const bphys::MeshShape&>(*body.shape);
        const bphys::Transform local = body.xf.inverse() * pose;
        bool touches = false;
        mesh.query(attack.aabb(local, 0), [&](uint32_t triangle) {
            if (!touches && bphys::closestPoint(attack, local, mesh.triangle(triangle), {}, 0, contact))
                touches = withinSphereLimits(body.xf.apply(contact.position));
        });
        return touches;
    };
    const bphys::Vec3 origin = v3(centre);
    if (shape == AttackDef::Sphere) return test(bphys::SphereShape(radius), {{}, origin});
    if (shape == AttackDef::Capsule)
        return test(bphys::CapsuleShape(v3(a) - origin, v3(b) - origin, radius), {{}, origin});
    world::Mat4 basis;
    for (int col = 0; col < 3; ++col)
        for (int row = 0; row < 3; ++row) basis.at(row, col) = axes[col][row];
    return test(bphys::BoxShape(v3(half), 0), {world::RigidQuat(basis), origin});
}

bool Player::HitProp(const std::string& entity, const HitVolume& volume) const {
    if (m_collisionOwner) return m_collisionOwner->HitProp(entity, volume);
    const auto found = m_propBodies.find(ape::HashName(entity));
    if (!m_phys || found == m_propBodies.end()) return false;
    const bphys::Body* body = m_phys->body(found->second);
    return body && volume.Touches(*body);
}

int Player::HitBody(bphys::BodyId id, const HitVolume& volume) const {
    if (m_collisionOwner) return m_collisionOwner->HitBody(id, volume);
    const bphys::Body* body = m_phys && id != bphys::kNoBody ? m_phys->body(id) : nullptr;
    return body ? volume.Touches(*body) : -1;
}

bool Player::HitColParts(const std::string& entity, const HitVolume& volume) const {
    if (m_collisionOwner) return m_collisionOwner->HitColParts(entity, volume);
    const auto set = std::find_if(m_colParts.begin(), m_colParts.end(),
                                  [&](const ColPartSet& parts) { return parts.name == entity; });
    if (!m_phys || set == m_colParts.end()) return false;
    return std::any_of(set->parts.begin(), set->parts.end(), [&](const auto& part) {
        const bphys::Body* body = m_phys->body(part.body);
        return body && volume.Touches(*body);
    });
}

bool Player::Hit(float centre[3], float* radius, float* damage) const {
    if (!m_hitNow) return false;
    std::copy(m_hitCentre, m_hitCentre + 3, centre);
    *radius = m_hitRadius;
    *damage = m_hitDamage;
    return true;
}

void Player::Act(const std::string& clip, float seconds, float faceYaw) {
    m_pickpocketTarget = -1;
    m_mode = Mode::Action;
    m_actionTime = 0;
    m_actionLen = seconds;
    m_yaw = faceYaw;
    m_speed = 0;
    m_vel[0] = m_vel[2] = 0;
    play(clip, false, 0.1f);
}

float Player::BeginPickpocket(const std::string& clip, int target) {
    world::Entity* e = m_world ? m_world->Get(m_entity) : nullptr;
    if (!e || !m_world->Get(target) || m_mode == Mode::Action) return 0;

    // FUN_0013e6f8 starts the pocket clip at normal speed with a 0.25 s blend.
    if (!m_world->PlayAnim(*e, clip, 1, 0.25f, world::EndState::Hold, false)) return 0;
    m_clip = clip;
    m_mode = Mode::Action;
    m_pickpocketTarget = target;
    m_actionTime = 0;
    m_actionLen = e->player.clip->duration / e->player.speed;
    m_speed = 0;
    m_vel[0] = m_vel[2] = 0;
    return m_actionLen;
}

bool Player::BeginArmReach(int target) {
    world::Entity* e = m_world ? m_world->Get(m_entity) : nullptr;
    if (!e || !m_world->Get(target) || m_mode == Mode::Action || !HasWheelchair()) return false;
    // (substate 0: "Idle" at a 0.25 s blend, FUN_002775a8)
    if (m_world->PlayAnim(*e, "Idle", 1, 0.25f, world::EndState::Loop, false) ||
        m_world->PlayAnim(*e, m_prefix + "_Idle", 1, 0.25f, world::EndState::Loop, false))
        m_clip = "Idle";
    m_mode = Mode::Action;
    m_pickpocketTarget = target;
    m_actionTime = 0;
    m_actionLen = std::numeric_limits<float>::infinity();
    m_armPick = true;
    m_speed = 0;
    m_vel[0] = m_vel[2] = 0;
    return true;
}

void Player::EndArmReach() {
    if (!m_armPick) return;
    m_armPick = false;
    if (m_mode == Mode::Action) m_actionLen = m_actionTime;   // (the state ends this frame)
}

// FUN_00254ca0: the wheelchair definition's arms (two h_0000fe3c: the root h_002678e2, the <bone>s, the h_04b529b7 slaves)
void Player::SetWheelchair(const ape::XmbNode& wheelchair) {
    world::Entity* e = m_world ? m_world->Get(m_entity) : nullptr;
    if (!wheelchair) {
        if (m_arms && e) e->postPose = nullptr;
        m_arms.reset();
        return;
    }
    m_arms = std::make_shared<WheelArms>();
    m_wheelchairName = wheelchair.GetString(ape::HashName("Name")) ? ape::HashName(wheelchair.GetString(ape::HashName("Name"))) : 0;
    m_wheelchairOn = true;
    static const uint32_t kArm = 0x0000fe3cu, kRoot = 0x002678e2u, kBone = ape::HashName("bone"), kSlave = 0x04b529b7u;
    static const uint32_t kName = ape::HashName("Name"), kParent = ape::HashName("Parent");
    for (auto a = wheelchair.FirstChild(); a && m_arms->def.size() < 2; a = a.NextSibling()) {
        if (a.NameHash() != kArm) continue;
        ArmDef d;
        for (auto b = a.FirstChild(); b; b = b.NextSibling()) {
            const char* n = b.GetString(kName);
            if (!n) continue;
            if (b.NameHash() == kRoot) d.root = n;
            else if (b.NameHash() == kBone) d.bones.push_back(n);
            else if (b.NameHash() == kSlave) {
                const char* parent = b.GetString(kParent);
                d.slaves.emplace_back(n, parent ? parent : "");
            }
        }
        m_arms->def.push_back(std::move(d));
    }
    if (m_tuning) {
        m_arms->fps = m_tuning->Float("EntityComp.Wheelchair.Arm.SolverFPS", 240.0f);
        m_arms->springL = m_tuning->Float("EntityComp.Wheelchair.Arm.SpringL", 500.0f);
        m_arms->springA = m_tuning->Float("EntityComp.Wheelchair.Arm.SpringA", 510.0f);
        m_arms->dampingW = m_tuning->Float("EntityComp.Wheelchair.Arm.DampingW", 0.0f);
        m_arms->lengthMax = m_tuning->Float("EntityComp.Wheelchair.Arm.BoneLengthMax", 1.5f);
    }
    if (e) e->postPose = [arms = m_arms](world::Entity& en) { solveArms(en, *arms); };
}

bool Player::EnableWheelchair(uint32_t component, bool enable) {
    if (!m_arms || !component || component != m_wheelchairName) return false;
    m_wheelchairOn = enable;
    world::Entity* e = m_world ? m_world->Get(m_entity) : nullptr;
    if (e) e->postPose = enable ? std::function<void(world::Entity&)>([arms = m_arms](world::Entity& en) { solveArms(en, *arms); }) : std::function<void(world::Entity&)>{};
    return true;
}

void Player::ArmRequest(int arm, bool on) {
    if (!m_arms || arm < 0 || arm > 1) return;
    m_arms->arm[arm].request += on ? 1 : -1;
}

void Player::SetArmTarget(int arm, const float at[3]) {
    if (!m_arms || arm < 0 || arm > 1 || !at) return;
    std::copy(at, at + 3, m_arms->arm[arm].point);
}

void Player::SetArmWeight(int arm, float weight, bool now) {
    if (!m_arms || arm < 0 || arm > 1) return;
    m_arms->arm[arm].target = weight;
    if (now) m_arms->arm[arm].weight = weight;
}

// FUN_002bcd90's arm part: the shared state over the RobotArms layer (FUN_002775a8 speed 1, blend 0.25) -- 0: a request
// starts Attack_BombDrop_ChargeUp (1); 1: no request or its end -> ChargeLoop, looped (2); 2: no request ->
// ChargeFinish (3); 3: its end -> 0 (and the request test again). Then each arm's weight eases (FUN_004a8458:
// EntityComp.Wheelchair.Arm.GainInterp, the 60 Hz steps of dt) to the asked weight in state 2, else to 0.
void Player::updateWheelchair(float dt) {
    if (!m_arms || m_arms->def.empty() || !m_wheelchairOn) return;
    world::Entity* e = m_world ? m_world->Get(m_entity) : nullptr;
    if (!e) return;
    WheelArms& a = *m_arms;
    if (!e->postPose) e->postPose = [arms = m_arms](world::Entity& en) { solveArms(en, *arms); };
    static const uint32_t kLayer = ape::HashName("RobotArms");
    const bool request = a.arm[0].request > 0 || a.arm[1].request > 0;
    const auto play = [&](const char* clip, bool loop) {
        m_world->PlayLayer(*e, kLayer, clip, 1.0f, 0.25f, loop ? world::EndState::Loop : world::EndState::Authored);
    };
    const auto done = [&] {
        const auto* layer = m_world->FindLayer(*e, kLayer);
        return !layer || !layer->player.clip || layer->player.done;
    };
    int& state = a.arm[0].state;
    const auto set = [&](int to) { a.arm[0].state = a.arm[1].state = to; };
    if (state == 3 && done()) set(0);
    if (state == 0) {
        if (request) play("Attack_BombDrop_ChargeUp", false), set(1);
    } else if (state == 1) {
        if (!request || done()) play("Attack_BombDrop_ChargeLoop", true), set(2);
    } else if (state == 2) {
        if (!request) play("Attack_BombDrop_ChargeFinish", false), set(3);
    }
    const float gain = m_tuning ? m_tuning->Float("EntityComp.Wheelchair.Arm.GainInterp", 0.15f) : 0.15f;
    float keep = 1.0f - gain;
    if (keep >= 0.0025f && keep <= 0.9975f) {
        const int steps = std::clamp(int(dt * 60.0f + 0.5f), 1, 6);
        keep = std::pow(float(int(keep * 400.0f)) / 400.0f, float(steps));   // (the table at 0x00aeb804)
    }
    for (auto& arm : a.arm) {
        const float to = arm.state == 2 ? arm.target : 0.0f;
        arm.weight = (to - arm.weight) * (1.0f - keep) + arm.weight;
    }
    a.dt = dt;
}

// FUN_002bf770 (a post-animation callback, FUN_0046b618, while an arm's weight is at least 1e-5), per arm, in the
// model space, from the animated pose each frame: the nodes (the root and the chain's bones) at their model positions,
// each with its rest length to the one before and its direction (the root: its x axis; a degenerate one: its own x
// axis); the target (the arm's point in the model space) between the chain's end and the point by the weight; then
// n * round(dt * SolverFPS) steps of h: the end pulled to the target (its acceleration (target - p) / h); each segment
// a linear spring along its direction ((projected length - rest) * SpringL * w, both ends) and an angular one
// (acos(dir_k-1 . dir_k) * length * SpringA * w along dir_k x axis, the axis dir_k-1 x dir_k or else dir_k-1 x the
// node before's z axis); the root held; p += a (1 - DampingW) h; each segment then re-aimed and its length capped at
// BoneLengthMax. The bones' frames: x the direction, z = x cross the previous y (normalized), y = z cross x, at the
// node; the slaves keep their transform relative to their master.
void Player::solveArms(world::Entity& e, WheelArms& a) {
    if (!e.skeleton || e.model.size() < e.skeleton->bones.size()) return;
    if (a.skeleton != e.skeleton) {
        auto index = [&](const std::string& name) {
            const uint32_t h = ape::HashName(name);
            for (size_t b = 0; b < e.skeleton->bones.size(); ++b)
                if (ape::HashName(std::string(world::UnqualifiedBoneName(e.skeleton->bones[b]))) == h) return int(b);
            return -1;
        };
        for (size_t i = 0; i < 2; ++i) {
            auto& arm = a.arm[i];
            arm.root = -1, arm.bones.clear(), arm.slaves.clear();
            if (i >= a.def.size()) continue;
            arm.root = index(a.def[i].root);
            for (const std::string& b : a.def[i].bones) arm.bones.push_back(index(b));
            for (const auto& [slave, master] : a.def[i].slaves) arm.slaves.emplace_back(index(slave), index(master));
            if (arm.root < 0 || std::find(arm.bones.begin(), arm.bones.end(), -1) != arm.bones.end()) arm.bones.clear();
        }
        a.skeleton = e.skeleton;
    }
    using V = std::array<float, 3>;
    const auto sub = [](const V& p, const V& q) { return V{p[0] - q[0], p[1] - q[1], p[2] - q[2]}; };
    const auto dot = [](const V& p, const V& q) { return p[0] * q[0] + p[1] * q[1] + p[2] * q[2]; };
    const auto cross = [](const V& p, const V& q) {
        return V{p[1] * q[2] - p[2] * q[1], p[2] * q[0] - p[0] * q[2], p[0] * q[1] - p[1] * q[0]};
    };
    const auto length = [&](const V& p) { return std::sqrt(dot(p, p)); };
    const auto col = [](const world::Mat4& m, int c) { return V{m.at(0, c), m.at(1, c), m.at(2, c)}; };
    const std::vector<world::Mat4> before = e.model;
    std::vector<char> moved(e.model.size(), 0);
    bool slaves = false;
    for (auto& arm : a.arm) {
        const size_t n = arm.bones.size();
        if (n == 0 || arm.weight < 1e-5f || a.dt <= 0) continue;
        const float w = arm.weight;
        std::vector<int> node{arm.root};
        node.insert(node.end(), arm.bones.begin(), arm.bones.end());
        std::vector<V> p(n + 1), dir(n + 1), acc(n + 1, V{0, 0, 0});
        std::vector<float> rest(n + 1, 0.0f), len(n + 1, 0.0f);
        for (size_t k = 0; k <= n; ++k) p[k] = col(e.model[size_t(node[k])], 3);
        dir[0] = col(e.model[size_t(node[0])], 0);
        for (size_t k = 1; k <= n; ++k) {
            const V d = sub(p[k], p[k - 1]);
            rest[k] = length(d);
            if (rest[k] >= 1e-5f) dir[k] = V{d[0] / rest[k], d[1] / rest[k], d[2] / rest[k]};
            else dir[k] = col(e.model[size_t(node[k])], 0);
        }
        // the target: the world point in the model space, between the chain's end and it by the weight
        const V world = e.world.inverse().point(V{arm.point[0], arm.point[1], arm.point[2]});
        V target;
        for (int i = 0; i < 3; ++i) target[size_t(i)] = p[n][size_t(i)] * (1 - w) + world[size_t(i)] * w;
        const int steps = int(n) * int(a.dt * a.fps + 0.5f);
        const float h = steps > 0 ? a.dt / float(steps) : 0;
        for (int s = 0; s < steps; ++s) {
            for (int i = 0; i < 3; ++i) acc[n][size_t(i)] = (target[size_t(i)] - p[n][size_t(i)]) * (1.0f / h);
            for (size_t k = 1; k <= n; ++k) {
                const float f = (dot(sub(p[k], p[k - 1]), dir[k]) - rest[k]) * a.springL * w;
                for (int i = 0; i < 3; ++i) {
                    acc[k - 1][size_t(i)] += f * dir[k][size_t(i)];
                    acc[k][size_t(i)] -= f * dir[k][size_t(i)];
                }
                const float angle = std::acos(std::clamp(dot(dir[k - 1], dir[k]), -1.0f, 1.0f));
                V axis = cross(dir[k - 1], dir[k]);
                const float al = length(axis);
                if (al >= 1e-5f) axis = V{axis[0] / al, axis[1] / al, axis[2] / al};
                else {
                    axis = cross(dir[k - 1], col(e.model[size_t(node[k - 1])], 2));
                    const float l2 = length(axis);
                    if (l2 > 0) axis = V{axis[0] / l2, axis[1] / l2, axis[2] / l2};
                }
                const V t = cross(dir[k], axis);
                const float g = angle * len[k] * a.springA * w;
                for (int i = 0; i < 3; ++i) acc[k][size_t(i)] += t[size_t(i)] * g;
            }
            acc[0] = V{0, 0, 0};
            for (size_t k = 0; k <= n; ++k) {
                for (int i = 0; i < 3; ++i) p[k][size_t(i)] += acc[k][size_t(i)] * (1.0f - a.dampingW) * h;
                acc[k] = V{0, 0, 0};
            }
            for (size_t k = 1; k <= n; ++k) {
                V d = sub(p[k], p[k - 1]);
                const float l = length(d);
                if (l >= 1e-5f) d = V{d[0] / l, d[1] / l, d[2] / l};
                dir[k] = d;
                len[k] = std::min(l, a.lengthMax);
                for (int i = 0; i < 3; ++i) p[k][size_t(i)] = p[k - 1][size_t(i)] + d[size_t(i)] * len[k];
            }
        }
        // the bones' frames
        V prevY = col(e.model[size_t(node[0])], 1);
        for (size_t k = 1; k <= n; ++k) {
            const V x = dir[k];
            V z = cross(x, prevY);
            const float zl = length(z);
            if (zl > 0) z = V{z[0] / zl, z[1] / zl, z[2] / zl};
            const V y = cross(z, x);
            world::Mat4& m = e.model[size_t(node[k])];
            for (int i = 0; i < 3; ++i) {
                m.at(i, 0) = x[size_t(i)], m.at(i, 1) = y[size_t(i)], m.at(i, 2) = z[size_t(i)], m.at(i, 3) = p[k][size_t(i)];
                m.at(3, i) = 0;
            }
            m.at(3, 3) = 1;
            moved[size_t(node[k])] = 1;
            prevY = y;
        }
        slaves |= !arm.slaves.empty();
    }
    if (!slaves && std::find(moved.begin(), moved.end(), 1) == moved.end()) return;
    // the slaves: their transform relative to their master kept
    for (auto& arm : a.arm) {
        if (arm.bones.empty() || arm.weight < 1e-5f) continue;
        for (const auto& [slave, master] : arm.slaves) {
            if (slave < 0 || master < 0) continue;
            e.model[size_t(slave)] = e.model[size_t(master)] * (before[size_t(master)].inverseAffine() * before[size_t(slave)]);
            moved[size_t(slave)] = 1;
        }
    }
    // (the bones under a moved one keep their animated local transform: FUN_0057e950 from the locals)
    for (size_t i = 0; i < e.model.size() && i < e.skeleton->parents.size(); ++i) {
        const int parent = e.skeleton->parents[i];
        if (parent < 0 || size_t(parent) >= i || !moved[size_t(parent)] || moved[i]) continue;
        e.model[i] = e.model[size_t(parent)] * (before[size_t(parent)].inverseAffine() * before[i]);
        moved[i] = 1;
    }
}

float Player::PlayAction(const std::string& clip, float faceYaw, float blend) {
    world::Entity* e = m_world ? m_world->Get(m_entity) : nullptr;
    if (!e || !m_world->PlayAnim(*e, clip, 1, blend, world::EndState::Hold, false) || !e->player.clip) return 0;
    m_clip = clip;
    m_mode = Mode::Action;
    m_pickpocketTarget = -1;
    m_actionTime = 0;
    m_actionLen = e->player.clip->duration / std::max(1e-3f, e->player.speed);
    m_yaw = faceYaw;
    m_speed = 0;
    m_vel[0] = m_vel[2] = 0;
    return m_actionLen;
}

bool Player::HoldAction(const std::string& clip, float yaw, float blend) {
    world::Entity* e = m_world ? m_world->Get(m_entity) : nullptr;
    if (!e) return false;
    // (the state change ends an attack in progress: the sneak attack's follow-through when Square comes in it)
    if (m_fight.Attacking()) m_fight.Cancel();
    clearCombatAnimation();
    if (!m_world->PlayAnim(*e, clip, 1, blend, world::EndState::Hold, false) || !e->player.clip) return false;
    m_clip = clip;
    m_mode = Mode::Action;
    m_pickpocketTarget = -1;
    m_actionTime = 0;
    m_actionLen = std::numeric_limits<float>::infinity();
    m_speed = 0;
    m_vel[0] = m_vel[2] = 0;
    SetActionYaw(yaw);
    return true;
}

void Player::SetActionYaw(float yaw) {
    m_yaw = yaw;
    if (world::Entity* e = m_world ? m_world->Get(m_entity) : nullptr)
        m_world->SetTransform(*e, world::Translate({m_pos[0], m_pos[1], m_pos[2]}) * world::RotateY(m_yaw));
    if (m_phys) syncProxy();
}

void Player::EndAction(float yaw) {
    if (m_mode != Mode::Action) return;
    SetActionYaw(yaw);
    m_mode = m_grounded ? Mode::Ground : Mode::Air;
    m_clip.clear();
    m_actionLen = m_actionTime;
}

bool Player::ActionClipDone() const {
    const world::Entity* e = m_world ? m_world->Get(m_entity) : nullptr;
    return !e || !e->player.clip || e->player.done || e->player.time >= e->player.clip->duration - 1e-4f;
}

void Player::SetCarryAnimSet(bool on) {
    world::Entity* e = m_world ? m_world->Get(m_entity) : nullptr;
    if (!e) return;
    if (on && !m_carryBaseAnimSet) {
        if (const world::AnimSet* set = m_world->FindAnimSet(m_prefix + "_Carry")) {
            m_carryBaseAnimSet = e->animSet;
            e->animSet = set;
            if (m_mode != Mode::Action) m_clip.clear();
        }
    } else if (!on && m_carryBaseAnimSet) {
        e->animSet = m_carryBaseAnimSet, m_carryBaseAnimSet = nullptr;
        if (m_mode != Mode::Action) m_clip.clear();
    }
}

void Player::SetTargeting(const ape::XmbNode& targeting) {
    m_targetChannels.clear();
    std::fill(m_targetOffset, m_targetOffset + 3, 0.0f);
    if (!targeting) return;
    const float zero[3]{0, 0, 0};
    targeting.GetVec3(ape::HashName("OffsetPos"), m_targetOffset, zero);
    // FUN_0026f2d0: each channel's Angle, radius, MaxTargets and Weighting
    for (auto c = targeting.FirstChild(); c; c = c.NextSibling()) {
        world::VisualTargeting ch;
        c.GetFloat(ape::HashName("Angle"), &ch.angleDegrees, ch.angleDegrees);
        c.GetFloat(ape::HashName("radius"), &ch.radius, ch.radius);
        c.GetFloat(ape::HashName("Weighting"), &ch.angleWeight, ch.angleWeight);
        int32_t n = 0;
        c.GetInt(ape::HashName("MaxTargets"), &n, 0);
        ch.maxTargets = n;
        m_targetChannels[c.NameHash()] = ch;
    }
}

bool Player::Damage(float amount, const float from[3], DamageType type) {
    if (m_invulnerable > 0 || m_mode == Mode::Dead || amount <= 0) return false;
    // FUN_00125a80 returns before any damage while FUN_0074b620 is set: the entity's +0xac bit 1, which its
    // vf 0xb0(1) sets (FUN_00124598 for characters, base FUN_000db0c0) when an IGC sequence's scope takes it
    // (FUN_0042c328) and the scope's release (FUN_0042aee8) clears
    if (m_scriptHeld) return false;
    // FUN_00125a80: a player character (+0xb8 bit 0) whose profile has the IncreaseDefense modifier on
    // (FUN_00465e80(.., 4): SafeTreasureE's ability) takes amount - amount x
    // Game.Player.Ability.IncreaseDefense.PercentDamageScaled (DAT_01039a50, registered default 0.5, not in the
    // tuning file). Not a difficulty: Sly 4 has none; without the treasure the hit is taken as it is
    if (progress::Modifier(progress::ModifierIndex("IncreaseDefense")))
        amount -= amount * (m_tuning ? m_tuning->Float("Game.Player.Ability.IncreaseDefense.PercentDamageScaled", 0.5f) : 0.5f);
    if (amount <= 0) return false;
    ++m_hurts;
    // (the samurai armor: "Simply wear the Samurai Costume to be impervious to fire.")
    if (type == DamageType::Fire && m_kind == Kind::Samurai) return false;
    m_fight.Cancel();
    clearCombatAnimation();
    m_health = std::max(0.0f, m_health - amount);
    m_flashTime = 0, m_flashType = type;   // (the reaction's outline flash, updateOutline)
    m_invulnerable = m_tuning ? m_tuning->Float("Entity.Character.React.InvulnerableTime", 1.5f) : 1.5f;
    const DamageReaction& reaction = m_damageReactions[static_cast<size_t>(type)];
    if (reaction.hit)
        reaction.hit.GetFloat(ape::HashName("TimeInvuln"), &m_invulnerable, m_invulnerable);
    const bool onGround = m_grounded;
    auto reactionClip = [&](const ape::XmbNode& record) {
        if (!record) return false;
        const char* clip = record.GetString(onGround ? 0xf7b7d48cu : ape::HashName("AnimAir"));
        return clip && *clip && play(clip, false, 0.1f);
    };
    // (a knock back away from the hit; off a climb path)
    float dx = m_pos[0] - from[0], dz = m_pos[2] - from[2];
    const float l = std::hypot(dx, dz);
    if (l > 1e-3f) dx /= l, dz /= l;
    if (m_health <= 0) {
        m_mode = Mode::Dead;
        m_deathReactionDuration = 0;
        m_deathFreeze = false;
        if (reaction.death) reaction.death.GetBool(ape::HashName("Freeze"), &m_deathFreeze, false);
        m_climb = -1;
        // (a hit from ahead throws him back: <Actor>_Death_Backward, else _Death_Forward; Murray rolls over:
        // Murray_Death_Ground_Roll, RPCS3 death10)
        const float fx = std::sin(m_yaw), fz = std::cos(m_yaw);
        const bool ahead = l > 1e-3f && (-dx * fx - dz * fz) > 0;
        const bool reacting = reactionClip(reaction.death) || (m_kind == Kind::Murray
            ? play("Murray_Death_Ground_Roll", false, 0.1f)
            : play(m_prefix + (ahead ? "_Death_Backward" : "_Death_Forward"), false, 0.1f) ||
              play(m_prefix + "_Death_Forward", false, 0.1f));
        if (reacting) {
            const world::AnimPlayer& anim = m_world->Get(m_entity)->player;
            if (anim.clip && anim.speed > 0) m_deathReactionDuration = anim.clip->duration / anim.speed;
        }
        return true;
    }
    // a typed reaction (fire / electric / poison / ice: Sly_ReactPoison TimeMax 0.5, no KnockUp / Knockback)
    // throws nobody: on the ground FUN_00134bb8's substate 0 holds the react for the record's TimeMax (+0x38; below 0
    // the clip's length over its speed), the clip (Damage_Poison: the cough) playing, then back to the ground state
    float knockUp = 0;
    if (type != DamageType::Impact && reaction.hit) reaction.hit.GetFloat(ape::HashName("KnockUp"), &knockUp, 0.0f);
    if (type != DamageType::Impact && reaction.hit && knockUp <= 0 && m_grounded &&
        m_mode != Mode::Climb && m_mode != Mode::Approach && m_mode != Mode::Hang) {
        float hold = 0;
        reaction.hit.GetFloat(ape::HashName("TimeMax"), &hold, 0.0f);
        m_speed = 0;
        m_vel[0] = m_vel[1] = m_vel[2] = 0;
        const bool clip = reactionClip(reaction.hit);
        if (hold < 0 && clip) {
            const world::AnimPlayer& anim = m_world->Get(m_entity)->player;
            hold = anim.clip && anim.speed > 0 ? anim.clip->duration / anim.speed : 0;
        }
        m_pickpocketTarget = -1;
        m_mode = Mode::Action;
        m_actionTime = 0;
        m_actionLen = std::max(0.0f, hold);
        m_reactFx = type;
        return true;
    }
    if (m_mode == Mode::Climb || m_mode == Mode::Approach || m_mode == Mode::Hang) {
        const float dir[3]{dx * 3, 0, dz * 3};
        detach(3.0f, dir);
    } else if (m_grounded) {
        m_speed = 0;
        m_vel[0] = dx * 4, m_vel[2] = dz * 4, m_vel[1] = 4;
        m_grounded = false;
        m_mode = Mode::Air;
    }
    if (!reactionClip(reaction.hit) && !play(m_prefix + "_Damage_Light_F", false, 0.05f))
        play("Damage_Light_F", false, 0.05f);
    return true;
}

// FUN_001305c0 / FUN_00134bb8 / FUN_0011fff0: a player's outline. Each frame the target (vf 78, FUN_00120338) is
// Entity.Character.Outline.ColorPoison while poisoned (+0xb8 bit 0x40), else the entity's own colour (+0x8c: its def's
// OutlineColor), at 7.25; during a reaction's first Outline.DamageTime (0.4 s, RPCS3 g1) both the colour and the target
// are set at once to ColorDamage / ColorPoison / ColorIce by the hit's type, at Outline.WidthDamage (10.875). The colour
// and width then move toward the target by 1 - (1 - Outline.Interp)^frames (FUN_004a83a0: the 60-Hz frames of the
// step, 1..6; Interp 0.0075), the bytes truncated as the original's. RPCS3 g1: Murray (0x30 0x19 0x19) hit: 0xda2020 at
// 10.875, back to his colour over seconds; in the rats' gas 0x5a8d22.
void Player::updateOutline(float dt) {
    world::Entity* e = m_world ? m_world->Get(m_entity) : nullptr;
    if (!e) return;
    static constexpr uint8_t kPoison[4]{0x5a, 0x8d, 0x22, 0xff}, kDamage[4]{0xda, 0x20, 0x20, 0xff}, kIce[4]{0xa0, 0xa8, 0xe0, 0xff};
    if (!m_outlineInit) {
        // (+0x8c: the definition's OutlineColor, through its FROM chain, default 0x191919ff: FUN_0011bd90 def +0xb8)
        const uint8_t grey[4]{25, 25, 25, 255};
        std::copy(grey, grey + 4, m_ownOutline);
        for (const world::EntityDef* d = e->def; d && d->node;) {
            uint8_t rgba[4];
            if (d->node.GetColour(ape::HashName("OutlineColor"), rgba, grey) == 0) {
                std::copy(rgba, rgba + 4, m_ownOutline);
                break;
            }
            const char* from = d->node.GetString("FROM");
            const world::EntityDef* next = from && *from ? m_world->Def(from) : nullptr;
            if (next == e->def) break;
            d = next;
        }
        std::copy(m_ownOutline, m_ownOutline + 4, m_outline), m_outlineWidth = 7.25f, m_outlineInit = true;
    }
    const uint8_t* own = m_ownOutline;
    const auto tuned = [&](const char* key, float def) { return m_tuning ? m_tuning->Float(key, def) : def; };
    uint8_t target[4];
    std::copy(Poisoned() ? kPoison : own, (Poisoned() ? kPoison : own) + 4, target);
    float width = 7.25f;
    if (m_flashTime >= 0) {
        if (m_flashTime < tuned("Entity.Character.Outline.DamageTime", 0.4f) && m_mode != Mode::Dead) {
            const uint8_t* c = m_flashType == DamageType::Poison ? kPoison : m_flashType == DamageType::Ice ? kIce : kDamage;
            std::copy(c, c + 4, target);
            std::copy(c, c + 4, m_outline);
            width = m_outlineWidth = tuned("Entity.Character.Outline.WidthDamage", 10.875f);
            m_flashTime += dt;
        } else {
            m_flashTime = -1;
        }
    }
    const int frames = std::clamp(int(dt * 60.0f + 0.5f), 1, 6);
    const float t = 1.0f - std::pow(1.0f - tuned("Entity.Character.Outline.Interp", 0.0075f), float(frames));
    for (int k = 0; k < 4; ++k) {
        const float cur = float(m_outline[k]) * 0.003921569f;
        m_outline[k] = uint8_t(unsigned(((float(target[k]) * 0.003921569f - cur) * t + cur) * 255.0f));
    }
    m_outlineWidth += (width - m_outlineWidth) * t;
    e->outlineSet = true;
    std::copy(m_outline, m_outline + 4, e->outline);
    e->outlineWidth = m_outlineWidth;
}

bool Player::EnvironmentDamage(float amount, const float from[3], DamageType type) {
    if (m_invulnerable > 0 || m_mode == Mode::Dead || amount <= 0) return false;
    const auto tuned = [&](const char* key, float def) { return m_tuning ? m_tuning->Float(key, def) : def; };
    const float environment = tuned("Entity.Character.Damage.Environment", 1.0f);
    float scalar = environment;
    if (type == DamageType::Electric) scalar = tuned("Entity.Character.Damage.Environment.Electric", 1.0f);
    else if (type == DamageType::Fire) scalar = tuned("Entity.Character.Damage.Environment.Fire", 1.0f);
    const float ratio = tuned("Entity.Character.PoisonDamageRatio", 0.25f);
    if (type == DamageType::Poison) {
        // (FUN_00125a80's kind 3 "Poison": [0x6e] = PoisonDuration, [0x6f] = amount x Environment x (1 - ratio) /
        // PoisonDuration, +0xb8 |= 0x40; only when the hit is taken: not while invulnerable)
        scalar *= ratio;
        const float duration = tuned("Entity.Character.Damage.Environment.PoisonDuration", 3.0f);
        if (duration > 0) m_poisonTime = duration, m_poisonRate = amount * environment * (1.0f - ratio) / duration;
    }
    return Damage(amount * scalar, from, type);
}

bool Player::TakeRejectedRewind() {
    const bool rejected = m_rewindRejected;
    m_rewindRejected = false;
    return rejected;
}

void Player::Rewind(float delay, bool force) {
    if (delay > 0) {
        m_rewindDelay = delay;
        m_rewindForced = force;
        return;
    }
    m_rewindDelay = 0;
    const float d[3]{m_safe[0] - m_pos[0], m_safe[1] - m_pos[1], m_safe[2] - m_pos[2]};
    const float limit = m_tuning ? m_tuning->Float("Entity.Character.React.Rewind.DistMax", 25.0f) : 25.0f;
    // FUN_00134bb8 rejects a rewind at DistMax unless the request carries ForceRewind.
    if (!force && std::hypot(d[0], d[1], d[2]) >= limit) {
        m_rewindRejected = true;
        return;
    }
    std::copy(m_pos, m_pos + 3, m_rewindFrom);
    for (float& v : m_vel) v = 0;
    m_speed = 0;
    m_grounded = false;
    m_mode = Mode::Air;
    m_climb = -1;
    m_rewindT = 0;
    // (R1) the original's flight (FUN_00134bb8): d = safe - here; quick = at most QuickDist across; the rise
    // speed takes the arc Overshoot over the safe ground, vy = sqrt(max(0, -2 g (dy + Overshoot))); the flight time is
    // the later root of g t^2 / 2 + vy t - dy = 0 (else Time[quick]), at least Time[2] (then vy = dy / t - g t / 2);
    // across at d / t. g: the character's gravity (Havok.Default.Gravity x EntityComp.Physics.GravityScalar)
    const int quick = std::hypot(d[0], d[2]) <= kRewindQuickDist ? 1 : 0;
    const float g = m_tuning ? m_tuning->Float("Havok.Default.Gravity", -9.8f) * m_tuning->Float("EntityComp.Physics.GravityScalar", 2.25f) : -22.05f;
    float vy = std::sqrt(std::max(0.0f, -2.0f * g * (d[1] + std::max(0.0f, kRewindOvershoot[quick]))));
    float t = kRewindTime[quick];
    // (FUN_004a2630: the roots of a t^2 + b t + c, ascending; the flight takes the last)
    const float a = 0.5f * g, b = vy, c = -d[1], disc = b * b - 4 * a * c;
    if (std::fabs(a) > 1e-6f && disc >= 0) t = std::max((-b + std::sqrt(disc)) / (2 * a), (-b - std::sqrt(disc)) / (2 * a));
    if (t < kRewindTime[2]) t = kRewindTime[2], vy = d[1] / t - 0.5f * g * t;
    m_rewindVel[0] = d[0] / t, m_rewindVel[1] = vy, m_rewindVel[2] = d[2] / t;
    m_rewindTime = t, m_rewindG = g;
    play(m_prefix + "_Fall", true, 0.1f);
}

// ---------------------------------------------------------------- animation
bool Player::play(const std::string& clip, bool loop, float blend, float speed) {
    world::Entity* e = m_world ? m_world->Get(m_entity) : nullptr;
    if (!e) return false;
    if (clip == m_clip) return true;
    if (!m_world->PlayAnim(*e, clip, speed, blend, loop ? world::EndState::Loop : world::EndState::Hold, false)) {
        static const bool debug = std::getenv("SLY4_ANIM_DEBUG") != nullptr;
        if (debug) std::fprintf(stderr, "player clip %s: not found\n", clip.c_str());
        return false;
    }
    m_clip = clip;
    return true;
}

// FUN_00149b08: the fall state's Fall_Long substate (its time past Air.FallLongTimeMin, or falling faster than
// Air.FallLongVelMin; FUN_0019fed0's defaults 3.0 / 20.0)
bool Player::fallLong() const {
    // the jump state's bit 30 (a springboard's h_7d0d427b) keeps FUN_00149b08 from Fall_Long
    if (launchNoControl()) return false;
    const float timeMin = m_tuning ? m_tuning->Float("Entity.Character.Move.Air.FallLongTimeMin", 3.0f) : 3.0f;
    const float velMin = m_tuning ? m_tuning->Float("Entity.Character.Move.Air.FallLongVelMin", 20.0f) : 20.0f;
    return m_fallTime >= timeMin || m_fallSpeed >= velMin;
}

void Player::animate(const PlayerInput& in) {
    world::Entity* e = m_world->Get(m_entity);
    if (!e) return;
    const float speed = std::hypot(m_vel[0], m_vel[2]);
    // (a landing this frame: only the ground selection below plays it)
    const bool landed = m_land == 1;
    if (landed) m_land = 0;
    if (m_mode == Mode::Climb && m_climb >= 0) {
        const ClimbPath& c = m_climbs->Path(m_climb);
        const std::string base = std::string("Attach_") +
            (c.type == ClimbType::Track ? "Grind" : ClimbTypeName(c.type));
        // Play the type's landing clip before its idle or movement loop.
        const bool landing = e->player.clip && !e->player.done &&
            (m_clip == base + "_Land" || (c.type == ClimbType::Sidle && m_clip == "Attach_Sidle_Start")) &&
            (c.type != ClimbType::Pole || m_poleLand);
        if (!landing && !m_superCharging) {
            switch (c.type) {
                case ClimbType::Pole: {
                    const float travel = std::fabs(m_climbSpeed);
                    if (travel <= 0.2f) {
                        play("Attach_Pole_Idle", true);
                        break;
                    }
                    const float nominal = m_tuning->Float("Entity.Character.Move.Climb.Pole.AnimSpeed", 2.25f);
                    if (play(m_climbSpeed > 0 ? "Attach_Pole_Climb_Up" : "Attach_Pole_Climb_Down", true) && nominal > 0)
                        e->player.speed = travel / nominal;
                    break;
                }
                case ClimbType::Rail: {
                    const float travel = std::fabs(m_climbSpeed);
                    const float walk = m_tuning->Float("Entity.Character.Move.Climb.Rail.SpeedMaxWalk", 4.25f);
                    const float run = m_tuning->Float("Entity.Character.Move.Climb.Rail.SpeedMaxRun", 5.5f);
                    if (travel <= 0.01f) {
                        play("Attach_Rail_Idle", true);
                        break;
                    }
                    const char* gait = travel > run ? "Sprint" : travel > walk ? "Run" : "Walk";
                    const std::string key = std::string("Entity.Character.Move.Climb.Rail.AnimSpeed") + gait;
                    const float nominal = m_tuning->Float(key.c_str(), travel > run ? 9.0f : travel > walk ? 5.5f : 2.5f);
                    if (play(std::string("Attach_Rail_") + gait, true) && nominal > 0) e->player.speed = travel / nominal;
                    break;
                }
                case ClimbType::Sidle: break;
                case ClimbType::Swing: break;
                case ClimbType::Grind:
                    play(m_climbSpeed * m_grindFacing < 0 ? "Attach_Grind_Reverse" : "Attach_Grind_Idle", true);
                    break;
                case ClimbType::Track:
                    if (!m_trackHopping) play("Attach_Grind_Idle", true);
                    break;
                case ClimbType::Spring:
                    if (!m_superSpringCharging && play("Attach_Spring_Charge", false, 0.25f, 0) && e->player.clip)
                        e->player.time = e->player.clip->duration * m_springCharge;
                    break;
                case ClimbType::Zipline: {
                    const float folded = std::asin(std::sin(m_ziplineRoll));
                    const float max = m_tuning->Float("Entity.Character.Move.Climb.Zipline.SwingAnimAngleMax", 60.0f) * kPi / 180.0f;
                    const float phase = std::clamp(0.5f + folded / (2 * std::max(0.001f, max)), 0.0f, 1.0f);
                    if (play("Attach_Zipline_L_to_R", false, 0.25f, 0) && e->player.clip)
                        e->player.time = e->player.clip->duration * phase;
                    break;
                }
                default: play(base + "_Idle", true); break;
            }
        }
    } else if (m_mode == Mode::Approach) {
        if (e->player.done && e->animSet) {
            const std::string loop = std::string("Attach_") + ClimbTypeName(m_climbs->Path(m_climb).type) + "_ApproachLoop";
            const auto* clip = e->animSet->Find(ape::HashName(loop));
            if (clip && !clip->anims.empty() && !clip->anims.front().first.empty()) play(loop, true, 0.25f);
        }
    } else if (m_mode == Mode::Air && m_glideTime >= 0) {
        if (m_clip == "Glide_Start" && e->player.clip && !e->player.done &&
            m_glideTime < m_tuning->Float("Entity.Character.Move.Air.Glide.StartTimeMax", 0.5f))
            return;
        const float angle = m_tuning->Float("Entity.Character.Move.Air.Glide.TurnAngleMin", 10.0f) * kPi / 180.0f;
        const std::string clip = std::fabs(m_glideTurn) < angle ? "Glide_Loop" :
            m_glideTurn < 0 ? "Glide_Loop_R" : "Glide_Loop_L";
        if (m_clip != clip && play(clip, true, 0.25f)) {
            if (auto* glider = m_world->Get(m_glider))
                m_world->PlayAnim(*glider, m_prefix + "Glider_" + clip, 1, 0.25f, world::EndState::Loop, false);
        }
    } else if (m_mode == Mode::Hang || m_arcTime > 0 || (m_grounded && m_skidTime >= 0) ||
               (e->player.clip && !e->player.done && ((m_climbJump && m_clip.ends_with("_Jump")) ||
                (!m_grounded && !m_hovering && m_clip == "Jump_Double")))) {
        // The hang state and the jump-off clip control their own animation.
    } else if (m_mode == Mode::Action || m_mode == Mode::Dead || m_mode == Mode::Crawl || m_mode == Mode::PlayDead) {
        // These states select their own clips.
    } else if (m_fight.Attacking() && !combatLayer(*m_fight.Current())) {
        // Full-body combat owns the base clip.
    } else if (m_phase && !m_shotLayer && m_shotAtk) {
        // (a shot whose clips play on the base: game/shooting)
    } else if (m_shootState == 1 && m_grounded) {
        // the aim's gait from the "%s_Shoot" AnimSet: Idle, Aim_Walk_ / Aim_Run_ F B L R by the move's
        // direction against her facing (Ground.StrafeAnalogDeg: within it of ahead / behind F / B, else the side)
        std::string clip = "Idle";
        if (speed > 0.2f) {
            const float rel = std::remainder(std::atan2(m_vel[0], m_vel[2]) - m_yaw, 6.2831853f);
            const float strafe = (m_tuning ? m_tuning->Float("Entity.Character.Move.Ground.StrafeAnalogDeg", 60.0f) : 60.0f) * 0.017453292f * 0.5f;
            const char* dir = std::fabs(rel) <= strafe ? "F" : std::fabs(rel) >= 3.14159265f - strafe ? "B" : rel > 0 ? "L" : "R";
            clip = std::string(speed > 4.0f ? "Aim_Run_" : "Aim_Walk_") + dir;
        }
        play(clip, clip != "Idle" || true, 0.15f);
    } else {
        // the land state FUN_0013bf08 on the landing: substate 1 (after Fall_Long) Land_Hard, else by the gait the
        // landing kept (its +0x294 / +0x292 / +0x291 move bits against the def's gait speeds +0x108 / +0x104 / +0x100;
        // here the gait tiers below) Land_Sprint / Land_Run / Land_Walk / Land; it holds until the clip ends, or past
        // Move.Ground.LandTimeMin (x: a landing, y: a hard one; FUN_0019fed0's defaults 3.0 / 0.275) with the stick held
        if (m_grounded && landed) {
            std::string land = "Land";
            if (m_landHard) land = "Land_Hard";
            else if (speed > 7.5f) land = "Land_Sprint";
            else if (speed > 4.0f) land = "Land_Run";
            else if (speed > 0.2f) land = "Land_Walk";
            if (play(land, false, 0.25f) || (m_landHard && play(land = "Land", false, 0.25f))) m_land = 2, m_landClip = land;
        }
        if (m_land == 2) {
            constexpr const char* kLandTimeMin = "Entity.Character.Move.Ground.LandTimeMin";
            const bool tuned = m_tuning && m_tuning->Has(kLandTimeMin);
            const float landMin = tuned ? m_tuning->Vec3(kLandTimeMin)[m_landHard ? 1 : 0] : m_landHard ? 0.275f : 3.0f;
            const bool moving = std::hypot(in.moveX, in.moveY) > 0.2f || in.jump;
            if (!m_grounded || m_clip != m_landClip || !e->player.clip || e->player.done || (m_groundTime >= landMin && moving))
                m_land = 0;
        }
        std::string clip;
        if (m_land == 2) {
            // (the landing clip plays on)
        } else if (!m_grounded) {
            if (m_hovering) clip = "Hover_Loop";
            else if (m_vel[1] > 0) clip = m_doubleJumped ? "Jump_Double" : "Jump";
            else clip = fallLong() && (play("Fall_Long", true) || play(m_prefix + "_Fall_Long", true)) ? "Fall_Long" : "Fall";
        } else if (in.sneak && SlyLike()) clip = speed > 0.2f ? m_prefix + "_Sneak_Walk" : m_prefix + "_Sneak_Idle";
        else if (speed > 7.5f) clip = "Sprint";
        else if (speed > 4.0f) clip = "Run";
        else if (speed > 0.2f) clip = "Walk";
        else clip = "Idle";
        const bool loop = clip != "Jump" && clip != "Jump_Double";
        if (clip.empty() || clip == "Fall_Long") {
        } else if (!play(clip, loop) && clip.find('_') == std::string::npos) play(m_prefix + "_" + clip, loop);
    }
    auto transform = world::Translate({m_pos[0], m_pos[1], m_pos[2]}) * world::RotateY(m_yaw);
    // the jump state ends with the air (landing, a climb path, an action): its springboard flags go with it
    if (m_launched && m_mode != Mode::Air) m_launched = false, m_orientPitch = 0;
    if (m_orientPitch != 0) {
        // (the forward axis raised by the pitch: about the character's x)
        world::Mat4 tilt;
        const float c = std::cos(m_orientPitch), sn = std::sin(m_orientPitch);
        tilt.at(1, 1) = c, tilt.at(1, 2) = sn, tilt.at(2, 1) = -sn, tilt.at(2, 2) = c;
        transform = transform * tilt;
    }
    const auto* path = m_mode == Mode::Climb && m_climb >= 0 ? &m_climbs->Path(m_climb) : nullptr;
    if (path && (path->type == ClimbType::Pole || path->type == ClimbType::Swing)) {
        if (path->type == ClimbType::Pole) {
            const auto basis = bphys::fromQuat(m_poleRotation);
            for (int r = 0; r < 3; ++r)
                for (int c = 0; c < 3; ++c) transform.at(r, c) = basis.m[r][c];
        } else {
            const auto up = -m_swingRadial;
            const auto right = normalized(cross(up, m_swingAxis));
            const auto forward = cross(right, up);
            for (int i = 0; i < 3; ++i) {
                transform.at(i, 0) = right[i];
                transform.at(i, 1) = up[i];
                transform.at(i, 2) = forward[i];
            }
        }
    } else if (path && path->type == ClimbType::Sidle) {
        const auto pose = sidleFrame(*m_climbs, *path, m_climbS, m_proxySize[0]);
        const auto up = cross(pose.forward, pose.right);
        for (int i = 0; i < 3; ++i) {
            transform.at(i, 0) = pose.right[i];
            transform.at(i, 1) = up[i];
            transform.at(i, 2) = pose.forward[i];
        }
    } else if ((path && path->type == ClimbType::Spring) ||
               (m_mode == Mode::Approach && m_climb >= 0 &&
                (m_climbs->Path(m_climb).type == ClimbType::Pole || m_climbs->Path(m_climb).type == ClimbType::Spring))) {
        const auto rotation = path ? springRotation(*path, m_springTurn) : m_approachRotation;
        const auto basis = bphys::fromQuat(rotation);
        for (int r = 0; r < 3; ++r)
            for (int c = 0; c < 3; ++c)
                transform.at(r, c) = basis.m[r][c];
    } else if (path && (path->type == ClimbType::Grind || path->type == ClimbType::Track)) {
        auto right = normalized(cross({0, 1, 0}, m_grindForward));
        if (path->type == ClimbType::Track) right = rotate(bphys::axisAngle(m_grindForward, m_trackLean), right);
        const auto up = cross(m_grindForward, right);
        for (int i = 0; i < 3; ++i) {
            transform.at(i, 0) = right[i];
            transform.at(i, 1) = up[i];
            transform.at(i, 2) = m_grindForward[i];
        }
    } else if (path && path->type == ClimbType::Zipline) {
        const auto right = ziplineOffset(m_yaw, m_ziplineRoll, {1, 0, 0});
        const auto up = ziplineOffset(m_yaw, m_ziplineRoll, {0, 1, 0});
        for (int i = 0; i < 3; ++i) {
            transform.at(i, 0) = right[i];
            transform.at(i, 1) = up[i];
        }
    }
    m_world->SetTransform(*e, transform);
}

std::vector<std::string> Player::Update(float dt, const PlayerInput& in, bool control) {
    std::vector<std::string> entered;
    m_used.clear();
    m_hitNow = false;
    m_springImpacts.clear();
    m_touched.clear();
    if (!m_world || !m_phys || !m_tuning || !m_world->Get(m_entity)) return entered;
    if (m_car) {
        // the RC car: its own body and drive; the triggers by the car's body
        updatePower(dt);
        m_invulnerable = std::max(0.0f, m_invulnerable - dt);
        if (m_mode != Mode::Dead) updateCar(dt, in, control);
        std::set<uint32_t> now;
        std::vector<std::pair<bphys::BodyId, bphys::ContactPoint>> contacts;
        m_phys->getClosestPoints(m_car->Body(), 0, contacts, 1u << kLayerTrigger);
        for (const auto& [id, point] : contacts) {
            if (point.distance > 0 || id >= m_triggerNames.size() || m_triggerNames[id].empty()) continue;
            if (now.insert(id).second && !m_inside.count(id)) entered.push_back(m_triggerNames[id]);
        }
        m_exited.clear();
        for (uint32_t id : m_inside)
            if (!now.count(id)) m_exited.push_back(m_triggerNames[id]);
        m_inside = std::move(now);
        updateCamera(dt, in.lookX, in.lookY, control);
        return entered;
    }
    if (m_mode != Mode::Crawl && m_mode != Mode::PlayDead) setProxyMode(ProxyMode::Standing);
    updatePower(dt);
    m_invulnerable = std::max(0.0f, m_invulnerable - dt);
    if (m_mode != Mode::Action) m_reactFx = DamageType::Impact;   // (the reaction over: the fX state 0)
    // FUN_001305c0: the poison timer runs down by the frame's time (at most what is left); its health per second goes
    // that long (vf 160 with the type 0x20ce2c3a: no reaction), or a death when it would take the rest (vf 158)
    if (m_poisonTime > 0) {
        const float step = std::min(dt, m_poisonTime);
        m_poisonTime -= step;
        if (m_mode != Mode::Dead) {
            const float hurt = m_poisonRate * step;
            if (m_health <= hurt) Damage(m_health, m_pos, DamageType::Poison);
            else m_health -= hurt;
        }
        if (m_poisonTime <= 0) m_poisonTime = m_poisonRate = 0;
    }
    updateOutline(dt);
    m_detachCool = std::max(0.0f, m_detachCool - dt);
    m_edgeCool = std::max(0.0f, m_edgeCool - dt);
    if (m_rewindDelay > 0 && (m_rewindDelay -= dt) <= 0 && !Dead()) Rewind(0, m_rewindForced);
    if (m_rewindT >= 0) {
        // (the state's time t: from + vel t + gravity t^2 / 2 until t reaches the flight time, then the safe point)
        m_rewindT += dt;
        const float t = std::min(m_rewindTime, m_rewindT);
        for (int k = 0; k < 3; ++k) m_pos[k] = m_rewindFrom[k] + m_rewindVel[k] * t + (k == 1 ? 0.5f * m_rewindG * t * t : 0.0f);
        if (m_rewindT >= m_rewindTime) std::copy(m_safe, m_safe + 3, m_pos), m_rewindT = -1, m_mode = Mode::Air;
        if (world::Entity* e = m_world->Get(m_entity)) m_world->SetTransform(*e, world::Translate({m_pos[0], m_pos[1], m_pos[2]}) * world::RotateY(m_yaw));
    } else if (!control && ownStateMachine()) {
        // FUN_0042e41c (the director's PlayerControl enable=0, h_b164c699) only switches the player's input off
        // (FUN_0091d510 mode 5): the character's state machine runs on without the stick or buttons, so a walk stops
        // and settles into the idle (ParisPrologue_IGC_SlyTelePoleTut: Sly stood still while the camera looks up at the
        // helicopter). A director clip on the entity (a cutscene, Common_Collect_Item) takes over below instead.
        const PlayerInput none{};
        if (m_fight.Attacking()) m_fight.Cancel(), clearCombatAnimation();
        const bool wasGrounded = m_grounded;
        move(dt, none, false);
        m_landed = m_grounded && !wasGrounded;
        if (m_mode != Mode::Air) endGlide();
        animate(none);
        if (const world::Entity* e = m_world->Get(m_entity)) m_ownClip = e->player.clip;
    } else if (!control) {
        // (a cutscene moves the entity: follow it)
        m_ownClip = nullptr;
        if (m_combatLayer) {
            m_fight.Cancel();
            clearCombatAnimation();
        }
        world::Entity* e = m_world->Get(m_entity);
        for (int i = 0; i < 3; ++i) m_pos[i] = e->world.at(i, 3);
        m_clip.clear();
        if (m_mode != Mode::Ground && m_mode != Mode::Air && m_mode != Mode::Dead)
            m_mode = Mode::Air, m_climb = -1;
    } else if (m_mode == Mode::Dead) {
        // (a death in the air keeps falling to the ground: RPCS3 death11, Sly killed by TriggerCliff_001, landed on the
        // sewer floor below; the world's gravity, the solid ground under him)
        if (!m_grounded && !m_deathFreeze) {
            const float g = m_tuning->Float("Havok.Default.Gravity", -9.8f) * m_tuning->Float("EntityComp.Physics.GravityScalar", 2.25f);
            for (int k = 0; k < 3; ++k) m_pos[k] += m_vel[k] * dt;
            m_vel[1] += g * dt;
            float ground = 0;
            if (m_vel[1] <= 0 && GroundAt(m_pos[0], m_pos[2], m_pos[1] + 0.5f, &ground) && m_pos[1] <= ground)
                m_pos[1] = ground, m_vel[0] = m_vel[1] = m_vel[2] = 0, m_grounded = true, m_airJump = false;
            if (world::Entity* e = m_world->Get(m_entity)) m_world->SetTransform(*e, world::Translate({m_pos[0], m_pos[1], m_pos[2]}) * world::RotateY(m_yaw));
        }
    } else {
        if (m_mode == Mode::Action) {
            m_actionTime += dt;
            // The stationary pickpocket keeps the target direction current
            // (FUN_0013e6f8); the animation does the reach from the player's feet.
            if (const world::Entity* target = m_world->Get(m_pickpocketTarget)) {
                const float dx = target->world.at(0, 3) - m_pos[0], dz = target->world.at(2, 3) - m_pos[2];
                if (dx != 0 || dz != 0) m_yaw = std::atan2(dx, dz);
            }
            if (m_actionTime >= m_actionLen) {
                m_mode = m_grounded ? Mode::Ground : Mode::Air;
                if (!m_armPick) m_clip.clear();
                m_pickpocketTarget = -1;
                m_armPick = false;
            }
        }
        if (m_mode == Mode::Ground && !(in.circle && tryCrawl(true))) tryPlayDead(in);
        // Circle: queued in the air for Attach.QueueTimeMax
        if (in.circle && (m_mode == Mode::Ground || m_mode == Mode::Air) && m_kind != Kind::Samurai)
            m_attachQueue = m_tuning->Float("Entity.Character.Attach.QueueTimeMax", 0.6f);
        const bool autoSidle = m_mode == Mode::Ground && m_tuning->Float("Entity.Character.AutoSidle", 0);
        if ((m_attachQueue > 0 || autoSidle) && (m_mode == Mode::Air || m_mode == Mode::Ground)) {
            if (tryAttach(in)) m_attachQueue = 0;
            else if (m_grounded) m_attachQueue = 0;
            else m_attachQueue -= dt;
        }
        // The super spire's arc ends at its selected spline location.
        if (m_arcTime > 0) {
            m_arcTime -= dt;
            if (m_mode != Mode::Air) m_arcTime = 0, m_superTarget = {};
            else if (m_arcTime <= 0 && m_superTarget.path >= 0) {
                startClimb(m_superTarget.path, m_superTarget.along);
                m_superTarget = {};
            }
        }
        fight(dt, in);
        shoot(dt, in);
        updateWheelchair(dt);
        if (m_mode == Mode::Crawl || m_mode == Mode::PlayDead) updatePosture(dt, in);
        else if (m_mode == Mode::Hang) hang(dt, in);
        else if (m_mode == Mode::Climb || m_mode == Mode::Approach) climb(dt, in);
        else {
            PlayerInput mv = in;
            if (m_fight.Attacking() && !combatLayer(*m_fight.Current())) mv.jump = false;
            const bool wasGrounded = m_grounded;
            move(dt, mv, control);
            m_landed = m_grounded && !wasGrounded;
        }
        // the last safe ground (Respawn.SafeAngleMax: flat ground; a cliff death rewinds there)
        if (m_grounded && !Rewinding()) std::copy(m_pos, m_pos + 3, m_safe);
        if (m_mode != Mode::Air) endGlide();
        animate(in);
        if (const world::Entity* e = m_world->Get(m_entity)) m_ownClip = e->player.clip;
    }
    if (!control || m_mode != Mode::Climb) setSuperCharging(false);
    updateClimbFx();
    if (!control || Rewinding() || m_mode == Mode::Dead) endGlide();
    if (!control || Rewinding() || m_mode != Mode::Air) {
        m_hovering = false;
        m_superSpringFlight = false;
    }
    // The active body supplies trigger contacts. Rewind keeps the previous list until landing.
    if (m_mode != Mode::Crawl && m_mode != Mode::PlayDead) setProxyMode(ProxyMode::Standing);
    syncProxy();
    std::set<uint32_t> now;
    if (m_rewindT >= 0) now = m_inside;
    std::vector<std::pair<bphys::BodyId, bphys::ContactPoint>> contacts;
    if (m_rewindT < 0) m_phys->getClosestPoints(proxyBody(), 0, contacts, 1u << kLayerTrigger);
    for (const auto& [id, point] : contacts) {
        if (point.distance > 0 || id >= m_triggerNames.size() || m_triggerNames[id].empty()) continue;
        if (now.insert(id).second && !m_inside.count(id)) entered.push_back(m_triggerNames[id]);
    }
    m_exited.clear();
    for (uint32_t id : m_inside)
        if (!now.count(id)) m_exited.push_back(m_triggerNames[id]);
    m_inside = std::move(now);
    updateCamera(dt, in.lookX, in.lookY, control);
    return entered;
}

uint8_t Player::SurfaceType() const {
    if (m_climbs && (m_mode == Mode::Climb || m_mode == Mode::Approach) && m_climb >= 0 && size_t(m_climb) < m_climbs->Paths().size())
        return m_climbs->Path(m_climb).surface;
    return m_surfaceTypes && m_phys ? m_surfaceTypes->Of(*m_phys, m_groundBody) : 0;
}

// FUN_00137a28 (the climb behaviour): on its first update after the attach (bit 0x8000 of the component's +0x56) it
// starts the director script "Climb_%s_FX" (the name by vtable +0x20(ent, 1) from the table at 0xaca6e0: Rail Point
// Pole Chain Zipline Swing Hang Grind Track Spring Sidle Edge) on the character (FUN_000dcd20), sets its int
// "surface" (0xbc55788d) to the climb object's surface (+0x55, FUN_004a14c0), and on the exit sends it "end"
// (FUN_004cf444 0x10cbb) and lets it go (FUN_0074c6fc 1): the zipline's ~Zipline_L_R / sparks, the grind's ~Sly_Grind,
// the swing's .HookAttach ... A level without the script starts nothing.
void Player::updateClimbFx() {
    const int path = m_mode == Mode::Climb && m_climbs && m_climb >= 0 && size_t(m_climb) < m_climbs->Paths().size() ? m_climb : -1;
    if (path == m_climbFxPath) return;
    if (m_climbFx && m_scripts.end) m_scripts.end(m_climbFx);
    m_climbFx = nullptr;
    m_climbFxPath = path;
    if (path < 0 || !m_scripts.start) return;
    const ClimbPath& p = m_climbs->Path(path);
    if (p.type == ClimbType::Crawl) return;   // (a crawl space is not a climb behaviour: no entry in the table)
    const std::map<uint32_t, int> ints{{ape::HashName("surface"), int(p.surface)}};
    m_climbFx = m_scripts.start(std::string("Climb_") + ClimbTypeName(p.type) + "_FX", &ints);
}

FollowCamera::Subject Player::camSubject(bool control) const {
    FollowCamera::Subject s;
    std::copy(m_pos, m_pos + 3, s.pos);
    s.yaw = m_yaw;
    // FUN_00128230: the camera point through the entity's whole world rotation (a pole's / pipe's tilt, a
    // swing, a sidle) -- the matrix this player's update set last
    if (const world::Entity* e = m_world ? m_world->Get(m_entity) : nullptr)
        for (int i = 0; i < 3; ++i)
            s.right[i] = e->world.at(i, 0), s.up[i] = e->world.at(i, 1), s.forward[i] = e->world.at(i, 2);
    if (m_cameraAnchor[0] != 0 || m_cameraAnchor[1] != 0 || m_cameraAnchor[2] != 0)
        std::copy(m_cameraAnchor.begin(), m_cameraAnchor.end(), s.anchor);
    s.speedXZ = std::hypot(m_vel[0], m_vel[2]);
    const bool climbing = m_mode == Mode::Climb || m_mode == Mode::Approach || m_mode == Mode::Hang;
    s.anchored = m_grounded || climbing || m_mode == Mode::Dead || m_mode == Mode::Action || !control;
    // FUN_00102be8's fall pitch wants the air state (level 0 = 1) in its fall substate (level 1 = 0): walked off
    // an edge, or a jump FUN_00149f98 handed to the fall with Fall_Long (not under bit 30). A jump / springboard flight
    // stays in the jump substate 1 to its landing: no fall pitch (RPCS3 cam1, the Japan Village drum: the view stays at
    // ~30 deg down through the bounce; ours pitched to FallPitch 45 on every descent)
    const bool jumpSubstate = (m_airJump || m_launched || m_climbJump) && !fallLong();
    s.falling = m_mode == Mode::Air && m_vel[1] < 0 && !Rewinding() && !jumpSubstate;
    s.follow = m_launched && m_mode == Mode::Air;   // (a springboard's jump state has no bit 31)
    s.autoTurn = control && !Rewinding() && !climbing && m_mode != Mode::Dead;
    s.gliding = m_glideTime >= 0;
    return s;
}

bphys::Vec3 Player::HitSize() const {
    const auto tuned = [&](const char* key, const V3& fallback) {
        return v3((m_tuning && m_tuning->Has(key) ? m_tuning->Vec3(key) : fallback).data());
    };
    // (FUN_0026a42c: physics state 4 DAT_0105c360, 5 DAT_0105c420: the values FUN_00261fe0 builds those proxies from)
    if (m_proxyMode == ProxyMode::Crawl) return tuned("Entity.Character.Move.Ground.Crawl.ColSize", {0.25f, 0.10f, 0.75f});
    if (m_proxyMode == ProxyMode::PlayDead) return tuned("Entity.Character.Move.Ground.PlayDead.ColSize", {0.75f, 0.85f, 0.75f});
    return v3(m_proxySize.data());
}

bphys::Vec3 Player::BodyCentre() const {
    if (const auto* body = m_phys ? m_phys->body(proxyBody()) : nullptr) return body->xf.t;
    return v3(m_pos);
}

bool Player::SweepSphere(const float a[3], const float b[3], float radius, float* fraction, float normal[3]) const {
    if (!m_phys) return false;
    const bphys::SphereShape sphere(radius);
    bphys::Transform from;
    from.t = {a[0], a[1], a[2]};
    bphys::CastHit hit;
    const auto noCharacter = [](const bphys::Body& body) { return (body.filterInfo & 31) != uint32_t(kLayerEnemy); };
    if (!m_phys->linearCast(sphere, from, {b[0], b[1], b[2]}, hit, queryFilter(), proxyBody(), 0, false, noCharacter)) return false;
    *fraction = hit.fraction;
    normal[0] = hit.normal.x, normal[1] = hit.normal.y, normal[2] = hit.normal.z;
    return true;
}

void Player::updateCamera(float dt, float lookX, float lookY, bool control) {
    if (m_tuning && !m_cam.Valid()) m_cam.SetTuning(m_tuning);
    m_cam.Update(dt, camSubject(control), lookX, lookY, m_phys.get());
    const SplineCameraVolume* volume = nullptr;
    const bool sidling = (m_mode == Mode::Approach || m_mode == Mode::Climb) && m_climb >= 0 &&
                         m_climbs->Path(m_climb).type == ClimbType::Sidle;
    // The trigger owns the spline camera until the player leaves its volume.
    // An in-volume jump out of the sidle keeps that view.
    const SplineCameraVolume* previous = m_splineCamera.Volume();
    if (control && !m_viewOverride && (sidling || previous)) {
        for (const bphys::BodyId id : m_inside) {
            const uint32_t trigger = ape::HashName(m_triggerNames[id]);
            if (m_disabledTriggers && m_disabledTriggers->count(trigger)) continue;
            const SplineCameraVolume* candidate = m_climbs->Camera(trigger);
            if (candidate && (sidling || candidate == previous)) {
                volume = candidate;
                break;
            }
        }
    }
    if (!control || m_viewOverride) m_splineCamera.Reset();
    else if (volume || m_splineCamera.Active()) {
        const auto anchor = v3(m_pos) + rotate(bphys::axisAngle({0, 1, 0}, m_yaw), v3(m_cameraAnchor.data()));
        float fallback[16];
        m_cam.Matrix(fallback);
        const float damping = m_tuning->Float("Camera.Ease.Damping", 1.1f);
        m_splineCamera.Update(volume, {anchor.x, anchor.y, anchor.z}, fallback, m_cam.Fov(), damping, dt);
    }
    if (!m_viewOverride) {
        if (m_splineCamera.Active()) {
            float view[16];
            m_splineCamera.Matrix(view);
            m_camYaw = std::atan2(-view[8], -view[10]);
        } else {
            m_camYaw = m_proxyMode == ProxyMode::Crawl ? m_yaw : m_cam.Yaw();
        }
    }
}

void Player::Camera(float out[16], float* fovY) const {
    if (m_viewOverride) {
        std::copy(m_view, m_view + 16, out);
        *fovY = m_viewFov;
        return;
    }
    if (m_splineCamera.Active()) {
        m_splineCamera.Matrix(out);
        *fovY = m_splineCamera.Fov();
        return;
    }
    if (m_proxyMode == ProxyMode::Crawl) {
        // FUN_001415f0 places the Crawl camera relative to the newly attached frame.
        const char* offsetKey = "Camera.Crawl.CameraOffset";
        const V3 offset = m_tuning->Has(offsetKey) ? m_tuning->Vec3(offsetKey) : V3{0.05f, 0.315f, 0.7f};
        const float angle = m_tuning->Float("Camera.Crawl.CameraAngle", 5.0f) * kPi / 180.0f;
        const auto yaw = bphys::axisAngle({0, 1, 0}, m_yaw);
        const auto rotation = yaw * bphys::axisAngle({1, 0, 0}, angle);
        const auto eye = v3(m_pos) + rotate(yaw, v3(offset.data()));
        const auto right = rotate(rotation, {-1, 0, 0});
        const auto up = rotate(rotation, {0, 1, 0});
        const auto back = rotate(rotation, {0, 0, -1});
        const float camera[16]{right.x, right.y, right.z, 0, up.x, up.y, up.z, 0,
                               back.x, back.y, back.z, 0, eye.x, eye.y, eye.z, 1};
        std::copy_n(camera, 16, out);
        *fovY = m_tuning->Float("Camera.Crawl.FOV", 47.0f);
        return;
    }
    if (!m_cam.Valid()) {
        if (m_tuning) m_cam.SetTuning(m_tuning);
        m_cam.Reset(camSubject(true));
    }
    m_cam.Matrix(out);
    *fovY = m_cam.Fov();
    // the shooting component's shoulder camera over the follow camera, blended in / out (the camera
    // manager's push / pop with the component's blend times, FUN_000fc040)
    if (m_aimBlend > 0) {
        float sh[16], fov = m_shoulderFov;
        if (m_shootState == 1) shoulderView(sh, &fov);
        else std::copy(m_aimCam, m_aimCam + 16, sh);
        const float k = m_aimBlend * m_aimBlend * (3 - 2 * m_aimBlend);
        for (int i = 0; i < 16; ++i) out[i] += (sh[i] - out[i]) * k;
        // (re-orthonormalise the blended basis: z, then x from y x z, then y)
        auto norm = [](float* v) {
            const float l = std::max(1e-6f, std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]));
            v[0] /= l, v[1] /= l, v[2] /= l;
        };
        float* x = out;
        float* y = out + 4;
        float* z = out + 8;
        norm(z);
        x[0] = y[1] * z[2] - y[2] * z[1], x[1] = y[2] * z[0] - y[0] * z[2], x[2] = y[0] * z[1] - y[1] * z[0];
        norm(x);
        y[0] = z[1] * x[2] - z[2] * x[1], y[1] = z[2] * x[0] - z[0] * x[2], y[2] = z[0] * x[1] - z[1] * x[0];
        *fovY += (fov - *fovY) * k;
    }
    if (m_superCharging && m_tuning && (int(m_tuning->Float("Entity.Character.SuperSpire.Mode", 0.0f)) & 1))
        *fovY = m_tuning->Float("Entity.Character.SuperSpire.CameraFOV", 32.5f);
}

}  // namespace cane::sly4
