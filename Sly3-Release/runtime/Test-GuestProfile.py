"""Profile three actual SDK packages and check failure isolation in Test World.

Arguments: runtime CLI extracted-data sample-root evidence-root PAL|USA.
Uses trusted v1 package inputs and modifies only freshly created projects.
"""
from pathlib import Path
import hashlib
import json
import os
import subprocess as sp
import sys
import tempfile
import time

runtime, cli, data, samples, out = (Path(s).resolve(strict=True) for s in sys.argv[1:6])
region = sys.argv[6]
assert region in ("PAL", "USA")
root = Path(tempfile.mkdtemp(prefix=f"work-{region}-", dir=out))
print(root, flush=True)
env = {k:v for k,v in os.environ.items() if not k.startswith(("SLY2", "SLY3"))}
env.update(TEMP=str(root), TMP=str(root), SDL_AUDIODRIVER="dummy", SLY2N_RENDERALL="1")
game_hash = hashlib.sha256(runtime.read_bytes()).hexdigest()


def run(*args):
    p = sp.run([cli,*args], cwd=root, env=env, capture_output=True, timeout=90)
    assert p.returncode == 0, (args, p.returncode, p.stderr[-500:], p.stdout[-500:])
    return p.stdout


def build(project, mods):
    run("build", project)
    package, = (project.parent / "dist").glob("*.sly3mod")
    info = json.loads(run("library","inspect",package))
    run("library","install",mods,package,info["Digest"])
    run("library","enable",mods,info["Id"],info["Digest"])
    return info["Digest"]


def check(snapshot, pid, fault):
    assert snapshot["pid"] == pid and snapshot["worldSerial"] and snapshot["ticks"]
    assert snapshot["budgetNs"] == 2_000_000 and snapshot["updateInstructionLimit"] == 100_000
    assert snapshot["hostCallLimit"] == 128 and snapshot["serviceCallLimit"] == 8
    rows = {m["kind"]:m for m in snapshot["mods"]}
    assert len(snapshot["mods"]) == 3 and set(rows) == {"vehicle","ability","hud"}
    assert snapshot["elapsedNs"] == sum(m["elapsedNs"] for m in rows.values())
    assert snapshot["elapsedNs"] >= snapshot["peakNs"] >= max(m["peakNs"] for m in rows.values()) > 0
    for kind, m in rows.items():
        assert m["modId"] and m["callbacks"] and m["hostCalls"] and m["peakNs"]
        assert m["active"] == (kind not in fault), m
        assert m["reason"] == fault.get(kind,""), m
        assert (0 < m["memoryBytes"] <= 16*1024*1024) if m["active"] else m["memoryBytes"] == 0
    if not fault:
        assert rows["hud"]["serviceCalls"] == rows["hud"]["callbacks"]
        for kind in ("ability", "vehicle"):
            assert rows[kind]["hostCalls"] == rows[kind]["callbacks"] * 2
        assert rows["hud"]["hostCalls"] > rows["hud"]["serviceCalls"]
        assert rows["vehicle"]["callbacks"] > snapshot["ticks"]
    if fault.get("hud") == "hostCallLimit":
        assert rows["hud"]["hostCalls"] == 129 and rows["hud"]["callbacks"] == 1
    return rows


def play(name, fault):
    trial = root / name
    trial.mkdir()
    mods = trial / "Mods"
    mods.mkdir()
    packages = [build(p,mods) for p in (jet,car,hud)]
    args = [runtime,"--data-dir",data,"--user-dir",trial,"--mods",mods,"--no-mod-packages",
            "--mod-test-world","--headless","--fixed-dt","--renderer","opengl","--size","960x540",
            "--frames","650","--dev-inspect","--guest-library",mods,"--guest-required","dashboard",
            "--press","L1@66+70","--screenshot",trial/"proof.png"]
    log = trial/"game.log"
    with log.open("wb") as stream, sp.Popen(args,cwd=trial,env=env,stdout=stream,stderr=sp.STDOUT) as game:
        pid = str(game.pid)
        try:
            until = time.monotonic()+60
            while time.monotonic()<until and game.poll() is None:
                if game.pid in json.loads(run("discover"))["pids"]:
                    state = json.loads(run("inspect",pid))
                    if state["inWorld"] and state["frame"]>150:
                        break
                time.sleep(.2)
            else:
                raise RuntimeError(f"No live simulation in {trial}")
            first = json.loads(run("profile",pid))
            (trial/"first.json").write_text(json.dumps(first,indent=2))
            before = check(first,game.pid,fault)
            assert "runtime.getProfile" not in state["methods"]
            time.sleep(.15)
            last = json.loads(run("profile",pid))
            (trial/"last.json").write_text(json.dumps(last,indent=2))
            after = check(last,game.pid,fault)
            assert last["worldSerial"] == first["worldSerial"] and last["ticks"] > first["ticks"]
            assert last["elapsedNs"] > first["elapsedNs"]
            for kind in before:
                if kind in fault:
                    assert before[kind] == after[kind]
                else:
                    assert after[kind]["callbacks"] > before[kind]["callbacks"]
            assert game.wait(timeout=85) == 0
        finally:
            if game.poll() is None:
                game.kill()
                game.wait()
    text = log.read_text(encoding="utf-8", errors="replace")
    assert ("quarantined" in text) == bool(fault) and "650 frames:" in text
    assert hashlib.sha256(runtime.read_bytes()).hexdigest() == game_hash
    print(name, "PASS", last["ticks"], "ticks", last["peakNs"], "ns peak", flush=True)
    return packages


jet = root / "Pair/Jetpack/Jetpack.slyn"
hud = root / "Pair/Dashboard/Dashboard.slyn"
car = root / "Car/Car.slyn"
run("sample","dashboard",samples/"jetpack"/f"Survey Jetpack - {region}.sly3mod",root/"Pair")
run("sample","coupe",samples/"canal-coupe"/f"Canal Coupe - {region}.sly3mod",car)
normal = play("normal",{})
dashboard = hud.parent/"src/main.cpp"
ability = jet.parent/"src/main.cpp"
old = dashboard.read_bytes()
dashboard.write_text("""#include <sly/sdk.h>
int sly_mod_init() { return SLY_OK; }
void sly_mod_update(float) {
    int result = 0;
    sly::call("outback-survey-jetpack", 1, 0, result);
    unsigned v;
    for (unsigned i = 0; i != 128; ++i) sly_runtime_get_api_version(&v);
}
void sly_mod_shutdown() {}
""", encoding="utf-8")
play("too-many",{"hud":"hostCallLimit"})
dashboard.write_bytes(old)
old = ability.read_bytes()
marker = b"if (sly_mod_submit_frame(&out, sizeof out) != SLY_OK) return;"
assert old.count(marker) == 1
ability.write_bytes(old.replace(marker, b"if (in.header.phase == Reservoir) return; " + marker))
play("provider-failure", {"ability":"invalidResponse","hud":"dependencyStopped"})
ability.write_bytes(old)
assert play("recovery",{}) == normal
print("Tested unchanged engine", game_hash, flush=True)
