"""Replay a PAL Venice guard encounter with or without a parked Canal Coupe.

Example: python venice_vehicle_guards.py EXE PAL_DATA QA_MODS NEW_DIRECTORY --render
Run with --control to keep the same packages loaded without opening the garage.
Pass a temporary *approved* PAL Mods folder. This script never changes approvals.
Only the player or occupied vehicle moves via the test harness. Guard spawning,
visibility, pursuit and damage run normally. Use --drive to check entry and exit.
Use --drive-reuse for a rendered return trip while Sly stays in the car.
"""

import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import stat
import subprocess
import sys

# Visit the roof until two street slots are released. Move back into view of the
# re-spawned guards. Walk back along the canal to see the other approach too.
# The async parking frame can change which of the two rooftop patrols spawns.
MOVES = ("205:24=10102 2700 1080;733:24=8120 1600 180;"
         "970:24=6820 4520 182;1124:24=10023 6350 230;1290:24=7320 4510 182")
PRESS = "L3@12+3,R3@12+3,CROSS@22+2"
SHOTS = "185,365,695,798,980,1020,1055,1095,1137,1200,1260,1310,1330,1350,1380,1410,1450"
ROOF_SOURCES = {"144817": "144817", "56253": "56481"}


def sha256(path):
    with path.open("rb") as f:
        return hashlib.sha256(f.read()).hexdigest()


def copy_approved_mods(mods, target):
    def skip_locks(parent, names):
        for name in names:
            src = Path(parent) / name
            attrs = getattr(src.lstat(), "st_file_attributes", 0)
            if src.is_symlink() or attrs & stat.FILE_ATTRIBUTE_REPARSE_POINT:
                raise ValueError(f"Refusing a linked item in QA input: {src}")
        return {"library.lock"}
    shutil.copytree(mods, target, ignore=skip_locks)


def isolated_capture(exe, data, mods, out, *, moves=MOVES, frames=1480, press=PRESS,
                     render=False, shots=SHOTS, extra_env=None, vehicle="canal-coupe", edition="PAL"):
    """Use a fresh user-data tree for each run, never the active installation."""
    exe, data, out = exe.resolve(), data.resolve(), out.resolve()
    disc = {"PAL": "SCES_534.09", "USA": "SCUS_974.64"}[edition]
    if not exe.is_file() or not (data / disc).is_file():
        raise ValueError(f"Expected the Sly 3 executable and extracted {edition} data")
    if mods is not None:
        mods = mods.resolve()
        if not (mods / "Packages" / vehicle / "mod.json").is_file():
            raise ValueError(f"Expected QA Mods containing Packages/{vehicle}/mod.json")
        if mods == out or mods in out.parents:
            raise ValueError("Output must be outside the supplied Mods folder")
    out.mkdir(parents=True, exist_ok=False)
    env = {k: v for k, v in os.environ.items() if not k.upper().startswith(("SLY", "SAFEHOUSE_"))}
    env.update(LOCALAPPDATA=str(out), APPDATA=str(out), SDL_AUDIODRIVER="dummy",
               SLY2N_AUTOSAVEDIR=str(out / "writes"), SAFEHOUSE_CRASH_DIR=str(out / "crash"),
               SLY2N_RANDSEED="100", SLY2N_DUMPRAND="1", SLY3_DUMPOIDS=",24,19900,144817,56253,38546,",
               SLY3_START="8120,1600,180,-2.8", SLY2N_SHOOTDEBUG="1",
               SLY3_START_SCRIPTS="1", SLY2N_FASTDIALOG="1", SLY2N_SETPOS=moves,
               SLY2N_SCENEOID="19900", SLY2N_SPAWNDEBUG="1", SLY2N_GUARDLIST="*10",
               SLY2N_HITDEBUG="1", SLY2N_DETSTATE="1", SLY2N_TARGETPRINT="1",
               SLY2N_GOTODEBUG="1", SLY2N_GUARDWATCH="19900", SLY3_POSOF="19900",
               SLY2N_STEMPRINT="10")
    env.update(extra_env or {})
    cmd = [str(exe), "--data-dir", str(data), "--user-dir", str(out), "--headless", "--fixed-dt",
           "--frames", str(frames), "--world", "3:2268", "--frame-dump", "frames.txt"]
    if mods is None:
        cmd += ["--no-mod-packages"]
    else:
        copy_approved_mods(mods, out / "Mods")
        cmd += ["--mods", str(out / "Mods")]
    if press:
        cmd += ["--press", press]
    if render:
        env["SLY2N_SHOTAT"] = shots
        cmd += ["--renderer", "vulkan", "--size", "960x540", "--screenshot", str(out / "shot.png")]
    meta = {"command": cmd, "environment": {k: v for k, v in env.items()
            if k.startswith(("SLY", "SAFEHOUSE_"))}, "exe_sha256": sha256(exe),
            "modules": {str(p.relative_to(out)): sha256(p) for p in (out / "Mods").rglob("*.wasm")}}
    (out / "test.json").write_text(json.dumps(meta, indent=2), encoding="utf-8")
    with (out / "game.log").open("wb") as stdout, (out / "stderr.log").open("wb") as stderr:
        subprocess.run(cmd, env=env, cwd=out, stdout=stdout, stderr=stderr, check=True, timeout=520,
                       creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0))
    return read_capture(out)


def read_capture(out):
    return tuple((out / name).read_text(errors="replace") for name in ("game.log", "stderr.log"))


def audit(trace, stderr, *, control=False, render=False):
    """Check actual re-use of an actor, not a fresh guard with the same object ID."""
    spawned = re.findall(r"^spawner \d+: guard 19900 .*? at (\S+ \S+ \S+), t ([\d.]+)", stderr, re.M)
    released = re.findall(r"^spawner: slot released .*guard 19900 .*?, t ([\d.]+)", stderr, re.M)
    events = re.findall(r"^sceneoid 19900 (\S+): groups (144907|144977) (shown|hidden)", trace, re.M)
    groups = {}
    for actor, group, state in events:
        groups.setdefault(actor, {}).setdefault(group, []).append(state)
    reused = [actor for actor, states in groups.items() if "hidden" in states.get("144907", [])]
    def restored(sequence):
        return "hidden" in sequence and sequence[-1] == "shown"
    recovered = [actor for actor in reused if all(restored(groups[actor].get(g, []))
                                                  for g in ("144907", "144977"))]
    detections = {}
    for guard in (*ROOF_SOURCES, "19900"):
        detections[guard] = re.findall(
            rf"^detstate t (\S+) det \d+ owner {guard} target 24 (\d -> \d)", trace, re.M)
    hits = re.findall(r"^damage: t (\S+) 24 from (\d+) ", trace, re.M)
    responses = dict(re.findall(r"^damage state: t (\S+) 24 -> ([1-9]\d*) ", trace, re.M))
    recognized_hits = [(t, source, responses[t]) for t, source in hits if t in responses]
    # The street guard can make direct contact (19900) or send a projectile
    # (24849). Match either to an attack by a guard whose body was reselected.
    pursuit = re.findall(r"^stack: t (\S+) guard 19900 (\S+) 9C A5\b", trace, re.M)
    chasing = sorted({actor for t, actor in pursuit if actor in reused and float(t) > 15.5})
    def reacted(guard, source, start, end, actors=None):
        # Require a full sight -> attack action -> confirmed damage sequence.
        # 56253 uses a projectile, 144817 attacks directly.
        attacks = re.findall(rf"^stack: t (\S+) guard {guard} (\S+) 9C A5 A4\b", trace, re.M)
        if source != guard and not re.search(rf"^projectile {source} hits 24 ", trace, re.M):
            return False
        return any(s == source and start <= float(d) <= float(a) <= float(t) < end
                   and float(t) - float(d) < 5
                   for t, s, _ in recognized_hits for a, actor in attacks
                   if actors is None or actor in actors
                   for d, state in detections[guard] if state.endswith("-> 1"))
    rooftop = [guard for guard, source in ROOF_SOURCES.items() if reacted(guard, source, 3.4, 12.2)]
    visible = []
    for actor in chasing:
        section = trace.rsplit(f"sceneoid 19900 {actor}: groups 144907 hidden", 1)[-1]
        if re.search(rf"^sceneoid 19900 {re.escape(actor)} clone [01] in 1 .*"
                     r"144907\+s\(20 bones[^\n]*144977\+", section, re.M):
            visible.append(actor)
    street_sources = [source for source in ("19900", "24849")
                      if reacted("19900", source, 15.5, 25.0, visible if render else chasing)]
    parking = re.search(r"^vehicle spawn: canal-coupe parked .*walking=24", trace, re.M)
    kept = "pc loader: world 30 kept" in trace
    checks = {
        "fresh PAL Venice": "disc: Europe v1.00 (SCES-53409)" in trace and "save: none" in trace
            and trace.count("flow: world ") == 1 and "world 3 v_ext loaded" in trace
            and "reset in place" not in trace,
        "Canal Coupe guest active": "sly-runtime: active canal-coupe " in trace,
        "no driver change": "vehicle spawn: entered" not in trace,
        "parked before rooftop" if not control else "control without spawn":
            (bool(parking) and parking.start() < trace.find("setpos: frame 205") and kept)
            if not control else (not parking and not kept),
        "street slots reused": len(spawned) > 2 and len(released) >= 1 and bool(reused),
        "all reused guards restored both body groups": bool(reused) and reused == recovered,
        "rooftop guard pursued and damaged Sly": bool(rooftop),
        "reused street guard pursued Sly": bool(chasing),
        "street guard detected and damaged Sly": bool(street_sources),
    }
    if render:
        checks["active street guard with visible skin and details"] = bool(visible)
    return {"passed": all(checks.values()), "checks": checks, "body_groups": groups,
            "street_spawns": spawned, "street_releases": released, "detections": detections,
            "confirmed_player_hits": recognized_hits, "rooftop_attackers": rooftop, "reused_pursuers": chasing,
            "street_hit_sources": street_sources, "visible_pursuers": visible,
            "parked": parking.group(0) if parking else None}


def audit_driver(trace, stderr, *, render=False):
    """The driver must leave the parked car behind as a non-target on exit."""
    entered = "vehicle spawn: entered oid=38546, driver=24"
    exited = "vehicle spawn: exited oid=38546, restored=24, parked=1"
    before, got_in, after = trace.partition(entered)
    during, got_out, walking = after.partition(exited)
    def events(log, target):
        return re.findall(rf"^detstate t (\S+) det \d+ owner 19900 target {target} (\d -> \d)", log, re.M)
    behind_wheel = events(during, 38546)
    again = events(walking, 24)
    parked = events(walking, 38546)
    damage = re.findall(r"^rc3: 38546 hit by (\d+) .*hp (\d+) / (\d+)", during, re.M)
    checks = {
        "fresh PAL Venice": "disc: Europe v1.00 (SCES-53409)" in trace and "save: none" in trace
            and trace.count("flow: world ") == 1 and "world 3 v_ext loaded" in trace
            and "reset in place" not in trace,
        "Canal Coupe guest active": "sly-runtime: active canal-coupe " in trace,
        "entered and exited": bool(got_in and got_out),
        "parked car initially ignored": not events(before, 38546),
        "driven vehicle in view": any(state.endswith("-> 1") for _, state in behind_wheel),
        "actual pursuit while driving": bool(re.search(r"^stack: t (\S+) guard 19900 \S+ 9C A5\b", during, re.M)),
        "street guard attacked while driving": bool(re.search(
            r"^stack: t (\S+) guard 19900 \S+ 9C A5 A4\b", during, re.M)
            and re.search(r"^launch: t \S+ 24849 .* target 38546 ", during, re.M)),
        "guard hit reduced vehicle health": any(src == "24849" and 0 < int(hp) < int(cap)
                                                 for src, hp, cap in damage),
        "guard contact did not count as a road crash": not re.search(
            r"^vehicle impact: car 38546 other 24849 ", during, re.M),
        "dropped the vehicle after exit": any(s.endswith("-> 0") for _, s in parked),
        "no new detection of unattended car": not any(s.endswith("-> 1") for _, s in parked),
        "walking player reacquired": any(state.endswith("-> 1") for _, state in again),
    }
    if render:
        checks["active street guard with visible skin and details"] = bool(re.search(
            r"^sceneoid 19900 \S+ clone [01] in 1 .*144907\+s\(20 bones[^\n]*144977\+", during, re.M))
    return {"passed": all(checks.values()), "checks": checks, "during": behind_wheel,
            "car_after_exit": parked, "driver_after_exit": again, "car_hits": damage}


def audit_drive_reuse(trace, stderr):
    """Match the actor that disappears to the one drawn and attacking after reuse."""
    before, entered, driving = trace.partition("vehicle spawn: entered oid=38546, driver=24")
    trip, near, encounter = driving.partition("setpos: frame 970 oid 38546/0 at ")
    lifecycle = re.findall(r"^guard life: t \S+ oid 19900 clone 1 (register|unregister) ", trace, re.M)

    def bodies(log):
        return set(re.findall(r"^sceneoid 19900 (\w+) clone 1 in 1 .* fade 1\.000000 .*"
                              r"144907\+s\(20 bones[^\n]*144977\+", log, re.M))

    attackers = set(re.findall(r"^stack: t \S+ guard 19900 (\w+) 9C A5 A4\b", encounter, re.M))
    returned = bodies(before) & bodies(encounter) & attackers
    # Sample the half-second fade on the new patrol, before the car comes near.
    fade = [float(value) for actor, value in re.findall(
        r"^sceneoid 19900 (\w+) clone 1 in 1 .* fade (\S+) rate 2\.000000:", trip, re.M)
        if actor in returned]
    hits = re.findall(r"^rc3: 38546 hit by 19900 .*hp (\d+) / (\d+)", encounter, re.M)
    checks = {
        "one PAL Venice session": "disc: Europe v1.00 (SCES-53409)" in trace and "save: none" in trace
            and trace.count("flow: world ") == 1 and "world 3 v_ext loaded" in trace and "reset in place" not in trace,
        "Canal Coupe occupied throughout": bool(entered and near) and "vehicle spawn: exited" not in driving,
        "guard slot released during drive": bool(re.search(r"^spawner: slot released .*guard 19900 ", stderr, re.M))
            and "oid 19900 clone 1 unregister " in trip,
        "guard registered once per patrol": lifecycle == ["register", "unregister", "register"],
        "opacity rose on the new patrol": len(fade) >= 2 and 0.01 < fade[0] < fade[-1] < 1.0,
        "same body returned and attacked": bool(returned),
        "opaque street guard in view": bool(re.search(
            r"^fadegroup oid 19900 group 3 center .* skinned 1 visible 1 .* alpha 1 alpha2 1$", encounter, re.M)),
        "guard detected and damaged the car": bool(re.search(
            r"^detstate t \S+ det \d+ owner 19900 target 38546 0 -> 1", encounter, re.M))
            and any(0 < int(hp) < int(cap) for hp, cap in hits),
    }
    return {"checks": checks, "lifecycle": lifecycle, "fade": fade, "returned": sorted(returned), "car_hits": hits}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for key in ("exe", "data", "mods", "out"):
        parser.add_argument(key, type=Path)
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument("--drive", action="store_true", help="Drive, then exit near the street guard")
    mode.add_argument("--drive-reuse", action="store_true", help="Render a recycled street guard while driving")
    mode.add_argument("--control", action="store_true", help="Same mods, no garage request")
    parser.add_argument("--render", action="store_true", help="Capture Vulkan shots and check the visible body")
    parser.add_argument("--survey", action="store_true", help="Frame the guard and driver side by side during --drive --render")
    parser.add_argument("--press", default=PRESS, help="Override the garage input sequence")
    args = parser.parse_args()
    if args.survey and not (args.drive and args.render):
        parser.error("--survey requires --drive --render")
    if args.drive_reuse:
        # Stage a trip out of sight for over eight seconds, then return to the
        # next patrol. Only the occupied car is repositioned after frame 205.
        trace, stderr = isolated_capture(
            args.exe, args.data, args.mods, args.out,
            moves=("205:24=8092 1681 167;310:38546=10023 6350 230;"
                   "760:38546=8120 1600 180;970:38546=9960 3500 175"),
            frames=1160, press=args.press + ",TRIANGLE@212+2,CROSS@345+54",
            render=True, shots="188,396,678,790,801,840,990,1015,1070,1120",
            extra_env={"SLY3_VEHICLE_SPAWN_TRACE": "1", "SLY3_RCPRINT": "1",
                       "SLY2N_GUARDLIFETRACE": "19900", "SLY2_FADEOID": "19900"})
        report = audit_drive_reuse(trace, stderr)
    elif args.drive:
        extra = {"SLY3_VEHICLE_SPAWN_TRACE": "1", "SLY3_RCPRINT": "1",
                 "SLY3_VEHICLE_FEEDBACK_TRACE": "1", "SLY2N_ACTDEBUG": "1", "SLY3_POSOF": "38546"}
        if args.survey:
            extra.update(SLY3_CAMAT="6510,4130,193,7070,4510,175")
        trace, stderr = isolated_capture(
            args.exe, args.data, args.mods, args.out,
            moves="205:24=8092 1681 167;310:38546=6820 4520 176;650:24=6720 4520 182",
            frames=850, press=args.press + ",TRIANGLE@212+2,TRIANGLE@520+2",
            render=args.render, shots="193,213,286,320,345,360,387,429,475,509,576,632,679,720,820",
            extra_env=extra)
        report = audit_driver(trace, stderr, render=args.render)
    else:
        trace, stderr = isolated_capture(args.exe, args.data, args.mods, args.out,
                                         press=None if args.control else args.press, render=args.render)
        report = audit(trace, stderr, control=args.control, render=args.render)
    report["guests"] = re.findall(r"^sly-runtime: active (\S+ \S+)", trace, re.M)
    report["checks"]["guest shutdown"] = ("sly-runtime: released canal-coupe" in trace and
        not any(s in trace + stderr for s in ("quarantined", "guest rejected", "guest shutdown failed")))
    report["passed"] = all(report["checks"].values())
    (args.out / "report.json").write_text(json.dumps(report, indent=2), encoding="utf-8")
    for test, ok in report["checks"].items():
        print("PASS" if ok else "FAIL", test)
    return 0 if report["passed"] else 1


if __name__ == "__main__":
    sys.exit(main())
