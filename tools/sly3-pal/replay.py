"""Verify a native Sly 3 replay in a fresh temporary profile."""

import argparse
import hashlib
import os
from pathlib import Path
import re
import subprocess
import tempfile


def check_inputs(route, *, rc_controls=False):
    # The legacy broadside step can reposition Sly. Only allow normal input and synchronization.
    allowed = {"wait", "waitcmd", "waittask", "waitpo", "input", "chase", "aim", "move", "point", "look", "sail"}
    if rc_controls:
        # RC path following and holdbtn only generate pad input. Loops watch
        # normal script and task progress without requesting either.
        allowed.update(("drivepath", "holdbtn", "loop", "endloop"))
    steps = [line.split() for line in route.splitlines() if line.strip() and not line.lstrip().startswith("#")]
    if not steps or steps[0] != ["after-warp", "0"]:
        raise ValueError("Missing checkpoint start")
    for step in steps[1:]:
        if step[0] not in allowed:
            raise ValueError(f"Unexpected route command {step[0]}")


def verify(lines, expected, strict_events=(), *, save_loaded=False, usa=False):
    # A menu transition can finish after the last controller input.
    complete = "route: completed at frame "
    if complete not in expected:
        expected = (*expected, complete)
    save = "flow: save loaded " if save_loaded else "save: none"
    # CDisc only logs non-USA discs. USA callers must validate the installation
    # and use region-specific events, e.g. the viewer OID in the coffeehouse.
    disc = () if usa else ("disc: Europe v1.00 (SCES-53409)",)
    pending = iter((*disc, save, *expected))
    goal = next(pending)
    loaded = False
    for line in lines:
        if usa and line.startswith("disc: ") and not line.startswith("disc: USA (SCUS-97464)"):
            raise ValueError(f"Unexpected disc: {line.strip()}")
        if line.startswith("route:") and re.search(r"fail|timeout|unknown|invalid|broadside", line):
            raise ValueError(line.strip())
        if ("reset in place" in line or re.match(r"jobend3: job \d+ state [5-9] ", line)) and not (
                goal and line.startswith(goal)):
            raise ValueError(line.strip())
        event = re.sub(r"^interact t [0-9.]+: ", "interact ", line)
        event = re.sub(r"^scpt3: frame \d+ ", "", event)
        if event.startswith("combo3: f "):
            event = re.sub(r"^combo3: f [0-9.]+ ", "combo3: ", event)
        if event.startswith(strict_events):
            if not goal or not event.startswith(goal):
                raise ValueError(f"Unexpected event: {line.strip()}")
        if goal and event.startswith(goal):
            loaded |= event.startswith("flow: world ")
            goal = next(pending, None)
        elif line.startswith("flow: world ") or (loaded and line.startswith("flow: transition to world ")):
            raise ValueError(f"Unexpected world change: {line.strip()}")
    if goal:
        raise ValueError(f"Missing event: {goal}")


def run(here, scenarios, verify_trace, description, sizes=None, save_scenarios=(), *,
        usa_scenarios=(), usa_routes=(), route_aliases=None, route_extensions=None,
        translate_inputs=None, rc_scenarios=()):
    parser = argparse.ArgumentParser(description=description)
    parser.add_argument("exe", type=Path)
    parser.add_argument("data", type=Path)
    parser.add_argument("scenario", choices=scenarios)
    if save_scenarios:
        parser.add_argument("--save", type=Path, help="Copy a PAL save with the Paraglider to the temporary profile")
    args = parser.parse_args()
    needs_save = args.scenario in save_scenarios
    if needs_save and not args.save:
        parser.error("Provide --save for a replay that needs the Paraglider")
    if not needs_save and getattr(args, "save", None):
        parser.error("This scenario requires a fresh profile")
    exe, data = args.exe.resolve(), args.data.resolve()
    usa = (data / "SCUS_974.64").is_file()
    if usa:
        if needs_save or args.scenario not in usa_scenarios or (data / "SCES_534.09").exists():
            parser.error("This scenario requires a separate Sly 3 Europe installation")
        if hashlib.sha1((data / "SCUS_974.64").read_bytes()).hexdigest() != "5941b7877e6bf5dfb8acb2d04a3c5059367f385b":
            parser.error("Expected the retail Sly 3 USA boot file")
    elif not (data / "SCES_534.09").is_file():
        parser.error("Expected extracted Sly 3 Europe data")
    region = "USA" if usa else "PAL"
    checkpoint, frames, flags, expected = scenarios[args.scenario]
    # Keep the same checkpoint and assertions when a different briefing length
    # requires retiming the controls. A missing regional recording must fail.
    suffix = "-usa" if usa and args.scenario in usa_routes else ""
    recording = (route_aliases or {}).get(args.scenario, args.scenario)
    route = here / f"{recording}{suffix}.route"
    check_inputs(route.read_text(encoding="utf-8"), rc_controls=args.scenario in rc_scenarios)
    print(f"{region} {checkpoint}, SHA256 {hashlib.sha256(exe.read_bytes()).hexdigest()}", flush=True)
    with tempfile.TemporaryDirectory(prefix=here.name + "-") as directory:
        root = Path(directory)
        extension = (route_extensions or {}).get(args.scenario)
        if extension:
            # Keep one simulation and one input clock across the world transition.
            combined = route.read_text(encoding="utf-8").rstrip() + "\n" + (here / extension).read_text(encoding="utf-8")
            check_inputs(combined)
            route = root / "combined.route"
            route.write_text(combined, encoding="utf-8")
        if translate_inputs:
            tape = translate_inputs(route.read_text(encoding="utf-8"), usa)
            check_inputs(tape)
            route = root / "translated.route"
            route.write_text(tape, encoding="utf-8")
        if needs_save:
            data_save = args.save.read_bytes()
            print(f"Save SHA256 {hashlib.sha256(data_save).hexdigest()}", flush=True)
            (root / "Saves").mkdir()
            (root / "Saves" / "save1").write_bytes(data_save)
        env = {k: v for k, v in os.environ.items() if not k.startswith(("SLY", "SAFEHOUSE_"))}
        env.update(HOME=directory, XDG_CONFIG_HOME=directory, XDG_DATA_HOME=directory, XDG_CACHE_HOME=directory)
        env.update(LOCALAPPDATA=directory, APPDATA=directory, SDL_AUDIODRIVER="dummy",
                   SLY2N_ROUTE=f"{route}@0", SLY2N_RANDSEED="100", SLY2N_FASTDIALOG="1",
                   SLY2N_TRANSLOG="1", SLY3_TASKPRINT="1", SLY3_SCPTPRINT="1", SLY3_JOBENDPRINT="1",
                   SLY2N_AUTOSAVEDIR=str(root / "writes"), SAFEHOUSE_CRASH_DIR=str(root / "crash"))
        for key, value in flags.items():
            if value is None:
                env.pop(key, None)
            else:
                env[key] = value
        if usa:
            env["SLY2_LANGUAGE"] = "english"
        cmd = [exe, "--data-dir", data, "--user-dir", root, "--frames", str(frames),
               "--headless", "--fixed-dt", "--no-mod-packages", "--world", checkpoint]
        if sizes and args.scenario in sizes:
            cmd.extend(["--size", sizes[args.scenario]])
        with subprocess.Popen(cmd, cwd=root, env=env, stdout=subprocess.PIPE,
                              stderr=subprocess.STDOUT, text=True, errors="replace") as game:
            try:
                if needs_save:
                    verify_trace(game.stdout, expected, save_loaded=True)
                elif usa:
                    verify_trace(game.stdout, expected, usa=True)
                else:
                    verify_trace(game.stdout, expected)
            except BaseException:
                game.kill()
                raise
            if game.wait():
                raise SystemExit(f"Game exited with code {game.returncode}")
    print(f"Passed {region} {args.scenario} from {checkpoint}")
