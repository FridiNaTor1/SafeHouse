"""Verify the guest animation commands in two disposable Test World profiles.

python Test-AnimationWorld.py CLI DATA SCRATCH [GAME] [opengl|vulkan]
Omit GAME for the CLI and package checks only.
"""
import json
import os
from pathlib import Path
import runpy
import subprocess
import sys
import tempfile

cli, data, scratch = (Path(s).resolve(strict=True) for s in sys.argv[1:4])
game = Path(sys.argv[4]).resolve(strict=True) if len(sys.argv)>4 else None
renderer = sys.argv[5] if len(sys.argv)>5 else "opengl"
region = json.loads((data / "extraction_manifest.json").read_bytes())["region"]
root = Path(tempfile.mkdtemp(prefix="Animation73-"+renderer+"-", dir=scratch))
fixture = runpy.run_path(str(Path(__file__).with_name("Test-Animation.py")))["fixture"]
frames = (63, 81, 118, 142)
print(root, flush=True)

guest = r'''
#include <sly/animation.h>
#include <sly/scene.h>
#define STR_(n) #n
#define STR(n) STR_(n)
#define VERIFY(x) do { if (!(x)) { sly::log(SLY_LOG_ERROR,"Animation failure " STR(__LINE__)); __builtin_trap(); } } while (0)
namespace a = sly::animation;
static sly_handle_t camera, model, entity, binding, joint, rise, instance, stopped, despawned;
static unsigned frame;
static void done(sly_handle_t ticket) {
    int status=77;
    VERIFY(sly::command::getResult(ticket,status)==SLY_OK && status==SLY_OK);
}
static bool near(float actual,float expected) {
    return __builtin_fabsf(actual-expected)<.01f;
}
int sly_mod_init() { return SLY_OK; }
void sly_mod_shutdown() {}
void sly_mod_update(float) {
    ++frame;
    a::Pose pose{};
    sly_handle_t unused=73;
    switch(frame) {
    case 52:
        VERIFY(sly::camera::acquire(camera)==SLY_OK);
        VERIFY(sly::camera::setView(camera,{{0,50,430},{1,0,0},{0,0,1},56})==SLY_OK);
        VERIFY(sly::assets::resolve("lift",sly::assets::Model,model)==SLY_OK);
        VERIFY(sly::assets::request(model,binding)==SLY_OK);
        break;
    case 53: {
        done(binding);
        a::Page page{};
        VERIFY(a::listClips(model,0,page)==SLY_OK && page.count==10 && page.next==10);
        rise=page.clips[0].handle;
        VERIFY(a::listClips(model,page.next,page)==SLY_OK && page.count==1 && !page.next);
        VERIFY(sly::entity::spawn(model,{{500,0,300},{}},entity)==SLY_OK);
        break;
    }
    case 54:
        done(entity);
        VERIFY(a::bindRig(entity,model,binding)==SLY_OK);
        break;
    case 55:
        done(binding);
        VERIFY(a::getJoint(binding,"tip",joint)==SLY_OK);
        VERIFY(a::getPose(joint,pose)==SLY_OK && near(pose.world[14],400));
        VERIFY(a::play(entity,rise,-1,unused)==SLY_E_INVALID_ARGUMENT && unused==73);
        break;
    case 66:
        if (animate) VERIFY(a::play(entity,rise,.1f,instance)==SLY_OK);
        break;
    case 67:
        if (animate) done(instance);
        break;
    case 80:
        VERIFY(a::getPose(joint,pose)==SLY_OK);
        if (animate) {
            VERIFY(pose.instance==instance && pose.clip==rise && pose.seconds>0);
            VERIFY(near(pose.world[14],400+200*pose.seconds*pose.blend));
            VERIFY(a::setState(entity,"rotate",unused)==SLY_E_CONFLICT);
        } else VERIFY(near(pose.world[14],400));
        break;
    case 88:
        if (animate) VERIFY(a::setState(entity,"drop",instance)==SLY_OK);
        break;
    case 89:
        if (animate) done(instance);
        break;
    case 96:
        if (animate) {
            VERIFY(a::getPose(joint,pose)==SLY_OK && pose.instance==instance && pose.clip!=rise);
            VERIFY(a::stop(instance,.1f,stopped)==SLY_OK);
        }
        break;
    case 97:
        if (animate) {
            done(stopped);
            VERIFY(a::stop(instance,0,unused)==SLY_E_STALE_HANDLE);
        }
        break;
    case 120:
        VERIFY(a::getPose(joint,pose)==SLY_OK && !pose.instance && near(pose.world[14],400));
        VERIFY(sly::assets::release(model)==SLY_OK);
        VERIFY(a::getPose(joint,pose)==SLY_E_STALE_HANDLE);
        VERIFY(sly::entity::despawn(entity,despawned)==SLY_OK);
        break;
    case 121:
        done(despawned);
        VERIFY(a::getJoint(binding,"tip",unused)==SLY_E_STALE_HANDLE);
        VERIFY(sly::log(SLY_LOG_INFO,"Animation73 passed")==SLY_OK);
        break;
    case 144:
        VERIFY(sly::camera::release(camera)==SLY_OK);
        break;
    }
}
'''


def replay(animate):
    folder = root / ("animated" if animate else "rest")
    mods = folder / "Mods"
    mods.mkdir(parents=True)
    env = {k:v for k,v in os.environ.items() if not k.upper().startswith(("SLY2","SLY3"))}
    env.update(TEMP=str(folder), TMP=str(folder), SDL_AUDIODRIVER="dummy", SLY2N_SHOTAT=",".join(map(str,frames)))

    def run(label, *cmd):
        p = subprocess.run(cmd, cwd=folder, env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                           timeout=180, creationflags=getattr(subprocess,"CREATE_NO_WINDOW",0))
        (folder / (label+".log")).write_bytes(p.stdout)
        text = p.stdout.decode("utf-8",errors="replace")
        if p.returncode:
            raise RuntimeError((label,p.returncode,folder,text[-1000:]))
        return text

    proj = folder / "project/lift.slyn"
    run("new",cli,"new",proj,"--region",region)
    manifest = proj.parent / "manifest.json"
    doc = json.loads(manifest.read_bytes())
    doc["permissions"] = ["runtime.basic","hud.write","player.read","entity.read","camera.write","assets.read",
                          "assets.write","entity.write","mesh.write","animation.read","animation.write"]
    doc["assets"] = {"lift":"glb"}
    manifest.write_text(json.dumps(doc),encoding="utf-8")
    (proj.parent / "src/main.cpp").write_text(f"constexpr bool animate={int(animate)};\n"+guest,encoding="utf-8")
    path = proj.parent / "files/assets/mod/lift.glb"
    path.parent.mkdir(parents=True,exist_ok=True)
    path.write_bytes(fixture())
    run("build",cli,"build",proj)
    archive, = (proj.parent / "dist").glob("*.sly3mod")
    info = json.loads(run("inspect",cli,"library","inspect",archive))
    assert doc["permissions"] == info["Permissions"]
    run("install",cli,"package.install",mods,archive,info["Digest"])
    run("enable",cli,"package.enable",mods,info["Id"],info["Digest"])
    print("PASS isolated package",folder.name,flush=True)
    if not game:
        return
    log = run("game",game,"--data-dir",data,"--user-dir",folder,"--mods",mods,"--headless","--fixed-dt",
              "--renderer",renderer,"--size","1280x720","--mod-test-world","--no-mod-packages",
              "--guest-library",mods,"--guest-required",info["Id"],"--frames","148")
    assert "quarantined" not in log and "Animation failure" not in log, folder
    for marker in ("sly-runtime: active "+info["Id"],"Animation73 passed","sly-runtime: released "+info["Id"]):
        assert marker in log,(folder,marker)
    import numpy as np
    from PIL import Image
    captures = {}
    for frame in frames:
        shot, = folder.glob(f"frame_*{frame:06}_t*.png")
        with Image.open(shot) as im:
            assert im.size==(1280,720)
            captures[frame]=np.asarray(im.convert("RGB"),dtype=np.int16)
    return captures


rest, moving = replay(False), replay(True)
if game:
    import numpy as np
    changed = {f:int(np.count_nonzero(np.any(np.abs(moving[f]-rest[f])>4,axis=2))) for f in frames}
    print(changed,flush=True)
    (root/"difference.json").write_text(json.dumps(changed,indent=2))
    assert 500 < changed[81] < 1280*720//4
    assert all(changed[f]==0 for f in (63,118,142))
    print("PASS runtime animation, visible skinning, fade and removal",region,renderer)
