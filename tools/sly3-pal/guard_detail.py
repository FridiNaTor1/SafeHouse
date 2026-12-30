"""Check the Outback patrol's visible details throughout its approach with normal controller input."""

import math
from pathlib import Path

import replay


# The original model and its details have different MRDs. The latter include
# rigid meshes and skinned outlines on one of several clones with OID 119113.
FRAMES = (2895, 2915, 2920, 2940, 2950, 2955, 2965, 3080)


def verify_samples(samples):
    for frame in FRAMES:
        body, details = samples[frame]
        if len(details) != 8 or {skin for skin, _ in details} != {0, 1}:
            raise ValueError(f"Missing rigid or skinned guard groups at frame {frame}")
        if not body or any(value != 1.0 for value in body):
            raise ValueError(f"Missing opaque guard body at frame {frame}")
        values = [value for _, value in details]
        if max(values) - min(values) > 1e-5:
            raise ValueError(f"Guard detail split at frame {frame} from {min(values)} to {max(values)}")
    levels = [samples[frame][1][0][1] for frame in FRAMES]
    if levels[:2] != [0.0, 0.0] or levels[-2:] != [1.0, 1.0]:
        raise ValueError(f"Expected fully hidden distant details and fully visible near details, got {levels}")
    if not all(a < b for a, b in zip(levels[1:6], levels[2:7])):
        raise ValueError(f"Discontinuous guard fade {levels}")
    if not math.isclose(levels[4], 0.6882, abs_tol=0.005):
        raise ValueError(f"Wrong midpoint for the PAL linear fade at frame 2950, got {levels[4]}")


def check(lines, expected):
    samples = {frame: ([], []) for frame in FRAMES}

    def events():
        frame = None
        for line in lines:
            if line.startswith("campr "):
                # SHOTAT is one-based. The fixed simulation's camera reports the zero-based tick.
                frame = int(line.split()[3]) + 1
            if frame in samples and line.startswith("fadegroup oid 119113 group "):
                parts = line.split()
                x, y = map(float, parts[6:8])
                # Keep the patrol on the bridge. Its other clone is across the canyon.
                if 6100 < x < 7600 and -7000 < y < -5700:
                    mrd = float(parts[parts.index("mrd") + 1])
                    visible = int(parts[parts.index("visible") + 1])
                    value = float(parts[parts.index("groupfade") + 1]) if visible else 0.0
                    body, details = samples[frame]
                    if mrd == 2000.0:
                        details.append((int(parts[parts.index("skinned") + 1]), value))
                    elif mrd >= 1e9:
                        body.append(value)
            yield line

    replay.verify(events(), expected)
    verify_samples(samples)


if __name__ == "__main__":
    name = "guard-detail"
    flags = {"SLY2_LANGUAGE": "dutch", "SLY2_FADEOID": "119113", "SLY2N_CAMPRINT": "1",
             "SLY2N_SHOTAT": ",".join(map(str, FRAMES))}
    expected = ("flow: world 8 o_ext loaded ", "route: step 1's task 2677 state 2 ")
    replay.run(Path(__file__).resolve().parent, {name: ("8:2677", 3800, flags, expected)},
               check, __doc__, sizes={name: "960x540"}, route_aliases={name: "outback-dismount"})
