"""Replay a private installed guest and compare real Test World frames.
Usage: python Test-Environment.py GAME CLI DATA SCRATCH [opengl|vulkan]
Requires NumPy and Pillow. Never uses the player's profile.
"""
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile

import numpy as np
from PIL import Image

game, cli, data, scratch = (Path(arg).resolve(strict=True) for arg in sys.argv[1:5])
renderer = sys.argv[5] if len(sys.argv) > 5 else "opengl"
region = json.loads((data / "extraction_manifest.json").read_bytes())["region"]
root = Path(tempfile.mkdtemp(prefix=f"environment-{region}-{renderer}-", dir=scratch))
shots = dict(before=45, tint=58, vignette=68, panorama=82, fog=96, early=104,
             storm=119, noon=129, night=140, water=154, dry=161, red=173, blue=186, after=210)
print(root, flush=True)

guest = r'''
#include <sly/environment.h>
#include <sly/scene.h>
namespace draw = sly::render;
namespace fx = sly::vfx;
namespace sea = sly::water;
namespace a = sly::assets;
using sly::command::Ticket;

#define LINE_(n) #n
#define LINE(n) LINE_(n)
#define REQUIRE(x) do { if (!(x)) { sly::log(SLY_LOG_WARNING,"Environment assertion " LINE(__LINE__)); __builtin_trap(); } } while (0)
static unsigned frame;
static Ticket pending, panorama, square, anchor, layer, vignette, day, emitter, extras[3];
static fx::Parameters particles;
static sea::Parameters water;
static const draw::EffectSettings tint{{1,.05f,0},.55f};

int sly_mod_init() { return SLY_OK; }
void sly_mod_shutdown() {}
void sly_mod_update(float) {
    ++frame;
    Ticket rejected=993;
    if (frame==10 && !enabled) {
        REQUIRE(draw::setEffect(draw::Tint,tint,rejected)==SLY_E_DENIED);
        REQUIRE(draw::setWeather(draw::Rain,1,rejected)==SLY_E_DENIED);
        REQUIRE(draw::setEnvironment({},rejected)==SLY_E_DENIED);
        REQUIRE(draw::setTime(8,rejected)==SLY_E_DENIED);
        REQUIRE(draw::setFog({},rejected)==SLY_E_DENIED);
        REQUIRE(draw::setSky(1,rejected)==SLY_E_DENIED);
        REQUIRE(sea::setParameters(1,water,rejected)==SLY_E_DENIED);
        REQUIRE(fx::spawn(fx::Smoke,particles,rejected)==SLY_E_DENIED);
        REQUIRE(fx::update(1,particles,rejected)==SLY_E_DENIED);
        REQUIRE(fx::stop(1,rejected)==SLY_E_DENIED && rejected==993);
        REQUIRE(draw::releaseLayer(1,rejected)==SLY_E_DENIED);
    }
    if (frame==212) REQUIRE(sly::log(SLY_LOG_INFO,"Environment probe passed")==SLY_OK);
    if (!enabled) return;
    if (pending) {
        int status=731;
        REQUIRE(sly::command::getResult(pending,status)==SLY_OK);
        REQUIRE(status==(frame==13 ? SLY_E_STALE_HANDLE : SLY_OK));
        pending=0;
    }
    switch (frame) {
    case 10: {
        float invalid=__builtin_nanf("");
        auto bad=particles; bad.speed=invalid;
        REQUIRE(fx::spawn(fx::Smoke,bad,rejected)==SLY_E_INVALID_ARGUMENT);
        bad=particles; bad.count=fx::MaxParticles+1;
        REQUIRE(fx::spawn(fx::Sparks,bad,rejected)==SLY_E_INVALID_ARGUMENT);
        REQUIRE(fx::stop(419,rejected)==SLY_E_STALE_HANDLE);
        REQUIRE(draw::setTime(24,rejected)==SLY_E_INVALID_ARGUMENT);
        REQUIRE(draw::setTime(invalid,rejected)==SLY_E_INVALID_ARGUMENT);
        REQUIRE(draw::setWeather(draw::Rain,61,rejected)==SLY_E_INVALID_ARGUMENT);
        REQUIRE(draw::setEffect(draw::Tint,{{0,1,1},1},rejected)==SLY_E_INVALID_ARGUMENT);
        auto profile=draw::Environment{}; profile.exposure=invalid;
        REQUIRE(draw::setEnvironment(profile,rejected)==SLY_E_INVALID_ARGUMENT);
        auto fog=draw::Fog{}; fog.farCm=fog.nearCm;
        REQUIRE(draw::setFog(fog,rejected)==SLY_E_INVALID_ARGUMENT);
        REQUIRE(draw::setSky(0,rejected)==SLY_E_STALE_HANDLE);
        REQUIRE(sea::setParameters(0,water,rejected)==SLY_E_STALE_HANDLE);
        auto badWater=water; badWater.amplitude=invalid;
        REQUIRE(sea::setParameters(0,badWater,rejected)==SLY_E_INVALID_ARGUMENT);
        REQUIRE(sly_mod_command(263,&invalid,2,&rejected,8)==SLY_E_INVALID_ARGUMENT);
        REQUIRE(sly_mod_command(263,&invalid,4,&rejected,4)==SLY_E_INVALID_ARGUMENT && rejected==993);
        REQUIRE(a::resolve("sky",a::Image,panorama)==SLY_OK);
        REQUIRE(a::request(panorama,pending)==SLY_OK);
        break;
    }
    case 12:
        REQUIRE(draw::setSky(panorama,pending)==SLY_OK);
        REQUIRE(a::release(panorama)==SLY_OK);
        break;
    case 13:
        REQUIRE(a::resolve("sky",a::Image,panorama)==SLY_OK);
        REQUIRE(a::request(panorama,pending)==SLY_OK);
        break;
    case 14:
        REQUIRE(a::resolve("square",a::Image,square)==SLY_OK);
        REQUIRE(a::request(square,pending)==SLY_OK);
        break;
    case 15:
        REQUIRE(draw::setSky(square,rejected)==SLY_E_INVALID_ARGUMENT && rejected==993);
        REQUIRE(a::release(square)==SLY_OK);
        break;
    case 50:
        REQUIRE(draw::setEffect(draw::Tint,tint,pending)==SLY_OK);
        layer=pending;
        REQUIRE(draw::setTime(2,rejected)==SLY_E_BUSY && rejected==993);
        break;
    case 62: {
        REQUIRE(draw::setEffect(draw::Vignette,tint,pending)==SLY_OK); vignette=pending;
        break;
    }
    case 63:
        REQUIRE(draw::releaseLayer(layer,rejected)==SLY_E_STALE_HANDLE);
        break;
    case 72: REQUIRE(draw::releaseLayer(vignette,pending)==SLY_OK); break;
    case 74: REQUIRE(draw::setSky(panorama,pending)==SLY_OK); layer=pending; break;
    case 75: REQUIRE(a::release(panorama)==SLY_OK); break;
    case 86: REQUIRE(draw::releaseLayer(layer,pending)==SLY_OK); break;
    case 88: REQUIRE(draw::setFog({{0,.9f,.3f},10,400,.9f},pending)==SLY_OK); layer=pending; break;
    case 100: REQUIRE(draw::releaseLayer(layer,pending)==SLY_OK); break;
    case 101: REQUIRE(draw::setWeather(draw::Storm,.25f,pending)==SLY_OK); layer=pending; break;
    case 121: REQUIRE(draw::releaseLayer(layer,pending)==SLY_OK); break;
    case 122: REQUIRE(draw::setEnvironment({},pending)==SLY_OK); layer=pending; break;
    case 132: REQUIRE(draw::setTime(0,pending)==SLY_OK); day=pending; break;
    case 143: REQUIRE(draw::releaseLayer(day,pending)==SLY_OK); break;
    case 144: REQUIRE(draw::releaseLayer(layer,pending)==SLY_OK); break;
    case 145: {
        sly_handle_t actor{};
        REQUIRE(sly::player::entity(actor)==SLY_OK);
        REQUIRE(sly::entity::position(actor,particles.position)==SLY_OK);
        particles.size=32;
        particles.radius=100;
        particles.count=48;
        particles.color={1,0,0};
        auto position=particles.position; position.z+=30;
        REQUIRE(sly::entity::spawn(0,{position,{}},pending)==SLY_OK);
        anchor=pending;
        break;
    }
    case 146:
        water.color={0,.7f,1};
        REQUIRE(sea::setParameters(anchor,water,pending)==SLY_OK); layer=pending;
        break;
    case 158: REQUIRE(sly::entity::despawn(anchor,pending)==SLY_OK); break;
    case 159:
        REQUIRE(draw::releaseLayer(layer,rejected)==SLY_E_STALE_HANDLE);
        REQUIRE(sea::setParameters(anchor,water,rejected)==SLY_E_STALE_HANDLE);
        break;
    case 163:
        particles.position.z+=190;
        REQUIRE(fx::spawn(fx::Fireflies,particles,pending)==SLY_OK);
        emitter=pending;
        break;
    case 176:
        particles.color={0,0,1};
        REQUIRE(fx::update(emitter,particles,pending)==SLY_OK);
        break;
    case 189: REQUIRE(fx::stop(emitter,pending)==SLY_OK); break;
    case 190:
        REQUIRE(fx::stop(emitter,rejected)==SLY_E_STALE_HANDLE);
        REQUIRE(fx::update(emitter,particles,rejected)==SLY_E_STALE_HANDLE);
        REQUIRE(fx::spawn(fx::Smoke,particles,pending)==SLY_OK); emitter=pending;
        break;
    case 191: case 192: case 193:
        REQUIRE(fx::spawn(fx::Sparks,particles,pending)==SLY_OK); extras[frame-191]=pending;
        break;
    case 194:
        REQUIRE(fx::spawn(fx::Smoke,particles,rejected)==SLY_E_LIMIT && rejected==993);
        REQUIRE(fx::stop(emitter,pending)==SLY_OK);
        break;
    case 195: case 196: case 197: REQUIRE(fx::stop(extras[frame-195],pending)==SLY_OK); break;
    }
    if (pending) {
        int status=731;
        REQUIRE(sly::command::getResult(pending,status)==SLY_E_NOT_READY && status==731);
    }
}
'''


provider = r'''
// Deliberately share both halves of a valid private handle. The receiver
// must still be unable to release a layer or take over an emitter.
SLY_SERVICE(unsigned method, int high) {
    Ticket h=method==1 ? layer : emitter;
    return int(high ? h>>32 : h);
}
'''

observer = r'''
#include <sly/environment.h>
#include <sly/ui.h>
using sly::command::Ticket;
static unsigned frame;
static Ticket lease, pending;
static void check(bool passed) { if (!passed) __builtin_trap(); }
static Ticket foreign(unsigned method) {
    int lo{},hi{};
    check(sly::call("environment",method,0,lo)==SLY_OK);
    check(sly::call("environment",method,1,hi)==SLY_OK);
    const Ticket h=unsigned(lo)|(Ticket(unsigned(hi))<<32);
    check(h!=0);
    return h;
}
int sly_mod_init() { return SLY_OK; }
void sly_mod_shutdown() {}
void sly_mod_update(float) {
    Ticket out=721;
    if (pending) {
        int status=321;
        check(sly::command::getResult(pending,status)==SLY_OK && status==SLY_OK);
        pending=0;
    }
    switch (++frame) {
    // Independent canvas guests can coexist with the singleton text HUD.
    case 1: check(slyforge::ui::submit({})==SLY_OK); break;
    case 55:
        check(sly::render::releaseLayer(foreign(1),out)==SLY_E_STALE_HANDLE);
        check(sly::render::setEffect(sly::render::Tint,{},out)==SLY_E_CONFLICT && out==721);
        break;
    case 171:
        check(sly::vfx::update(foreign(2),{},out)==SLY_E_STALE_HANDLE);
        check(sly::vfx::stop(foreign(2),out)==SLY_E_STALE_HANDLE && out==721);
        break;
    case 201:
        check(sly::render::setEffect(sly::render::Tint,{},pending)==SLY_OK);
        lease=pending;
        break;
    case 203: check(sly::render::releaseLayer(lease,pending)==SLY_OK); break;
    case 205: check(sly::log(SLY_LOG_INFO,"Environment ownership passed")==SLY_OK); break;
    }
}
'''


def replay(enabled):
    home = root / ("active" if enabled else "denied")
    mods = home / "Mods"
    mods.mkdir(parents=True)
    env = {k: v for k, v in os.environ.items() if not k.upper().startswith(("SLY2", "SLY3"))}
    env.update(TEMP=str(home), TMP=str(home), SDL_AUDIODRIVER="dummy",
               SLY2N_SHOTAT=",".join(str(f) for f in shots.values()))

    def run(label, *cmd):
        p = subprocess.run(cmd, cwd=home, env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                           timeout=180, creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0))
        (home / (label + ".log")).write_bytes(p.stdout)
        if p.returncode:
            raise RuntimeError(f"{label} exited {p.returncode} in {home}")
        return p.stdout.decode("utf-8", errors="replace")

    def install(project, doc, code):
        manifest = project.parent / "manifest.json"
        manifest.write_text(json.dumps(doc), encoding="utf-8")
        (project.parent / "src/main.cpp").write_text(code)
        prefix = project.stem + "-"
        run(prefix + "build", cli, "build", project)
        archive, = (project.parent / "dist").glob("*.sly3mod")
        info = json.loads(run(prefix + "inspect", cli, "library", "inspect", archive))
        assert info["Permissions"] == doc["permissions"] and info["Regions"] == [region]
        run(prefix + "install", cli, "package.install", mods, archive, info["Digest"])
        run(prefix + "enable", cli, "package.enable", mods, info["Id"], info["Digest"])
        return info["Id"]

    project = home / "project/environment.slyn"
    run("new", cli, "new", project, "--region", region)
    manifest = project.parent / "manifest.json"
    doc = json.loads(manifest.read_bytes())
    doc["permissions"] = ["runtime.basic", "hud.write", "player.read", "entity.read"]
    if enabled:
        doc["permissions"] += ["assets.read", "assets.write", "entity.write", "render.write",
                               "effects.write", "services.provide"]
        doc["assets"] = {"sky": "png", "square": "png"}
        private = project.parent / "files/assets/mod"
        private.mkdir(parents=True, exist_ok=True)
        # A vertical color ramp catches flipped panoramas and single-color stand-ins.
        sky = Image.new("RGB", (64, 32))
        sky.putdata([(58, 85 + y * 5, 249) for y in range(32) for x in range(64)])
        sky.save(private / "sky.png")
        Image.new("RGB", (8, 8), (237, 17, 7)).save(private / "square.png")
    owner = install(project, doc, f"constexpr bool enabled={int(enabled)};\n" + guest + (provider if enabled else ""))
    required = owner
    if enabled:
        other = home / "observer/observer.slyn"
        run("observer-new", cli, "new", other, "--region", region)
        client = json.loads((other.parent / "manifest.json").read_bytes())
        client["permissions"] = ["runtime.basic", "hud.write", "ui.draw", "render.write",
                                 "effects.write", "services.call." + owner]
        client["dependencies"] = [{"id": owner, "version": ">=1.0.0"}]
        required = install(other, client, observer)
    log = run("game", game, "--data-dir", data, "--user-dir", home, "--mods", mods,
              "--headless", "--fixed-dt", "--renderer", renderer, "--size", "1280x720",
              "--mod-test-world", "--no-mod-packages", "--guest-library", mods,
              "--guest-required", required, "--frames", "216")
    assert "quarantined" not in log and "Environment assertion" not in log, home
    if enabled:
        assert "Environment ownership passed" in log, home
    for marker in ("sly-runtime: active " + owner, "Environment probe passed", "sly-runtime: released " + owner):
        assert marker in log, (home, marker)
    frames = {}
    for name, frame in shots.items():
        path, = home.glob(f"frame_*{frame:06}_t*.png")
        with Image.open(path) as image:
            assert image.size == (1280, 720)
            frames[name] = np.asarray(image.convert("RGB"), dtype=np.int16)
    print("PASS guest", home.name, flush=True)
    return frames


baseline = replay(False)
active = replay(True)
diff = {k: active[k] - baseline[k] for k in shots}
changed = {k: int((np.max(np.abs(v), axis=2) > 4).sum()) for k, v in diff.items()}
print(changed, flush=True)
(root / "metrics.json").write_text(json.dumps(changed, indent=2))
assert all(np.array_equal(active[k], baseline[k]) for k in ("before", "dry", "after"))
assert changed["tint"] > 600000 and 20000 < changed["vignette"] < changed["tint"]
assert np.max(np.abs(diff["vignette"][340:380, 610:670])) == 0
sky = active["panorama"][20:195, 800:900]
assert np.max(np.abs(sky[:, :, [0, 2]] - [58, 249])) <= 2
assert sky[-10:, :, 1].mean() > sky[:10, :, 1].mean() + 4
assert changed["fog"] > 50000
assert np.abs(diff["storm"]).mean() > np.abs(diff["early"]).mean()
assert active["noon"][30:100, 800:900].mean() > active["night"][30:100, 800:900].mean() + 40
assert changed["water"] > 5000
assert ((diff["red"][:, :, 0] - diff["red"][:, :, 2]) > 25).sum() > 200
assert ((diff["blue"][:, :, 2] - diff["blue"][:, :, 0]) > 25).sum() > 200
print("PASS", region, renderer, "sky, fog, weather, daylight, post effects, water and emitters")
