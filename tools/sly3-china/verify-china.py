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
SCENARIOS = {"apartment": ("23:3632", 9800, APARTMENT)}


def verify(lines, expected):
    pending = iter(("disc: Europe v1.00 (SCES-53409)", "save: none", *expected, "route: completed at frame "))
    goal = next(pending)
    entered = False
    for line in lines:
        if line.startswith("route:") and re.search(r"fail|timeout|unknown|invalid", line):
            raise ValueError(line.strip())
        if "reset in place" in line or re.match(r"jobend3: job \d+ state (8|9) ", line):
            raise ValueError(line.strip())
        event = re.sub(r"^scpt3: frame \d+ ", "", line)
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
