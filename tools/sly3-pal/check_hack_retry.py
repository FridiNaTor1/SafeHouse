"""Check two native Sly 3 board retries with the original controller input route.

Feed stdout from a fixed-dt seed 100 replay. The levels themselves ask for the retry
(jobend 9,8,0 without a confirmation screen). A full HP bar cannot prove recovery.
Use SLY2N_HACKPRINT, SLY3_JOBENDPRINT, SLY3_BCASTPRINT, SLY2N_TRANSLOG and SLY3_TASKPRINT.
"""
import re

# checkpoint, frame limit for the short exercise, job, active task, first movement after restart
CASES = {
    "windmill-four": ("15:3196", 1500, 3164, 3198, 21),
    "webcam": ("28:3578", 1790, 3540, 3578, 6),
}


def check_retry(lines, name, usa=False):
    """Raise on a missing retry, a ship still disabled on reset, or any replacement for player action."""
    checkpoint, _, job, task, move_step = CASES[name]
    world = checkpoint.split(":")[0]
    ship = 68931 if usa else 68937
    lines = list(lines)

    def first(event, start=0, stop=None):
        for i in range(start, len(lines) if stop is None else stop):
            if lines[i].startswith(event):
                return i
        raise ValueError(f"{name}: missing {event}")

    def expect(pattern, start, stop, detail):
        for i in range(start, stop):
            if re.search(pattern, lines[i]):
                return i
        raise ValueError(f"{name}: missing {detail}")

    load = first(f"flow: world {world} ")
    save = first("save: none")
    if save >= load or " loaded " not in lines[load]:
        raise ValueError(f"{name}: expected a fresh profile")
    if usa:
        if any(s.startswith("disc: ") and not s.startswith("disc: USA (SCUS-97464)") for s in lines):
            raise ValueError(f"{name}: unexpected disc")
    else:
        first("disc: Europe v1.00 (SCES-53409)")
    state = f"hack3 ship {ship}: state "
    job_end = f"jobend3: job {job} state "
    original = first(state + "0 -> 1 ", load)
    active = first(f"task3: state {task} -> 1 ", original)
    zero = expect(rf"^hack {ship}: hit \d+ -> hp 0 at t ", active, len(lines), "fatal hit")
    dead = first(state + "1 -> 6 ", zero)
    fail = first(job_end + "9 ", dead)
    restart = first(job_end + "8 ", fail)
    reset = first(f"flow: world {world} ", restart)
    if " reset in place " not in lines[reset]:
        raise ValueError(f"{name}: missing in-place restart")
    first(state + "6 -> -1 ", dead, reset)
    resumed = first(job_end + "0 ", reset)
    # A hit revives the broken implementation via -1 -> 2 -> 1. Only a fresh
    # controller-driven 0 -> 1 before the next hit counts as restoration.
    hit = next((i for i in range(resumed, len(lines)) if lines[i].startswith(f"hack {ship}: hit ")), len(lines))
    ready = first(state + "0 -> 1 ", resumed, hit)
    first(state + "-1 -> 0 ", reset, ready)
    task_live = first(f"task3: state {task} -> 1 ", resumed, hit)
    steering = first(f"route: step {move_step - 1} at frame ", task_live, hit)
    if ready >= steering:
        raise ValueError(f"{name}: controller was attached after input began")
    hp = expect(rf"^hack3 ship {ship} t .*: state 1 hp 100/100 ", ready, hit, "full health in playable state")
    move = first(f"route: step {move_step} at frame ", steering, hit)
    if name == "windmill-four":
        # A shot fired by this ship on the new board. A dead enemy on its own
        # could have been hit by another AI object or a leftover projectile.
        target = "(?:92977|74210|115528)" if usa else "(?:92983|74216|115534)"
        first_action = expect(rf"^hack {target}: hit .* shooter {ship} at ", steering, hit, "player shot before incoming damage")
    else:
        # The first ring breaks into three stages. The route has to pass through it.
        ring = f"task3: broadcast 0x4B object {78454 if usa else 78460} "
        first_action = first(ring, steering, hit)
        second = first(ring, first_action + 1)
        third = first(ring, second + 1)
        if third > first("route: completed at frame ", move):
            raise ValueError("webcam: ring opened only after the replay")
    end = first("route: completed at frame ", max(hp, move, first_action))
    if any(re.match("route: .*(fail|timeout|unknown|invalid|broadside)", line) for line in lines):
        raise ValueError(f"{name}: route error")
    if sum(" reset in place " in x for x in lines) != 1:
        raise ValueError(f"{name}: repeated reset")
    if any("put by the route" in x or "reset (method 1368)" in x for x in lines):
        raise ValueError(f"{name}: direct control override")
    if sum(s.startswith("flow: world ") and " loaded " in s for s in lines[:end + 1]) != 1:
        raise ValueError(f"{name}: extra world load")
    if [x.split()[4] for x in lines[:end + 1] if x.startswith(job_end)] != ["9", "8", "0"]:
        raise ValueError(f"{name}: unexpected end states")
    return [lines[i].strip() for i in (zero, reset, ready, hp, first_action, move, end)]


if __name__ == "__main__":
    from pathlib import Path
    from hack_regions import fire_targets
    import replay

    flags = {"SLY2_LANGUAGE": "dutch", "SLY2N_HACKPRINT": "1", "SLY3_BCASTPRINT": "1"}
    cases = {name + "-retry": (slot, frames, flags, name)
             for name, (slot, frames, *_) in CASES.items()}
    replay.run(Path(__file__).resolve().parent, cases, check_retry, __doc__,
               usa_scenarios=tuple(cases), translate_inputs=fire_targets,
               sizes={name: "800x450" for name in cases})
