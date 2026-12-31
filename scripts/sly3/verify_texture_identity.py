#!/usr/bin/env python3
"""Compare shader/frame/pass IDs in a full inventory with clean starts.

Runs a built Sly3-Release using your installed data, with an empty temporary
profile. The output contains aggregate counts. No game images are exported.
"""

import argparse
from collections import defaultdict
import os
from pathlib import Path
import re
import subprocess
import tempfile


WORLD_RANGE = range(40)  # Sly3-Release/game/sly3.h, including empty file keys
KEY = re.compile(rb"world +(\d+) +.* sector 0x[0-9a-fA-F]{6,8} cb 0x([0-9a-fA-F]{8}) id \d+( \(no file\))?")
LINE = re.compile(rb"texture-id (\d+) (-?\d+) (\d+) ([0-2]) (-?\d+) ([1-9]\d*x[1-9]\d*_[0-9a-f]{16}\.png)")


def capture(exe, data, cwd, *command):
    args = [exe, "--headless", "--data-dir", data, "--user-dir", cwd / "user",
            "--mods", cwd / "mods", "--no-mod-packages", *command]
    env = dict(os.environ, HOME=str(cwd), USERPROFILE=str(cwd), APPDATA=str(cwd),
               LOCALAPPDATA=str(cwd), SDL_AUDIODRIVER="dummy", SLY2N_HIDDENWINDOW="1",
               SLY2N_TEXCACHE="0", SLY2N_AUTOSAVEDIR=str(cwd / "writes"),
               SAFEHOUSE_CRASH_DIR=str(cwd / "crash"))
    # Explicit extra packages bypass --no-mod-packages. Keep the retail palette mode too.
    for key in ("SLY3_MOD_PACKAGE", "SLY3_2PTEXPASS1", "SLY3_3DDESAT", "SLY2_PS3WORLD"):
        env.pop(key, None)
    p = subprocess.run(args, cwd=cwd, env=env, stdout=subprocess.PIPE,
                       stderr=subprocess.PIPE, timeout=360)
    if p.returncode:
        raise RuntimeError(f"{' '.join(command)} failed ({p.returncode})\n"
                           + p.stderr[-500:].decode(errors="replace"))
    return p.stdout.splitlines()


def expected_worlds(exe, data, cwd):
    sizes = {}
    for line in capture(exe, data, cwd, "--list-keys"):
        # Also printed at startup: "world parts: ...".
        if not re.match(rb"world\s+[+-]?\d", line):
            continue
        match = KEY.fullmatch(line)
        if not match:
            raise ValueError(f"Malformed world key: {line[:120]!r}")
        index, size, missing = match.groups()
        index, size = int(index), int(size, 16)
        if index not in WORLD_RANGE or index in sizes or (size == 0) != bool(missing):
            raise ValueError(f"Invalid or duplicate world key {index}")
        sizes[index] = size
    absent = set(WORLD_RANGE) - sizes.keys()
    if absent or not any(sizes.values()):
        raise ValueError(f"Incomplete or empty world key table. Missing indices: {sorted(absent)}")
    return {i for i, size in sizes.items() if size > 0}


def verify_expected(batch, expected):
    missing = expected - batch.keys()
    extra = batch.keys() - expected
    empty = {i for i, records in batch.items() if not records}
    if missing or extra or empty:
        raise ValueError(f"Invalid texture inventory. Missing {sorted(missing)}, "
                         f"unexpected {sorted(extra)}, empty {sorted(empty)}")


def inventory(exe, data, world, cwd):
    result = defaultdict(dict)
    for line in capture(exe, data, cwd, "--texture-index", str(world)):
        if not line.lstrip().startswith(b"texture-id"):
            continue
        match = LINE.fullmatch(line)
        if not match or int(match[1]) not in WORLD_RANGE:
            raise ValueError(f"Malformed texture record for {world}")
        index, shader, frame, layer, bitmap, name = match.groups()
        key = (int(shader), int(frame), int(layer), int(bitmap))
        entries = result[int(index)]
        if entries.setdefault(key, name) != name:
            raise ValueError(f"Ambiguous texture in world {int(index)} at {key}")
    if not result:
        raise RuntimeError(f"No texture records for {world}")
    return dict(result)


def compare(batch, world, direct):
    if world not in batch or set(direct) != {world}:
        raise ValueError(f"Missing or unexpected world {world}")
    expected, actual = direct[world], batch[world]
    errors = [k for k in expected.keys() | actual.keys() if expected.get(k) != actual.get(k)]
    if errors:
        raise ValueError(f"World {world} has {len(errors)} mismatched bindings. "
                         f"First shader/frame/pass/bitmap {min(errors)}")
    return len(expected)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("game", type=Path)
    parser.add_argument("data", type=Path)
    parser.add_argument("--worlds", type=int, nargs="+", default=[23, 24, 25, 26, 31, 35, 38])
    parser.add_argument("--all", action="store_true", help="Compare every non-empty world")
    args = parser.parse_args()
    exe, data = args.game.resolve(strict=True), args.data.resolve(strict=True)
    with tempfile.TemporaryDirectory(prefix="sly3-texture-check-") as root:
        base = Path(root)
        def run(world):
            with tempfile.TemporaryDirectory(dir=base) as folder:
                return inventory(exe, data, world, Path(folder))
        with tempfile.TemporaryDirectory(dir=base) as folder:
            expected = expected_worlds(exe, data, Path(folder))
        batch = run("all")
        verify_expected(batch, expected)
        worlds = sorted(expected if args.all else set(args.worlds))
        if not set(worlds) <= expected:
            parser.error(f"No world file for {sorted(set(worlds) - expected)}")
        count = sum(compare(batch, i, run(i)) for i in worlds)
        print(f"Matched {count} bindings in {len(worlds)} worlds")


if __name__ == "__main__":
    main()
