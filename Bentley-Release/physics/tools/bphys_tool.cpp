// bentley-physics-tool: development commands for the Hackpack physics (needs the extracted game data; nothing here
// is shipped). notes/PHYSICS.md.
//   census DIR                    every physics file under DIR (extracted .hkx and .san.cooked HVKF resources):
//                                 motion / quality types, shapes, materials, filters, world settings, welding
//   level COOKED [MATCH]          load a cooked level's HVKF physics into a World and list it
//   tris COOKED NAME              the named body's triangles (world space), welding codes and neighbours
//   welding DIR                   every mesh edge's weldingInfo code against its measured dihedral angle
//   drop COOKED X Y Z [N]         drop the Spark Runner ball at (X Y Z) into a level and print N frames
//   replay CAPTURE DATA... [OUT.csv]  replay an RPCS3 capture (tools/hackpack/hp_phys_capture.py) against the
//                                 shapes of DATA (cooked levels / folders); one-step and free-run errors
#include <cctype>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <map>
#include <set>
#include <sstream>

#include "bphys_hkx.h"
#include "hp_formats.h"
#include "hp_havok.h"
#include "nlohmann/json.hpp"

namespace fs = std::filesystem;
using namespace bphys;
namespace hk = hp::hk;

static hp::Bytes readAll(const fs::path& p) {
    std::ifstream f(p, std::ios::binary);
    return hp::Bytes((std::istreambuf_iterator<char>(f)), {});
}

// (name, bytes) of every physics file: loose .hkx and the cooked levels' HVKF resources
static void forEachPhysics(const fs::path& where, const std::function<void(const std::string&, const hp::Bytes&)>& fn) {
    auto one = [&](const fs::path& p) {
        const std::string n = p.string();
        if (n.find(".san.cooked") != std::string::npos) {
            const hp::Cooked c = hp::Cooked::parse(readAll(p));
            for (const auto& r : c.resources)
                if (r.group == "HVKF" && hk::isHkx(r.data.data(), r.data.size())) fn(n + ":" + r.path, r.data);
        } else if (p.extension() == ".hkx") {
            const hp::Bytes b = readAll(p);
            if (hk::isHkx(b.data(), b.size())) fn(n, b);
        }
    };
    if (fs::is_regular_file(where)) return one(where);
    std::vector<fs::path> files;
    for (const auto& e : fs::recursive_directory_iterator(where))
        if (e.is_regular_file()) files.push_back(e.path());
    std::sort(files.begin(), files.end());
    for (const auto& f : files) one(f);
}

static int census(const fs::path& dir) {
    std::map<std::string, size_t> c;
    size_t files = 0, bodies = 0;
    forEachPhysics(dir, [&](const std::string& name, const hp::Bytes& b) {
        hk::Doc d;
        try {
            d = hk::read(b);
        } catch (...) {
            ++c["error: unreadable"];
            return;
        }
        if (d.all("hkpPhysicsData", hk::hackpackClassLayout()).empty()) return;
        ++files;
        for (const auto& o : d.objects) ++c["class " + o.cls];
        for (const hk::Object* wc : d.all("hkpWorldCinfo", hk::hackpackClassLayout())) {
            std::ostringstream s;
            s << "world: simulationType " << wc->i("simulationType") << " broadPhaseType " << wc->i("broadPhaseType") << " solver "
              << wc->i("solverIterations") << "/" << wc->r("solverTau") << "/" << wc->r("solverDamp") << " microsteps " << wc->i("solverMicrosteps")
              << " tolerance " << wc->r("collisionTolerance") << " restingVel " << wc->r("contactRestingVelocity") << " deactivation "
              << wc->i("enableDeactivation") << " cpGeneration " << wc->i("contactPointGeneration");
            ++c[s.str()];
        }
        for (const hk::Object* m : d.all("hkpExtendedMeshShape", hk::hackpackClassLayout())) {
            const hk::Value* wi = m->get("weldingInfo");
            ++c["mesh: weldingType " + std::to_string(m->i("weldingType")) + (wi && wi->size() ? " with weldingInfo" : " no weldingInfo")];
            if (const hk::Value* ss = m->get("shapesSubparts"); ss && ss->size()) ++c["mesh: has shape subparts"];
        }
        HkxPhysics p;
        std::string err;
        if (!loadHkxPhysics(b.data(), b.size(), p, &err)) {
            ++c["error: " + err];
            return;
        }
        if (!err.empty()) ++c["warning: " + err];
        for (const auto& bc : p.bodies) {
            ++bodies;
            static const char* mt[] = {"invalid", "dynamic", "sphere inertia", "box inertia", "keyframed", "fixed", "thin box", "character"};
            static const char* qt[] = {"fixed", "keyframed", "debris", "debris simple toi", "moving", "critical", "bullet", "user", "character", "keyframed reporting"};
            const int m = int(bc.motion), q = int(bc.quality);
            ++c[std::string("body: motion ") + (m >= 0 && m < 8 ? mt[m] : "?") + ", quality " + (q >= 0 && q < 10 ? qt[q] : "?")];
            std::ostringstream s;
            s << "material: friction " << bc.material.friction << " restitution " << bc.material.restitution << " rolling "
              << bc.material.rollingFrictionMultiplier << " response " << int(bc.material.responseType);
            ++c[s.str()];
            ++c["filter: 0x" + ([&] { std::ostringstream x; x << std::hex << bc.collisionFilterInfo; return x.str(); })()];
            if (bc.motion != MotionType::Fixed) {
                std::ostringstream t;
                t << "moving body: " << fs::path(name.substr(name.rfind(':') + 1)).filename().string() << " '" << bc.name << "' mass " << bc.mass
                  << " damping " << bc.linearDamping << "/" << bc.angularDamping << " deact " << int(bc.deactivationClass) << " gravityFactor "
                  << bc.gravityFactor << " maxVel " << bc.maxLinearVelocity << "/" << bc.maxAngularVelocity << " pen " << bc.allowedPenetrationDepth;
                ++c[t.str()];
            }
        }
    });
    std::cout << files << " physics files, " << bodies << " rigid bodies\n";
    for (const auto& [k, v] : c) std::cout << v << "\t" << k << "\n";
    return 0;
}

struct LevelWorld {
    World world;
    std::vector<std::string> source;
};
static size_t loadLevel(LevelWorld& lw, const fs::path& cooked, const std::string& match) {
    size_t n = 0;
    forEachPhysics(cooked, [&](const std::string& name, const hp::Bytes& b) {
        if (!match.empty() && name.find(match) == std::string::npos) return;
        HkxPhysics p;
        std::string err;
        if (!loadHkxPhysics(b.data(), b.size(), p, &err)) return;
        for (const auto& bc : p.bodies)
            if (bc.shape) lw.world.addBody(bc), lw.source.push_back(name.substr(name.rfind(':') + 1)), ++n;
    });
    return n;
}

static int level(const fs::path& cooked, const std::string& match) {
    LevelWorld lw;
    const size_t n = loadLevel(lw, cooked, match);
    std::cout << n << " bodies\n";
    lw.world.forEachBody([&](Body& b) {
        size_t tris = 0;
        if (b.shape && b.shape->type == ShapeType::Mesh) tris = static_cast<const MeshShape&>(*b.shape).triangleCount();
        std::printf("%4u r %.4f %-40s motion %d pos (%.3f %.3f %.3f) aabb (%.1f %.1f %.1f)-(%.1f %.1f %.1f)%s [%s]\n", b.id, b.shape ? b.shape->radius : -1.f, b.name.c_str(), int(b.motion), b.xf.t.x,
                    b.xf.t.y, b.xf.t.z, b.aabb.lo.x, b.aabb.lo.y, b.aabb.lo.z, b.aabb.hi.x, b.aabb.hi.y, b.aabb.hi.z,
                    tris ? (" " + std::to_string(tris) + " triangles").c_str() : "", lw.source[b.id].c_str());
    });
    return 0;
}

// tris COOKED NAME: the triangles of the named bodies (world space)
static int tris(const fs::path& cooked, const std::string& name) {
    LevelWorld lw;
    loadLevel(lw, cooked, "");
    lw.world.forEachBody([&](Body& b) {
        if (b.name != name || !b.shape || b.shape->type != ShapeType::Mesh) return;
        const auto& m = static_cast<const MeshShape&>(*b.shape);
        for (uint32_t i = 0; i < m.triangleCount(); ++i) {
            const TriangleShape t = m.triangle(i);
            std::printf("%u w %04x", i, i < m.weldingInfo.size() ? m.weldingInfo[i] : 0xffff);
            for (const auto& v : t.v) {
                const Vec3 x = b.xf.apply(v);
                std::printf(" %.4f %.4f %.4f", x.x, x.y, x.z);
            }
            std::printf("  nb %d %d %d\n", m.neighbour[i * 3], m.neighbour[i * 3 + 1], m.neighbour[i * 3 + 2]);
        }
    });
    return 0;
}

// welding DIR: every mesh edge's welding code (5 bits per edge of hkpExtendedMeshShape::m_weldingInfo) against the
// signed angle to the neighbour across it (+ convex, - concave; degrees): the code table
static int welding(const fs::path& dir) {
    std::map<int, std::vector<float>> byCode;
    std::map<int, size_t> open;
    forEachPhysics(dir, [&](const std::string&, const hp::Bytes& b) {
        HkxPhysics p;
        if (!loadHkxPhysics(b.data(), b.size(), p, nullptr)) return;
        for (const auto& bc : p.bodies) {
            if (!bc.shape || bc.shape->type != ShapeType::Mesh) continue;
            const auto& m = static_cast<const MeshShape&>(*bc.shape);
            if (m.weldingInfo.size() != m.triangleCount()) continue;
            for (uint32_t t = 0; t < m.triangleCount(); ++t)
                for (int e = 0; e < 3; ++e) {
                    const int code = (m.weldingInfo[t] >> (5 * e)) & 31;
                    const int32_t nb = m.neighbour[t * 3 + uint32_t(e)];
                    if (nb < 0) {
                        ++open[code];
                        continue;
                    }
                    const Vec3 n0 = m.faceNormal(t), n1 = m.faceNormal(uint32_t(nb));
                    // convex when the neighbour's far vertex is below this triangle's plane
                    Vec3 far;
                    for (int k = 0; k < 3; ++k) {
                        const Vec3 v = m.verts[m.tris[uint32_t(nb) * 3 + uint32_t(k)]];
                        const Vec3 a = m.verts[m.tris[t * 3 + uint32_t(e)]], c = m.verts[m.tris[t * 3 + uint32_t(e + 1) % 3]];
                        if (len2(v - a) > 1e-8f && len2(v - c) > 1e-8f) far = v;
                    }
                    const float side = dot(far - m.verts[m.tris[t * 3]], n0);
                    float ang = std::acos(std::clamp(dot(n0, n1), -1.0f, 1.0f)) * 57.29578f;
                    if (side > 0) ang = -ang;
                    byCode[code].push_back(ang);
                }
        }
    });
    for (auto& [code, v] : byCode) {
        std::sort(v.begin(), v.end());
        std::printf("code %2d  n %7zu  angle min %8.3f p10 %8.3f median %8.3f p90 %8.3f max %8.3f\n", code, v.size(), v.front(), v[v.size() / 10],
                    v[v.size() / 2], v[v.size() * 9 / 10], v.back());
    }
    for (auto& [code, n] : open) std::printf("open edge code %2d  n %zu\n", code, n);
    return 0;
}

static int drop(const fs::path& cooked, const Vec3& at, int frames) {
    LevelWorld lw;
    loadLevel(lw, cooked, "");
    // only the static level (the props' and the ball's own files are placed by the game)
    BodyCinfo ball;
    ball.name = "ball", ball.shape = std::make_shared<SphereShape>(2.73568583f), ball.motion = MotionType::SphereInertia;
    ball.quality = Quality::Moving, ball.mass = 5, ball.inertiaInvLocal = {0.0668094009f, 0.0668094009f, 0.0668094009f};
    ball.angularDamping = 0.0498046875f, ball.deactivationClass = 2, ball.allowedPenetrationDepth = 0.1f, ball.position = at;
    lw.world.forEachBody([](Body& b) {
        if (!b.isFixed()) b.motion = MotionType::Fixed, b.invMass = 0, b.active = false;
    });
    const BodyId id = lw.world.addBody(ball);
    for (int f = 0; f < frames; ++f) {
        lw.world.stepFrame(1.0f / 60);
        const Body& b = *lw.world.body(id);
        std::printf("%4d pos %.4f %.4f %.4f vel %.4f %.4f %.4f contacts %zu\n", f, b.xf.t.x, b.xf.t.y, b.xf.t.z, b.linVel.x, b.linVel.y, b.linVel.z,
                    lw.world.manifolds().size());
    }
    return 0;
}


// ---- replay of an RPCS3 capture (tools/hackpack/hp_phys_capture.py) ---------------------------------------------
using json = nlohmann::json;
static Vec3 jv(const json& a) { return {a[0].get<float>(), a[1].get<float>(), a[2].get<float>()}; }
static Quat jrot(const json& cols) {  // hkTransform rotation columns -> quaternion
    Mat3 m;
    for (int c = 0; c < 3; ++c)
        for (int r = 0; r < 3; ++r) m.m[r][c] = cols[size_t(c)][size_t(r)].get<float>();
    return toQuat(m);
}
struct Err {
    std::vector<float> pos, vel, ang, t;  // t: the game time since the first compared step
    void add(float p, float v, float a) { pos.push_back(p), vel.push_back(v), ang.push_back(a); }
    static void stats(const std::vector<float>& x, float& mean, float& mx) {
        mean = 0, mx = 0;
        for (float e : x) mean += e, mx = std::max(mx, e);
        if (!x.empty()) mean /= float(x.size());
    }
    void print(const char* what) const {
        float pm, px, vm, vx, am, ax;
        stats(pos, pm, px), stats(vel, vm, vx), stats(ang, am, ax);
        std::printf("%-28s %5zu steps  position err mean %.5f max %.5f | velocity err mean %.5f max %.5f | angular vel err mean %.5f max %.5f\n", what,
                    pos.size(), pm, px, vm, vx, am, ax);
    }
};


// drive CAPTURE COOKED... : the System Cracker ship's capsule driven like the game drives it (snap to y 1.25 before
// each frame's step, the horizontal velocity set every frame: the step's result accelerated towards the stick's, stepFrame) in the capture's fixed world, from the ship's
// spawn in 16 directions; prints where it ends and whether it passed a wall (hp-physics3)
static int drive(const fs::path& capture, const std::vector<fs::path>& data) {
    const json cap = json::parse(std::ifstream(capture));
    std::map<std::string, BodyCinfo> byName;
    for (const auto& d : data)
        forEachPhysics(d, [&](const std::string&, const hp::Bytes& b) {
            HkxPhysics p;
            if (!loadHkxPhysics(b.data(), b.size(), p, nullptr)) return;
            for (auto& bc : p.bodies)
                if (bc.shape) byName.emplace(bc.name, bc);
        });
    const float speed = std::getenv("BPHYS_DRIVE_SPEED") ? std::stof(std::getenv("BPHYS_DRIVE_SPEED")) : 20.0f;
    const float secs = std::getenv("BPHYS_DRIVE_SECS") ? std::stof(std::getenv("BPHYS_DRIVE_SECS")) : 3.0f;
    const float dt = std::getenv("BPHYS_DRIVE_DT") ? std::stof(std::getenv("BPHYS_DRIVE_DT")) : 1.0f / 30;
    Vec3 start{-35.9559f, 1.25f, -6.88288f};
    if (const char* s = std::getenv("BPHYS_DRIVE_FROM")) std::sscanf(s, "%f,%f,%f", &start.x, &start.y, &start.z);
    const char* dirEnv = std::getenv("BPHYS_DRIVE_DIR");  // "x,z": one direction (else 16)
    const int ndir = dirEnv ? 1 : 16;
    for (int d = 0; d < ndir; ++d) {
        World w;
        w.setGravity({0, -9.8f, 0});
        for (const auto& e : cap["events"]) {
            if (e["t"] != "add") continue;
            const json& st = e["state"];
            if (st["motionType"].get<int>() != int(MotionType::Fixed) || (st["filter"].get<uint32_t>() & 0x1f) == 2) continue;
            auto it = byName.find(st["name"].get<std::string>());
            if (it == byName.end()) continue;
            BodyCinfo c = it->second;
            c.position = jv(st["position"]), c.rotation = jrot(st["rotation"]);
            w.addBody(c);
        }
        BodyCinfo b;
        b.name = "ship";
        b.shape = std::make_shared<CapsuleShape>(Vec3{0, 0.5f, 0}, Vec3{0, 4.0f, 0}, 1.5f);
        b.motion = MotionType::SphereInertia, b.quality = Quality::Character, b.mass = 1;
        b.inertiaInvLocal = {2.5f, 2.5f, 2.5f}, b.maxAngularVelocity = 0, b.gravityFactor = 9.75f;
        b.material.friction = 0.1f, b.material.restitution = 0.4f, b.allowedPenetrationDepth = 0.01f;
        b.collisionFilterInfo = 0x210008;
        b.position = start;
        const BodyId s = w.addBody(b);
        Vec3 dir{std::cos(float(d) * 6.2831853f / 16), 0, std::sin(float(d) * 6.2831853f / 16)};
        if (dirEnv) std::sscanf(dirEnv, "%f,%f", &dir.x, &dir.z), dir = normalized(dir);
        float maxPen = 0, maxSpeed = 0;
        for (float t = 0; t < secs; t += dt) {
            const Body& sb = *w.body(s);
            Transform x = sb.xf;
            x.t.y = start.y, x.r = Quat{};
            w.setTransform(s, x);
            // like the game's ship control: the velocity the step left, accelerated towards the stick's (RPCS3 sc1s:
            // ~20 m/s^2 up to 23 m/s; after a wall hit the ship keeps what the TOI left)
            const Vec3 vh{sb.linVel.x, 0, sb.linVel.z}, want = dir * speed;
            Vec3 dv = want - vh;
            const float accel = std::getenv("BPHYS_DRIVE_ACCEL") ? std::stof(std::getenv("BPHYS_DRIVE_ACCEL")) : 25.0f;
            if (len(dv) > accel * dt) dv = normalized(dv) * (accel * dt);
            w.setLinearVelocity(s, {vh.x + dv.x, sb.linVel.y, vh.z + dv.z});
            w.setAngularVelocity(s, {});
            w.stepFrame(dt);
            std::vector<std::pair<BodyId, ContactPoint>> pts;
            w.getClosestPoints(s, 0, pts);
            for (auto& [id, cp] : pts) maxPen = std::max(maxPen, -cp.distance);
            maxSpeed = std::max(maxSpeed, len(Vec3{w.body(s)->linVel.x, 0, w.body(s)->linVel.z}));
            if (std::getenv("BPHYS_DRIVE_TRACE"))
                std::printf("   t %.3f pos (%.3f %.3f %.3f) v (%.3f %.3f %.3f)\n", t, w.body(s)->xf.t.x, w.body(s)->xf.t.y, w.body(s)->xf.t.z,
                            w.body(s)->linVel.x, w.body(s)->linVel.y, w.body(s)->linVel.z);
            if (std::getenv("BPHYS_DRIVE_TRACE") && std::atoi(std::getenv("BPHYS_DRIVE_TRACE")) > 2)
                for (const auto& m : w.manifolds())
                    for (const auto& q : m.points)
                        if (std::fabs(q.normal.y) < 0.9f)
                            std::printf("       manifold %s key %u n (%.3f %.3f %.3f) d %.3f p (%.2f %.2f %.2f)\n", w.body(m.b)->name.c_str(), q.keyB, q.normal.x,
                                        q.normal.y, q.normal.z, q.distance, q.position.x, q.position.y, q.position.z);
            if (std::getenv("BPHYS_DRIVE_TRACE") && std::atoi(std::getenv("BPHYS_DRIVE_TRACE")) == 2)
                for (auto& [id, cp] : pts)
                    if (std::fabs(cp.normal.y) < 0.9f)
                        std::printf("       %s key %u n (%.3f %.3f %.3f) d %.3f p (%.2f %.2f %.2f)\n", w.body(id)->name.c_str(), cp.keyB, cp.normal.x, cp.normal.y,
                                    cp.normal.z, cp.distance, cp.position.x, cp.position.y, cp.position.z);
        }
        const Vec3 p = w.body(s)->xf.t;
        std::printf("dir (%5.2f %5.2f): end (%8.3f %6.3f %8.3f) moved %6.2f m, max penetration %.3f, end v (%.2f %.2f %.2f)\n", dir.x, dir.z, p.x, p.y, p.z,
                    len(Vec3{p.x - start.x, 0, p.z - start.z}), maxPen, w.body(s)->linVel.x, w.body(s)->linVel.y, w.body(s)->linVel.z);
    }
    return 0;
}

static int replay(const fs::path& capture, const std::vector<fs::path>& data, const std::string& csvOut) {
    const json cap = json::parse(std::ifstream(capture));
    // shapes and file bodies by name from the level / prop files
    std::map<std::string, BodyCinfo> byName;
    for (const auto& d : data)
        forEachPhysics(d, [&](const std::string&, const hp::Bytes& b) {
            HkxPhysics p;
            if (!loadHkxPhysics(b.data(), b.size(), p, nullptr)) return;
            for (auto& bc : p.bodies)
                if (bc.shape) byName.emplace(bc.name, bc);
        });
    std::vector<uint32_t> tracked;
    if (cap.contains("tracked"))
        for (const auto& a : cap["tracked"]) tracked.push_back(a.get<uint32_t>());
    // the free run starts after the game's last teleport of a tracked body (setPosition / setTransform: the
    // spawn and countdown); until then it follows the game's states like the one-step run
    // BPHYS_ONLY=0x...: compare only this body at the per-frame setter points
    const uint32_t onlyBody = std::getenv("BPHYS_ONLY") ? uint32_t(std::stoul(std::getenv("BPHYS_ONLY"), nullptr, 16)) : 0;
    int freeFrom = 0;
    {
        std::vector<int> tp;
        for (const auto& e : cap["events"])
            if ((e["t"] == "setPosition" || e["t"] == "setTransform") &&
                std::find(tracked.begin(), tracked.end(), e["body"].get<uint32_t>()) != tracked.end())
                tp.push_back(e["frame"].get<int>());
        int gap = 0;
        for (size_t i = 0; i + 1 < tp.size(); ++i)
            if (tp[i + 1] - tp[i] > gap) gap = tp[i + 1] - tp[i], freeFrom = tp[i] + 1;  // the longest teleport-free stretch
    }
    if (const char* f = std::getenv("BPHYS_FREE_FROM")) freeFrom = std::atoi(f);
    // the game steps more than one hkpWorld per frame: replay only the steps of the world the bodies live in (the
    // world pointer of the added bodies: hkpWorldObject::m_world; addEntity runs before it is set, so the step
    // events' world that the tracked bodies report later decides)
    uint32_t mainWorld = 0;
    {
        std::map<uint32_t, size_t> votes;
        for (const auto& e : cap["events"]) {
            if (e["t"] == "step" && e.contains("after")) {
                for (const auto& st : e["after"])
                    if (!st.is_null() && st.contains("world")) ++votes[st["world"].get<uint32_t>()];
            } else if (e.contains("pre") && e["pre"].contains("world")) {
                ++votes[e["pre"]["world"].get<uint32_t>()];
            }
        }
        size_t best = 0;
        for (const auto& [wld, n] : votes)
            if (wld && n > best) best = n, mainWorld = wld;
        if (mainWorld) std::printf("replaying the steps of world 0x%08x\n", mainWorld);
    }
    auto run = [&](bool resyncAlways, Err& err, std::ofstream* csv) {
        // the game's own world settings (hkpWorld's constructor argument, FUN_00268970), when traced
        WorldCinfo ci;
        for (const auto& e : cap["events"])
            if (e["t"] == "worldCinfo") {
                ci.gravity = jv(e["gravity"]), ci.collisionTolerance = e["collisionTolerance"], ci.solverTau = e["solverTau"];
                ci.solverDamp = e["solverDamp"], ci.solverIterations = e["solverIterations"], ci.solverMicrosteps = e["solverMicrosteps"];
                ci.contactRestingVelocity = e["contactRestingVelocity"], ci.enableDeactivation = e["enableDeactivation"].get<int>() != 0;
            }
        World w(ci);
        int dbgFrame = -1, curFrame = 0;
        if (const char* d = std::getenv("BPHYS_DEBUG_FRAME")) dbgFrame = std::atoi(d);
        w.onContact = [&](const ContactEvent& c) {
            if (resyncAlways && curFrame == dbgFrame)
            {
                const Body& bb = *w.body(c.b);
                std::printf("  contact %s #%u at (%.2f %.2f %.2f) q (%.3f %.3f %.3f %.3f): p (%.3f %.3f %.3f) n (%.3f %.3f %.3f) vn0 %.3f impulse %.3f key %u\n",
                            bb.name.c_str(), bb.id, bb.xf.t.x, bb.xf.t.y, bb.xf.t.z, bb.xf.r.x, bb.xf.r.y, bb.xf.r.z, bb.xf.r.w, c.position.x, c.position.y,
                            c.position.z, c.normal.x, c.normal.y, c.normal.z, c.separatingVelocity, c.impulse, c.shapeKeyB);
                if (bb.shape && bb.shape->type == ShapeType::Mesh && c.shapeKeyB != 0xFFFFFFFFu) {
                    const TriangleShape tr = static_cast<const MeshShape&>(*bb.shape).triangle(c.shapeKeyB);
                    for (const auto& v : tr.v) {
                        const Vec3 x = bb.xf.apply(v);
                        std::printf("      tri vertex (%.3f %.3f %.3f)\n", x.x, x.y, x.z);
                    }
                }
            }
        };
        std::map<uint32_t, BodyId> ids;
        std::ofstream dumpContacts;
        if (const char* dc = std::getenv("BPHYS_DUMP_CONTACTS"); dc && resyncAlways) dumpContacts.open(dc);
        std::map<BodyId, size_t> lastCompared;
        std::map<size_t, json> prevAfter;  // the game's tracked bodies at the end of the previous step
        std::set<BodyId> touched;          // bodies the game set through traced calls since the last step
        size_t missing = 0, steps = 0;
        for (const auto& e : cap["events"]) {
            const std::string t = e["t"];
            if (t == "worldCinfo") {
                continue;
            } else if (t == "add") {
                const json& st = e["state"];
                const std::string name = st["name"];
                // by name (the traced names may miss their first character: match the end), else a sphere from the
                // traced shape (hkpSphereShape: radius at +0x10)
                auto it = byName.find(name);
                if (it == byName.end() && !name.empty())
                    for (auto j = byName.begin(); j != byName.end(); ++j)
                        if (j->first.size() > name.size() && j->first.compare(j->first.size() - name.size(), name.size(), name) == 0) it = j;
                // a prop instance (INST_Atom49, SentitySpawner_AtomB1, DigitalSlyMask_inst00001, INST_TimePickupsB05):
                // the prop file's COL_ body (COL_Atom, COL_AtomB, COL_DigitalSlyMask, COL_TimePickupsB)
                if (it == byName.end() && !name.empty()) {
                    std::string base = name;
                    for (const char* pre : {"INST_", "SentitySpawner_"})
                        if (base.rfind(pre, 0) == 0) base = base.substr(std::strlen(pre));
                    if (const size_t k = base.find("_inst"); k != std::string::npos) base = base.substr(0, k);
                    while (!base.empty() && std::isdigit(static_cast<unsigned char>(base.back()))) base.pop_back();
                    it = byName.find("COL_" + base);
                }
                BodyCinfo c;
                if (it != byName.end()) c = it->second;
                else if (st["motionType"].get<int>() != int(MotionType::Fixed) && st.contains("shapeHead") && st["shapeHead"].is_string()) {
                    // the live shape: hkpSphereShape (vtable 0xc9e6c0: radius +0x10) or hkpCapsuleShape (0xc9e488:
                    // radius +0x10, vertices +0x20 / +0x30), the game's runtime-made shapes
                    const std::string h = st["shapeHead"];
                    auto f = [&](size_t off) {
                        const uint32_t u = uint32_t(std::stoul(h.substr(off * 2, 8), nullptr, 16));
                        float r;
                        std::memcpy(&r, &u, 4);
                        return r;
                    };
                    const std::string vt = h.substr(0, 8);
                    c.name = name;
                    if (vt == "00c9e6c0") c.shape = std::make_shared<SphereShape>(f(0x10));
                    else if (vt == "00c9e488")
                        c.shape = std::make_shared<CapsuleShape>(Vec3{f(0x20), f(0x24), f(0x28)}, Vec3{f(0x30), f(0x34), f(0x38)}, f(0x10));
                    else {
                        ++missing;
                        continue;
                    }
                } else {
                    ++missing;
                    continue;
                }
                c.position = jv(st["position"]), c.rotation = jrot(st["rotation"]);
                // pickups / spawners (collision layer 2): the game's contact points with them are never solved (the
                // ball passes through what it collects): triggers
                if ((st["filter"].get<uint32_t>() & 0x1f) == 2) c.trigger = true;
                c.motion = MotionType(st["motionType"].get<int>()), c.quality = Quality(st["quality"].get<int>());
                const json& im = st["inertiaAndMassInv"];
                c.mass = im[3].get<float>() > 0 ? 1 / im[3].get<float>() : 0;
                c.inertiaInvLocal = jv(im);
                c.centerOfMassLocal = jv(st["comLocal"]);
                c.linearVelocity = jv(st["linVel"]), c.angularVelocity = jv(st["angVel"]);
                c.linearDamping = st["linearDamping"], c.angularDamping = st["angularDamping"];
                c.deactivationClass = uint8_t(st["deactivationClass"].get<int>()), c.gravityFactor = st["gravityFactor"];
                c.material.friction = st["material"]["friction"], c.material.restitution = st["material"]["restitution"];
                c.material.responseType = uint8_t(st["material"]["response"].get<int>());
                c.allowedPenetrationDepth = st["allowedPenetration"];
                // the game frees and reuses body memory (removeEntity is not traced): a new body at a known
                // address replaces the old one
                if (auto old = ids.find(e["body"].get<uint32_t>()); old != ids.end()) w.removeBody(old->second);
                ids[e["body"].get<uint32_t>()] = w.addBody(c);
            } else if (t == "remove") {
                if (auto it = ids.find(e["body"].get<uint32_t>()); it != ids.end()) w.removeBody(it->second), ids.erase(it);
            } else if (t == "setMotionType") {
                if (auto it = ids.find(e["body"].get<uint32_t>()); it != ids.end()) w.setMotionType(it->second, MotionType(e["m"].get<int>()));
            } else if (t == "gravity") {
                w.setGravity(jv(e["v"]));
            } else if ((t == "setPosition" || t == "setTransform" || t == "setLinVel" || t == "setAngVel" || t == "o54" || t == "o58") &&
                       !e.value("internal", false)) {  // (internal: Havok's own TOI response inside the step, not a game input)
                auto it = ids.find(e["body"].get<uint32_t>());
                if (it == ids.end()) continue;
                touched.insert(it->second);
                if (e.contains("pre") && w.body(it->second)->isDynamic() && (!onlyBody || e["body"].get<uint32_t>() == onlyBody)) {
                    // the game's body just before its per-frame setter: compare (and resync in one-step mode)
                    const json& st = e["pre"];
                    Body& b = *w.body(it->second);
                    const Vec3 cp = jv(st["position"]), cv = jv(st["linVel"]), ca = jv(st["angVel"]);
                    if (steps > 0 && lastCompared[it->second] != steps) {
                        err.add(len(b.xf.t - cp), len(b.linVel - cv), len(b.angVel - ca));
                        lastCompared[it->second] = steps;
                        if (csv)
                            *csv << e["frame"].get<int>() << "," << steps << "," << cp.x << "," << cp.y << "," << cp.z << "," << b.xf.t.x << ","
                                 << b.xf.t.y << "," << b.xf.t.z << "," << cv.x << "," << cv.y << "," << cv.z << "," << b.linVel.x << ","
                                 << b.linVel.y << "," << b.linVel.z << "\n";
                    }
                    if (resyncAlways || e["frame"].get<int>() < freeFrom) {
                        b.xf = {jrot(st["rotation"]), cp};
                        b.com = b.xf.apply(b.comLocal), b.com0 = b.com, b.rot0 = b.xf.r, b.linVel = cv, b.angVel = ca, b.active = true;
                        w.recollide();
                    }
                }
                if (t == "setPosition") w.setPosition(it->second, jv(e["v"]));
                else if (t == "o54") w.applyLinearImpulse(it->second, jv(e["v"]));
                else if (t == "o58") w.applyPointImpulse(it->second, jv(e["v"]), jv(e["v2"]));
                else if (t == "setLinVel") w.setLinearVelocity(it->second, jv(e["v"]));
                else if (t == "setAngVel") w.setAngularVelocity(it->second, jv(e["v"]));
                else {
                    const json& m = e["m"];
                    json cols = json::array({json::array({m[0], m[1], m[2]}), json::array({m[4], m[5], m[6]}), json::array({m[8], m[9], m[10]})});
                    w.setTransform(it->second, Transform{jrot(cols), Vec3{m[12].get<float>(), m[13].get<float>(), m[14].get<float>()}});
                }
            } else if (t == "step") {
                if (mainWorld && e.contains("world") && e["world"].get<uint32_t>() != mainWorld) continue;
                const bool resync = resyncAlways || e["frame"].get<int>() < freeFrom;
                // at the game's step entry (after its frame logic): one-step mode takes the game's state; the free
                // run adds what the game changed since the last step's end (its direct velocity writes)
                if (e.contains("states"))
                    for (size_t k = 0; k < tracked.size() && k < e["states"].size(); ++k) {
                        const json& st = e["states"][k];
                        auto it = ids.find(tracked[k]);
                        if (st.is_null() || it == ids.end()) continue;
                        Body& b = *w.body(it->second);
                        // the game switches the ball between fixed (countdown) and dynamic (setMotionType, untraced)
                        if (int(b.motion) != st["motionType"].get<int>()) {
                            const float invMass = b.invMass;
                            const Vec3 ii = b.invInertiaLocal;
                            w.setMotionType(it->second, MotionType(st["motionType"].get<int>()));
                            if (b.isDynamic() && b.invMass == 0) {
                                const json& im = st["inertiaAndMassInv"];
                                b.invMass = invMass > 0 ? invMass : im[3].get<float>(), b.invInertiaLocal = invMass > 0 ? ii : jv(im);
                            }
                        }
                        // the game writes the gravity factor directly (FUN_00578f40: hkpMotion's hkHalf at +0x1fe;
                        // 0 during the countdown, Mechanic.SparkRunner.Gravity while playing): an input, like gravity
                        if (st.contains("gravityFactor")) w.setGravityFactor(it->second, st["gravityFactor"]);
                        if (st.contains("maxLinPacked"))
                            w.setMaxVelocities(it->second, unpackMaxVelocity(st["maxLinPacked"].get<int>()), unpackMaxVelocity(st["maxAngPacked"].get<int>()));
                        if (resync) {
                            b.xf = {jrot(st["rotation"]), jv(st["position"])};
                            b.com = b.xf.apply(b.comLocal), b.com0 = b.com, b.rot0 = b.xf.r;
                            b.linVel = jv(st["linVel"]), b.angVel = jv(st["angVel"]), b.active = true;
                            w.recollide();
                        } else if (prevAfter.count(k) && !touched.count(it->second)) {
                            const json& pa = prevAfter[k];
                            const Vec3 dv = jv(st["linVel"]) - jv(pa["linVel"]), dw = jv(st["angVel"]) - jv(pa["angVel"]);
                            if (len2(dv) + len2(dw) > 0) w.activate(it->second);
                            b.linVel += dv, b.angVel += dw;
                        }
                    }
                touched.clear();
                curFrame = e["frame"].get<int>();
                // BPHYS_DUMP_CONTACTS=FILE (one-step run): the contact points this step will solve, per line: the
                // step's trace seq, the other body's game address, the triangle, new?, position, normal, distance
                if (resyncAlways && dumpContacts.is_open()) {
                    std::map<BodyId, uint32_t> addrOf;
                    for (const auto& [addr, id] : ids) addrOf[id] = addr;
                    for (const auto& m : w.manifolds())
                        for (const auto& p : m.points)
                            dumpContacts << e["seq"].get<int>() << " " << curFrame << " " << addrOf[m.a] << " " << addrOf[m.b] << " " << int(p.keyB) << " " << p.fresh
                                         << " " << p.position.x << " " << p.position.y << " " << p.position.z << " " << p.normal.x << " " << p.normal.y << " "
                                         << p.normal.z << " " << p.distance << "\n";
                }
                if (resyncAlways && curFrame == dbgFrame)
                    for (const auto& [addr, id] : ids)
                        if (w.body(id)->isDynamic())
                            std::printf("  before: %s v (%.3f %.3f %.3f) w (%.3f %.3f %.3f) dt %.4f g (%.2f %.2f %.2f)\n", w.body(id)->name.c_str(),
                                        w.body(id)->linVel.x, w.body(id)->linVel.y, w.body(id)->linVel.z, w.body(id)->angVel.x, w.body(id)->angVel.y,
                                        w.body(id)->angVel.z, e["dt"].get<float>(), w.gravity().x, w.gravity().y, w.gravity().z);
                w.step(e["dt"].get<float>());
                ++steps;
                // compare with the game's bodies when its step returned
                if (e.contains("after"))
                    for (size_t k = 0; k < tracked.size() && k < e["after"].size(); ++k) {
                        const json& st = e["after"][k];
                        auto it = ids.find(tracked[k]);
                        if (st.is_null() || it == ids.end()) continue;
                        prevAfter[k] = st;
                        const Body& b = *w.body(it->second);
                        const Vec3 cp = jv(st["position"]), cv = jv(st["linVel"]), ca = jv(st["angVel"]);
                        if (resyncAlways || !resync) {
                            err.add(len(b.xf.t - cp), len(b.linVel - cv), len(b.angVel - ca));
                            err.t.push_back((err.t.empty() ? 0.0f : err.t.back()) + e["dt"].get<float>());
                        }
                        if (csv)
                            *csv << e["frame"].get<int>() << "," << steps << "," << cp.x << "," << cp.y << "," << cp.z << "," << b.xf.t.x << "," << b.xf.t.y
                                 << "," << b.xf.t.z << "," << cv.x << "," << cv.y << "," << cv.z << "," << b.linVel.x << "," << b.linVel.y << ","
                                 << b.linVel.z << "\n";
                    }
                if (const char* dbg = std::getenv("BPHYS_DEBUG_FRAME"); dbg && resyncAlways && e["frame"].get<int>() == std::atoi(dbg))
                    for (const auto& m : w.manifolds())
                        for (const auto& p : m.points)
                            std::printf("  manifold %s - %s (mu %.4f e %.4f): p (%.3f %.3f %.3f) n (%.3f %.3f %.3f) d %.4f key %u\n", w.body(m.a)->name.c_str(),
                                        w.body(m.b)->name.c_str(), m.friction, m.restitution, p.position.x, p.position.y, p.position.z, p.normal.x, p.normal.y, p.normal.z,
                                        p.distance, p.keyB);
            }
        }
        return std::make_pair(missing, steps);
    };
    Err one, free;
    std::ofstream csv;
    if (!csvOut.empty()) {
        csv.open(csvOut);
        csv << "frame,step,game_x,game_y,game_z,ours_x,ours_y,ours_z,game_vx,game_vy,game_vz,ours_vx,ours_vy,ours_vz\n";
    }
    // the CSV holds the one-step comparison (game state vs our prediction from the game's previous state)
    const bool csvFree = std::getenv("BPHYS_CSV_FREE") != nullptr;  // the CSV of the free run instead
    const auto [missing, steps] = run(true, one, csvOut.empty() || csvFree ? nullptr : &csv);
    run(false, free, csvOut.empty() || !csvFree ? nullptr : &csv);
    std::printf("%zu steps replayed, %zu captured bodies without a shape (name not in the data given)\n", steps, missing);
    std::printf("free run from frame %d (the longest stretch without a teleport of the tracked bodies)\n", freeFrom);
    one.print("one step (resynced)");
    free.print("free run (drift)");
    if (!free.pos.empty()) {
        std::printf("free-run position error at step:");
        for (size_t n : {1, 10, 30, 60, 120, 240, 480, 960})
            if (n <= free.pos.size()) std::printf(" %zu: %.4f", n, free.pos[n - 1]);
        std::printf("\n");
        // when the free run leaves the game's path
        for (float lim : {0.01f, 0.1f, 1.0f, 10.0f}) {
            size_t i = 0;
            while (i < free.pos.size() && free.pos[i] <= lim) ++i;
            if (i < free.pos.size()) std::printf("free run: position error first above %.2f m at step %zu (%.2f s of game time)\n", lim, i + 1, free.t[i]);
            else std::printf("free run: position error stays below %.2f m (%zu steps, %.2f s)\n", lim, free.pos.size(), free.t.empty() ? 0.f : free.t.back());
        }
    }
    return 0;
}

int main(int argc, char** argv) {
    const std::vector<std::string> a(argv + 1, argv + argc);
    auto arg = [&](size_t i) { return i < a.size() ? a[i] : std::string(); };
    try {
        if (arg(0) == "census") return census(arg(1));
        if (arg(0) == "level") return level(arg(1), arg(2));
        if (arg(0) == "drive") {
            std::vector<fs::path> data;
            for (size_t i = 2; i < a.size(); ++i) data.push_back(arg(i));
            return drive(arg(1), data);
        }
        if (arg(0) == "tris") return tris(arg(1), arg(2));
        if (arg(0) == "welding") return welding(arg(1));
        if (arg(0) == "replay") {
            std::vector<fs::path> data;
            std::string csv;
            for (size_t i = 2; i < a.size(); ++i)
                if (a[i].size() > 4 && a[i].substr(a[i].size() - 4) == ".csv") csv = a[i];
                else data.push_back(a[i]);
            return replay(arg(1), data, csv);
        }
        if (arg(0) == "drop") return drop(arg(1), {std::stof(arg(2)), std::stof(arg(3)), std::stof(arg(4))}, a.size() > 5 ? std::stoi(arg(5)) : 120);
    } catch (const std::exception& e) {
        std::cerr << "error: " << e.what() << "\n";
        return 1;
    }
    std::cerr << "usage: bentley-physics-tool census DIR | level COOKED [MATCH] | tris COOKED NAME | welding DIR | drop COOKED X Y Z [N] | "
                 "replay CAPTURE DATA... [OUT.csv]\n";
    return 2;
}
