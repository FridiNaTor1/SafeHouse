"""Derive an edition's object and option ids from two extracted installations and check Sly3-Release/regionids.cpp.

    python tools/sly3-pal/region_ids.py USA_DATA EUROPE_DATA [--table Europe]

The worlds of every edition hold the same groups, objects and scripts, so a USA id and its counterpart sit at the same
place. Object records are paired by group, order and class, script literals by module and position. The tool prints the
ranges it finds and compares each pair with the tables the game uses. Installed data is only read.
"""

import argparse
from collections import Counter, defaultdict
import json
from pathlib import Path
import re

FIRST_MOVED = 51504  # ids below this one also occur as text, task and job numbers in scripts
OPTION = re.compile(r"\(<(?:geto|seto!|addo|ensureo)>\s+(?:\([^()]*(?:\([^()]*\)[^()]*)*\)|\S+)\s+(\d+)")
TOKEN = re.compile(r'"(?:\\.|[^"\\])*"|[^\s()]+|[()]')
NUMBER = re.compile(r"\d+")


def load_world(path):
    world = json.loads(path.read_bytes())
    names, seen = {}, Counter()
    for group in world["groups"]:
        name = group["folder"].split(" ", 1)[1]
        names[group["index"]] = (name, seen[name])
        seen[name] += 1
    objects, modules = {}, {}
    for part in world["parts"]:
        if part["kind"] == "objects" and part.get("objects"):
            objects[names[part["group"]]] = [(o["cid"], o["oid"]) for o in part["objects"]]
        elif part["kind"] == "scripts" and part.get("format") == "splice-text":
            text = re.sub(r"(?m)^;.*$", "", (path.parent / part["file"]).read_text(encoding="utf-8"))
            modules[names[part["group"]]] = re.split(r"(?m)^\(module ", text)
    return objects, modules


def load(root):
    return {p.parent.name: load_world(p) for p in sorted((root / "Worlds").glob("*/*.world.json"))}


def table(source, kind, edition):
    body = re.search(rf"\bs_a{kind}{edition}\[\]\s*=\s*\{{(.*?)\}};", source, re.S)
    if body is None:
        raise SystemExit(f"regionids.cpp has no s_a{kind}{edition}")
    return [(int(a), int(b)) for a, b in re.findall(r"\{(\d+),\s*(-?\d+)\}", body[1])]


def mapped(ranges, value):
    delta = 0
    for first, step in ranges:
        if value >= first:
            delta = step
    return value + delta


def ranges_of(pairs):
    result = []
    for usa in sorted(pairs):
        delta = pairs[usa].most_common(1)[0][0] - usa
        if not result or result[-1][2] != delta:
            result.append([usa, usa, delta, 0])
        result[-1][1] = usa
        result[-1][3] += 1
    return result


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("usa", type=Path)
    parser.add_argument("other", type=Path)
    parser.add_argument("--table", default="Europe", help="the edition's name in regionids.cpp")
    args = parser.parse_args()
    usa, other = load(args.usa), load(args.other)
    if not usa or usa.keys() != other.keys():
        raise SystemExit("The two installations do not have the same worlds")
    source = (Path(__file__).resolve().parents[2] / "Sly3-Release/regionids.cpp").read_text(encoding="utf-8")
    oids, optids = table(source, "oid", args.table), table(source, "optid", args.table)

    objects, literals, options = (defaultdict(Counter) for _ in range(3))
    missing, extra, uneven = [], [], 0
    for world in usa:
        (objects_a, modules_a), (objects_b, modules_b) = usa[world], other[world]
        for group in objects_a.keys() | objects_b.keys():
            a, b = objects_a.get(group, []), objects_b.get(group, [])
            if [cid for cid, _ in a] == [cid for cid, _ in b]:
                for (_, x), (_, y) in zip(a, b):
                    objects[x][y] += 1
            expected = {(cid, mapped(oids, oid)) for cid, oid in a}
            missing += [(world, group[0], *o) for o in sorted(expected - set(b))]
            extra += [(world, group[0], *o) for o in sorted(set(b) - expected)]
        for group in modules_a.keys() & modules_b.keys():
            for x, y in zip(modules_a[group], modules_b[group]):
                tokens_a, tokens_b = TOKEN.findall(x), TOKEN.findall(y)
                if len(tokens_a) != len(tokens_b):
                    uneven += 1
                    continue
                for p, q in zip(tokens_a, tokens_b):
                    if NUMBER.fullmatch(p) and NUMBER.fullmatch(q) and FIRST_MOVED - 10 <= int(p) < 200000:
                        literals[int(p)][int(q)] += 1
                for p, q in zip(OPTION.findall(x), OPTION.findall(y)):
                    if int(p) < FIRST_MOVED:
                        options[int(p)][int(q)] += 1

    failures = 0
    for label, pairs, ranges in (("objects", objects, oids), ("script ids", literals, oids), ("options", options, optids)):
        print(f"{label}: {len(pairs)} ids")
        for first, last, delta, count in ranges_of(pairs):
            print(f"  {first}..{last} {delta:+d} ({count})")
        for value, found in sorted(pairs.items()):
            for actual, count in found.items():
                # Round numbers are lengths, speeds and flags, equal on every disc.
                if actual != mapped(ranges, value) and not (label == "script ids" and actual == value):
                    failures += 1
                    print(f"  FAIL {value} -> {actual} ({count}x), the table gives {mapped(ranges, value)}")
    for world, group, cid, oid in missing:
        failures += 1
        print(f"FAIL {world}/{group}: no object {oid} of class 0x{cid:X}")
    for world, group, cid, oid in extra:
        print(f"only in the second installation: {world}/{group} class 0x{cid:X} object {oid}")
    print(f"{uneven} script modules differ in length and were not compared")
    print("FAILED" if failures else "PASS", f"({failures} mismatches)")
    raise SystemExit(bool(failures))


if __name__ == "__main__":
    main()
