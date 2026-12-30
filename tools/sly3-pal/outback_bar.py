"""Exercise the PAL lemonade relay and the PAL/USA boss assists with controller inputs."""

from pathlib import Path
import re
import tempfile

import replay


def presses(button, length, interval, hold):
    return ",".join(f"{button}@{t}+{hold}" for t in range(0, length, interval))


def route():
    # Keep each list below the input parser limit. The chase step only aims
    # and walks toward a live opponent. Hits still need a button press.
    tap = presses("CROSS", 144, 6, 2)
    punch = presses("SQUARE", 60, 8, 2)
    boss = presses("SQUARE", 60, 6, 2)
    steps = ["after-warp 0"] + [f"input 144 {tap}"] * 19
    steps += ["waittask 2756 1 2700 -", "wait 60"]
    steps += [f"chase 0x3A -1 70 260 -1000 5000 run follow press={punch}", f"input 50 {punch}"] * 31
    steps += ["waitcmd 2772 200 6200 ever", "wait 1"]
    steps += [f"chase 0x3A 46470 65 480 -200 1500 run follow press={boss}"]
    # Draw him away from the bar before re-engaging at close range.
    steps += ["aim 145 300 1050 run CROSS@15+4,CROSS@85+4", "aim 120 -250 -10 run CROSS@22+4,CROSS@82+4"]
    steps += [f"chase 0x3A 46470 50 600 -200 1500 run follow press={boss}", "wait 2"] * 10
    return "\n".join(steps) + "\n"


def assist_route():
    # Lure the boss through Bentley's trap, then back toward Murray. Sly never attacks.
    return "\n".join([
        "after-warp 0",
        "waitcmd 2772 200 4000 ever",
        "waitcmd 2772 296 1600 ever",
        "aim 240 270 -470 run CROSS@15+4,CROSS@77+4,CROSS@149+4,CROSS@220+4",
        "aim 220 0 1010 run CROSS@20+4,CROSS@92+4,CROSS@171+4",
        # Aim in world space so the turning camera cannot steer Sly into the wall.
        # Cross Murray's throwing lane and retreat along the back of the bar.
        "aim 360 900 340 run CROSS@20+4,CROSS@110+4,CROSS@200+4,CROSS@290+4",
        "aim 300 650 1010 run CROSS@15+4,CROSS@100+4,CROSS@190+4,CROSS@265+4",
        "aim 300 -300 900 run CROSS@15+4,CROSS@100+4,CROSS@190+4,CROSS@265+4",
        "",
    ])


def check_assists(lines, *, usa):
    bomb, crate = (120909, 120893) if usa else (120915, 120899)
    replay.verify(lines, (
        "flow: world 13 o_bar loaded ",
        "exec 2772 [296] ",
        "exec 2772 [303] ",
        f"trigger3: {bomb} fires ",
        "exec 2772 [322] ",
        "hit3: guard 46470 hp 200/300 ",
        "carry-owner: use 17119 ",
        f"trigger3: {crate} fires ",
        "exec 2772 [276] ",
        "carry-release: frame ",
        "hit3: guard 46470 hp 190/300 ",
    ), strict_events=("hit3: guard 46470 hp ", "carry-release: "), usa=usa)


def check(lines, expected, *, usa=False):
    if expected is None:
        return check_assists(lines, usa=usa)
    placements = set()
    drinkers = {}
    meters = set()
    trace = []
    for line in lines:
        if "spins in one frame" in line:
            raise ValueError(line)
        if line.startswith("addrem "):
            # Hiding a table mug and showing the very same object left both hands empty.
            match = re.search(r"on (?:0 oid 6154|1 oid 5927) owner (?:24|25|26|46470) -> (\w+) cid 0x2F", line)
            if match:
                placements.add(match[1])
        elif line.startswith("smgoal: "):
            match = re.search(r"target (\d+) actor (\d+) sm 6444 goal (1431[012]) set", line)
            if match:
                target, actor, goal = map(int, match.groups())
                sequence = drinkers.setdefault((target, actor), [])
                if not sequence or sequence[-1] != goal:
                    sequence.append(goal)
        elif line.startswith("screenrt: 2743 "):
            match = re.search(r"part (\d+) ratio .* = (\S+)", line)
            if match and 0 < float(match[2]) < 1:
                meters.add(int(match[1]))
        elif line.startswith(("flow:", "jobend3:", "route:", "task3:", "disc:", "save:", "scpt3:", "hit3:")):
            trace.append(line)
    if list(drinkers) != [(24, 24), (120679, 46470), (26, 26), (120680, 46470), (25, 25), (120681, 46470)]:
        raise ValueError(f"Unexpected drinkers {drinkers}")
    for pair, sequence in drinkers.items():
        if sequence != [14310, 14311, 14312]:
            raise ValueError(f"Incomplete drinking animation for {pair}: {sequence}")
    if len(placements) != 12 or not {120803, 120804} <= meters:
        raise ValueError(f"Expected six pairs of mugs and both meters, got {len(placements)} and {meters}")
    # The automated fighter can lose the first boss round. Accept one normal
    # retry only if it resumes at the boss with the whole brawl already cleared.
    retry = ()
    if any(line.startswith("jobend3: job 2730 state 9 ") for line in trace):
        retry = ("jobend3: job 2730 state 9 ", "flow: transition to world 13 requested ",
                 "jobend3: job 2730 state 8 ", "flow: world 13 o_bar reset in place ",
                 "task3: state 2756 -> 2 (state -1)", "task3: state 2763 -> 1 (state -1)")
    replay.verify(trace, (*expected, *retry,
                          "hit3: guard 46470 hp 0/300 ", "task3: state 2763 -> 2 (state 1)",
                          "route: completed at frame ", "jobend3: job 2730 state 1 ",
                          "task3: state 2763 -> 3 (state 2)", "jobend3: job 2730 state 8 ",
                          "flow: transition to world 8 requested ", "flow: world 8 o_ext loaded ",
                          "task3: state 2763 -> 3 (state -1)"))
    print(f"Six drinkers, both meters, three fighters, boss and Outback exit. Retries: {int(bool(retry))}")


if __name__ == "__main__":
    flags = dict(SLY2_LANGUAGE="dutch", SLY2N_RANDSEED="6", SLY2N_ADDREMDBG="1", SLY3_SCREENHOOKPRINT="1",
                 SLY3_SMALATCHPRINT="1", SLY2N_HITDEBUG="1")
    expected = ("flow: world 13 o_bar loaded ", "task3: state 2754 -> 2 (state 1)",
                "task3: state 2756 -> 1 (state 0)", "player 0's character -> 25",
                *(("exec 2761 [5] ",) * 4), "player 0's character -> 24",
                *(("exec 2761 [30] ",) * 10), "player 0's character -> 26",
                *(("exec 2761 [55] ",) * 17), "exec 2761 [62] 12 checkpoint",
                "task3: state 2756 -> 2 (state 1)", "task3: state 2763 -> 1 (state 0)",
                "player 0's character -> 24")
    with tempfile.TemporaryDirectory(prefix="pal-bar-") as directory:
        root = Path(directory)
        (root / "outback-bar.route").write_text(route(), encoding="ascii")
        (root / "bar-assists.route").write_text(assist_route(), encoding="ascii")
        assist_flags = dict(SLY2_LANGUAGE="dutch", SLY2N_HITDEBUG="1", SLY3_TRIGPRINT="1",
                            SLY2N_MURRAYPRINT="1", SLY2N_CARRYPRINT="1")
        scenarios = {"outback-bar": ("13:1805", 19500, flags, expected),
                     "bar-assists": ("13:2763", 5750, assist_flags, None)}
        replay.run(root, scenarios, check, __doc__, sizes={s: "640x480" for s in scenarios},
                   usa_scenarios=("bar-assists",))
