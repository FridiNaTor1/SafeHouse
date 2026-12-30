"""Check retail Kaine task links and checkpoint targets in extracted Worlds directories."""

import argparse
import json
from pathlib import Path
import struct


WORLDS = {35: "m_ext", 36: "m_underwater", 37: "m_vault", 38: "m_gauntlet", 39: "m_boss"}

# Each world contains the shared mission graph. The 14 turret targets can be
# cleared in any order. They are all prerequisites of the one following task.
SEGMENTS = (
    (35, (1841, 4354, 4367, 1842, 4377, 4379, 4381, 4383, 4384, 4385, 4387, 4388, 4389, 4391, 4392, 4393, 1843)),
    (36, (4398, 4403, 4405, 4408, 4411)),
    (35, (1844, 4418, 4421, 4424, 4426, 4429, 4431, 4434, 1845, 4438, tuple(range(4441, 4455)),
          4455, 4457, 4459, 4461, 4463, 4468, 4469, 4471, 4474, 4475)),
    (37, (1846,)),
    (38, (4480, 4482, 4483, 4485, 4487, 4489, 4491, 4493, 4495, 4497, 4499, 4501, 4504)),
    (37, (1847, 4515, 4516, 4518, 4519, 4521, 4523, 4526, 4527, 4534, 4536, 4538)),
    (39, (1848, 4550, 4560, 1824)),
    (35, (4568,)),
)

CHECKPOINTS = {
    1841: 16434, 4367: 16434, 1842: 15778, 4381: 16482, 4385: 16482, 4389: 16482, 4393: 16482,
    1843: 16487, 4398: 15835, 4405: 15840, 1844: 15964, 4418: 15964, 4424: 15976, 4429: 15985,
    1845: 16515, 4438: 16029, 4457: 16045, 4463: 16073, 4471: 16521, 4475: 16521, 1846: 16367,
    4480: 16184, 4483: 16530, 4485: 16535, 4487: 16538, 4489: 16541, 4491: 16557, 4493: 16576,
    4495: 16578, 4497: 16584, 4499: 16599, 4501: 16604, 1847: 16367, 4516: 16367, 4519: 16367,
    4523: 16367, 4538: 16367, 1848: 9836, 4560: 9834,
}


def graph():
    groups = [(world, (group,) if isinstance(group, int) else group)
              for world, sequence in SEGMENTS for group in sequence]
    for i, (world, group) in enumerate(groups):
        before = groups[i - 1][1] if i else (4326,)
        after = groups[i + 1][1] if i + 1 < len(groups) else ()
        for task in group:
            yield world, task, before, after


def links(ids):
    return struct.pack(f"<B{len(ids)}i", len(ids), *ids)


def check_record(record, world, task, before, after):
    if not record.startswith(struct.pack("<BHHHi", 1, 1, world, 0xA9, task)):
        raise ValueError(f"{task} has the wrong world or object header")
    # The option terminator is followed by two counted lists, then the
    # length-prefixed internal name. Anchor to the name rather than searching
    # for object IDs that can also occur in script options.
    end = record.rfind(b"t6_")
    if end < 19 or not record[:end].endswith(b"\xff\xff" + links(before) + links(after)
                                            + struct.pack("<H", len(record) - end)):
        raise ValueError(f"{task} should link {before} to {after}")
    if task in CHECKPOINTS:
        # EOPIDs 1400/1401 consumed by game/task3.cpp.
        pair = struct.pack("<HiHH", 1400, CHECKPOINTS[task], 1401, world)
        if pair not in record[17:end]:
            raise ValueError(f"{task} should target point {CHECKPOINTS[task]} in {WORLDS[world]}")


def verify(data):
    for index, name in WORLDS.items():
        folder = (data / "Worlds" / name).resolve(strict=True)
        source, = folder.glob("*.world.json")
        parts = [p for p in json.loads(source.read_bytes())["parts"] if p["kind"] == "objects"]
        points = {o["oid"] for p in parts for o in p.get("objects", []) if o["cid"] == 0x28}
        macro, = [p for p in parts if any(o["cid"] == 0xA9 and o["oid"] == 4354 for o in p.get("objects", []))]
        binary = (folder / macro["file"]).resolve(strict=True)
        if not binary.is_relative_to(folder):
            raise ValueError(f"Object file outside {folder}")
        payload = binary.read_bytes()
        tasks = {o["oid"]: o for o in macro["objects"] if o["cid"] == 0xA9}
        for world, task, before, after in graph():
            desc = tasks[task]
            start = desc["offset"]
            check_record(payload[start:start + desc["size"]], world, task, before, after)
            if world == index and task in CHECKPOINTS and CHECKPOINTS[task] not in points:
                raise ValueError(f"{name} lacks checkpoint {CHECKPOINTS[task]} for task {task}")
        print(f"Checked {name} in {data.name}")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("data", type=Path, nargs="+", help="Extracted Sly 3 installation containing Worlds")
    for root in parser.parse_args().data:
        verify(root)
