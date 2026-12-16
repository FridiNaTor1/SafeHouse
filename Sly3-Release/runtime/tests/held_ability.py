"""Reproduce a late held-ability check with the three behavior.2 examples.

python -B held_ability.py HOST CLI INSTALLATIONS SAMPLES NEW_OUTPUT [--edition USA]

Windows only. Use a fresh output directory and a lightly loaded machine.
The host meters wall time inside each guest call. A small pipe and a delayed
log reader deliberately stall one or two reservoir calls past the normal
2 ms budget, with fixed simulation time. Unrelated stalls can also exhaust
the budget and fail this probe. The host_test.cpp fake clock covers the
same scheduling decisions deterministically. No game hooks or profile edits
are required. Only a temporary copy of the jetpack project is instrumented.
"""
import argparse
from concurrent.futures import ThreadPoolExecutor
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import time

from addon_independence import CASES, JET, digest, execute, install, require


def environment(folder):
    env = {k: v for k, v in os.environ.items() if not k.upper().startswith(("SLY", "SAFEHOUSE"))}
    env.update(dict.fromkeys(("USERPROFILE", "APPDATA", "LOCALAPPDATA", "TMP", "TEMP"), str(folder)))
    env.update(SDL_AUDIODRIVER="dummy", SLY2N_AUTOSAVEDIR=str(folder / "writes"),
               SAFEHOUSE_CRASH_DIR=str(folder / "crash"), SLY2N_GADGETPRINT="1", SLY3_DUMPOIDS=",24,38546,")
    return env


def prepare(args, root, edition, region):
    folder = root / "jetpack"
    shutil.copytree(args.samples / "jetpack" / edition, folder, ignore=shutil.ignore_patterns("dist"))
    path = folder / "src/main.cpp"
    source = path.read_text(encoding="utf-8")
    burn = "            out.fuel -= in.burnRate * dt;"
    require(source.count(burn) == 1, "Expected the shipped jetpack fuel calculation")
    # Keep a suffix longer than the pipe after each marker. The guest cannot
    # return from writing that log line until the reader drains the suffix.
    markers = """
            static unsigned ticks;
            if (dt > 0 && ++ticks == 20) sly::log(SLY_LOG_INFO, "Probe-A held sample 20 waiting on a slow log sink");
            if (dt > 0 && ticks == 21) sly::log(SLY_LOG_INFO, "Probe-B held sample 21 waiting on a slow log sink");
"""
    path.write_text(source.replace(burn, markers + burn), encoding="utf-8")
    project, = folder.glob("*.slyn")
    env = environment(root)
    execute([args.cli, "build", project], root, "build", env)
    (root / "Mods").mkdir()
    packages = {}
    for key in CASES["all"]:
        project = folder if key == JET else args.samples / key / edition
        packages[key] = install(args.cli, root, project / "dist" / (key + ".sly3mod"), key, region, env)
    return packages


def read_log(reader, count):
    data = bytearray()
    delays = []
    while chunk := reader.read(16):
        data.extend(chunk)
        if len(delays) < count and data.count(b"Probe-") > len(delays):
            start = time.perf_counter()
            time.sleep(.012)
            delays.append(round(1000 * (time.perf_counter() - start), 3))
    return data, delays


def replay(host, data, root, name, count, held):
    import _winapi
    import msvcrt

    folder = root / name
    mods = folder / "Mods"
    shutil.copytree(root / "Mods", mods)
    args = [host, "--data-dir", data, "--user-dir", folder, "--mods", mods, "--headless",
            "--fixed-dt", "--mod-test-world", "--frames", "155", "--press", f"L1@66+{held}",
            "--frame-dump", "frames.txt"]
    (folder / "command.json").write_text(json.dumps(list(map(str, args)), indent=2))
    r, w = _winapi.CreatePipe(None, 16)
    with os.fdopen(msvcrt.open_osfhandle(r, os.O_RDONLY | os.O_BINARY), "rb", buffering=0) as reader:
        with ThreadPoolExecutor(max_workers=1) as pool:
            output = pool.submit(read_log, reader, count)
            with os.fdopen(msvcrt.open_osfhandle(w, os.O_WRONLY | os.O_BINARY), "wb", buffering=0) as err:
                with (folder / "game.log").open("wb") as stream:
                    game = subprocess.run(args, cwd=folder, env=environment(folder), stdout=stream, stderr=err,
                                          creationflags=subprocess.CREATE_NO_WINDOW, timeout=180)
            stderr, delays = output.result()
    (folder / "stderr.log").write_bytes(stderr)
    log = (folder / "game.log").read_text(encoding="utf-8", errors="replace") + stderr.decode(errors="replace")
    require(game.returncode == 0 and "quarantined" not in log and "native test floor ready" in log, folder)
    require(sorted(re.findall(r"sly-runtime: active (\S+)", log)) == sorted(CASES["all"]), folder)
    require(len(delays) == count and all(ms > 2 for ms in delays), f"Missing overrun in {folder}")
    stops = re.findall(r"jetpack: stop .*?fuel=([\d.]+) heat=([\d.]+) z=([\d.]+)", log)
    require(log.count("jetpack: start ") == len(stops) == 1, f"Unexpected activation count in {folder}")
    z = {}
    for line in (folder / "frames.txt").read_text().splitlines():
        row = line.split()
        if row[0] == "F":
            tick = int(row[1])
        elif row[:2] == ["52", "24"]:
            z[tick] = float(row[5])
    fuel, heat, stop_height = map(float, stops[0])
    return dict(delaysMs=delays, fuel=fuel, heat=heat, stopCm=stop_height, riseCm=round(z[109]-z[65], 3),
                heightsCm=[z[i] for i in range(86, 110)])


def check(cases):
    normal, once, twice, release = (cases[name] for name in ("normal", "once", "twice", "release"))
    # One missing thrust step loses a little height. The next step must
    # resume a continuous hold, with normal fuel consumption and no replay.
    require(normal["riseCm"] > 450 and 0 < normal["riseCm"] - once["riseCm"] < 2, cases)
    require(once["fuel"] == normal["fuel"] and once["heat"] == normal["heat"], cases)
    require(once["heightsCm"][1] == release["heightsCm"][1] < normal["heightsCm"][1], cases)
    require(once["heightsCm"][2] > release["heightsCm"][2], cases)
    # Releasing L1 at the first missed check ends the action immediately.
    # Holding through a second miss ends it with no extra propulsion.
    require(release["stopCm"] == round(release["heightsCm"][0], 2), release)
    require(twice["stopCm"] == round(twice["heightsCm"][1], 2), twice)
    require(twice["heightsCm"] == release["heightsCm"] and twice["fuel"] < release["fuel"], cases)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("host", "cli", "installations", "samples", "output"):
        parser.add_argument(name, type=lambda s: Path(s).resolve())
    parser.add_argument("--edition", choices=("USA", "PAL"))
    args = parser.parse_args()
    if os.name != "nt":
        parser.error("This probe needs Windows anonymous pipe sizing")
    args.output.mkdir(parents=True)
    report = {"host": digest(args.host), "cli": digest(args.cli), "runs": {}}
    for edition in [args.edition] if args.edition else ("PAL", "USA"):
        root = args.output / edition
        data = args.installations / ("sly3-" + edition.lower())
        region = "Europe" if edition == "PAL" else "USA"
        disc = json.loads((data / "extraction_manifest.json").read_bytes())
        require(disc["game"] == "sly3" and disc["region"] == region, data)
        packages = prepare(args, root, edition, region)
        cases = {}
        report["runs"][edition] = dict(packages=packages, cases=cases)
        for name, count, held in (("normal", 0, 43), ("once", 1, 43), ("twice", 2, 43), ("release", 1, 20)):
            cases[name] = replay(args.host, data, root, name, count, held)
            print(edition, name, cases[name]["riseCm"], "cm", flush=True)
            (args.output / "report.json").write_text(json.dumps(report, indent=2))
        check(cases)
        print("PASS", edition, flush=True)


if __name__ == "__main__":
    main()
