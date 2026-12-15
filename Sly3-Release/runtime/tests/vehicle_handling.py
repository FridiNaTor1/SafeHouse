"""Measure braking and steering with normal input on the level Test World floor.

python -B vehicle_handling.py EXE INSTALLATIONS QA_ROOT NEW_OUTPUT [--edition PAL]
INSTALLATIONS has sly3-pal and sly3-usa. QA_ROOT has PAL/Mods and USA/Mods
with both vehicle samples already approved. Each run uses a private copy.
"""
import argparse
import json
import math
import os
from pathlib import Path
import re
import subprocess
import sys

from venice_vehicle_guards import copy_approved_mods, sha256


def measure(folder, car, target, region):
    log = (folder / "game.log").read_text(errors="replace")
    # The USA runtime omits the disc banner. Check the actual package region
    # and the selected installation as well as the PAL-only console output.
    package = folder / "Mods/Packages" / car
    manifest = json.loads((package / "mod.json").read_bytes())
    if ("native test floor ready" not in log or f"vehicle spawn: {car} parked " not in log
            or "vehicle spawn: entered oid=38546, driver=24" not in log
            or manifest["regions"] != [region] or ("disc: Europe" in log) != (region == "Europe")
            or "1130 frames: update " not in log):
        raise RuntimeError(f"Missing test floor, driver or expected edition in {folder}")
    positions, times = {}, {}
    for line in (folder / "frames.txt").read_text().splitlines():
        row = line.split()
        if row[0] == "F":
            tick = int(row[1])
            times[tick] = float(row[2])
        elif row[:3] == ["85", "38546", "00000000"]:
            positions[tick] = tuple(map(float, row[3:6]))

    def span(i, j):
        return math.dist(positions[i][:2], positions[j][:2])

    def speed(i, j):
        return .036 * span(i, j) / (times[j] - times[i])

    def heading(i, j):
        return math.atan2(positions[j][1] - positions[i][1], positions[j][0] - positions[i][0])

    # The last pre-brake sample is frame 869. Allow two ticks for the input
    # handoff and position sampling around the analytical v²/(2a) distance.
    settings = package / "files/vehicles.json"
    drive = json.loads(settings.read_bytes())["vehicles"][0]["drive"]
    rate = drive["brakeMps2"] * 100
    cruise = speed(850, 869)
    rest = next((i for i in range(871, 914) if speed(i, i + 4) < .2), None)
    distance = span(869, rest) if rest else None
    expected = (target / .036) ** 2 / (2 * rate)
    turn = abs(math.degrees(math.remainder(heading(1055, 1069) - heading(960, 974), math.tau)))
    heights = [positions[i][2] for i in range(760, 1120)]
    samples = [int(n) for n in re.findall(r"rccar3: 38546 mode 1 .*? wheels (\d+) heat", log)]
    checks = {
        "cruise": abs(cruise - target) < .5,
        "braking": distance is not None and abs(distance - expected) < target / .036 * (times[871] - times[869]),
        "holds after straight and turn": speed(912, 925) < .1 and speed(1112, 1128) < .1,
        "turn with steering input": 30 < turn < 120,
        "grounded": max(heights) - min(heights) < 2 and len(samples) >= 10 and min(samples) == 4
            and "mode 1 -> 4" not in log,
        "clean shutdown": f"sly-runtime: released {car}" in log and "vehicle spawn: exited" not in log
            and not any(s in log for s in ("quarantined", "guest rejected", "guest shutdown failed")),
    }
    return dict(passed=all(checks.values()), checks=checks, cruiseKmh=round(cruise, 2),
                stopSeconds=round(times[rest] - times[869], 3) if rest else None,
                stopCm=round(distance, 2) if distance is not None else None, brakeMps2=rate / 100,
                turnDegrees=round(turn, 2), zVariationCm=round(max(heights) - min(heights), 3),
                sampledWheelContacts=samples, wasmSha256=sha256(package / "binaries/main.wasm"))


def replay(args, edition, car, target):
    folder = args.output / edition / car
    library = folder / "Mods"
    data = args.installations / ("sly3-" + edition.lower())
    region = "Europe" if edition == "PAL" else "USA"
    disc = json.loads((data / "extraction_manifest.json").read_bytes())
    if disc["game"] != "sly3" or disc["region"] != region or not (data / disc["executable"]).is_file():
        raise RuntimeError(f"Expected extracted {edition} installation in {data}")
    folder.mkdir(parents=True)
    copy_approved_mods(args.qa / edition / "Mods", library)
    env = {k: v for k, v in os.environ.items() if not k.upper().startswith(("SLY", "SAFEHOUSE"))}
    env.update(dict.fromkeys(("USERPROFILE", "APPDATA", "LOCALAPPDATA", "TMP", "TEMP"), str(folder)))
    env.update(SDL_AUDIODRIVER="dummy", SLY2N_AUTOSAVEDIR=str(folder / "writes"),
               SAFEHOUSE_CRASH_DIR=str(folder / "crash"), SLY3_RCPRINT="1",
               SLY3_VEHICLE_SPAWN_TRACE="1", SLY3_DUMPOIDS=",24,38546,")
    # Brake by holding both pedals. Release, accelerate again, steer right,
    # centre the wheels and repeat the stop. No pose or speed overrides.
    choose = "RIGHT@285+2," if car == "canal-taxi" else ""
    press = (f"L3@280+3,R3@280+3,{choose}CROSS@290+2,LX=255@515+39,LY=201@515+24,TRIANGLE@565+2,"
             "CROSS@760+145,SQUARE@870+35,CROSS@930+175,LX=255@975+70,SQUARE@1070+35")
    command = [args.exe, "--data-dir", data, "--user-dir", folder, "--mods", library, "--headless",
               "--fixed-dt", "--mod-test-world", "--frames", "1130", "--press", press,
               "--frame-dump", "frames.txt"]
    (folder / "command.json").write_text(json.dumps(list(map(str, command)), indent=2))
    with (folder / "game.log").open("wb") as out, (folder / "stderr.log").open("wb") as err:
        subprocess.run(command, cwd=folder, env=env, stdout=out, stderr=err, check=True, timeout=420,
                       creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0))
    return measure(folder, car, target, region)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("exe", "installations", "qa", "output"):
        parser.add_argument(name, type=lambda s: Path(s).resolve())
    parser.add_argument("--edition", choices=("PAL", "USA"))
    args = parser.parse_args()
    args.output.mkdir(parents=True, exist_ok=False)
    report = {"exeSha256": sha256(args.exe), "runs": {}}
    for edition in [args.edition] if args.edition else ["PAL", "USA"]:
        library = args.qa / edition / "Mods"
        if library == args.output or library in args.output.parents:
            parser.error("Use an output directory outside the QA Mods folder")
        for car, target in (("canal-coupe", 40), ("canal-taxi", 32)):
            try:
                result = replay(args, edition, car, target)
            except (OSError, ValueError, RuntimeError, KeyError, subprocess.SubprocessError) as error:
                result = dict(passed=False, error=str(error))
            report["runs"][edition + "/" + car] = result
            print(edition, car, result, flush=True)
            (args.output / "report.json").write_text(json.dumps(report, indent=2))
    return 0 if all(row["passed"] for row in report["runs"].values()) else 1


if __name__ == "__main__":
    sys.exit(main())
