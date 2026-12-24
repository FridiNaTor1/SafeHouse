"""Exercise the five camera imports in real SlyForge packages, then verify drawn camera traces."""
import json
import os
from pathlib import Path
import re
import subprocess as sp
import sys
import tempfile

runtime, cli, data, out = (Path(s).resolve(strict=True) for s in sys.argv[1:5])
root = Path(tempfile.mkdtemp(prefix="camera-", dir=out))
print(root, flush=True)
guest = r'''#include <sly/commands.h>
static int tick;
static sly_handle_t lease;
static sly::command::Ticket ticket;
int sly_mod_init() { return SLY_OK; }
void sly_mod_update(float) {
    using namespace sly::camera;
    View v{};
    if (state(v) != SLY_OK) return;
    if (++tick == 30) {
#if QUEUE
        if (acquire(Follow,lease) || !lease || setFov(lease,81.f)) __builtin_trap();
#else
        if (acquire(lease) || !lease || setFov(lease, 81.f)) __builtin_trap();
#endif
        if (state(v) || v.fovY != 81.f || setFov(lease, 130.f) != SLY_E_INVALID_ARGUMENT) __builtin_trap();
    }
    if (tick == 60) {
        v.position = {35,-500,160};
        v.forward = {0,2,0};
        v.up = {0,1,1};
        v.fovY = 62;
#if QUEUE
        int status=77;
        if (acquire(Free,lease) || setView(lease,v,ticket) ||
            sly::command::getResult(ticket,status)!=SLY_E_NOT_READY || status!=77) __builtin_trap();
    }
    if (tick == 61) {
        int status=77;
        if (sly::command::getResult(ticket,status) || status!=SLY_OK) __builtin_trap();
        v.forward=v.up;
        if (setView(lease,v,ticket)) __builtin_trap();
    }
    if (tick == 62) {
        int status=77;
        if (sly::command::getResult(ticket,status) || status!=SLY_E_INVALID_ARGUMENT) __builtin_trap();
#else
        if (setView(lease,v)) __builtin_trap();
        v.forward = v.up;
        if (setView(lease,v) != SLY_E_INVALID_ARGUMENT) __builtin_trap();
#endif
        if (state(v) || v.up.y != 0 || v.forward.y != 1 || v.fovY != 62) __builtin_trap();
    }
    if (tick == 90) {
#if FAULT
        __builtin_trap();
#else
        if (release(lease) || release(lease) != SLY_E_STALE_HANDLE) __builtin_trap();
        if (sly::hud::message("Camera restored")) __builtin_trap();
#endif
    }
}
void sly_mod_shutdown() { if (tick < 100) __builtin_trap(); }
'''

def run(label):
    folder = root / label
    mods = folder / "Mods"
    mods.mkdir(parents=True)
    env = {k:v for k,v in os.environ.items() if not k.startswith(("SLY2","SLY3"))}
    env.update(TEMP=str(folder), TMP=str(folder), SDL_AUDIODRIVER="dummy", SLY3_DRAWMATPRINT="24", SLY2N_RENDERALL="1")
    def invoke(name, *cmd):
        with (folder / (name+".log")).open("wb") as stream:
            sp.run(cmd, check=True, cwd=folder, env=env, stdout=stream, stderr=sp.STDOUT, timeout=100)
        return (folder / (name+".log")).read_text(encoding="utf-8",errors="replace")
    extra = []
    if label != "baseline":
        path = folder / "source" / "camera.slyn"
        region=json.loads((data/"extraction_manifest.json").read_bytes())["region"]
        invoke("new",cli,"new",path,"--region",region)
        manifest = path.parent / "manifest.json"
        doc = json.loads(manifest.read_bytes())
        doc["permissions"] += ["camera.read","camera.write"]
        manifest.write_text(json.dumps(doc,indent=2),encoding="utf-8")
        flags = f'#define FAULT {int(label=="trap")}\n#define QUEUE {int(label=="queued")}\n'
        (path.parent / "src/main.cpp").write_text(flags+guest,encoding="utf-8")
        invoke("build",cli,"build",path)
        package, = (path.parent/"dist").glob("*.sly3mod")
        info = json.loads(invoke("inspect",cli,"library","inspect",package))
        invoke("install",cli,"library","install",mods,package,info["Digest"])
        invoke("enable",cli,"library","enable",mods,info["Id"],info["Digest"])
        extra = ["--guest-library",mods,"--guest-required",info["Id"]]
    log = invoke("game",runtime,"--data-dir",data,"--user-dir",folder,"--mods",mods,"--no-mod-packages",
        "--mod-test-world","--headless","--fixed-dt","--renderer","opengl","--size","960x540",
        "--frames","125","--press","RX=255@45+62","--screenshot",folder/"end.png",*extra)
    assert ("quarantined" in log) == (label=="trap") and "shutdown failed" not in log, folder
    rows = [tuple(map(float,m)) for m in re.findall(r"drawcam \d+: (\S+) (\S+) (\S+) dir (\S+) (\S+) (\S+) fovy (\S+)",log)]
    assert len(rows)==125, (label, len(rows))
    return rows

base = run("baseline")
for case in ("release","trap","queued"):
    trace = run(case)
    assert trace[:25] == base[:25] and trace[95:] == base[95:],case
    assert all(t[:-1]==b[:-1] and t[-1]==81 and b[-1]!=81 for t,b in zip(trace[33:57],base[33:57]))
    assert all(t==(35,-500,160,0,1,0,62) for t in trace[63:87])
    print("PASS",case,"FOV only, fixed view, exact native restoration", flush=True)
