"""Compare native Test World frames for an installed guest with and without lights.
Usage: python Test-Lighting.py GAME CLI DATA SCRATCH [opengl|vulkan]
Requires Pillow and NumPy. Every run creates private profiles inside SCRATCH.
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
backend = {"opengl": 1, "vulkan": 2}[renderer]
region = json.loads((data / "extraction_manifest.json").read_bytes())["region"]
root = Path(tempfile.mkdtemp(prefix=f"lights-{region}-{renderer}-", dir=scratch))
shots = {"before": 44, "red": 88, "blue": 118, "released": 156}
print(root, flush=True)

guest = r'''
#include <sly/lighting.h>
#define LINE_(n) #n
#define LINE(n) LINE_(n)
#define VERIFY(x) do { if (!(x)) { sly::log(SLY_LOG_WARNING,"Light failure " LINE(__LINE__)); __builtin_trap(); } } while (0)
namespace lamp = sly::light;
namespace draw = sly::render;
using sly::command::Ticket;
static Ticket ticket;
static lamp::Handle first, second;
static lamp::Point point{{0,0,120}, 850, 1, 0, 0, 1.8f};
static unsigned frame;
static void checkResult() {
    int status = 987;
    VERIFY(sly::command::getResult(ticket, status) == SLY_OK && status == SLY_OK);
}
static void pending() {
    int status = 987;
    VERIFY(sly::command::getResult(ticket, status) == SLY_E_NOT_READY && status == 987);
}
int sly_mod_init() { return SLY_OK; }
void sly_mod_shutdown() {}
void sly_mod_update(float) {
    Ticket other = 731;
    if (++frame == 10) {
        draw::Capabilities caps{};
        caps.backend = 99;
        if (mode == 0) {
            VERIFY(draw::getCapabilities(caps) == SLY_E_DENIED && caps.backend == 99);
        } else {
            VERIFY(draw::getCapabilities(caps) == SLY_OK && caps.backend == backend);
            VERIFY(caps.width == 1280 && caps.height == 720 && caps.samples >= 1);
            VERIFY((caps.features & draw::SceneRGBA8) && (caps.features & draw::ForwardPointLights));
            VERIFY(caps.lightsPerMod == 2 && caps.lightsPerWorld == 8);
            VERIFY(caps.lightsPerObject == 4 && caps.shadowLightsPerMod == 0);
            VERIFY(sly_mod_command(120, nullptr, 0, &caps, 1) == SLY_E_INVALID_ARGUMENT && caps.backend == backend);
        }
        if (mode < 2) {
            VERIFY(lamp::create(point, other) == SLY_E_DENIED);
            VERIFY(lamp::update(1, point, other) == SLY_E_DENIED);
            VERIFY(lamp::release(1, other) == SLY_E_DENIED && other == 731);
        } else {
            auto invalid = point;
            invalid.position.z = __builtin_nanf("");
            VERIFY(lamp::create(invalid, other) == SLY_E_INVALID_ARGUMENT);
            invalid = point; invalid.red = 1.01f;
            VERIFY(lamp::create(invalid, other) == SLY_E_INVALID_ARGUMENT);
            invalid = point; invalid.radius = 1201;
            VERIFY(lamp::create(invalid, other) == SLY_E_INVALID_ARGUMENT);
            invalid = point; invalid.intensity = 0;
            VERIFY(lamp::create(invalid, other) == SLY_E_INVALID_ARGUMENT && other == 731);
            VERIFY(lamp::release(~0ULL, other) == SLY_E_STALE_HANDLE);
        }
    }
    if (frame == 142) VERIFY(sly::log(SLY_LOG_INFO, "Lighting probe passed") == SLY_OK);
    if (mode != 2) return;
    switch (frame) {
    case 58: {
        sly_handle_t actor{};
        VERIFY(sly::player::entity(actor) == SLY_OK);
        VERIFY(sly::entity::position(actor, point.position) == SLY_OK);
        point.position.z += 160;
        point.position.x -= 100;
        VERIFY(lamp::create(point, ticket) == SLY_OK && ticket);
        pending();
        VERIFY(lamp::create(point, other) == SLY_E_BUSY && other == 731);
        break;
    }
    case 59:
        checkResult();
        first = ticket;
        point.position.x += 200;
        VERIFY(lamp::create(point, ticket) == SLY_OK && ticket && ticket != first);
        break;
    case 60:
        checkResult();
        second = ticket;
        VERIFY(lamp::create(point, other) == SLY_E_LIMIT && other == 731);
        break;
    case 97:
        point.position.x -= 200;
        point.red = 0;
        point.blue = 1;
        VERIFY(lamp::update(first, point, ticket) == SLY_OK);
        pending();
        break;
    case 98:
        checkResult();
        point.position.x += 200;
        VERIFY(lamp::update(second, point, ticket) == SLY_OK);
        break;
    case 99:
        checkResult();
        point.radius = 0;
        VERIFY(lamp::update(second, point, other) == SLY_E_INVALID_ARGUMENT && other == 731);
        point.radius = 850;
        break;
    case 126:
        VERIFY(lamp::release(first, ticket) == SLY_OK);
        pending();
        break;
    case 127:
        checkResult();
        VERIFY(lamp::release(first, other) == SLY_E_STALE_HANDLE && other == 731);
        VERIFY(lamp::release(second, ticket) == SLY_OK);
        break;
    case 128:
        checkResult();
        VERIFY(lamp::update(second, point, other) == SLY_E_STALE_HANDLE && other == 731);
        break;
    }
}
'''


def replay(mode):
    folder = root / ("denied", "read", "lit")[mode]
    mods = folder / "Mods"
    mods.mkdir(parents=True)
    env = {k: v for k, v in os.environ.items() if not k.upper().startswith(("SLY2", "SLY3"))}
    env.update(TEMP=str(folder), TMP=str(folder), SDL_AUDIODRIVER="dummy",
               SLY2N_SHOTAT=",".join(str(f) for f in shots.values()))

    def run(label, *cmd):
        result = subprocess.run(cmd, cwd=folder, env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                                timeout=180, creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0))
        (folder / (label + ".log")).write_bytes(result.stdout)
        if result.returncode:
            raise RuntimeError(f"{label} exited {result.returncode} in {folder}")
        return result.stdout.decode("utf-8", errors="replace")

    project = folder / "project/lighting.slyn"
    run("new", cli, "new", project, "--region", region)
    manifest = project.parent / "manifest.json"
    doc = json.loads(manifest.read_bytes())
    rights = ["runtime.basic", "hud.write", "player.read", "entity.read"]
    doc["permissions"] = rights + ["render.read", "render.write"][:mode]
    manifest.write_text(json.dumps(doc), encoding="utf-8")
    (project.parent / "src/main.cpp").write_text(f"constexpr unsigned mode={mode}, backend={backend};\n" + guest)
    run("build", cli, "build", project)
    archive, = (project.parent / "dist").glob("*.sly3mod")
    info = json.loads(run("inspect", cli, "library", "inspect", archive))
    assert info["Permissions"] == doc["permissions"] and info["Regions"] == [region]
    run("install", cli, "package.install", mods, archive, info["Digest"])
    run("enable", cli, "package.enable", mods, info["Id"], info["Digest"])
    log = run("game", game, "--data-dir", data, "--user-dir", folder, "--mods", mods,
              "--headless", "--fixed-dt", "--renderer", renderer, "--size", "1280x720",
              "--mod-test-world", "--no-mod-packages", "--guest-library", mods,
              "--guest-required", info["Id"], "--frames", "162")
    assert "quarantined" not in log and "Light failure" not in log, folder
    for marker in ("sly-runtime: active " + info["Id"], "Lighting probe passed", "sly-runtime: released " + info["Id"]):
        assert marker in log, (folder, marker)
    output = {}
    for name, frame in shots.items():
        file, = folder.glob(f"frame_*{frame:06}_t*.png")
        with Image.open(file) as image:
            assert image.size == (1280, 720)
            output[name] = np.asarray(image.convert("RGB"), dtype=np.int16)
    print("PASS guest", folder.name, flush=True)
    return output


baseline = replay(1)
lit = replay(2)
denied = replay(0)
metrics = {}
for name in shots:
    delta = lit[name] - baseline[name]
    changed = np.max(np.abs(delta), axis=2) > 4
    y, x = np.where(changed)
    metrics[name] = dict(changed=int(changed.sum()),
                         denied=int(np.count_nonzero(np.any(denied[name] != baseline[name], axis=2))),
                         red=int(np.count_nonzero(delta[:, :, 0] - delta[:, :, 2] > 15)),
                         blue=int(np.count_nonzero(delta[:, :, 2] - delta[:, :, 0] > 15)),
                         bounds=[int(v) for v in (x.min(), y.min(), x.max(), y.max())] if x.size else [])
print(metrics, flush=True)
(root / "metrics.json").write_text(json.dumps(metrics, indent=2))
assert all(v["denied"] == 0 for v in metrics.values())
assert np.array_equal(lit["before"], baseline["before"]) and np.array_equal(lit["released"], baseline["released"])
for channel in ("red", "blue"):
    assert metrics[channel][channel] > 100 and metrics[channel]["changed"] < 1280 * 720 // 4
print("PASS", region, renderer, "native light creation, update and release")
