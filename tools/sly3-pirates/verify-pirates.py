"""Run a PAL Pirates controller replay in a clean temporary profile."""

import argparse
import hashlib
import os
from pathlib import Path
import re
import subprocess
import tempfile


HERE = Path(__file__).resolve().parent
SEA = "flow: world 32 p_at_sea loaded "
DECK = (
    SEA,
    "task3: state 4121 -> 2 (state 1)",
    "task3: state 4123 -> 1 (state 0)",
    "route: step 1's script 4122 command 29 ran ",
    "interact 24 uses 44938 (cid 0x21)",
    "ship3: 44092/0 broadside 0 by its user 24's cannon 44908/",
    *("ship3: 44092/0 fires side 0 from 44908 at 19322 " for _ in range(6)),
)

DIVE = (
    "flow: world 33 p_dive loaded ",
    "task3: state 4116 -> 1 (state 0)",
    *(f"dive3: creature 54519 state {state} -> 4 (hp -10," for state in (1, 3, 1, 2, 2)),
    "task3: state 4116 -> 2 (state 1)",
    "task3: state 4118 -> 1 (state 0)",
    "exec 4119 [5] 1E chkptasks",
    "task3: state 4118 -> 2 (state 1)",
    "jobend3: job 4101 state 1 ",
    "jobend3: job 4101 state 8 ",
    "flow: transition to world 32 requested (point 51411,",
    "flow: world 32 p_at_sea loaded ",
    "task3: state 4118 -> 3 (state -1)",
)

EXT_SAIL = (
    "flow: world 31 p_ext loaded ",
    "task3: state 4005 -> 2 (state 1)",
    "task3: state 4010 -> 1 (state 0)",
    "route: sail 51544 (found) from 24: ok 1 ",
    "route: step 2's sail to 51544 arrived:",
    "exec 4011 [4] 1E chkptasks",
    "task3: state 4010 -> 2 (state 1)",
    "task3: state 4012 -> 1 (state 0)",
    "exec 4011 [5] 68 exit",
    "flow: transition to world 32 requested (point 50690,",
    SEA,
    "task3: state 4012 -> 2 (state 1)",
    "task3: state 4014 -> 1 (state 0)",
)

DIVE_INTRO = (
    SEA,
    "exec 4105 [76] 1E chkptasks",
    "task3: state 4102 -> 2 (state 1)",
    "task3: state 4107 -> 1 (state 0)",
    "exec 4105 [77] 68 exit",
    "flow: transition to world 33 requested (point 16487,",
    "flow: world 33 p_dive loaded ",
    "exec 4108 [7] 1E chkptasks",
    "task3: state 4107 -> 2 (state 1)",
    "task3: state 4109 -> 1 (state 0)",
)

# A failed attempt is required here only. The retry must unlock the next objective.
WATER_RECOVERY = (
    "flow: world 31 p_ext loaded ",
    "task3: state 4062 -> 1 (state 0)",
    *("damage state 26: -1 -> 3 " for _ in range(3)),
    "damage state 26: -1 -> 10 ",
    "death: actor 26 (cid 0x35) sub 10 count 0 current player 26 ",
    "jobend3: job 4038 state 9 ",
    "flow: transition to world 31 requested (point 424,",
    "jobend3: job 4038 state 8 ",
    "flow: world 31 p_ext reset in place ",
    "jobend3: job 4038 state 0 ",
    "task3: state 4062 -> 2 (state 1)",
    "task3: state 4064 -> 1 (state 0)",
)

RINGS = (
    "flow: world 33 p_dive loaded ",
    "task3: state 4107 -> 2 (state 1)",
    "task3: state 4109 -> 1 (state 0)",
    *(f"event 5 of {oid} " for _ in range(6) for oid in (54398, 54732)),
    "task3: state 4109 -> 2 (state 1)",
    "task3: state 4112 -> 1 (state 0)",
    "task3: activate 4112 -> 4 ",
    "exec 4113 [1] 52 dialog",
    "event 5 of 54373 ",
    "event 5 of 54373 ",
    "task3: state 4112 -> 2 (state 1)",
    "task3: state 4116 -> 1 (state 0)",
    "task3: activate 4116 -> 4 ",
    "exec 4117 [14] 60 hint",
)

# The final dialogue starts after the encounter. Do not count this as a combat replay.
SQUID_ENDING = (
    SEA,
    "task3: state 4096 -> 1 (state 0)",
    "exec 4097 [156] 52 dialog",
    "exec 4097 [167] 1E chkptasks",
    "task3: state 4096 -> 2 (state 1)",
    "jobend3: job 4071 state 1 ",
    "task3: state 4096 -> 3 (state 2)",
    "jobend3: job 4071 state 2 ",
    "jobend3: job 4071 state 0 ",
)

# Checkpoint, frame budget, trace flags, ordered proof.
SCENARIOS = {
    "squid-ending": ("32:4096", 4100, {}, SQUID_ENDING),
    "rings": ("33:4107", 16550, dict(SLY2N_EVENTPRINT="2", SLY2_LANGUAGE="dutch"), RINGS),
    "water-recovery": ("31:4062", 1650, dict(SLY3_DEATHPRINT="1", SLY2N_DMGSTATE="1"), WATER_RECOVERY),
    "dive-intro": ("32:4102", 4230, {}, DIVE_INTRO),
    "ext-sail": ("31:4005", 6000, dict(SLY2_LANGUAGE="dutch"), EXT_SAIL),
    "dive": ("33:4116", 7200, dict(SLY3_DIVEPRINT="1", SLY2_LANGUAGE="dutch"), DIVE),
    "deck": ("32:4121", 1500, dict(SLY3_SHIPPRINT="2", SLY2N_INTERPRINT="1"), DECK),
}


def check_inputs(route):
    # The legacy broadside step can reposition Sly. Only allow normal input and synchronization.
    allowed = {"wait", "waitcmd", "waittask", "waitpo", "input", "chase", "aim", "move", "look", "sail"}
    steps = [line.split() for line in route.splitlines() if line.strip() and not line.lstrip().startswith("#")]
    if not steps or steps[0] != ["after-warp", "0"]:
        raise ValueError("Missing checkpoint start")
    for step in steps[1:]:
        if step[0] not in allowed:
            raise ValueError(f"Unexpected route command {step[0]}")


def verify(lines, expected):
    pending = iter(("disc: Europe v1.00 (SCES-53409)", "save: none", *expected, "route: completed at frame "))
    goal = next(pending)
    loaded = False
    for line in lines:
        if line.startswith("route:") and re.search(r"fail|timeout|unknown|invalid|broadside", line):
            raise ValueError(line.strip())
        if ("reset in place" in line or re.match(r"jobend3: job \d+ state [5-9] ", line)) and not (
                goal and line.startswith(goal)):
            raise ValueError(line.strip())
        event = re.sub(r"^interact t [0-9.]+: ", "interact ", line)
        event = re.sub(r"^scpt3: frame \d+ ", "", event)
        if expected is RINGS and event.startswith(("event 5 of 54398 ", "event 5 of 54732 ", "event 5 of 54373 ")):
            if not goal or not event.startswith(goal):
                raise ValueError(f"Unexpected pickup or delivery: {line.strip()}")
        if goal and event.startswith(goal):
            loaded |= event.startswith("flow: world ")
            goal = next(pending, None)
        elif line.startswith("flow: world ") or (loaded and line.startswith("flow: transition to world ")):
            raise ValueError(f"Unexpected world change: {line.strip()}")
    if goal:
        raise ValueError(f"Missing event: {goal}")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("exe", type=Path)
    parser.add_argument("data", type=Path)
    parser.add_argument("scenario", choices=SCENARIOS)
    args = parser.parse_args()
    exe, data = args.exe.resolve(), args.data.resolve()
    if not (data / "SCES_534.09").is_file():
        parser.error("Expected extracted Sly 3 Europe data")
    checkpoint, frames, flags, expected = SCENARIOS[args.scenario]
    route = HERE / f"{args.scenario}.route"
    check_inputs(route.read_text(encoding="utf-8"))
    print(f"PAL {checkpoint}, SHA256 {hashlib.sha256(exe.read_bytes()).hexdigest()}", flush=True)
    with tempfile.TemporaryDirectory(prefix="sly3-pirates-") as directory:
        root = Path(directory)
        env = {k: v for k, v in os.environ.items() if not k.startswith(("SLY", "SAFEHOUSE_"))}
        env.update(LOCALAPPDATA=directory, APPDATA=directory, SDL_AUDIODRIVER="dummy",
                   SLY2N_ROUTE=f"{route}@0", SLY2N_RANDSEED="100", SLY2N_FASTDIALOG="1",
                   SLY2N_TRANSLOG="1", SLY3_TASKPRINT="1", SLY3_SCPTPRINT="1", SLY3_JOBENDPRINT="1",
                   SLY2N_AUTOSAVEDIR=str(root / "writes"), SAFEHOUSE_CRASH_DIR=str(root / "crash"), **flags)
        cmd = [exe, "--data-dir", data, "--user-dir", root, "--frames", str(frames),
               "--headless", "--fixed-dt", "--no-mod-packages", "--world", checkpoint]
        # Reproduce the seed settings and viewport used to record the underwater pickups.
        if args.scenario == "rings":
            env.pop("SLY2N_RANDSEED")
            cmd.extend(["--size", "800x450"])
        with subprocess.Popen(cmd, cwd=root, env=env, stdout=subprocess.PIPE,
                              stderr=subprocess.STDOUT, text=True, errors="replace") as game:
            try:
                verify(game.stdout, expected)
            except BaseException:
                game.kill()
                raise
            if game.wait():
                raise SystemExit(f"Game exited with code {game.returncode}")
    print(f"Passed PAL {args.scenario} from {checkpoint}")


if __name__ == "__main__":
    main()
