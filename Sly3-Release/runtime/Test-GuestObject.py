"""Replay the three free objects from a trusted WPF game-samples.json.

Every run uses a fresh directory, a digest-checked private guest library and
the specified test installations. Arguments: runtime CLI installations report output.
"""
import argparse
import hashlib
import json
import math
import os
from pathlib import Path
import re
import struct
import subprocess as sp
import tempfile
from zipfile import ZipFile

MODES = {"biplane": "air", "rc-helicopter": "air", "ship": "water"}
REGIONS = {"Europe": "sly3-pal", "USA": "sly3-usa"}
DISCS = {"Europe": "SCES_534.09", "USA": "SCUS_974.64"}
FRAMES = 305
PRESS = ("CROSS@84+119,R2@97+49,R1@103+47,LX=219@146+54,LY=0@132+16,"
         "CIRCLE@215+2,CIRCLE@228+2,LX=57@246+52,SQUARE@247+49,L2@254+22")
STATE = re.compile(r"guest object: frame=(\d+) key=(\S+) mode=(\w+) left=([^,]+),(\S+) "
                   r"right=\S+ held=(\d+) xyz=([^,]+),([^,]+),(\S+) yaw=(\S+) pitch=(\S+) roll=(\S+)")
CAMERA = re.compile(r"drawcam (\d+): (\S+) (\S+) (\S+) dir (\S+) (\S+) (\S+) fovy (\S+)")
PART = re.compile(r"part pose: frame=(\d+) key=(\S+) node=(\d+) degrees=(\S+) batches=(\d+) "
                  r"pivotErrorCm=(\S+) movementCm=(\S+)")


def require(condition, reason):
    if not condition:
        raise RuntimeError(reason)


def digest(path):
    return hashlib.sha256(path.read_bytes()).hexdigest().upper()


def check_runtime(path):
    # Older hosts can terminate instead of returning an error for an unknown flag.
    image = path.read_bytes()
    require(b"--guest-object-support\0" in image and b"slyforge-guest-object/1\0" in image,
            "The host lacks the object probe. No process was started.")
    return hashlib.sha256(image).hexdigest().upper()


def check_installation(data, region):
    # A trimmed sea-test installation can still have a complete manifest.
    # Check Test World before starting the game so a missing world cannot crash it.
    manifest = json.loads((data / "installation.json").read_bytes())
    require(manifest["disc"] == DISCS[region], "Unexpected extraction manifest")
    world = "Worlds/v_canal/"
    files = {f["path"]: f for f in manifest["files"] if f["path"].startswith(world)}
    require(world + "v_canal.world.json" in files, "Missing Test World in manifest")
    for relative, entry in files.items():
        path = (data / relative).resolve()
        require(path.is_relative_to(data) and path.is_file() and path.stat().st_size == entry["size"]
                and digest(path) == entry["sha256"].upper(), f"Incomplete Test World, check {path}")
    return {"disc": manifest["disc"], "filesChecked": len(files), "data": str(data)}


def execute(folder, label, *args, expected=0, trace=False, extra_env=None):
    env = {k: v for k, v in os.environ.items() if not k.upper().startswith(("SLY2", "SLY3"))}
    env.update(TEMP=str(folder), TMP=str(folder), SDL_AUDIODRIVER="dummy",
               LOCALAPPDATA=str(folder), APPDATA=str(folder), SAFEHOUSE_CRASH_DIR=str(folder))
    if trace:
        env.update(SLY3_OBJECT_TRACE="1", SLY3_PART_POSE_TRACE="1", SLY3_DRAWMATPRINT="24",
                   SLY2N_RENDERALL="1", SLY2N_SHOTAT="77,136,182,221,272")
    if extra_env:
        env.update(extra_env)
    command = [str(x) for x in args]
    (folder / (label + ".json")).write_text(json.dumps(command, indent=2), encoding="utf-8")
    log = folder / (label + ".log")
    with log.open("wb") as stream:
        result = sp.run(command, cwd=folder, env=env, stdout=stream, stderr=sp.STDOUT, timeout=160,
                        creationflags=getattr(sp, "CREATE_NO_WINDOW", 0))
    require(result.returncode == expected, f"{label} exited {result.returncode} (expected {expected}), see {log}")
    return log.read_text(encoding="utf-8", errors="replace")


def inspect_sample(folder, cli, row):
    package = Path(row["Package"]).resolve(strict=True)
    require(digest(package) == row["Sha256"].upper(), "WPF package was modified after build")
    info = json.loads(execute(folder, "inspect", cli, "library", "inspect", package))
    require(row["Id"] == info["Id"] and info["Abi"] == "behavior.2"
            and info["Permissions"] == ["runtime.basic", "behavior.vehicle"], "Unexpected guest permissions")
    with ZipFile(package) as archive:
        model = archive.read("files/assets/models/vehicles/body.glb")
        wasm = archive.read("binaries/main.wasm")
    glb = json.loads(model[20:20 + struct.unpack_from("<I", model, 12)[0]])
    actuator, = [i for i, n in enumerate(glb["nodes"]) if n.get("name") == "actuator" and "mesh" in n]
    require(not glb.get("animations") and not any(n.get("name", "").startswith("wheel_")
            for n in glb["nodes"]), "Expected a rigid object without car wheels or animation clips")
    return package, info["Digest"], actuator, hashlib.sha256(wasm).hexdigest()


def verify(log, folder, kind, region, owner, actuator, smooth_ship=False):
    mode = MODES[kind]
    # The port prints a disc banner only for non-US installations.
    require(("disc: Europe " in log) == (region == "Europe") and "native test floor ready" in log
            and f"guest object {owner} mode={mode} ready" in log
            and f"released {owner}" in log and f"{FRAMES} frames: update " in log
            and "guest stopped, HUD 0 bytes" in log, "Incomplete replay or wrong edition")
    require(not any(marker in log for marker in ("quarantined", "shutdown failed", "parked oid=",
            "vehicle appearance:", "mod sea:")), "Trap, native vehicle or campaign sea during free-object replay")
    states = {}
    for tick, key, kind_mode, lx, ly, held, *pose in STATE.findall(log):
        require((key, kind_mode) == (owner, mode), "Wrong input owner")
        values = tuple(map(float, pose))
        require(all(map(math.isfinite, values)), "Non-finite pose")
        states[int(tick)] = (float(lx), float(ly), int(held), *values)
    require(len(states) > 190 and all(i in states for i in (77, 136, 182, 200, 272)), "Missing object updates")
    require(f"guest object: {owner} paused" in log and f"guest object: {owner} resumed" in log
            and not any(216 <= tick <= 227 for tick in states), "Circle did not suspend and resume control")
    require(states[136][1] > .98 and states[136][2] & 41 == 41 and states[182][0] > .65
            and states[272][0] < -.45 and states[272][2] & 18 == 18, "Mapped buttons or sticks missing")
    idle = states[77][3:6]
    require(math.dist(idle, (0, 3 if mode == "air" else 0, 12)) < .001, "Motion before input")
    travel = math.dist(idle, states[200][3:6])
    # Older packages stop rotating on release. The current hull keeps turning
    # briefly until the rudder returns to centre and opposite input takes effect.
    smooth = kind == "ship" and (smooth_ship or states[214][6] > states[200][6] + 1)
    if smooth:
        require(travel > 6 and abs(states[146][6]) < .05 and states[200][6] > 12
                and states[214][6] > states[200][6] + 1 and states[246][6] > states[214][6]
                and states[272][6] < states[246][6] - 1 and states[304][6] < states[200][6],
                "The hull must ease into the turn, coast and respond to opposite helm")
    else:
        require(travel > 6 and states[200][6] > 15 and states[272][6] < states[200][6],
                "Throttle, steering or reverse turn failed")
    if mode == "air":
        require(states[136][4] > 7 and states[272][4] < states[200][4] and abs(states[136][7]) > 1,
                "Climb, pitch or descent failed")
        if kind == "rc-helicopter":
            require(states[136][3] > 3 and states[136][8] > 8, "Strafe or bank missing")
        else:
            require(abs(states[136][3]) < .02 and states[182][8] > 20, "Unexpected strafe or missing bank")
    else:
        require(all(s[4] == 0 for s in states.values()) and "wake=1" in log and "wake=0" in log,
                "Waterline or movement-dependent wake missing")
        if smooth:
            require(max(abs(s[8]) for s in states.values()) < .9 and abs(states[146][8]) < .01
                    and states[182][8] < -.03 and states[246][8] < 0 and states[294][8] > .02,
                    "Heel must follow sustained turns and stay below 0.9 degrees")
        else:
            require(states[182][8] < -1, "Legacy heel missing")
    parts = PART.findall(log)
    if actuator is None:
        require("part pose:" not in log and "pose=off" in log, "Local preview inherited a guest actuator")
        peak = None
    else:
        require(len(parts) > 190 and all(p[1] == owner and int(p[2]) == actuator and int(p[4]) == 1
                and 0 <= float(p[5]) < .02 for p in parts), "Wrong node, missing draw or drifting pivot")
        peak = max(float(p[6]) for p in parts)
        angles = [float(p[3]) for p in parts]
        require(peak > 5 and (min(angles) < -5 and max(angles) > 5 if kind == "ship"
                else max(angles) - min(angles) > 270), "Actuator did not respond")
        if smooth:
            rudder = {int(p[0]): float(p[3]) for p in parts}
            require(0 < rudder[146] < 5 < rudder[153] < rudder[182]
                    and rudder[182] > rudder[200] > rudder[214] > 0 and rudder[272] < -10,
                    "The visible rudder must follow the helm with gradual release")
    # Use drawn cameras, not the underlying character camera in frame-dump.
    cameras = [tuple(map(float, row[1:])) for row in CAMERA.findall(log)]
    require(len(cameras) == FRAMES, "Drawn camera trace is incomplete")
    distances = []
    for tick, (_, _, _, x, y, z, yaw, _, _) in states.items():
        cx, cy, cz, dx, dy, dz, fov = cameras[tick]
        offset = (z * 100 - cx, -x * 100 - cy)
        distance = math.hypot(*offset)
        heading = math.radians(yaw)
        require(350 < distance < 3000 and abs(fov - 50) < .01 and -.43 < dz < -.39
                and math.dist((dx, dy), (math.cos(heading) / math.hypot(1, .45),
                                          -math.sin(heading) / math.hypot(1, .45))) < .002
                and math.dist(offset, (distance * math.cos(heading), -distance * math.sin(heading))) < .1,
                f"Camera lost the heading or object at frame {tick}")
        distances.append((distance, cz - 100*y))
    require(all(max(seq) - min(seq) < .1 for seq in zip(*distances)), "Chase camera distance drifted")
    require(math.dist(cameras[77][:3], cameras[200][:3]) > 300, "Camera did not follow")
    shots = sorted(folder.glob("*.png"))
    require(len(shots) == 6 and len({digest(s) for s in shots}) == 6, "Missing or frozen captures")
    return dict(frames=FRAMES, responses=len(states), travelMeters=round(travel, 3), smoothSteering=smooth,
                maxHeight=max(s[4] for s in states.values()), turnDegrees=states[200][6],
                chaseDistanceCm=round(distances[0][0], 3), cameraFrames=len(cameras), node=actuator,
                maxPivotErrorCm=max((float(p[5]) for p in parts), default=None), maxActuatorMotionCm=peak,
                screenshots={p.name: digest(p) for p in shots})


def replay(args, root, row, region):
    kind, owner = row["Kind"], row["Id"]
    folder = root / (kind + "-" + region)
    data = args.data / REGIONS[region]
    mods = folder / "Profile" / "Mods"
    mods.mkdir(parents=True)
    package, grant, actuator, wasm = inspect_sample(folder, args.cli, row)
    execute(folder, "install", args.cli, "library", "install", mods, package, grant)
    execute(folder, "enable", args.cli, "library", "enable", mods, owner, grant)
    common = [args.runtime, "--data-dir", data, "--user-dir", mods.parent, "--mods", mods,
              "--no-mod-packages", "--mod-test-world", "--guest-library", mods, "--guest-required", owner,
              "--headless", "--fixed-dt", "--renderer", "opengl", "--size", "960x540"]
    for label, flags in (("ordinary", [x for x in common if x != "--mod-test-world"]),
                         ("sea-test", [*common, "--mod-sea-test"])):
        rejected = execute(folder, label, *flags, "--guest-object", MODES[kind], "--frames", 3, expected=2)
        require("--guest-object requires --mod-test-world" in rejected, "Unexpected playtest accepted")
    missing = execute(folder, "without-mode", *common, "--frames", 3, expected=1)
    require("registration declined or invalid" in missing and "guest initialized" not in missing,
            "An absent mode did not fail at registration")
    other = "air" if MODES[kind] == "water" else "water"
    wrong = execute(folder, "wrong-mode", *common, "--frames", 3, "--guest-object", other, expected=1)
    require("test mode or asset contract mismatch" in wrong and "guest initialized" not in wrong,
            "A mismatched mode did not fail at asset validation")
    log = execute(folder, "game", *common, "--guest-object", MODES[kind], "--frames", FRAMES,
                  "--press", PRESS, "--screenshot", "end.png", trace=True)
    result = verify(log, folder, kind, region, owner, actuator, args.smooth_ship)
    if args.pilot:
        result["pilot"] = verify_pilot(folder, common, kind, owner, result["smoothSteering"])
    result.update(id=owner, disc=DISCS[region], packageSha256=row["Sha256"], wasmSha256=wasm, digest=grant,
                  missingModeRejected=True, wrongModeRejected=True, circlePauseResume=True,
                  ordinaryLaunchRejected=True, seaTestRejected=True)
    return result


def verify_pilot(folder, common, kind, owner, smooth=False):
    # No steering/throttle for the first corner. Turn left to reclaim the controls,
    # then release and check that heading remains stable. Use a private profile.
    keys = "TRIANGLE@81+2,LEFT@468+27,TRIANGLE@550+2,TRIANGLE@595+2"
    # Keep manual screenshots and their recorded hashes intact during the second voyage.
    captures = {"SLY2N_SHOTAT": "467,494,540,595,640"} if kind == "ship" else None
    log = execute(folder, "route", *common, "--guest-object", MODES[kind], "--frames", 650,
                  "--press", keys, "--screenshot", "route.png", trace=True, extra_env=captures)
    require("650 frames: update " in log and "quarantined" not in log, "Pilot replay failed")
    states = {}
    for tick, key, mode, lx, ly, held, *pose in STATE.findall(log):
        require((key, mode) == (owner, MODES[kind]), "Pilot driving the wrong object")
        states[int(tick)] = tuple(map(float, pose))
    def distance(a, b):
        return math.dist(states[a][:3], states[b][:3])
    def angle(a, b):
        return abs(math.remainder(states[a][3] - states[b][3], 360))
    require(distance(52, 77) < .01, "Moved before route request")
    require(distance(77, 460) > 10 and abs(states[460][0]) > 1 and angle(77, 460) > 20,
            "No independent travel or waypoint turn")
    if kind == "ship":
        require(all(p[1] == 0 for p in states.values()), "Ship left the water")
    else:
        require(states[460][1] > 6, "Pilot did not climb")
    if kind == "ship" and smooth:
        def signed(a, b):
            return math.remainder(states[b][3] - states[a][3], 360)
        require(signed(467, 472) > 0 and signed(483, 494) < -1 and signed(494, 506) < -.5
                and angle(532, 549) < .8 and angle(532, 549) < .3 * angle(506, 523),
                "Manual takeover must reverse the turn and then settle")
        require(distance(552, 594) > .25 and angle(552, 594) > 2 and angle(595, 607) > .2
                and angle(630, 644) < .8 and angle(630, 644) < .3 * angle(595, 607),
                "The pilot must restart and decelerate the turn after disengaging")
    else:
        require(angle(467, 494) > 10 and angle(506, 540) < .01, "Steering did not take over")
        require(distance(552, 594) > .25 and angle(605, 640) < .01, "Route did not restart or stop")
    return dict(press=keys, frames=650, firstTurn=angle(77, 460), corner=states[460][:3],
                manualTurn=angle(467, 494), coastTurn=angle(506, 540), restarted=distance(552, 594))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("runtime", "cli", "data", "samples", "output"):
        parser.add_argument(name, type=lambda s: Path(s).resolve(strict=True))
    parser.add_argument("--kinds", nargs="+", choices=MODES, default=list(MODES))
    parser.add_argument("--regions", nargs="+", choices=REGIONS, default=list(REGIONS))
    parser.add_argument("--pilot", action="store_true", help="Also test the editable route and manual takeover.")
    parser.add_argument("--smooth-ship", action="store_true", help="Require Tide Runner's inertial steering, excluding older packages.")
    args = parser.parse_args()
    root = Path(tempfile.mkdtemp(prefix="object-replay-", dir=args.output))
    print(root, flush=True)
    runtime_hash = check_runtime(args.runtime)
    installations = {region: check_installation(args.data / REGIONS[region], region) for region in args.regions}
    require(execute(root, "probe", args.runtime, "--guest-object-support").strip() == "slyforge-guest-object/1",
            "The host does not support isolated objects")
    rows = json.loads(args.samples.read_bytes())
    inputs = [args.runtime, args.cli, args.samples]
    if args.cli.with_suffix(".dll").is_file():
        inputs.append(args.cli.with_suffix(".dll"))
    hashes = {str(path): runtime_hash if path == args.runtime else digest(path) for path in inputs}
    summary = {"runtime": str(args.runtime), "runtimeSha256": hashes[str(args.runtime)],
               "inputs": hashes, "installations": installations, "press": PRESS, "cases": {}}
    failures = []
    for kind in args.kinds:
        row, = [r for r in rows if r.get("Kind") == kind]
        for region in args.regions:
            label = kind + "-" + region
            try:
                summary["cases"][label] = replay(args, root, row, region)
                print("PASS", label, flush=True)
            except Exception as error:
                failures.append(label)
                summary["cases"][label] = {"failure": str(error)}
                print("FAIL", label, error, flush=True)
            (root / "results.json").write_text(json.dumps(summary, indent=2), encoding="utf-8")
    require(not failures, "Replay failures in " + ", ".join(failures))
    require(all(hashes[str(path)] == digest(path) for path in inputs), "Input changed during the suite")


if __name__ == "__main__":
    main()
