#!/usr/bin/env python3
"""Independent synthetic coverage and detail checks for Shader Studio resolve.

Run with --exe and a fresh --out directory. Pass the caller's lock-aware
capture callback to check() on a shared workstation. No game data required.
"""
import argparse
import hashlib
from pathlib import Path

import numpy as np
from PIL import Image

import run_shader_studio as tests

# Every step of the raster staircase corresponds to an analytic half-plane
# through the centre of the gap between adjacent rows of pixel centres.
# The reference integrates that half-plane over the unit square directly.
W, H = 192, 144
RUNS = (1, 1, 2, 3, 4, 5, 1, 1, 2, 3, 4, 5, 6, 8, 13, 16, 1, 3)


def tile(index, pad=0):
    y, x = divmod(index, 6)
    return (slice(y*H+pad, (y+1)*H-pad), slice(x*W+pad, (x+1)*W-pad))


def chart():
    src = np.full((648, 1152, 3), 24, dtype=np.uint8)
    ref = src.copy()
    y, x = np.indices((H, W))
    x, y = x-W//2, y-H//2
    def ramp(z):
        return np.maximum(z, 0.)**2

    for i, k in enumerate(RUNS):
        u, v = (y, x) if 6 <= i < 12 else (x, y)
        t = k*v + (-u if i % 2 else u) - .5
        a, b = .5*(k+1), .5*(k-1)
        area = (ramp(t+a)-ramp(t+b)-ramp(t-b)+ramp(t-a))/(2*k)
        low, high = np.array([14, 32, 54]), np.array([238, 216, 162])
        if i >= 16:  # Below the standard threshold but above the minimum.
            low, high = np.full(3, 169), np.full(3, 181)
        if i in (1, 4, 6, 8, 11, 14):
            low, high = high, low
        src[tile(i)] = np.where((t > 0)[..., None], high, low)
        ref[tile(i)] = np.rint(low + area[..., None]*(high-low))

    # Crisp 90-degree corners and T junction, single-pixel strokes, a high
    # frequency test, tiny dark islands, axis-aligned and smooth detail.
    src[tile(18)][(abs(x) < 60) & (abs(y) < 50)] = 224
    src[tile(18)][(abs(x) < 32) & (abs(y) < 22)] = 24
    src[tile(19)][(x == y) | (x == y+24) | (x == y-24)] = 233
    src[tile(20)][(x+y) % 2 == 0] = 235
    src[tile(21)] = 226
    for j in range(1, 8):
        src[tile(21)][48:48+j, 20*j:20*j+j] = 8
    src[tile(22)][(abs(y+28) <= 5) | ((abs(x) <= 4) & (y >= -28))] = 232
    src[tile(23)] = (x+116)[..., None]

    # Near-diagonals with tied 3x3 gradients can expose a directional bias.
    y, x = np.indices((72, 72)) - 36
    for j, (a, b) in enumerate(((3, 4), (26, 27))):
        t = a*x + b*y - .5
        u, v = .5*(a+b), .5*(b-a)
        area = (ramp(t+u)-ramp(t+v)-ramp(t-v)+ramp(t-u))/(2*a*b)
        rows = slice(j*72, (j+1)*72)
        for img, values in ((src, t > 0), (ref, area)):
            square = np.rint(16 + 220*values)[..., None]
            img[tile(23)][rows, :72] = square
            img[tile(23)][rows, 72:144] = np.rot90(square)

    # Frame-edge sentinels. These are geometric test patterns in the scene,
    # not a substitute for inspecting the real post-composite game HUD.
    src[588:644, 12:-12] = (148, 112, 76)
    src[594:638:3, 20:-20] = 244
    src[647, ::2] = (28, 91, 222)
    src[647, 1::2] = (255, 82, 31)
    ref[3*H:4*H, :5*W] = src[3*H:4*H, :5*W]
    ref[tile(23)][:, 144:] = src[tile(23)][:, 144:]
    ref[4*H:] = src[4*H:]
    return src, ref


def assess(src, ref, full, sensitive=False):
    expect = tests.expect
    change = np.abs(full.astype(np.int16)-src).max(axis=2)
    result = {}
    for i, k in enumerate(RUNS):
        region = tile(i, 12)
        raw, target, out = (img[region].astype(np.int16) for img in (src, ref, full))
        peak = int(np.max(np.abs(out-target)))
        before = int(np.abs(raw-target).sum())
        residual = int(np.abs(out-target).sum())
        changed = int(np.count_nonzero(change[region]))
        result[f"{i:02d}-run-{k}"] = dict(peak_codes=peak, changed=changed,
                                           source_error=before, filtered_error=residual)
        if i < 12 or (i >= 16 and sensitive):
            expect(changed and peak <= 1, f"Bad subpixel coverage in tile {i}: {result}")
        elif i < 16:
            # Beyond the search limit prefer a conservative one-sided blend.
            expect(changed and residual < before, f"Unresolved long run in tile {i}")
        else:
            expect(not changed, f"Below-threshold detail lost in tile {i}")
    for i in range(18, 23):
        expect(not change[tile(i, 12)].any(), f"Corner or texture softened in tile {i}")
    expect(not change[tile(23)][12:-12, 156:-12].any(), "Smooth ramp changed")
    for j, label in enumerate(("3:4", "26:27")):
        rows = slice(72*j+12, 72*j+60)
        raw, target, out = (img[tile(23)][rows, 12:60].astype(np.int16) for img in (src, ref, full))
        rotated = full[tile(23)][rows, 84:132].astype(np.int16)
        peak = int(np.max(np.abs(rotated - np.rot90(out))))
        expect(peak <= 1, f"Rotation bias in {label} edge")
        before, residual = int(np.abs(raw-target).sum()), int(np.abs(out-target).sum())
        expect(residual < before, f"Unresolved {label} edge")
        result[label] = dict(rotation_error=peak, source_error=before, filtered_error=residual)
    expect(not change[584:].any(), "Bottom detail or last scanline changed")
    expect(not change[0].any() and not change[:, [0, -1]].any(), "Outer rim changed")
    return result


def check(exe, base, backends=("gl", "vk"), capture=tests.invoke, extended=False):
    tests.expect(exe.is_file(), f"Missing executable {exe}")
    base.mkdir(parents=True, exist_ok=False)
    with exe.open("rb") as stream:
        tests.json_write(base / "manifest.json", dict(sha256=hashlib.file_digest(stream, "sha256").hexdigest(),
                                                     backends=backends, extended=extended))
    src, ref = chart()
    Image.fromarray(src).save(base / "input.png")
    Image.fromarray(ref).save(base / "ideal.png")
    frames = {}
    for api in backends:
        def render(name, mode=2, edge=.1, debug="final", cases=None):
            doc = dict(version=2, technique="screen", passes=["resolve"],
                       params=dict(aaMode=mode, aaEdge=edge), debug=debug)
            paths = tests.batch(exe, base, api, name, "quay", cases or {"full": {}},
                                capture=capture, reject=False, document=doc, chart=src)
            for key, path in paths.items():
                frames.setdefault(name + "-" + key, {})[api] = path
            return {key: tests.rgb(path) for key, path in paths.items()}

        views = render("morph", cases={"zero": {"strength": 0.}, "half": {"strength": .5},
                                       "full": {}, "repeat": {"continuous": True}})
        full = views["full"]
        tests.expect(np.array_equal(views["zero"], src), "Zero strength changed the input")
        tests.expect(np.array_equal(views["repeat"], full), "Spatial AA depends on history")
        tests.expect(np.max(np.abs(2*views["half"]-src-full)) <= 2, "Broken intensity blend")
        tests.json_write(base / f"{api}-coverage.json", assess(src, ref, full))
        if extended:
            low = render("sensitive", edge=.02)["full"]
            tests.json_write(base / f"{api}-sensitive.json", assess(src, ref, low, True))
            tests.expect(np.array_equal(render("off", mode=0)["full"], src), "Native bypass changed")
            fxaa = render("fxaa", mode=1)["full"]
            tests.expect(np.any(fxaa != src) and np.any(fxaa != full), "FXAA path inactive")
            edges = render("edges", debug="edges")["full"]
            for xy, rgb in [((454, 96), (69, 204, 255)), ((504, 36), (255, 166, 36)),
                            ((504, 96), (0, 0, 0))]:
                tests.expect(np.max(np.abs(edges[xy]-rgb)) <= 1, f"Diagnostic colour at {xy}")
        print(api, "analytic diagonal coverage, long runs, corners, detail, blend and repeat passed", flush=True)
    if set(backends) == {"gl", "vk"}:
        parity = {key: tests.reference.compare(tests.rgb(pair["gl"]), tests.rgb(pair["vk"]),
                                                base / f"{key}-parity-error.png")
                  for key, pair in frames.items()}
        tests.json_write(base / "parity.json", parity)
        tests.expect(all(item["ok"] for item in parity.values()), "Cross-renderer AA mismatch")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--exe", type=Path, required=True)
    parser.add_argument("--out", type=Path, required=True)
    parser.add_argument("--backend", choices=tests.RENDERERS)
    parser.add_argument("--extended", action="store_true", help="Also test edge threshold, bypass, FXAA and debug")
    args = parser.parse_args()
    check(args.exe.resolve(), args.out.resolve(), [args.backend] if args.backend else list(tests.RENDERERS),
          extended=args.extended)
