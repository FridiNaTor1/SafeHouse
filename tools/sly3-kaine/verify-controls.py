"""Replay Kaine vehicle and controller regressions in a clean PAL or USA profile."""

from pathlib import Path
import re
import runpy


HERE = Path(__file__).resolve().parent
replay = runpy.run_path(str(HERE.parent / "sly3-pal" / "replay.py"))
kaine = runpy.run_path(str(HERE / "verify-kaine.py"))
WORLD = "flow: world 35 m_ext loaded "
BUMP = (WORLD, "task3: state 4418 -> 1 ")
RIDE = "ride3: guard 15763 ridden by 29 (mode 3,"
SHARK_FIRST = (
    WORLD,
    "task3: state 1842 -> 1 (state 0)",
    "task3: state 1842 -> 2 (state 1)",
    "task3: state 4377 -> 1 (state 0)",
    "exec 4378 [3] 0E blockE",
    RIDE, "markers: mounted waypoint 15762", "ride3: guard 15763 released by 29",
    "task3: state 4377 -> 2 (state 1)",
    "task3: state 4379 -> 1 (state 0)",
    RIDE, "markers: mounted waypoint 15760", "markers: mounted waypoint 15760",
    "ride3: guard 15763 released by 29",
    "exec 36945 [1] 1F x1F",
    "exec 36945 [5] 29 interact5",
    "task3: state 4379 -> 2 (state 1)",
    "task3: state 4381 -> 1 (state 0)",
    "task3: state 4381 -> 2 (state 1)",
    "task3: state 4383 -> 1 (state 0)",
)
SHARK = (WORLD, "task3: state 4383 -> 1 ", RIDE,
         "markers: mounted waypoint 15762", "markers: mounted waypoint 15762",
         "task3: state 4384 -> 1 ", RIDE,
         "markers: mounted waypoint 15760", "markers: mounted waypoint 15760",
         "task3: state 4384 -> 2 ")
SCENARIOS = {
    "bump-charge": ("35:4418", 900, dict(SLY3_RCPRINT="1", SLY2N_ASEGATRACE="38566,38555"), BUMP),
    "shark-first": ("35:1842", 6890, dict(SLY2_LANGUAGE="dutch", SLY3_RIDEPRINT="1", SLY2N_MARKERPRINT="1"), SHARK_FIRST),
    "shark-marker": ("35:4381", 3100, dict(SLY2_LANGUAGE="dutch", SLY3_RIDEPRINT="1", SLY2N_MARKERPRINT="1"), SHARK),
    "tunnel-stick": kaine["SCENARIOS"]["tunnel"],
}


def verify_bump(lines):
    # A mode switch or a valid steering angle alone did not get the drones moving.
    # Check actual rolling speed, the course and both animated sides of the player's car.
    moving = 0
    path = False
    sides = set()
    for line in lines:
        if line.startswith("rccar3: path 15956 "):
            path = True
        match = re.match(r"rccar3: 15881 mode 2 drive 900 .* vel (\d+) wheels [1-4] ", line)
        if match and int(match[1]) > 50:
            moving += 1
        clip = re.match(r"ASEGATRACE,update,[^,]*,[^,]*,(38566|38555),38546,", line)
        if clip:
            sides.add(clip[1])
        yield line
    if not path or moving < 2:
        raise ValueError(f"Expected moving patrols on 15956, got path={path}, moving={moving}")
    if len(sides) != 2:
        raise ValueError(f"Missing L2/R2 collision animations, observed {sorted(sides)}")


def marker_events(lines):
    # Both the rider and the mount can report one L3 press in the same frame.
    # Require two distinct reveal times on each leg (automatic and manual).
    seen = set()
    for line in lines:
        match = re.match(r"markers: L3 at (\S+) waypoint (\d+)", line)
        if match and match.groups() not in seen:
            seen.add(match.groups())
            yield "markers: mounted waypoint " + match[2]
        yield line


def controls(route, usa):
    if "waittask 4398 2 " in route:
        # Repeat the first two right strokes with one hold. Then swim using
        # stick taps instead of face buttons. Keep L1 and every boss input.
        tunnel, end, boss = route.partition("waittask 4408 1 ")
        if not end or "CIRCLE@0+2,CIRCLE@30+2" not in tunnel:
            raise ValueError("Missing tunnel or boss segment")
        tunnel = tunnel.replace("CIRCLE@0+2,CIRCLE@30+2", "LX=255@0+32", 1)
        for button, axis in (("TRIANGLE", "LY=0"), ("CROSS", "LY=255"),
                             ("SQUARE", "LX=0"), ("CIRCLE", "LX=255")):
            tunnel = tunnel.replace(button + "@", axis + "@")
        return tunnel + end + boss
    # Keep the original shark route's inputs and timing. Click the left stick
    # on each leg after the automatic ping has disappeared.
    for length in (730, 667):
        prefix = f"input {length} CROSS@"
        route = route.replace(prefix, f"input {length} L3@100+3,CROSS@")
    return route


def verify(lines, expected, *, usa=False):
    if expected is kaine["TUNNEL"]:
        return kaine["verify"](lines, expected, usa=usa)
    if expected is BUMP:
        lines = verify_bump(lines)
    if expected is SHARK or expected is SHARK_FIRST:
        lines = marker_events(lines)
    replay["verify"](lines, expected, usa=usa)


if __name__ == "__main__":
    replay["run"](HERE, SCENARIOS, verify, __doc__, usa_scenarios=SCENARIOS,
                  route_aliases={"shark-marker": "shark-second", "tunnel-stick": "tunnel"},
                  translate_inputs=controls)
