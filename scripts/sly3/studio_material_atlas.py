#!/usr/bin/env python3
"""Author a single-layer format 1 material atlas. Requires NumPy and Pillow.

Use your own opaque albedo and one or more matching PNG maps. In this atlas
row zero is UV v=0. Supply tangent normals in that orientation. The existing
loader takes a loose Materials.json keyed by the original texture filename.
Use that route without a replacement texture. A palette pair has a different
layout. This utility never writes Materials.json or installs a pack.
"""
import argparse
from io import BytesIO
from pathlib import Path

import numpy as np
from PIL import Image


MAPS = ("normal", "detail", "height", "ao", "roughness", "metallic", "specular", "emissive")


def combine_normals(base, detail):
    """Reorient a detail normal onto the authored base, preserving flat texels."""
    # Process strips so the intermediate float images stay small.
    result = base.copy()
    for y in range(0, base.height, 32):
        bounds = (0, y, base.width, min(y + 32, base.height))

        def unpack(image):
            v = np.asarray(image.crop(bounds), dtype=np.float32) - 128
            v /= np.maximum(1, np.linalg.norm(v, axis=2, keepdims=True))
            return v

        t = unpack(base)
        t[..., 2] += 1
        u = unpack(detail)
        u[..., :2] *= -1
        if np.any(t[..., 2] <= 0) or np.any(u[..., 2] <= 0):
            raise ValueError("Detail composition requires forward-facing normal maps")
        n = t * (np.sum(t * u, axis=2, keepdims=True) / t[..., 2:]) - u
        pixels = np.clip(np.rint(n * 127 + 128), 0, 255).astype("uint8")
        neutral = np.all(u[..., :2] == 0, axis=2)
        pixels[neutral] = np.asarray(base.crop(bounds))[neutral]
        result.paste(Image.fromarray(pixels), bounds)
    return result


def compose(albedo, **maps):
    """No diffuse-only override and no normals or heights derived from brightness."""
    if albedo.mode not in ("RGB", "RGBA") or max(albedo.size) > 4096:
        raise ValueError("Use RGB or opaque RGBA up to 4096 pixels per side")
    if albedo.mode == "RGBA" and albedo.getchannel("A").getextrema()[0] != 255:
        raise ValueError("A single-layer static atlas needs an opaque albedo")
    if not maps or not maps.keys() <= set(MAPS):
        raise ValueError("Without authored maps, leave the original diffuse texture active")
    for key, image in maps.items():
        expected = "RGB" if key in ("normal", "detail", "emissive") else "L"
        if image.mode != expected or image.size != albedo.size:
            raise ValueError(f"{key} must be {expected} at the albedo dimensions")

    w, h = albedo.size
    result = Image.new("RGBA", (w * 2, h * 2), (0, 0, 0, 255))
    result.paste(albedo, (0, 0))
    normal = maps.get("normal") or Image.new("RGB", (w, h), (128, 128, 255))
    if "detail" in maps:
        normal = combine_normals(normal, maps["detail"])
    height = maps.get("height") or Image.new("L", (w, h), 255)
    result.paste(Image.merge("RGBA", (*normal.split(), height)), (w, 0))
    # White keeps the material factor. With the optional v2 mask, white in
    # ORM alpha leaves the legacy 4% dielectric reflectance untouched.
    white = Image.new("L", (w, h), 255)
    channels = [maps.get(name, white) for name in ("ao", "roughness", "metallic", "specular")]
    result.paste(Image.merge("RGBA", channels), (0, h))
    if "emissive" in maps:
        result.paste(maps["emissive"], (w, h))
    return result


def load(path):
    with Image.open(path, formats=("PNG",)) as image:
        if (image.is_animated or max(image.size) > 4096 or image.mode not in ("RGB", "RGBA", "L")
                or "transparency" in image.info):
            raise ValueError(f"Unsupported material map: {path.name}")
        return image.copy()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("albedo", type=Path)
    parser.add_argument("output", type=Path, help="New .png path, never overwritten")
    for key in MAPS:
        parser.add_argument("--" + key, type=Path)
    args = parser.parse_args()
    if args.output.suffix != ".png":
        parser.error("Choose an output name ending in .png")
    try:
        maps = {key: load(getattr(args, key)) for key in MAPS if getattr(args, key)}
        image = compose(load(args.albedo), **maps)
        data = BytesIO()
        image.save(data, format="PNG")
        if data.tell() > 96 << 20:
            raise ValueError("Atlas exceeds the 96 MiB loader limit")
        with args.output.open("xb") as target:
            target.write(data.getbuffer())
    except (OSError, ValueError) as error:
        parser.error(str(error))
    print(f"{image.width} x {image.height} RGBA8")


if __name__ == "__main__":
    main()
