"""Read-only regression checks for installed Studio object containers. No asset writes."""
import argparse
import collections
import concurrent.futures
import json
import math
import struct
from pathlib import Path
import subprocess


def characters(root):
    groups = collections.defaultdict(list)
    manifest = json.loads((root / "extraction_manifest.json").read_bytes())
    for world in manifest["worlds"]:
        code = world["code"]
        directory = root / "Worlds" / code
        index = directory / (code + ".world.json")
        if not index.is_file():
            continue
        data = json.loads(index.read_bytes())
        names = {r["index"]: r["name"].removeprefix("FK$X") for r in data["groups"]}
        for part in data["parts"]:
            for obj in part.get("objects", ()):
                oid, cid = obj["oid"], obj["cid"]
                if oid > 0 and 0x33 <= cid <= 0x43:
                    path = (directory / part["file"]).resolve(strict=True)
                    assert path.is_relative_to(directory.resolve())
                    groups[names[part["group"]], cid].append((code, path, oid, cid))
    assert groups, "No character records found"
    return groups


def run(reader, *args, fail=False):
    result = subprocess.run([reader, *map(str, args)], capture_output=True, timeout=15)
    if fail:
        assert result.returncode and not result.stdout and result.stderr, (args, result.stderr)
        return
    assert result.returncode == 0, (args, result.stderr)
    return json.loads(result.stdout)


def valid_pose(pose, count):
    return len(pose) == count and all(len(node) == 12 and all(map(math.isfinite, node)) for node in pose)


def check_actor(reader, actor, frames):
    world, source, oid, cid = actor
    data = run(reader, source, oid, cid)
    parents, clips = data["parents"], data["clips"]
    assert parents and all(-1 <= parent < node for node, parent in enumerate(parents))
    assert valid_pose(data["rest"], len(parents))
    assert data["skipped"] >= 0 and len({c["offset"] for c in clips}) == len(clips)
    assert all(0 < c["offset"] < source.stat().st_size and c["ticks"] > 0 and c["rate"] > 0 for c in clips)
    moving = [row for row in clips if not row.get("pose")]
    held = [row for row in clips if row.get("pose")]
    if frames and held:
        clip = min(held, key=lambda row: row["ticks"])
        preview = run(reader, source, oid, cid, clip["offset"])
        assert all(preview[k] == clip[k] for k in ("id", "ticks", "rate", "pose"))
        sequence = preview["frames"]
        assert len(sequence) == clip["ticks"] + 1 and valid_pose(sequence[0], len(parents))
        assert sequence[0] != data["rest"] and all(p == sequence[0] for p in sequence)
    if frames and moving:
        # Use the byte offset, never just the ID. Some graphs reuse an ID.
        # These poses have an optional non-negative Splice module. The motion
        # reader does not load or execute it. The numbers are common to PAL/USA.
        scripted = {(0x34, 24): 751, (0x35, 26): 6418, (0x36, 25): 751,
                    (0x37, 29): 34995, (0x38, 30): 1794, (0x39, 31): 35132,
                    (0x3B, 27899): 16392, (0x3C, 28): 8853}.get((cid, oid))
        if scripted is None:
            clip = min(moving, key=lambda row: abs(row["ticks"] - 60))
        else:
            clip, = (row for row in moving if row["id"] == scripted)
            with source.open("rb") as stream:
                stream.seek(clip["offset"])
                selector = stream.read(1)[0]
                assert selector in (0, 1)
                if selector == 1:
                    stages, keys = stream.read(2)
                    stream.seek(stages * 2 + keys * 4, 1)
                kind, identifier, module = struct.unpack("<HIh", stream.read(8))
                assert (kind, identifier) == (0x82, scripted) and module >= 0
        preview = run(reader, source, oid, cid, clip["offset"])
        assert all(preview[k] == clip[k] for k in ("id", "ticks", "rate"))
        poses = preview["frames"]
        assert len(poses) == clip["ticks"] + 1 and all(valid_pose(p, len(parents)) for p in poses)
        assert any(pose != poses[0] for pose in poses)
    return len(clips), data["skipped"], len(parents), max((c["ticks"] for c in clips), default=0)


def verify(reader, root, all_records, workers=4):
    groups = characters(root)
    selected = {name: next((row for row in rows if row[0] == "i_trainer"), rows[0])
                for name, rows in groups.items()}
    tasks = [(name, actor, actor == selected[name]) for name, rows in groups.items()
             for actor in (rows if all_records else [selected[name]])]
    with concurrent.futures.ThreadPoolExecutor(max_workers=workers) as pool:
        results = list(pool.map(lambda row: check_actor(reader, row[1], row[2]), tasks))
    defaults = [result for row, result in zip(tasks, results) if row[2]]
    print(root.name, "records", len(tasks), "with motion", sum(count > 0 for count, *_ in results),
          "selected characters", len(defaults), "frame checks", sum(count > 0 for count, *_ in defaults),
          "selected clips", sum(row[0] for row in defaults), "selected skipped", sum(row[1] for row in defaults),
          "max ticks", max(row[3] for row in results), "max joints", max(row[2] for row in results))
    for ((name, _), actor, default), (count, skipped, nodes, _) in zip(tasks, results):
        if not count or (default and actor[0] == "i_trainer"):
            print(f"  {actor[0]}/{name}: {count} clips, {skipped} skipped, {nodes} joints")

    _, source, oid, cid = next(iter(selected.values()))
    run(reader, source, oid, cid, 0, fail=True)
    run(reader, source, oid, cid, 999999999, fail=True)
    run(reader, source, oid, cid, "-1", fail=True)
    run(reader, source, 999999999, cid, fail=True)
    run(reader, source, oid, 0x32, fail=True)
    run(reader, source, oid, 0x34 if cid != 0x34 else 0x35, fail=True)
    run(reader, root / "installation.json", oid, cid, fail=True)
    print("  Wrong offset, ID, class and container checks passed.", flush=True)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--reader", type=Path, default=Path(__file__).resolve().parents[4] / "motion/SlyMotionReader.exe")
    parser.add_argument("--all-records", action="store_true")
    parser.add_argument("--workers", type=int, choices=range(1, 5), default=4)
    parser.add_argument("installations", type=Path, nargs="+")
    args = parser.parse_args()
    for installation in args.installations:
        verify(args.reader.resolve(strict=True), installation.resolve(strict=True), args.all_records, args.workers)
