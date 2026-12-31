#!/usr/bin/env python3
"""Exercise real world registration, camera projection and tiled direct lighting.

    python -B scripts/sly3/test_shader_light_motion.py --reference
    python -B scripts/sly3/test_shader_light_motion.py --exe Sly3-Release.exe --out NEW_FOLDER
    python -B scripts/sly3/test_shader_light_motion.py --audit PREVIOUS_FOLDER

--reference validates the analytic construction only. It never simulates a GPU
pass result or writes expected images into a capture directory. The native run
requires Windows, Python 3.11+, NumPy and Pillow. Use the same caller-controlled
lock callback as run_shader_studio.check on a shared graphics workstation.
"""
import argparse
import hashlib
import json
import math
from pathlib import Path

import numpy as np
from PIL import Image


COLOURS = np.array(((1, .375, .125), (.125, 1, .375), (.25, .25, 1), (.625, 1, 1)))
GRAPH = dict(version=2, technique="screen", passes=["lights"], debug="lights",
             params=dict(power=1, specular=0, scatter=0, contact=0))


def expect(condition, message):
    if not condition:
        raise ValueError(message)


def cases():
    rows = {"empty": {"points": []}}
    # Eight screen pixels per step. The stationary centres cross projected
    # tile boundaries while the scene itself moves by an integral pixel count.
    pan = [[-60, -125, 24, 77, .70], [0, 0, 20, 52, .43], [150, 100, 25, 83, .55]]
    for i in range(17):
        rows[f"pan-{i}"] = {"pan": (i - 8) * 12.5}
    rows["pan-0"]["points"] = pan
    # Full updates move the middle emitter without changing its identity.
    for i in range(9):
        rows[f"move-{i}"] = {"points": [pan[0], [(i-4)*25, (i-4)*12.5, 20, 52, .43], pan[2]]}
    rows["turn-front"] = {"points": [[125, 75, 35, 92, .6], [250, -90, 864, 98, .5]]}
    rows["turn-back"] = {"back": True}
    rows["turn-return"] = {}
    rows["behind-miss"] = {"points": [[0, 0, 490, 60, .4]]}
    rows["behind-hit"] = {"points": [[0, 0, 490, 700, .55]]}
    rows["near"] = {"points": [[0, 0, 400, 100, .75]]}
    rows["outside-centre"] = {"points": [[808, -94, 35, 115, .65]]}
    rows["bad-reaches"] = {"points": [[0, 0, 22, r, .8] for r in (0, -4, "nan", "inf", 1e-6)] + [pan[1]]}
    rows["disabled"] = {"points": []}
    # A real quality change uses the normal eligibility gate. Synthetic
    # registration never pretends that an optional Cinematic pack is present.
    dense = [[(i % 16 - 7.5)*90, (i // 16 - 3.5)*95, 12, 35, .45] for i in range(128)]
    dense.append([0, 405, 12, 35, .45])
    for cap in (8, 16, 32, 64, 128):
        rows[f"cap-{cap}"] = {"capacity": cap}
    rows["cap-8"]["points"] = dense
    rows["cap-return"] = {"capacity": 8}
    rows["clear-budget"] = {"points": []}
    # IDs 8 and 9 have equal reach and camera distance. The first seven
    # always win. Within 10% keep ID 8. At +30%, replace over two 120 ms fades.
    fixed = [[(i-3)*180, 235, 35, 125, .8] for i in range(7)]
    for name, power in (("tie", .4), ("hold", .44), ("fade-1", .52)):
        rows[name] = {"capacity": 8, "points": fixed + [[-90, -135, 20, 82, .4], [90, -135, 20, 82, power]]}
    for i in range(2, 10):
        rows[f"fade-{i}"] = {"capacity": 8}
    rows["hot"] = {"points": pan}
    rows["reload-scene"] = {"load": "scene"}
    rows["reload-lights"] = {"load": "lights"}
    rows["off"] = {"load": "off"}
    rows["off-empty"] = {"points": []}
    rows["restart-empty"] = {"load": "lights"}
    rows["restart"] = {"points": pan}
    rows["half"] = {"half": True}
    rows["half-msaa"] = {"half": True, "msaa": True}
    rows["full-msaa"] = {"msaa": True}
    rows["return"] = {}
    rows["last-empty"] = {"points": []}
    return rows


def axes(p, sign, dx):
    """Perspective sphere/strip intersections using signed edge distances."""
    x, y, z, radius, _ = p
    if isinstance(radius, str) or radius <= 1e-4:
        return None
    d = sign*(450-z)
    # The receiver plane lies at 450 cm, the near plane at 112.5 cm.
    r = radius + 4e-6*max(450, abs(x), abs(y), abs(z), abs(dx))
    if d+r < 112.5:
        return []

    def strips(centre, extent, count):
        slopes = [((2*i/count)-1)*extent/450 for i in range(count+1)]
        dist = [(centre - d*k)/math.hypot(1, k) for k in slopes]
        return [i for i in range(count) if dist[i] >= -r and dist[i+1] <= r]
    return [16*j+i for i in strips(sign*(x-dx), 800, 16) for j in strips(y, 450, 9)]


def oracle(name, points, cap, sign, dx):
    """Derive the intended membership from geometry, never from host light IDs."""
    candidates = []
    cells = {}
    invalid = culled = 0
    for i, p in enumerate(points, 1):
        tiles = axes(p, sign, dx)
        if tiles is None:
            invalid += 1
        elif not tiles:
            culled += 1
        else:
            x, y, z, r, power = p
            d2 = (x-dx)**2 + y*y + (z-450)**2
            score = power/(1+d2/r**2)
            candidates.append((-score, i))
            cells[i] = tiles
    selected = {i: 1. for _, i in sorted(candidates)[:cap]}
    if name in ("tie", "hold") or name.startswith("fade-"):
        # Closed form, independent of the runtime heap and history arrays.
        age = int(name.split("-")[1])/32 if name.startswith("fade-") else 0
        selected = {i: 1. for i in range(1, 8)}
        if age < .12:
            selected[8] = 1-age/.12
        else:
            selected[9] = min(1., (age-.12)/.12)
    masks = np.zeros((144, 4), dtype=np.uint32)
    expected = []
    for slot, i in enumerate(sorted(selected)):
        x, y, z, r, power = points[i-1]
        expected.append([i, x, y, z, r, power*selected[i]])
        masks[cells[i], slot//32] |= np.uint32(1 << (slot % 32))
    stats = dict(collected=len(points), invalid=invalid, eligible=len(points)-invalid, culled=culled,
                 submitted=len(expected), overflow=len(candidates)-len(expected), shadowed=0, contact=0)
    return stats, expected, masks


def reference(records, sign, dx, w, h):
    """Float64, no tile tests. Clip only CPU work to each analytic XY extent."""
    x = dx + sign*((np.arange(w)+.5)/w-.5)*1600
    y = (.5-(np.arange(h)+.5)/h)*900
    linear = np.zeros((h, w, 3))
    for ident, cx, cy, cz, r, power in records:
        height = cz if sign == 1 else 900-cz
        if not 0 < height < r:
            continue
        xs = np.flatnonzero(abs(x-cx) < r)
        ys = np.flatnonzero(abs(y-cy) < r)
        if not xs.size or not ys.size:
            continue
        d2 = (x[xs][None, :]-cx)**2 + (y[ys][:, None]-cy)**2 + height**2
        gain = power*height/np.sqrt(d2)*np.maximum(0., 1-d2/(r*r))**2
        linear[np.ix_(ys, xs)] += gain[:, :, None]*COLOURS[(ident-1) % 4]
    expect(float(linear.max()) < .99, "Reference clips the measurement")
    return linear


def encode(rgb):
    return np.rint(255*np.where(rgb <= .0031308, 12.92*rgb, 1.055*rgb**(1/2.4)-.055)).astype(np.int16)


def rgb(path):
    with Image.open(path) as image:
        return np.asarray(image.convert("RGB"), dtype=np.int16)


def compact(rows):
    data = {"mode": "motion", "cases": list(rows.values()), "rejectEdit": False}
    wire = json.dumps(data, separators=(",", ":"), allow_nan=False).encode("ascii")
    expect(1 <= len(rows) <= 80 and len(wire) <= 16384, "Self-test input exceeds host limits")
    return wire


def selfcheck():
    """Small CPU-only geometric checks. No simulated test result is accepted."""
    config = cases()
    size = len(compact(config))
    samples = {}
    points = []
    for name, row in config.items():
        points = row.get("points", points)
        sign, dx = (-1 if row.get("back") else 1), row.get("pan", 0)
        stats, lamps, masks = oracle(name, points, row.get("capacity", 64), sign, dx)
        samples[name] = (stats, lamps, masks)
        expect(stats["eligible"] == stats["submitted"]+stats["culled"]+stats["overflow"], name)
        expect(all((masks[:, k//32] & (1 << (k % 32))).any() for k in range(len(lamps))), name)
    expect(samples["bad-reaches"][0]["invalid"] == 5, "invalid emitters")
    expect(samples["near"][0]["submitted"] == 1, "near crossing")
    expect(samples["behind-hit"][0]["submitted"] == 1 and samples["behind-miss"][0]["culled"] == 1,
           "behind-view influence")
    expect(samples["cap-128"][0]["overflow"] == 1 and samples["cap-128"][2][:, 3].max() >= 2**31,
           "last mask bit")
    expect(samples["hold"][1][-1][0] == 8 and samples["fade-4"][1][-1][0] == 9, "replacement")
    expect(len({samples[f"pan-{i}"][2].tobytes() for i in range(17)}) >= 4, "pan did not cross tiles")
    # At quarter dimensions the same 12.5 cm step is exactly two pixels.
    a = reference(samples["pan-0"][1], 1, -100, 256, 144)
    b = reference(samples["pan-1"][1], 1, -87.5, 256, 144)
    expect(np.allclose(a[:, 2:], b[:, :-2], atol=1e-12, rtol=0), "unstable pan oracle")
    expect(reference(samples["behind-hit"][1], 1, 0, 256, 144).max() > .1, "missing influence")
    expect(reference(samples["near"][1], 1, 0, 256, 144).max() == 0, "near false positive")
    return dict(referenceOnly=True, frames=len(config), inputBytes=size)


def frame(folder, index):
    return folder / ("rgb.png" if not index else f"rgb-{index}.png")


def verify(base, backend):
    folder = base / "sessions" / backend / "motion"
    log = (folder/"native.log").read_text("utf8", errors="replace")
    prefix = "studio-motion: "
    trace = [json.loads(line[len(prefix):]) for line in log.splitlines() if line.startswith(prefix)]
    renderer = dict(gl="OpenGL", vk="Vulkan")[backend]
    expect("studio-test: passed" in log and "applied studio-look ("+renderer+")" in log and
           not any(term in log.lower() for term in ("frame bypassed", "validation error", "vuid-", "studio-test: failed")),
           f"Missing or failed {renderer} run")
    config = cases()
    expect(len(trace) == len(config), "Missing or duplicate frames")
    expect((folder/"studio-fixture.json").read_bytes() == compact(config), "Wrong motion inputs")
    previous, first, initial, baseline = None, None, None, None
    points = []
    view = "lights"
    metrics = {}
    for index, (name, row) in enumerate(config.items()):
        host = trace[index]
        here = f"{backend} {index} {name}"
        points = row.get("points", points)
        view = row.get("load", view)
        w, h = (512, 288) if row.get("half") else (1024, 576)
        expect(host["index"] == index and host["view"] == view and
               (host["width"], host["height"]) == (w, h), here+" stale case or size")
        max_samples = host["maxSamples"]
        msaa = (4 if max_samples >= 4 else 2 if max_samples >= 2 else 0) if row.get("msaa") else 0
        expect(host["msaa"] == msaa, here+" wrong samples")
        image = rgb(frame(folder, index))
        expect(image.shape == (h, w, 3), here+" screenshot resolution")
        detail = metrics[name] = dict(width=w, height=h, msaa=msaa, view=view)
        if view != "off":
            g = host["grid"]
            requested = row.get("capacity", 64)
            cap = g["capacity"]
            expect(g["requested"] == requested and (cap == requested or requested == 128 and
                   cap == 64 and g["fallback"] == "quality"), here+" wrong quality")
            sign, dx = (-1 if row.get("back") else 1), row.get("pan", 0)
            stats, records, masks = oracle(name, points, cap, sign, dx)
            expect(all(g[k] == v for k, v in stats.items()), here+" incorrect counts")
            expect(g["lights"] == [r[:5] for r in records], here+" wrong source, order or hysteresis")
            expect(len(host["powers"]) == len(records) and all(abs(v-r[5]) < 2e-6 for v,r in
                   zip(host["powers"], records)), here+" unexpected fade or power")
            occ = [sum(int(word).bit_count() for word in tile) for tile in masks]
            expect(host["masks"] == masks.tolist() and g["tiles"] == occ and g["maxTile"] == max(occ),
                   here+" stale or incorrect tiles")
            seq = g["temporal"]["sequence"]
            if name in ("turn-back","turn-return","reload-scene","reload-lights","restart-empty","half","full-msaa"):
                expect(seq == 1, here+" missing camera or graph reset")
            elif name.startswith(("pan-", "move-", "fade-")):
                expect(seq > 1, here+" unexpected history reset")
            detail.update(capacity=cap, requested=requested, submitted=stats["submitted"],
                          overflow=stats["overflow"], invalid=stats["invalid"], culled=stats["culled"],
                          occupied=sum(v > 0 for v in occ), sequence=seq)
        if view == "lights":
            linear = reference(records, sign, dx, w, h)
            wanted = encode(linear)
            visible = np.any(image > 0, axis=2)
            inside = np.any(linear > 0, axis=2)
            leak = int((visible & ~inside).sum())
            # The normal debug view outputs sRGB8. Decode the centre of each
            # quantization bin and report that error separately from RGB8.
            normal = image/255.
            decoded = np.where(normal <= .04045, normal/12.92, ((normal+.055)/1.055)**2.4)
            detail.update(outside=leak, visible=int(visible.sum()), peak=int(image.max()),
                          decodedLinearMax=float(np.max(abs(decoded-linear))))
            expect(not leak and (not inside.any() or visible.any()), here+" missing or leaking lights")
        else:
            wanted = np.array([64,128,191])
            if view == "scene":
                baseline = image
            elif view == "off":
                expect(np.array_equal(image, baseline), here+" Off did not restore the unprocessed scene")
        err = abs(image - wanted)
        detail.update(maxRGB8=int(err.max()), mismatched=int(np.any(err != 0, axis=2).sum()))
        expect(detail["maxRGB8"] <= 1, here+f" deviates by {detail['maxRGB8']} codes")
        if name == "turn-front":
            first = image
        if name == "turn-return":
            expect(np.array_equal(first, image), here+" stale frame after turn")
        if name == "hot":
            initial = image
        if name in ("reload-lights","restart","return"):
            expect(np.array_equal(initial, image), here+" image changed after round-trip")
        if name.startswith("pan-") and name != "pan-0":
            # An 8 px shift has no wrap or new geometry in this view.
            detail["panResidual"] = int(abs(previous[:, 8:] - image[:, :-8]).max())
            expect(detail["panResidual"] <= 1, here+" unstable camera pan")
        previous = image
    result = dict(backend=backend, frames=len(trace), msaa=max(m["msaa"] for m in metrics.values()),
                  maxCapacity=max(m.get("capacity", 0) for m in metrics.values()),
                  maxRGB8=max(m["maxRGB8"] for m in metrics.values()), metrics=metrics)
    save(folder/"motion.json", result)
    print(backend, result["frames"], "frames, max RGB8 error", result["maxRGB8"],
          "max selected", result["maxCapacity"], "MSAA", result["msaa"] or "unsupported", flush=True)


def save(path, doc):
    path.write_text(json.dumps(doc, indent=2)+"\n", encoding="utf8")


def audit(base):
    manifest = json.loads((base/"motion-manifest.json").read_text("utf8"))
    backends = manifest["backends"]
    expect(backends in (["gl"], ["vk"], ["gl","vk"]), "Bad backend list")
    for backend in backends:
        verify(base, backend)
    if len(backends) == 2:
        differences = {}
        for i, name in enumerate(cases()):
            a,b = [rgb(frame(base/"sessions"/x/"motion", i)) for x in backends]
            delta = abs(a-b)
            differences[name] = {"max": int(delta.max()), "changed": int(np.any(delta>0,axis=2).sum())}
        save(base/"motion-parity.json", differences)
        expect(all(item["max"] <= 1 for item in differences.values()), "Cross-renderer difference exceeds one RGB8 code")


def check(exe, base, backends=("gl","vk"), capture=None):
    """Same capture(cmd,env,cwd,name) hook as run_shader_studio.batch."""
    import run_shader_studio as native
    selfcheck()
    exe, base = Path(exe).resolve(), Path(base).resolve()
    backends = list(backends)
    expect(exe.is_file() and backends in (["gl"], ["vk"], ["gl","vk"]), "Missing host or invalid backends")
    base.mkdir(exist_ok=False, parents=True)
    with exe.open("rb") as stream:
        save(base/"motion-manifest.json", dict(sha256=hashlib.file_digest(stream, "sha256").hexdigest(),
                                               backends=backends, frames=list(cases())))
    rows = cases()

    def launch(cmd, env, cwd, name):
        # The ordinary helper uses indented JSON. Compact before the host's
        # unchanged 16 KiB check, in this newly created private folder only.
        (cwd/"studio-fixture.json").write_bytes(compact(rows))
        (capture or native.invoke)(cmd, env, cwd, name)

    for backend in backends:
        native.batch(exe, base, backend, "motion", "motion", rows, capture=launch,
                     reject=False, document=GRAPH)
    audit(base)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    action = parser.add_mutually_exclusive_group(required=True)
    action.add_argument("--exe", type=Path)
    action.add_argument("--audit", type=Path)
    action.add_argument("--reference", action="store_true")
    parser.add_argument("--out", type=Path)
    parser.add_argument("--backend", choices=["gl","vk"])
    args = parser.parse_args()
    if args.reference:
        print(json.dumps(selfcheck()))
    elif args.audit:
        audit(args.audit)
    elif not args.out:
        parser.error("--exe requires --out pointing to a fresh directory")
    else:
        check(args.exe,args.out,[args.backend] if args.backend else ("gl","vk"))
