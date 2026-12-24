"""Exercise package GLBs, native box collision and scene frames in isolated profiles.
Run python Test-SceneApi.py GAME CLI DATA SCRATCH [opengl|vulkan] [--stress] with Pillow and NumPy.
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


def model(distant):
    # A two-sided panel, visible directly along native +X. The second model
    # uses just one triangle, so the detail switch changes shape and color.
    vertices = [-.9, -.6, 0, .9, -.6, 0, .9, .6, 0, -.9, .6, 0]
    indices = [0, 1, 2] if distant else [0, 1, 2, 0, 2, 3]
    binary = struct.pack("<12f", *vertices) + bytes(indices)
    gltf = dict(asset={"version": "2.0"}, scene=0, scenes=[{"nodes": [0, 1]}],
                nodes=[{"name": "door", "mesh": 0}, {"name": "top", "translation": [0, 1.5, 0]}],
                meshes=[{"primitives": [{"attributes": {"POSITION": 0}, "indices": 1, "material": 0}]}],
                materials=[{"doubleSided": True, "pbrMetallicRoughness": {
                    "baseColorFactor": [0, 0, 1, 1] if distant else [1, 0, 0, 1]}}],
                buffers=[{"byteLength": len(binary)}],
                bufferViews=[{"buffer": 0, "byteLength": 48},
                             {"buffer": 0, "byteOffset": 48, "byteLength": len(indices)}],
                accessors=[{"bufferView": 0, "componentType": 5126, "type": "VEC3", "count": 4,
                            "min": [-.9, -.6, 0], "max": [.9, .6, 0]},
                           {"bufferView": 1, "componentType": 5121, "type": "SCALAR", "count": len(indices)}])
    if not distant:
        # Move the empty socket from 150 to 250 cm above its parent's origin.
        binary += b"\0" * (-len(binary) % 4)
        offset = len(binary)
        binary += struct.pack("<8f", 0, .2, 0, 1.5, 0, 0, 2.5, 0)
        gltf["buffers"][0]["byteLength"] = len(binary)
        gltf["bufferViews"] += [{"buffer": 0, "byteOffset": offset, "byteLength": 8},
                                {"buffer": 0, "byteOffset": offset + 8, "byteLength": 24}]
        gltf["accessors"] += [{"bufferView": 2, "componentType": 5126, "type": "SCALAR",
                               "count": 2, "min": [0], "max": [.2]},
                              {"bufferView": 3, "componentType": 5126, "type": "VEC3", "count": 2}]
        gltf["animations"] = [{"name": "lift", "extras": {"slyforge": {"blendSeconds": 0}},
                               "samplers": [{"input": 2, "output": 3, "interpolation": "LINEAR"}],
                               "channels": [{"sampler": 0, "target": {"node": 1, "path": "translation"}}]}]
    meta = json.dumps(gltf).encode("ascii")
    meta += b" " * (-len(meta) % 4)
    binary += b"\0" * (-len(binary) % 4)
    return (struct.pack("<4sIII4s", b"glTF", 2, 28 + len(meta) + len(binary), len(meta), b"JSON")
            + meta + struct.pack("<I4s", len(binary), b"BIN\0") + binary)


GUEST = r'''
#include <sly/scene.h>
#include <sly/spatial.h>
#include <sly/animation.h>
#include <sly/movement.h>
#define LINE_(n) #n
#define LINE(n) LINE_(n)
#define REQUIRE(x) do { if (!(x)) { sly::log(SLY_LOG_WARNING,"Scene failure " LINE(__LINE__)); __builtin_trap(); } } while (0)
using sly::command::Ticket;
namespace entity = sly::entity;
namespace mesh = sly::mesh;
namespace phys = sly::physics;
namespace assets = sly::assets;
using sly::scene::Pose;
static Ticket ticket, parentId, child, binding, lease;
static assets::Handle panel, distant;
static unsigned frame;
static constexpr Pose location{{1400,0,180},{}};
static constexpr sly::scene::Box box{{}, {10,90,60}};
static void done(int expected = SLY_OK) {
    int status = 987;
    REQUIRE(sly::command::getResult(ticket, status) == SLY_OK && status == expected);
}
static void checkRay(float y, float top) {
    phys::Hit hit{};
    REQUIRE(phys::raycast({1400,y,500},{0,0,-1},600,hit) == SLY_OK);
    REQUIRE(hit.hit && hit.normal.z > .99f && __builtin_fabsf(hit.position.z - top) < .02f);
}
int sly_mod_init() { return SLY_OK; }
void sly_mod_shutdown() {}
void sly_mod_update(float) {
    ++frame;
    Ticket other = 731;
    Pose pose{};
    if (!granted) {
        if (frame == 10) {
            REQUIRE(entity::spawn(0, location, other) == SLY_E_DENIED);
            REQUIRE(entity::despawn(1, other) == SLY_E_DENIED);
            REQUIRE(entity::getPose(1, pose) == SLY_E_DENIED);
            REQUIRE(entity::attach(1, 2, "", {}, other) == SLY_E_DENIED);
            REQUIRE(entity::detach(1, other) == SLY_E_DENIED);
            REQUIRE(mesh::bind(1, 2, other) == SLY_E_DENIED);
            REQUIRE(mesh::setLod(1, 0, 0, 0, other) == SLY_E_DENIED);
            REQUIRE(mesh::setPartPose(1, 0, {}, other) == SLY_E_DENIED);
            REQUIRE(phys::bindCollider(1, box, other) == SLY_E_DENIED && other == 731);
            REQUIRE(sly::log(SLY_LOG_INFO, "Scene probe passed") == SLY_OK);
        }
        return;
    }
    // Exceed the process slot count with two identical prepared meshes.
    // Per-frame upload allocation would fail before the loop completes.
    if (stress && frame >= 168 && frame <= 435) {
        if (frame == 168) {
            REQUIRE(assets::resolve("panel", assets::Model, panel) == SLY_OK);
            REQUIRE(assets::request(panel,ticket) == SLY_OK);
        } else {
            done();
            if (frame == 169) REQUIRE(entity::spawn(panel,location,ticket) == SLY_OK);
            else if (frame < 434) {
                if (frame == 170) parentId = ticket;
                if (frame > 170) REQUIRE(mesh::setPartPose(lease,0,{},other) == SLY_E_STALE_HANDLE);
                lease = ticket;
                REQUIRE(mesh::bind(parentId,panel,ticket) == SLY_OK);
            } else if (frame == 434) REQUIRE(entity::despawn(parentId,ticket) == SLY_OK);
            else REQUIRE(sly::log(SLY_LOG_INFO, "Scene rebind passed") == SLY_OK);
        }
        return;
    }
    if (stress && frame >= 436) {
        static sly_handle_t actor;
        static float floor;
        sly_vec3_t p{};
        if (frame == 436) REQUIRE(sly::player::entity(actor) == SLY_OK);
        REQUIRE(entity::position(actor,p) == SLY_OK);
        if (frame == 436) {
            floor = p.z;
            REQUIRE(entity::spawn(0,{{700,300,70},{}},ticket) == SLY_OK);
        } else if (frame == 437) {
            done(); parentId = ticket;
            REQUIRE(phys::bindCollider(parentId,{{},{140,140,70}},ticket) == SLY_OK);
        } else if (frame == 438) {
            done();
            REQUIRE(sly::player::teleport({{700,300,142},0},ticket) == SLY_OK);
        } else if (frame == 439) {
            done();
        } else if (frame == 474) {
            // Hold the actor for over half a second on the new collider.
            REQUIRE(__builtin_fabsf(p.x-700) < 2 && __builtin_fabsf(p.y-300) < 2);
            REQUIRE(__builtin_fabsf(p.z-floor-140) < 3);
            REQUIRE(entity::despawn(parentId,ticket) == SLY_OK);
        } else if (frame == 475) {
            done();
        } else if (frame == 516) {
            REQUIRE(__builtin_fabsf(p.z-floor) < 3 && __builtin_fabsf(p.x-700) < 2);
            REQUIRE(sly::log(SLY_LOG_INFO, "Scene support passed") == SLY_OK);
        }
        return;
    }
    switch (frame) {
    case 8:
        REQUIRE(assets::resolve("panel", assets::Model, panel) == SLY_OK);
        REQUIRE(assets::resolve("distant", assets::Model, distant) == SLY_OK);
        REQUIRE(entity::spawn(panel, location, other) == SLY_E_STALE_HANDLE);
        REQUIRE(assets::request(panel, ticket) == SLY_OK);
        break;
    case 9:
        done();
        REQUIRE(assets::request(distant, ticket) == SLY_OK);
        break;
    case 10:
        done();
        REQUIRE(entity::spawn(0, {{0,0,__builtin_nanf("")},{}}, other) == SLY_E_INVALID_ARGUMENT);
        REQUIRE(sly_mod_command(200, &panel, 8, &other, 8) == SLY_E_INVALID_ARGUMENT);
        REQUIRE(entity::despawn(panel, other) == SLY_E_STALE_HANDLE);
        REQUIRE(entity::spawn(0, location, ticket) == SLY_OK);
        REQUIRE(entity::spawn(0, location, other) == SLY_E_BUSY && other == 731);
        break;
    case 11:
        done(); parentId = ticket;
        REQUIRE(entity::spawn(0, {}, ticket) == SLY_OK);
        break;
    case 12:
        done(); child = ticket;
        REQUIRE(entity::attach(child,parentId,"missing",{},other) == SLY_E_INVALID_ARGUMENT);
        REQUIRE(entity::attach(child,parentId,"",{{0,125,0},{}},ticket) == SLY_OK);
        break;
    case 13:
        done(); binding = ticket;
        REQUIRE(entity::getPose(child,pose) == SLY_OK && pose.position.y == 125 && pose.position.z == 180);
        REQUIRE(entity::attach(parentId,child,"",{},other) == SLY_E_CONFLICT);
        REQUIRE(entity::setPose(child,location,other) == SLY_E_CONFLICT);
        REQUIRE(entity::detach(binding,ticket) == SLY_OK);
        break;
    case 14:
        done();
        REQUIRE(entity::getPose(child,pose) == SLY_OK && pose.position.y == 125);
        REQUIRE(entity::detach(binding,other) == SLY_E_STALE_HANDLE);
        REQUIRE(phys::bindCollider(child,{{},{2,2,0}},other) == SLY_E_INVALID_ARGUMENT);
        REQUIRE(phys::bindCollider(child,box,ticket) == SLY_OK);
        break;
    case 15:
        done(); checkRay(125,240);
        REQUIRE(entity::setPose(child,{{1400,-125,150},{}},ticket) == SLY_OK);
        break;
    case 16:
        done(); checkRay(125,0); checkRay(-125,210);
        REQUIRE(phys::bindCollider(child,{},ticket) == SLY_OK);
        break;
    case 17:
        done(); checkRay(-125,0);
        REQUIRE(phys::bindCollider(child,box,ticket) == SLY_OK);
        break;
    case 18:
        done(); checkRay(-125,210);
        break;
    case 32:
        REQUIRE(mesh::bind(parentId,panel,ticket) == SLY_OK);
        break;
    case 33:
        done(); lease = ticket;
        REQUIRE(mesh::setPartPose(parentId,0,{},other) == SLY_E_STALE_HANDLE);
        REQUIRE(mesh::setPartPose(lease,1,{},other) == SLY_E_INVALID_ARGUMENT);
        REQUIRE(entity::attach(child,parentId,"top",{},ticket) == SLY_OK);
        break;
    case 34:
        done(); binding = ticket;
        REQUIRE(entity::getPose(child,pose) == SLY_OK && pose.position.z == 330);
        checkRay(-125,0); checkRay(0,390);
        REQUIRE(mesh::bind(parentId,panel,other) == SLY_E_CONFLICT);
        REQUIRE(sly::animation::bindRig(parentId,panel,ticket) == SLY_OK);
        break;
    case 35:
        done();
        REQUIRE(sly::animation::setState(parentId,"lift",ticket) == SLY_OK);
        break;
    case 36:
        done();
        break;
    case 41:
        REQUIRE(entity::getPose(child,pose) == SLY_OK && pose.position.z > 330 && pose.position.z < 430);
        checkRay(0,pose.position.z + 60);
        break;
    case 53:
        REQUIRE(entity::getPose(child,pose) == SLY_OK && pose.position.z == 430);
        checkRay(0,490);
        REQUIRE(entity::detach(binding,ticket) == SLY_OK);
        break;
    case 54:
        done();
        REQUIRE(entity::getPose(child,pose) == SLY_OK && pose.position.z == 430);
        REQUIRE(entity::despawn(child,ticket) == SLY_OK);
        break;
    case 55:
        done(); checkRay(0,0);
        REQUIRE(entity::getPose(child,pose) == SLY_E_STALE_HANDLE);
        REQUIRE(phys::bindCollider(child,box,other) == SLY_E_STALE_HANDLE);
        break;
    case 60:
        REQUIRE(mesh::setPartPose(lease,0,{{0,85,0},{45,0,0}},ticket) == SLY_OK);
        break;
    case 61:
        done();
        REQUIRE(mesh::setLod(lease,distant,30,20,other) == SLY_E_INVALID_ARGUMENT);
        break;
    case 84:
        REQUIRE(mesh::setLod(lease,distant,10,0,ticket) == SLY_OK);
        break;
    case 85: done(); break;
    case 108:
        REQUIRE(mesh::setLod(lease,0,0,10,ticket) == SLY_OK);
        break;
    case 109: done(); break;
    case 130:
        REQUIRE(mesh::bind(parentId,panel,ticket) == SLY_OK);
        break;
    case 131:
        done();
        REQUIRE(mesh::setPartPose(lease,0,{},other) == SLY_E_STALE_HANDLE);
        REQUIRE(entity::spawn(panel,location,ticket) == SLY_OK);
        break;
    case 132:
        done(); child = ticket;
        REQUIRE(entity::attach(child,parentId,"door",{{0,0,130},{}},ticket) == SLY_OK);
        break;
    case 133:
        done(); binding = ticket;
        REQUIRE(entity::despawn(parentId,ticket) == SLY_OK);
        break;
    case 134:
        done();
        REQUIRE(entity::detach(binding,other) == SLY_E_STALE_HANDLE);
        REQUIRE(entity::getPose(child,pose) == SLY_OK && pose.position.z == 310);
        REQUIRE(entity::despawn(child,ticket) == SLY_OK);
        break;
    case 135:
        done();
        REQUIRE(assets::release(panel) == SLY_OK && assets::release(distant) == SLY_OK);
        REQUIRE(entity::spawn(panel, location, other) == SLY_E_STALE_HANDLE);
        REQUIRE(sly::log(SLY_LOG_INFO, "Scene probe passed") == SLY_OK);
        break;
    }
}
'''

SHOTS = {"before": 24, "visible": 49, "posed": 73, "distant": 98, "hidden": 120, "released": 156}


def replay(folder, granted, region, game, cli, data, renderer, stress):
    mods = folder / "Mods"
    mods.mkdir(parents=True)
    env = {k: v for k, v in os.environ.items() if not k.upper().startswith(("SLY", "SAFEHOUSE"))}
    env.update(dict.fromkeys(("USERPROFILE", "APPDATA", "LOCALAPPDATA", "TMP", "TEMP"), str(folder)))
    env.update(SDL_AUDIODRIVER="dummy", SLY3_CAMAT="800,0,180,1400,0,180",
               SLY2N_SHOTAT=",".join(map(str, SHOTS.values())))

    def run(label, *args):
        p = subprocess.run(args, cwd=folder, env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                           timeout=180, creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0))
        (folder / (label + ".log")).write_bytes(p.stdout)
        if p.returncode:
            raise RuntimeError((label, folder, p.stdout.decode(errors="replace")[-1400:]))
        return p.stdout.decode(errors="replace")

    src = folder / "project"
    project = src / "scene.slyn"
    run("new", cli, "new", project, "--region", region)
    (src / "src/main.cpp").write_text(f"constexpr bool granted={int(granted)}, stress={int(stress)};\n" + GUEST,
                                      encoding="utf-8")
    manifest = src / "manifest.json"
    doc = json.loads(manifest.read_bytes())
    doc["permissions"] += ["player.read", "entity.read"]
    if granted:
        doc["permissions"] += ["physics.read", "assets.read", "assets.write", "entity.write",
                               "physics.write", "mesh.write", "animation.read", "animation.write"]
        if stress:
            doc["permissions"].insert(doc["permissions"].index("physics.write"), "player.write")
        doc["assets"] = {"panel": "glb", "distant": "glb"}
        private = src / "files/assets/mod"
        private.mkdir(parents=True, exist_ok=True)
        for variant in doc["assets"]:
            (private / (variant + ".glb")).write_bytes(model(variant == "distant"))
    manifest.write_text(json.dumps(doc), encoding="utf-8")
    run("build", cli, "build", project)
    archive, = (src / "dist").glob("*.sly3mod")
    info = json.loads(run("inspect", cli, "library", "inspect", archive))
    assert info["Permissions"] == doc["permissions"] and info["Regions"] == [region]
    run("install", cli, "package.install", mods, archive, info["Digest"])
    run("enable", cli, "package.enable", mods, info["Id"], info["Digest"])
    log = run("game", game, "--data-dir", data, "--user-dir", folder, "--mods", mods, "--headless",
              "--fixed-dt", "--renderer", renderer, "--size", "1280x720", "--mod-test-world",
              "--no-mod-packages", "--guest-library", mods, "--guest-required", info["Id"],
              "--frames", "550" if stress and granted else "165")
    assert "quarantined" not in log and "Scene failure" not in log, folder
    for marker in ("sly-runtime: active " + info["Id"], "Scene probe passed", "sly-runtime: released " + info["Id"]):
        assert marker in log, (folder, marker)
    if stress and granted:
        assert "Scene rebind passed" in log and "Scene support passed" in log, folder
    frames = {}
    for name, frame in SHOTS.items():
        path, = folder.glob(f"frame_*{frame:06}_t*.png")
        with Image.open(path) as image:
            assert image.size == (1280, 720)
            frames[name] = np.asarray(image.convert("RGB"), dtype=np.int16)
    print("PASS guest", folder.name, flush=True)
    return frames


if __name__ == "__main__":
    game, cli, data, scratch = (Path(arg).resolve(strict=True) for arg in sys.argv[1:5])
    renderer = sys.argv[5] if len(sys.argv) > 5 and sys.argv[5] != "--stress" else "opengl"
    stress = "--stress" in sys.argv[5:]
    region = json.loads((data / "extraction_manifest.json").read_bytes())["region"]
    root = Path(tempfile.mkdtemp(prefix=f"scene-{region}-{renderer}-", dir=scratch))
    print(root, flush=True)
    enabled = replay(root / "granted", True, region, game, cli, data, renderer, stress)
    baseline = replay(root / "denied", False, region, game, cli, data, renderer, stress)
    measures = {}
    for name in SHOTS:
        frame = enabled[name]
        mask = np.max(np.abs(frame - baseline[name]), axis=2) > 4
        ys, xs = np.where(mask)
        if xs.size:
            assert xs.min() > 0 and xs.max() < frame.shape[1]-1 and ys.min() > 0 and ys.max() < frame.shape[0]-1
        bounds = [int(x) for x in (xs.min(), ys.min(), xs.max(), ys.max())] if xs.size else []
        measures[name] = dict(changed=int(mask.sum()), bounds=bounds, center=float(xs.mean()) if xs.size else None,
                              red=int(np.count_nonzero(mask & (frame[:,:,0] - frame[:,:,2] > 15))),
                              blue=int(np.count_nonzero(mask & (frame[:,:,2] - frame[:,:,0] > 15))))
    print(measures, flush=True)
    (root / "metrics.json").write_text(json.dumps(measures, indent=2))
    for name in ("before", "hidden", "released"):
        assert measures[name]["changed"] == 0
    assert measures["visible"]["red"] > 2000 and measures["posed"]["red"] > 2000
    assert abs(measures["posed"]["center"] - measures["visible"]["center"]) > 20
    assert 500 < measures["distant"]["blue"] < measures["visible"]["red"] * .75
    print("PASS", region, renderer, "mesh, sockets, pose, LOD, box raycasts and cleanup")
