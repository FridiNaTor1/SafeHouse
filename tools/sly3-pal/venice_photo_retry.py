"""Check the PAL Venice photo failure waits for Sly to stop, then allows a retry."""

from pathlib import Path
import re

import replay


EXPECTED = (
    "flow: world 3 v_ext loaded ",
    "task3: activate 2247 ",
    "jobend3: job 2230 state 9 ",
    "jobend3: job 2230 state 4 ",
    "exec 2231 [9] 4F block4F",
    "exec 2231 [10] 0B retire",
    "exec 2231 [22] 52 dialog",
    "exec 2231 [26] 56 releasefx",
    "jobend3: job 2230 state 5 ",
    "jobend3: job 2230 state 7 ",
)


def check(lines, expected):
    def events():
        waiting = None
        for line in lines:
            command = re.match(r"scpt3: frame (\d+) exec 2231 \[(9|10)\]", line)
            if command:
                frame, index = map(int, command.groups())
                if index == 9:
                    waiting = frame
                elif waiting is None or frame <= waiting:
                    raise ValueError(f"Photo failure advanced before Sly stopped at frame {frame}")
            yield line

    replay.verify(events(), expected)


if __name__ == "__main__":
    # Run away from the target on purpose. The failure script requests actor kind 0.
    scenarios = {"venice-photo-retry": ("3:2247", 875, {"SLY2_LANGUAGE": "dutch"}, EXPECTED)}
    replay.run(Path(__file__).resolve().parent, scenarios, check, __doc__, sizes={"venice-photo-retry": "640x480"})
