"""Test cooperative source stops in the isolated Windows Test World or dev_debug_host.exe."""
import ctypes as c
import hashlib
import json
import os
from pathlib import Path
import shutil
import struct
import subprocess as sp
import sys
import tempfile
import time

runtime, cli = (Path(s).resolve(strict=True) for s in sys.argv[1:3])
fixture = sys.argv[3] == "--fixture"
out = Path(sys.argv[4]).resolve(strict=True)
region = sys.argv[5] if len(sys.argv) > 5 else "Europe"
root = Path(tempfile.mkdtemp(prefix="debug-", dir=out))
print(root, flush=True)
env = {k:v for k,v in os.environ.items() if not k.startswith(("SLY2", "SLY3", "SLYFORGE_"))}
env.update(TEMP=str(root), TMP=str(root), SDL_AUDIODRIVER="dummy")
digest = hashlib.sha256(runtime.read_bytes()).digest()
token = ""

def run(*args, expected=0):
    p = sp.run([cli, *args], cwd=root, env=env, capture_output=True, timeout=60)
    if token:
        assert token.encode() not in p.stdout + p.stderr
    assert p.returncode == expected, (args, p.returncode, p.stderr[-500:], p.stdout[-500:])
    return p.stdout

def discovery(path):
    # The server deletes the private discovery record on close. Share DELETE.
    win = c.WinDLL("kernel32", use_last_error=True)
    win.CreateFileW.restype = c.c_void_p
    h = c.c_void_p(win.CreateFileW(str(path), 0x80000000, 7, None, 3, 0, None))
    try:
        buf, n = c.create_string_buffer(1024), c.c_ulong()
        assert win.ReadFile(h, buf, len(buf), c.byref(n), None)
        return json.loads(buf.raw[:n.value])
    finally:
        win.CloseHandle(h)

def connect(name):
    for _ in range(50):
        try:
            return open(r"\\.\pipe" + "\\" + name, "r+b", buffering=0)
        except OSError:
            time.sleep(.025)
    raise RuntimeError("Developer pipe unavailable")

def rpc(pipe, method, error=None, **args):
    blob = json.dumps(dict(jsonrpc="2.0", id=7, method=method, params=args)).encode()
    pipe.write(struct.pack("<I", len(blob)) + blob)
    size, = struct.unpack("<I", pipe.read(4))
    assert 0 < size <= 65536
    reply = pipe.read(size)
    expected_secret = args.get("token", token)
    if expected_secret:
        assert expected_secret.encode() not in reply
    body = json.loads(reply)
    if error is not None:
        assert body["error"]["code"] == error, (method, body)
    else:
        assert "result" in body, (method, body)
        return body["result"]

def values(result):
    return {item["name"]:item["value"] for item in result["variables"]}

def check_launch_grants(args):
    """Keep the exact same instrumented guest and vary only the launch grant."""
    for mode, flags in [("ordinary", []), ("read-only", ["--dev-inspect"]), ("invalid", ["--dev-debug"])]:
        profile = root/mode
        profile.mkdir()
        command = [x for x in args if x not in ("--dev-inspect", "--dev-debug")]
        command[command.index("--user-dir")+1] = profile
        command[command.index("--frames")+1] = "180"
        log = profile/"run.log"
        with log.open("wb") as stream, sp.Popen(command+flags, cwd=profile, env=env, stdout=stream, stderr=sp.STDOUT) as test:
            entry = Path(env["LOCALAPPDATA"])/"SlyForge"/"Sessions"/f"{test.pid}.json"
            deadline = time.monotonic() + 70
            checked = False
            try:
                while test.poll() is None and time.monotonic() < deadline:
                    if entry.exists():
                        assert mode == "read-only", f"Unexpected development port in {mode}"
                        if not checked:
                            info = discovery(entry)
                            with connect(info["pipe"]) as pipe:
                                rpc(pipe, "session.hello", -32007, token=info["token"], debug=True)
                                rpc(pipe, "session.hello", token=info["token"])
                                caps = rpc(pipe, "runtime.getCapabilities")
                                assert not caps["write"] and len(caps["methods"]) == 9
                                rpc(pipe, "debug.attach", -32007, instance=instance)
                                checked = True
                    time.sleep(.025)
                assert test.poll() is not None
            finally:
                if test.poll() is None:
                    test.kill()
                    test.wait()
        assert not entry.exists()
        output = log.read_bytes()
        if mode == "invalid":
            assert test.returncode != 0 and b"--dev-debug needs --dev-inspect" in output
        else:
            assert test.returncode == 0 and b"180 frames:" in output and b"quarantined" not in output
            assert checked == (mode == "read-only")
        print("PASS launch", mode, flush=True)

project = root/"source"/"debugsample.slyn"
run("new", project, "--region", region)
src = cli.parent/"GuestSDK"/"samples"/"debug-task"/"main.cpp"
shutil.copyfile(src, project.parent/"src"/"main.cpp")
child, increment, begin, end = [n for n, line in enumerate(src.read_text().splitlines(), 1)
                                if "SLY_DEBUG_POINT(" in line]
run("build", project)
archive, = (project.parent/"dist").glob("*.sly3mod")
info = json.loads(run("library", "inspect", archive))
instance = info["Id"]
if fixture:
    args = [runtime, project.parent/"build"/"main.wasm", instance]
else:
    data = Path(sys.argv[3]).resolve(strict=True)
    mods = root/"test"
    library = root/"library"
    library.mkdir()
    run("library", "stage-test", library, archive, info["Digest"], region, mods)
    args = [runtime, "--data-dir", data, "--user-dir", root, "--mods", mods, "--no-mod-packages",
            "--mod-test-world", "--headless", "--fixed-dt", "--renderer", "opengl", "--size", "960x540",
            "--frames", "1400", "--dev-inspect", "--dev-debug", "--guest-library", mods,
            "--guest-required", instance]
    check_launch_grants(args)
with (root/"run.log").open("wb") as stream, sp.Popen(args, cwd=root, env=env, stdout=stream, stderr=sp.STDOUT) as game:
    pid = str(game.pid)
    entry = Path(env["LOCALAPPDATA"])/"SlyForge"/"Sessions"/(pid + ".json")
    try:
        deadline = time.monotonic() + 70
        while game.poll() is None and not entry.exists() and time.monotonic() < deadline:
            time.sleep(.03)
        assert game.poll() is None and entry.exists(), "No live development session"
        record = discovery(entry)
        token = record["token"]
        assert record["pid"] == game.pid
        while game.poll() is None and time.monotonic() < deadline:
            with connect(record["pipe"]) as pipe:
                rpc(pipe, "session.hello", token=token)
                caps = rpc(pipe, "runtime.getCapabilities")
                assert not caps["write"] and len(caps["methods"]) == 9
                rpc(pipe, "debug.attach", -32007, instance=instance)
                rpc(pipe, "profile.capture", -32007, frames=1)
                rpc(pipe, "shader.validate", -32007)
                state = rpc(pipe, "engine.getState")
                if state["inWorld"] and state["frame"] >= 32:
                    break
            time.sleep(.1)
        else:
            raise RuntimeError("No active simulation")
        with connect(record["pipe"]) as pipe:
            rpc(pipe, "session.hello", token=token, debug=True)
            assert rpc(pipe, "runtime.getCapabilities")["write"]
            rpc(pipe, "debug.attach", -32007, instance="foreign")
            attached = rpc(pipe, "debug.attach", instance=instance)
            assert {s["line"] for s in attached["sites"]} == {child, increment, begin, end}
            sid = attached["session"]
            def debug(method, error=None, **params):
                return rpc(pipe, "debug."+method, error, session=sid, **params)
            debug("setBreakpoint", -32011, source="main.cpp", line=1)
            debug("setBreakpoint", -32602, source="../main.cpp", line=child)
            debug("step", -32008, mode="into")
            debug("inspect", -32602, frame=1)
            debug("inspect", -32008, frame=0)
            first = debug("pause")
            assert first["location"]["line"] == begin and first["reason"] == "pause"
            frozen = debug("inspect", frame=0)
            before = rpc(pipe, "engine.getState")
            time.sleep(.1)
            after = rpc(pipe, "engine.getState")
            assert after["frame"] > before["frame"] and frozen == debug("inspect", frame=0)
            assert values(frozen)["points"] == -3 and values(frozen)["stepSeconds"] > 0
            debug("step", -32008, mode="out")
            assert debug("step", mode="over")["location"]["line"] == end
            assert values(debug("inspect", frame=0)) == dict(ticks=values(frozen)["ticks"], points=-2, awarded=True)
            assert debug("step", mode="into")["location"]["line"] == begin
            assert debug("step", mode="into")["location"]["line"] == child
            assert debug("step", mode="out")["location"]["line"] == end
            debug("setBreakpoint", source="main.cpp", line=child)
            assert debug("resume")["status"] == "running"
            stop = debug("inspect", frame=0)
            assert stop["reason"] == "breakpoint" and stop["location"]["line"] == child
            assert values(stop) == dict(points=-3, awarded=False)
            (root/"cooperation.json").write_text(json.dumps(dict(before=before, after=after, frozen=frozen, stop=stop), indent=2))
            # Intentionally disconnect while paused. The next client must find a running guest.
        with connect(record["pipe"]) as pipe:
            rpc(pipe, "session.hello", token=token, debug=True)
            rpc(pipe, "debug.inspect", -32004, session=sid, frame=0)
            fresh = rpc(pipe, "debug.attach", instance=instance)["session"]
            assert fresh != sid
            rpc(pipe, "debug.inspect", -32008, session=fresh, frame=0)
            rpc(pipe, "debug.pause", session=fresh)
            rpc(pipe, "session.hello", token=token, debug=True)
            rpc(pipe, "debug.inspect", -32004, session=fresh, frame=0)
        print("PASS real checkpoints, source binding, live loop, release on disconnect and handshake", flush=True)
        report = json.loads(run("debug", pid, instance, "pause", "inspect", "into", "inspect",
                                "over", "inspect", "out", "inspect", "resume", f"break=main.cpp:{child}", "inspect"))
        assert report["status"] == "detached" and report["instance"] == instance
        steps = report["steps"]
        assert [steps[i]["location"]["line"] for i in [0,2,4,6,10]] == [begin,child,increment,end,child]
        assert values(steps[3]) == dict(points=-3, awarded=False)
        assert values(steps[5]) == dict(points=-2, awarded=True)
        assert steps[-1]["reason"] == "breakpoint"
        (root/"steps.json").write_text(json.dumps(report, indent=2))
        profile = json.loads(run("profile", pid))
        assert profile["mods"][0]["active"] and profile["updateInstructionLimit"] == 100000
        capture = json.loads(run("capture", pid, "12"))
        rows = capture["frames"]
        assert len(rows) == 12 and capture["gpuNs"] is None
        assert all(r["wallNs"] > 0 and r["threadCpuNs"] is not None for r in rows)
        assert any(r["guestNs"] > 0 and r["hostCalls"] >= 4 and r["callbacks"] == 1 for r in rows)
        assert rows[-1]["tick"] > profile["ticks"]
        (root/"capture.json").write_text(json.dumps(capture, indent=2))
        print("PASS CLI pause, inspect, step into/over/out, resume, breakpoint, detach, capture", flush=True)
        assert game.wait(timeout=150) == 0
    finally:
        if game.poll() is None:
            game.kill()
            game.wait()
assert hashlib.sha256(runtime.read_bytes()).digest() == digest and not entry.exists()
assert b"quarantined" not in (root/"run.log").read_bytes()
print("PASS", "WAMR fixture" if fixture else "Test World", "clean shutdown and unchanged runtime", flush=True)
