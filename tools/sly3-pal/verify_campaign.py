"""Replay a PAL New Game from boot through Interpol or the canal chase."""

from pathlib import Path

import replay


def tasks(*ids, state=2):
    return tuple(f"task3: state {task} -> {state} (state 1)" for task in ids)


def finish(job, last, end_state):
    return (f"job {job}: complete", f"jobend3: job {job} state 1 ",
            f"task3: state {last} -> 3 (state 2)", f"jobend3: job {job} state {end_state} ")


def travel(world, name, point=424):
    return (f"flow: transition to world {world} requested (point {point},",
            f"flow: world {world} {name} loaded ")


INTERPOL = (
    *travel(35, "m_ext"), "flow: the attract ", "title: shown ",
    "game: start from a save (dt 0, slot 0)",
    *tasks(1798, 4274, 4276, 4278, 1799, 4287, 4289, 4290, 1800, 4302, 4304, 4306,
           1802, 4316, 1803, 4319, 4323, 1817),
    "job 1797: complete", *travel(0, "dvd_menu"),
    "flow: episode 2 Trainer started from the chooser", *travel(2, "i_trainer"),
    *tasks(4573, state=3), *tasks(4579, 4583, 4586, 4587, 4589, 4590, 4592, 4593, 4594),
    *finish(4577, 4594, 2), *tasks(4599, 4601, 4602, 4604, 4605), *finish(4596, 4605, 2),
    *travel(0, "dvd_menu"), "flow: episode 3 Venice started from the chooser",
    *travel(3, "v_ext"), *tasks(2064, 2083, state=3), *tasks(2086),
    *travel(7, "v_interpol", 138295), *tasks(2091, 2099, 2106, 2109, 2112),
    *travel(3, "v_ext", 51427), *tasks(2123, 2128, 2134),
    # State 8 is the scripted safe house return only after Interpol has completed.
    *finish(2085, 2134, 8), *travel(3, "v_ext"), "exec 2137 [5] ",
)


CANAL = (
    *INTERPOL, *tasks(2331), *travel(4, "v_canal"), *tasks(2345, 2343, 2341, 2347),
    *travel(3, "v_ext", 51595), *tasks(2350), *finish(2329, 2350, 2),
)


def verify(lines, expected):
    replay.verify(lines, expected, ("flow: save loaded ", "flow: save failed ", "title: shown ",
                                    "flow: transition to world ", "flow: world "))


if __name__ == "__main__":
    scenarios = {
        "new-game-interpol": ("boot", 91500, {"SLY2_LANGUAGE": "dutch"}, INTERPOL),
        "new-game-canal": ("boot", 103000, {"SLY2_LANGUAGE": "dutch"}, CANAL),
    }
    replay.run(Path(__file__).resolve().parent, scenarios, verify, __doc__,
               sizes={name: "640x480" for name in scenarios},
               route_aliases={"new-game-canal": "new-game-interpol"},
               route_extensions={"new-game-canal": "interpol-to-canal.inc"})
