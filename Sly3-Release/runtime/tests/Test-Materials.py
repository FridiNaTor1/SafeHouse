"""Install two private test packages, exercise all nine material/texture APIs
and compare actual Test World pixels. Usage: GAME CLI DATA SCRATCH [opengl|vulkan].
Requires Python, NumPy and Pillow. No installed mod profile is touched.
"""
import json
import os
from pathlib import Path
import struct
import subprocess
import sys
import tempfile

import numpy as np
from PIL import Image

guest = r'''
#include <sly/material.h>
#include <sly/scene.h>
#define STR_(x) #x
#define STR(x) STR_(x)
#define VERIFY(x) do { if (!(x)) { sly::log(SLY_LOG_WARNING,"Material failure " STR(__LINE__)); __builtin_trap(); } } while (0)
namespace m = sly::material;
namespace t = sly::texture;
namespace a = sly::assets;
using sly::command::Ticket;
static Ticket ticket, panel, red, blue, camera, entity, surface, lease, swap;
static unsigned frame;
static void check() {
    int result = 987;
    VERIFY(sly::command::getResult(ticket, result) == SLY_OK && result == SLY_OK);
}
static void load(const char* key, a::Role role, Ticket& value) {
    VERIFY(a::resolve(key, role, value) == SLY_OK);
    VERIFY(a::request(value, ticket) == SLY_OK);
}
int sly_mod_init() { return SLY_OK; }
void sly_mod_shutdown() {}
void sly_mod_update(float) {
    m::Factors f{};
    m::Parameters params{};
    Ticket other = 731;
    switch (++frame) {
    case 8: load("panel", a::Model, panel); break;
    case 9: check(); load("red", a::Image, red); break;
    case 10: check(); load("blue", a::Image, blue); break;
    case 11:
        check();
        VERIFY(sly::entity::spawn(panel, {{0,-220,210},{}}, ticket) == SLY_OK);
        entity = ticket;
        break;
    case 12:
        check();
        VERIFY(sly::camera::acquire(sly::camera::Free, camera) == SLY_OK);
        VERIFY(sly::camera::setView(camera, {{0,-500,210},{0,1,0},{0,0,1},62}, ticket) == SLY_OK);
        break;
    case 13:
        check();
        if (!enabled) {
            params.bindings = 71;
            VERIFY(m::get(1, params) == SLY_E_DENIED && params.bindings == 71);
            VERIFY(m::create(f, other) == SLY_E_DENIED && m::setFactors(1,f,other) == SLY_E_DENIED);
            VERIFY(m::setRoughness(1,.5f,other) == SLY_E_DENIED);
            VERIFY(m::setTexture(1,m::Normal,red,other) == SLY_E_DENIED);
            VERIFY(m::bindToMesh(1,entity,0,other) == SLY_E_DENIED && m::release(1,other) == SLY_E_DENIED);
            VERIFY(t::override(1,blue,m::BaseColor,other) == SLY_E_DENIED && t::release(1,other) == SLY_E_DENIED);
            VERIFY(other == 731);
            break;
        }
        f.red = __builtin_nanf("");
        VERIFY(m::create(f, other) == SLY_E_INVALID_ARGUMENT);
        f.red = 1;
        VERIFY(sly_mod_command(220, &f, 4, &other, 8) == SLY_E_INVALID_ARGUMENT);
        VERIFY(m::create(f, ticket) == SLY_OK);
        surface = ticket;
        VERIFY(m::get(surface, params) == SLY_E_STALE_HANDLE);
        break;
    case 14:
        if (!enabled) break;
        check();
        VERIFY(m::get(surface, params) == SLY_OK && params.factors.roughness == .6f && !params.bindings);
        VERIFY(m::setRoughness(surface, -1, other) == SLY_E_INVALID_ARGUMENT);
        VERIFY(m::setTexture(surface, m::BaseColor, panel, other) == SLY_E_INVALID_ARGUMENT);
        VERIFY(m::bindToMesh(surface, entity, 1, other) == SLY_E_INVALID_ARGUMENT);
        VERIFY(m::bindToMesh(surface, panel, 0, other) == SLY_E_STALE_HANDLE && other == 731);
        f.metallic = .25f;
        VERIFY(m::setFactors(surface, f, ticket) == SLY_OK);
        break;
    case 15:
        if (!enabled) break;
        check();
        VERIFY(m::setRoughness(surface, .2f, ticket) == SLY_OK);
        break;
    case 16:
        if (!enabled) break;
        check();
        VERIFY(m::get(surface, params) == SLY_OK && params.factors.metallic == .25f && params.factors.roughness == .2f);
        VERIFY(m::setTexture(surface, m::BaseColor, red, ticket) == SLY_OK);
        break;
    case 17:
        if (enabled) check();
        break;
    case 40:
        if (!enabled) break;
        VERIFY(m::bindToMesh(surface, entity, 0, ticket) == SLY_OK);
        lease = ticket;
        break;
    case 41:
        if (!enabled) break;
        check();
        VERIFY(m::bindToMesh(surface, entity, 0, other) == SLY_E_CONFLICT);
        VERIFY(m::get(surface, params) == SLY_OK && params.images[m::BaseColor] == red && params.bindings == 1);
        break;
    case 70:
        if (!enabled) break;
        VERIFY(t::override(surface, blue, m::BaseColor, ticket) == SLY_OK);
        swap = ticket;
        break;
    case 71:
        if (!enabled) break;
        check();
        VERIFY(m::get(surface, params) == SLY_OK && params.images[m::BaseColor] == blue && params.overriddenMask == 1);
        VERIFY(t::override(surface, red, m::BaseColor, other) == SLY_E_CONFLICT && other == 731);
        break;
    case 100:
        if (enabled) VERIFY(t::release(swap, ticket) == SLY_OK);
        break;
    case 101:
        if (!enabled) break;
        check();
        VERIFY(t::release(swap, other) == SLY_E_STALE_HANDLE);
        VERIFY(m::get(surface, params) == SLY_OK && params.images[m::BaseColor] == red && !params.overriddenMask);
        break;
    case 130:
        if (enabled) VERIFY(m::release(lease, ticket) == SLY_OK);
        break;
    case 131:
        if (!enabled) break;
        check();
        VERIFY(m::get(surface, params) == SLY_OK && !params.bindings);
        VERIFY(m::release(surface, ticket) == SLY_OK);
        break;
    case 132:
        if (!enabled) break;
        check();
        VERIFY(m::get(surface, params) == SLY_E_STALE_HANDLE && m::release(surface, other) == SLY_E_STALE_HANDLE);
        break;
    case 135:
        sly::log(SLY_LOG_INFO, "Material probe passed");
        break;
    }
}
'''


def panel():
    """An original two-triangle UV test card in glTF metres, facing -X."""
    position = [(0, y, z) for y, z in ((-1,-1), (-1,1), (1,1), (1,-1))]
    blocks = [b"".join(struct.pack("<3f", *p) for p in position), struct.pack("<3f", -1,0,0)*4,
              struct.pack("<8f", 0,0, 1,0, 1,1, 0,1), struct.pack("<6H", 0,1,2, 0,2,3)]
    payload = b"".join(blocks)
    doc = dict(asset={"version": "2.0"}, scene=0, scenes=[{"nodes":[0]}],
               nodes=[{"mesh":0, "name":"Panel"}], materials=[{"doubleSided":True}],
               meshes=[{"primitives":[dict(attributes=dict(POSITION=0, NORMAL=1, TEXCOORD_0=2), indices=3, material=0)]}],
               buffers=[{"byteLength":len(payload)}],
               bufferViews=[dict(buffer=0, byteOffset=sum(map(len, blocks[:i])), byteLength=len(block)) for i, block in enumerate(blocks)],
               accessors=[dict(bufferView=i, componentType=5123 if i==3 else 5126, count=6 if i==3 else 4, type=t)
                          for i, t in enumerate(("VEC3", "VEC3", "VEC2", "SCALAR"))])
    doc["accessors"][0].update(min=[0,-1,-1], max=[0,1,1])
    encoded = json.dumps(doc).encode()
    encoded += b" " * (-len(encoded) % 4)
    return (struct.pack("<4sIII4s", b"glTF", 2, 28+len(encoded)+len(payload), len(encoded), b"JSON") +
            encoded + struct.pack("<I4s", len(payload), b"BIN\0") + payload)


def replay(enabled):
    folder = root / ("enabled" if enabled else "denied")
    mods = folder / "Mods"
    mods.mkdir(parents=True)
    env = {k:v for k,v in os.environ.items() if not k.upper().startswith(("SLY2","SLY3"))}
    env.update(TEMP=str(folder), TMP=str(folder), SDL_AUDIODRIVER="dummy", SLY2N_SHOTAT=",".join(map(str, shots)))

    def run(label, *args):
        p = subprocess.run(args, cwd=folder, env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                           timeout=180, creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0))
        (folder / (label + ".log")).write_bytes(p.stdout)
        text = p.stdout.decode(errors="replace")
        if p.returncode:
            raise RuntimeError(folder, label, p.returncode, text[-1500:])
        return text

    project = folder / "project/surfaces.slyn"
    run("new", cli, "new", project, "--region", region)
    manifest = project.parent / "manifest.json"
    doc = json.loads(manifest.read_bytes())
    doc["permissions"] = ["runtime.basic", "hud.write", "player.read", "entity.read", "camera.read", "camera.write",
                          "assets.read", "assets.write", "entity.write", "mesh.write"]
    if enabled:
        doc["permissions"] += ["render.material.read", "render.material.write"]
    doc["assets"] = {"panel":"glb", "red":"png", "blue":"png"}
    manifest.write_text(json.dumps(doc))
    assets = project.parent / "files/assets/mod"
    assets.mkdir(parents=True, exist_ok=True)
    (assets / "panel.glb").write_bytes(panel())
    for name in ("red", "blue"):
        Image.new("RGB", (4,4), name).save(assets / (name + ".png"))
    (project.parent / "src/main.cpp").write_text(f"constexpr bool enabled={int(enabled)};\n" + guest)
    run("build", cli, "build", project)
    archive, = (project.parent / "dist").glob("*.sly3mod")
    info = json.loads(run("inspect", cli, "library", "inspect", archive))
    run("install", cli, "package.install", mods, archive, info["Digest"])
    run("enable", cli, "package.enable", mods, info["Id"], info["Digest"])
    log = run("game", game, "--data-dir", data, "--user-dir", folder, "--mods", mods, "--headless", "--fixed-dt",
              "--renderer", renderer, "--size", "1280x720", "--mod-test-world", "--no-mod-packages",
              "--guest-library", mods, "--guest-required", info["Id"], "--frames", "166")
    assert "quarantined" not in log and "Material failure" not in log and "Material probe passed" in log, folder
    assert ("Renderer: Vulkan (chosen)" in log) == (renderer == "vulkan"), folder
    assert "sly-runtime: released " + info["Id"] in log, folder
    frames = {}
    for shot in shots:
        image, = folder.glob(f"frame_*{shot:06}_t*.png")
        with Image.open(image) as pic:
            frames[shot] = np.asarray(pic.convert("RGB"), dtype=np.int16)
    return frames


if __name__ == "__main__":
    game, cli, data, scratch = (Path(arg).resolve(strict=True) for arg in sys.argv[1:5])
    renderer = sys.argv[5] if len(sys.argv)>5 else "opengl"
    region = json.loads((data / "extraction_manifest.json").read_bytes())["region"]
    root = Path(tempfile.mkdtemp(prefix=f"materials-{renderer}-", dir=scratch))
    print(root, flush=True)
    shots = (29, 59, 89, 119, 152)
    denied, enabled = replay(False), replay(True)
    metrics = {}
    for frame in shots:
        delta = enabled[frame] - denied[frame]
        metrics[frame] = {"changed": int(np.count_nonzero(np.any(delta != 0, axis=2))),
                          "red": int(np.count_nonzero(delta[:,:,0] - delta[:,:,2] > 15)),
                          "blue": int(np.count_nonzero(delta[:,:,2] - delta[:,:,0] > 15))}
    (root / "metrics.json").write_text(json.dumps(metrics, indent=2))
    assert metrics[29]["changed"] == metrics[152]["changed"] == 0, metrics
    assert min(metrics[59]["red"],metrics[89]["blue"],metrics[119]["red"]) > 500, metrics
    mask = np.any(enabled[59] != denied[59], axis=2)
    for frame in (89, 119):
        assert np.array_equal(mask, np.any(enabled[frame] != denied[frame], axis=2)), metrics
    assert np.array_equal(enabled[59][mask], enabled[119][mask]), metrics
    y, x = np.where(mask)
    assert 420 <= x.min() <= 430 and 850 <= x.max() <= 860, metrics
    assert 140 <= y.min() <= 150 and 570 <= y.max() <= 580, metrics
    print("PASS", renderer, metrics)
