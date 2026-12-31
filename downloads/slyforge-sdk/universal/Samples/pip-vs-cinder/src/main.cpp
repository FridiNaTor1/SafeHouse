// Pip vs Cinder | SlyForge portable arena. Edit rounds and placement in duel.h.
// The stock player is never a combat target. Only our own spawned GLBs move.
#include "duel.h"
#include "hud.h"

namespace duel {
enum class Request { None, Load, Create, Move, Damage, Remove };
struct Arena {
    Bout bout{};
    Stage stage{};
    assets::Handle model[Count]{};
    scene::Handle actor[Count]{};
    command::Ticket pending{};
    sly_handle_t cameraLease{};
    Request operation{};
    Piece subject{}, turn{};
    unsigned loaded{}, cleanup{}, probes{};
    float retryFloor{}, resultTime{}, holdUp{}, noticeTime{};
    const char* notice{};
    bool looking{}, watching{}, upLatched{}, hadHud{};
    bool onFloor{}, active{}, playing{}, dutch{}, failed{}, cameraBusy{};
    ui::Canvas hud{};
};
Arena a;
constexpr float probeX[]{-410, 410};

// World handles are opaque. Probe two points on the stock flat test floor,
// not a country-specific level number shared with an ordinary campaign.
int probe() {
    for (float x : probeX) {
        physics::Hit hit{};
        const int result = physics::raycast({x,lane,250}, {0,0,-1}, 300, hit);
        if (result != SLY_OK) return result;
        if (!hit.hit || hit.oid != 0x7fff0000 || hit.position.z < -.5f || hit.position.z > .5f)
            return SLY_E_NOT_READY;
    }
    a.onFloor = true;
    log(SLY_LOG_INFO, "Duel floor ready");
    return SLY_OK;
}

void leave() {
    if (a.cameraLease) {
        camera::release(a.cameraLease);
        a.cameraLease = 0;
    }
    if (a.active) log(SLY_LOG_INFO, "Duel exit");
    a.active = a.playing = a.looking = false;
    a.cleanup = Count;
}
void explain(const char* nl, const char* en) {
    a.notice = a.dutch ? nl : en;
    a.noticeTime = 3.f;
}
void reset(unsigned round) {
    a.bout = Bout{};
    a.resultTime = 0;
    a.bout.round = round;
    a.playing = false;
    a.turn = Pip;
    a.cleanup = 2;  // keep the stage between rounds
}
int open() {
    const int rc = camera::acquire(a.cameraLease);
    a.cameraBusy = rc != SLY_OK;
    if (rc != SLY_OK) return rc;
    const camera::View v = a.stage.view();
    if (const int view = camera::setView(a.cameraLease, v); view != SLY_OK) {
        leave();
        a.cameraBusy = true;
        return view;
    }
    a.active = true;
    if (a.onFloor) {
        if (a.watching) log(SLY_LOG_INFO, "Duel watch test");
        else log(SLY_LOG_INFO, "Duel play test");
    } else if (a.stage.elevated) {
        if (a.watching) log(SLY_LOG_INFO, "Duel watch raised");
        else log(SLY_LOG_INFO, "Duel play raised");
    } else {
        if (a.watching) log(SLY_LOG_INFO, "Duel watch ground");
        else log(SLY_LOG_INFO, "Duel play ground");
    }
    reset(0);
    a.cleanup = Count; // A quick reopen may still have the previous ring.
    return SLY_OK;
}

int queue(Request op, Piece piece, int result) {
    if (result == SLY_OK) {
        a.operation = op;
        a.subject = piece;
    }
    return result;
}
int finish() {
    if (!a.pending) return SLY_OK;
    int status = SLY_E_NOT_READY;
    const int rc = command::getResult(a.pending, status);
    if (rc == SLY_E_NOT_READY || rc == SLY_E_BUSY) return rc;
    const auto ticket = a.pending;
    a.pending = 0;
    if (rc != SLY_OK) return rc;
    if (a.operation == Request::Remove && status == SLY_E_STALE_HANDLE) status = SLY_OK;
    if (status != SLY_OK) return status;
    const Piece p = a.subject;
    switch (a.operation) {
    case Request::Load: ++a.loaded; break;
    case Request::Create: a.actor[p] = ticket; break;
    case Request::Remove: a.actor[p] = 0; break;
    case Request::Damage: {
        damage::Health hp{};
        const int read = damage::getHealth(a.actor[p], hp);
        if (read == SLY_E_STALE_HANDLE) {
            // A successful lethal hit despawns exactly its own target.
            a.actor[p] = 0;
            hp.remaining = 0;
        } else if (read != SLY_OK) return read;
        a.bout.hit(p, hp.remaining);
        break;
    }
    default: break;
    }
    a.operation = Request::None;
    return SLY_OK;
}

// One command slot shared by both actors. Poll before reuse or a restart.
int tick(float dt, ui::Input pad) {
    const bool opening = !a.active && !a.looking && !a.failed && pad.available && (pad.pressed & ui::Toggle);
    if ((a.active || a.looking) &&
        (!pad.available || (pad.pressed & (ui::Back | ui::Toggle)) || !a.stage.nearby())) leave();
    if (const int result = finish(); result != SLY_OK) return result;
    if (opening) {
        a.stage = Stage{};
        a.noticeTime = a.holdUp = 0;
        a.upLatched = a.cameraBusy = false;
        // A Garage request carries one initial action in pressed only.
        // A normal L3 + L1 on an older host opens in player mode.
        a.watching = (pad.pressed & ui::Next) != 0;
        if (!a.onFloor && !a.stage.begin()) {
            explain("Wacht even en probeer opnieuw", "Wait a moment and retry");
            return SLY_OK;
        }
        a.looking = true;
    }
    if (a.looking) {
        if (!a.onFloor) {
            const auto result = a.stage.search();
            if (result == Site::Searching) return SLY_OK;
            a.stage.report();
            if (result == Site::Blocked) {
                log(SLY_LOG_WARNING, "Duel no clear view");
                leave();
                explain("Geen vrij zicht. Verplaats je even.", "View blocked. Move a little and retry.");
                return SLY_OK;
            }
        }
        a.looking = false;
        const int rc = open();
        if (rc != SLY_OK) {
            if (rc == SLY_E_CONFLICT || rc == SLY_E_BUSY || rc == SLY_E_NOT_READY) {
                log(SLY_LOG_WARNING, "Duel camera busy, retry L3 + L1");
                explain("Camera bezet. Probeer opnieuw.", "Camera busy. Please retry.");
                return SLY_E_BUSY;
            }
            return rc;
        }
    } else if (a.active && (pad.pressed & ui::Previous)) {
        reset(0);
        log(SLY_LOG_INFO, "Duel restart");
    } else if (a.active && (a.bout.beat == Beat::Win || a.bout.beat == Beat::Loss)) {
        a.resultTime += clamp(dt, 0, .08f);
        if (a.resultTime >= 5.f) leave();
    }
    while (a.cleanup) {
        const auto p = Piece(a.cleanup - 1);
        if (a.actor[p]) {
            const int rc = entity::despawn(a.actor[p], a.pending);
            if (rc != SLY_E_STALE_HANDLE) return queue(Request::Remove, p, rc);
            a.actor[p] = 0;
        }
        --a.cleanup;
    }
    if (!a.active) return SLY_OK;
    if (!(pad.held & ui::Up)) {
        a.holdUp = 0;
        a.upLatched = false;
    } else if (!a.upLatched && !(pad.held & (ui::Left | ui::Right))) {
        a.holdUp += clamp(dt,0,.08f);
        if (a.holdUp >= .5f && !a.bout.done()) {
            a.watching = !a.watching;
            a.upLatched = true;
            if (a.watching) log(SLY_LOG_INFO, "Duel watch");
            else log(SLY_LOG_INFO, "Duel play");
        }
    }
    if (!a.playing) {
        // The real stage mesh also marks the Garage's opt-in arena protocol.
        constexpr const char* names[] = {"pip", "cinder", "sly-arena-v1"};
        if (a.loaded < Count) {
            const auto p = Piece(a.loaded);
            const int rc = assets::resolve(names[p], assets::Model, a.model[p]);
            if (rc != SLY_OK) return rc;
            return queue(Request::Load, p, assets::request(a.model[p], a.pending));
        }
        for (int i = Ring; i >= 0; --i) {
            const auto p = Piece(i);
            if (!a.actor[p])
                return queue(Request::Create, p, entity::spawn(a.model[p], a.stage.place(a.bout.pose(p)), a.pending));
        }
        a.playing = true;
        if (!a.bout.round) log(SLY_LOG_INFO, "Duel round 1");
        else if (a.bout.round == 1) log(SLY_LOG_INFO, "Duel round 2");
        else log(SLY_LOG_INFO, "Duel round 3");
    }
    auto& b = a.bout;
    const Piece target = b.advance(clamp(dt, 0, .08f), a.watching ? autopilot(b) : pad);
    if (target != Count) {
        const unsigned power = target == Pip ? incoming : rounds[b.round].punch;
        return queue(Request::Damage, target, damage::apply(a.actor[target], power, damage::Impact, a.pending));
    }
    if (b.beat == Beat::RoundWon && !b.timer) {
        reset(b.round + 1);
        return SLY_OK;
    }
    const Piece p = !a.actor[Pip] ? Cinder : !a.actor[Cinder] ? Pip : a.turn;
    a.turn = p == Pip ? Cinder : Pip;
    return queue(Request::Move, p, entity::setPose(a.actor[p], a.stage.place(b.pose(p)), a.pending));
}

void update(float dt) {
    ui::Input pad{};
    if (ui::input(pad) != SLY_OK) pad = {};
    if (a.noticeTime > 0) a.noticeTime -= dt;
    if (!a.active && !a.looking) {
        const bool start = pad.available && (pad.pressed & ui::Toggle);
        if (!a.probes || start) {
            language::Locale locale{};
            if (language::getCurrent(locale) == SLY_OK)
                a.dutch = locale.code[0] == 'n' && locale.code[1] == 'l';
        }
        // An ordinary world stays quiet until explicitly invited. A late
        // Test World still gets its own opener, without a permanent poll.
        if (!a.onFloor && (start || (a.probes < 12 && (a.retryFloor -= dt) <= 0))) {
            ++a.probes;
            a.retryFloor = .35f;
            probe();
        }
    }
    const int rc = tick(dt, pad);
    if (rc != SLY_OK && rc != SLY_E_BUSY && rc != SLY_E_NOT_READY) {
        if (!a.failed) log(SLY_LOG_WARNING, "Duel command failed");
        a.failed = true;
        leave();
        explain("Arena gestopt. Herlaad de wereld.", "Arena stopped. Reload this world.");
    }
    if (a.looking) {
        a.hud.reset(true);
        a.hud.rect(157, 117, 326, 46, night);
        a.hud.label(171, 130, 172, 14, a.dutch ? "Vrije plek zoeken" : "Finding room", mint);
        a.hud.button(349, 128, ui::Back);
        a.hud.label(391, 131, 84, 13, a.dutch ? "Stop" : "Cancel");
    } else if (a.active || a.onFloor) {
        draw(a.hud, a.bout, a.active, a.dutch, a.failed, a.cameraBusy, a.watching);
    } else if (a.noticeTime > 0) {
        a.hud.reset();
        a.hud.rect(140, 117, 360, 40, night);
        a.hud.label(156, 130, 328, 13, a.notice, gold);
    } else {
        if (!a.hadHud) return;
        a.hud.reset();
    }
    const int submitted = ui::submit(a.hud);
    if (submitted == SLY_OK) a.hadHud = a.hud.count != 0;
    else if (a.active || a.looking) {
        log(SLY_LOG_WARNING, "Duel HUD unavailable");
        leave();
    }
}
} // namespace duel

int sly_mod_init() { return SLY_OK; }
SLY_EVENT(unsigned type, unsigned, unsigned) {
    // All handles belong to this world. The host revokes them on unload.
    if (type == SLY_WORLD_LOADED || type == SLY_WORLD_UNLOADING) duel::a = {};
}
void sly_mod_update(float dt) { if (dt > 0) duel::update(dt); }
void sly_mod_shutdown() {}
