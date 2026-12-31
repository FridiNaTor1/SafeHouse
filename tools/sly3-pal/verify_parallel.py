"""Run independent PAL replays concurrently. Each verifier owns its test profile."""

import argparse
from concurrent.futures import ThreadPoolExecutor, as_completed
import hashlib
import os
from pathlib import Path
import runpy
import subprocess
import sys
import time


HERE = Path(__file__).resolve().parent


def checkpoints():
    for name in ("cellar-switches", "venice-photo-retry", "octavio-chase", "octavio-tar",
                 "outback-croc", "outback-bar", "bar-assists", "quarry-tires", "quarry-aim",
                 "outback-river", "outback-gyrocopter", "outback-darts", "outback-truck",
                 "outback-truck-climb", "outback-rings", "outback-fall"):
        script = "outback_bar" if name == "bar-assists" else name.replace("-", "_")
        args = [] if name in ("outback-croc", "outback-fall") else [name]
        yield name, [HERE / (script + ".py"), *args]
    for name in ("venice-sign", "venice-pole", "venice-lamp"):
        yield name, [HERE / "venice_sign.py", name]
    for name in ("windmill-four-retry", "webcam-retry"):
        yield name, [HERE / "check_hack_retry.py", name]
    for name in ("hotel-helmet", "hotel-roster"):
        yield name, [HERE.parent / "sly3-holland/check-hotel.py", name]
    for name in ("hotel", "muggshot", "airships", "rc-defense", "wolf-only",
                 "windmills", "ceiling", "rc-only", "rowboat", "first-airship"):
        yield name, [HERE.parent / "sly3-holland/verify-holland.py", "--" + name]
    for chapter in ("china", "pirates", "kaine"):
        script = HERE.parent / f"sly3-{chapter}/verify-{chapter}.py"
        for name in runpy.run_path(str(script))["SCENARIOS"]:
            # Credits need a graphics context. Two Gauntlet routes need a local save.
            if chapter == "kaine" and name in ("credits", "gauntlet-sixth", "gauntlet-eighth"):
                continue
            yield f"{chapter}/{name}", [script, name]


def main():
    cases = dict(checkpoints())
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("exe", type=Path)
    parser.add_argument("data", type=Path)
    parser.add_argument("cases", nargs="+", choices=[*cases, "all"])
    parser.add_argument("--workers", type=int, choices=range(1, 4), default=2)
    args = parser.parse_args()
    exe, data = args.exe.resolve(), args.data.resolve()
    if not exe.is_file() or not (data / "SCES_534.09").is_file() or (data / "SCUS_974.64").exists():
        parser.error("Provide the game executable and an isolated PAL installation")
    if "all" in args.cases and len(args.cases) != 1:
        parser.error("Use all by itself or select individual cases")
    names = list(cases) if args.cases == ["all"] else list(dict.fromkeys(args.cases))
    env = {k: v for k, v in os.environ.items() if not k.startswith(("SLY", "SAFEHOUSE_"))}
    print(f"PAL {len(names)} checkpoints, SHA256 {hashlib.sha256(exe.read_bytes()).hexdigest()}", flush=True)

    def run(name):
        script, *flags = cases[name]
        start = time.monotonic()
        result = subprocess.run([sys.executable, "-B", script, exe, data, *flags],
                                env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                                text=True, errors="replace")
        return result, time.monotonic() - start

    start = time.monotonic()
    failed = []
    with ThreadPoolExecutor(max_workers=args.workers) as pool:
        jobs = {pool.submit(run, name): name for name in names}
        for job in as_completed(jobs):
            name = jobs[job]
            result, elapsed = job.result()
            if result.returncode:
                failed.append(name)
            print(f"{'FAIL' if result.returncode else 'PASS'} {name} {elapsed:.1f}s", flush=True)
            if result.returncode:
                print(result.stdout.rstrip(), flush=True)
    print(f"{len(names) - len(failed)}/{len(names)} passed in {time.monotonic() - start:.1f}s")
    if failed:
        print("Retry cases", *failed)
    return int(bool(failed))


if __name__ == "__main__":
    sys.exit(main())
