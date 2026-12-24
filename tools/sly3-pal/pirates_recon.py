"""PAL Pirates fixture from the palm trees to the complete disguise.

Move Sly between palms and bypass detection. The first lieutenant has to
follow the sounds himself. Keep Sly near the fleeing lieutenant throughout
the chase. The game resolves hits, takes and tasks.
"""

import argparse
import hashlib
import os
from pathlib import Path
import re
import subprocess
import tempfile

from replay import verify


ROUTE = """after-warp 0
wait 23
teleport -5262 10637 156 3.14
aim 38 -5447 10637 walk SQUARE@13+4,SQUARE@29+4
wait 330
teleport -6597 11236 943 3.14
aim 38 -6782 11236 walk SQUARE@13+4,SQUARE@29+4
wait 380
teleport -9207 10022 1238 3.14
aim 38 -9392 10022 walk SQUARE@13+4,SQUARE@29+4
wait 490
teleport -9722 6847 725 3.14
aim 38 -9907 6847 walk SQUARE@13+4,SQUARE@29+4
wait 520
teleport -10233 4675 167 3.14
aim 38 -10418 4675 walk SQUARE@13+4,SQUARE@29+4
wait 34
teleport -11730 2720 820 2.8
aim 42 -11912 2769 walk CIRCLE@20+3,CIRCLE@34+3
input 198 CIRCLE@5+4,SQUARE@25+3,CIRCLE@55+4,SQUARE@78+2
wait 345
input 198 CIRCLE@5+4,SQUARE@25+3,CIRCLE@55+4,SQUARE@78+2
wait 245
input 198 CIRCLE@5+4,SQUARE@25+3,CIRCLE@55+4,SQUARE@78+2
waittask 3858 2 850
wait 50
teleport -606 4845 1684
waittask 3867 1 1730
pocket 56253 760
waittask 3874 1 1160
wait 90
intovol 51425
waittask 3876 1 270
intovol 51428
waittask 3877 1 280
wait 505
tail 0x3A 46470 305 6200 549 3d lock until=3877
waittask 3889 1 1760
wait 50
"""


def check(lines):
    refused = "pocket 56253: take 0 refused by script"
    expected = (
        "flow: world 31 p_ext loaded",
        "task3: state 3858 -> 1",
        "interact 24 starts kind 5 on 36937",
        "trigger3: 51418 fires",
        "subtitle 4070:",
        "trigger3: 51419 fires",
        "hit: guard 46739 from 65334 filter 0x400",
        "exec 3862 [18] 2E prize",
        "interact 24 starts kind 12 on 50228",
        "exec 3862 [19] 39 remove",
        "task3: state 3858 -> 2 (state 1)",
        "task3: state 3863 -> 2 (state 1)",
        "trigger3: 51422 fires",
        "task3: state 3865 -> 2 (state 1)",
        "task3: state 3867 -> 1 (state 0)",
        refused, refused, refused,
        "exec 3869 [1] 3A x3A",
        "sceneoid 50233: groups 50234 shown",
        "pocket 56253: take 0 (prize 50233 x 1)",
        "interact 24 starts kind 12 on 50233",
        "task3: state 3867 -> 2 (state 1)",
        "task3: state 3870 -> 2 (state 1)",
        "task3: state 3872 -> 2 (state 1)",
        "task3: state 3874 -> 1 (state 0)",
        "trigger3: 51425 fires",
        "task3: state 3874 -> 2 (state 1)",
        "trigger3: 51428 fires",
        "task3: state 3876 -> 2 (state 1)",
        "task3: state 3877 -> 1 (state 0)",
        "exec 3883 [1] 39 remove",
        "exec 3883 [51] 76 cnstr",
        "task3: state 3877 -> 2 (state 1)",
        "task3: state 3885 -> 1 (state 0)",
        "exec 3887 [28] 2E prize",
        "interact 24 starts kind 12 on 50279",
        "task3: state 3885 -> 2 (state 1)",
        "task3: state 3888 -> 2 (state 1)",
        "task3: state 3889 -> 1 (state 0)",
        "subtitle 4047:",
    )
    # Strip the game clock and process-specific object address.
    events = (re.sub(r"^hit: t [0-9.]+ ", "hit: ", line) for line in lines)
    events = (re.sub(r"^sceneoid 50233 \S+:", "sceneoid 50233:", line) for line in events)
    verify(events, expected, strict_events=("pocket 56253: take ", "interact 24 starts kind 12 on "))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("exe", type=Path)
    parser.add_argument("data", type=Path)
    args = parser.parse_args()
    exe, data = args.exe.resolve(), args.data.resolve()
    if not (data / "SCES_534.09").is_file():
        parser.error("Expected extracted Sly 3 Europe data")
    print(f"PAL 31:3856, SHA256 {hashlib.sha256(exe.read_bytes()).hexdigest()}", flush=True)
    with tempfile.TemporaryDirectory(prefix="pirates-recon-") as directory:
        root = Path(directory)
        route = root / "test.route"
        route.write_text(ROUTE, encoding="ascii")
        env = {k: v for k, v in os.environ.items() if not k.startswith(("SLY", "SAFEHOUSE_"))}
        env.update(HOME=directory, XDG_CONFIG_HOME=directory, XDG_DATA_HOME=directory, XDG_CACHE_HOME=directory)
        env.update(LOCALAPPDATA=directory, APPDATA=directory, SDL_AUDIODRIVER="dummy",
                   SLY2N_AUTOSAVEDIR=str(root / "writes"), SAFEHOUSE_CRASH_DIR=str(root / "crash"),
                   SLY2N_ROUTE=f"{route}@0", SLY2N_RANDSEED="100", SLY2N_FASTDIALOG="1",
                   SLY2_LANGUAGE="dutch", SLY2N_TRANSLOG="1", SLY3_TASKPRINT="1", SLY3_SCPTPRINT="1",
                   SLY3_JOBENDPRINT="1", SLY3_TRIGPRINT="1", SLY2N_POCKETPRINT="1", SLY2N_INTERPRINT="1",
                   SLY2N_HITDEBUG="1", SLY2N_SCENEOID="50233", SLY2N_SUBPRINT="1",
                   SLY2N_UNSEEN="1")
        result = subprocess.run(
            [exe, "--data-dir", data, "--user-dir", root, "--frames", "13000", "--headless",
             "--fixed-dt", "--no-mod-packages", "--world", "31:3856", "--size", "640x480"],
            cwd=root, env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=180,
            text=True, errors="replace", check=True)
        check(result.stdout.splitlines())
    print("Passed PAL Pirates anchor, peg leg, chase, hat and complete disguise")


if __name__ == "__main__":
    main()
