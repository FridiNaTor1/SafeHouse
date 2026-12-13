"""Replay a PAL China mission from its original checkpoint using controller inputs."""

import argparse
import hashlib
import os
from pathlib import Path
import re
import subprocess
import tempfile


HERE = Path(__file__).resolve().parent
APARTMENT = (
    "flow: world 23 c_ext loaded ",
    "task3: state 3632 -> 1 (state 0)",
    "task3: state 3632 -> 2 (state 1)",
    "exec 3633 [50] 68 exit",
    "flow: transition to world 27 requested (point 68026,",
    "flow: world 27 c_apt loaded ",
    "choices (title 3451):",
    "choices (title 3452): 3453 3458 3461",
    "exec 3636 [108] ",
    "task3: state 3635 -> 2 (state 1)",
    "task3: state 3637 -> 1 (state 0)",
    "exec 3636 [139] 68 exit",
    "flow: transition to world 23 requested (point 69199,",
    "flow: world 23 c_ext loaded ",
    "task3: state 3637 -> 2 (state 1)",
    "task3: state 3640 -> 1 (state 0)",
)
TSAO = (
    "flow: world 26 c_forest loaded ",
    "task3: state 3617 -> 2 (state 1)",
    "task3: state 3620 -> 1 (state 0)",
    "hit3: guard 68943 hp 290/300 ",
    "hit3: guard 68943 hp 0/300 ",
    "task3: state 3620 -> 2 (state 1)",
    "task3: state 3622 -> 1 (state 0)",
    "task3: state 3622 -> 2 (state 1)",
    "jobend3: job 3584 state 1 ",
    "task3: state 3622 -> 3 (state 2)",
    "jobend3: job 3584 state 8 ",
    "flow: transition to world 23 requested (point 424,",
    "flow: world 23 c_ext loaded ",
    "task3: state 3622 -> 3 (state -1)",
    "task3: state 3628 -> 1 (state -1)",
)
PRINCE = (
    "flow: world 29 c_hall_b loaded ",
    "task3: state 3489 -> 2 (state 1)",
    "task3: state 3491 -> 2 (state 1)",
    "7 -> 8 target 68591 ",
    "task3: state 3492 -> 2 (state 1)",
    "7 -> 8 target 68592 ",
    "task3: state 3495 -> 2 (state 1)",
    "7 -> 8 target 68593 ",
    "task3: state 3498 -> 2 (state 1)",
    "task3: state 3501 -> 2 (state 1)",
    "task3: state 3503 -> 2 (state 1)",
    "task3: state 3506 -> 2 (state 1)",
    "jobend3: job 3449 state 1 ",
    "task3: state 3506 -> 3 (state 2)",
    "jobend3: job 3449 state 8 ",
    "flow: transition to world 23 requested (point 70152,",
    "flow: world 23 c_ext loaded ",
    "task3: state 3537 -> 1 (state 0)",
)
BRIDE = (
    "flow: world 29 c_hall_b loaded ",
    "task3: state 3781 -> 1 (state 0)",
    "task3: state 3781 -> 2 (state 1)",
    "task3: state 3788 -> 1 (state 0)",
    "flow: transition to world 23 requested (point 69980,",
    "flow: world 23 c_ext loaded ",
    "task3: state 3788 -> 1 (state -1)",
)
DOOR = (
    "flow: world 30 c_tilt_hall loaded ",
    "task3: state 3714 -> 1 (state 0)",
    "exec 3715 [6] 52 dialog",
    "task3: state 3714 -> 2 (state 1)",
    "task3: state 3716 -> 1 (state 0)",
    "exec 3718 [37] 0C blockC",
    "pathstep: actor 31 done 1 ",
    "exec 3718 [35] ",
    "player 0's character -> 38546",
    "exec 3718 [126] 60 hint",
    "rccar3: 38546 mode 1 drive 900 "
)
TRAPDOOR = (
    "flow: world 30 c_tilt_hall loaded ",
    "task3: state 3758 -> 1 (state 0)",
    "exec 3759 [25] 15 vcall15",
    "exec 3760 [34] 56 releasefx",
    "exec 3759 [64] 19 dock",
    "exec 3759 [70] 52 dialog",
    "exec 3759 [71] 17 startscpt",
    "exec 3760 [34] 56 releasefx",
    "exec 3759 [123] 1E chkptasks",
    "task3: state 3758 -> 2 (state 1)",
    "task3: state 3761 -> 1 (state 0)",
    "exec 3759 [125] 68 exit",
    "flow: transition to world 23 requested (point 69858,",
    "flow: world 23 c_ext loaded ",
    "task3: state 3758 -> 2 (state -1)",
    "task3: state 3761 -> 1 (state -1)",
)
VASES = (
    "flow: world 29 c_hall_b loaded ",
    "task3: state 3766 -> 1 (state 0)",
    "task3: state 3766 -> 2 (state 1)",
    "task3: state 3768 -> 1 (state 0)",
    *(event for cmd in (8, 15, 22, 29, 36, 43, 51, 58, 65, 72, 79, 86, 93, 100, 107, 114)
      for event in (f"exec 3773 [{cmd}] 19 dock", "interact 24 uses 68934 (cid 0x21)")),
    "exec 3773 [115] 1F x1F",
    "exec 3773 [145] 1E chkptasks",
    "task3: state 3768 -> 2 (state 1)",
    "task3: state 3775 -> 1 (state 0)",
    "exec 3773 [147] 68 exit",
    "flow: transition to world 23 requested (point 69931,",
    "flow: world 23 c_ext loaded ",
    "task3: state 3768 -> 2 (state -1)",
    "task3: state 3775 -> 1 (state -1)",
)
# Green key transfer from Bentley's ship to the matching receiver.
KEY = (
    "optwatch: bif 111 option 2311 of 68937: ",
    "optwatch: bif 111 option 2311 of 74254: ",
    "optwatch: bif 111 option 2312 of 74269: 76132",
    "optwatch: bif 111 option 2312 of 74254: 76132",
    "optwatch: bif 111 option 2313 of 74269: ",
    "task3: broadcast 0x1D object 74254 ",
)
WEBCAM = (
    "flow: world 28 c_hall_a loaded ",
    "task3: state 3578 -> 1 (state -1)",
    *(("task3: broadcast 0x4B object 78460 ",) * 3),
    *(("task3: broadcast 0x10 object 74216 ",) * 2),
    "task3: broadcast 0x10 object 78387 ",
    *KEY,
    "task3: broadcast 0x10 object 78387 ",
    *KEY,
    *(("task3: broadcast 0x10 object 78467 ",) * 2),
    *(("task3: broadcast 0x10 object 78387 ",) * 2),
    *KEY,
    *KEY,
    "task3: state 3578 -> 2 (state 1)",
    "task3: state 3581 -> 1 (state 0)",
    "task3: state 3581 -> 2 (state 1)",
    "jobend3: job 3540 state 1 ",
    "task3: state 3581 -> 3 (state 2)",
    "jobend3: job 3540 state 8 ",
    "flow: transition to world 23 requested (point 70153,",
    "flow: world 23 c_ext loaded ",
    "task3: state 3581 -> 3 (state -1)",
)

SCENARIOS = {
    "webcam": ("28:3578", 7500, WEBCAM),
    "vases": ("29:3766", 6200, VASES),
    "trapdoor": ("30:3758", 5100, TRAPDOOR),
    "door": ("30:3714", 3495, DOOR),
    "apartment": ("23:3632", 9800, APARTMENT),
    "tsao": ("26:3617", 8200, TSAO),
    "prince": ("29:3489", 5600, PRINCE),
    "bride": ("29:3781", 6800, BRIDE),
}


def verify(lines, expected):
    pending = iter(("disc: Europe v1.00 (SCES-53409)", "save: none", *expected, "route: completed at frame "))
    goal = next(pending)
    entered = False
    for line in lines:
        if line.startswith("route:") and re.search(r"fail|timeout|unknown|invalid", line):
            raise ValueError(line.strip())
        # Success can request state 8 after the stamp and commit. Reject any other restart.
        if "reset in place" in line or (re.match(r"jobend3: job \d+ state [5-9] ", line)
                                        and not (goal and line.startswith(goal))):
            raise ValueError(line.strip())
        event = re.sub(r"^scpt3: frame \d+ ", "", line)
        event = re.sub(r"^interact t [0-9.]+: ", "interact ", event)
        event = re.sub(r"^photo 24: frame \d+ t [0-9.]+ ", "", event)
        event = re.sub(r"^(pathstep: actor 31 )t [0-9.]+ ", r"\1", event)
        if goal and event.startswith(goal):
            entered |= goal.startswith("flow: world ")
            goal = next(pending, None)
        elif line.startswith("flow: world ") or (entered and line.startswith("flow: transition to world ")):
            raise ValueError(f"Unexpected world change: {line.strip()}")
    if goal:
        raise ValueError(f"Missing event: {goal}")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("exe", type=Path)
    parser.add_argument("data", type=Path)
    parser.add_argument("scenario", choices=SCENARIOS)
    args = parser.parse_args()
    exe = args.exe.resolve(strict=True)
    data = args.data.resolve(strict=True)
    if not (data / "SCES_534.09").is_file():
        parser.error("Expected an extracted Sly 3 Europe installation")
    checkpoint, frames, expected = SCENARIOS[args.scenario]
    print(f"PAL {checkpoint}, SHA256 {hashlib.sha256(exe.read_bytes()).hexdigest()}", flush=True)
    with tempfile.TemporaryDirectory(prefix="sly3-china-") as directory:
        root = Path(directory)
        route = HERE / f"{args.scenario}.route"
        env = {k: v for k, v in os.environ.items() if not k.startswith(("SLY", "SAFEHOUSE_"))}
        env.update(LOCALAPPDATA=directory, APPDATA=directory, SDL_AUDIODRIVER="dummy",
                   SLY2N_ROUTE=f"{route}@0", SLY2N_RANDSEED="100", SLY2N_FASTDIALOG="1",
                   SLY2N_TRANSLOG="1", SLY3_TASKPRINT="1", SLY3_SCPTPRINT="1", SLY3_JOBENDPRINT="1",
                   SLY2N_AUTOSAVEDIR=str(root / "writes"), SAFEHOUSE_CRASH_DIR=str(root / "crash"))
        if args.scenario == "webcam":
            env.update(SLY3_BCASTPRINT="1", SLY2N_OPTWATCH="2311,2312,2313")
        elif args.scenario == "door":
            env.update(SLY3_PATHPRINT="1", SLY3_RCPRINT="1")
        elif args.scenario == "vases":
            env["SLY2N_INTERPRINT"] = "1"
        elif args.scenario == "tsao":
            env["SLY2N_HITDEBUG"] = "1"
        elif args.scenario == "prince":
            env["SLY2N_PHOTOPRINT"] = "1"
        command = [exe, "--data-dir", data, "--user-dir", root, "--frames", str(frames),
                   "--headless", "--fixed-dt", "--no-mod-packages", "--world", checkpoint]
        with subprocess.Popen(command, cwd=root, env=env, stdout=subprocess.PIPE,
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
