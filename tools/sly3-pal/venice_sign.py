"""Check the Run 'n Bomb tower climb and Venice spring pole from a fresh checkpoint."""

from pathlib import Path
import re

import replay


POLE = "interact 24 starts kind 4 on 153442"
LAMP = "interact 24 starts kind 4 on 18972"
LAMP_STABLE = "Stayed on the street lamp"


# Only translate object identifiers. Task, jump type, and combo numbers are shared.
USA_OBJECTS = {
    61868: 61865, 153442: 153434, 153950: 153942, 153952: 153944,
    153962: 153954, 153965: 153957, 154027: 154019, 154030: 154022,
    158866: 158859, 158875: 158868,
}


def region_event(event, usa):
    if not usa:
        return event
    return re.sub(r"\b\d{5,6}\b", lambda m: str(USA_OBJECTS.get(int(m[0]), m[0])), event)


def verify_climb(lines, expected, *, usa=False):
    # The four automatic launchers share one OID. Check the actual impulse
    # at each corner. The separate Cross test must keep the preceding ground
    # jump unscaled and apply the 1.30 multiplier only at the spring pole.
    if POLE in expected:
        kind = 1
        jumps = [(-9876, 4088, 987, 991), (-9943, 3687, 1284, 1288)]
    else:
        kind = 8
        jumps = [(x, y, 1000, 1400) for x, y in
                 [(-9600, 4793), (-10269, 4896), (-10273, 6008), (-9600, 6077)]]
    launch = re.compile(r"jump: oid 24 kind (\d+) t [0-9.]+ at (-?\d+) (-?\d+) -?\d+ vel -?\d+ -?\d+ (-?\d+) ")

    def checked():
        tower_visits = 0
        awaiting_target = False
        lamp = LAMP in expected
        held = 0
        hook = region_event("jumptgt: arrived at hook 153965 ", usa)
        pipe = region_event("jumptgt: chose 158866 (state 15) ", usa)
        target = "jumptgt: chose 18972 (state 9) " if lamp else pipe
        for line in lines:
            if line.startswith(hook):
                tower_visits += 1
                awaiting_target = tower_visits == 2
            # The perch on the billboard and the lamp below have the same ID.
            # Verify the next grab and the actual landing, including a deliberate
            # late Circle press when the pipe is already above Sly.
            if awaiting_target and line.startswith("jumptgt: chose "):
                if not line.startswith(target):
                    raise ValueError(f"Unexpected target after tower hook: {line.strip()}")
                awaiting_target = False
            if lamp and tower_visits >= 2 and line.startswith("hz "):
                row = line.split()
                x, y, z = map(float, row[11:14])
                on_lamp = (row[7] == "8" and abs(x + 8838) < 3 and abs(y - 6356) < 3
                           and abs(z - 1133.45) < 3)
                held = held + 1 if on_lamp else 0
                if held == 4:
                    yield LAMP_STABLE
            match = launch.match(line)
            if match and jumps:
                k, x, y, vz = map(int, match.groups())
                tx, ty, low, high = jumps[0]
                if k == kind and abs(x - tx) < 30 and abs(y - ty) < 30:
                    if not low <= vz <= high:
                        raise ValueError(f"Expected vertical speed {low}..{high} at {tx}, {ty}, got {vz}")
                    jumps.pop(0)
            yield line

    replay.verify(checked(), tuple(region_event(e, usa) for e in expected), usa=usa)
    if jumps:
        raise ValueError(f"Missing kind {kind} launch near {jumps[0][:2]}")


def cases():
    # 2206 restores the second anchor. Starting directly at 2208 plays the sign
    # cutscene without requiring a hit, so it cannot check the climb or the cane.
    flags = {"SLY2N_JTPRINT": "1", "SLY2N_JUMPPRINT": "24", "SLY2N_BRKDEBUG": "1",
             "SLY3_COMBODBG": "1", "SLY2N_CLIMBPRINT": "1", "SLY2_LANGUAGE": "dutch"}
    expected = (
        "flow: world 3 v_ext loaded ",
        "task3: state 2206 -> 1 ",
        "task3: state 2208 -> 1 ",
        "jumptgt: arrived at hook 18695 ",
        "jumptgt: arrived at hook 153965 ",
        "jumptgt: arrived at hook 18695 ",
        *(("jumptgt: chose 61868 (state 9) ", "jump: oid 24 kind 8 ") * 4),
        "jumptgt: chose 154027 (state 15) ",
        "jumptgt: chose 153962 (state 9) ",
        "jumptgt: chose 153950 (state 9) ",
        "jumptgt: chose 154030 (state 11) ",
        "jumptgt: chose 153952 (state 9) ",
        "jumptgt: arrived at hook 153965 ",
        "jumptgt: chose 158866 (state 15) ",
        "climb xps t ",
        "jumptgt: chose 18972 (state 9) ",
        "combo3: start def 7581 ",
        "breakable 158875 hit by 24 (filter 0x2 bytes 0x2)",
        "exec 2209 [1] ",
        "task3: state 2208 -> 2 ",
        "task3: state 2212 -> 1 ",
        "jump: oid 24 kind 1 ",
    )
    pole = (*expected[:3], "jumptgt: chose 153442 (state 9) ", POLE, "jump: oid 24 kind 1 ")
    first_pipe = expected.index("jumptgt: chose 158866 (state 15) ")
    lamp = (*expected[:first_pipe], "jumptgt: chose 18972 (state 9) ", LAMP, LAMP_STABLE)
    return {
        "venice-lamp": ("3:2206", 4820, {**flags, "SLY2N_INTERPRINT": "1", "SLY2N_HZPRINT": "10"}, lamp),
        "venice-sign": ("3:2206", 7100, flags, expected),
        "venice-pole": ("3:2206", 1603, {**flags, "SLY2N_INTERPRINT": "1"}, pole),
    }


if __name__ == "__main__":
    scenarios = cases()
    forks = ("venice-sign", "venice-lamp")
    replay.run(Path(__file__).resolve().parent, scenarios, verify_climb, __doc__,
               usa_scenarios=tuple(scenarios), route_aliases={k: "venice-tower" for k in forks},
               route_extensions={k: f"{k}.route" for k in forks})
