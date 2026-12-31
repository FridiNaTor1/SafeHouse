"""Replay the Holland hotel's scripted outfits and gadget locks with stock button input (PAL or USA)."""
import math
import re
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent / "sly3-pal"))
import replay

# A checkpoint has no prior purchase history. Bind the real buttons without
# granting the whole inventory or forcing an outfit or player switch.
def scenario(start, frames, slots, actor):
    flags = dict(SLY2_LANGUAGE="dutch", SLY3_GADGETSLOTS=slots,
                 SLY2N_GADGETPRINT="1", SLY3_OUTFITPRINT="1",
                 SLY2N_HZPRINT="90" if start == 2985 else "30")
    return f"16:{start}", frames, flags, (start, actor)


CASES = {
    "hotel-roster": scenario(2985, 23000, "38,-1,-1", 24),
    "hotel-helmet": scenario(3070, 535, "38,-1,-1", 24),
}


def wear(item, actor):
    return f"outfit 1880: wears {item} (player {actor})"


def verify(lines, case, *, usa=False):
    start, actor = case
    roster = start == 2985
    blocked = f"gadget: player {actor} menu locked by script"
    goals = ["flow: world 16 h_hotel loaded "]
    if start != 3070:
        goals.extend(wear(1884, who) for who in (24, 26, 25))
    if roster:
        goals.extend(("exec 2986 [9] 15 vcall15", wear(-1, 25), "exec 2986 [10] 46 openbinoc",
                      "exec 2986 [11] 52 dialog", "exec 2986 [29] 15 vcall15", wear(1884, 25),
                      "task3: state 2985 -> 2 (state 1)", "task3: state 2987 -> 1 "))
    goals.append(f"hotel: player {actor} current ")
    if roster:
        goals.append("gadget: sly can't use 138 now")
    goals.append(blocked)
    if start == 3070:
        goals.append("gadget: sly can't use 138 now")
    if roster:
        goals.extend(("exec 2993 [216] 1E chkptasks", "task3: state 2987 -> 2 (state 1)",
                      "task3: state 2994 -> 1 (state 0)", wear(-1, 24),
                      "flow: transition to world 15 requested ", "flow: world 15 h_ext loaded ",
                      "task3: state 2994 -> 2 (state 1)", "task3: state 2996 -> 1 (state 0)",
                      "hotel: player 24 current ", "gadget: sly starts 138 ", wear(1881, 24),
                      "gadget: sly starts 138 ", wear(-1, 24), "gadget: key "))

    def checked():
        inside = observing = moved = False
        for line in lines:
            if line.startswith("flow: world "):
                inside = line.startswith("flow: world 16 h_hotel ")
            if inside and (line.startswith("gadget: key ") or re.match(r"gadget: \w+ starts ", line)):
                raise ValueError(f"Gadget access during lock: {line.strip()}")
            if start == 3070 and line.startswith("outfit 1880: wears 1884 "):
                raise ValueError("Unexpected pilot uniform on the Viking helmet task")
            if roster and not inside and line.startswith("gadget: player 24 menu locked "):
                raise ValueError("Hotel lock persisted outdoors")
            if (roster and line.startswith("gadget: key ")) or (start == 3070 and line.startswith(blocked)):
                observing = True
            if observing and line.startswith("hz "):
                speed = re.search(r" vel ([-.\d]+) ([-.\d]+) ", line)
                if speed and math.hypot(*map(float, speed.groups())) > 20:
                    moved = True
            if line.startswith("route: completed ") and start in (2985, 3070) and not moved:
                raise ValueError("No movement after Select")
            yield re.sub(r"^route: step \d+'s player (\d+) current ", r"hotel: player \1 current ", line)

    replay.verify(checked(), goals, strict_events=("outfit 1880: wears ",), usa=usa)


if __name__ == "__main__":
    replay.run(HERE, CASES, verify, __doc__, usa_scenarios=CASES)
