"""Compare two extracted retail installations without starting SafeHouse."""

import argparse
import json
from pathlib import Path
import re
import struct


def load_worlds(root, serial):
    meta = json.loads((root / "installation.json").read_bytes())
    if meta["game"] != "sly3" or meta["serial"] != serial:
        raise ValueError(f"Expected an extracted {serial} installation at {root}")
    return {p.parent.name: p for p in (root / "Worlds").glob("*/*.world.json")}


def only(items, label):
    values = list(items)
    if len(values) != 1:
        raise ValueError(f"Expected one {label}, got {len(values)}")
    return values[0]


def progress(manifest):
    parts = json.loads(manifest.read_bytes())["parts"]
    path = only((p["file"] for p in parts if p["kind"] == "progress"), "progress table")
    data = (manifest.parent / path).read_bytes()
    if not data:
        raise ValueError(f"Empty progression table in {manifest}")
    return data


def objects(manifest, group):
    world = json.loads(manifest.read_bytes())
    index = only((g["index"] for g in world["groups"] if g["folder"].endswith(" " + group)), group)
    part = only((p for p in world["parts"] if p["kind"] == "objects" and p["group"] == index), group)
    return part["objects"], (manifest.parent / part["file"]).read_bytes()


def require_object(records, cid, oid):
    return only((obj for obj in records if obj["cid"] == cid and obj["oid"] == oid), f"cid {cid}, oid {oid}")


def check_objects(worlds, region, viewer_id, chopper_id, tank_id):
    # Read the IDs the game actually uses, in CampaignObjectIds field order.
    header = Path(__file__).resolve().parents[2] / "Sly3-Release/game/campaignids3.h"
    fields = re.search(rf"\b{region}CampaignObjects\s*\{{([^}}]+)\}}", header.read_text(encoding="utf-8"))
    if fields is None:
        raise ValueError(f"Missing {region}CampaignObjects")
    painting, path, hook, turret = map(int, fields[1].split(","))
    records, _ = objects(worlds["h_ext"], "h_ext_heist_rowboat")
    require_object(records, 9, path)

    # Object references inside the retail viewer, helicopter and tank records.
    for world, group, cid, oid, offset, expected in (
        ("v_apt", "v_apt_disguise", 71, viewer_id, 112, painting),
        ("h_ext", "rc_chopper", 49, chopper_id, 6376, hook),
        ("h_ext", "npc_tank", 47, tank_id, 22018, turret),
    ):
        records, data = objects(worlds[world], group)
        owner = require_object(records, cid, oid)
        if offset + 4 > owner["size"]:
            raise ValueError(f"Truncated {group} record")
        actual, = struct.unpack_from("<I", data, owner["offset"] + offset)
        if actual != expected:
            raise ValueError(f"{region} {group} references {actual}, expected {expected}")
        if group == "v_apt_disguise":
            require_object(records, 158, painting)
    print(f"{region.upper()} painting {painting}, path {path}, hook {hook}, turret {turret}")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("pal", type=Path)
    parser.add_argument("usa", type=Path)
    args = parser.parse_args()
    pal = load_worlds(args.pal, "SCES-53409")
    usa = load_worlds(args.usa, "SCUS-97464")
    if len(pal) != 39 or pal.keys() != usa.keys() or "dvd_menu" not in pal:
        raise ValueError(f"Expected 39 shared folders, found {len(pal)} PAL and {len(usa)} USA. "
                         f"Unmatched folders {sorted(pal.keys() ^ usa.keys())}")
    for world in sorted(pal):
        if progress(pal[world]) != progress(usa[world]):
            raise ValueError(f"Different progression tables for {world}")
    print("Matching progression tables for 38 playable maps and dvd_menu")
    check_objects(pal, "pal", 140057, 68723, 113916)
    check_objects(usa, "usa", 140051, 68717, 113910)


if __name__ == "__main__":
    main()
