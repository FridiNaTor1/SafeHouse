"""Rebuild private copies of both behavior.2 examples. Keep game and registration alive."""
import json
import os
import re
from pathlib import Path
import shutil
import subprocess as sp
import sys
import tempfile
import time
import zipfile

runtime, cli, data, out, projects = (Path(s).resolve(strict=True) for s in sys.argv[1:6])
region = sys.argv[6]
env = {k:v for k,v in os.environ.items() if not k.startswith(("SLY2","SLY3"))}
env.update(SDL_AUDIODRIVER="dummy")

for name, original, edit, old_action, new_action in [
    ("jetpack","motion.followSeconds = .12f","motion.followSeconds = .24f","EquipL1","EquipL2"),
    ("coupe","motion.openSeconds = .85f","motion.openSeconds = .65f","out.action = AddToMenu;","out.action = 0;")
]:
    work = Path(tempfile.mkdtemp(prefix=name+"-",dir=out))
    print(work,flush=True)
    env.update(TEMP=str(work),TMP=str(work))
    project = work/"source"/(name+".slyn")
    shutil.copytree(projects/name,project.parent,ignore=shutil.ignore_patterns("build","dist"))
    source = project.parent/"src/main.cpp"
    text = source.read_text(encoding="utf-8")
    assert original in text and old_action in text
    def invoke(*args, expected=0):
        p = sp.run([cli,*args],cwd=work,env=env,capture_output=True,timeout=60)
        assert p.returncode==expected,(p.stderr[-500:],p.stdout[-500:])
        return p.stdout
    def build(label, body):
        source.write_text(body,encoding="utf-8")
        invoke("build",project)
        archive, = (project.parent/"dist").glob("*.sly3mod")
        dest = work/(label+".sly3mod")
        shutil.copyfile(archive,dest)
        info = json.loads(invoke("library","inspect",dest))
        return dest,info["Digest"]
    live = build("initial", text)
    different = build("registration",text.replace(old_action,new_action))
    updated = build("motion",text.replace(original,edit))
    assert len({live[1],different[1],updated[1]})==3
    with zipfile.ZipFile(live[0]) as a, zipfile.ZipFile(updated[0]) as b:
        assert [p for p in a.namelist() if a.read(p)!=b.read(p)]==["binaries/main.wasm"]
    identity = json.loads(invoke("library","inspect",live[0]))["Id"]
    library = work/"library"
    library.mkdir()
    stage = work/"trial"
    invoke("library","stage-test",library,*live,region,stage)
    args = [runtime,"--data-dir",data,"--user-dir",work,"--mods",stage,"--no-mod-packages",
            "--mod-test-world","--headless","--fixed-dt","--renderer","opengl","--size","960x540",
            "--frames","3000","--press",("L1@470+45,L1@1550+45" if name=="jetpack" else
            "L3@460+3,R3@460+3,CROSS@470+2,LX=255@515+39,LY=201@515+24,TRIANGLE@571+2,CROSS@810+120"),"--dev-inspect","--dev-reload","--guest-library",stage,"--guest-required",identity,
            "--screenshot",work/"end.png"]
    log = work/"game.log"
    with log.open("wb") as stream, sp.Popen(args,cwd=work,env=env,stdout=stream,stderr=sp.STDOUT) as game:
        try:
            until = time.monotonic()+80
            pid = str(game.pid)
            while game.poll() is None and time.monotonic()<until:
                if game.pid in json.loads(invoke("discover"))["pids"]:
                    state = json.loads(invoke("inspect",pid))
                    if state["frame"]>5:
                        break
                time.sleep(.08)
            else:
                raise RuntimeError("no live simulation")
            replies = []
            for candidate, status in [(updated,"applied"),(different,"restartRequired"),(live,"applied")]:
                reply = json.loads(invoke("reload",pid,stage,*candidate,region,expected=int(status!="applied")))
                assert reply["status"]==status and reply["digest"]==candidate[1],reply
                replies.append(reply)
                time.sleep(.08)
            # Exercise the monitor against genuine vehicle and ability registrations.
            page = json.loads(invoke("events",pid))
            (work/"monitor.json").write_text(json.dumps(page,indent=2),encoding="utf-8")
            assert not page["more"] and not page["dropped"],page
            assert [(e["kind"],e["modId"]) for e in page["events"][:2]] == [
                ("world.loaded",""), ("mod.started",identity)
            ], page
            assert [(e["kind"],e["modId"],e["frame"]) for e in page["events"][2:]] == [
                ("reload."+r["status"],identity,r["frame"]) for r in replies
            ], (page,replies)
            assert game.wait(timeout=100)==0
        finally:
            if game.poll() is None:
                game.kill()
                game.wait()
    raw = log.read_text(encoding="utf-8",errors="replace")
    assert raw.count(f"reload {identity} applied")==2 and "quarantined" not in raw
    assert raw.count(f"reload {identity} rejected")==1 and "shutdown failed" not in raw
    kind = "ability" if name=="jetpack" else "vehicle"
    count = re.search(rf"sly-runtime: {kind}: (\d+) behavior frame responses",raw)
    assert count and int(count[1])>0 and f"released {identity}" in raw
    if name=="coupe":
        assert "vehicle spawn: entered" in raw and "vehicle spawn: canal-coupe despawned" in raw
    (work/"responses.json").write_text(json.dumps(replies,indent=2),encoding="utf-8")
    print("PASS",name,region,[(r["status"],r["frame"]) for r in replies],flush=True)
