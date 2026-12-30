#!/usr/bin/env python3
"""Check the real --studio-selftest world pass on both Windows backends.

python -B test_studio_world.py --exe Sly3-Release.exe --out NEW_PRIVATE_FOLDER
python -B test_studio_world.py --analyse PREVIOUS_FOLDER
python -B test_studio_world.py --selftest

Requires the adjacent run_shader_studio.py helpers, NumPy and Pillow. No disc,
mods or profile needed. Shared hosts should call check(..., capture=locked).
The synthetic camera faces +Y. Source, blocker and red card stay behind it.
This checks full-resolution room output, not game or quarter-size compositing.
"""
import argparse
from functools import lru_cache
import hashlib
import json
from pathlib import Path
import re
import sys

import numpy as np
from PIL import Image

# Standalone worktree previews can sit two levels below the source checkout.
HERE = Path(__file__).resolve().parent
if not (HERE / "run_shader_studio.py").is_file():
    sys.path.insert(0, str(HERE.parents[1] / "source/scripts/sly3"))
from run_shader_studio import batch, expect, invoke, json_write, RENDERERS, reference

SIZE = (640, 360)
MODES = {"open": 1, "blocked": 2, "card": 3, "off": 4, "lamp": 5}
VIEWS = {"final": "final", "diffuse": "worldDiffuse", "reflection": "worldSpecular",
         "budget": "worldBudget", "hybrid": "final"}


def recipe(view):
    cases = {key: {"room": i, "count": 0} for key, i in MODES.items()}
    # A zero-strength frame bypasses the graph. Use a distinct case after a
    # successful draw so it cannot be confused with room 4 (lamp disabled).
    if view == "final":
        cases["bypass"] = {"room": 1, "count": 0, "strength": 0.}
    cases["restored"] = {"room": 1, "count": 0}
    graph = {"version": 2, "passes": ["world"], "debug": VIEWS[view], "params": {},
             "technique": "hybrid" if view == "hybrid" else "software"}
    return cases, graph


def rgb(path):
    with Image.open(path) as im:
        expect(im.format == "PNG" and im.mode in ("RGB", "RGBA") and im.size == SIZE,
               f"Expected top-down 640x360 PNG at {path}, got {im.size} {im.mode}")
        if im.mode == "RGBA":
            expect(im.getchannel("A").getextrema() == (255, 255), f"Screenshot alpha at {path}")
        return np.array(im.convert("RGB"), dtype=np.int16)


def geometry(folder, backend, view):
    """Match provenance, fixture order and telemetry, not just filenames."""
    cases, graph = recipe(view)
    load = lambda name: json.loads((folder / name).read_text(encoding="utf-8"))
    recipe_file = load("studio-fixture.json")
    expect(recipe_file == dict(mode="room", cases=list(cases.values()), rejectEdit=True),
           f"Unexpected room sequence at {folder}")
    expect(load("pipeline.json") == graph, f"Wrong graph at {folder}")
    text = (folder / "native.log").read_text(encoding="utf-8", errors="replace")
    renderer = "Vulkan" if backend == "vk" else "OpenGL"
    for marker in ("studio-test: passed", "failed edit and restore passed", "640x360",
                   "applied studio-look (" + renderer + ")"):
        expect(marker in text, f"Missing {marker!r} in {folder}")
    for marker in ("frame bypassed", "validation error", "coverage failed", "studio-test: failed:"):
        expect(marker not in text.lower(), f"Unexpected {marker!r} in {folder}")
    indices = re.findall(r"studio-test: case=(\d+) mode=room ", text)
    expect(list(map(int, indices)) == list(range(len(cases))), f"Wrong frame sequence in {folder}")
    logs = [json.loads(row) for row in re.findall(r"studio-v2: lights (\{[^\n]+\})", text)]
    active = [key for key, row in cases.items() if row.get("strength", 1)]
    expect(len(logs) == len(active), f"Missing independent geometry reports at {folder}")
    out = {}
    for key, row in zip(active, logs):
        blocked = key == "blocked"
        shape = dict(available=True, triangles=18 if blocked else 16, nodes=11 if blocked else 7,
                     offscreen=16 if blocked else 14, behind=8 if blocked else 6,
                     emitters=0 if key == "off" else 2, materials=9 if blocked else 8,
                     overflow=0, unsupported=0, missingPose=0, cutout=0)
        observed = row.get("geometry", {})
        for tag, value in shape.items():
            expect(observed.get(tag) == value, f"{folder}/{key} geometry {tag}: "
                   f"got {observed.get(tag)}, expected {value}")
        expect(row["temporal"]["history"] is False and row["temporal"]["sequence"] == 0,
               f"History not reset before {folder}/{key}")
        out[key] = observed
    return out


def linear(rgb_codes):
    v = rgb_codes / 255.
    return np.where(v <= .04045, v / 12.92, ((v + .055) / 1.055) ** 2.4)


def encode(value):
    v = np.clip(value, 0., 1.)
    return np.rint(255 * np.where(v <= .0031308, 12.92*v, 1.055*v**(1/2.4)-.055)).astype(np.int16)


@lru_cache(maxsize=4)
def wall_reference(w, h, right):
    """Integrate a parallel 118x116 cm area light without the GPU seed or BVH.

    From the eye the 450x252 cm test wall fills the frame at y=300. The
    light is at y=-210, 0.6 cm ray bias, so the two cosine factors give
    D^2 / (D^2 + dx^2 + dz^2)^2. Independent midpoint quadrature over the
    rectangle avoids relying on the host's internal triangle ordering.
    """
    x = ((np.arange(w)[None, :] + .5)/w - .5)*450
    z = (.5 - (np.arange(h)[:, None] + .5)/h)*252
    dx = x - (105 if right else -105)
    d2 = 509.4**2
    total = np.zeros((h, w))
    step = (np.arange(6) + .5)/6 - .5
    for px in step:
        for pz in step:
            total += d2 / (d2 + (dx-px*118)**2 + (z-65-pz*116)**2)**2
    return (3 * .62 * 118 * 116 / (36*np.pi)) * total[:, :, None] * np.array([14., 7., 2.])


def check_images(frames):
    """Return all failed checks, including single-pixel errors anywhere in a frame."""
    results = {}
    errors = []

    def record(label, ok, **values):
        results[label] = dict(ok=bool(ok), **values)
        if not ok:
            errors.append(label)

    def difference(label, a, b, limit=0):
        delta = np.abs(a.astype(np.int16)-b).max(axis=2)
        record(label, delta.max() <= limit, maximum=int(delta.max()),
               changed=int(np.count_nonzero(delta)), failed=int((delta > limit).sum()))

    d, s, f = (frames[v] for v in ("diffuse", "reflection", "final"))
    h, w, _ = d["open"].shape
    for view, images in frames.items():
        difference("restored-" + view, images["open"], images["restored"])
    # The self-test's clear colour is (.25, .5, .75), before conversion to UNORM.
    difference("bypass", f["bypass"], np.array([64, 128, 191]), 1)
    for key in MODES:
        diffuse, specular, composite = d[key], s[key], f[key]
        difference("budget-" + key, frames["budget"][key], 0)
        difference("hybrid-" + key, frames["hybrid"][key], composite, 1)
        if key in ("blocked", "off"):
            # Only diffuse energy goes to zero. The blocker itself can reflect.
            difference("dark-" + key, diffuse, 0)
            difference("mirror-only-" + key, composite, specular)
        else:
            target = wall_reference(w, h, key == "lamp")
            ratio = linear(diffuse) / target - 1.
            # Four emitter samples per pixel, 8-bit output and a quantised
            # normal. Also reject systematic bias in any 8x8 field tile.
            tile = ratio.reshape(8, h//8, 8, w//8, 3).mean(axis=(1, 3))
            peak = float(np.abs(ratio).max())
            bias = float(np.abs(tile).max())
            energy = diffuse.sum(axis=(0, 1))
            l, r = (int(side[:, :, 0].sum()) for side in np.hsplit(diffuse, 2))
            sign = 1 if key == "lamp" else -1
            record("wall-" + key, peak < .22 and bias < .025 and sign*(r-l) > .04*(r+l)
                   and energy[0] > energy[1] > energy[2], relative_peak=peak,
                   tile_bias=bias, red_left=l, red_right=r)
        # Reconstruct the display composition from independently rounded SDR
        # component PNGs. Two UNORM steps cover both quantisation boundaries.
        difference("composition-" + key, composite, encode(linear(diffuse)+linear(specular)), 2)
        difference("upper-wall-" + key, specular[:h//2], 0)
        # Reflect the rectangle at y=-150 through y=300. Its virtual image
        # lies 750 cm from the eye. A narrow edge margin allows GGX spread
        # and octahedral normal quantisation. Measure the entire mask.
        u0 = .5 + (-89 if key == "card" else 89)/(1.5*750)
        v0 = .5 + 68/(.84*750)
        u = (np.arange(w)[None, :] + .5)/w
        v = (np.arange(h)[:, None] + .5)/h
        footprint = (np.abs(u-u0) <= 51/(1.5*750)) & (np.abs(v-v0) <= 56/(.84*750))
        red = (specular[:, :, 0] - specular[:, :, 1:].max(axis=2)) > 75
        overlap = float((red & footprint).sum() / (red | footprint).sum())
        misplaced = int((red & ((u < .5) if u0 > .5 else (u >= .5))).sum())
        record("card-" + key, overlap > .84 and misplaced <= .001*footprint.sum(),
               intersection_over_union=overlap, red_pixels=int(red.sum()), wrong_half=misplaced)
    return dict(ok=not errors, failed=errors, checks=results)


def compare_backends(gl, vk, directory):
    results = {}
    # On a sample-cell boundary, a sub-ULP UV difference may pick another
    # random sequence. Diagnose these explicitly without relaxing the limit.
    w, h = SIZE
    def tied(n):
        return ((np.arange(n)*2+1)*8192 % n) == 0
    boundary = tied(w)[None, :] | tied(h)[:, None]
    for view, images in gl.items():
        for key, a in images.items():
            b = vk[view][key]
            label = f"{view}-{key}"
            row = reference.compare(a, b, directory / f"{label}-errors.png")
            bad = np.max(np.abs(a-b), axis=2) > 1
            row["over_at_seed_boundary"] = int((bad & boundary).sum())
            row["over_away_from_seed_boundary"] = int((bad & ~boundary).sum())
            results[label] = row
    return results


def analyse(base, backends):
    manifest = json.loads((base / "manifest.json").read_text(encoding="utf-8"))
    expect(set(backends) <= set(manifest["backends"]), "Requested backend missing from manifest")
    report = {"sha256": manifest["sha256"], "size": list(SIZE), "backends": {},
              "parity": {}, "single_backend": len(backends) == 1, "failed": []}
    by_backend = {}
    for backend in backends:
        frames = by_backend[backend] = {}
        captures = {}
        for view in VIEWS:
            folder = base / "sessions" / backend / ("world-" + view)
            info = geometry(folder, backend, view)
            files = {}
            block = frames[view] = {}
            for i, key in enumerate(recipe(view)[0]):
                path = folder / ("rgb.png" if i == 0 else f"rgb-{i}.png")
                block[key] = rgb(path)
                files[key] = {"file": str(path.relative_to(base)),
                              "sha256": hashlib.sha256(path.read_bytes()).hexdigest()}
            captures[view] = {"geometry": info, "frames": files}
        test = check_images(frames)
        report["backends"][backend] = {**test, "captures": captures}
        report["failed"].extend(backend + "/" + key for key in test["failed"])
        print(backend, len(test["checks"]), "world image checks", test["failed"] or "PASS", flush=True)
    if len(backends) == 2:
        pairs = compare_backends(by_backend["gl"], by_backend["vk"], base)
        report["parity"] = pairs
        report["failed"].extend("gl-vk/" + key for key, row in pairs.items() if not row["ok"])
        print(len(pairs), "GL/Vulkan full-frame comparisons (one RGB step)", flush=True)
    report["ok"] = not report["failed"]
    result = base / ("world.json" if len(backends) == 2 else f"world-{backends[0]}.json")
    json_write(result, report)
    print(result, flush=True)
    expect(report["ok"], "World checks failed: " + ", ".join(report["failed"]))
    return report


def check(exe, base, backends, capture=invoke):
    exe, base = Path(exe).resolve(), Path(base).resolve()
    expect(exe.is_file(), f"Missing executable {exe}")
    base.mkdir(exist_ok=False, parents=True)
    with exe.open("rb") as stream:
        json_write(base / "manifest.json", {"sha256": hashlib.file_digest(stream, "sha256").hexdigest(),
                                           "backends": list(backends), "views": VIEWS, "rooms": MODES})
    for backend in backends:
        for view in VIEWS:
            cases, graph = recipe(view)
            print("Capturing", backend, view, len(cases), "frames", flush=True)
            batch(exe, base, backend, "world-" + view, "room", cases,
                  document=graph, capture=capture, reject=True)
    return analyse(base, backends)


def selftest():
    # Only an analytical input to exercise the verifier. These arrays never
    # become capture files or evidence of a native render.
    w, h = 256, 144
    frames = {name: {} for name in VIEWS}
    for key in MODES:
        diffuse = encode(wall_reference(w, h, key == "lamp"))
        if key in ("blocked", "off"):
            diffuse.fill(0)
        s = np.zeros_like(diffuse)
        s[72:] = 65
        start = 96 if key == "card" else 136
        s[74:100, start:start+24] = [230, 46, 22]
        frames["reflection"][key] = s
        frames["diffuse"][key] = diffuse
        frames["final"][key] = encode(linear(diffuse)+linear(s))
        frames["hybrid"][key] = frames["final"][key].copy()
        frames["budget"][key] = np.zeros_like(s)
    for images in frames.values():
        images["restored"] = images["open"].copy()
    frames["final"]["bypass"] = np.full_like(s, [64, 128, 191])
    expect(check_images(frames)["ok"], "Positive analytic control failed")
    faults = [
        ("reflection", "card", "card-card", frames["reflection"]["open"]),
        ("diffuse", "lamp", "wall-lamp", frames["diffuse"]["open"]),
        ("reflection", "open", "upper-wall-open", s[::-1]),
        ("final", "off", "mirror-only-off", np.zeros_like(s)),
        ("final", "restored", "restored-final", (0, 0, 0)),
        ("diffuse", "blocked", "dark-blocked", (0, 0, 1)),
        ("budget", "card", "budget-card", (255, 0, 50)),
        ("hybrid", "card", "hybrid-card", (255, 0, 255)),
        ("final", "bypass", "bypass", (0, 0, 0)),
    ]
    for view, key, label, value in faults:
        prior = frames[view][key]
        if isinstance(value, tuple):
            frames[view][key] = prior.copy()
            frames[view][key][-1, -1] = value
        else:
            frames[view][key] = value
        expect(label in check_images(frames)["failed"], f"Undetected negative control {label}")
        frames[view][key] = prior
    print("Verifier only: analytic room and", len(faults), "negative controls PASS. No renderer invoked.")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    task = parser.add_mutually_exclusive_group(required=True)
    task.add_argument("--exe", type=Path)
    task.add_argument("--analyse", type=Path, help="Recheck existing local captures")
    task.add_argument("--selftest", action="store_true", help="Validate the verifier without a GPU")
    parser.add_argument("--out", type=Path, help="New, private directory for both renderers")
    parser.add_argument("--backend", choices=RENDERERS)
    args = parser.parse_args()
    if args.exe:
        if not args.out:
            parser.error("--exe requires --out")
        check(args.exe, args.out, [args.backend] if args.backend else list(RENDERERS))
    elif args.analyse:
        base = args.analyse.resolve()
        manifest = json.loads((base / "manifest.json").read_text(encoding="utf-8"))
        backends = [args.backend] if args.backend else manifest["backends"]
        expect(backends in (["gl"], ["vk"], ["gl", "vk"], ["vk", "gl"]), "Unknown backend list")
        analyse(base, backends)
    else:
        selftest()


if __name__ == "__main__":
    main()
