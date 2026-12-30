"""Exercise the actual glob shaders in a private GL 4.3 context.

Run with Python, ModernGL, NumPy and Pillow. No game installation or assets
are required. The optional argument is an output directory for pixel evidence.
"""
import json
import os
from pathlib import Path
import struct
import sys
import tempfile

import moderngl as gl
import numpy as np
from PIL import Image

source = Path(__file__).resolve().parents[2]
out = Path(tempfile.mkdtemp(prefix="material-gpu-", dir=sys.argv[1] if len(sys.argv) > 1 else None))
headless = sys.platform.startswith("linux") and not os.environ.get("DISPLAY")
ctx = gl.create_standalone_context(require=430, **({"backend": "egl"} if headless else {}))
target = ctx.simple_framebuffer((192, 192), components=4)
target.use()
identity = np.eye(4, dtype="f4").tobytes()
vertices = [(x, y, 0, (x + 1) / 2, (y + 1) / 2, 200, 200, 200, 128, 0, 0, 0, 0, .185, -.205, .96)
            for x, y in ((-1,-1), (1,-1), (-1,1), (1,1))]
geometry = ctx.buffer(np.array(vertices, dtype="f4").tobytes())
# The same quad tilted through the near plane (w - z = 0), for the near-clip stage.
crossing = ctx.buffer(np.array([(v[0], v[1], 1 + .6 * v[0], *v[3:]) for v in vertices], dtype="f4").tobytes())
records = ctx.buffer(reserve=160)
records.bind_to_storage_buffer(0)
draw = ctx.buffer(struct.pack("<3fI", 0, 0, 1, 0))
draw.bind_to_storage_buffer(1)
dummy = ctx.buffer(reserve=256)
for slot in (2, 3, 4):
    dummy.bind_to_storage_buffer(slot)
atlas = ctx.texture((4, 4), 4, alignment=1)
atlas.use(0)
atlas.filter = (gl.LINEAR, gl.LINEAR)
atlas.repeat_x = atlas.repeat_y = False
report = {"renderer": ctx.info["GL_RENDERER"]}


# The programs every player draws with must not carry the material code: it is a variant (gl.cpp FBuildGlobMaterial).
for extension in ("vert", "geom", "frag"):
    depth, wanted = [], (source / ("glob." + extension)).read_text().splitlines()
    for line in wanted:
        word = line.split("//")[0].split()
        if word and word[0] in ("#ifdef", "#if", "#ifndef"):
            depth.append(word[:2] == ["#ifdef", "SLY_MATERIAL"])
        elif word and word[0] in ("#else", "#elif"):
            depth[-1] = False
        elif word and word[0] == "#endif":
            depth.pop()
        else:
            assert word[:2] != ["#define", "SLY_MATERIAL"], extension
            assert any(depth) or "vSf" not in line.split("//")[0] or word[0] == "#define", (extension, line)


def shaders(with_material, clip, mesh=geometry):
    def stage(extension):
        defines = ("#define SLY_MATERIAL 1\n" if with_material else "") + ("#define GEOM 1\n" if clip else "")
        return (source / ("glob." + extension)).read_text().replace("#version 430 core\n", "#version 430 core\n" + defines)
    program = ctx.program(vertex_shader=stage("vert"), fragment_shader=stage("frag"),
                          geometry_shader=stage("geom") if clip else None)
    program["matWorldToClip"].write(identity)
    program["posCamera"].value = (0, 0, 2)
    program["dirCamera"].value = (0, 0, -1)
    program["icolor"].value = 0
    program["fTextured"].value = 1
    program["tex"].value = 0
    return ctx.vertex_array(program, [(mesh, "3f 2f 4f 4f 3f", "aPos", "aUv", "aRgbaA", "aRgbaB", "aNormal")])


def render(vao, active=True, base=(255, 255, 255, 255), normal=(128, 128, 255, 255),
           orm=(255, 255, 255, 255), emission=(0, 0, 0, 255), rough=.6, metal=.15, tint=(1, 1, 1, 1)):
    tiles = np.array([[base, normal], [orm, emission]], dtype="u1")
    atlas.write(tiles.repeat(2, 0).repeat(2, 1).tobytes())
    params = struct.pack("<4f4I12f4I", 0, 0, 0, 0, 0, 0, 0, int(active), *tint, metal, rough, 0, 1,
                         .25, .25, 1, 1 / 255, 0, 0, 0, 0)
    records.write(identity + params)
    target.clear()
    vao.render(gl.TRIANGLE_STRIP)
    assert ctx.error == "GL_NO_ERROR"
    return np.frombuffer(target.read(components=4), dtype=np.uint8).reshape((192, 192, 4))


for clipped in (False, True):
    legacy = shaders(False, clipped)
    mod = shaders(True, clipped)
    before = render(legacy, active=False)
    assert np.array_equal(before, render(mod, active=False))
    plain = render(mod)
    samples = dict(
        roughness=render(mod, rough=.13),
        metallic=render(mod, metal=.95),
        normal=render(mod, normal=(200, 80, 112, 255)),
        orm=render(mod, orm=(127, 100, 0, 255)),
        emission=render(mod, emission=(0, 255, 0, 255)),
        factors=render(mod, tint=(1, .2, .2, 1)),
        base=render(mod, base=(255, 0, 0, 255)),
        override=render(mod, base=(0, 0, 255, 255)),
        cutout=render(mod, base=(255, 255, 255, 0)))
    changes = {name: int(np.count_nonzero(np.any(np.abs(pixels.astype(int) - plain) > 3, axis=2)))
               for name, pixels in samples.items()}
    assert min(changes.values()) > 100, changes
    assert samples["base"][:, :, 0].mean() > 5 * samples["base"][:, :, 2].mean()
    assert samples["override"][:, :, 2].mean() > 5 * samples["override"][:, :, 0].mean()
    assert not np.any(samples["cutout"])
    assert np.array_equal(samples["base"], render(mod, base=(255, 0, 0, 255)))
    assert np.array_equal(before, render(mod, active=False))
    key = "nearclip" if clipped else "direct"
    report[key] = changes
    Image.fromarray(np.concatenate([before, plain, *samples.values()], axis=1)).save(out / (key + ".png"))

# Across the near plane: the stage's clipped polygon covers what the GPU's own clipping does. A flat atlas and no
# highlight, so that the values do not depend on how the stage interpolates.
flat = dict(rough=1, metal=0, normal=(128, 128, 255, 255))
for name, material in (("legacy", False), ("material", True)):
    pictures = [render(shaders(material, clip, crossing), active=material, **flat) for clip in (True, False)]
    covered = [np.any(p > 0, axis=2) for p in pictures]
    assert .2 < covered[0].mean() < .8, covered[0].mean()
    assert np.count_nonzero(covered[0] != covered[1]) <= 192, name
    both = covered[0] & covered[1]
    worst = int(np.abs(pictures[0].astype(int) - pictures[1])[both].max())
    assert worst <= 2, (name, worst)
    report["crossing " + name] = {"covered": float(covered[0].mean()), "largest difference": worst}
    Image.fromarray(np.concatenate(pictures, axis=1)).save(out / ("crossing-" + name + ".png"))
(out / "report.json").write_text(json.dumps(report, indent=2))
print("PASS", out, report)
