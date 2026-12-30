#pragma once
#include <sly/gameplay.h>

// Pip vs Cinder. Local coordinates in centimetres and times in seconds.
// Stage transforms this lane without changing the campaign or its actors.
namespace duel {
namespace ui = slyforge::ui;
using namespace sly;
enum Piece : unsigned { Pip, Cinder, Ring, Count };
struct Round { float closeSpeed, windup, opening; unsigned punch; };
constexpr Round rounds[] = {
    {166, 1.05f, 1.00f, 50},    // Two hits to defeat Cinder
    {207,  .87f,  .90f, 34},    // Three, with alternating attacks
    {250,  .70f,  .81f, 25}     // Four, tighter tells
};
constexpr unsigned lastRound = sizeof(rounds) / sizeof(*rounds) - 1;
constexpr float edge = 225, lane = 1440, deck = 12, jabReach = 212;
constexpr float stride = 295, evadeTime = .44f, evadeCooldown = 1.f;
constexpr unsigned incoming = 34;
enum class Beat { Ready, Approach, Tell, Swing, Open, Stagger, RoundWon, Win, Loss };

inline float clamp(float x, float a, float b) { return x < a ? a : x > b ? b : x; }
inline float arc(float t) { return t > 0 && t < 1 ? 4 * t * (1 - t) : 0; }
inline float pulse(float t) { return t < .5f ? t * 2 : 2 - t * 2; }

// Guard hits use the real host damage service. A hit changes state only once
// the host has committed it. A lethal hit also retires the target's entity.
struct Bout {
    unsigned round{}, attack{}, hp[2]{100,100};
    float x[2]{-139,139};
    Beat beat = Beat::Ready;
    float timer = .62f, length = .62f, bob{}, evade{}, recharge{}, punch{}, stun{}, buffer{}, recoil{};
    bool dodge{}, whiff{}, stepLogged{}, blockLogged{};
    void enter(Beat b, float duration) { beat = b; timer = length = duration; }
    float progress() const { return clamp(1.f - timer / length, 0, 1); }
    bool sweep() const { return round && (attack & 1); }
    float gap() const { return x[Cinder] - x[Pip]; }
    bool done() const { return beat == Beat::Win || beat == Beat::Loss || beat == Beat::RoundWon; }
    bool close() const { return gap() <= jabReach; }
    bool canHit() const { return (beat == Beat::Open || (beat == Beat::Swing && timer < .055f)) && !stun; }
    void hit(Piece target, unsigned remaining) {
        hp[target] = remaining;
        if (!remaining) {
            if (target == Pip) {
                enter(Beat::Loss, 1);
                log(SLY_LOG_INFO, "Duel loss");
            } else if (round == lastRound) {
                enter(Beat::Win, 1);
                log(SLY_LOG_INFO, "Duel win");
            } else {
                enter(Beat::RoundWon, 1.1f);
                log(SLY_LOG_INFO, "Duel round clear");
            }
        } else if (target == Pip) {
            // A clean hit staggers Pip past most of the counter window.
            stun = .81f;
            buffer = 0;
            log(SLY_LOG_INFO, "Duel hit Pip");
        } else {
            enter(Beat::Stagger, .38f);
            log(SLY_LOG_INFO, "Duel counter");
        }
    }

    // One timing decision per attack, independent of the two pose updates.
    Piece advance(float dt, ui::Input pad) {
        const auto& tuning = rounds[round];
        bob += dt * 1.55f;
        if (bob >= 1) bob -= 1;
        timer = clamp(timer - dt, 0, length);
        float* timers[]{&recharge, &evade, &punch, &stun, &buffer, &recoil};
        for (auto* clock : timers)
            *clock = clamp(*clock - dt, 0, 2);
        if (done()) return Count; // Let the last jab and dodge settle during the victory spin.
        if (beat == Beat::Ready) {
            if (timer == 0) enter(Beat::Approach, .95f);
            return Count;
        }

        const int axis = int(!!(pad.held & ui::Right)) - int(!!(pad.held & ui::Left));
        if (axis && !stun && !stepLogged) {
            log(SLY_LOG_INFO, "Duel move");
            stepLogged = true;
        }
        if (!stun) {
            x[Pip] = clamp(x[Pip] + axis * stride * dt, -edge, x[Cinder] - 152);
            if ((pad.pressed & ui::Next) && !recharge) {
                evade = evadeTime;
                recharge = evadeCooldown;
                buffer = 0;
            }
            if ((pad.pressed & ui::Confirm) && !punch) buffer = .135f;
        }
        if (beat == Beat::Approach) {
            if (gap() > 176) x[Cinder] = clamp(x[Cinder] - tuning.closeSpeed * dt, x[Pip] + 176, edge);
            if (gap() <= 176.01f || !timer) {
                enter(Beat::Tell, tuning.windup + (sweep() ? .17f : 0.f));
                dodge = whiff = false;
            }
        } else if (beat == Beat::Tell && !timer) {
            enter(Beat::Swing, .18f);
            // The ram is short enough to back away from. On later rounds
            // Cinder also spins, covering a wider strip of the platform.
            whiff = gap() > (sweep() ? 271.f : 221.f);
            dodge = !whiff && evade > 0;
            if (!whiff && !dodge) return Pip;
            if (dodge) log(SLY_LOG_INFO, "Duel evade");
            else log(SLY_LOG_INFO, "Duel sidestep");
        } else if (beat == Beat::Swing && !timer) {
            enter(Beat::Open, tuning.opening);
        } else if ((beat == Beat::Open || beat == Beat::Stagger) && !timer) {
            ++attack;
            enter(Beat::Approach, .95f);
        }
        if (buffer && !stun && evade <= .17f && !punch) {
            // Buffer a slightly early counter through the last part of the swing.
            if (beat == Beat::Swing && timer >= .055f) return Count;
            buffer = 0;
            punch = .29f;
            if (canHit() && close()) return Cinder;
            recoil = .25f;
            if (!blockLogged) {
                log(SLY_LOG_INFO, "Duel guarded or short");
                blockLogged = true;
            }
        }
        return Count;
    }

    scene::Pose pose(Piece actor) const {
        if (actor == Ring) return {{0,lane,0},{}};
        const bool pip = actor == Pip;
        float px = x[actor], y = lane, z = deck + 3 + 6 * (pip ? pulse(bob) : 1 - pulse(bob));
        float yaw = pip ? -31.f : -149.f, tilt = 0, roll = 0;
        if (pip) {
            const float leap = arc(evade / evadeTime);
            const float jab = arc(punch / .29f);
            const float hurt = arc((.81f - stun) / .47f);
            px += 40 * jab - 24 * hurt;
            y += 84 * leap;
            z += 81 * leap + 12 * jab;
            tilt = -20 * leap + 21 * jab - 22 * hurt;
            roll = 18 * leap;
            yaw += 23 * jab;
        } else if (beat == Beat::Tell) {
            const float wind = progress();
            px += 18 * wind;
            z += (sweep() ? -8.f : 29.f) * wind;
            tilt = -19 * wind;
            yaw += sweep() ? 55 * wind : 0;
        } else if (beat == Beat::Swing) {
            const float t = progress(), thrust = arc(t);
            px += 18 * (1 - t) - (sweep() ? 62 : 42) * thrust;
            tilt = -19 * (1 - t) + 24 * thrust;
            z += (sweep() ? -8.f : 29.f) * (1 - t);
            if (sweep()) yaw += 55 + 305 * t;
        } else if (beat == Beat::Open) {
            tilt = 11 * arc(progress());
        } else if (beat == Beat::Stagger) {
            const float knock = arc(progress());
            px += 28 * knock;
            z += 15 * knock;
            tilt = -25 * knock;
        }
        if (done()) {
            z += 36 * arc(progress());
            yaw += 360 * progress();
        }
        return {{px, y, z}, {roll, tilt, yaw}};
    }
};

// The spectator uses exactly the same motion, cooldowns and hit checks.
// Miss a dodge once in round two so the recovery has time to play out.
inline ui::Input autopilot(const Bout& b) {
    ui::Input pad{};
    if (b.done() || b.stun) return pad;
    if (!b.close()) pad.held = ui::Right;
    const bool late = b.round == 1 && !b.attack;
    if (!late && b.beat == Beat::Tell && b.timer <= (b.sweep() ? .19f : .23f) && !b.recharge)
        pad.pressed = ui::Next;
    if (b.beat == Beat::Open && b.progress() >= .18f && b.close() && b.evade <= .17f && !b.punch)
        pad.pressed = ui::Confirm;
    return pad;
}

enum class Site { Searching, Ready, Blocked };
struct Stage {
    // The test floor uses the original lane and camera, with no player anchor.
    scene::Vector origin{0,lane,0}, anchor{};
    sly_handle_t owner{};
    float cosine = 1.f, sine{}, yaw{};
    unsigned attempt{}, step{}, failedFloor{}, blockedDeck{}, blockedEye{};
    int queryError{};
    bool elevated{};

    scene::Vector point(float x, float y, float z) const {
        return {origin.x + cosine*x - sine*y, origin.y + sine*x + cosine*y, origin.z + z};
    }
    scene::Pose place(scene::Pose local) const {
        if (!owner) return local;
        const auto p = local.position;
        local.position = point(p.x, p.y-lane, p.z);
        local.degrees.z += yaw;
        return local;
    }
    camera::View view() const {
        return {point(0,-820,358), {-820*sine,820*cosine,-255}, {0,0,1}, 33.f};
    }
    bool begin() {
        return player::entity(owner) == SLY_OK && entity::position(owner,anchor) == SLY_OK;
    }
    bool nearby() const {
        if (!owner) return true;
        scene::Vector p{};
        if (entity::position(owner,p) != SLY_OK) return false;
        const float dx=p.x-anchor.x, dy=p.y-anchor.y;
        return dx*dx+dy*dy <= 240.f*240.f && p.z-anchor.z <= 240 && p.z-anchor.z >= -240;
    }

    // Use narrow sight lines for this visual stage. A swept physics body
    // includes low kerbs and decoration well outside the visible fight.
    bool clear(scene::Vector from, scene::Vector to, unsigned& blocked) {
        const scene::Vector d{to.x-from.x,to.y-from.y,to.z-from.z};
        const float distance=__builtin_sqrtf(d.x*d.x+d.y*d.y+d.z*d.z);
        physics::Hit hit{};
        const int rc=physics::raycast(from,d,distance,hit);
        if (rc!=SLY_OK) queryError=rc;
        else if (hit.hit) ++blocked;
        return rc==SLY_OK && !hit.hit;
    }

    // A broad-phase geometry budget can be exhausted by the whole resident
    // world. With no trustworthy floor, place a purely visual stage in the
    // air, looking away from the anchor. Never override an observed blocker.
    void floating() {
        elevated=true;
        cosine=-1; sine=0; yaw=180;
        origin={anchor.x,anchor.y-860,anchor.z+112};
    }
    void report() const {
        // A single line fits the host log quota even in the round-start frame.
        char line[128]="Arena site";
        unsigned n=10;
        auto value=[&](const char* name,int x) {
            while (*name) line[n++]=*name++;
            if (x<0) {line[n++]='-';x=-x;}
            char digits[10]; unsigned count=0;
            do {digits[count++]=char('0'+x%10);x/=10;} while (x);
            while (count) line[n++]=digits[--count];
        };
        value(" attempt=",int(attempt));
        value(" floor=",int(failedFloor));
        value(" deck=",int(blockedDeck));
        value(" eye=",int(blockedEye));
        value(" status=",queryError);
        value(" yaw=",int(yaw));
        value(" height=",int(origin.z-anchor.z));
        sly_runtime_log(SLY_LOG_INFO,line,n);
    }
    // One phase per update, at most six spatial reads. Do not bind a
    // collider or write into the campaign even when the ring is elevated.
    Site next() {
        step = 0;
        if (++attempt<32) return Site::Searching;
        if ((queryError==SLY_E_LIMIT || queryError==SLY_E_NOT_READY) &&
            !blockedDeck && !blockedEye) {
            floating();
            return Site::Ready;
        }
        return Site::Blocked;
    }
    Site search() {
        constexpr float diag=.70710678f;
        struct Axis { float x,y,angle; };
        constexpr Axis axes[] = {{-1,0,180}, {0,-1,-90}, {0,1,90}, {1,0,0},
            {diag,diag,45}, {diag,-diag,-45}, {-diag,diag,135}, {-diag,-diag,-135}};
        if (!step) {
            const auto axis=axes[attempt%8];
            cosine=axis.x; sine=axis.y; yaw=axis.angle;
            const unsigned tier=attempt/8;
            elevated=tier!=0;
            // The camera is 820 cm behind the ring. Keep its origin on
            // the player's side of the nearest wall, not behind the player.
            constexpr float distance[]{875,860,830,825};
            constexpr float lift[]{0,110,330,680};
            origin={anchor.x-sine*distance[tier], anchor.y+cosine*distance[tier], anchor.z+lift[tier]};
            if (!elevated) {
                constexpr float footprint[][2]={{0,0},{-303,0},{303,0},{0,-205},{0,205}};
                float high=-250, low=250;
                for (const auto& xy: footprint) {
                    physics::Hit hit{};
                    const int rc=physics::raycast(point(xy[0],xy[1],160), {0,0,-1}, 335, hit);
                    if (rc!=SLY_OK) queryError=rc;
                    if (rc!=SLY_OK || !hit.hit || hit.normal.z<.90f) {++failedFloor; return next();}
                    const float z=hit.position.z-anchor.z;
                    if (z>high) high=z;
                    if (z<low) low=z;
                    if (high-low>12) {++failedFloor;return next();}
                }
                origin.z+=high+2;
            }
            ++step;
            return Site::Searching;
        }
        if (step==1) {
            constexpr float lanes[]{0,-132,132};
            for (float y: lanes) {
                const float end=y ? 254.f : 323.f;
                if (!clear(point(-end,y,26),point(end,y,26),blockedDeck) ||
                    !clear(point(end,y,124),point(-end,y,124),blockedDeck))
                    return next();
            }
            ++step;
            return Site::Searching;
        }
        // Check the lens and both edges of the fighting lane before taking the camera.
        constexpr float focus[]{0,-238,238};
        for (float x: focus) {
            if (!clear(view().position,point(x,0,38),blockedEye) ||
                !clear(point(x,0,166),view().position,blockedEye))
                return next();
        }
        return Site::Ready;
    }
};
} // namespace duel
