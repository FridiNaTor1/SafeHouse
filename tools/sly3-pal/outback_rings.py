"""Climb both sides of giant Carmelita and finish the quarry job on PAL and USA."""

from pathlib import Path

import replay


READY = "task3: state 2918 -> 1 (state 0)"
BOTH_DOWN = "task3: state 2920 -> 2 (state 1)"
START = ("flow: world 9 o_quarry loaded ", "player 0's character -> 24",
         "task3: state 2910 -> 2 (state 1)", READY, "task3: state 2920 -> 1 (state 0)")


def observations(lines):
    """Check health on this route and expose the two scripted airborne-to-ground transitions."""
    climbing = False
    health = None
    for line in lines:
        if line.startswith(READY):
            climbing = True
        elif line.startswith(BOTH_DOWN):
            climbing = False
        elif climbing and line.startswith("hz "):
            parts = line.split()
            hp = int(parts[parts.index("hp") + 1])
            if health is None:
                health = hp
            if hp <= 0 or hp < health:
                raise ValueError(f"Sly lost health during the climb: {line.strip()}")
            state = parts[parts.index("state") + 1]
            floor = parts[parts.index("floor") + 1]
            if state == "3" and floor == "-1":
                yield "Sly airborne"
            elif state == "0":
                yield f"Sly on floor {floor} "
        yield line


def check(lines, expected, *, usa=False):
    # The wall hooks and both mask rings reuse IDs. The two regional pipe
    # chains and the action that fires on arrival distinguish the two climbs.
    if usa:
        lower, upper, opposite = (125350, 125317), (125199, 125247), (125307, 125307, 125276)
        floor, movie = 121711, 314
    else:
        lower, upper, opposite = (125356, 125323), (125205, 125253), (125313, 125313, 125282)
        floor, movie = 121717, 354

    def pipes(chain):
        return (f"jumptgt: chose {oid} (state 15)" for oid in chain)

    wall = ("jumptgt: chose 18695 (state 14)", "jumptgt: arrived at hook 18695 ")
    ring = "jumptgt: chose 5929 (state 14)"

    def release(script):
        return ("jumptgt: arrived at hook 5929 ", f"task starts SCPT {script}",
                f"exec {script} [8] 39 remove", f"exec {script} [9] 36 drop36",
                "Sly airborne", f"Sly on floor {floor} ")

    # Retargeting the first ring and the second side's lower pipe is normal.
    # Require each selection and hook arrival in order, without matching scores or frames.
    events = (*expected, *pipes(lower), *wall, *pipes(upper), ring, ring,
              *release(2919), "task3: state 2918 -> 2 (state 1)",
              *pipes(opposite), *(wall * 3), ring, *release(2921), BOTH_DOWN,
              "task3: state 2922 -> 1 (state 0)", "task starts SCPT 2927",
              "task3: state 2922 -> 2 (state 1)", "task3: state 1820 -> 1 (state 0)",
              "task3: state 1820 -> 2 (state 1)", "jobend3: job 2843 state 1 ",
              "route: completed at frame ", "jobend3: job 2843 state 8 ",
              "flow: transition to world 0 requested (point 424,",
              f"flow: movie {movie} skipped (headless,", "flow: world 0 dvd_menu loaded ")
    replay.verify(observations(lines), events, usa=usa, strict_events=(
        "jumptgt: chose ", "jumptgt: arrived at hook ", "jobend3: job 2843 ", "flow: movie ",
        "task starts SCPT 2919", "task starts SCPT 2921", "task starts SCPT 2927"))


if __name__ == "__main__":
    name = "outback-rings"
    flags = {"SLY2_LANGUAGE": "dutch", "SLY2N_JTPRINT": "1", "SLY2N_HZPRINT": "10"}
    replay.run(Path(__file__).resolve().parent, {name: ("9:2910", 9900, flags, START)},
               check, __doc__, sizes={name: "800x450"}, usa_scenarios=(name,))
