"""Check a late press and a synchronized retry at the third PAL cellar door."""

from pathlib import Path
import re

import replay


def check(lines, expected):
    def events():
        reaches = {}
        for line in lines:
            if "in 3-D (anaglyph)" in line:
                raise ValueError("The default profile unexpectedly enabled anaglyph rendering")
            command = re.match(r"scpt3: frame (\d+) exec (2291|50527) \[(\d+)\]", line)
            if command:
                frame, script, index = map(int, command.groups())
                start = 13 if script == 2291 else 1
                if index == start:
                    reaches[script] = frame
                elif index == start + 1 and reaches.pop(script, frame) >= frame:
                    raise ValueError(f"Switch {script} recorded a press before the reach animation advanced")
            yield line

    replay.verify(events(), expected, strict_events=("task3: state 2318 -> 2 ",))


if __name__ == "__main__":
    # 2318 is a subtask. Normally 2305 adds Bentley earlier, at checkpoint 2304.
    # Restore the missing actor only in this isolated test. Both switches use the native scripts.
    flags = {"SLY3_START": "-238.4,-114.4,87.1", "SLY3_START_SCRIPTS": "1", "SLY3_ADDLO": "25",
             "SLY2_LANGUAGE": "dutch"}
    expected = (
        "flow: world 6 v_gauntlet loaded ",
        "task3: state 2318 -> 1 ",
        "exec 2291 [14] 15 vcall15",
        "exec 50527 [2] 15 vcall15",
        "exec 2291 [13] 29 interact5",
        "exec 50527 [1] 29 interact5",
        "exec 50527 [2] 15 vcall15",
        "exec 2291 [14] 15 vcall15",
        "task3: state 2318 -> 2 ",
        "task3: state 2320 -> 1 ",
    )
    scenarios = {"cellar-switches": ("6:2318", 1070, flags, expected)}
    replay.run(Path(__file__).resolve().parent, scenarios, check, __doc__, sizes={"cellar-switches": "640x480"})
