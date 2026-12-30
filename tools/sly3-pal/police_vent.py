"""Enter the Venice police station, crawl through its shaft and regain control under a table."""

from pathlib import Path

import replay


EXPECTED = (
    "flow: world 3 v_ext loaded ",
    "task3: state 2086 -> 2 (state 1)",
    "exec 2090 [14] 22 ",
    "interact 24 starts kind 8 on 19748",
    "interact 24 kind 8 state 7 -> 9 ",
    "exec 2090 [15] 35 ",
    "task3: state 2089 -> 2 (state 1)",
    "flow: transition to world 7 requested (point 138295,",
    "flow: world 7 v_interpol loaded ",
    "po current: 24",
    "exec 2094 [2] 22 ",
    "interact 24 starts kind 8 on 138114",
    "interact: 24 onto the point 138112 ",
    "interact 24 kind 8 state 7 -> 9 ",
    "exec 2094 [8] 35 ",
    "interact 24 kind 8 state 9 -> 10 ",
    "tablelook: ",
    "exec 2094 [9] 22 ",
    "exec 2094 [11] 30 ",
    "po current: 2054",
    "po current: 24",
    "task3: state 2091 -> 2 (state 1)",
    "task3: state 2099 -> 2 (state 1)",
    "interact 24 starts kind 8 on 78170",
    "interact 24 kind 8 state 7 -> 9 ",
    "interact 24 kind 8 state 9 -> 10 ",
)


def verify(lines, expected):
    # A missing script driver used to jump straight to [9] in the same frame.
    # Prove movement between the start (324,8470) and the target (118,7854).
    def events():
        moving = crossed = False
        for line in lines:
            if " exec 2094 [8] 35 " in line:
                moving = True
            if moving and line.startswith("posof 24 ") and " in world 1 " in line:
                x, y = map(float, line.split(" at ")[1].split()[:2])
                crossed |= 50 < x < 400 and 7900 < y < 8450
            if " exec 2094 [9] 22 " in line:
                if not crossed:
                    raise ValueError("Missing Sly movement inside the police shaft")
                moving = False
            yield line

    replay.verify(events(), expected, strict_events=("exec 2090 [15] ", "exec 2094 [8] ", "exec 2094 [9] "))


if __name__ == "__main__":
    flags = {"SLY2N_INTERPRINT": "1", "SLY2N_POPRINT": "1", "SLY2N_TABLELOOK": "1",
             "SLY3_POSOF": "24", "SLY2_LANGUAGE": "dutch"}
    replay.run(Path(__file__).resolve().parent, {"police-vent": ("3:2086", 10900, flags, EXPECTED)},
               verify, __doc__, sizes={"police-vent": "640x480"})
