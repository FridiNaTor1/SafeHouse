"""Exercise the standalone reader with generated object records and no game files."""
import argparse
import json
import math
from pathlib import Path
import struct
import subprocess
import tempfile

ACTOR, CLASS, CLIP = 613, 0x34, 90001
BASIS = (1, 0, 0, 0, 1, 0, 0, 0, 1)


def pack(fmt, *values):
    return struct.pack("<" + fmt, *values)


def record(kind, identifier, body, scripted=False):
    selector = pack("BBBhI", 1, 1, 1, 9, 23) if scripted else b"\0"
    return selector + pack("HIhI", kind, identifier, 12 if scripted else -1, len(body)) + body


def motion(channels, ticks):
    times = pack("BBBB", 0, 2, 0, ticks)
    options = pack("hfhB", 0x73, 1.25, -1, 0)
    body = options + pack("HHH", ticks, 1, len(times)) + times + pack("h", len(channels))
    return body + b"".join(channels) + bytes(4)  # No auxiliary tracks or events.


def floating(target=ACTOR, joint=1, disabled=False, end=8.0):
    # Kind 4 has two fixed axes, then incoming slope, outgoing slope and X per key.
    channel = pack("IHbIHHB", target, joint, 4, 32, 0, 2, 1)
    channel += pack("8fbB", 2, 3, 0, 0, 0, 0, 0, end, -1, int(disabled))
    return motion([channel], 4)


def held(x=2.0, y=3.0, z=5.0, *, disabled=False, target=ACTOR):
    # One authored constant vector, no keyed channel or scalar.
    return motion([pack("IHb3fbB", target, 1, 2, x, y, z, -1, int(disabled))], 7)


def packed(slot, scale, magnitude):
    # Kind 6 with one animated axis. Two zero endpoints, opposite signed slopes.
    header = pack("IHbIHHBB", ACTOR, slot, 6, 16, 0, 2, 1, scale)
    keys = pack("hhHHhHHh", 0, 0, 0, magnitude, 0, magnitude | 16, 0, 0)
    return header + keys + pack("bB", -1, 0)


def fixture():
    # A root with 48 independent child joints covers all three scales in one read.
    joints = [pack("hhIB12f", -1 if i == 0 else 0, 1, i, 0, *BASIS, 0, 0, 0)
              for i in range(49)]
    rig = pack("H", len(joints)) + b"".join(joints) + pack("Bh", 0, -1)
    direct = record(0x82, CLIP, floating(), scripted=True)
    channels = [packed(i + 1, i // 16, i % 16) for i in range(48)]
    nested = record(0x82, CLIP, motion(channels, 60))
    graph = record(0x84, 193, pack("H", 1) + nested)
    fixed = record(0x82, CLIP + 100, held())
    rejected = [
        record(0x82, CLIP + i + 1, body) for i, body in enumerate((
            floating(disabled=True), floating(target=ACTOR + 1), floating(joint=len(joints)),
            floating(end=0), motion([packed(1, 3, 5)], 60), floating(end=float("nan")),
            held(0, 0, 0), held(1e-8, 0, 0), held(disabled=True), held(target=ACTOR + 1), motion([], 4),
        ))
    ]
    children = [direct, graph, fixed, *rejected]
    body = rig + pack("H", len(children)) + b"".join(children) + pack("H", 4) + b"Test"
    data = pack("H", 1) + record(CLASS, ACTOR, body)
    return data, data.index(direct), data.index(nested), data.index(fixed), [data.index(row) for row in rejected]


def single(value):
    return struct.unpack("<f", pack("f", value))[0]


def truncate_positive(value):
    rounded = single(value)
    if rounded <= value:
        return rounded
    bits = struct.unpack("<I", pack("f", rounded))[0]
    return struct.unpack("<f", pack("I", bits - 1))[0]


def require(condition, message):
    if not condition:
        raise ValueError(message)


def verify(reader, folder):
    path = folder / "generated motion.bin"
    data, direct, nested, fixed, rejected = fixture()
    path.write_bytes(data)

    def invoke(offset=None, *, oid=ACTOR, cid=CLASS, invalid=False):
        command = [str(reader), str(path), str(oid), str(cid)]
        if offset is not None:
            command.append(str(offset))
        result = subprocess.run(command, cwd=folder, capture_output=True, timeout=15)
        if invalid:
            require(result.returncode == 2 and not result.stdout and result.stderr,
                    f"Malformed record was not cleanly rejected at {offset}")
            return None
        require(result.returncode == 0, result.stderr.decode(errors="replace"))
        return json.loads(result.stdout)

    index = invoke()
    require(index["parents"] == [-1] + [0] * 48, "Unexpected joint hierarchy")
    require(index["rest"] == [list(BASIS) + [0, 0, 0]] * 49, "Unexpected rest transforms")
    require(index["skipped"] == len(rejected), "Wrong skip count")
    notices = index["notices"]
    require([n["offset"] for n in notices] == rejected and
            [n["id"] for n in notices] == list(range(CLIP + 1, CLIP + 1 + len(rejected))),
            "Unsupported records must retain their identifiers and offsets")
    require([n["reason"] for n in notices] == [1, 7, 5, 2, 5, 5, 11, 12, 1, 7, 8],
            "Unresolved keys, rest, precision, disabled and other tracks need distinct explanations")
    require([row["graph"] for row in index["clips"]] == [0, 193, 0], "Direct and nested clips confused")
    require([row.get("pose", False) for row in index["clips"]] == [False, False, True], "Incorrect pose classification")
    for row in index["clips"]:
        origin = row["offset"]
        if data[origin] == 1:
            origin += 2 + 2 * data[origin + 1] + 4 * data[origin + 2]
        body = origin + 13
        refs = row["references"]
        require(len(refs) == (1 if row["graph"] == 0 else 48), "Missing reference offsets")
        require(all(struct.unpack_from("<I", data, body + ref)[0] == ACTOR for ref in refs), "Typed reference mismatch")
    require([{k: row[k] for k in ("id", "ticks", "rate", "offset")} for row in index["clips"]] == [
        dict(id=CLIP, ticks=4, rate=1.25, offset=direct),
        dict(id=CLIP, ticks=60, rate=1.25, offset=nested),
        dict(id=CLIP + 100, ticks=7, rate=1.25, offset=fixed),
    ], "The two clips must retain their distinct offsets")

    held_pose = invoke(fixed)
    require(held_pose.get("pose") and held_pose["ticks"] == 7 and held_pose["rate"] == 1.25,
            "Authored hold lost duration or playback rate")
    expected_hold = index["rest"].copy()
    expected_hold[1] = list(BASIS) + [2, 3, 5]
    require(held_pose["frames"] == [expected_hold] * 8, "Unexpected rest frame or unrelated movement in hold")
    frames = invoke(direct)["frames"]
    require(len(frames) == 5, "Incorrect inclusive sampling interval")
    for frame, x in zip(frames, (0, 1.25, 4, 6.75, 8)):
        require(frame[1] == list(BASIS) + [x, 2, 3], "Incorrect floating-point key")
        require(frame[0] == index["rest"][0] and frame[2:] == index["rest"][2:],
                "Editing one channel moved an unrelated joint")

    frames = invoke(nested)["frames"]
    require(len(frames) == 61 and frames[0] == frames[-1] == index["rest"],
            "Unexpected packed-track endpoints")
    # At t=1/2, opposing slopes in a one-second Hermite segment produce slope/4.
    for i, node in enumerate(frames[30][1:]):
        step = single(math.pi / 32)
        angle = truncate_positive(step * (i % 16))
        slope = truncate_positive(math.tan(angle))
        expected = truncate_positive(slope * (60 if i < 16 else 10))
        require(pack("f", node[9] * 4) == pack("f", expected), f"Incorrect packed tangent {i}")
        require(node[:9] == list(BASIS) and node[10:] == [0, 0], f"Unexpected basis or axis {i}")
    require(len(frames[30]) == 49, "Missing packed channel")

    for offset in [0, direct + 1, nested + 1, -1, 999999999, *rejected]:
        invoke(offset, invalid=True)
    invoke(oid=ACTOR + 1, invalid=True)
    invoke(cid=CLASS + 1, invalid=True)
    require(path.read_bytes() == data, "The reader changed its input")
    for bad in (data[:-1], data + b"x", pack("H", 2) + data[2:] * 2):
        path.write_bytes(bad)
        invoke(invalid=True)
    print("PASS generated rig, scripted and nested clips, timed authored pose, 48 tangent magnitudes, invalid inputs")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("reader", type=Path)
    args = parser.parse_args()
    with tempfile.TemporaryDirectory(prefix="motion reader ") as directory:
        verify(args.reader.resolve(strict=True), Path(directory))
