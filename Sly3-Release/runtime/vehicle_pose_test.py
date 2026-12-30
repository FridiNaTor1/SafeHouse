"""Verify the opt-in driver pose trace emitted by the vehicle host.

Run directly against a full moving-exit game.log, or use check_blends from the
replay tests. Local angles catch flips on clip changes, while root-relative
head and hand displacements catch visible snaps introduced by IK afterwards.
"""
import json
import math
from pathlib import Path
import re


def require(condition, reason):
    if not condition:
        raise RuntimeError(reason)


def check_blends(log):
    stages = [
        ("door", r"vehicle driver: actor=24 door-use clip=\d+ "),
        ("entry", r"vehicle driver: actor=24 clip=6484 "),
        ("seated", r"vehicle driver: actor=24 clip=6486 "),
        ("exit", r"vehicle driver: actor=24 clip=6482 "),
        ("walking", r"vehicle spawn: exited oid=\d+, restored=24, parked=1"),
    ]
    blocks = {}
    for name, anchor in stages:
        match = re.search(anchor, log)
        require(match, f"Missing driver stage {name}")
        blocks[name] = match.start()
    require(list(blocks.values()) == sorted(blocks.values()), "Driver stages ran out of order")
    summary = {}
    end = [*list(blocks.values())[1:], len(log)]
    for (name, start), stop in zip(blocks.items(), end):
        block = log[start:stop]
        returning = int(name == "walking")
        samples = re.findall(rf"vehicle pose: actor=24 returning={returning} joints=(\d+) "
                             r"weight=(\S+) step=(\S+)", block)
        require(len(samples) >= 5, f"{name} missing pose samples")
        count = {int(n) for n, _, _ in samples}
        # A zero-scale helper can momentarily drop out of the angular trace.
        # Only nondegenerate rotations count as measurable joints.
        require(min(count) >= 100 and max(count) - min(count) <= 2,
                f"{name} partial or changing joint set: {count}")
        weights = [float(w) for _, w, _ in samples]
        steps = [float(s) for _, _, s in samples]
        require(all(0 <= w <= 1 for w in weights) and all(0 <= s <= 180.1 for s in steps),
                f"{name} invalid blend or angle")
        require(weights[0] < .15 and weights[-1] >= .999 and len(set(weights)) >= 5
                and all(a <= b and b - a < .25 for a, b in zip(weights, weights[1:])),
                f"{name} missing continuous eased transition")
        ramp = weights.index(next(w for w in weights if w >= .999)) + 1
        require(max(steps[:ramp]) < 65, f"{name} local joint snapped during blend: {max(steps[:ramp])} degrees")
        result = summary[name] = dict(joints=min(count), samples=len(samples), blendSamples=ramp,
                                      maxBlendStepDeg=max(steps[:ramp]), maxLocalStepDeg=max(steps))
        if name in ("entry", "seated", "exit"):
            trace = re.findall(r"vehicle pose contacts: head=(\S+) left=(\S+) right=(\S+)", block)
            require(len(trace) >= 5, f"{name} missing post-IK head or hand trace")
            distances = [tuple(map(float, item)) for item in trace]
            require(all(math.isfinite(x) and x >= 0 for row in distances for x in row),
                    f"{name} invalid post-IK displacement")
            result["maxHeadLeftRightCm"] = list(map(max, zip(*distances)))
            require(all(h < 20 and l < 35 and r < 35 for h, l, r in distances),
                    f"{name} head or hands jumped after IK: {result['maxHeadLeftRightCm']} cm")
            if name == "seated":
                stable = distances[ramp + 2:]
                require(len(stable) > 10, "No stable seated interval")
                result["seatedHeadLeftRightCm"] = list(map(max, zip(*stable)))
                require(all(h < 5 and l < 5 and r < 5 for h, l, r in stable),
                        f"Unsteady seated pose: {result['seatedHeadLeftRightCm']} cm")
                # The first frame still uses a partial blend. Require a second
                # measurement at full weight for every hand and foot target.
                contacts = {mount: float(gap) for mount, gap in
                            re.findall(r"vehicle driver: driver_(\w+) contact gap (\S+) cm", log)}
                require(set(contacts) == {"left_foot", "right_foot", "left_grip", "right_grip"}
                        and all(0 <= gap < 1 for gap in contacts.values()),
                        f"Unreached seated controls: {contacts}")
                result["settledContactGapsCm"] = contacts
    return summary


if __name__ == "__main__":
    import argparse
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("log", type=Path)
    args = parser.parse_args()
    print(json.dumps(check_blends(args.log.read_text(encoding="utf-8", errors="replace")), indent=2))
