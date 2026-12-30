"""Replay the three shipped behavior.2 examples with clean PAL and USA Test Worlds.

python -B addon_independence.py HOST CLI INSTALLATIONS SAMPLES NEW_OUTPUT [--render]
INSTALLATIONS contains sly3-pal and sly3-usa. SAMPLES is downloads/slyforge-sdk/samples.
Only trusted local packages are supported. No project build or existing profile is used.
"""
import argparse
from hashlib import sha256
import json
import math
import os
from pathlib import Path
import re
import runpy
from subprocess import TimeoutExpired
from zipfile import ZipFile

helpers = runpy.run_path(str(Path(__file__).resolve().parents[1] / "Test-BehaviorFailures.py"))
execute, digest = helpers["execute"], helpers["digest"]
JET, COUPE, TAXI = "outback-survey-jetpack", "canal-coupe", "canal-taxi"
CASES = {"none": (), "jetpack": (JET,), "coupe": (COUPE,), "taxi": (TAXI,), "all": (TAXI, JET, COUPE)}


def require(ok, message):
    if not ok:
        raise RuntimeError(message)


def install(cli, folder, archive, key, region, env):
    library = folder / "Mods"

    def run(action, *args):
        return json.loads(execute([cli, "library", action, *args], folder, key + "-" + action, env))

    info = run("inspect", archive)
    token = info["Digest"]
    require(info["Id"] == key and info["Abi"] == "behavior.2" and info["Regions"] == [region]
            and not info["Dependencies"] and not info["HasServices"], f"Unexpected package {info}")
    with ZipFile(archive) as z:
        runtime = json.loads(z.read("mod.json"))["runtime"]
        require(runtime["behavior"] == ("ability" if key == JET else "vehicle")
                and runtime["key"] == (key + ":ability" if key == JET else key), runtime)
        module = sha256(z.read(runtime["entrypoint"])).hexdigest()
    require(not run("install", library, archive, token)["Enabled"], "Unexpected automatic approval")
    row = run("enable", library, key, token)
    require(row["Enabled"] and row["ActiveRegions"] == [region] and not row["Diagnostics"]
            and row["Digest"] == token and digest(library / "Packages" / key / runtime["entrypoint"]) == module,
            f"Wrong approval or module for {key}")
    return dict(version=info["Version"], approval=token, wasm=module)


def motion(folder, has_jet, car, pedal):
    # Inactive clones can share the same OID after switching cars. The active
    # vehicle alone has a live update row, recorded as zero in the third column.
    sly, vehicle, times = {}, {}, {}
    for line in (folder / "frames.txt").read_text().splitlines():
        row = line.split()
        if row[0] == "F":
            frame = int(row[1])
            times[frame] = float(row[2])
        elif row[:2] == ["52", "24"]:
            sly[frame] = float(row[5])
        elif row[:3] == ["85", "38546", "00000000"]:
            require(frame not in vehicle, "Two vehicles active together")
            vehicle[frame] = tuple(map(float, row[3:5]))
    rise = sly[109] - sly[65]
    require(rise > 300 if has_jet else abs(rise) < 5, f"Unexpected rise after L1: {rise} cm")
    metrics = dict(riseCm=round(rise, 2))
    if car:
        def speed(start, end):
            return math.dist(vehicle[start], vehicle[end]) * .036 / (times[end] - times[start])

        before, cruise = speed(pedal - 12, pedal - 1), speed(pedal + 80, pedal + 99)
        expected = 40 if car == COUPE else 32
        require(before < 1 and abs(cruise - expected) < 1, f"{car} accelerated from {before} to {cruise} km/h")
        metrics.update(driven=car, beforeKmh=round(before, 2), cruiseKmh=round(cruise, 2))
    else:
        require(not vehicle, "Unexpected vehicle in control profile")
    return metrics


def replay(args, edition, case, enabled, archives):
    folder = args.output / edition / case
    library = folder / "Mods"
    library.mkdir(parents=True)
    data = args.installations / ("sly3-" + edition.lower())
    region = "Europe" if edition == "PAL" else "USA"
    disc = json.loads((data / "extraction_manifest.json").read_bytes())
    require(disc["game"] == "sly3" and disc["region"] == region and (data / disc["executable"]).is_file(), data)
    env = {k: v for k, v in os.environ.items() if not k.upper().startswith(("SLY", "SAFEHOUSE"))}
    env.update(dict.fromkeys(("USERPROFILE", "APPDATA", "LOCALAPPDATA", "TMP", "TEMP"), str(folder)))
    env.update(SDL_AUDIODRIVER="dummy", SLY2N_AUTOSAVEDIR=str(folder / "writes"),
               SAFEHOUSE_CRASH_DIR=str(folder / "crash"), SLY2N_GADGETPRINT="1",
               SLY3_VEHICLE_SPAWN_TRACE="1", SLY3_DUMPOIDS=",24,38546,")
    mods = {key: install(args.cli, folder, archives[key], key, region, env) for key in enabled}
    require(len({mod["wasm"] for mod in mods.values()}) == len(enabled), "Duplicate guest modules")

    cars = sorted(set(enabled) - {JET})
    switch = len(cars) == 2
    press = "L1@66+43,L3@280+3,R3@280+3"
    if cars:
        press += ",CROSS@290+2"
    if switch:
        press += ",L3@360+3,R3@360+3,DOWN@375+3,CROSS@390+3,L3@425+3,R3@425+3,RIGHT@440+3,CROSS@455+3"
    # Same approach delay after the final placement in all driving cases.
    offset = 165 if switch else 0
    pedal = 760 + offset
    if cars:
        press += (f",LX=255@{515 + offset}+39,LY=201@{515 + offset}+24,TRIANGLE@{565 + offset}+2"
                  f",CROSS@{pedal}+103,TRIANGLE@{pedal + 100}+2")
    frames = pedal + 260 if cars else 340
    cmd = [args.host, "--data-dir", data, "--user-dir", folder, "--mods", library, "--headless",
           "--fixed-dt", "--mod-test-world", "--frames", str(frames), "--press", press, "--frame-dump", "frames.txt"]
    if args.render:
        env["SLY2N_SHOTAT"] = "102,285,340,448,510,1005" if switch else "285,340,840" if cars else "102"
        cmd += ["--renderer", "vulkan", "--size", "1280x720", "--screenshot", "final.png"]
    (folder / "command.json").write_text(json.dumps(list(map(str, cmd)), indent=2))
    log = execute(cmd, folder, "game", env)
    live, done, _ = log.partition(f"{frames} frames: update ")
    require(done and "native test floor ready" in live and ("disc: Europe" in live) == (edition == "PAL"), folder)
    require(not re.search(r"quarantined|rejected|guest shutdown failed|sly-runtime: revoked|grant mismatch", log), folder)
    active = re.findall(r"sly-runtime: active (\S+) (\S+)", live)
    require(sorted(active) == sorted((k, row["version"]) for k, row in mods.items()), f"Wrong versions: {active}")
    require(sorted(re.findall(r"sly-runtime: released (\S+)", log)) == sorted(enabled), "Wrong release set")
    counts = re.findall(r"sly-runtime: (ability|vehicle): (\d+) behavior frame responses", log)
    roles = sorted("ability" if key == JET else "vehicle" for key in enabled)
    require(sorted(kind for kind, n in counts) == roles and all(int(n) for kind, n in counts), counts)
    for action in ("start", "stop"):
        require(live.count(f"jetpack: {action} {JET}:ability ") == int(JET in enabled), action)
    focus = re.findall(r"guest garage: focus id=(\S+) index=(\d+) total=(\d+)", live)
    expected = [COUPE, COUPE, COUPE, TAXI] if switch else cars
    require(focus == [(key, str(cars.index(key) + 1), str(len(cars))) for key in expected], focus)
    events = re.findall(r"vehicle spawn: (\S+) (parked|despawned) oid=38546", live)
    require(events == ([(COUPE, "parked"), (COUPE, "despawned")] if switch else [])
            + [(key, "parked") for key in cars[-1:]], events)
    for event in ("entered oid=38546, driver=24", "exited oid=38546, restored=24"):
        require(live.count("vehicle spawn: " + event) == int(bool(cars)), f"Unexpected {event}")
    metrics = motion(folder, JET in enabled, cars[-1] if cars else None, pedal)
    captures = sorted(p.name for p in folder.glob("frame_*.png"))
    if args.render:
        for n in env["SLY2N_SHOTAT"].split(","):
            require(any(f.startswith(f"frame_{int(n):06d}_") for f in captures), f"Missing capture {n}")
    return dict(disc=disc["disc"], mods=mods, counts=counts, focus=focus, events=events, captures=captures, **metrics)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("host", "cli", "installations", "samples", "output"):
        parser.add_argument(name, type=lambda s: Path(s).resolve())
    parser.add_argument("--render", action="store_true", help="Capture flight, garages and driving with Vulkan")
    args = parser.parse_args()
    args.output.mkdir(parents=True)
    archives = {edition: {key: args.samples / ("jetpack" if key == JET else key) / edition / "dist" / (key + ".sly3mod")
                          for key in (JET, COUPE, TAXI)} for edition in ("PAL", "USA")}
    files = [args.host, args.cli] + [path for group in archives.values() for path in group.values()]
    inputs = {str(p): digest(p) for p in files}
    results = {}
    for edition, packages in archives.items():
        for case, enabled in CASES.items():
            name = edition + "/" + case
            try:
                row = replay(args, edition, case, enabled, packages)
                print("PASS", name, row["riseCm"], "cm L1,", row.get("cruiseKmh", "-"), "km/h", flush=True)
            except (OSError, RuntimeError, ValueError, KeyError, TimeoutExpired) as error:
                row = dict(error=str(error))
                print("FAIL", name, error, flush=True)
            results[name] = row
            (args.output / "report.json").write_text(json.dumps(dict(inputs=inputs, cases=results), indent=2))
    require(inputs == {str(p): digest(p) for p in files}, "An input changed during replay")
    require(not any("error" in row for row in results.values()), "See report.json for failed cases")


if __name__ == "__main__":
    main()
