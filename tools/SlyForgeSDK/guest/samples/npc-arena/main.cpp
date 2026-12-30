// Standalone Test World demo. The project includes a copy of the controllers
// for Guest Kits that ship gameplay.h but predate npc.h and boss.h.
#if __has_include(<sly/boss.h>)
#include <sly/boss.h>
#else
#include "boss.h"
#endif

using namespace sly;
using namespace slyforge::ui;
namespace {
// Change speeds (cm/s), detection, leash, follow distance and attacks here.
// Attacks use reach (cm), windup (s), recovery (s), damage and optional category.
constexpr npc::Behavior companion{270, 820, 980, 155, {155, .25f, .52f, 15}};
constexpr boss::Phase phases[] = {
    {100, {145, 750, 950, 120, {145, .55f, .90f, 12}}, 0},
    { 70, {195, 780, 970, 120, {170, .42f, .76f, 17}}, .5f},
    { 30, {260, 850, 990, 120, {185, .36f, .50f, 24, damage::Hazard}}, .4f}
};

struct Arena {
    npc::Agent pip{};
    boss::Fight cinder{};
    assets::Handle model{};
    command::Ticket pending{};
    unsigned stage = 0;
    float elapsed[2]{};
    bool bossTurn = false, assisting = true, failed = false;
};
Arena arena;
Canvas canvas;

int prepare(scene::Vector player) {
    auto& a = arena;
    if (a.pending) {
        int status = SLY_E_NOT_READY;
        const int rc = command::getResult(a.pending, status);
        if (rc != SLY_OK) return rc;
        if (status != SLY_OK) {
            a.pending = 0;
            return status;
        }
        if (a.stage == 1) a.pip.actor = a.pending;
        if (a.stage == 3) a.cinder.agent.actor = a.pending;
        a.pending = 0;
        ++a.stage;
    }
    const bool bossModel = a.stage >= 2;
    if (a.stage == 4) {
        log(SLY_LOG_INFO, "Arena ready");
        return SLY_OK;
    }
    if (a.stage % 2 == 0) {
        int rc = assets::resolve(bossModel ? "cinder" : "pip", assets::Model, a.model);
        if (rc != SLY_OK) return rc;
        return assets::request(a.model, a.pending);
    }
    scene::Pose pose{{player.x + (bossModel ? 480.f : -10.f), player.y + 335.f, 0}, {}};
    pose.degrees.z = bossModel ? 180.f : 0.f;
    return entity::spawn(a.model, pose, a.pending);
}

void draw() {
    const auto& a = arena;
    const auto& boss = a.cinder.agent;
    constexpr unsigned mint = 0x55ebccff, coral = 0xff9565ff;
    canvas.reset();
    canvas.rect(160, 20, 320, 55, 0x14203dea);
    canvas.label(174, 26, 114, 13, "PIP", mint);
    const char* title = a.cinder.phase == 2 ? "CINDER  III" : a.cinder.phase ? "CINDER  II" : "CINDER  I";
    canvas.label(333, 26, 134, 13, title, coral);
    canvas.rect(174, 43, 134, 5, 0x384766ff);
    canvas.rect(333, 43, 134, 5, 0x384766ff);
    canvas.bar(174, 43, 134, 5, int(a.pip.health), mint);
    canvas.bar(333, 43, 134, 5, int(boss.health), coral);
    if (a.failed || !boss.health || !a.pip.health) {
        canvas.label(174, 53, 280, 13, a.failed ? "Arena unavailable" : !boss.health ? "Pip wins" : "Cinder wins");
    } else {
        canvas.button(166, 51, Previous);
        canvas.label(205, 54, 105, 12, a.assisting ? "Recall Pip" : "Send Pip");
        const char* action = boss.state == npc::State::Windup ? "Charging" :
            boss.state == npc::State::Transition ? "New phase" :
            boss.state == npc::State::Recover ? "Recovering" : "Tracking";
        canvas.label(333, 54, 134, 12, action);
    }
    submit(canvas);
}

// Lean back before a strike, then spring forward. Use only a free command slot.
int animate(npc::Agent& actor) {
    if (actor.pending) return SLY_OK;
    scene::Pose pose{};
    const int rc = entity::getPose(actor.actor, pose);
    if (rc != SLY_OK) return rc;
    const float tilt = actor.state == npc::State::Windup ? -15.f :
        actor.state == npc::State::Transition ? -22.f :
        actor.state == npc::State::Recover ? 19.f * actor.timer : 0.f;
    const float diff = tilt - pose.degrees.y;
    if (diff < .1f && diff > -.1f) return SLY_OK;
    pose.degrees.y = tilt;
    return entity::setPose(actor.actor, pose, actor.pending);
}

int tick(float seconds) {
    auto& a = arena;
    sly_handle_t playerHandle = 0;
    scene::Vector player{};
    int rc = player::entity(playerHandle);
    if (rc != SLY_OK) return rc;
    if ((rc = entity::position(playerHandle, player)) != SLY_OK) return rc;
    if (a.stage < 4) return prepare(player);
    input::Value button{};
    if ((rc = input::getAction(input::L1, button)) != SLY_OK) return rc;
    if (button.pressed) {
        a.assisting = !a.assisting;
        if (!a.assisting) log(SLY_LOG_INFO, "Arena recall");
    }
    // The guest shares one command slot. Keep elapsed time for each actor.
    for (auto& elapsed : a.elapsed) {
        elapsed += seconds;
        if (elapsed > .1f) elapsed = .1f;
    }
    auto& dt = a.elapsed[a.bossTurn];
    auto& boss = a.cinder.agent;
    if (a.bossTurn) {
        rc = boss::update(a.cinder, phases, {a.pip.actor}, dt);
        if (a.cinder.changed) {
            if (a.cinder.phase == 1) log(SLY_LOG_INFO, "Arena phase II");
            else log(SLY_LOG_INFO, "Arena phase III");
        }
    } else {
        rc = npc::update(a.pip, companion, {a.assisting ? boss.actor : 0, &player}, dt);
    }
    if (rc == SLY_OK) rc = animate(a.bossTurn ? boss : a.pip);
    if (rc == SLY_OK) {
        dt = 0;
        a.bossTurn = !a.bossTurn;
    }
    if (rc == SLY_E_STALE_HANDLE && (boss.state == npc::State::Gone || a.pip.state == npc::State::Gone)) {
        if (boss.health) log(SLY_LOG_INFO, "Arena Cinder wins");
        else log(SLY_LOG_INFO, "Arena Pip wins");
        return SLY_OK;
    }
    return rc;
}
}

int sly_mod_init() { return SLY_OK; }
SLY_EVENT(unsigned type, unsigned, unsigned) {
    if (type == SLY_WORLD_UNLOADING || type == SLY_WORLD_LOADED) arena = {};
}
void sly_mod_update(float seconds) {
    if (!arena.failed && arena.pip.health && arena.cinder.agent.health && seconds > 0) {
        const int rc = tick(seconds);
        if (rc != SLY_OK && rc != SLY_E_NOT_READY && rc != SLY_E_BUSY) {
            arena.failed = true;
            sly::log(SLY_LOG_WARNING, "Arena command failed");
        }
    }
    if (arena.stage == 4 || arena.failed) draw();
}
void sly_mod_shutdown() {}
