// The hideout's table tennis, ported from the EBOOT (Cb20608). See pingpong.h.
#include "pingpong.h"

#include "awards.h"
#include "game.h"
#include "level.h"
#include "progress.h"
#include "tuning.h"

#include "agl/agl_internal.h"
#include "director.h"
#include "gui/gui_widget.h"
#include "name_hash.h"
#include "pad_state.h"
#include "rng.h"
#include "spline.h"
#include "world/hud.h"
#include "world/world.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <string>
#include <vector>

namespace cane::sly4 {
namespace {

using V3 = std::array<float, 3>;
V3 add(V3 a, V3 b) { return {a[0] + b[0], a[1] + b[1], a[2] + b[2]}; }
V3 sub(V3 a, V3 b) { return {a[0] - b[0], a[1] - b[1], a[2] - b[2]}; }
V3 mul(V3 a, float k) { return {a[0] * k, a[1] * k, a[2] * k}; }
float dot(V3 a, V3 b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
float len(V3 a) { return std::sqrt(dot(a, a)); }
V3 column(const world::Mat4& m, int c) { return {m.at(0, c), m.at(1, c), m.at(2, c)}; }

// the original's frame: its per-frame steps were tuned at 30 Hz (the frame-rate independence: x dt x 30)
constexpr float kFrameRate = 30.0f;
constexpr int kWinningScore = 11;          // FUN_003d2020: 0xb
constexpr float kGravity = -10.0f;         // FUN_003cb618 / 003cb430 / 003cb808
constexpr float kTableTop = 1.0f;          // the ball's bounce height (world y)
constexpr float kBounce = -0.9f;
constexpr float kBounceSoundSpeed = 0.5f;  // FUN_003cb430: PingPongBounce above this upward speed
constexpr float kOffTableUp = 2.5f;        // FUN_003cb260: vy as the flight ends
constexpr float kFastBallScale = 1.8f;     // FUN_003cb968: the "fast" trail above this time scale
constexpr float kSwingWindow = 0.3f;       // FUN_003ce2c0 / 003d0598
constexpr float kHumanReach = 0.8f;        // FUN_003ce2c0: the hand to the ball (x-z)
constexpr float kPowerReach = 0.3f;        // a power hit's point: the entity + Z x 0.3
constexpr float kFastReceiveReach = 1.4f;  // FUN_003d0598: +0x5e
constexpr float kAiReachScale = 0.8f;
constexpr float kStickStep = 0.1f;         // FUN_003cd290: the spline point moved by the stick x 0.1 a frame
constexpr float kWalkThreshold = 0.001f;   // FUN_003ccc68: Walk_R / Walk_L / Idle by the parameter's change
constexpr float kClipBlend = 0.1f;         // the minigame's clips (0x3fb99999a0000000)
constexpr float kServeBlendB = 0.25f;      // FUN_003cf0f8: player B's serve clip (0x3fd0000000000000)
constexpr float kCameraBlend = 0.5f;       // vf50: FUN_000fc040(0.5)

// the scene's names (vf50 / FUN_003d28c8 / FUN_003cbc24)
constexpr auto kCamera = "Camera_PingPong";                     // 0x8080b444
constexpr uint32_t kSplineA = 0x8090cf12u, kSplineB = 0x8090cf13u;   // Spline_PlayerA / Spline_PlayerB
constexpr auto kTableA = "Spawn_TableA", kTableB = "Spawn_TableB";
constexpr auto kPlayerA = "Spawn_PlayerA", kPlayerB = "Spawn_PlayerB";
constexpr auto kPaddleDef = "PingPongPaddle", kBallDef = "PingPongBall";
constexpr auto kSlyCounter = "SlyCounter", kBentleyCounter = "BentleyCounter";
constexpr auto kSlyCounterText = "InGame.3DElements.Counter.Sly.Text";
constexpr auto kBentleyCounterText = "InGame.3DElements.Counter.Bentley.Text";
// the clips (PingPong_MiniGame_*: the hideout characters' AnimSets)
constexpr auto kIdle = "PingPong_MiniGame_Idle", kServe = "PingPong_MiniGame_Serve",
               kForehand = "PingPong_MiniGame_Swing_Forehand", kBackhand = "PingPong_MiniGame_Swing_Backhand",
               kPowerFinish = "PingPong_MiniGame_Swing_Power_Finish", kWalkL = "PingPong_MiniGame_Walk_L",
               kWalkR = "PingPong_MiniGame_Walk_R", kVictory = "PingPong_MiniGame_Victory",
               kFail = "PingPong_MiniGame_Fail";
// +0x80's tags besides the clips
constexpr uint32_t kTagSwing = 0x04ba46deu, kTagPower = 0x048c90e5u, kTagServe = 0x04b23aefu;
constexpr uint32_t kUpperBody = 0xb36a8124u;   // the AnimTree layer
constexpr auto kUpperBodyMask = "Sly_UpperBody_Mask_NOIK";   // 0xc52d311c
// the trophy (FUN_003ce128: Mechanic.PingPong.Award.NumHits rallies in each of the NumLevels hideouts; the bits per
// hideout in the profile's +400, the levels' name hashes at DAT_00adf9a0)
constexpr uint32_t kAwardLevels[6] = {0xc201a536u /* Arabia Hideout */, 0x74c12935u /* England Hideout */,
                                      0xc9a34d20u /* IceAge Hideout */, 0xfe492072u /* Japan Hideout */,
                                      0xf69e553bu /* West Hideout */, 0x46c660f7u /* Paris Hideout */};
constexpr auto kAwardValue = "PingPongHideouts";

// the minigame's own random generator (DAT_01164890 / 888: ape::Rng's algorithm, its own state)
ape::Rng& pongRng() {
    static ape::Rng rng;
    return rng;
}

V3 splinePos(const ape::Spline& s, float t) { return s.Sample(t); }
// FUN_005a80b4: the spline's unit tangent at t
V3 splineTangent(const ape::Spline& s, float t) {
    if (s.segments.empty()) return {1, 0, 0};
    t = std::clamp(t, 0.0f, 1.0f);
    size_t i = size_t(std::upper_bound(s.knots.begin(), s.knots.end(), t) - s.knots.begin());
    i = std::clamp<size_t>(i, 1, s.segments.size()) - 1;
    const float span = s.knots[i + 1] - s.knots[i];
    const float u = span > 0 ? std::clamp((t - s.knots[i]) / span, 0.0f, 1.0f) : 0.0f;
    const auto& p = s.segments[i];
    V3 d{};
    for (int k = 0; k < 3; ++k)
        d[size_t(k)] = 3 * (1 - u) * (1 - u) * (p[1][size_t(k)] - p[0][size_t(k)]) + 6 * (1 - u) * u * (p[2][size_t(k)] - p[1][size_t(k)]) +
                       3 * u * u * (p[3][size_t(k)] - p[2][size_t(k)]);
    const float l = len(d);
    return l > 1e-6f ? mul(d, 1.0f / l) : V3{1, 0, 0};
}

struct Ball {
    int state = 0;
    V3 pos{}, vel{}, from{}, to{};
    float t = 0, duration = 1, scale = 1;
    int entity = -1;
    std::string life;   // its lifetime's state as last set
};

struct Player {
    int entity = -1, paddle = -1;
    float reach = 0.53f;   // +0x08 (the computer's: hit distance and speed)
    float skill = 1.0f;    // +0x0c (the computer's hit strength)
    V3 pos{}, vel{}, target{};
    world::Mat4 own, opp;  // +0x44 / +0x48: its own and the other's table point
    bool hasPoints = false;
    int state = 0, next = 1, pad = 0, index = 0;
    float nearest = 1e9f;   // (the trace)
    bool ai = false, power = false, fastReceive = false;
    float timer = 0, window = 0, t = 0.5f;
    ape::Spline spline;
    bool hit = false;
    Player* other = nullptr;
    uint32_t clip = 0;      // +0x80
    bool layerClip = false; // (the port's: an UpperBody clip plays, to fade out when done)
};

}  // namespace

struct PingPong::Impl {
    GameApp& app;
    LevelSession& level;
    bool active = false, started = false, twoPlayers = false;
    ape::Director* hideout = nullptr;
    int score[2]{};
    Player players[2];
    Ball ball;
    int rally = 0;          // +0x240
    float pulse = 0;        // +0x220
    float baseScale[2][3]{{1, 1, 1}, {1, 1, 1}};   // the counters' text scale (+0x230)
    // the camera: Camera_PingPong eased in from the view before
    world::Mat4 cam, camFrom;
    float camFov = 55, camFromFov = 55, camBlend = 1;
    bool hasCamera = false;
    const ape::PadState* pads[2]{};
    int traced = -1;

    Impl(GameApp& a, LevelSession& l) : app(a), level(l) {}
    world::World& w() { return level.World(); }

    void director(const char* name) {   // FUN_004a6048(hash, 0, 0, 1): a one-shot script
        level.Directors().Start(name, {}, nullptr, nullptr, nullptr, ape::Director_OneShotFlag);
    }
    void lifetime(int entity, const char* state) {   // FUN_000daec8 / FUN_004cfa08 on an entity's lifetime
        if (world::Entity* e = w().Get(entity); e && e->lifetime) e->lifetime->ChangeState(state);
    }
    world::Entity* ent(const Player& p) { return w().Get(p.entity); }
    V3 bone(const Player& p, const char* name) {
        const world::Entity* e = w().Get(p.entity);
        if (!e) return p.pos;
        return column(w().ObjectPose(*e, name, ""), 3);
    }
    // +0x60 / +0x70 / +0x80: the entity's axes; +0x90 its place
    V3 axis(const Player& p, int c) {
        const world::Entity* e = w().Get(p.entity);
        return e ? column(e->world, c) : V3{float(c == 0), float(c == 1), float(c == 2)};
    }
    V3 at(const Player& p) {
        const world::Entity* e = w().Get(p.entity);
        return e ? column(e->world, 3) : p.pos;
    }
    // FUN_00298874 (the base clip loops) / FUN_0029879c (it is done, or none): a new clip may start
    bool baseLoops(const Player& p) {
        const world::Entity* e = w().Get(p.entity);
        return e && e->player.clip && e->player.end == world::EndState::Loop;
    }
    bool baseDone(const Player& p) {
        const world::Entity* e = w().Get(p.entity);
        return !e || !e->player.clip || e->player.done;
    }
    bool layerDone(const Player& p) {
        const world::Entity* e = w().Get(p.entity);
        const world::Entity::Layer* l = e ? w().FindLayer(*e, kUpperBody) : nullptr;
        return !l || !l->player.clip || l->player.done || l->stopping;
    }
    void play(Player& p, const char* clip, float blend = kClipBlend) {
        if (world::Entity* e = ent(p)) w().PlayAnim(*e, clip, 1, blend, world::EndState::Authored, false);
        p.clip = ape::HashName(clip);
    }
    // FUN_002775a8 with the UpperBody layer (player A's serve and forehand: the Sly_UpperBody_Mask_NOIK channel map)
    void playUpper(Player& p, const char* clip) {
        world::Entity* e = ent(p);
        if (e && w().FindLayer(*e, kUpperBody) && w().PlayLayer(*e, kUpperBody, clip, 1, kClipBlend, world::EndState::Authored)) {
            p.layerClip = true;
            return;
        }
        if (e) w().PlayAnim(*e, clip, 1, kClipBlend, world::EndState::Authored, false);
    }
    // the locomotion clip (FUN_003ccc68 / the serve's idle): only once the clip before is done or loops
    void loco(Player& p, const char* clip) {
        if (!baseLoops(p) && !baseDone(p)) return;
        if (p.clip == ape::HashName(clip)) return;
        play(p, clip);
    }

    // FUN_003ccc68: the player at the spline's closest point to `point`, its clip by the parameter's change
    void place(Player& p, V3 point) {
        const float t = p.spline.Closest(point);
        const V3 on = splinePos(p.spline, t);
        if (world::Entity* e = ent(p)) {
            world::Mat4 m = e->world;   // (its own axes: the original builds the frame from the entity's rows)
            m.at(0, 3) = on[0], m.at(1, 3) = on[1], m.at(2, 3) = on[2];
            w().SetTransform(*e, m);
        }
        if (t > p.t + kWalkThreshold) loco(p, kWalkR);
        else if (t < p.t - kWalkThreshold) loco(p, kWalkL);
        else loco(p, kIdle);
        p.t = t;
        p.pos = on;
    }
    // FUN_003cd290: the stick (axis 0, dead zone 0.0001; the d-pad's left / right as -1 / +1) along the spline
    void move(Player& p, float dt) {
        float x = 0;
        if (const ape::PadState* pad = pads[p.pad]) {
            x = (float(pad->lx) - 128.0f) / 127.0f;
            const float y = (float(pad->ly) - 128.0f) / 127.0f;
            if (x * x + y * y <= 0.0001f) x = 0;
            if (pad->buttons & ape::Pad_Left) x = -1;
            if (pad->buttons & ape::Pad_Right) x = 1;
        }
        const V3 old = at(p);
        const V3 here = splinePos(p.spline, p.t), tan = splineTangent(p.spline, p.t);
        place(p, add(here, mul(tan, x * kStickStep * dt * kFrameRate)));
        if (dt > 0) p.vel = mul(sub(p.pos, old), 1.0f / dt);
    }
    bool pressed(const Player& p, uint32_t bit) const {
        const ape::PadState* pad = pads[p.pad];
        return pad && (pad->buttons & bit) && (pad->pressed & bit);
    }

    // FUN_003cdea0: the ball from where it is to the other half of the table
    void aim(Player& p, V3 hand, V3 v) {
        V3 d{ball.pos[0] - hand[0] + 0.3f * v[0], 0.3f * v[1], ball.pos[2] - hand[2] + 0.3f * v[2]};
        if (const float l = len(d); l > 0.1f) d = mul(d, 1.0f / l);
        const V3 oppT = column(p.opp, 3), ownT = column(p.own, 3);
        V3 dir{oppT[0] - ownT[0], 0, oppT[2] - ownT[2]};
        dir = mul(dir, 1.0f / std::max(1e-6f, len(dir)));
        V3 across = column(p.opp, 2);
        across[1] = 0;
        across = mul(across, 1.0f / std::max(1e-6f, len(across)));
        const float f = dot(dir, sub(sub(oppT, mul(dir, 0.13f)), ball.pos));
        const float lateral = std::clamp(dot(across, add(mul(across, dot(across, d) * 1.2f), sub(add(ball.pos, mul(dir, f)), oppT))), -1.4f, 1.4f);
        ball.from = ball.pos;
        ball.to = add(add(oppT, mul(across, lateral)), mul(column(p.opp, 1), 0.06f));
        ball.duration = 1, ball.t = 0, ball.state = 6;
        if (p.power) ball.scale += 0.2f;
    }
    // FUN_003ce2c0 / FUN_003d0598: the hitter's velocity bent by where it stands (the ends of its spline)
    void bend(Player& p, V3& v) {
        if (p.t > 0.5f) {
            const float s = p.t * 2 - 1;
            const V3 tan = splineTangent(p.spline, p.t);
            if (v[2] > 0) v[2] *= 1 - s;
            v = sub(v, mul(tan, 0.1f * s));
        } else if (p.t < 0.5f) {
            const float s = 1 - p.t * 2;
            const V3 tan = splineTangent(p.spline, p.t);
            if (v[2] < 0) v[2] *= 1 - s;
            v = add(v, mul(tan, 0.1f * s));
        }
    }
    // both players' turns swapped after a hit (3 -> 4, 4 -> 3)
    static void swapTurn(Player& p) {
        if (p.state == 3) p.state = 4, p.timer = 0;
        else if (p.state == 4) p.state = 3, p.timer = 0;
    }
    void hitDone(Player& p) {
        swapTurn(p);
        swapTurn(*p.other);
        p.hit = true;
        p.window = 0;
        director("PingPongHit");
    }

    // FUN_003ce128: the rally trophy
    void rallied() {
        static const float numHits = app.GameTuning().Float("Mechanic.PingPong.Award.NumHits", 10.0f);
        static const float numLevels = app.GameTuning().Float("Mechanic.PingPong.Award.NumLevels", 6.0f);
        if (float(rally) < numHits) return;
        int64_t& bits = progress::Current().values[kAwardValue];
        const int64_t before = bits;
        // (the registry's level name: "Japan Hideout" for Japan/Hideout)
        std::string name = level.RegistryPath();
        std::replace(name.begin(), name.end(), '/', ' ');
        const uint32_t here = ape::HashName(name);
        for (int i = 0; i < 6; ++i)
            if (kAwardLevels[i] == here) {
                bits |= int64_t(1) << i;
                break;
            }
        if (bits == before) return;
        progress::Changed();
        int count = 0;
        for (int64_t b = bits; b; b &= b - 1) ++count;
        app.Trace("pingpong: rally of %d in %s (%d of %d hideouts)", rally, name.c_str(), count, int(numLevels));
        if (count == int(numLevels)) awards::Give("PingPong");
    }

    // ---- the human (FUN_003cf648)
    void swingInput(Player& p) {
        // Square: the forehand (A on the UpperBody layer), Triangle: the power swing; the 0.3 s window
        if (p.index == 0) {
            if (layerDone(p) && pressed(p, ape::Pad_Square) && p.window <= 0 && (p.clip != kTagPower || baseDone(p))) {
                p.window = kSwingWindow, p.nearest = 1e9f;
                p.power = false;
                p.clip = kTagSwing;
                playUpper(p, kForehand);
            }
            if (layerDone(p) && (p.clip != kTagSwing && (p.clip != kTagPower || baseDone(p))) && pressed(p, ape::Pad_Triangle) &&
                p.window <= 0) {
                powerSwing(p);
            }
        } else {
            const bool free = baseLoops(p) || p.clip != kTagSwing || baseDone(p);
            if (free && pressed(p, ape::Pad_Square) && p.window <= 0) {
                p.window = kSwingWindow, p.nearest = 1e9f;
                p.power = false;
                play(p, kForehand);
                p.clip = kTagSwing;
            }
            if ((baseLoops(p) || p.clip != kTagSwing || baseDone(p)) && pressed(p, ape::Pad_Triangle)) powerSwing(p);
        }
    }
    void powerSwing(Player& p) {
        if (p.window <= 0) p.window = kSwingWindow;
        p.power = true;
        play(p, kPowerFinish);
        lifetime(p.paddle, "fast");
        p.clip = kTagPower;
    }
    void human(Player& p, float dt) {
        switch (p.state) {
        case 0:
            reset(p);
            break;
        case 1:   // FUN_003cf0f8: the serve
            if (p.timer == 0) {
                director("PingPongServe");
                if ((baseLoops(p) && p.clip != ape::HashName(kIdle)) || (!baseLoops(p) && baseDone(p))) play(p, kIdle);
            }
            move(p, dt);
            if (p.index == 0) p.t = std::clamp(p.t, 0.1f, 0.9f);
            if (p.index == 1) p.t = std::min(p.t, 0.9f);
            if (pressed(p, ape::Pad_Square)) {
                ball.pos = bone(p, "Spine_2");
                ball.vel = sub(mul({0, 1, 0}, 4.0f), mul(axis(p, 0), 0.5f));
                ball.state = 2, ball.scale = 1;
                p.state = 2, p.timer = 0;
                if (p.index == 0) playUpper(p, kServe);
                else play(p, kServe, kServeBlendB);
                p.clip = kTagServe;
            }
            break;
        case 2:
            toss(p, false);
            break;
        case 3:   // FUN_003ce2c0: the rally, this player's hit
            if (p.timer == 0) director("PingPongGame");
            if (ball.pos[1] <= 0 || ball.state == 4) lose(p);
            move(p, dt);
            swingInput(p);
            p.window -= dt;
            if (p.window <= 0) {
                p.window = 0;
            } else {
                V3 hand = bone(p, "Hand_R");
                if (p.clip == kTagPower) {
                    const V3 base = at(p), z = axis(p, 2);
                    hand[0] = z[0] * kPowerReach + base[0], hand[2] = z[2] * kPowerReach + base[2];
                }
                const float dx = hand[0] - ball.pos[0], dz = hand[2] - ball.pos[2];
                // (the trace: a swing's nearest approach, for the routes)
                p.nearest = std::min(p.nearest, std::sqrt(dx * dx + dz * dz));
                if (p.window - dt <= 0 || std::sqrt(dx * dx + dz * dz) < kHumanReach)
                    app.Trace("pingpong: swing %c nearest %.2f at %.2f %.2f", 'A' + p.index, p.nearest, at(p)[0], at(p)[2]);
                if (std::sqrt(dx * dx + dz * dz) < kHumanReach) {
                    if (!p.ai) {
                        ++rally;
                        rallied();
                    }
                    V3 v = p.vel;
                    bend(p, v);
                    aim(p, bone(p, "Hand_R"), v);
                    hitDone(p);
                }
            }
            break;
        case 4:   // FUN_003cd4a0: the other's turn
            p.hit = false;
            move(p, dt);
            swingInput(p);
            p.window = std::max(0.0f, p.window - dt);
            break;
        case 5:
            pointWon(p);
            break;
        case 6:   // the point lost
            if (p.timer == 0) {
                play(p, kFail);
                if (p.index == 0) director("PingPongPointLose_Sly");
            }
            if (!baseLoops(p) && p.clip == ape::HashName(kFail) && !baseDone(p)) break;
            p.next = 4, p.state = 0, p.timer = 0, ball.state = 0;
            break;
        case 7:
        case 8:
            matchOver(p, p.state == 7);
            if (pressed(p, ape::Pad_Cross)) {
                // play again: this player serves after its win, receives after its loss (the other the reverse)
                const bool won = p.state == 7;
                p.next = won ? 1 : 4, p.state = 0, p.timer = 0, p.fastReceive = !won;
                p.other->next = won ? 4 : 1, p.other->state = 0, p.other->timer = 0, p.other->fastReceive = won;
            }
            ball.state = 0;
            break;
        }
    }
    void reset(Player& p) {   // state 0
        p.state = p.next, p.timer = 0;
        place(p, splinePos(p.spline, 0.5f));
        p.hit = false, p.window = 0;
    }
    void toss(Player& p, bool computer) {   // FUN_003cc068 / FUN_003cfa18
        if (p.timer < 0.3f) {
            ball.pos = bone(p, "Hand_L");
            return;
        }
        V3 v = mul({0, 1, 0}, 4.0f);
        const V3 x = axis(p, 0), z = axis(p, 2);
        if (!computer) {
            if (p.index == 1) {
                v = add(v, mul(z, 0.3f));
                if (p.t > 0.7f) v = sub(v, mul(x, 0.2f));
            }
            if (p.index == 0 && p.t < 0.1f) v = sub(add(v, mul(x, 0.2f)), mul(z, 0.1f));
        }
        ball.vel = add(v, mul(z, 0.3f));
        ball.state = 3, ball.scale = 1;
        p.state = 3, p.timer = 0;
    }
    void lose(Player& p) {   // the receiver missed: the other wins the point
        p.other->state = 5, p.other->timer = 0;
        p.state = 6, p.timer = 0;
    }
    void pointWon(Player& p) {   // FUN_003cca60 / FUN_003d0158
        if (p.timer == 0) {
            if (p.ai && p.skill > 0.7f && p.reach > 0.33f) {
                p.skill -= 0.1f;
                p.reach = std::max(0.3f, p.reach - 0.02f);
            }
            play(p, kVictory);
            rally = 0;
            ++score[p.index];
            if (!p.ai && p.index == 0) director("PingPongPointWin_Sly");
        }
        if (!baseLoops(p) && p.clip == ape::HashName(kVictory) && !baseDone(p)) return;
        p.next = 1, p.state = 0, p.timer = 0, ball.state = 0;
        if (p.ai) p.fastReceive = false;
    }
    void matchOver(Player& p, bool won) {   // FUN_003cc720 / 003cc420 (the computer's FUN_003cff28 / 003cfd10)
        if (p.timer == 0) {
            if (!p.ai && p.index == 0) {
                director(won ? "PingPongWin" : "PingPongLose");
                director(won ? "PingPongWin_Sly" : "PingPongWin_Bentley");
            }
            play(p, won ? kVictory : kFail);
        }
        if (!baseLoops(p) && !baseDone(p)) return;
        loco(p, kIdle);
    }

    // ---- the computer (FUN_003d1ad8)
    void computer(Player& p, float dt) {
        ape::Rng& rng = pongRng();
        switch (p.state) {
        case 0:
            reset(p);
            break;
        case 1: {   // FUN_003d1268: the serve
            if (p.timer == 0) {
                p.target = splinePos(p.spline, rng.Unit() * 0.6f + 0.2f);
                if ((baseLoops(p) && p.clip != ape::HashName(kIdle)) || (!baseLoops(p) && baseDone(p))) play(p, kIdle);
            }
            const V3 goal = splinePos(p.spline, p.spline.Closest(p.target));
            const V3 here = at(p);
            V3 step = sub(goal, here);
            const float maxStep = 0.2f * dt * kFrameRate;
            if (const float l = len(step); l > maxStep) step = mul(step, maxStep / l);
            const V3 to = add(here, step);
            if (dt > 0) p.vel = mul(step, 1.0f / dt);
            place(p, to);
            if (p.timer > 1.0f && p.timer < 1.5f) p.target = splinePos(p.spline, rng.Unit() * 0.6f + 0.2f);
            if (!baseLoops(p) && !baseDone(p)) break;
            if (p.timer > 2.0f && len(p.vel) < 0.1f) {
                ball.pos = bone(p, "Hand_R");
                ball.state = 2, ball.scale = 1;
                ball.vel = mul({0, 1, 0}, 4.0f);
                p.state = 2, p.timer = 0;
                play(p, kServe);
                p.clip = ape::HashName(kServe);
                p.target = splinePos(p.spline, std::clamp(rng.Unit() * 0.2f - 0.1f + p.t, 0.0f, 1.0f));
            }
            break;
        }
        case 2:
            toss(p, true);
            break;
        case 3:
            computerRally(p, dt);
            break;
        case 4:
            p.hit = false;
            p.target = splinePos(p.spline, 0.5f);
            computerMove(p, dt);
            break;
        case 5:
            pointWon(p);
            break;
        case 6:   // the point lost: the computer tries harder
            if (p.timer == 0) {
                play(p, kFail);
                p.skill += 0.1f;
                p.reach += 0.02f;
            }
            if (!baseLoops(p) && p.clip == ape::HashName(kFail) && !baseDone(p)) break;
            p.next = 4, p.state = 0, p.timer = 0, p.fastReceive = true, ball.state = 0;
            break;
        case 7:
        case 8:
            matchOver(p, p.state == 7);
            break;
        }
    }
    // FUN_003d03a0: towards +0x30 along the spline, at the computer's speed (its reach)
    void computerMove(Player& p, float dt) {
        const V3 here = at(p);
        const V3 d = sub(p.target, here);
        const float dist = len(d);
        if (dist < 0.05f) return;
        const V3 tan = splineTangent(p.spline, p.t);
        const float step = std::copysign(std::min(dist, 1.0f) * 0.1f * p.reach * dt * kFrameRate, dot(tan, d));
        place(p, add(here, mul(tan, step)));
    }
    // FUN_003d0598: where the ball will be, the swing and the hit
    void computerRally(Player& p, float dt) {
        ape::Rng& rng = pongRng();
        if (ball.pos[1] <= 0 || ball.state == 4) lose(p);
        // the target: the ball (or its flight's end) projected on the line through the player along the middle's tangent
        const V3 mid = splineTangent(p.spline, 0.5f);
        const V3 ref = ball.state == 6 ? ball.to : ball.pos;
        const V3 here = at(p);
        const V3 proj = add(here, mul(mid, dot(mid, sub(ref, here))));
        float tb = p.spline.Closest(proj);
        if (1.0f - p.t < p.other->t) {
            const float r1 = rng.Unit(), r2 = float(int32_t(rng.last16)) * 1.5259022e-05f;
            tb += (r1 * 0.04f - 0.02f) + r2 * 0.05f;
        } else {
            const float r1 = rng.Unit(), r2 = float(int32_t(rng.last16)) * 1.5259022e-05f;
            tb -= (r1 * 0.04f - 0.02f) + r2 * 0.05f;
        }
        p.target = splinePos(p.spline, std::clamp(tb, 0.0f, 1.0f));
        p.window -= dt;
        const V3 z = axis(p, 2);
        const float hx = z[0] * kPowerReach + here[0], hz = z[2] * kPowerReach + here[2];
        const float reach = p.fastReceive ? kFastReceiveReach : p.reach;
        const float dist = std::sqrt((hx - ball.pos[0]) * (hx - ball.pos[0]) + (hz - ball.pos[2]) * (hz - ball.pos[2]));
        if (p.window > 0) {
            if (dist < reach * kAiReachScale) {
                // the hit: the tangent at its place (reversed when the other stands past the middle) x (1 + 0.6 r - 0.3)
                // x skill, bent like the human's
                V3 v = splineTangent(p.spline, p.t);
                if (p.other->t > 0.5f) v = mul(v, -1.0f);
                const float k = rng.Unit() * 0.6f - 0.3f;
                v = mul(add(v, mul(v, k)), p.skill);
                bend(p, v);
                aim(p, bone(p, "Hand_R"), v);
                p.fastReceive = false;
                hitDone(p);
            }
        } else if ((baseLoops(p) || baseDone(p)) && dist < reach * kAiReachScale) {
            // the swing: one in four a power swing
            const bool powerSwing = (rng.state & 3u) == 0;
            rng.Step();
            if (p.window <= 0) p.window = kSwingWindow;
            p.power = powerSwing;
            play(p, powerSwing ? kPowerFinish : kForehand);
            if (powerSwing) lifetime(p.paddle, "fast");
            p.clip = kTagSwing;
        }
        computerMove(p, dt);
    }

    // ---- the ball (FUN_003cb968)
    void ballLife(const char* state) {
        if (ball.life == state) return;
        ball.life = state;
        lifetime(ball.entity, state);
    }
    void gravity(float dt) {
        ball.pos = add(ball.pos, add(mul(ball.vel, dt), V3{0, 0.5f * kGravity * dt * dt, 0}));
        ball.vel[1] += kGravity * dt;
    }
    void updateBall(float dt) {
        const float d = dt * ball.scale;
        switch (ball.state) {
        case 1:
            ballLife("Begin");
            break;
        case 3:   // FUN_003cb618: the toss
            gravity(d);
            if (ball.pos[1] < kTableTop && ball.vel[1] < 0) {
                ball.pos[1] = kTableTop, ball.vel[0] = 0;
                ball.vel[1] *= kBounce;
                director("PingPongBounce");
                ball.state = 4;
            }
            break;
        case 4:   // FUN_003cb430
            gravity(d);
            if (ball.pos[1] < kTableTop) {
                ball.pos[1] = kTableTop, ball.vel[0] = 0;
                if (ball.vel[1] < 0) {
                    ball.vel[1] *= kBounce;
                    if (ball.vel[1] > kBounceSoundSpeed) director("PingPongBounce");
                }
            }
            break;
        case 5:   // FUN_003cb808
            ballLife(ball.scale > kFastBallScale ? "fast" : "moving");
            gravity(d);
            ball.pos[1] = std::max(0.0f, ball.pos[1]);
            break;
        case 6: {   // FUN_003cb260: the hit's flight
            ball.t += d;
            const float f = ball.t / ball.duration;
            if (f > 1) {
                ball.vel[1] = kOffTableUp;
                ball.state = 5;
                director("PingPongBounce");
                break;
            }
            const float s = f * 2 - 1;
            const V3 p{ball.from[0] + (ball.to[0] - ball.from[0]) * f, ball.from[1] + (ball.to[1] - ball.from[1]) * f - (s * s - 1),
                       ball.from[2] + (ball.to[2] - ball.from[2]) * f};
            if (d > 0) ball.vel = mul(sub(p, ball.pos), 1.0f / d);
            ball.pos = p;
            break;
        }
        default:
            break;
        }
        if (world::Entity* e = w().Get(ball.entity)) {
            const world::Mat4 m = world::Translate(ball.pos);
            w().SetTransform(*e, m);
        }
    }

    // ---- the scores (FUN_003d2020)
    void counterScale(int i, float k) {
        if (gui::Widget* t = gui::Gui_Find(i == 0 ? kSlyCounterText : kBentleyCounterText))
            for (int a = 0; a < 3; ++a) t->scale[a] = baseScale[i][a] * k;
    }
    void updateScores(float dt) {
        Player& a = players[0];
        Player& b = players[1];
        if (a.state == 1 || a.state == 2) b.fastReceive = true;
        ape::Hud_SetText(kSlyCounter, 0, std::to_string(score[0]));
        ape::Hud_SetText(kBentleyCounter, 0, std::to_string(score[1]));
        const int winner = score[0] == kWinningScore ? 0 : score[1] == kWinningScore ? 1 : -1;
        if (winner < 0) {
            pulse = 0;
            counterScale(0, 1), counterScale(1, 1);
            return;
        }
        Player& w = players[winner];
        if (w.state != 7) {
            w.state = 7, w.timer = 0;
            w.other->state = 8, w.other->timer = 0;
        }
        pulse += dt;
        if (pulse > 1) pulse -= 1;
        counterScale(winner, std::cos(pulse * 3.1415f * 4.0f) * 0.4f + 1.4f);
    }

    void paddles() {   // FUN_003d33ac: the paddle in the hand (A: Hand_R_Attach, B or without it: GearA)
        for (int i = 0; i < 2; ++i) {
            world::Entity* paddle = w().Get(players[i].paddle);
            world::Entity* e = ent(players[i]);
            if (!paddle || !e) continue;
            const world::Mat4 none;
            // (World::Attach falls back to the entity's root when the bone is missing: Sly's skeleton has no
            // Hand_R_Attach, so retail's GearA branch is the one that runs for him too)
            bool attached = false;
            if (i == 0) {
                w().Attach(*paddle, *e, "Hand_R_Attach", "", none);
                attached = paddle->attachBone >= 0 || paddle->attachPart >= 0;
            }
            if (!attached) w().Attach(*paddle, *e, "GearA", "", none);
        }
    }

    void camera(float dt) {
        if (!hasCamera) return;
        if (camBlend < 1) camBlend = std::min(1.0f, camBlend + dt / kCameraBlend);
        if (camBlend >= 1) {
            w().SetCamera(cam, camFov);
            return;
        }
        // (FUN_000fc040: smoothstep from the view before, the axes made square again; as game/fishing.cpp)
        const float t = camBlend * camBlend * (3 - 2 * camBlend);
        world::Mat4 m = cam;
        for (int c = 0; c < 4; ++c)
            for (int r = 0; r < 3; ++r) m.at(r, c) = camFrom.at(r, c) + (cam.at(r, c) - camFrom.at(r, c)) * t;
        V3 z = column(m, 2), x = column(m, 0);
        z = mul(z, 1.0f / std::max(1e-6f, len(z)));
        V3 y{z[1] * x[2] - z[2] * x[1], z[2] * x[0] - z[0] * x[2], z[0] * x[1] - z[1] * x[0]};
        y = mul(y, 1.0f / std::max(1e-6f, len(y)));
        x = {y[1] * z[2] - y[2] * z[1], y[2] * z[0] - y[0] * z[2], y[0] * z[1] - y[1] * z[0]};
        for (int r = 0; r < 3; ++r) m.at(r, 0) = x[size_t(r)], m.at(r, 1) = y[size_t(r)], m.at(r, 2) = z[size_t(r)];
        w().SetCamera(m, camFromFov + (camFov - camFromFov) * t);
    }

    void upperBodyLayer(int entity) {   // the hideout Sly's UpperBody layer with the serve / swing mask
        world::Entity* e = w().Get(entity);
        if (!e || !e->skeleton || w().FindLayer(*e, kUpperBody)) return;
        static const uint32_t kName = ape::HashName("Name"), kMap = ape::HashName("ChannelMap");
        ape::XmbNode map;
        std::function<void(ape::XmbNode)> walk = [&](ape::XmbNode n) {
            for (auto c = n.FirstChild(); c && !map; c = c.NextSibling()) {
                const char* nm = c.GetString(kName);
                if (nm && c.NameHash() == kMap && ape::HashName(nm) == ape::HashName(kUpperBodyMask)) map = c;
                else walk(c);
            }
        };
        for (const ape::XmblDocument* doc : level.EntityDocs())
            for (auto root = doc->Root(0); root && !map; root = root.NextSibling()) walk(root);
        if (!map) {
            app.Trace("pingpong: no channel map %s", kUpperBodyMask);
            return;
        }
        const auto& sk = *e->skeleton;
        std::vector<float> rot(sk.bones.size(), 0.0f), trans(sk.bones.size(), 0.0f);
        for (auto ch = map.FirstChild("channel"); ch; ch = ch.NextSibling("channel")) {
            const char* boneName = ch.GetString(ape::HashName("bone"));
            if (!boneName) continue;
            float ra = 1, ta = 1;
            int32_t prop = 0;
            ch.GetFloat(ape::HashName("ROTAlpha"), &ra, 1.0f), ch.GetFloat(ape::HashName("TransAlpha"), &ta, 1.0f);
            ch.GetInt(ape::HashName("PropagateChildren"), &prop, 0);
            std::vector<char> in(sk.bones.size(), 0);
            for (size_t b = 0; b < sk.bones.size(); ++b) {
                const int parent = sk.parents[b];
                const bool self = ape::HashName(std::string(world::UnqualifiedBoneName(sk.bones[b]))) == ape::HashName(boneName);
                in[b] = self || (prop && parent >= 0 && parent < int(b) && in[size_t(parent)]);
                if (in[b]) rot[b] = ra, trans[b] = ta;
            }
        }
        w().SetLayer(*e, kUpperBody, rot, trans, false, 1.0f);
    }
};

PingPong::PingPong(GameApp& app, LevelSession& level) : m(std::make_unique<Impl>(app, level)) {}
PingPong::~PingPong() = default;   // (the level may be gone: Stop is the hideout's)
bool PingPong::Active() const { return m->active; }

bool PingPong::Start(int sly, int bentley, bool twoPlayers, ape::Director* hideout) {
    Impl& g = *m;
    if (g.active) Stop();
    world::World& w = g.w();
    g.twoPlayers = twoPlayers, g.hideout = hideout, g.started = false;
    g.score[0] = g.score[1] = 0, g.rally = 0, g.pulse = 0;
    // vf50: the camera
    g.hasCamera = false;
    if (const agl::Level* L = w.Render())
        if (const agl::CameraState* cs = L->camera(kCamera)) {
            g.cam = cs->world, g.camFov = cs->fovY;
            g.camFrom = w.Camera().world, g.camFromFov = w.Camera().fov;
            g.camBlend = 0, g.hasCamera = true;
        }
    // the players (FUN_003d28c8) and the ball (FUN_003cbc24)
    const char* spawns[2] = {kPlayerA, kPlayerB};
    const char* own[2] = {kTableA, kTableB};
    const char* opp[2] = {kTableB, kTableA};
    const uint32_t splines[2] = {kSplineA, kSplineB};
    const int ents[2] = {sly, bentley};
    for (int i = 0; i < 2; ++i) {
        Player& p = g.players[i];
        p = Player{};
        p.entity = ents[i], p.index = i, p.pad = i;
        p.spline = agl::LoadSceneSpline(w.Scene(), splines[i]);
        p.hasPoints = w.PointWorld(own[i], &p.own) && w.PointWorld(opp[i], &p.opp);
        world::Mat4 at;
        if (w.PointWorld(spawns[i], &at))
            if (world::Entity* e = w.Spawn(kPaddleDef, at, std::string(kPaddleDef) + (i ? "_B" : "_A"))) p.paddle = e->id;
        if (p.spline.segments.empty() || !p.hasPoints || !w.Get(p.entity)) {
            g.app.Trace("pingpong: player %c incomplete (spline %zu, table points %d, entity %d)", 'A' + i,
                        p.spline.segments.size(), p.hasPoints, p.entity);
            for (Player& q : g.players)
                if (q.paddle >= 0) w.Remove(q.paddle), q.paddle = -1;
            return false;
        }
        if (world::Entity* e = w.Get(p.entity)) p.pos = column(e->world, 3);
    }
    g.players[0].other = &g.players[1], g.players[1].other = &g.players[0];
    g.players[0].next = 1, g.players[1].next = 4;
    g.players[1].ai = !twoPlayers;
    g.ball = Ball{};
    world::Mat4 at;
    if (w.PointWorld(kPlayerA, &at))
        if (world::Entity* e = w.Spawn(kBallDef, at, kBallDef)) {
            g.ball.entity = e->id;
            g.ball.pos = column(at, 3);
        }
    g.upperBodyLayer(sly);
    // the counters ("0"; the text's scale kept for the winner's pulse)
    ape::Hud_Show(kSlyCounter, "0");
    ape::Hud_Show(kBentleyCounter, "0");
    for (int i = 0; i < 2; ++i)
        if (gui::Widget* t = gui::Gui_Find(i == 0 ? kSlyCounterText : kBentleyCounterText))
            std::copy_n(t->scale, 3, g.baseScale[i]);
    g.paddles();
    g.active = true;
    g.app.Trace("pingpong: start (%s), camera %s", twoPlayers ? "2 players" : "1 player", g.hasCamera ? "found" : "missing");
    return true;
}

void PingPong::Stop() {
    Impl& g = *m;
    if (!g.active) return;
    world::World& w = g.w();
    for (Player& p : g.players) {
        if (p.paddle >= 0) w.Remove(p.paddle);
        p.paddle = -1;
        if (world::Entity* e = w.Get(p.entity); e && w.FindLayer(*e, kUpperBody)) w.StopLayer(*e, kUpperBody, kClipBlend);
    }
    if (g.ball.entity >= 0) w.Remove(g.ball.entity);
    g.ball.entity = -1;
    g.counterScale(0, 1), g.counterScale(1, 1);
    ape::Hud_Hide(kSlyCounter);
    ape::Hud_Hide(kBentleyCounter);
    g.active = false;
    g.app.Trace("pingpong: stop at %d - %d", g.score[0], g.score[1]);
}

void PingPong::Update(float dt, const ape::PadState* const pads[2]) {
    Impl& g = *m;
    if (!g.active) return;
    g.pads[0] = pads[0], g.pads[1] = g.twoPlayers ? pads[1] : nullptr;
    if (!g.started) {   // FUN_003d280c: PingPongGameStarted once
        g.started = true;
        if (g.hideout) g.hideout->ChangeState("PingPongGameStarted");
    }
    g.camera(dt);
    // FUN_003d2514: each player; its state's timer runs while the state stays
    const int stateA = g.players[0].state;
    for (Player& p : g.players) {
        const int before = p.state;
        if (p.ai) g.computer(p, dt);
        else g.human(p, dt);
        if (p.state == before) p.timer += dt;
        // TODO: a finished UpperBody clip fades out (kClipBlend), the base clip under it again; retail's layer end
        // (the anim system's own one-shot layer release) is not traced
        if (p.layerClip && g.layerDone(p))
            if (world::Entity* e = g.ent(p)) {
                g.w().StopLayer(*e, kUpperBody, kClipBlend);
                p.layerClip = false;
            }
    }
    if ((stateA == 7 || stateA == 8) && g.players[0].state != 7 && g.players[0].state != 8) g.score[0] = g.score[1] = 0;
    g.updateBall(dt);
    g.updateScores(dt);
    // (the trace: the states as they change, for the routes and the comparison with RPCS3's peeks)
    const int key = g.players[0].state * 100 + g.players[1].state * 10 + g.ball.state;
    if (key != g.traced) {
        g.traced = key;
        g.app.Trace("pingpong: A %d B %d ball %d at %.2f %.2f %.2f to %.2f %.2f %.2f scale %.2f tA %.3f tB %.3f reachB %.2f skillB %.2f "
                    "score %d-%d rally %d", g.players[0].state, g.players[1].state, g.ball.state, g.ball.pos[0], g.ball.pos[1],
                    g.ball.pos[2], g.ball.to[0], g.ball.to[1], g.ball.to[2], g.ball.scale, g.players[0].t, g.players[1].t,
                    g.players[1].reach, g.players[1].skill, g.score[0], g.score[1], g.rally);
    }
}

}  // namespace cane::sly4
