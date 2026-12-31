#!/usr/bin/env python3
"""Exercise the actual optional Windows Shader Studio host with owned test data.

Run from a private workspace, using a fresh --out folder. Requires Python 3.11+,
Pillow, NumPy and a Windows build with --studio-selftest. No discs or mods needed.
Use the caller's lock and capture function on a shared graphics workstation.
Use --case lut for the optional v2 grade lookup on a synthetic RGB chart.
"""
import argparse
import hashlib
import itertools
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import zipfile

import numpy as np
from PIL import Image

import verify_shader_light_capture as reference
from verify_shader_light_coverage import analyse

ROOT = Path(__file__).resolve().parents[2]
SAMPLES = ROOT / "downloads/slyforge-sdk/samples/shader-studio"
QUAY = ROOT / "tools/SlyForgeSDK/native/SlySdk.Native/Assets/Studio/quay.png"
COUNTS = (0, 1, 8, 9, 16, 32, 63, 64, 65, 128)
SLOTS = (8, 16, 32, 64)
FILES = ("screen.vert", "post.frag", "common.glsl", "pipeline.json")
RENDERERS = {"gl": "opengl", "vk": "vulkan"}


def expect(test, reason):
    if not test:
        raise ValueError(reason)


def json_write(path, data):
    path.write_text(json.dumps(data, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")


def invoke(cmd, env, cwd, name):
    with (cwd / name).open("wb") as stream:
        result = subprocess.run(cmd, check=False, cwd=cwd, env=env, timeout=300,
                                stdin=subprocess.DEVNULL, stdout=stream, stderr=subprocess.STDOUT)
        expect(not result.returncode, f"Native test failed. See {cwd / name}")


def batch(exe, base, backend, name, layout, cases, passes=None, capture=invoke, reject=True, document=None,
          radius4=False, chart=None):
    """Reuse a single process per fixture, preventing drift between toggles."""
    here = base / "sessions" / backend / name
    here.mkdir(parents=True, exist_ok=False)
    include_graph = passes is not None or document is not None
    with zipfile.ZipFile(SAMPLES / "Luna Notte v2.slyn") as archive:
        for file in FILES:
            entry = archive.getinfo("src/" + file)
            expect(entry.file_size <= 16384, file)
            data = archive.read(entry)
            if file == "post.frag" and radius4:
                binding = b"const float sfRadius = 3.0; // @sf radius"
                expect(data.count(binding) == 1, "Unexpected Luna Notte radius binding")
                data = data.replace(binding, binding.replace(b"3.0", b"4.0"))
            if file == "pipeline.json":
                if not include_graph:
                    continue
                desc = json.loads(data)
                if document is not None:
                    desc = document
                else:
                    desc["passes"] = passes
                    if layout == "quay":
                        desc["technique"] = "raster"
                data = json.dumps(desc).encode()
            (here / file).write_bytes(data)
    if layout == "quay":
        with (Image.open(QUAY) if chart is None else Image.fromarray(chart)) as img:
            expect(img.size == (1152, 648), "Quay dimensions changed")
            (here / "studio.rgba").write_bytes(img.convert("RGBA").transpose(Image.Transpose.FLIP_TOP_BOTTOM).tobytes())
    json_write(here / "studio-fixture.json",
               dict(mode=layout, cases=list(cases.values()), rejectEdit=reject))
    env = {k: v for k, v in os.environ.items()
           if not k.startswith(("SLY", "SAFEHOUSE", "CANE_", "VK_LAYER"))}
    for key in ("APPDATA", "LOCALAPPDATA", "USERPROFILE", "TEMP", "TMP", "XDG_DATA_HOME", "XDG_CONFIG_HOME"):
        d = here / key
        d.mkdir()
        env[key] = str(d)
    if layout in ("overlap", "pools"):
        env["SLYFORGE_COVERAGE_FRAME"] = "0"
    env["SLYFORGE_STUDIO_LIGHTS"] = "1"
    home = here / "profile"
    mods = home / "Mods"
    mods.mkdir(parents=True)
    cmd = [str(exe), "--studio-selftest", "--renderer", RENDERERS[backend],
           "--user-dir", str(home), "--mods", str(mods), "--out", "rgb.png"]
    json_write(here / "command.json", cmd)
    capture(cmd, env, here, "native.log")
    text = (here / "native.log").read_text("utf-8", errors="replace")
    expect("studio-test: passed" in text and "frame bypassed" not in text and
           "coverage failed" not in text and "validation error" not in text.lower(),
           f"Incomplete render, see {here / 'native.log'}")
    expect("applied studio-look (" + ("Vulkan" if backend == "vk" else "OpenGL") + ")" in text,
           "Backend missing or fallback")
    if reject:
        expect("failed edit and restore passed" in text, "Rollback probe did not run")
    if layout in ("pools", "overlap"):
        row = analyse(here / "frame-0-lights.json")
        expect(row["submitted"] == 64 == row["shaded"], f"Missing coverage at {here}")
        json_write(here / "coverage.json", row)
    images = {}
    for i, key in enumerate(cases):
        file = here / ("rgb.png" if not i else f"rgb-{i}.png")
        expect(file.is_file(), f"Missing image {file}")
        images[key] = file
    return images


def lights(exe, base, backend, layout, capture=invoke):
    cases = {"64": dict(count=64, capacity=64)}
    for n in COUNTS:
        cases.setdefault(str(n), dict(count=n, capacity=128 if n > 64 else 64))
    for omitted in (9, 64):
        cases[f"64-omit{omitted}"] = dict(count=64, omit=omitted, capacity=64)
    for n in SLOTS:
        cases[f"pool-{n}"] = dict(count=64, capacity=n)
    cases["65overflow"] = dict(count=65, capacity=64)
    for key in ("64", "64-omit9", "64-omit64", "128"):
        for half in (1, 2):
            cases[f"{key}-part{half}"] = {**cases[key], "linearPart": half}
    frames = batch(exe, base, backend, layout, layout, cases, ["lights"], capture)
    records = {}
    for section in ("series", "capacity"):
        folder = base / section / backend
        folder.mkdir(parents=True, exist_ok=True)
        for key in cases:
            if key.isnumeric() or "-omit" in key and "-part" not in key:
                if section == "capacity":
                    if key not in ("64-omit9", "64-omit64"):
                        continue
                source = key
            elif section == "capacity" and key.startswith("pool-"):
                source = key[5:]
            else:
                continue
            shutil.copyfile(frames[key], folder / f"{layout}-{source}.png")
    for key in ("64", "64-omit9", "64-omit64", "128"):
        hi, lo = (reference.capture(frames[f"{key}-part{i}"]).astype(np.float64) for i in (1, 2))
        value = (hi * 256. + lo) / 65535.
        ref = reference.reference_light(f"{layout}-{key}", 128)
        delta = np.max(np.abs(value - ref), axis=2)
        # One quantization step plus bounded FP32 evaluation error.
        records[key] = dict(max_linear=float(delta.max()), failed=int((delta > 2. / 65535.).sum()))
        if key == "64":
            all_on = value
        elif "-omit" in key:
            index = int(key.split("omit")[1])
            target = reference.lamp(index, layout)
            inside = target.distance2(reference.X[None, :], reference.Y[:, None]) < target.radius**2
            changed = np.any(value != all_on, axis=2)
            records[key].update(inside=int((inside & changed).sum()), outside=int((~inside & changed).sum()))
            expect(records[key]["inside"] > 0 and not records[key]["outside"], "Wrong linear footprint")
    folder = frames["64"].parent
    overflow = reference.capture(frames["65overflow"])
    records["overflow65"] = reference.compare(overflow, reference.expected(f"{layout}-65", 64),
                                               folder / "overflow-error.png")
    json_write(folder / "precise.json", records)
    expect(all(not r.get("failed") for r in records.values()) and records["overflow65"]["ok"],
           "Mismatch in linear reference or overflow. See " + str(folder))
    print(backend, layout, "64 submitted, 64 positive, 9/64 isolated", records["64"], flush=True)


def rgb(path):
    with Image.open(path) as image:
        return np.array(image.convert("RGB"), dtype=np.int16)


def quay(exe, base, backend, name, capture=invoke, web=None, radius4=False):
    passes = {"luna": None, "bloom": ["bloom"], "look-bloom": ["look", "bloom"]}[name]
    cases = {"0": {"strength": 0.}, "65": {"strength": .65}, "100": {"strength": 1.}}
    frames = batch(exe, base, backend, name, "quay", cases, passes, capture, radius4=radius4)
    source, zero, part, full = rgb(QUAY), rgb(frames["0"]), rgb(frames["65"]), rgb(frames["100"])
    expect(np.array_equal(source, zero), "0% must preserve the image exactly")
    delta = np.max(np.abs(part - np.rint(.35*source + .65*full)), axis=2)
    result = {"changed": int(np.any(part != source, axis=2).sum()), "mix_error": float(delta.max())}
    expect(result["changed"] > 0 and result["mix_error"] <= 1, "Invalid intensity blend")
    if web:
        for key in ("65", "100"):
            browser = rgb(web / f"{name}-{key}-full.png")
            actual = rgb(frames[key])
            result["web" + key] = reference.compare(actual, browser, frames[key].parent / ("web" + key + ".png"))
    json_write(frames["0"].parent / "compared.json", result)
    print(backend, name, result, flush=True)


def lut_reference(samples, table):
    """Interpolate the 9³ encoded RGB cube in float64, independent of atlas layout."""
    at = samples.astype(np.float64) * (8. / 255.)
    lower = np.floor(at).astype(np.int32)
    frac = at - lower
    result = np.zeros_like(at)
    for corner in itertools.product((0, 1), repeat=3):
        red, green, blue = np.minimum(lower + corner, 8).T
        weight = np.prod(np.where(corner, frac, 1. - frac), axis=1)
        result += weight[:, None] * table[blue, green, red]
    return result


def lut(exe, base, backend, capture=invoke):
    # The photo fixture accepts any bottom-up RGBA8 buffer. Cover all 512 cells,
    # both sides of each interior knot, the sRGB knee, black and white.
    codes = sorted({0, 1, 10, 11, 254, 255} | set(range(16, 256, 32)) |
                   {32 * k - offset for k in range(1, 8) for offset in (0, 1)})
    samples = np.array(list(itertools.product(codes, repeat=3)), dtype=np.uint8)
    chart = np.resize(samples, (648, 1152, 3))
    b, g, r = np.indices((9, 9, 9))
    identity = ((np.stack((r, g, b), axis=-1) * 255 + 4) // 8).astype(np.uint8)
    rotate = identity[..., [1, 2, 0]]
    # Alternating cross-terms distinguish trilinear from nearest, planar or
    # tetrahedral sampling. All three axes and the outermost panes matter.
    curved = np.stack((19*r + 80*((r+g) % 2), 17*g + 96*((g+b) % 2),
                       15*b + 112*((b+r) % 2)), axis=-1).astype(np.uint8)
    tests = {
        "absent": (None, "grade", 1.),
        "no-grade": (rotate, "lens", 1.),
        "disabled": (rotate, "grade", 0.),
        "identity": (identity, "grade", 1.),
        "permute": (rotate, "grade", None),  # default gradeLut must be 1
        "mixed": (rotate, "grade", .37),
        "curved": (curved, "grade", 1.),
    }
    cases = {"0": {"strength": 0.}, "65": {"strength": .65}, "100": {"strength": 1.}}
    paths, reports = {}, {}
    for name, (table, operation, mix) in tests.items():
        params = {} if mix is None else {"gradeLut": mix}
        doc = {"version": 2, "technique": "raster", "passes": [operation], "params": params}
        if table is not None:
            doc["lut"] = table.tobytes().hex()
        frames = batch(exe, base, backend, "lut-" + name, "quay", cases, capture=capture,
                       reject=name == "permute", document=doc, chart=chart)
        active = table is not None and operation == "grade" and mix != 0.
        mapped = lut_reference(samples, table) if active else samples.astype(np.float64)
        for key, row in cases.items():
            label = name + "-" + key
            paths[label] = frames[key]
            weight = row["strength"] * (1. if mix is None else mix)
            expected = np.rint(samples + weight * (mapped - samples)).astype(np.uint8)
            actual = rgb(frames[key])
            expect(actual.shape == chart.shape, "Unexpected chart size " + label)
            report = reference.compare(actual, np.resize(expected, chart.shape),
                                       frames[key].parent / (label + "-error.png"))
            report["changed_input"] = int(np.any(actual != chart, axis=2).sum())
            if not active or not weight:
                report["ok"] = report["ok"] and not report["changed_input"]
            elif name != "identity":
                report["ok"] = report["ok"] and report["changed_input"] > 0
            reports[label] = report
    json_write(base / f"lut-{backend}.json", {"levels": codes, "colours": len(samples), "cases": reports})
    failures = [key for key, report in reports.items() if not report["ok"]]
    expect(not failures, f"LUT mismatch {backend} {failures}. See {base / ('lut-' + backend + '.json')}")
    print(backend, "LUT", len(samples), "colours", len(reports), "frames, worst RGB error",
          max(row["max_rgb_codes"] for row in reports.values()), flush=True)
    return paths


def check(exe, base, backends, tasks, capture=invoke, web=None, radius4=False):
    expect(exe.is_file(), f"Missing executable {exe}")
    base.mkdir(exist_ok=False, parents=True)
    with exe.open("rb") as stream:
        json_write(base / "manifest.json", {"sha256": hashlib.file_digest(stream, "sha256").hexdigest(),
                                           "backends": backends, "cases": tasks, "lookRadius4": radius4})
    lut_frames = {}
    for backend in backends:
        for task in tasks:
            if task in ("pools", "overlap"):
                lights(exe, base, backend, task, capture)
            elif task == "lut":
                lut_frames[backend] = lut(exe, base, backend, capture)
            else:
                quay(exe, base, backend, task, capture, web, radius4)
    if "pools" in tasks or "overlap" in tasks:
        partial = not {"pools", "overlap"}.issubset(tasks)
        for folder, inputs in (("series", None), ("capacity", 64)):
            expect(reference.run(base / folder, backends, 128, partial, inputs) == 0,
                   "Light reference mismatch")
    if len(backends) == 2:
        if lut_frames:
            comparison = {key: reference.compare(rgb(gl), rgb(lut_frames["vk"][key]),
                                                 base / ("lut-" + key + "-errors.png"))
                          for key, gl in lut_frames["gl"].items()}
            json_write(base / "lut-parity.json", comparison)
            expect(all(item["ok"] for item in comparison.values()), "Cross-renderer LUT difference")
        for task in set(tasks) - {"pools", "overlap", "lut"}:
            comparison = {}
            for suffix in ("", "-1", "-2"):
                path = Path(task) / ("rgb" + suffix + ".png")
                gl, vk = (rgb(base / "sessions" / name / path) for name in ("gl", "vk"))
                comparison[path.name] = reference.compare(gl, vk, base / (task + suffix + "-errors.png"))
            json_write(base / (task + "-parity.json"), comparison)
            expect(all(item["ok"] for item in comparison.values()), "Cross-renderer difference " + task)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--exe", required=True, type=Path)
    parser.add_argument("--out", required=True, type=Path, help="Fresh private output folder")
    parser.add_argument("--browser", type=Path, help="Matching optional web captures")
    parser.add_argument("--radius4", action="store_true", help="Use the 4-texel Luna Notte acceptance edit")
    parser.add_argument("--backend", choices=RENDERERS)
    options = ["pools", "overlap", "luna", "bloom", "look-bloom"]
    parser.add_argument("--case", dest="scenes", choices=options + ["lut"], action="append")
    args = parser.parse_args()
    check(args.exe.resolve(), args.out.resolve(), [args.backend] if args.backend else list(RENDERERS),
          args.scenes or options, web=args.browser, radius4=args.radius4)


if __name__ == "__main__":
    main()
