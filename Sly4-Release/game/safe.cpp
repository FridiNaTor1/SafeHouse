// The episodes' safes: see safe.h.
#include "safe.h"

#include "teleporters.h"

#include "../../ape-common/world/hud.h"
#include "name_hash.h"
#include "xmbl.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace cane::sly4 {

namespace {

constexpr uint32_t kSafeClass = 0x0026b78du;      // "Safe" (FUN_000ca038's entity type switch -> FUN_001e6b18)
constexpr uint32_t kEpisodeSafe = 0x8624af0bu;    // INST_Safe1: the one FUN_002df198 binds to the episode
// the retail frame: the per-frame quantities (the turn speed, the eases) are per PS3 frame, 1/30 s (the game runs at 30
// fps, as player.cpp kPs3Frame; RPCS3 dial2: see notes/PROGRESS.md)
constexpr float kFrameRate = 30.0f;
constexpr float kDeg = 0.017453292f;
// FUN_0046428c's window for the SIXAXIS mean (0x1e757c: 0.25 s), the length test (1e-5)
constexpr double kTiltWindow = 0.25;

std::string str(const ape::XmbNode& n, uint32_t key, const char* fallback = "") {
    const char* v = n ? n.GetString(key) : nullptr;
    return v ? v : fallback;
}
float num(const ape::XmbNode& n, uint32_t key, float fallback) {
    float v = fallback;
    if (n) n.GetFloat(key, &v, fallback);
    return v;
}

// FUN_0056a490: the rotation of `radians` about the axis (DAT_01164b70)
world::Mat4 axisRotation(float radians, const float axis[3]) {
    const float c = std::cos(radians), s = std::sin(radians), t = 1 - c;
    const float x = axis[0], y = axis[1], z = axis[2];
    world::Mat4 m;
    m.at(0, 0) = t * x * x + c, m.at(0, 1) = t * x * y - s * z, m.at(0, 2) = t * x * z + s * y;
    m.at(1, 0) = t * x * y + s * z, m.at(1, 1) = t * y * y + c, m.at(1, 2) = t * y * z - s * x;
    m.at(2, 0) = t * x * z - s * y, m.at(2, 1) = t * y * z + s * x, m.at(2, 2) = t * z * z + c;
    return m;
}

// the axis the gears turn about (DAT_01164b70, read in RPCS3: see notes/PROGRESS.md)
const float kAxis[3]{0, 0, 1};

// a fraction a frame at the retail rate, over dt
float ease(float d, float dt) { return 1.0f - std::pow(1.0f - std::clamp(d, 0.0f, 1.0f), dt * kFrameRate); }

world::Mat4 lerpView(const world::Mat4& a, const world::Mat4& b, float t) {
    // (the axes lerped and made orthonormal again; the eye lerped)
    world::Mat4 m;
    float x[3], y[3], z[3];
    for (int r = 0; r < 3; ++r) {
        x[r] = a.at(r, 0) + (b.at(r, 0) - a.at(r, 0)) * t;
        y[r] = a.at(r, 1) + (b.at(r, 1) - a.at(r, 1)) * t;
        z[r] = a.at(r, 2) + (b.at(r, 2) - a.at(r, 2)) * t;
        m.at(r, 3) = a.at(r, 3) + (b.at(r, 3) - a.at(r, 3)) * t;
    }
    auto norm = [](float v[3]) {
        const float l = std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
        if (l > 1e-6f) v[0] /= l, v[1] /= l, v[2] /= l;
    };
    norm(z);
    // x = y cross z, y = z cross x
    x[0] = y[1] * z[2] - y[2] * z[1], x[1] = y[2] * z[0] - y[0] * z[2], x[2] = y[0] * z[1] - y[1] * z[0];
    norm(x);
    y[0] = z[1] * x[2] - z[2] * x[1], y[1] = z[2] * x[0] - z[0] * x[2], y[2] = z[0] * x[1] - z[1] * x[0];
    for (int r = 0; r < 3; ++r) m.at(r, 0) = x[r], m.at(r, 1) = y[r], m.at(r, 2) = z[r];
    return m;
}

}  // namespace

int Safes::find(const std::string& name) const {
    const uint32_t h = ape::HashName(name);
    for (size_t i = 0; i < m_safes.size(); ++i)
        if (ape::HashName(m_safes[i].name) == h) return int(i);
    return -1;
}

void Safes::Load(Host host, Teleporters& interact, bool opened) {
    m_host = std::move(host);
    m_interact = &interact;
    m_safes.clear();
    m_active = -1;
    world::World& w = *m_host.world;
    for (const auto& ep : w.Entities()) {
        if (!ep || !ep->def || !ep->def->node || ep->def->node.NameHash() != kSafeClass) continue;
        const world::Entity& e = *ep;
        const ape::XmbNode d = e.def->node;
        Safe s;
        s.name = e.name, s.entity = e.id;
        // the definition (FUN_001e6300)
        const uint32_t gearKeys[3][3] = {{0xcaf309b3u, 0x4b3b3eceu, 0xa3bb4824u},    // big: gear, glow, arrow glow
                                         {0x07ab8180u, 0xda59999bu, 0xf86846f7u},    // mid
                                         {0xca9b378eu, 0x00f161a9u, 0xa4c980a9u}};   // small
        const uint32_t easeKeys[3] = {0x19c09ddeu, 0xc55ef4ebu, 0x6af36019u};
        const uint32_t clickKeys[3] = {0xdb732e22u, 0x5977f5afu, 0xdb1b5bfdu};
        const uint32_t confirmKeys[3] = {0xcd553c2au, 0x3b15e5b7u, 0xccfd6a05u};
        for (int g = 0; g < 3; ++g) {
            Gear& gear = s.gears[g];
            gear.part = str(d, gearKeys[g][0]), gear.glow = str(d, gearKeys[g][1]), gear.arrow = str(d, gearKeys[g][2]);
            gear.ease = num(d, easeKeys[g], 0.0f);
            gear.click = str(d, clickKeys[g]), gear.confirm = str(d, confirmKeys[g]);
        }
        s.doorArrow = str(d, 0x1f114a8au);
        s.tolerance = num(d, 0x16dd189au, 0.0f);
        const float defOffset[3]{0, 0, 0};
        d.GetVec3(0x81785ff8u, s.camOffset, s.camOffset);   // (CameraOffset)
        s.camFov = num(d, 0x91b5cb68u, 55.0f);   // (CameraFOV)
        s.camBlend = num(d, 0x462137c5u, 0.5f);
        s.time = num(d, 0xca7ea426u, 0.0f);
        s.spawnDelay = num(d, ape::HashName("SpawnDelayTime"), 0.0f);
        s.speed = num(d, 0x3ef33b23u, 4.0f);
        s.reset = str(d, ape::HashName("SoundReset")), s.open = str(d, ape::HashName("SoundOpen"));
        s.timerHud = str(d, 0x8dac3405u), s.promptHud = str(d, 0x07e04656u);
        // the instance record (FUN_001e6d78: the <instances> entry of this entity, over the definition's)
        s.treasure = str(d, 0x06556689u), s.openScript = str(d, 0x675c8395u);
        d.GetVec3(0xc88e4511u, s.spawnOffset, defOffset);
        if (const ape::XmbNode in = m_host.instanceRecord ? m_host.instanceRecord(e.name) : ape::XmbNode()) {
            if (const std::string t = str(in, 0x06556689u); !t.empty()) s.treasure = t;
            if (const std::string o = str(in, 0x675c8395u); !o.empty()) s.openScript = o;
            in.GetVec3(0xc88e4511u, s.spawnOffset, s.spawnOffset);
        }
        // the gears' nodes (FUN_001e57e8: by name; the glows hidden) and the angles (FUN_001e5cd8)
        world::Entity* me = w.Get(e.id);
        for (Gear& g : s.gears) {
            g.parts = w.PartsUnderNode(*me, g.part, &g.node, &g.parent);
            for (int p : g.parts) g.rest.push_back(me->parts[size_t(p)].local);
            setPart(s, g.glow, false);
            setPart(s, g.arrow, false);
        }
        setPart(s, s.doorArrow, false);
        char line[512];
        std::snprintf(line, sizeof line,
                      "safe %s (%s) at %.2f %.2f %.2f facing %.3f %.3f: treasure %s, open script %s, gears %zu / %zu / %zu parts, time %.1f, tolerance %.1f, speed %.1f",
                      s.name.c_str(), e.def->name.c_str(), e.world.at(0, 3), e.world.at(1, 3), e.world.at(2, 3), e.world.at(0, 2), e.world.at(2, 2),
                      s.treasure.c_str(), s.openScript.c_str(), s.gears[0].parts.size(), s.gears[1].parts.size(), s.gears[2].parts.size(), s.time,
                      s.tolerance, s.speed);
        trace(line);
        m_safes.push_back(std::move(s));
        Safe& added = m_safes.back();
        // (FUN_001e5cd8: closed with its random angles, the gears placed at them)
        close(added, false);
        for (Gear& g : added.gears) g.shown = g.target, applyGear(added, g);
        // its Interact component: FUN_002df198 binds the episode's (INST_Safe1): available, or disabled when opened (the
        // component's flag 0x200000 and state 3); another safe keeps its definition's StartAvailable (CompInteract_SafeA:
        // 0, so disabled)
        bool startAvailable = true;
        if (const ape::XmbNode it = InteractOf(*e.def)) it.GetBool(ape::HashName("StartAvailable"), &startAvailable, true);
        int state = startAvailable ? 0 : 3;
        if (ape::HashName(added.name) == kEpisodeSafe) state = opened ? 3 : 0;
        interact.AddInteract(w, added.name, added.entity, state);
        if (state == 3) added.state = 0;   // (its lifetime's "disabled": SafeA_Idle_Open held)
        if (ape::HashName(added.name) == kEpisodeSafe && m_host.saveState) m_host.saveState(state);
    }
}

void Safes::setPart(Safe& s, const std::string& part, bool visible) {
    if (part.empty()) return;
    if (world::Entity* e = m_host.world->Get(s.entity)) m_host.world->SetPartVisible(*e, part, visible);
}

// the gear's node turned to its shown angle about the axis (its translation kept: FUN_001e79a8's tail); the parts under
// it follow
void Safes::applyGear(Safe& s, Gear& g) {
    world::Entity* e = m_host.world->Get(s.entity);
    if (!e || g.parts.empty()) return;
    // the node's local rotation replaced by the turn about the axis, its translation in its parent kept (FUN_0057d080:
    // the parts under it follow)
    const world::Mat4 inParent = g.parent.inverse() * g.node;
    world::Mat4 local = axisRotation(g.shown * kDeg, kAxis);
    for (int r = 0; r < 3; ++r) local.at(r, 3) = inParent.at(r, 3);
    const world::Mat4 toNode = g.parent * local * g.node.inverse();
    for (size_t i = 0; i < g.parts.size(); ++i)
        if (size_t(g.parts[i]) < e->parts.size()) e->parts[size_t(g.parts[i])].local = toNode * g.rest[i];
}

// FUN_001e5398: closed (state 0): new random angles, the glows off, the HUDs hidden; `reset`: the user let go
// (FUN_002b7704) and the timer HUD goes; SafeA_Idle_Closed
void Safes::close(Safe& s, bool reset) {
    s.state = 0, s.stateTime = 0;
    // (the big gear 300 .. 330: the decompiled test (rng & 1) + 360 != 1 always holds; the mid one -290 .. -70, the
    // small one 430 .. 650)
    const float big = randomUnit() * 30.0f + 300.0f;
    s.gears[0].target = s.gears[0].start = big;
    const float mid = randomUnit() * 220.0f + 70.0f - 360.0f;
    const float small = randomUnit() * 220.0f + 70.0f + 360.0f;
    s.gears[1].target = s.gears[1].start = mid;
    s.gears[2].target = s.gears[2].start = small;
    s.timer = 0;
    for (Gear& g : s.gears) setPart(s, g.glow, false), setPart(s, g.arrow, false);
    setPart(s, s.doorArrow, false);
    if (!s.timerHud.empty() && ape::Hud_Find(s.timerHud)) ape::Hud_Hide(s.timerHud);
    if (!s.promptHud.empty() && ape::Hud_Find(s.promptHud) && s.promptShown) ape::Hud_Hide(s.promptHud);
    if (ape::Hud_Find("FX_PS3Controller") && s.tiltHud) ape::Hud_Hide("FX_PS3Controller");
    s.promptShown = s.tiltHud = false;
    if (reset) {
        if (m_host.sound && !s.reset.empty()) m_host.sound(s.reset);
        const int i = int(&s - m_safes.data());
        if (m_active == i) {
            end(s);
            m_active = -1;
            if (m_interact) m_interact->Release(*m_host.world, s.name);   // FUN_002b7704: available again
            if (ape::HashName(s.name) == kEpisodeSafe && m_host.saveState) m_host.saveState(0);
        }
    }
    if (world::Entity* e = m_host.world->Get(s.entity))
        m_host.world->PlayAnim(*e, "SafeA_Idle_Closed", 1.0f, 0.25f, world::EndState::Authored, false);
}

// FUN_001e70d0: the gears snapped to new random angles (the opened safe's), their glows off
void Safes::resetGears(Safe& s) {
    const float big = randomUnit() * 30.0f + 300.0f;
    const float mid = randomUnit() * 220.0f + 70.0f;
    const float small = randomUnit() * 220.0f + 70.0f;
    const float a[3]{big, mid, small};
    for (int g = 0; g < 3; ++g) {
        s.gears[g].shown = s.gears[g].target = a[g];
        applyGear(s, s.gears[g]);
        setPart(s, s.gears[g].glow, false), setPart(s, s.gears[g].arrow, false);
    }
    setPart(s, s.doorArrow, false);
}

int Safes::drawControl(Safe& s) {
    if (s.pool.empty()) return -1;
    const size_t k = std::min(s.pool.size() - 1, size_t(randomUnit() * float(s.pool.size())));
    const int c = s.pool[k];
    s.pool[k] = s.pool.back();
    s.pool.pop_back();
    if (c == 2) {
        m_tilt.clear();   // (the tilt's mean starts from this gear's readings)
        if (m_host.tiltRecentre) m_host.tiltRecentre();
    }
    return c;
}

bool Safes::Use(const std::string& name, int seat, const world::Mat4& camera, float fov) {
    const int i = find(name);
    if (i < 0 || m_active >= 0 || !m_interact) return false;
    Safe& s = m_safes[size_t(i)];
    // FUN_002b72dc: the use test (FUN_002e74c8 for the episode's safe), then "active"
    if (ape::HashName(s.name) == kEpisodeSafe && m_host.canOpen && !m_host.canOpen()) {
        if (m_host.refused) m_host.refused();
        trace("safe " + s.name + ": refused (bottles)");
        return false;
    }
    if (!m_interact->Begin(*m_host.world, s.name)) return false;
    m_active = i, m_seat = seat;
    world::Entity* e = m_host.world->Get(s.entity);
    // vf 0xf8 FUN_001e8ab0: the camera (the safe's frame: x = -its x, y up, the eye at CameraOffset), blended in
    if (e) {
        // (the original's rows: right = -x, up = the world's up, the third -z, the eye at x * CameraOffset.x + up *
        // CameraOffset.y + z * CameraOffset.z with z = -the safe's z: in front of the door, looking at it; our camera
        // matrix is right-handed, looking down its -z: the back axis is the safe's z, right = up x back)
        const world::Mat4& f = e->world;
        float back[3]{f.at(0, 2), f.at(1, 2), f.at(2, 2)}, up[3]{0, 1, 0};
        const float bl = std::sqrt(back[0] * back[0] + back[1] * back[1] + back[2] * back[2]);
        for (float& v : back) v /= bl > 1e-6f ? bl : 1.0f;
        float right[3]{up[1] * back[2] - up[2] * back[1], up[2] * back[0] - up[0] * back[2], up[0] * back[1] - up[1] * back[0]};
        const float rl = std::sqrt(right[0] * right[0] + right[1] * right[1] + right[2] * right[2]);
        for (float& v : right) v /= rl > 1e-6f ? rl : 1.0f;
        const float y[3]{back[1] * right[2] - back[2] * right[1], back[2] * right[0] - back[0] * right[2], back[0] * right[1] - back[1] * right[0]};
        world::Mat4 cam;
        for (int r = 0; r < 3; ++r) {
            cam.at(r, 0) = right[r], cam.at(r, 1) = y[r], cam.at(r, 2) = back[r];
            // (x = -the safe's x, z = -the safe's z, as the original's offset is applied)
            cam.at(r, 3) = f.at(r, 3) - f.at(r, 0) / std::max(bl, 1e-6f) * s.camOffset[0] + up[r] * s.camOffset[1] - back[r] * s.camOffset[2];
        }
        m_toCam = cam;
    }
    m_fromCam = camera, m_fromFov = fov, m_toFov = s.camFov, m_camBlend = s.camBlend, m_camTime = 0;
    if (m_host.showUser) m_host.showUser(seat, false);
    if (m_host.holdWorld) m_host.holdWorld(true);
    if (!s.timerHud.empty() && ape::Hud_Find(s.timerHud)) ape::Hud_Show(s.timerHud, "", -1);
    s.pool = {0, 1, 2};
    s.gear = 0;
    s.timer = s.time;
    s.control = drawControl(s);
    s.promptChanged = true, s.promptShown = false;
    s.state = 1, s.stateTime = 0;
    m_tilt.clear();
    char line[160];
    std::snprintf(line, sizeof line, "safe %s used (player %d): control %d, angles %.1f %.1f %.1f", s.name.c_str(), seat + 1, s.control,
                  s.gears[0].target, s.gears[1].target, s.gears[2].target);
    trace(line);
    return true;
}

// vf 0xfc FUN_001e9050: the camera popped, the user shown, the guards let go
void Safes::end(Safe& s) {
    (void)s;
    if (m_host.showUser) m_host.showUser(m_seat, true);
    if (m_host.holdWorld) m_host.holdWorld(false);
}

// FUN_001e77c8: the control's prompt (the sticks: RightButtonAction's text; the tilt: FX_PS3Controller)
void Safes::prompts(Safe& s) {
    if (s.control < 0) return;
    // (the tilt: the original's PS3 controller HUD on a gyro pad; the stick's / the mouse's tilt (game/motion.h,
    // the Hackpack's shared motion input) show their hint in the prompt HUD instead)
    const bool tilt = s.control == 2 && m_in.sixaxis && m_in.gyro;
    if (!tilt) {
        if (s.tiltHud && ape::Hud_Find("FX_PS3Controller")) ape::Hud_Hide("FX_PS3Controller"), s.tiltHud = false;
        const ape::Hud* h = s.promptHud.empty() ? nullptr : ape::Hud_Find(s.promptHud);
        if (!h) return;
        if (!h->shown) {
            ape::Hud_Show(s.promptHud, "", -1);
            s.promptChanged = true;
        }
        s.promptShown = true;   // (shown: by this or by the interact prompt the use came from, its text replaced)
        if (s.promptChanged && s.promptShown) {
            s.promptChanged = false;
            std::string text = s.control == 1 ? "$RSTICK_LR_ANIM $STR_ROTATE" : "$LSTICK_LR_ANIM $STR_ROTATE";
            if (s.control == 2 && m_in.sixaxis && !m_in.tiltPrompt.empty()) text = m_in.tiltPrompt;
            ape::Hud_SetText(s.promptHud, 0, text);
            s.promptText = text;
        } else if (s.control == 2 && m_in.sixaxis && !m_in.tiltPrompt.empty() && m_in.tiltPrompt != s.promptText) {
            s.promptChanged = true;   // (the tilt's source changed: its hint next frame)
        }
    } else {
        if (s.promptShown && ape::Hud_Find(s.promptHud)) ape::Hud_Hide(s.promptHud), s.promptShown = false;
        if (const ape::Hud* h = ape::Hud_Find("FX_PS3Controller"); h && !h->shown) ape::Hud_Show("FX_PS3Controller", "", -1), s.tiltHud = true;
    }
}

// FUN_001e7588: the gear's target turned by the control (degrees a retail frame x the frames of dt)
float Safes::turn(const Safe& s, float target) const {
    if (!m_fed) return target;
    if (s.control == 0) return target + s.speed * m_in.leftX;
    if (s.control == 1) return target + s.speed * m_in.rightX;
    if (s.control == 2) {
        if (!m_in.sixaxis) return target + s.speed * m_in.leftX;   // (no SIXAXIS: the left stick, see prompts)
        // the mean of the last 0.25 s of SIXAXIS samples, normalised: minus speed x its x
        float mean[3]{0, 0, 0};
        int n = 0;
        for (const auto& [t, a] : m_tilt)
            if (m_clock - t <= kTiltWindow) mean[0] += a[0], mean[1] += a[1], mean[2] += a[2], ++n;
        if (n == 0) return target;
        for (float& v : mean) v /= float(n);
        const float len = std::sqrt(mean[0] * mean[0] + mean[1] * mean[1] + mean[2] * mean[2]);
        const float x = len > 1e-5f ? mean[0] / len : mean[0];
        return target - s.speed * x;
    }
    return target;
}

void Safes::Update(float dt) {
    world::World& w = *m_host.world;
    m_clock += dt;
    if (m_fed && m_in.sixaxis) {
        m_tilt.push_back({m_clock, {m_in.accel[0], m_in.accel[1], m_in.accel[2]}});
        std::erase_if(m_tilt, [&](const auto& s) { return m_clock - s.first > kTiltWindow + 0.5; });
    }
    if (m_active >= 0) m_camTime += dt;
    const float frames = dt * kFrameRate;
    for (size_t i = 0; i < m_safes.size(); ++i) {
        Safe& s = m_safes[i];
        s.stateTime += dt;
        const bool using_ = m_active == int(i) && m_interact && m_interact->State(s.name) == 2;
        if (using_ && s.state == 0) {
            // (state 0 under a use: the gears spun round -- the shown ones at their targets: a turn further)
            if (std::fabs(s.gears[0].target - s.gears[0].shown) < 1 && std::fabs(s.gears[1].target - s.gears[1].shown) < 1 &&
                std::fabs(s.gears[2].target - s.gears[2].shown) < 1) {
                const float d[3]{-360, 360, -360};
                for (int g = 0; g < 3; ++g) s.gears[g].start += d[g], s.gears[g].target = s.gears[g].shown = s.gears[g].start;
            }
        } else if (using_ && s.state == 2) {
            // opened: past SpawnDelayTime the treasure (FUN_001e79a8's state 2)
            if (s.stateTime > s.spawnDelay) {
                if (m_host.sound && !s.open.empty()) m_host.sound(s.open);
                resetGears(s);
                close(s, false);
                if (!s.treasure.empty() && m_host.spawn)
                    if (const world::Entity* e = w.Get(s.entity)) {
                        world::Mat4 at = e->world;
                        const auto p = e->world.point({s.spawnOffset[0], s.spawnOffset[1], s.spawnOffset[2]});
                        at.at(0, 3) = p[0], at.at(1, 3) = p[1], at.at(2, 3) = p[2];
                        m_host.spawn(s.treasure, at, m_seat);
                    }
                trace("safe " + s.name + ": opened, " + (s.treasure.empty() ? std::string("no treasure") : s.treasure + " spawned"));
                // FUN_002b719c: done -- disabled (NoReuse; its lifetime: SafeA_Idle_Open), vf 0xfc, the save's safe
                end(s);
                m_active = -1;
                m_interact->Done(w, s.name);
                if (ape::HashName(s.name) == kEpisodeSafe && m_host.saveState) m_host.saveState(m_interact->State(s.name));
                continue;
            }
        } else if (using_ && s.state == 1 && s.gear >= 0 && s.gear < 3) {
            // the timer
            const float before = s.timer;
            s.timer = std::max(0.0f, s.timer - dt);
            if (!s.timerHud.empty() && ape::Hud_Find(s.timerHud)) {
                char t[32];
                std::snprintf(t, sizeof t, "%2.2f", s.timer);
                const ape::Hud* h = ape::Hud_Find(s.timerHud);
                // (each whole second from Entity.Safe.CountDownBeepStartTime (10) down: shown again, its onUpdate beep)
                const float beep = 10.0f;
                if (!h->shown) ape::Hud_Show(s.timerHud, t, -1);
                else {
                    ape::Hud_SetText(s.timerHud, 0, t);
                    if (std::floor(before) <= beep && std::floor(before) != std::floor(s.timer)) ape::Hud_Retrigger(s.timerHud);
                }
            }
            prompts(s);
            if (s.timer <= 0) {
                trace("safe " + s.name + ": time out");
                close(s, true);
                continue;
            }
            Gear& g = s.gears[s.gear];
            setPart(s, g.glow, true);
            const float old = g.target;
            float t = old;
            // (per retail frame: the turn, a click on each multiple of 5 crossed)
            t = old + (turn(s, old) - old) * frames;
            const int a0 = int(old), a1 = int(t);
            if (a1 != a0 && m_host.sound && !g.click.empty()) {
                const int lo = std::min(a0, a1), hi = std::max(a0, a1);
                for (int k = lo + 1; k <= hi; ++k)
                    if (k % 5 == 0) {
                        m_host.sound(g.click);
                        break;
                    }
            }
            if (t > 360.0f) t -= 360.0f;
            else if (t < -360.0f) t += 360.0f;
            g.target = g.shown = t;
            const float tol = s.tolerance;
            if ((-tol <= t && t <= tol) || (360.0f - tol <= t && t <= tol + 360.0f)) {
                if (m_host.sound && !g.confirm.empty()) m_host.sound(g.confirm);
                setPart(s, g.arrow, true);
                setPart(s, g.glow, false);
                g.target = g.shown = 0;
                char line[96];
                std::snprintf(line, sizeof line, "safe %s: gear %d set (%.2f s left)", s.name.c_str(), s.gear, s.timer);
                trace(line);
                if (s.gear == 2) {
                    s.state = 2, s.stateTime = 0;
                    if (world::Entity* e = w.Get(s.entity)) w.PlayAnim(*e, "SafeA_Open_A", 1.0f, 0.25f, world::EndState::Authored, false);
                    if (m_host.openScript && !s.openScript.empty()) m_host.openScript(s.openScript);
                    if (!s.timerHud.empty() && ape::Hud_Find(s.timerHud)) ape::Hud_Hide(s.timerHud);
                    if (s.promptShown && ape::Hud_Find(s.promptHud)) ape::Hud_Hide(s.promptHud), s.promptShown = false;
                    if (s.tiltHud && ape::Hud_Find("FX_PS3Controller")) ape::Hud_Hide("FX_PS3Controller"), s.tiltHud = false;
                } else {
                    ++s.gear;
                    s.control = drawControl(s);
                    s.promptChanged = true;
                }
            }
        }
        // every frame: each gear's shown angle eases to its target and turns its part
        for (Gear& g : s.gears) {
            g.shown += (g.target - g.shown) * ease(g.ease, dt);
            applyGear(s, g);
        }
    }
    m_fed = false;
}

bool Safes::Camera(world::Mat4* out, float* fov) const {
    if (m_active < 0) return false;
    const float t = m_camBlend > 0 ? std::clamp(m_camTime / m_camBlend, 0.0f, 1.0f) : 1.0f;
    *out = lerpView(m_fromCam, m_toCam, t);
    *fov = m_fromFov + (m_toFov - m_fromFov) * t;
    return true;
}

bool Safes::GearAngles(int i, float* shown, float* target) const {
    if (m_active < 0 || i < 0 || i > 2) return false;
    *shown = m_safes[size_t(m_active)].gears[i].shown, *target = m_safes[size_t(m_active)].gears[i].target;
    return true;
}

}  // namespace cane::sly4
