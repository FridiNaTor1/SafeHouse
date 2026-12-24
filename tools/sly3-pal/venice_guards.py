"""Headless PAL Venice guard regression. Only Sly is repositioned, never the guards.

This exercises navigation, detection, music selection and recycling in controlled scenes.
The normal controller replays in replay.py do not allow position changes.
"""

import argparse
import hashlib
import os
from pathlib import Path
import re
import subprocess
import tempfile


def capture(exe, data, moves, *, reuse=False):
    with tempfile.TemporaryDirectory(prefix="venice-guards-") as directory:
        root = Path(directory)
        env = {k: v for k, v in os.environ.items() if not k.startswith(("SLY", "SAFEHOUSE_"))}
        env.update(HOME=directory, XDG_CONFIG_HOME=directory, XDG_DATA_HOME=directory, XDG_CACHE_HOME=directory)
        env.update(LOCALAPPDATA=directory, APPDATA=directory, SDL_AUDIODRIVER="dummy",
                   SLY2N_AUTOSAVEDIR=str(root / "writes"), SAFEHOUSE_CRASH_DIR=str(root / "crash"),
                   SLY2N_RANDSEED="100", SLY2N_FASTDIALOG="1", SLY3_START="8120,1600,180,-2.8",
                   SLY3_START_SCRIPTS="1", SLY2N_SETPOS=moves, SLY2N_GOTODEBUG="1",
                   SLY2N_GUARDLIST="*10", SLY2N_DETSTATE="1", SLY2N_TARGETPRINT="1", SLY2N_STEMPRINT="10")
        cmd = [exe, "--data-dir", data, "--user-dir", root, "--frames", "1250",
               "--headless", "--fixed-dt", "--no-mod-packages", "--world", "3:2268"]
        if reuse:
            # Only the two diagnostic views change. The normal camera drives the spawner.
            env.update(SLY2N_GUARDLIFETRACE="19900", SLY2N_SCENEOID="19900", SLY2_FADEOID="19900",
                       SLY2N_SHOTAT="120,660", SLY3_CAMATEVERY="500",
                       SLY3_CAMAT="780,2480,998,477,2885,770;4805,5575,475,5121,5956,300")
            cmd.extend(["--size", "640x480"])
        trace = subprocess.run(cmd, cwd=root, env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                               timeout=120, text=True, errors="replace", check=True).stdout
    if "disc: Europe v1.00 (SCES-53409)" not in trace or "save: none" not in trace:
        raise ValueError("Expected PAL with a fresh profile")
    if trace.count("flow: world ") != 1 or "world 3 v_ext loaded" not in trace or "reset in place" in trace:
        raise ValueError("Unexpected world change or reset")
    return trace


def check_alert(trace, guard):
    states = re.findall(rf"^detstate t (\S+) det \d+ owner {guard} target 24 (\d -> \d)", trace, re.M)
    if not states or states[0][1] != "0 -> 1" or [s for _, s in states[-2:]] != ["1 -> 2", "2 -> 0"]:
        raise ValueError(f"Missing detection or release for {guard}")
    lost, clear = [float(t) for t, _ in states[-2:]]
    if not 4.9 <= clear - lost <= 5.1:
        raise ValueError(f"Guard {guard} held alert for {clear - lost:.3f}s after losing sight")
    targets = re.findall(r"^targets 24 t ([\d.]+): .* best \d+ \((\d+)\)", trace, re.M)
    red = [float(t) for t, priority in targets if priority == "4"]
    if not red or red[-1] > clear or not any(abs(float(t) - clear) < 0.05 and p != "4" for t, p in targets):
        raise ValueError("Target priority failed to enter and leave alert")
    stems = re.findall(r"^stem (\d+) weights ", trace, re.M)
    if "2" not in stems or stems[-1] != "1":
        raise ValueError("Expected pursuit music followed by normal music")


def positions(trace, guard):
    # Multiple copies share an object ID. Follow the instance in pursuit (job A5).
    actor, = re.findall(rf"^guards 420 t \S+: {guard} (\S+) at .* stack 9C A5 ", trace, re.M)
    pattern = rf"^guards \d+ t ([\d.]+): {guard} {actor} at (-?\d+) \S+ (-?\d+) stack .* floor (\d)"
    return [(float(t), int(x), int(z), int(floor)) for t, x, z, floor in re.findall(pattern, trace, re.M)]


def check_reuse(trace):
    # The spawner reassigns the same street guard to a different patrol.
    # A second registration alone used to leave the old target active.
    events = re.findall(r"^guard life: t \S+ oid 19900 clone 1 (register|unregister) ", trace, re.M)
    if events != ["register", "unregister", "register"]:
        raise ValueError(f"Unbalanced street guard reuse: {events}")

    # The same model pointer must be drawn on both sides of the recycling event.
    # The second picture also contains a different clone of this guard type.
    before, after = trace.split("oid 19900 clone 1 unregister ", 1)

    def drawn(part):
        return set(re.findall(r"^sceneoid 19900 (\w+) clone 1 in 1 at .* fade 1\.000000 .*"
                              r"\| \d+ groups, [1-9]\d* shown, [1-9]\d* skinned", part, re.M))

    if not drawn(before) & drawn(after):
        raise ValueError("The recycled guard is missing its visible model or skin")
    for part, x, y in ((before, 477, 2885), (after, 5121, 5956)):
        centers = re.findall(r"^fadegroup oid 19900 group 3 center (\S+) (\S+) .*"
                             r"skinned 1 visible 1 .* alpha 1 alpha2 1\s*$", part, re.M)
        if not any(abs(float(px) - x) < 70 and abs(float(py) - y) < 70 for px, py in centers):
            raise ValueError(f"No opaque guard body near patrol position {x}, {y}")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("exe", type=Path)
    parser.add_argument("data", type=Path)
    args = parser.parse_args()
    exe, data = args.exe.resolve(), args.data.resolve()
    if not (data / "SCES_534.09").is_file():
        parser.error("Expected extracted Sly 3 Europe data")
    print(f"PAL 3:2268, SHA256 {hashlib.sha256(exe.read_bytes()).hexdigest()}", flush=True)

    # Above the alley, below it, back onto the roof, then out of sight.
    roof = capture(exe, data, "310:24=10102 2700 1080;490:24=9875 1735 594;"
                              "630:24=9550 3050 1100;770:24=8120 1600 180")
    ascent = re.findall(r"^joblink: t \S+ guard 144817 link 160316 kind (\d+) rec (\d+) state (-?\d+)", roof, re.M)
    if ascent != [("1", "1", "0"), ("1", "2", "-1")]:
        raise ValueError(f"Expected a direct jump up link 160316, got {ascent}")
    if "guard 144817 link 160137 kind 0 rec 2 state -1" not in roof:
        raise ValueError("Guard did not finish the subsequent walking link")
    samples = positions(roof, 144817)
    if not any(11.6 < t < 12.7 and z > 1000 and not floor for t, _, z, floor in samples):
        raise ValueError("Guard never became airborne on the ascent")
    if not any(12.7 < t < 13.2 and z > 1000 and floor for t, _, z, floor in samples):
        raise ValueError("Guard never landed on the roof")
    check_alert(roof, 144817)
    print("Passed PAL rooftop chase, walking link and alert release", flush=True)

    # Sly stays on the roof. The street guard can climb +200, but these jumps rise +891 and +432.
    street = capture(exe, data, "310:24=7230 4550 176;450:24=7413 3009 1080")
    first = re.search(r"^goto target: t \S+ guard (\d+) ", street, re.M)
    if not first or first[1] != "19900":
        raise ValueError("Navigation dump was not for the street guard")
    for link, region in [(134445, 160339), (160148, 160585)]:
        if f"link {link} 160587->{region} kind 1 allowed 0" not in street:
            raise ValueError(f"Street guard failed to reject the high jump on {link}")
    ramp = [(z, floor) for t, _, z, floor in positions(street, 19900) if 9 < t < 16]
    if not any(z > 450 for z, _ in ramp) or any(z > 650 or not floor for z, floor in ramp):
        raise ValueError("Expected the street guard to follow the ramp and remain grounded")
    check_alert(street, 19900)
    print("Passed PAL street chase, high jump rejection and alert release")

    check_reuse(capture(exe, data, "410:24=7413 3009 1080;980:24=8120 1600 180", reuse=True))
    print("Passed PAL street guard removal, respawn and visible body on both patrols")


if __name__ == "__main__":
    main()
