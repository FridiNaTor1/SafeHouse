"""Check the real SDK water test with a private WPF sample and optional local mesh.

Requires Pillow. No image or other assets from an installation are stored in the repository.
"""
import argparse
import json
from pathlib import Path
import runpy
import shutil
import tempfile

from PIL import Image, ImageChops, ImageStat

base = runpy.run_path(str(Path(__file__).with_name("Test-GuestObject.py")))
require, execute, digest = (base[k] for k in ("require", "execute", "digest"))


def check(args):
    folder = Path(tempfile.mkdtemp(prefix="water-surface-", dir=args.output))
    print(folder, flush=True)
    data = args.data / base["REGIONS"][args.region]
    base["check_installation"](data, args.region)
    row, = [r for r in json.loads(args.report.read_bytes())
            if r.get("Kind") == "ship" and r.get("Region", args.region) == args.region
            and (r.get("Group") == "p_boat_hero" if args.linked else "Group" not in r)]
    owner = row["Id"]
    package, grant, _, wasm = base["inspect_sample"](folder, args.cli, row)
    mods = folder / "Profile" / "Mods"
    mods.mkdir(parents=True)
    execute(folder, "install", args.cli, "library", "install", mods, package, grant)
    execute(folder, "enable", args.cli, "library", "enable", mods, owner, grant)
    local = []
    if args.linked:
        src = (args.report.parent / owner / "Profile/object-preview.glb").resolve(strict=True)
        require(src.parent.parent.parent == args.report.parent and digest(src) == row["previewHash"],
                "Unexpected preview")
        local = ["--guest-object-preview", shutil.copyfile(src, mods.parent / src.name)]
    log = execute(folder, "game", args.runtime, "--data-dir", data, "--user-dir", mods.parent,
                  "--mods", mods, "--no-mod-packages", "--mod-test-world", "--guest-library", mods,
                  "--guest-required", owner, "--headless", "--fixed-dt", "--renderer", args.renderer,
                  "--size", "960x540", "--guest-object", "water", *local, "--frames", 204,
                  "--press", "CROSS@80+110,R2@98+45,LX=219@129+61", "--screenshot", "end.png",
                  trace=True, extra_env={"SLY2N_SHOTAT": "35,77,136,182"})
    require("204 frames: update " in log and "quarantined" not in log and "mod sea:" not in log and
            "wake=0" in log and "wake=1" in log and f"released {owner}" in log, "Incomplete water test")
    renderer = ("vulkan" if "Renderer: Vulkan (" in log and "Presenting through OpenGL" not in log
                else "opengl" if "OpenGL: " in log else "unknown")
    cameras = base["CAMERA"].findall(log)
    require(len(cameras) == 204 and cameras[35][1:] == cameras[77][1:], "Need identical idle views")
    images = sorted(folder.glob("frame_*.png"))
    require(len(images) == 4, "Missing frame")
    idle, ready, moving, turned = (Image.open(p).convert("RGB") for p in images)
    # The sides exclude all avatar/HUD geometry. The top right was black on the tiled floor.
    sides = [(10, 248, 258, 515), (702, 248, 950, 515)]
    changes = [ImageStat.Stat(ImageChops.difference(idle.crop(b), ready.crop(b))).mean[1] for b in sides]
    horizon = [ImageStat.Stat(im.crop((540, 0, 956, 8))).mean[2] for im in (idle, moving, turned)]
    texture = [ImageStat.Stat(moving.crop(b)).stddev[1] for b in sides]
    record = dict(edition=args.region, runtime=digest(args.runtime), wasm=wasm, model=owner,
                  requested=args.renderer, renderer=renderer, idleChange=changes, topBlue=horizon, variation=texture,
                  shots={p.name: digest(p) for p in images})
    (folder / "result.json").write_text(json.dumps(record, indent=2), encoding="utf-8")
    print(changes, horizon, texture)
    require(renderer == args.renderer, f"Requested {args.renderer} but used {renderer}")
    require(min(changes) > 1, "Water frozen around the stationary boat")
    require(min(horizon) > 20, "Black horizon")
    require(min(texture) > 4, "Flat fill instead of surface detail")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("runtime", "cli", "data", "report", "output"):
        parser.add_argument(name, type=lambda s: Path(s).resolve(strict=True))
    parser.add_argument("--region", choices=base["REGIONS"], default="Europe")
    parser.add_argument("--renderer", choices=("opengl", "vulkan"), default="opengl")
    parser.add_argument("--linked", action="store_true")
    check(parser.parse_args())
