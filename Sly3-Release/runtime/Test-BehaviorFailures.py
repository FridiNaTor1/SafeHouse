"""Regression test for behavior.1 and behavior.2 revocation in the PAL Test World (Python 3.10+).

Use only trusted local samples. Each fault and recovery gets a fresh project copy,
CLI build, staged package, writable profile and game process. Exit 1 means a
check failed. The evidence folder is retained, including all build/game logs.
"""
import argparse
import hashlib
import json
import math
import os
from pathlib import Path
import re
import shutil
import struct
import subprocess
import sys
import tempfile


def digest(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def execute(argv, folder, name, env):
    log = folder / (name + ".log")
    with log.open("wb") as stream:
        process = subprocess.run(argv, cwd=folder, env=env, stdout=stream, stderr=subprocess.STDOUT,
                                 timeout=180, creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0))
    if process.returncode:
        raise RuntimeError(f"{name} exited {process.returncode}, see {log}")
    return log.read_text(encoding="utf-8", errors="replace")


ROLE = {"jetpack":"ability", "coupe":"vehicle"}


def build(args, folder, kind, fault, env):
    project = folder / "source"
    shutil.copytree(args.samples / kind, project, ignore=shutil.ignore_patterns("build", "dist"))
    if fault:
        source = project / "src" / "main.cpp"
        code = source.read_text(encoding="utf-8")
        if kind == "jetpack":
            anchor = "sly_mod_submit_frame(&out, sizeof out);"
            if "if (sly_mod_submit_frame(&out" in code:
                anchor = "if (sly_mod_submit_frame(&out, sizeof out) != SLY_OK) return;"
            if fault == "veto":
                change = "if (in.header.phase == Activate) out.actions = 0;\n    " + anchor
            elif fault == "thrust":
                phase = "Propulsion" if "Propulsion" in code else "Thrust"
                change = "if (in.header.phase == " + phase + ") out.velocityZ = in.maxRiseSpeed + 1.f;\n    " + anchor
            else:
                change = "if (in.header.phase == Reservoir && in.active) out.fuel = in.capacity + 1.f;\n    " + anchor
        elif fault == "veto":
            anchor = "out.action = AllowMenu;"
            change = "out.action = 0;"
        else:
            anchor = "case Control:"
            # Wait for the driver's accelerator input, not a parked vehicle's traction update.
            change = anchor + "\n        if (in.flags & Forward) __builtin_trap();"
        if code.count(anchor) != 1:
            raise RuntimeError(f"Expected exactly one {kind} mutation site")
        source.write_text(code.replace(anchor, change), encoding="utf-8")
    stage = folder / "stage"
    execute([args.cli, "build", project / f"{kind}.slyn", "--stage-test", stage], folder, "build", env)
    return stage


def movement(path, oid, first):
    """Filter the engine's frame dump to the player or the spawned RC car."""
    samples = {}
    frame = -1
    with path.open(encoding="ascii") as stream:
        for line in stream:
            fields = line.split()
            if fields and fields[0] == "F":
                frame = int(fields[1])
            elif frame >= first and len(fields) == 6 and fields[1] == str(oid):
                pos = tuple(map(float, fields[3:]))
                if not all(map(math.isfinite, pos)):
                    raise ValueError(f"Nonfinite position on frame {frame}")
                samples[frame] = pos
    return samples


def run_case(args, folder, kind, fault, result):
    folder.mkdir()
    env = {k: v for k, v in os.environ.items() if not k.upper().startswith(("SLY2", "SLY3"))}
    env.update(TEMP=str(folder), TMP=str(folder), SDL_AUDIODRIVER="dummy")
    stage = build(args, folder, kind, fault, env)
    result["wasm_sha256"] = digest(stage / "binaries" / "main.wasm")
    mods = folder / "Profile" / "Mods"
    mods.mkdir(parents=True)
    env.update(SLY3_RUNTIME_TEST_BEHAVIOR=str(stage), SLY3_DUMPOIDS=",24,38546,")
    image = folder / "screenshot.png"
    argv = [args.runtime, "--data-dir", args.data, "--user-dir", mods.parent, "--mods", mods,
            "--mod-test-world", "--no-mod-packages", "--mod-package", stage / "Overlay",
            "--headless", "--fixed-dt", "--renderer", "opengl", "--size", "1280x720",
            "--screenshot", image, "--frame-dump", "frames.txt"]
    if kind == "jetpack":
        frames, presses = 110, "L1@66+43"
        env["SLY2N_GADGETPRINT"] = "1"
    else:
        frames = 810
        presses = ("L3@460+3,R3@460+3,CROSS@470+2,LX=255@515+39,LY=201@515+24,"
                   "TRIANGLE@571+2,CROSS@700+98")
        env["SLY2N_RENDERALL"] = "1"
        argv.append("--vehicle-spawn-playtest")
    argv += ["--frames", str(frames), "--press", presses]
    text = execute(argv, folder, "game", env)
    errors = result["errors"]

    def expect(pattern, count=None):
        hits = re.findall(pattern, text, re.MULTILINE)
        if (not hits if count is None else len(hits) != count):
            errors.append(f"{pattern}: found {len(hits)}, expected {count if count is not None else 'at least one'}")

    expect(r"disc: Europe .*SCES-53409")
    expect(fr"sly-runtime: {ROLE[kind]} guest initialized, world 4", 1)
    expect(fr"^{frames} frames: update ", 1)
    rejected = fault not in (None, "veto")
    expect(r"sly-runtime: quarantined behavior", int(rejected))
    expect(fr"sly-runtime: revoked {ROLE[kind]}\b", int(rejected))
    expect(r"guest rejected|guest shutdown failed|quarantined guest", 0)
    if not fault:
        expect(r"[1-9]\d* behavior frame responses")
        expect(r"guest stopped, HUD 0 bytes")
    if kind == "jetpack":
        expect(r"Ability equipped on L1")
        expect(r"jetpack: start ", int(not fault))
        if rejected:
            expect("out-of-range behavior response", 1)
            expect("jetpack: stop ", 0)
        data = movement(folder / "frames.txt", 24, 66)
        rise = max(p[2] for p in data.values()) - data[66][2]
        result["rise"] = round(rise, 2)
        if len(data) != frames - 66:
            errors.append("missing player movement samples")
        if (fault and rise > 1) or (not fault and rise < 200):
            errors.append(f"unexpected vertical travel {rise:.2f}")
    elif fault == "veto":
        expect(r"vehicle spawn: .* parked oid=|vehicle spawn: entered oid=", 0)
        expect(r"guest stopped, HUD 0 bytes")
    else:
        expect(r"vehicle spawn: .* parked oid=38546")
        expect(r"vehicle spawn: entered oid=38546, driver=24", 1)
        # Clean unload also removes the car. Faults must revoke it during play.
        despawn = "despawned oid=38546, walking=24, in_world=0"
        expect(despawn, 1)
        if (text.index(despawn) < text.index(f"{frames} frames: update ")) != bool(fault):
            errors.append("despawn at wrong stage")
        data = movement(folder / "frames.txt", 38546, 700)
        if fault:
            distance = max(math.dist(data[700][:2], p[:2]) for p in data.values())
            result["travel"] = round(distance, 2)
            if distance > 1 or len(data) != frames - 700:
                errors.append(f"unexpected vehicle motion or incomplete capture ({distance:.2f})")
        else:
            distance = math.dist(data[700][:2], data[frames - 1][:2])
            result["travel"] = round(distance, 2)
            if distance < 100:
                errors.append(f"recovered vehicle did not drive ({distance:.2f})")
    header = image.read_bytes()[:24]
    if header[:8] != b"\x89PNG\r\n\x1a\n" or struct.unpack(">II", header[16:]) != (1280, 720):
        errors.append("missing or wrong-size screenshot")
    result["screenshot_sha256"] = digest(image)


def paired(args, root, fault, row):
    """Install two independent packages. One must still work after the other fails."""
    folder = root / ("paired-" + fault)
    folder.mkdir()
    mods = folder / "Mods"
    mods.mkdir()
    env = {k: v for k, v in os.environ.items() if not k.upper().startswith(("SLY2", "SLY3"))}
    env.update(TEMP=str(folder), TMP=str(folder), SDL_AUDIODRIVER="dummy",
               SLY2N_GADGETPRINT="1", SLY2N_RENDERALL="1", SLY3_DUMPOIDS=",24,38546,")
    for kind in ("jetpack", "coupe"):
        case = kind + ("-fault" if kind == fault else "-recovery")
        package, = (root / case / "source" / "dist").glob("*.sly3mod")
        cli = [args.cli, "library"]
        info = json.loads(execute([*cli, "inspect", package], folder, kind + "-inspect", env))
        execute([*cli, "install", mods, package, info["Digest"]], folder, kind + "-install", env)
        execute([*cli, "enable", mods, info["Id"], info["Digest"]], folder, kind + "-enable", env)
        row[kind] = digest(package)
    drive = ("L3@460+3,R3@460+3,CROSS@470+2,LX=255@515+39,LY=201@515+24,"
             "TRIANGLE@571+2,CROSS@700+98")
    controls = "L1@66+43," + drive if fault == "jetpack" else drive + ",L1@818+43"
    text = execute([args.runtime, "--data-dir", args.data, "--user-dir", folder, "--mods", mods,
                    "--mod-test-world", "--no-mod-packages", "--guest-library", mods,
                    "--headless", "--fixed-dt", "--renderer", "opengl", "--size", "1280x720",
                    "--frames", "862", "--press", controls, "--frame-dump", "frames.txt",
                    "--screenshot", "result.png"], folder, "game", env)
    other = "coupe" if fault == "jetpack" else "jetpack"
    if (text.count("quarantined behavior:") != 1 or text.count("sly-runtime: revoked ") != 1
            or "revoked " + ROLE[fault] not in text or not re.search(ROLE[other] + r": [1-9]\d* behavior frame responses", text)
            or "vehicle spawn: entered oid=38546, driver=24" not in text):
        row["errors"].append("expected one revocation and one surviving module")
    if fault == "jetpack":
        data = movement(folder / "frames.txt", 38546, 700)
        travel = math.dist(data[700][:2], data[798][:2])
        row["car_travel"] = round(travel, 2)
        if travel < 100 or "jetpack: start" in text:
            row["errors"].append("car failed to drive independently")
    else:
        data = movement(folder / "frames.txt", 24, 818)
        rise = max(p[2] for p in data.values()) - data[818][2]
        row["jetpack_rise"] = round(rise, 2)
        if rise < 200 or "jetpack: start" not in text:
            row["errors"].append("jetpack failed to fly independently")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("runtime", "cli", "data", "samples", "evidence"):
        parser.add_argument(name, type=Path)
    args = parser.parse_args()
    for name in vars(args):
        setattr(args, name, getattr(args, name).resolve())
    if args.evidence.is_relative_to(args.samples) or args.evidence.is_relative_to(args.data):
        parser.error("Use a separate writable evidence folder")
    args.evidence.mkdir(exist_ok=True, parents=True)
    root = Path(tempfile.mkdtemp(prefix="behavior-failures-", dir=args.evidence))
    print(root, flush=True)
    before = digest(args.runtime)
    report = {"runtime_sha256": before, "cases": {}}
    for kind in ("jetpack", "coupe"):
        cases = ["fault", "thrust", None] if kind == "jetpack" else ["fault", None]
        if json.loads((args.samples / kind / "manifest.json").read_text(encoding="utf-8"))["runtime"]["abi"] == "behavior.2":
            cases.append("veto")
        for fault in cases:
            name = kind + "-" + (fault or "recovery")
            row = report["cases"][name] = {"errors": []}
            try:
                run_case(args, root / name, kind, fault, row)
                if not fault and row["wasm_sha256"] == report["cases"][kind + "-fault"].get("wasm_sha256"):
                    row["errors"].append("clean and malformed guests are identical")
            except (OSError, RuntimeError, subprocess.TimeoutExpired, ValueError, KeyError, struct.error) as error:
                row["errors"].append(str(error))
            if digest(args.runtime) != before:
                row["errors"].append("runtime executable changed")
            print(name, row["errors"] or "PASS", flush=True)
            (root / "report.json").write_text(json.dumps(report, indent=2), encoding="utf-8")
    for fault in ("jetpack", "coupe"):
        name = "paired-" + fault
        row = report["cases"][name] = {"errors": []}
        try:
            paired(args, root, fault, row)
        except (OSError, RuntimeError, subprocess.TimeoutExpired, ValueError, KeyError) as error:
            row["errors"].append(str(error))
        if digest(args.runtime) != before:
            row["errors"].append("runtime executable changed")
        print(name, row["errors"] or "PASS", flush=True)
        (root / "report.json").write_text(json.dumps(report, indent=2), encoding="utf-8")
    return int(any(row["errors"] for row in report["cases"].values()))


if __name__ == "__main__":
    sys.exit(main())
