"""Check Canal Coupe guard collisions in an isolated PAL Venice profile.

Run python venice_vehicle_impacts.py EXE PAL_DATA APPROVED_QA_MODS NEW_DIRECTORY
Add --render for side-on Vulkan captures of each contact. The harness stages
the car at rest. Only the normal accelerator input drives it into the patrol.
No guard position, health, script or AI state is set by the test.
"""

import argparse
import json
from math import hypot
from pathlib import Path
import re
import sys

from venice_vehicle_guards import PRESS, isolated_capture

# name -> car start (cm), pedal, frame limit. In the first case the guard
# approaches a parked vehicle by itself. Stop the gentle test before the
# guard's separate rush towards the player in the car.
ROUTES = {
    "parked": ("7220 4520 118", None, 418),
    "gentle": ("7310 4460 108", "CROSS@320+36", 368),
    "fast": ("6820 4520 176", "CROSS@314+120", 540),
}
DRIVER = "vehicle spawn: entered oid=38546, driver=24"
GUARD = re.compile(r"^guards (\d+) t [\d.]+: 19900 (\S+) at (-?\d+) (-?\d+) (-?\d+) "
                   r"stack (.*?) mode .*? hp (-?\d+)/(\d+) ", re.M)
PAIR = re.compile(r"^pox (?:38546 / 19900|19900 / 38546): .*?overlap 1 ", re.M)
CONTACT = re.compile(r"^vehicle guard contact: t (\S+) guard 19900 actor (\S+) driving ([01]) "
                     r"closing (\S+) relative (\S+) threshold (\S+) ", re.M)
REACTION = re.compile(r"^vehicle guard reaction: t (\S+) guard 19900 actor (\S+) hp (\d+) -> "
                      r"(\d+) result (\w+) velocity (\S+) (\S+) (\S+)", re.M)


def run(exe, data, mods, out, case, render):
    position, pedal, frames = ROUTES[case]
    moves = "310:38546=" + position
    press = PRESS
    if pedal:
        moves = "205:24=8092 1681 167;" + moves
        press += ",TRIANGLE@212+2," + pedal
    options = {
        "SLY3_VEHICLE_SPAWN_TRACE": "1", "SLY3_RCPRINT": "1",
        "SLY3_VEHICLE_FEEDBACK_TRACE": "1", "SLY2N_ACTDEBUG": "1",
        "SLY2N_POXPRINT": "38546", "SLY2N_GUARDLIST": "*1", "SLY2N_GUARDHP": "1",
        "SLY2N_PICKUPPRINT": "1",
    }
    if render:
        options["SLY3_CAMAT"] = "7400,5040,260,7480,4450,192"
    shots = ",".join(str(i) for i in range(320, min(470, frames), 5))
    log, err = isolated_capture(exe, data, mods, out, moves=moves, frames=frames,
                                press=press, render=render, shots=shots, extra_env=options)
    return audit(out, case, log, err)


def audit(out, case, log, err):
    # Use the actual player's guard instance. 19900 is shared by other
    # concurrently patrolling actors, and a slot can be reused after a KO.
    before, warp, after = log.partition("setpos: frame 310 oid 38546/0 at ")
    car = {}
    frame = -1
    with (out / "frames.txt").open() as f:
        for line in f:
            if line.startswith("F "):
                frame = int(line.split()[1])
            elif line.startswith("85 38546 ") and frame > 310:
                car[frame] = tuple(map(float, line.split()[3:6]))
    guards = {}
    for row in GUARD.finditer(after):
        f, actor, x, y, z, job, hp, maximum = row.groups()
        guards.setdefault(actor, {})[int(f)] = (int(x), int(y), int(z), job, int(hp), int(maximum))

    def gap(a, b):
        return hypot(a[0] - b[0], a[1] - b[1])

    near = [(gap(car[i], row), actor, i) for actor, timeline in guards.items()
            for i, row in timeline.items() if 314 <= i < 325 and i in car]
    actor = min(near)[1] if near else None
    samples = guards.get(actor, {})
    distances = {i: gap(car[i], row) for i, row in samples.items() if i in car}
    # cm/frame at the test harness' fixed 59.94 Hz converted to km/h.
    speeds = {i: gap(pos, car[i-1]) * 0.036 / 0.016683
              for i, pos in car.items() if i - 1 in car}
    hp = [row[4] for row in samples.values()]
    first_overlap = PAIR.search(after)
    contacts = [row for row in CONTACT.findall(after) if row[1] == actor]
    reactions = [row for row in REACTION.findall(after) if row[1] == actor]
    knocked_out = re.findall(r"^guard 19900 knocked out: (\d+) coins", after, re.M)
    # "collected" runs at the start of the HUD animation. The actual wallet
    # changes when the coin reaches the counter, potentially many frames later.
    drops = re.findall(r"^drops: (\d+) of (\d+) \(cid 0x67\)", after, re.M)
    balances = [int(n) for n in re.findall(r"^pickup: coin credited, balance (\d+)", after, re.M)]

    def eligible(contact):
        _, _, driver, closing, relative, limit = contact
        return driver == "1" and min(float(closing), float(relative)) > float(limit)

    moving = [row for row in contacts if eligible(row)]
    # This approach is along +X. Compare world positions from the actual
    # guard job before and after the impact, independently of the trace.
    displacement = 0
    if moving and samples:
        start = round(float(moving[0][0]) / 0.016683)
        prior = samples.get(start - 1)
        if prior:
            displacement = max((row[0] - prior[0] for i, row in samples.items()
                                if start <= i < start + 60), default=0)
    peak = max(speeds.values(), default=0.0)
    checks = {
        "isolated PAL Venice": bool(warp) and "disc: Europe v1.00 (SCES-53409)" in log
            and "save: none" in log and log.count("flow: world ") == 1
            and "world 3 v_ext loaded" in log and "reset in place" not in log,
        "Canal Coupe active and parked before setup": "sly-runtime: active canal-coupe " in before
            and "vehicle spawn: canal-coupe parked " in before,
        "driver state": (DRIVER in before) == (case != "parked") and "vehicle spawn: exited" not in after,
        "live patrol at full health": bool(hp) and hp[0] == 100,
        "car and patrol overlap": bool(first_overlap) and min(distances.values(), default=9999) < 280,
        "actual physical contact": any(row[2] == str(int(case != "parked")) for row in contacts),
        "guest shutdown": "sly-runtime: released canal-coupe" in log
            and not any(s in log + err for s in ("quarantined", "guest rejected", "guest shutdown failed")),
    }
    if case == "fast":
        checks["normal acceleration above threshold"] = bool(moving) and peak >= 30
        checks["single knockout on impact"] = len(reactions) == 1 and reactions[0][2:5] == ("100", "0", "ko")
        checks["guard HP reaches zero"] = bool(hp) and min(hp) == 0
        checks["native knockout job"] = len(knocked_out) == 1 and any(
            "A3" in row[3].split() for row in samples.values())
        checks["guard displaced in travel direction"] = displacement > 15
        amount = int(knocked_out[0]) if knocked_out else 0
        checks["patrol drops real coins"] = amount > 0 and drops == [(str(amount), str(amount))]
        checks["visible rising arc before collection"] = len(re.findall(
            r"^pickup \d+ \(cid 0x67\): state 3 -> 2 ", after, re.M)) == amount > 0
        checks["wallet credited once per coin"] = balances == list(range(1, amount + 1)) and amount > 0
    else:
        checks["no guard damage or knockout"] = bool(hp) and min(hp) == hp[0] and not (
            moving or reactions or knocked_out)
        checks["no coin reward"] = not (drops or balances)
        if case == "gentle":
            checks["driver approaches below threshold"] = any(
                3 < peak < float(c[5]) and 3 < float(c[3]) < float(c[5]) for c in contacts)
        else:
            checks["guard approaches unattended car"] = bool(distances) and (
                max(distances.values()) - min(distances.values()) > 75)
    return {"passed": all(checks.values()), "checks": checks, "actor": actor,
            "vehicle_peak_kmh": round(peak, 2), "seen_hp": sorted(set(hp)),
            "minimum_distance_cm": round(min(distances.values(), default=9999), 2),
            "coin_drops": drops, "wallet_balances": balances,
            "contact_count": len(contacts), "first_contact": contacts[:1],
            "first_above_threshold": moving[:1], "reactions": reactions,
            "guard_forward_displacement_cm": displacement}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("exe", "data", "mods", "out"):
        parser.add_argument(name, type=Path)
    parser.add_argument("--render", action="store_true")
    parser.add_argument("--case", choices=ROUTES, help="Run one contact scenario")
    args = parser.parse_args()
    if args.mods.resolve() in args.out.resolve().parents:
        parser.error("Use an output directory outside the supplied Mods folder")
    args.out.mkdir(parents=True, exist_ok=False)
    report = {}
    for case in [args.case] if args.case else ROUTES:
        result = run(args.exe, args.data, args.mods, args.out / case, case, args.render)
        report[case] = result
        print(case, result["vehicle_peak_kmh"], "km/h, guard HP", result["seen_hp"])
        for test, ok in result["checks"].items():
            print("  PASS" if ok else "  FAIL", test)
        (args.out / "report.json").write_text(json.dumps(report, indent=2), encoding="utf-8")
    return 0 if all(row["passed"] for row in report.values()) else 1


if __name__ == "__main__":
    sys.exit(main())
