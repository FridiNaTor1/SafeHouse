"""Climb the Run 'n Bomb tower, strike the sign from the cigar and jump off."""

from pathlib import Path

import replay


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
        *("jumptgt: chose 61868 (state 9) " for _ in range(4)),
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
    scenarios = {"venice-sign": ("3:2206", 7100, flags, expected)}
    replay.run(Path(__file__).resolve().parent, scenarios, replay.verify, __doc__)
