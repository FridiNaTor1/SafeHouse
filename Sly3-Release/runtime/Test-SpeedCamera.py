"""Build the SDK sample once, then compare actual player and camera traces in both editions."""
from pathlib import Path
import json
import os
import re
import subprocess as sp
import sys
import tempfile

runtime, cli, installations, out = (Path(s).resolve(strict=True) for s in sys.argv[1:5])
root = Path(tempfile.mkdtemp(prefix="speed-",dir=out))
print(root,flush=True)
env = {k:v for k,v in os.environ.items() if not k.startswith(("SLY2","SLY3"))}
env.update(TEMP=str(root),TMP=str(root),SDL_AUDIODRIVER="dummy",SLY3_DRAWMATPRINT="24",SLY2N_RENDERALL="1")

def run(name,*cmd):
    log = root/(name+".log")
    with log.open("wb") as stream:
        sp.run(cmd,check=True,timeout=140,cwd=root,env=env,stdout=stream,stderr=sp.STDOUT)
    return log.read_text(encoding="utf-8",errors="replace")

file = root/"SpeedCamera"/"SpeedCamera.slyn"
run("create",cli,"sample","camera",file)
run("build",cli,"build",file)
archive, = (file.parent/"dist").glob("*.sly3mod")
info = json.loads(run("inspect",cli,"library","inspect",archive))
assert set(info["Regions"])=={"Europe","USA"} and info["CameraRead"] and info["CameraWrite"]
for suffix in ("pal","usa"):
    mods = root/suffix/"Mods"
    mods.mkdir(parents=True)
    run(suffix+"-install",cli,"library","install",mods,archive,info["Digest"])
    run(suffix+"-enable",cli,"library","enable",mods,info["Id"],info["Digest"])
    def replay(name,*extra):
        log = run(suffix+"-"+name,runtime,"--data-dir",installations/("sly3-"+suffix),"--mods",mods,
            "--user-dir",mods.parent,"--no-mod-packages","--mod-test-world","--headless","--fixed-dt",
            "--renderer","opengl","--size","960x540","--press","LX=255@40+60","--frames","230",
            "--screenshot",root/(suffix+"-"+name+".png"),*extra)
        assert ("sly-runtime: active "+info["Id"]+" " in log)==bool(extra)
        assert "quarantined" not in log and "guest rejected" not in log
        views = [s.split(" fovy ") for s in log.splitlines() if s.startswith("drawcam ")]
        poses = [s for s in log.splitlines() if s.startswith("drawmat ")]
        assert len(poses)==len(views)==230
        return poses, [v[0] for v in views], [float(v[1]) for v in views]
    p,c,f = replay("base")
    player,view,fov = replay("sample","--guest-library",mods,"--guest-required",info["Id"])
    assert p==player and c==view, "sample must leave movement and camera tracking intact"
    delta = [round(new-old,2) for new,old in zip(fov,f)]
    assert max(delta[:35])==0 and 5<max(delta)<=15.01 and not any(delta[-10:]),delta
    print("PASS",suffix,"peak extra degrees",max(delta),"restored, identical movement and tracking",info["Digest"],flush=True)
