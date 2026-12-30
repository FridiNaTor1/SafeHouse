"""Check the Run 'n Bomb tower climb and Venice spring pole from a fresh checkpoint."""

from pathlib import Path
import re

import replay


POLE = "interact 24 starts kind 4 on 153442"


def verify_climb(lines, expected):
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
        for line in lines:
            match = launch.match(line)
            if match and jumps:
                k, x, y, vz = map(int, match.groups())
                tx, ty, low, high = jumps[0]
                if k == kind and abs(x - tx) < 30 and abs(y - ty) < 30:
                    if not low <= vz <= high:
                        raise ValueError(f"Expected vertical speed {low}..{high} at {tx}, {ty}, got {vz}")
                    jumps.pop(0)
            yield line

    replay.verify(checked(), expected)
    if jumps:
        raise ValueError(f"Missing kind {kind} launch near {jumps[0][:2]}")


if __name__ == "__main__":
    # 2206 restores the second anchor. Starting directly at 2208 plays the sign
    # cutscene without requiring a hit, so it cannot check the climb or the cane.
    flags = {"SLY2N_JTPRINT": "1", "SLY2N_JUMPPRINT": "24", "SLY2N_BRKDEBUG": "1",
             "SLY3_COMBODBG": "1", "SLY2_LANGUAGE": "dutch"}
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
        "jumptgt: chose 18972 (state 9) ",
        "combo3: start def 7581 ",
        "breakable 158875 hit by 24 (filter 0x2 bytes 0x2)",
        "exec 2209 [1] ",
        "task3: state 2208 -> 2 ",
        "task3: state 2212 -> 1 ",
        "jump: oid 24 kind 1 ",
    )
    pole = (*expected[:3], "jumptgt: chose 153442 (state 9) ", POLE, "jump: oid 24 kind 1 ")
    scenarios = {
        "venice-sign": ("3:2206", 7100, flags, expected),
        "venice-pole": ("3:2206", 1603, {**flags, "SLY2N_INTERPRINT": "1"}, pole),
    }
    replay.run(Path(__file__).resolve().parent, scenarios, verify_climb, __doc__)
