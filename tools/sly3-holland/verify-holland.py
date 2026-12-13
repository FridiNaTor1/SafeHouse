"""Replay Holland scenarios against a local Sly 3 PAL v1.00 installation.

By default, run the three Hangar C checkpoints and the RC regression. With
--hackathon-save, copy an episode chooser save to a temporary profile and
test the four-player HUD, respawn, scoring and a shared power-up. This checks
game state, including the gauge bindings. Inspect the HUD layout separately.
Use --hackathon-final SAVE for a separate assisted two-player test of all
six board transitions. Both Hackathon tests inject power-ups.

Example from the repository root on Windows
    python tools/sly3-holland/verify-holland.py build/windows-cross/bin/Sly3-Release.exe build/extract-check/data/installations/sly3-pal
"""

import argparse
import hashlib
import os
from pathlib import Path
import re
import shutil
import subprocess
import tempfile


HERE = Path(__file__).resolve().parent
PAL_SHA1 = "f0a74251b4c13f9fa040565db7bef0439ff3cb7e"


def practice():
    # The tutorial samples the left and right banks and the four trap buttons.
    inputs = []
    for frame in range(1, 4034 - 30, 32):
        inputs.append(f"LX={255 if frame % 64 == 33 else 0}@{frame}+30")
        for button in ("TRIANGLE", "CIRCLE", "CROSS", "SQUARE"):
            inputs.append(f"{button}@{frame + 10}+6")
    return "after-warp 0\n" + ("input 4034 " + ",".join(inputs) + "\n") * 2


def check_trace(lines, objectives):
    # A task loaded from a checkpoint can already be complete (old state -1).
    # Only count live transitions and reject a reset between objectives.
    remaining = iter(objectives)
    expected = next(remaining)
    started = set()
    for line in lines:
        if line.startswith("route:") and re.search(r"fail|timeout|unknown|invalid", line):
            raise ValueError(line.strip())
        if line.startswith("jobend3: job 3101 state 9 "):
            raise ValueError(f"Hangar destroyed before the end of the replay. {line.strip()}")
        if isinstance(expected, str) and line.startswith("scpt3: ") and expected in line:
            expected = next(remaining, None)
            continue
        match = re.match(r"task3: state (\d+) -> (\d+) \(state (-?\d+)\)", line)
        if match:
            task, new, old = map(int, match.groups())
            if task in objectives and (new, old) == (1, 0):
                if task in started:
                    raise ValueError(f"Retry of task {task}")
                started.add(task)
            if task != expected or task not in started:
                continue
            if (new, old) == (1, 0) and task == objectives[-1]:
                expected = None
            elif (new, old) == (2, 1) and task != objectives[-1]:
                expected = next(remaining, None)
        elif (isinstance(expected, tuple) and line.startswith(f"flow: world {expected[0]} loaded ")
              and f"point {expected[1]}," in line):
            expected = next(remaining, None)
    if expected is not None:
        raise ValueError(f"Missing transition for {expected}")


def sweep(start, offset):
    # Rotate the right stick. Player one uses route-relative frames.
    ring = [(None, 0), (218, 37), (255, None), (218, 218),
            (None, 255), (37, 218), (0, None), (37, 37)]
    presses = []
    for i in range(32):
        for axis, value in zip(("RX", "RY"), ring[(i + offset) % 8]):
            if value is not None:
                presses.append(f"{axis}={value}@{start + 37 * i}+36")
    return ",".join(presses)


def check_hackathon(lines):
    gauges, shared, lost = set(), set(), {}
    locks = {}
    deaths = 0
    restored = False
    for line in lines:
        if line.startswith("route:") and re.search(r"fail|timeout|unknown|invalid", line):
            raise ValueError(line.strip())
        if "has no power-up method" in line:
            raise ValueError("The power-up callback was not bound")
        if match := re.match(r"hackgame3: player (\d)'s gauge (\d+)", line):
            gauges.add(tuple(map(int, match.groups())))
        if match := re.match(r"hackgame3: power-up 3 shared to player (\d)", line):
            shared.add(int(match[1]))
        if match := re.match(r"hackgame3: player (\d) pad locks (\d+)", line):
            player, depth = map(int, match.groups())
            if abs(depth - locks.get(player, 0)) != 1:
                raise ValueError(f"Unbalanced controller lock for player {player}")
            locks[player] = depth
        if line.startswith("hackgame3: stat 1 +1 of a player 3 / 4 counted"):
            deaths += 1
        if not line.startswith("hackgame3 t "):
            continue
        ships = re.findall(r"ship (\d) hp (\d+) st (-?\d+) gun \d+ shots (\d+) laser (\d+)", line)
        for player, hp, state, shots, _ in ships:
            if hp == "0" and state in ("6", "-1"):
                lost[int(player)] = int(shots)
        # HP can be full even if another respawn stole the dock's release.
        # Each extra ship must fire again after its own death.
        if (lost.keys() == {3, 4} and "core 18/20 " in line and
                {int(ship[0]) for ship in ships} == {1, 2, 3, 4} and
                all(hp == "20" and state == "1" and int(shots) > lost.get(int(player), 0) and laser == "1"
                    for player, hp, state, shots, laser in ships)):
            restored = True
    # Player two defaults to Sly or Penelope depending on the save.
    if not ({(1, 92994), (3, 7465), (4, 6094)} <= gauges and gauges & {(2, 92990), (2, 92992)}):
        raise ValueError(f"Missing PAL gauge bindings. Observed {sorted(gauges)}")
    if locks != {1: 0, 2: 0, 3: 0, 4: 0}:
        raise ValueError(f"Expected all four controllers to lock and release. Observed {locks}")
    if deaths != 2 or shared != {1, 2, 4} or not restored:
        raise ValueError(f"Expected two counted deaths, four active ships and a shared laser. "
                         f"Deaths {deaths}, recipients {sorted(shared)}, restored {restored}")


def check_final(lines):
    # A game over also displays a tally. The boss event and the final two
    # dock exits must precede the last result before it can count.
    expected = []
    for board in range(1, 6):
        expected.extend([f"hackgame3: round {board} over: every player docked (2 ships,",
                         "tally3: 3335 state 9 -> 0", f"hackgame3: round {board + 1} starts"])
    expected.extend(["boss 92862<92861 (in world 1 hp 300)", "scpt3: alarm 94450 set",
                     "scpt3: alarm 94448 set", "exec 3338 [77]",
                     "hackgame3: round 6 over: every player docked (2 ships,",
                     "tally3: 3335 state 9 -> 0", "jobend3: job 3334 state 3 ",
                     "jobend3: job 3334 state 8 ", "flow: world 0 dvd_menu loaded"])
    index = 0
    for line in lines:
        if line.startswith("route:") and re.search(r"fail|timeout|unknown|invalid", line):
            raise ValueError(line.strip())
        if "has no power-up method" in line or "scpt3: alarm 94419 set" in line:
            raise ValueError(line.strip())
        if index < len(expected) and expected[index] in line:
            index += 1
    if index < len(expected):
        raise ValueError(f"Missing Hackathon event {expected[index]}")


def run(exe, data, checkpoint, frames, route, objectives=(), save=None, final=False):
    with tempfile.TemporaryDirectory(prefix="sly3-holland-") as directory:
        root = Path(directory)
        profile = root / "profile"
        profile.mkdir()
        tape = root / "input.route"
        tape.write_text(route, encoding="ascii")
        env = {k: v for k, v in os.environ.items() if not k.startswith(("SLY", "SAFEHOUSE_"))}
        env.update(LOCALAPPDATA=directory, SDL_AUDIODRIVER="dummy", SLY2N_RANDSEED="100",
                   SLY2N_ROUTE=f"{tape}@0", SLY2N_FASTDIALOG="1", SLY3_TASKPRINT="1",
                   SLY2N_TRANSLOG="1", SLY2N_AUTOSAVEDIR=str(root / "writes"),
                   SAFEHOUSE_CRASH_DIR=str(root / "crash"))
        if checkpoint == "15:3129":
            env.update(SLY3_SCPTPRINT="1", SLY3_ALARMPRINT="1", SLY3_JOBENDPRINT="1")
        command = [str(exe), "--data-dir", str(data), "--user-dir", str(profile),
                   "--frames", str(frames), "--headless", "--fixed-dt",
                   "--no-mod-packages"]
        if save is None:
            command.extend(("--world", checkpoint))
        else:
            (profile / "Saves").mkdir()
            shutil.copyfile(save, profile / "Saves" / "save1")
            if final:
                # The stock diagnostic power-up clears waves. Suspend it
                # during the board change so the final boss can register.
                powers = ";".join(f"1:2@{frame}" for frame in range(185, 42700, 52)
                                  if frame < 34750 or frame > 35600)
                env.update(SLY3_SPLITSEATS="s,s", SLY3_HACKGAMEPRINT="2",
                           SLY3_SPLITPRESS2="RX=255@5900+120", SLY3_HACKGAMEPOWER=powers,
                           SLY3_HACKGAMEPILOT="1:dock;2:dock;1:-610 -480@40775;2:-610 480@40775",
                           SLY3_SCPTPRINT="1", SLY3_TALLYPRINT="1", SLY3_ALARMPRINT="1", SLY3_JOBENDPRINT="1")
            else:
                # Deliberately trigger overlapping deaths, then grant the shared
                # laser to the third ship after both extra ships have respawned.
                env.update(SLY3_SPLITSEATS="s,s,s,s", SLY3_HACKPLAYERS="4", SLY3_HACKGAMEPRINT="2",
                           SLY3_HACKGAMEKILL="3@900;4@910", SLY3_HACKGAMEPOWER="3:3@1320",
                           SLY3_SPLITPRESS2=sweep(5755, 2), SLY3_SPLITPRESS3=sweep(5755, 2),
                           SLY3_SPLITPRESS4=sweep(5755, 2))
        print(f"Running PAL {checkpoint}", flush=True)
        with subprocess.Popen(command, cwd=root, env=env, stdout=subprocess.PIPE,
                              text=True, errors="replace") as game:
            try:
                if save is None:
                    check_trace(game.stdout, objectives)
                elif final:
                    check_final(game.stdout)
                else:
                    check_hackathon(game.stdout)
            except Exception:
                game.kill()
                raise
            if game.wait():
                raise RuntimeError(f"Game exited with code {game.returncode}")
        print(f"Passed PAL {checkpoint}", flush=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("exe", type=Path)
    parser.add_argument("data", type=Path)
    modes = parser.add_mutually_exclusive_group()
    modes.add_argument("--hackathon-save", type=Path, help="Test Hackathon only with a local PAL episode chooser save.")
    modes.add_argument("--hackathon-final", type=Path, metavar="SAVE",
                       help="Test the PAL boss and final tally with diagnostic power-ups.")
    modes.add_argument("--rc-only", action="store_true", help="Only check the RC chopper hook regression.")
    args = parser.parse_args()
    exe = args.exe.resolve(strict=True)
    data = args.data.resolve(strict=True)
    boot = data / "SCES_534.09"
    if not boot.is_file() or hashlib.sha1(boot.read_bytes()).hexdigest() != PAL_SHA1:
        parser.error("Expected an extracted Sly 3 PAL v1.00 installation.")
    print("Sly3-Release SHA256", hashlib.sha256(exe.read_bytes()).hexdigest())
    if args.hackathon_save or args.hackathon_final:
        route = (HERE / "hackathon-menu.route").read_text().rstrip() + "\n"
        if args.hackathon_final:
            cross = ",".join(f"CROSS@{frame}+5" for frame in range(25, 4800, 75))
            route += f"input 4800 {cross}\n" * 7
            # Cross confirms the final tally. Triangle leaves the result screen.
            confirm = ",".join(f"CROSS@{frame}+5" for frame in range(25, 2800, 75))
            route += f"input 4800 {confirm},TRIANGLE@3190+6\nwait 2400\n"
            run(exe, data, "Hackathon final (assisted)", 45800, route,
                save=args.hackathon_final.resolve(strict=True), final=True)
        else:
            run(exe, data, "Hackathon", 6810, route + f"input 1400 {sweep(1, 0)}\n",
                save=args.hackathon_save.resolve(strict=True))
        return
    # Require two separate tank responses. Both must release the mission's
    # wait after the grapple. A hook launch or a guard hit alone cannot pass.
    tank = ("exec 113930 [1]", "exec 113930 [7]", "alarm 93804 set")
    run(exe, data, "15:3129", 8250, (HERE / "rc-chopper.route").read_text(),
        ("exec 3132 [21]", "exec 3132 [28]", *tank, "exec 3132 [66]", "exec 3132 [67]",
         "exec 3132 [82]", *tank, "exec 3132 [85]"))
    if args.rc_only:
        return
    run(exe, data, "15:3102", 10300, (HERE / "hangar-c-brawl.route").read_text(),
        (3102, ("19 h_hangar_c", 93698), 3104, 3108, 3112, 3116))
    run(exe, data, "19:3116", 6500, practice(), (3116, 3121, 3122, 3124))
    run(exe, data, "19:3122", 12100, (HERE / "hangar-c-defense.route").read_text(),
        (3122, 3124, 3127, ("15 h_ext", 93791), 3129, 3131))


if __name__ == "__main__":
    try:
        main()
    except (OSError, RuntimeError, ValueError) as error:
        raise SystemExit(f"PAL replay failed. {error}") from None
