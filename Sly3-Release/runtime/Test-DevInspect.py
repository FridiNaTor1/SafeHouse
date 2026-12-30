"""Live inspection and opt-in camera previews in an isolated Windows Test World."""
import json
import os
from pathlib import Path
import struct
import subprocess as sp
import sys
import tempfile
import time

runtime, cli, data, out = map(Path, sys.argv[1:5])
warp = sys.argv[5:]==["--world"]
edit = sys.argv[5:]==["--camera"]
fault = sys.argv[5:]==["--fault"]
history_test = sys.argv[5:]==["--events"]
reload_test = sys.argv[5:]==["--reload"] or history_test
assert not sys.argv[5:] or warp or edit or reload_test or fault
root = Path(tempfile.mkdtemp(prefix="inspect-", dir=out))
print(root, flush=True)
env = {k:v for k,v in os.environ.items() if not k.startswith(("SLY2","SLY3"))}
env.update(TEMP=str(root), TMP=str(root), SDL_AUDIODRIVER="dummy")
sessions = Path(os.environ["LOCALAPPDATA"])/"SlyForge"/"Sessions"
secret = ""
def query(*args, expected=0):
    result = sp.run([cli,*args], cwd=root, env=env, capture_output=True, timeout=10)
    assert result.returncode == expected, (args, result.returncode)
    if secret:
        assert secret.encode() not in result.stdout + result.stderr
    if not expected:
        return json.loads(result.stdout)

def check(label):
    print("PASS", label, flush=True)
    with (root/"checks.txt").open("a") as log:
        print("PASS", label, file=log)

def connect(name):
    for _ in range(50):
        try:
            return open(r"\\.\pipe" + "\\" + name, "r+b", buffering=0)
        except OSError:
            time.sleep(.025)
    raise RuntimeError("pipe unavailable")

def rpc(pipe, msg):
    blob = json.dumps(msg).encode() if isinstance(msg,dict) else msg
    header = struct.pack("<I", len(blob))
    pipe.write(header[:2])
    pipe.write(header[2:] + blob)
    size, = struct.unpack("<I",pipe.read(4))
    assert 0 < size <= 65536
    reply = pipe.read(size)
    assert secret.encode() not in reply
    return json.loads(reply)

def world_checks(pipe_name, serial, folder):
    import math
    def ask(pipe, method, **params):
        return rpc(pipe, dict(jsonrpc="2.0",id=8,method=method,params=params))
    def login(pipe):
        assert ask(pipe,"session.hello",token=secret)["result"]["authenticated"]
    with connect(pipe_name) as pipe:
        login(pipe)
        current=ask(pipe,"world.getCurrent")["result"]
        assert current["record"]==4 and current["worldSerial"]==serial
        world=current["world"]
        assert len(world)==16 and current["count"]>=2 and not current["truncated"]
        actor=ask(pipe,"player.getState",world=world)["result"]
        camera=ask(pipe,"camera.getState",world=world)["result"]
        entity=actor["entity"]
        xf=ask(pipe,"entity.getTransform",entity=entity)["result"]["matrix"]
        assert camera["available"] and 0<camera["fovY"]<180
        assert abs(sum(v*v for v in camera["forward"])-1)<.01
        assert abs(sum(x*y for x,y in zip(camera["forward"],camera["up"])))<.01
        page=ask(pipe,"world.listEntities",world=world,cursor=0,count=1)["result"]
        owner=page["entities"][0]
        assert owner["entity"]==entity and owner["controlled"] and owner["oid"]==24
        assert page["next"]==1 and owner["position"]==xf[12:15]
        tail=ask(pipe,"world.listEntities",world=world,cursor=1,count=256)["result"]
        assert tail["next"] is None and len(tail["entities"])+1==current["count"]
        time.sleep(.16)
        assert actor==ask(pipe,"player.getState",world=world)["result"]
        assert ask(pipe,"engine.getState")["result"]["frame"]>current["frame"]
        assert world!=ask(pipe,"world.getCurrent")["result"]["world"]
        assert ask(pipe,"entity.getTransform",entity=entity)["error"]["code"]==-32004
    check("pinned player, pose, view, two pages, refresh expiry")
    samples=[]
    limit=time.monotonic()+40
    changed=False
    while time.monotonic()<limit:
        with connect(pipe_name) as pipe:
            login(pipe)
            old=ask(pipe,"player.getState",world=world)
            assert old["error"]["code"]==-32004
            msg=ask(pipe,"world.getCurrent")
            if "result" not in msg:
                assert msg["error"]["code"]==-32005
                time.sleep(.12)
                continue
            current=msg["result"]
            if current["worldSerial"]!=serial:
                assert current["record"]==3 and changed
                break
            world=current["world"]
            state=ask(pipe,"player.getState",world=world)
            if "error" in state:
                assert state["error"]["code"]==-32004
                changed=True
                continue
            state=state["result"]
            samples.append(dict(frame=current["frame"],position=state["position"],velocity=state["velocity"]))
            time.sleep(.14)
            after=ask(pipe,"player.getState",world=world)
            if "error" in after:
                assert after["error"]["code"]==-32004
                changed=True
            else:
                assert after["result"]==state
    else:
        raise AssertionError("world did not change")
    (folder/"movement.json").write_text(json.dumps(samples,indent=2),encoding="utf-8")
    assert len(samples)>2 and max(math.dist(actor["position"],s["position"]) for s in samples)>50
    assert max(math.hypot(*s["velocity"]) for s in samples)>10
    check("movement, no handle reuse across reconnect, stale during world transition, new world 3")

def stage_reload(folder, mods):
    import shutil
    project = folder/"source"/"lens.slyn"
    sp.run([cli,"sample","camera",project],cwd=folder,env=env,check=True,timeout=40)
    if fault:
        (project.parent/"src/main.cpp").write_text("""#include <sly/sdk.h>
int sly_mod_init() { return SLY_OK; }
void sly_mod_update(float) { __builtin_trap(); }
void sly_mod_shutdown() {}
""",encoding="utf-8")
    sp.run([cli,"build",project],cwd=folder,env=env,check=True,timeout=60)
    package, = (project.parent/"dist").glob("*.sly3mod")
    info = query("library","inspect",package)
    library = folder/"originals"
    library.mkdir()
    target = folder/"trial"
    region = "USA" if data.name.lower().endswith("usa") else "Europe"
    sp.run([cli,"library","stage-test",library,package,info["Digest"],region,target],
           cwd=folder,env=env,check=True,timeout=30)
    for part in ("Packages",".slyforge"):
        shutil.copytree(target/part,mods/part)
    if fault: return info
    for tag in "abcd":
        path = mods/".slyforge"/"reload"/(tag*32)
        shutil.copytree(target,path)
        if tag=="a":
            (path/".slyforge"/"grants"/(info["Id"]+".json")).unlink()
        if tag=="b":
            (path/"Packages"/info["Id"]/"binaries"/"main.wasm").write_bytes(b"not wasm")
    return info

def reload_checks(pipe_name, info):
    with connect(pipe_name) as pipe:
        def ask(method, **params):
            return rpc(pipe, dict(jsonrpc="2.0",id=11,method=method,params=params))
        assert ask("session.hello",token=secret)["result"]["authenticated"]
        assert ask("runtime.getVersion")["result"]["protocol"]==4
        assert ask("camera.preview",world="1",fovY=60)["error"]["code"]==-32007
        for tag in "abcd":
            world = ask("world.getCurrent")["result"]["world"]
            request = dict(world=world,modId=info["Id"],stage=tag*32,digest=info["Digest"])
            if tag=="c":
                request["digest"]="0"*64
            reply = ask("package.reload",**request)["result"]
            expected = tag=="d"
            assert reply["status"]==("applied" if expected else "rejected") and reply["applied"]==expected
            assert reply["digest"]==request["digest"] and reply["frame"]>0
            assert ask("package.reload",**request)["error"]["code"]==-32004
    check("missing grant, malformed module and wrong digest rejected, fresh approved stage recovered")

def history_checks(pipe_name, pid, info, folder):
    first_page = query("events",str(pid))
    assert [row["kind"] for row in first_page["events"]]==[
        "world.loaded","mod.started","reload.rejected","reload.rejected","reload.rejected","reload.applied"
    ],first_page
    stream = first_page["stream"]
    assert first_page["next"]==6 and not first_page["more"] and not first_page["dropped"]
    assert all(row["modId"]==info["Id"] for row in first_page["events"][1:])
    query("events",str(pid),"ffffffffffffffff" if stream!="ffffffffffffffff" else "0000000000000001","6",expected=1)
    assert not query("events",str(pid),stream,"6")["events"]
    approvals=[]
    for group in range(7):
        with connect(pipe_name) as pipe:
            def ask(method, **params):
                return rpc(pipe, dict(jsonrpc="2.0",id=12,method=method,params=params))
            assert ask("session.hello",token=secret)["result"]["authenticated"]
            assert ask("events.subscribe",topic="lifecycle")["error"]["code"]==-32007
            for _ in range(10):
                world = ask("world.getCurrent")["result"]["world"]
                reply = ask("package.reload",world=world,modId=info["Id"],stage="d"*32,digest=info["Digest"])["result"]
                assert reply["applied"]
                approvals.append(reply["frame"])
    pages=[]
    cursor=6
    for _ in range(4):
        page=query("events",str(pid),stream,str(cursor))
        assert page["stream"]==stream and page["dropped"]==(0 if pages else 6)
        assert page["more"]==(len(pages)<3)
        pages.append(page)
        cursor=page["next"]
    all_rows=[row for page in pages for row in page["events"]]
    assert [row["sequence"] for row in all_rows]==list(range(13,77))
    assert [row["frame"] for row in all_rows]==approvals[-64:]
    assert all(row["kind"]=="reload.applied" for row in all_rows)
    assert not query("events",str(pid),stream,str(cursor))["events"]
    (folder/"monitor.json").write_text(json.dumps([first_page,*pages],indent=2),encoding="utf-8")
    check("70 real WAMR swaps, six dropped, 64 retained in four pages, reconnected end cursor and wrong stream refusal")

def camera_checks(pipe_name, pid):
    def ask(pipe, method, **params):
        return rpc(pipe, dict(jsonrpc="2.0",id=9,method=method,params=params))
    def login(pipe):
        assert ask(pipe,"session.hello",token=secret)["result"]["authenticated"]
        return ask(pipe,"world.getCurrent")["result"]["world"]
    def read(pipe,world):
        return ask(pipe,"camera.getState",world=world)["result"]["fovY"]
    with connect(pipe_name) as pipe:
        world=login(pipe)
        native=read(pipe,world)
        assert abs(native-76)>1
        assert ask(pipe,"camera.preview",world=world,fovY=111)["error"]["code"]==-32602
        assert ask(pipe,"camera.preview",world=world,fovY=76)["result"]=={"active":True,"fovY":76}
        time.sleep(.15)
        assert read(pipe,world)==native
        world=ask(pipe,"world.getCurrent")["result"]["world"]
        assert read(pipe,world)==76
        assert ask(pipe,"camera.reset",world=world)["result"]=={"active":False,"fovY":None}
        time.sleep(.15)
        world=ask(pipe,"world.getCurrent")["result"]["world"]
        assert abs(read(pipe,world)-native)<.1
        assert ask(pipe,"camera.preview",world=world,fovY=88)["result"]["active"]
        time.sleep(.15)
        world=ask(pipe,"world.getCurrent")["result"]["world"]
        assert read(pipe,world)==88
    time.sleep(.15)
    with connect(pipe_name) as pipe:
        world=login(pipe)
        assert abs(read(pipe,world)-native)<.1
    check("FOV preview, immutable pinned read, actual change, explicit reset and disconnect rollback")
    assert query("camera-preview", str(pid), "83", "1")["reset"]
    check("CLI timed reset")

for mode, frames in [("default",80), ("inspect",3000 if warp else 2200)]:
    folder = root/mode
    mods = folder/"profile"/"Mods"
    mods.mkdir(parents=True)
    args = [runtime, "--data-dir",data,"--user-dir",mods.parent,"--mods",mods,"--no-mod-packages",
            "--mod-test-world","--headless","--fixed-dt","--renderer","opengl","--size","960x540",
            "--frames",str(frames)]
    if mode == "inspect":
        args += ["--dev-inspect"]
        if edit:
            args += ["--dev-edit", "--screenshot",folder/"end.png"]
            env.update(SLY3_DRAWMATPRINT="24", SLY2N_RENDERALL="1")
            args[args.index("--frames")+1]="600"
        if fault:
            info=stage_reload(folder,mods)
            args += ["--guest-library",mods,"--guest-required",info["Id"],"--press","START@76+3,CROSS@145+2"]
        if history_test:
            args[args.index("--frames")+1]="5400"
        if reload_test:
            info=stage_reload(folder,mods)
            args += ["--dev-reload","--guest-library",mods,"--guest-required",info["Id"]]
        if warp:
            route = folder/"drive.txt"
            path="move 600 0 80 350 -500 500 run\nmove -600 0 80 350 -500 500 run\n"
            route.write_text("after-warp 0\nwait 50\n"+path*9+"warpworld 3\nwait 1500\n",encoding="ascii")
            env["SLY2N_ROUTE"]=str(route)
    log = folder/"game.log"
    with log.open("wb") as stream, sp.Popen(args, cwd=folder, env=env, stdout=stream, stderr=sp.STDOUT) as game:
        entry = sessions/f"{game.pid}.json"
        try:
            deadline = time.monotonic() + 60
            while game.poll() is None and not entry.exists() and time.monotonic() < deadline:
                time.sleep(.03)
            if mode == "default":
                assert game.poll() == 0 and not entry.exists()
                check("default off")
                continue
            assert game.poll() is None and entry.exists()
            # Python's plain open() does not share DELETE on Windows.
            import ctypes as c
            win = c.WinDLL("kernel32", use_last_error=True)
            win.CreateFileW.restype = c.c_void_p
            h = c.c_void_p(win.CreateFileW(str(entry), 0x80000000, 7, None, 3, 0, None))
            try:
                buf = c.create_string_buffer(1024)
                n = c.c_ulong()
                assert win.ReadFile(h,buf,len(buf),c.byref(n),None)
                record = json.loads(buf.raw[:n.value])
            finally:
                win.CloseHandle(h)
            secret = record["token"]
            assert game.pid in query("discover")["pids"]
            check("live discovery")
            first = query("inspect",str(game.pid))
            # Discovery is published before graphics initialization. Wait for a
            # simulation sample just as the editor does, without retrying writes.
            while not first["frame"] and time.monotonic() < deadline and game.poll() is None:
                time.sleep(.15)
                first = query("inspect",str(game.pid))
            assert first["read"] and first["write"]==(edit or reload_test) and first["inWorld"] and first["worldSerial"]
            check("authenticated CLI state")
            if fault:
                while query("inspect",str(game.pid))["frame"]<210 and time.monotonic()<deadline:
                    time.sleep(.15)
                history=query("events",str(game.pid))
                (folder/"fault.json").write_text(json.dumps(history,indent=2),encoding="utf-8")
                assert [e["kind"] for e in history["events"]]==[
                    "world.loaded","mod.started","mod.failed","world.paused","world.resumed"
                ],history
                assert history["events"][2]["modId"]==info["Id"]
                check("guest trap reported once, game continued through native pause and resume")
            if reload_test:
                reload_checks(record["pipe"], info)
                if history_test:
                    history_checks(record["pipe"], game.pid, info, folder)
            if edit:
                camera_checks(record["pipe"],game.pid)
            else:
                query("camera-preview",str(game.pid),"65","1",expected=1)
                check("read-only preview refused")
            with connect(record["pipe"]) as pipe:
                req = dict(jsonrpc="2.0",id=4,method="engine.getState")
                assert rpc(pipe,req)["error"]["code"] == -32001
                assert rpc(pipe,dict(req,method="session.hello",params={"token":"bad"}))["error"]["code"] == -32001
                assert rpc(pipe,b'{"id":2,"id":2}')["error"]["code"] == -32700
                assert rpc(pipe,dict(req,method="session.hello",params={"token":secret}))["result"]["authenticated"]
                assert rpc(pipe,dict(req,method="engine.setState"))["error"]["code"] == -32601
                assert rpc(pipe,req)["result"]["worldSerial"] == first["worldSerial"]
                for _ in range(26):
                    assert rpc(pipe,req)["result"]["worldSerial"] == first["worldSerial"]
            check("fragmentation, wrong token, duplicate, no mutation, final response")
            with connect(record["pipe"]) as pipe:
                pipe.write(struct.pack("<I",65537))
                try:
                    assert not pipe.read(1)
                except OSError:
                    pass
            time.sleep(.15)
            later = query("inspect",str(game.pid))
            assert later["frame"] > first["frame"]
            (folder/"states.json").write_text(json.dumps([first,later],indent=2),encoding="utf-8")
            check("oversized frame dropped, reconnect and advancing game")
            if warp:
                world_checks(record["pipe"],first["worldSerial"],folder)
                history=query("events",str(game.pid))
                (folder/"warp.json").write_text(json.dumps(history,indent=2),encoding="utf-8")
                transitions=[(x["kind"],x["record"]) for x in history["events"] if x["kind"] in ("world.loaded","world.unloaded")]
                assert transitions==[("world.loaded",4),("world.unloaded",4),("world.loaded",3)], transitions
                check("world unloaded and reloaded in order across reconnect")
            assert game.wait(timeout=100) == 0
            if fault:
                assert log.read_text(encoding="utf-8",errors="replace").count("quarantined guest:")==1
            if reload_test:
                raw=log.read_text(encoding="utf-8",errors="replace")
                assert raw.count("sly-runtime: reload ")==(71 if history_test else 1) and "quarantined" not in raw
            if edit:
                rows=[float(l.split()[-1]) for l in log.read_text(encoding="utf-8",errors="replace").splitlines() if l.startswith("drawcam ")]
                assert all(n in rows for n in (76,88,83)) and rows[-1]==rows[5], rows[-3:]
                check("three previews observed by renderer, final FOV restored")
            assert not entry.exists() and game.pid not in query("discover")["pids"]
            query("inspect",str(game.pid),expected=1)
            assert secret.encode() not in log.read_bytes()
            check("session removed, stale client refused, no token in output")
        finally:
            if game.poll() is None:
                game.kill()
                game.wait()
