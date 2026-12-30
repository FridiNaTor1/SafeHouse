"""Verify live code replacement against actual camera output in a single Test World."""
from pathlib import Path
import hashlib
import itertools
import json
import os
import re
import shutil
import subprocess as sp
import sys
import tempfile
import time

runtime, cli, data, out = (Path(s).resolve(strict=True) for s in sys.argv[1:5])
region = sys.argv[5]
root = Path(tempfile.mkdtemp(prefix="live-", dir=out))
print(root, flush=True)
env = {k:v for k,v in os.environ.items() if not k.startswith(("SLY2", "SLY3"))}
env.update(TEMP=str(root), TMP=str(root), SDL_AUDIODRIVER="dummy", SLY3_DRAWMATPRINT="24", SLY2N_RENDERALL="1")
game_hash = hashlib.sha256(runtime.read_bytes()).hexdigest()
def run(*args, expected=0):
    p = sp.run([cli,*args], cwd=root, env=env, capture_output=True, timeout=40)
    assert p.returncode == expected, (args, p.returncode, p.stderr[-500:], p.stdout[-500:])
    return p.stdout

project = root/"source"/"lens.slyn"
run("sample", "camera", project)
manifest = project.parent/"manifest.json"
doc = json.loads(manifest.read_bytes())
assert "camera.write" in doc["permissions"]
code = """#include <sly/sdk.h>
static sly_handle_t lease;
static int adjust() {
    if (!lease && sly::camera::acquire(lease)) return -1;
    return sly::camera::setFov(lease, ANGLE);
}
int sly_mod_init() {
    if (FAIL && !adjust()) return -1;
    return SLY_OK;
}
void sly_mod_update(float) { adjust(); }
void sly_mod_shutdown() { }
"""
def build(label, angle, fail=False, version="1.0.0"):
    manifest.write_text(json.dumps(dict(doc,version=version)), encoding="utf-8")
    (project.parent/"src/main.cpp").write_text(code.replace("ANGLE",str(angle)).replace("FAIL",str(int(fail))),encoding="utf-8")
    run("build",project)
    archive, = (project.parent/"dist").glob("*.sly3mod")
    dest = root/(label+".sly3mod")
    shutil.copyfile(archive,dest)
    info = json.loads(run("library","inspect",dest))
    return dest, info["Digest"]

a = build("initial",56)
b = build("wide",88)
bad = build("failed-init",102,True)
changed = build("new-contract",94,False,"1.0.1")
assert len({a[1],b[1],bad[1],changed[1]}) == 4
stage = root/"trial"
library = root/"library"
library.mkdir()
run("library","stage-test",library,*a,region,stage)
id_ = json.loads(run("library","inspect",a[0]))["Id"]
args = [runtime,"--data-dir",data,"--user-dir",root,"--mods",stage,"--no-mod-packages",
        "--mod-test-world","--headless","--fixed-dt","--renderer","opengl","--size","960x540",
        "--frames","1100","--dev-inspect","--dev-reload","--guest-library",stage,"--guest-required",id_]
log = root/"game.log"
with log.open("wb") as stream, sp.Popen(args,cwd=root,env=env,stdout=stream,stderr=sp.STDOUT) as game:
    pid = str(game.pid)
    replies = []
    try:
        until = time.monotonic()+60
        while time.monotonic()<until and game.poll() is None:
            if game.pid in json.loads(run("discover"))["pids"]:
                first = json.loads(run("inspect",pid))
                if first["frame"]>8:
                    break
            time.sleep(.075)
        else:
            raise RuntimeError("no live simulation")
        assert first["write"] and first["inWorld"]
        assert not run("reload",pid,stage,b[0],a[1],region,expected=1)
        for candidate, status in [(b,"applied"),(bad,"rejected"),(changed,"restartRequired"),
                                  (a,"applied"),(b,"applied"),(a,"applied")]:
            ok = status=="applied"
            reply = json.loads(run("reload",pid,stage,*candidate,region,expected=int(not ok)))
            assert reply["status"]==status and reply["digest"]==candidate[1] and reply["applied"]==ok,reply
            assert reply["frame"]>(replies[-1]["frame"] if replies else first["frame"])
            replies.append(reply)
            print(status, reply["frame"], flush=True)
            time.sleep(.12)
        last = json.loads(run("inspect",pid))
        assert first["worldSerial"]==last["worldSerial"] and last["frame"]>replies[-1]["frame"]
        assert not list((stage/".slyforge/reload").iterdir())
        assert game.wait(timeout=100)==0
    finally:
        if game.poll() is None:
            game.kill()
            game.wait()
raw = log.read_text(encoding="utf-8",errors="replace")
assert "quarantined" not in raw and raw.count(f"reload {id_} rejected") == 1
rows = [float(x) for x in re.findall(r"drawcam \d+: .*? fovy (\S+)",raw)]
assert len(rows)==1100,len(rows)
groups = [(v,len(list(g))) for v,g in itertools.groupby(rows[5:])]
assert [v for v,n in groups]==[56,88,56,88,56] and min(n for v,n in groups)>=2,groups
for reply in replies[1:3]:
    assert rows[reply["frame"]+1]==88
assert hashlib.sha256(runtime.read_bytes()).hexdigest()==game_hash
assert json.loads((stage/".slyforge/grants"/(id_+".json")).read_bytes())["digest"]==a[1]
(root/"evidence.json").write_text(json.dumps(dict(region=region,pid=pid,game=game_hash,first=first,last=last,
    changes=replies,rendered=groups),indent=2),encoding="utf-8")
print("PASS",region,groups,"unchanged runtime, profile grant, process and world",flush=True)
