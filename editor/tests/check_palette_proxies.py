"""Verify the native inventory against the caller's own v_ext installation.

Run with --fixtures to print the commands for a fresh editor project. Pass
--log <editor.log> instead to check the results from that native run. This
test never starts the editor or changes the installation.
"""
import argparse
from collections import Counter
import json
import math
from pathlib import Path
import struct


def require(condition, message):
    if not condition:
        raise ValueError(message)


def fixtures(world):
    # The table and tree IDs differ between regions. Resolve their groups by
    # name, then read the actual headers, transforms and placement IDs.
    data = json.loads(world.read_bytes())
    require(data["code"] == "v_ext", "Expected Venice exterior")
    groups = data["groups"]
    table = (world.parent / "World" / "Groups.bin").read_bytes()
    start = len(table) - len(groups) * 88
    require(struct.unpack_from("<h", table, start - 2)[0] == len(groups), "Unexpected group table")
    targets = {"table_cafe": 20, "v_tree": 3}
    ids = {struct.unpack_from("<i", table, start + group["index"] * 88 + 72)[0]: group["name"][4:]
           for group in groups if group["name"][4:] in targets}
    rows = {name: {} for name in targets}
    for part in data["parts"]:
        if not part.get("objects") or groups[part["group"]]["name"][4:] != "v_ext":
            continue
        path = (world.parent / part["file"]).resolve()
        require(path.is_relative_to(world.parent.resolve()), "Unexpected object path")
        raw = path.read_bytes()
        for row, obj in enumerate(part["objects"]):
            offset = obj["offset"]
            if obj["cid"] != 8 or raw[offset] != 0:
                continue
            # Unconditional top-level proxy. Position is the last three
            # components of the 48-byte instance matrix.
            target, mode, parent, *matrix = struct.unpack_from("<ibh12f", raw, offset + 13)
            if target not in ids or mode > 0 or parent != -1:
                continue
            rows[ids[target]][part["group"], row] = (obj["oid"], tuple(matrix[-3:]))
    result = {}
    for name, placements in rows.items():
        counts = Counter(oid for oid, _ in placements.values())
        placements = {k: v for k, v in placements.items() if counts[v[0]] > 1}
        require(len(placements) == targets[name], f"Unexpected {name} count: {len(placements)}")
        keys = {oid for oid, _ in placements.values()}
        require(len(keys) == 1, f"Expected a repeated proxy ID for {name}")
        require(len(set(placements.values())) == len(placements), f"Unexpected coincident {name} placements")
        result[keys.pop()] = {key: pos for key, (_, pos) in placements.items()}
    return result


def verify(expected, output):
    seen = set()
    for oid, placements in expected.items():
        prefix = f"editor: proxy oid={oid} "
        lines = [line.split(prefix, 1)[1] for line in output.splitlines() if prefix in line]
        count = len(placements)
        require(len(lines) == count, f"Expected {count} tiles for {oid}, found {len(lines)}")
        summary = f"editor: proxy audit oid={oid} records={count} shown={count} wrong=0 stale=0 dirty=0"
        require(summary in output, f"Missing clean audit for {oid}")
        matched = set()
        for line in lines:
            fields = dict(entry.split("=", 1) for entry in line.split())
            key = int(fields["group"]), int(fields["row"])
            require(key in placements and key not in matched, f"Unexpected or repeated source row {key}")
            matched.add(key)
            for column in ("record", "matrix", "live"):
                token = column, int(fields[column])
                require(token not in seen and token[1] >= (1 if column == "matrix" else 0), f"Invalid or shared {token}")
                seen.add(token)
            require(fields["valid"] == "1" and int(fields["entries"]) > 0, f"Invalid thumbnail parts at {key}")
            point = [float(s) for s in fields["xyz"].split(",")]
            require(len(point) == 3 and math.dist(placements[key], point) <= 0.1, f"Incorrect placement at {key}")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("world", type=Path, help="Worlds/v_ext/v_ext.world.json")
    mode = parser.add_mutually_exclusive_group(required=True)
    mode.add_argument("--fixtures", action="store_true")
    mode.add_argument("--log", type=Path)
    args = parser.parse_args()
    expected = fixtures(args.world)
    if args.fixtures:
        print("Source rows only. Run the native editor with the matching installation and an empty project.")
        print('--editor 3 --editor-hidden --editor-do "' + "".join(f"inventoryproxy:{oid};" for oid in expected) + 'quit"')
    else:
        verify(expected, args.log.read_text(encoding="utf-8", errors="replace"))
        print("Native inventory audit passed for", sum(map(len, expected.values())), "placements")


if __name__ == "__main__":
    main()
