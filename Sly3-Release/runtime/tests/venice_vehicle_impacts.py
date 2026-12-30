"""Check Canal Coupe or Canal Taxi collisions in an isolated Venice profile.

Run python venice_vehicle_impacts.py EXE PAL_DATA APPROVED_QA_MODS NEW_DIRECTORY
For USA use the matching disc data and approved Mods with --edition USA.
Pass --vehicle canal-taxi for a Taxi-only library or both active garage cards.
Add --render for side-on Vulkan captures of each contact. The harness stages
the car at rest. Only the normal accelerator drives it into the patrol or prop.
No guard or prop position, health, script or AI state is set by the test.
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
    "breakable": ("5960 6470 145", "CROSS@314+120", 465),
}
DRIVER = "vehicle spawn: entered oid=38546, driver=24"
GUARD = re.compile(r"^guards (\d+) t [\d.]+: 19900 (\S+) at (-?\d+) (-?\d+) (-?\d+) "
                   r"stack (.*?) mode .*? hp (-?\d+)/(\d+) ", re.M)
PAIR = re.compile(r"^pox (?:38546 / 19900|19900 / 38546): .*?overlap 1 ", re.M)
CONTACT = re.compile(r"^vehicle guard contact: t (\S+) guard 19900 actor (\S+) driving ([01]) "
                     r"closing (\S+) relative (\S+) threshold (\S+) ", re.M)
REACTION = re.compile(r"^vehicle guard reaction: t (\S+) guard 19900 actor (\S+) hp (\d+) -> "
                      r"(\d+) result (\w+) velocity (\S+) (\S+) (\S+)", re.M)


def run(exe, data, mods, out, case, render, vehicle="canal-coupe", edition="PAL"):
    position, pedal, frames = ROUTES[case]
    moves = "310:38546=" + position
    press = PRESS
    if vehicle == "canal-taxi" and (mods / "Packages/canal-coupe/mod.json").is_file():
        press = press.replace("CROSS@", "RIGHT@17+2,CROSS@")
    if pedal:
        moves = "205:24=8092 1681 167;" + moves
        press += ",TRIANGLE@212+2," + pedal
    options = {
        "SLY3_VEHICLE_SPAWN_TRACE": "1", "SLY3_RCPRINT": "1",
        "SLY3_VEHICLE_FEEDBACK_TRACE": "1", "SLY2N_ACTDEBUG": "1",
        "SLY2N_POXPRINT": "38546", "SLY2N_GUARDLIST": "*1", "SLY2N_GUARDHP": "1",
        "SLY2N_PICKUPPRINT": "1", "SLY2N_FRAMETICK": "10",
    }
    if case == "breakable":
        options.update(SLY2N_BRKDEBUG="2", SLY3_BRKNEAR="800")
    if render:
        options["SLY3_CAMAT"] = ("6400,7080,315,6400,6470,185" if case == "breakable"
                                 else "7400,5040,260,7480,4450,192")
    shots = ",".join(str(i) for i in range(320, min(470, frames), 5))
    for folder in (out, out.with_name(out.name + "-retry")):
        log, err = isolated_capture(exe, data, mods, folder, moves=moves, frames=frames,
                                    press=press, render=render, shots=shots, extra_env=options,
                                    vehicle=vehicle, edition=edition)
        # A cold asynchronous vehicle load can finish after the harness has
        # already staged the driver. Keep that evidence. Repeat the identical
        # route once only when the log proves parking happened too late.
        setup = "setpos: frame 205 oid 24/0 at " if pedal else "tick f 310 "
        first, marker, later = log.partition(setup)
        parked = f"vehicle spawn: {vehicle} parked oid=38546"
        if folder == out and marker and parked not in first and parked in later:
            print(f"{case}: late spawn, replaying once in a fresh profile")
            continue
        result = audit(folder, case, log, err, vehicle, edition)
        result["capture"] = folder.name
        return result


def audit(out, case, log, err, vehicle="canal-coupe", edition="PAL"):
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
    package = json.loads((out / "Mods/Packages" / vehicle / "mod.json").read_bytes())
    # USA does not print a disc banner. The capture checks the disc file.
    matching = (package["regions"] == ["Europe"] and "disc: Europe v1.00 (SCES-53409)" in log
                if edition == "PAL" else package["regions"] == ["USA"] and "disc: Europe" not in log)
    checks = {
        f"isolated {edition} Venice": bool(warp) and matching
            and "save: none" in log and log.count("flow: world ") == 1
            and "world 3 v_ext loaded" in log and "reset in place" not in log,
        f"{vehicle} active and parked before setup": f"sly-runtime: active {vehicle} " in before
            and f"vehicle spawn: {vehicle} parked " in before,
        "driver state": (DRIVER in before) == (case != "parked") and "vehicle spawn: exited" not in after,
        "guest shutdown": f"sly-runtime: released {vehicle}" in log
            and not any(s in log + err for s in ("quarantined", "guest rejected", "guest shutdown failed")),
    }
    if case == "breakable":
        # The same street prop has different disc IDs and several instances.
        # Match its position before the hit and the pointer in the deferred event.
        prop = 154015 if edition == "PAL" else 154007
        intact = f"breakable near: {prop} at (6584 6478 86)"
        prior, hit, later = after.partition("vehicle breakable hit:")
        receiver = re.findall(rf"^breakable {prop} (\S+) contact from 38546: valid 1 event 0 "
                              r"bytes 0x2 filter 0x200$", prior, re.M)
        events = re.findall(rf"^breakable-run: t \S+ oid {prop} (\S+) current 1 of 1 .*"
                            r"hitter 38546 filter 0x200 ", err, re.M)
        impact = re.findall(rf"^vehicle breakable hit: t \S+ prop {prop} contact (\S+) km/h$", after, re.M)
        checks.update({
            "intact prop in the driving lane": intact in prior,
            "physical overlap": bool(re.search(rf"^pox (?:38546 / {prop}|{prop} / 38546): .*overlap 1 ", prior, re.M)),
            "one ram above threshold": len(impact) == 1 and float(impact[0]) > 12,
            "native hit at the original position": f"breakable {prop} hit by 38546 (filter 0x200 bytes 0x2), "
                "event 0 at (6584 6478 86)" in prior,
            "same prop completed its break event once": len(receiver) == 1 and events == receiver,
            "prop no longer intact at close range": bool(hit) and intact not in later and
                any(i >= 440 and hypot(pos[0]-6584, pos[1]-6478) < 175 for i, pos in car.items()),
        })
        return {"passed": all(checks.values()), "checks": checks, "vehicle_peak_kmh": round(peak, 2),
                "prop": prop, "prop_impact_kmh": list(map(float, impact)), "receiver": receiver, "events": events}
    checks.update({
        "live patrol at full health": bool(hp) and hp[0] == 100,
        "car and patrol overlap": bool(first_overlap) and min(distances.values(), default=9999) < 280,
        "actual physical contact": any(row[2] == str(int(case != "parked")) for row in contacts),
    })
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
    parser.add_argument("--vehicle", choices=("canal-coupe", "canal-taxi"), default="canal-coupe")
    parser.add_argument("--edition", choices=("PAL", "USA"), default="PAL")
    args = parser.parse_args()
    if args.mods.resolve() in args.out.resolve().parents:
        parser.error("Use an output directory outside the supplied Mods folder")
    args.out.mkdir(parents=True, exist_ok=False)
    report = {}
    for case in [args.case] if args.case else ROUTES:
        result = run(args.exe, args.data, args.mods, args.out / case, case, args.render, args.vehicle, args.edition)
        report[case] = result
        print(args.vehicle, case, result["vehicle_peak_kmh"], "km/h peak",
              "prop impact km/h" if case == "breakable" else "guard HP",
              result.get("prop_impact_kmh", result.get("seen_hp")))
        for test, ok in result["checks"].items():
            print("  PASS" if ok else "  FAIL", test)
        (args.out / "report.json").write_text(json.dumps(report, indent=2), encoding="utf-8")
    return 0 if all(row["passed"] for row in report.values()) else 1


if __name__ == "__main__":
    sys.exit(main())
