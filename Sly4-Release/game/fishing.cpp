// The fishing minigame: see fishing.h for the EBOOT functions.
#include "fishing.h"

#include "critters.h"
#include "player.h"
#include "agl/agl_internal.h"
#include "director.h"
#include "gui/gui_widget.h"
#include "world/hud.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace cane::sly4 {

namespace {

// the minigame's lifetime states (the directors' own names; FUN_003b4a44 / 3b4d24 / 3b5388 / 3b5720 / 3b6c30 by hash)
constexpr uint32_t kOnEnterTrack = 0xaac9dc92u, kLow = 0x623497b4u, kMed = 0x37e2e82cu, kHigh = 0x68d46da2u,
                   kOnEnterCapture = 0x8053f8cdu, kOnExitTrack = 0xb690ebceu, kExitLow = 0x6aa200a6u,
                   kExitMed = 0x6aa2031eu, kExitHigh = 0xe99c2a70u, kWrongButton = 0xf8ad2842u, kTimeout = 0x6236a6fau,
                   kCaptureFish = 0x7ca1a33fu, kCaptureLast = 0x096f2755u, kActivate = 0xcbf1c4f3u,
                   kIdle = 0x002237d4u, kIdleFast = 0x7b2e3209u, kMaxTrackTime = 0xe965b9b4u;
struct StateName {
    uint32_t hash;
    const char* name;
};
const StateName kNames[] = {
    {kOnEnterTrack, "OnEnterTrack"}, {kLow, "LowTrackThreshold"}, {kMed, "MedTrackThreshold"},
    {kHigh, "HighTrackThreshold"}, {kOnEnterCapture, "OnEnterCapture"}, {kOnExitTrack, "OnExitTrack"},
    {kExitLow, "onExitTrackLow"}, {kExitMed, "onExitTrackMed"}, {kExitHigh, "onExitTrackHigh"},
    {kWrongButton, "onWrongButtonPressed"}, {kTimeout, "onCaptureTimeout"}, {kCaptureFish, "OnCaptureFish"},
    {kCaptureLast, "OnCaptureLastFish"}, {kActivate, "Activate"}, {kIdle, "Idle"}, {kIdleFast, "faster"}};
const char* nameOf(uint32_t h) {
    for (const StateName& s : kNames)
        if (s.hash == h) return s.name;
    return "";
}

void vec(const ape::XmbNode& n, uint32_t key, float* out, int count) {
    const float def[3]{out[0], count > 1 ? out[1] : 0, count > 2 ? out[2] : 0};
    if (count == 3 && n.GetVec3(key, out, def) == 0) return;
    if (count == 2 && n.GetVec2(key, out, def) == 0) return;
    const char* v = n.GetString(key);
    if (!v) return;
    float f[3]{out[0], count > 1 ? out[1] : 0, count > 2 ? out[2] : 0};
    if (std::sscanf(v, " (%f , %f , %f", &f[0], &f[1], &f[2]) >= 1 || std::sscanf(v, "%f", &f[0]) == 1)
        for (int i = 0; i < count; ++i) out[i] = f[i];
}
std::string str(const ape::XmbNode& n, uint32_t key) {
    const char* v = n.GetString(key);
    return v ? v : "";
}
float clamp01(float v) { return std::clamp(v, 0.0f, 1.0f); }
// FUN_004a8458: towards the target by 1 - (1 - d)^(frames at 60 a second)
float ease(float cur, float target, float d, float dt) {
    if (d >= 0.9975f) return target;
    if (d <= 0.0025f) return cur;
    return cur + (target - cur) * (1.0f - std::pow(1.0f - d, dt * 60.0f));
}
// a matrix's rotation as a quaternion (x, y, z, w)
void toQuat(const world::Mat4& m, float q[4]) {
    const float t = m.at(0, 0) + m.at(1, 1) + m.at(2, 2);
    if (t > 0) {
        const float s = std::sqrt(t + 1.0f) * 2;
        q[3] = 0.25f * s, q[0] = (m.at(2, 1) - m.at(1, 2)) / s, q[1] = (m.at(0, 2) - m.at(2, 0)) / s, q[2] = (m.at(1, 0) - m.at(0, 1)) / s;
    } else if (m.at(0, 0) > m.at(1, 1) && m.at(0, 0) > m.at(2, 2)) {
        const float s = std::sqrt(1.0f + m.at(0, 0) - m.at(1, 1) - m.at(2, 2)) * 2;
        q[3] = (m.at(2, 1) - m.at(1, 2)) / s, q[0] = 0.25f * s, q[1] = (m.at(0, 1) + m.at(1, 0)) / s, q[2] = (m.at(0, 2) + m.at(2, 0)) / s;
    } else if (m.at(1, 1) > m.at(2, 2)) {
        const float s = std::sqrt(1.0f + m.at(1, 1) - m.at(0, 0) - m.at(2, 2)) * 2;
        q[3] = (m.at(0, 2) - m.at(2, 0)) / s, q[0] = (m.at(0, 1) + m.at(1, 0)) / s, q[1] = 0.25f * s, q[2] = (m.at(1, 2) + m.at(2, 1)) / s;
    } else {
        const float s = std::sqrt(1.0f + m.at(2, 2) - m.at(0, 0) - m.at(1, 1)) * 2;
        q[3] = (m.at(1, 0) - m.at(0, 1)) / s, q[0] = (m.at(0, 2) + m.at(2, 0)) / s, q[1] = (m.at(1, 2) + m.at(2, 1)) / s, q[2] = 0.25f * s;
    }
}
world::Mat4 fromQuat(const float q[4]) {
    world::Mat4 m;
    const float x = q[0], y = q[1], z = q[2], w = q[3];
    m.at(0, 0) = 1 - 2 * (y * y + z * z), m.at(0, 1) = 2 * (x * y - z * w), m.at(0, 2) = 2 * (x * z + y * w);
    m.at(1, 0) = 2 * (x * y + z * w), m.at(1, 1) = 1 - 2 * (x * x + z * z), m.at(1, 2) = 2 * (y * z - x * w);
    m.at(2, 0) = 2 * (x * z - y * w), m.at(2, 1) = 2 * (y * z + x * w), m.at(2, 2) = 1 - 2 * (x * x + y * y);
    return m;
}
// FUN_0074c0c8: the slerp of two quaternions
void slerp(const float a[4], const float b[4], float t, float out[4]) {
    float d = a[0] * b[0] + a[1] * b[1] + a[2] * b[2] + a[3] * b[3];
    float bb[4]{b[0], b[1], b[2], b[3]};
    if (d < 0) d = -d, bb[0] = -bb[0], bb[1] = -bb[1], bb[2] = -bb[2], bb[3] = -bb[3];
    float wa = 1 - t, wb = t;
    if (d < 0.9995f) {
        const float th = std::acos(d), s = std::sin(th);
        wa = std::sin((1 - t) * th) / s, wb = std::sin(t * th) / s;
    }
    float l = 0;
    for (int i = 0; i < 4; ++i) out[i] = a[i] * wa + bb[i] * wb, l += out[i] * out[i];
    l = std::sqrt(l);
    for (int i = 0; i < 4; ++i) out[i] /= l > 0 ? l : 1;
}

}  // namespace

void Fishing::read(const ape::XmbNode& element) {
    m_cfg = Config{};
    Config& c = m_cfg;
    for (ape::XmbNode n = element.FirstChild(); n; n = n.NextSibling()) {
        switch (n.NameHash()) {
        case 0x760cb725u:   // camera
            vec(n, 0x8aca5893u, c.camOffset, 3);   // OFFSET
            c.cameraName = str(n, 0x7d22bc63u);
            n.GetFloat(0xee3f6ae0u, &c.easeIn, 1.0f);
            n.GetFloat(0x230a334du, &c.easeOut, 0.25f);
            n.GetFloat(0x54b94dd1u, &c.panInterp, 0.15f);
            n.GetFloat(0x000110adu, &c.fov, 50.0f);
            n.GetFloat(0xdf8f4601u, &c.fovInterp, 0.4f);
            n.GetFloat(0x0460bcbdu, &c.trackFov, 25.0f);
            break;
        case 0x75181abau:   // the magnet
            c.magnetDef = str(n, 0x79f40122u);
            n.GetFloat(0x25dc2804u, &c.fastSpeed, 10.0f);
            n.GetFloat(0x1f434eecu, &c.height, 0.0f);
            c.idleClip = str(n, 0xbc0fa89fu);
            c.fastClip = str(n, 0x708ace28u);
            break;
        case 0x260494c8u: {   // the fish
            c.group = str(n, 0x9d597cd8u);
            c.lifetime = str(n, 0xcf4a1dd4u);
            n.GetBool(0x60fc5d53u, &c.autoCapture, false);
            n.GetInt(0xe2ab5482u, &c.count, 0);
            break;
        }
        case 0x04c5f92bu:   // track
            n.GetFloat(0xe965b9b4u, &c.trackTime, 0.0f);
            for (ape::XmbNode t = n.FirstChild(); t; t = t.NextSibling()) {
                const uint32_t h = t.NameHash();
                const int i = h == 0x0021d5a2u ? 2 : h == 0x000129acu ? 1 : h == 0x00012734u ? 0 : -1;
                if (i < 0) continue;
                t.GetFloat(0x4bf7a17au, &c.thresholds[i], c.thresholds[i]);
                c.thresholds[i] = clamp01(c.thresholds[i]);
            }
            break;
        case 0x04295faau:   // input
            vec(n, 0xe3848d9fu, c.dead, 2);
            vec(n, 0xe3848cb1u, c.full, 2);
            vec(n, 0x2443dee4u, c.speed, 2);
            break;
        case 0x0020ee58u:   // the fish's movement
            vec(n, 0x9b49d0e5u, c.point, 3);
            vec(n, 0xc629c924u, c.offset, 3);
            if (n.GetFloat(0xd19f7151u, &c.radius2, c.radius2) == 0) c.radius2 *= c.radius2;   // (squared when given)
            n.GetFloat(0xe8f7013bu, &c.rise, 0.0f);
            n.GetFloat(0x4a78c8ceu, &c.trackTurn, 1.0f);
            n.GetFloat(0x810aa162u, &c.turnInterp, 0.1f);
            n.GetFloat(0xae23bf2fu, &c.captureTime, 0.0f);
            n.GetFloat(0x660103cbu, &c.cooldown, 0.0f);
            n.GetFloat(0xa4c44a18u, &c.flight, 0.0f);
            c.moveClip = str(n, 0x31f8e7e5u);
            c.trackClip = str(n, 0x72bea0efu);
            break;
        case 0x0001151bu:   // the HUDs
            c.promptHud = str(n, 0xb908b96bu);
            c.counterHud = str(n, 0x521131d6u);
            c.captureStr = str(n, ape::HashName("captureStr"));
            break;
        default: break;
        }
    }
}

world::Entity* Fishing::magnet() const { return m_host.world ? m_host.world->Get(m_magnet) : nullptr; }

void Fishing::showCounter() {
    if (m_cfg.counterHud.empty() || !ape::Hud_Find(m_cfg.counterHud)) return;
    ape::Hud_Show(m_cfg.counterHud, std::to_string(m_caught));
    // (FUN_003632c8(hud, "%d" total, 1): the second text, the counter's denominator as the collectibles' counters have it)
    const ape::Hud* h = ape::Hud_Find(m_cfg.counterHud);
    if (h && h->texts.size() > 1)
        if (gui::Widget* d = gui::Gui_Find(h->texts[1].parentFrame + "." + h->texts[1].textFrame + ".3DText_Msg_Denominator"))
            d->SetString(std::to_string(m_cfg.count));
}

void Fishing::Start(const ape::XmbNode& element, Host host) {
    Stop();
    m_host = std::move(host);
    read(element);
    world::World& w = *m_host.world;
    for (const StateName& s : kNames)
        if (ape::HashName(s.name) != s.hash && m_host.trace)
            m_host.trace(std::string("fishing: state name ") + s.name + " does not hash to its code's value");
    m_active = true;
    m_fish.clear();
    m_tracked = -1, m_level = -1, m_caught = 0, m_captureTimer = 0, m_activated = false, m_activateDelay = 0.25f, m_tracking = false;
    // the minigame's director (+0x20)
    m_director = m_cfg.lifetime.empty() || !m_host.startScript ? nullptr : m_host.startScript(m_cfg.lifetime);
    // the spawner group's frame (+0x80)
    m_groupFrame = world::Mat4();
    for (const hp::Instance& in : w.Scene().instances)
        if (in.nameHash == ape::HashName(m_cfg.group)) {
            m_groupFrame = w.InstanceWorld(in);
            break;
        }
    showCounter();
    // the magnet on its body at the group's frame (FUN_000d6d28; FUN_003b34b0 then puts the entity on the body)
    // (RPCS3 build/ref/fish2: the body and the magnet stand h_1f434eec = 5 m above the group, -25.846 over -30.846; the
    // config's +0xcc, its use in the body's set-up not decoded)
    for (int k = 0; k < 3; ++k) m_body[k] = m_groupFrame.at(k, 3), m_vel[k] = 0;
    m_body[1] += m_cfg.height;
    if (!m_cfg.magnetDef.empty()) {
        world::Mat4 at = m_groupFrame;
        at.at(1, 3) = m_body[1];
        if (world::Entity* e = w.Spawn(m_cfg.magnetDef, at, m_cfg.magnetDef, m_cfg.magnetDef)) m_magnet = e->id;
    }
    magnetClip();
    // the fishing camera from the level camera (its axes and height), on the line through the magnet's point
    m_from = w.Camera().world, m_fromFov = w.Camera().fov;
    m_cam = m_from;
    if (const agl::Level* L = w.Render())
        if (const agl::CameraState* cs = L->camera(m_cfg.cameraName)) m_cam = cs->world;
    m_camFov = m_cfg.fov;
    {
        world::Mat4 mm = magnet() ? magnet()->world : m_groupFrame;
        float p[3];
        for (int r = 0; r < 3; ++r)
            p[r] = mm.at(r, 0) * m_cfg.camOffset[0] + mm.at(r, 1) * m_cfg.camOffset[1] + mm.at(r, 2) * m_cfg.camOffset[2] + mm.at(r, 3);
        const float dz = m_cam.at(1, 2);
        if (std::fabs(dz) > 1e-4f) {
            const float t = (m_cam.at(1, 3) - p[1]) / dz;
            for (int r = 0; r < 3; ++r) m_cam.at(r, 3) = p[r] + m_cam.at(r, 2) * t;
        }
    }
    m_blend = m_cfg.easeIn > 0 ? 0.0f : 1.0f;
    // the fish: the group's spawn callback (FUN_004566bc) and its spawners on (FUN_00454240)
    if (m_host.enableSpawner && !m_cfg.group.empty()) m_host.enableSpawner(m_cfg.group, true);
    if (m_host.trace) {
        char line[256];
        std::snprintf(line, sizeof line, "fishing: start (group %s, %d fish, magnet %s, camera %s eye %.2f %.2f %.2f)", m_cfg.group.c_str(),
                      m_cfg.count, m_cfg.magnetDef.c_str(), m_cfg.cameraName.c_str(), m_cam.at(0, 3), m_cam.at(1, 3), m_cam.at(2, 3));
        m_host.trace(line);
    }
}

void Fishing::Stop() {
    if (!m_active) return;
    m_active = false;
    if (m_host.world) {
        if (magnet()) m_host.world->Remove(m_magnet);
        for (const Fish& f : m_fish)
            if (f.state == 2 && m_host.world->Get(f.entity)) m_host.world->Remove(f.entity);
    }
    if (m_host.enableSpawner && !m_cfg.group.empty()) m_host.enableSpawner(m_cfg.group, false);
    if (!m_cfg.promptHud.empty()) ape::Hud_Hide(m_cfg.promptHud);
    if (!m_cfg.counterHud.empty() && ape::Hud_Find(m_cfg.counterHud)) ape::Hud_Hide(m_cfg.counterHud);
    if (m_director) m_director->ended = true;
    m_director = nullptr;
    m_magnet = -1;
    m_fish.clear();
    if (m_host.trace) m_host.trace("fishing: stop");
}

void Fishing::Spawned(const std::string& group, int entity) {
    if (!m_active || ape::HashName(group) != ape::HashName(m_cfg.group) || m_fish.size() >= 0x20) return;
    Fish f;
    f.entity = entity;
    m_fish.push_back(f);
}

void Fishing::send(world::Entity* e, uint32_t state, const char* name) {
    if (!e || !*name) return;
    if (e->lifetime) e->lifetime->ChangeState(name);
    else if (e->lifetimePending) e->pendingLifetimeState = name;
    (void)state;
}

void Fishing::sendAll(uint32_t state, const char* name) {
    if (!*name) return;
    send(magnet(), state, name);
    if (m_tracked >= 0 && m_host.world) send(m_host.world->Get(m_fish[size_t(m_tracked)].entity), state, name);
    if (m_director) m_director->ChangeState(name);
    if (m_host.trace) m_host.trace(std::string("fishing: ") + name);
}

// FUN_003b5388: the track begins (MaxTrackTime = the track time where a lifetime has that float)
void Fishing::enterTrack() {
    auto maxTime = [&](ape::Director* d) {
        if (d && d->vars.floats.count(kMaxTrackTime)) d->vars.floats[kMaxTrackTime] = m_cfg.trackTime;
    };
    if (world::Entity* e = magnet()) maxTime(e->lifetime);
    if (m_tracked >= 0)
        if (world::Entity* e = m_host.world->Get(m_fish[size_t(m_tracked)].entity)) maxTime(e->lifetime);
    maxTime(m_director);
    sendAll(kOnEnterTrack, nameOf(kOnEnterTrack));
}

// FUN_003b4d24: the thresholds the track fraction passed
void Fishing::thresholds(float fraction) {
    int i = -1;
    while (i < 2 && fraction > m_cfg.thresholds[i + 1]) ++i;
    if (i < 0 || i == m_level) return;
    m_level = i;
    const uint32_t s = i == 0 ? kLow : i == 1 ? kMed : kHigh;
    sendAll(s, nameOf(s));
}

// FUN_003b4a44: the track ends (captured, or OnExitTrack + why)
void Fishing::exitTrack(bool captured, bool single, bool timeout) {
    if (!m_cfg.promptHud.empty()) ape::Hud_Hide(m_cfg.promptHud);
    const uint32_t why = m_level == 0 ? kExitLow : m_level == 1 ? kExitMed : m_level == 2 ? kExitHigh : 0;
    auto to = [&](world::Entity* e, bool director) {
        if (captured) {
            const uint32_t s = director && m_caught >= m_cfg.count ? kCaptureLast : kCaptureFish;
            if (director) {
                if (m_director) m_director->ChangeState(nameOf(s));
            } else {
                send(e, s, nameOf(s));
            }
            return;
        }
        const uint32_t s = single ? kWrongButton : timeout ? kTimeout : why;
        if (director) {
            if (m_director) m_director->ChangeState(nameOf(kOnExitTrack)), m_director->ChangeState(nameOf(s));
        } else {
            send(e, kOnExitTrack, nameOf(kOnExitTrack));
            send(e, s, nameOf(s));
        }
    };
    to(magnet(), false);
    m_tracking = false;
    if (m_tracked >= 0) to(m_host.world->Get(m_fish[size_t(m_tracked)].entity), false);
    to(nullptr, true);
    if (m_host.trace) {
        const char* s = captured ? nameOf(m_caught >= m_cfg.count ? kCaptureLast : kCaptureFish)
                                 : nameOf(single ? kWrongButton : timeout ? kTimeout : why);
        m_host.trace(std::string("fishing: ") + (captured ? "" : "OnExitTrack ") + s + " (" + std::to_string(m_caught) + " / " +
                     std::to_string(m_cfg.count) + ")");
    }
    m_level = -1;
    m_tracked = -1;
}

// FUN_003b5170: a fish's point (its frame x h_c629c924, plus the group's rotation x h_9b49d0e5)
bool Fishing::trackPoint(int entity, float out[3]) const {
    const world::Entity* e = m_host.world->Get(entity);
    if (!e) return false;
    const world::Mat4& m = e->world;
    for (int r = 0; r < 3; ++r)
        out[r] = m.at(r, 0) * m_cfg.offset[0] + m.at(r, 1) * m_cfg.offset[1] + m.at(r, 2) * m_cfg.offset[2] + m.at(r, 3) +
                 m_groupFrame.at(r, 0) * m_cfg.point[0] + m_groupFrame.at(r, 1) * m_cfg.point[1] + m_groupFrame.at(r, 2) * m_cfg.point[2];
    return true;
}

// FUN_003b55b8: the nearest free fish within the radius of the magnet (x-z), not fleeing
int Fishing::nearest() const {
    int best = -1;
    float bestD = 3.4028235e38f;
    for (size_t i = 0; i < m_fish.size(); ++i) {
        const Fish& f = m_fish[i];
        if (f.state != 0 || !m_host.world->Get(f.entity)) continue;
        if (m_host.critters && m_host.critters->StateOf(f.entity) == Critters::kFleeState) continue;
        float p[3];
        if (!trackPoint(f.entity, p)) continue;
        const float d = (p[0] - m_body[0]) * (p[0] - m_body[0]) + (p[2] - m_body[2]) * (p[2] - m_body[2]);
        if (d < bestD && d <= m_cfg.radius2) bestD = d, best = int(i);
    }
    return best;
}

// FUN_003b6760: the left stick -> the body's velocity along its x and z axes (per axis: below the dead zone as it is,
// from it the speed x the stick, from "full" the full speed). FUN_003b39a8 builds a 1 m sphere on collision layer 4.
void Fishing::moveMagnet(float dt, const ape::PadState& pad) {
    float s[2]{(float(pad.lx) - 128.0f) / 127.0f, (float(pad.ly) - 128.0f) / 127.0f};
    for (int i = 0; i < 2; ++i) {
        s[i] = std::clamp(s[i], -1.0f, 1.0f);
        if (m_cfg.dead[i] <= std::fabs(s[i])) {
            float v = s[i];
            if (m_cfg.full[i] <= std::fabs(v)) v = v < 0 ? -1.0f : 1.0f;
            s[i] = v * m_cfg.speed[i];
        }
    }
    for (int r = 0; r < 3; ++r) m_vel[r] = m_groupFrame.at(r, 0) * s[0] + m_groupFrame.at(r, 2) * s[1];
    bphys::Vec3 delta{m_vel[0] * dt, m_vel[1] * dt, m_vel[2] * dt};
    bphys::Transform from;
    from.t = {m_body[0], m_body[1], m_body[2]};
    const bphys::World* collision = m_host.player ? m_host.player->CollisionWorld() : nullptr;
    const bphys::SphereShape sphere(1.0f);
    const uint32_t filter = bphys::GroupFilter::calcFilterInfo(4);
    for (int pass = 0; pass < 4; ++pass) {
        if (dot(delta, delta) < 1e-12f) break;
        const bphys::Vec3 to = from.t + delta;
        bphys::CastHit hit;
        if (!collision || !collision->linearCast(sphere, from, to, hit, filter) || dot(delta, hit.normal) >= 0) {
            from.t = to;
            break;
        }
        from.t += delta * hit.fraction;
        delta = (delta - hit.normal * dot(delta, hit.normal)) * (1 - hit.fraction);
    }
    m_body[0] = from.t.x, m_body[1] = from.t.y, m_body[2] = from.t.z;
    if (world::Entity* e = magnet()) {   // FUN_003b34b0: the entity on its body
        world::Mat4 m = m_groupFrame;
        for (int k = 0; k < 3; ++k) m.at(k, 3) = m_body[k];
        m_host.world->SetTransform(*e, m);
    }
}

// FUN_003b3298: the magnet's clip and lifetime state by its speed (not while tracking)
void Fishing::magnetClip() {
    world::Entity* e = magnet();
    if (!e) return;
    const float speed = std::sqrt(m_vel[0] * m_vel[0] + m_vel[1] * m_vel[1] + m_vel[2] * m_vel[2]);
    const bool fast = m_cfg.fastSpeed <= speed;
    const std::string& clip = fast ? m_cfg.fastClip : m_cfg.idleClip;
    const uint32_t state = fast ? kIdleFast : kIdle;
    if (!clip.empty() && (!e->player.clip || e->player.done || e->player.end != world::EndState::Loop ||
                          ape::HashName(e->setClip ? e->setClip->name : std::string()) != ape::HashName(clip)))
        m_host.world->PlayAnim(*e, clip, 1.0f, 0.25f, world::EndState::Loop, false);
    if (!m_tracking && e->lifetime && ape::HashName(e->lifetime->state) != state) e->lifetime->ChangeState(nameOf(state));
}

// FUN_003b6420: the FOV (tracking: h_0460bcbd) and the eye on the line through the magnet's point, eased
void Fishing::updateCamera(float dt) {
    m_camFov = ease(m_camFov, m_tracked >= 0 ? m_cfg.trackFov : m_cfg.fov, m_cfg.fovInterp, dt);
    const world::Mat4 mm = magnet() ? magnet()->world : m_groupFrame;
    float p[3];
    for (int r = 0; r < 3; ++r)
        p[r] = mm.at(r, 0) * m_cfg.camOffset[0] + mm.at(r, 1) * m_cfg.camOffset[1] + mm.at(r, 2) * m_cfg.camOffset[2] + mm.at(r, 3);
    const float dz = m_cam.at(1, 2);
    if (std::fabs(dz) > 1e-5f) {
        const float t = (m_cam.at(1, 3) - p[1]) / dz;
        for (int r = 0; r < 3; ++r) m_cam.at(r, 3) = ease(m_cam.at(r, 3), p[r] + m_cam.at(r, 2) * t, m_cfg.panInterp, dt);
    }
    if (m_blend < 1) m_blend = std::min(1.0f, m_blend + dt / m_cfg.easeIn);
}

bool Fishing::Camera(world::Mat4* out, float* fov) const {
    if (!m_active) return false;
    if (m_blend >= 1) {
        *out = m_cam, *fov = m_camFov;
        return true;
    }
    // (FUN_000fc040: the ease from the view before over EaseInTime)
    const float t = m_blend * m_blend * (3 - 2 * m_blend);
    world::Mat4 m = m_cam;
    for (int c = 0; c < 4; ++c)
        for (int r = 0; r < 3; ++r) m.at(r, c) = m_from.at(r, c) + (m_cam.at(r, c) - m_from.at(r, c)) * t;
    // (the axes made unit and square again: z, then y = z x x, then x)
    float z[3]{m.at(0, 2), m.at(1, 2), m.at(2, 2)}, x[3]{m.at(0, 0), m.at(1, 0), m.at(2, 0)};
    auto norm = [](float v[3]) {
        const float l = std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
        if (l > 0) v[0] /= l, v[1] /= l, v[2] /= l;
    };
    norm(z);
    float y[3]{z[1] * x[2] - z[2] * x[1], z[2] * x[0] - z[0] * x[2], z[0] * x[1] - z[1] * x[0]};
    norm(y);
    x[0] = y[1] * z[2] - y[2] * z[1], x[1] = y[2] * z[0] - y[0] * z[2], x[2] = y[0] * z[1] - y[1] * z[0];
    for (int r = 0; r < 3; ++r) m.at(r, 0) = x[r], m.at(r, 1) = y[r], m.at(r, 2) = z[r];
    *out = m;
    *fov = m_fromFov + (m_camFov - m_fromFov) * t;
    return true;
}

bool Fishing::PilotView(float magnet[3], float target[3], float ax[3], float az[3], bool* capture) const {
    if (!m_active) return false;
    for (int k = 0; k < 3; ++k) magnet[k] = m_body[k], ax[k] = m_groupFrame.at(k, 0), az[k] = m_groupFrame.at(k, 2);
    *capture = m_tracked >= 0 && m_cfg.trackTime <= m_fish[size_t(m_tracked)].timer;
    const int i = m_tracked >= 0 ? m_tracked : nearestAny();
    return i >= 0 && trackPoint(m_fish[size_t(i)].entity, target);
}

// (the pilot's: the nearest free fish at any distance)
int Fishing::nearestAny() const {
    int best = -1;
    float bestD = 3.4028235e38f;
    for (size_t i = 0; i < m_fish.size(); ++i) {
        float p[3];
        if (m_fish[i].state != 0 || !trackPoint(m_fish[i].entity, p)) continue;
        const float d = (p[0] - m_body[0]) * (p[0] - m_body[0]) + (p[2] - m_body[2]) * (p[2] - m_body[2]);
        if (d < bestD) bestD = d, best = int(i);
    }
    return best;
}

void Fishing::fishFrame(float dt, uint32_t pressed) {
    world::World& w = *m_host.world;
    // exactly one button newly pressed
    const bool single = pressed != 0 && (pressed & (pressed - 1)) == 0;
    if (m_tracked < 0) {
        m_tracked = nearest();
        if (m_tracked >= 0) {
            m_tracking = true;
            enterTrack();
        }
    }
    const float groupY = m_groupFrame.at(1, 3);
    for (size_t i = 0; i < m_fish.size(); ++i) {
        Fish& f = m_fish[i];
        world::Entity* e = w.Get(f.entity);
        if (!e) continue;
        bool landed = false;
        const bool tracked = m_tracked == int(i);
        if (!tracked) {
            if (f.state == 1) {   // cooling down
                f.timer -= dt;
                if (f.timer <= 0) f.timer = 0, f.state = 0;
            } else if (f.state == 2) {   // caught: to the magnet with a cosine ease
                f.timer -= dt;
                if (f.timer <= 0) f.timer = 0, landed = true;
                const float a = m_cfg.flight > 0 ? 1.0f - f.timer / m_cfg.flight : 1.0f;
                const float ez = (std::cos(-(a * 3.14159265f - 3.14159265f)) + 1.0f) * 0.5f;
                static const float ident[4]{0, 0, 0, 1};
                float q[4];
                slerp(f.q0, ident, ez, q);
                world::Mat4 local = fromQuat(q);
                local.at(0, 3) = f.p0[0] + (0 - f.p0[0]) * ez, local.at(1, 3) = f.p0[1], local.at(2, 3) = f.p0[2] + (0 - f.p0[2]) * ez;
                const world::Mat4 mm = magnet() ? magnet()->world : m_groupFrame;
                w.SetTransform(*e, mm * local);
            }
        } else {
            float p[3];
            const bool lost = !trackPoint(f.entity, p) ||
                              m_cfg.radius2 < (p[2] - m_body[2]) * (p[2] - m_body[2]) + (p[0] - m_body[0]) * (p[0] - m_body[0]);
            auto cool = [&]() {
                f.state = 1;
                f.timer = (m_cfg.trackTime > 0 ? f.timer / m_cfg.trackTime : 0) * m_cfg.cooldown;
            };
            if (lost) {
                cool();
                exitTrack(false, false, false);
            } else if (m_cfg.trackTime <= f.timer) {   // capture: Cross within the capture time
                if (!m_cfg.autoCapture && !(pressed & 0x80u)) {
                    static const bool exitOnSingle = m_host.tuning && m_host.tuning("Mechanic.Fishing.ExitCaptureOnSingleInput", 0) != 0;
                    m_captureTimer += dt;
                    if ((single && exitOnSingle) || m_cfg.captureTime < m_captureTimer) {
                        cool();
                        exitTrack(false, single, !single);
                    }
                } else {
                    if (!m_host.blocked || !m_host.blocked()) {
                        ++m_caught;
                        showCounter();
                    }
                    f.state = 2;
                    if (m_host.critters) m_host.critters->Release(f.entity, "Death");
                    f.timer = m_cfg.flight;
                    // (FUN_003b4ec0: its frame in the magnet's, attached to it)
                    const world::Mat4 mm = magnet() ? magnet()->world : m_groupFrame;
                    const world::Mat4 local = mm.inverseAffine() * e->world;
                    toQuat(local, f.q0);
                    for (int k = 0; k < 3; ++k) f.p0[k] = local.at(k, 3);
                    exitTrack(true, false, false);
                }
            } else {   // tracking: the time grows to the track time
                f.timer = std::clamp(f.timer + dt, 0.0f, m_cfg.trackTime);
                thresholds(m_cfg.trackTime > 0 ? f.timer / m_cfg.trackTime : 0);
                if (m_cfg.trackTime <= f.timer) {
                    if (!m_cfg.autoCapture && !m_cfg.promptHud.empty() && ape::Hud_Find(m_cfg.promptHud))
                        ape::Hud_Show(m_cfg.promptHud, m_cfg.captureStr);
                    sendAll(kOnEnterCapture, nameOf(kOnEnterCapture));
                    m_captureTimer = 0;
                }
            }
        }
        if (f.state != 2) {
            // its height: the group's + h_e8f7013b x the track (or cool-down) fraction
            const float span = f.state == 1 ? m_cfg.cooldown : m_cfg.trackTime;
            const float frac = span > 0 ? f.timer / span : 0;
            world::Mat4 m = e->world;
            m.at(1, 3) = m_cfg.rise * frac + groupY;
            w.SetTransform(*e, m);
            // the tracked fish turns at h_4a78c8ce (eased by h_810aa162) and moves with TrackedMove
            const bool isTracked = m_tracked == int(i);
            f.turnTarget = isTracked ? m_cfg.trackTurn : 1.0f;
            if (f.turnTarget != f.turn) f.turn = ease(f.turn, f.turnTarget, m_cfg.turnInterp, dt);
            if (m_host.critters) {
                m_host.critters->SetTurnScale(f.entity, f.turn);
                m_host.critters->SetMoveClip(f.entity, isTracked ? m_cfg.trackClip : m_cfg.moveClip);
            }
        }
        if (landed) {
            w.Remove(f.entity);
            if (m_tracked > int(i)) --m_tracked;
            m_fish.erase(m_fish.begin() + long(i));
            --i;
            if (m_cfg.count <= m_caught && m_host.complete) {
                if (m_host.trace) m_host.trace("fishing: every fish caught");
                m_host.complete();
            }
        }
    }
}

void Fishing::Update(float dt, const ape::PadState& pad, uint32_t pressed) {
    if (!m_active || !m_host.world) return;
    // (FUN_003b6c30 state 3) "activate" once every fish is there and 0.25 s passed
    const bool blocked = m_host.blocked && m_host.blocked();
    if (!blocked && !m_activated && (m_activateDelay -= dt) <= 0 && m_cfg.count <= int(m_fish.size())) {
        if (m_director) m_director->ChangeState(nameOf(kActivate));
        m_activated = true;
        showCounter();
        if (m_host.trace) m_host.trace("fishing: activate (" + std::to_string(m_fish.size()) + " fish)");
    }
    moveMagnet(dt, pad);
    magnetClip();
    updateCamera(dt);
    fishFrame(dt, pressed);
}

}  // namespace cane::sly4
