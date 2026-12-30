"""Quay at dusk. Deterministic SDR colour fixture for the two Studio previews.

No scene inputs: geometry, surface colours, lighting and ripples are generated
here. This is a stylized illustration, with no associated game buffers.
"""

import argparse
import hashlib
import io
import os
from math import cos, pi, sin, sqrt
from pathlib import Path
from random import Random

for var in ("OPENBLAS_NUM_THREADS", "OMP_NUM_THREADS", "MKL_NUM_THREADS"):
    os.environ[var] = "1"

import numpy as np
from PIL import Image, ImageDraw

W, H, AA = 1152, 648, 2
SEED = 0xC0A57
VP = 590
INK = (11, 20, 40)
BRASS = (201, 140, 80)
PEARL = (255, 242, 188)
BLUE = (142, 175, 206)


def tint(rgb, delta):
    return tuple(max(0, min(255, int(v + delta))) for v in rgb)


def scaled(*points):
    return [(round(x * AA), round(y * AA)) for x, y in points]


def polygon(rgb, *points):
    draw.polygon(scaled(*points), fill=rgb)


def stroke(rgb, width, *points):
    draw.line(scaled(*points), fill=rgb, width=max(1, round(width * AA)), joint="curve")


def oval(rgb, x, y, rx, ry):
    draw.ellipse(scaled((x - rx, y - ry), (x + rx, y + ry)), fill=rgb)


def box(rgb, x, y, w, h):
    draw.rectangle(scaled((x, y), (x + w, y + h)), fill=rgb)


def arc(x, y, rx, ry, count=24):
    return [(x - rx * cos(a * pi / count), y - ry * sin(a * pi / count)) for a in range(count + 1)]


def sky():
    # Blue hour, with a warmer haze band near the horizon.
    y, x = np.ogrid[: H * AA, : W * AA]
    x, y = x / AA, y / AA
    gradient = [(17, 34, 79), (52, 94, 151), (106, 151, 185), (224, 172, 168), (250, 193, 144), (88, 123, 156)]
    rgb = np.stack([np.interp(y, [0, 110, 178, 260, 302, 360], c) for c in zip(*gradient)], axis=-1)
    r2 = (x - 696) ** 2 + (y - 112) ** 2
    haze = 0.25 * np.exp(-r2 / 15000) + 0.35 * np.exp(-r2 / 1800)
    sky_field = rgb + haze[:, :, None] * (192, 206, 211)
    return Image.fromarray(sky_field.clip(0, 255).astype("uint8"))


def skyline():
    for _ in range(90):
        x, y = rng.randrange(260, 930), rng.randrange(5, 194)
        oval(tint(BLUE, rng.randrange(-18, 50)), x, y, 0.6, 0.6)
    oval((254, 250, 227), 696, 112, 31, 31)
    for x, y, n, col in [
        (248, 149, 100, (95, 140, 182)),
        (772, 136, 60, (88, 134, 179)),
        (524, 187, 34, (157, 168, 193)),
        (622, 215, 72, (191, 170, 186)),
        (394, 226, 43, (214, 174, 178)),
    ]:
        for _ in range(n):
            tx = rng.uniform(-0.2, 1)
            ty = y + rng.uniform(-8, 2) * (1 - tx)
            oval(tint(col, 15 * (ty - y) / 8), x + tx * n * 2.7, ty, rng.uniform(4, 18), rng.uniform(0.5, 3))
    for x, y, s in [(586, 128, 9), (610, 101, 6), (568, 116, 5), (622, 127, 3)]:
        stroke(
            (31, 51, 91),
            s / 5,
            (x - s, y),
            (x - s * 0.5, y),
            (x, y + s * 0.24),
            (x + s * 0.37, y - s * 0.31),
            (x + s * 0.93, y - s * 0.6),
        )
    for i, col in enumerate([(132, 121, 145), (88, 93, 128), (56, 75, 110)]):
        for x in range(280, 900, 17):
            y = rng.randint(236, 281) + 31 * i
            w = rng.randint(22, 42)
            box(col, x, y, w, 400 - y)
            polygon(col, (x - 2, y), (x + w / 2, y - rng.randint(3, 11)), (x + w + 2, y))
            box(col, x + 3, y - 10, 4, 13)
            for u in range(x + 4, x + w - 2, 8):
                box(rng.choice([INK, (239, 177, 108), col]), u, y + 9, 3, 6)
    # Ribbed copper cupolas.
    for x, y, r in [(526, 247, 28), (638, 251, 23), (586, 240, 46)]:
        box((99, 98, 134), x - r, y - 5, r * 2, 80)
        for k in range(-2, 3):
            box((53, 65, 103), x + k * r * 0.38 - r * 0.08, y + 5, r * 0.15, 20)
        box((64, 82, 117), x - 5, y - r * 1.35, 10, 19)
        stroke((52, 72, 109), 1.4, (x, y - r * 1.8), (x, y - r))
        oval((242, 183, 117), x, y - r * 1.55, 2, 2)
        polygon((73, 94, 128), *arc(x, y, r, r * 1.07))
        for j in range(5):
            stroke((132, 152, 166), 1, *arc(x, y, r * j * 0.25, r * 1.07))
        box((55, 73, 107), x - r - 3, y - 2, r * 2 + 6, 4)
    # Narrow campanile with a lit dial and open belfry.
    x = 462
    box((80, 68, 96), x - 25, 117, 50, 201)
    box((121, 88, 102), x + 12, 118, 13, 184)
    for pos in [x - 22, x + 8]:
        box((55, 55, 85), pos, 172, 2, 75)
        box((55, 55, 85), pos, 259, 2, 40)
    for k in range(-2, 3):
        box((61, 64, 94), x + k * 11 - 2, 92, 4, 27)
    for j in [90, 116, 122, 161, 249]:
        box((52, 56, 85), x - 30, j, 60, 5)
        box((165, 121, 113), x - 30, j, 60, 1)
    polygon((41, 62, 92), (x - 27, 90), (x, 30), (x + 28, 90))
    polygon((86, 110, 133), (x + 8, 90), (x, 30), (x + 28, 90))
    stroke((50, 61, 94), 1.6, (x, 16), (x, 41))
    oval(BRASS, x, 27, 2, 2)
    oval((46, 46, 79), x - 5, 144, 14, 14)
    oval((255, 201, 118), x - 5, 144, 10, 10)
    stroke(INK, 1.2, (x - 9, 139), (x - 5, 144), (x + 2, 141))
    for y in range(181, 249, 19):
        box((42, 48, 77), x - 9, y, 5, 9)


def window(p, u, v, w, h, light, shutters):
    # Local coordinates lie in the wall plane. Arched fanlight over two sashes.
    base = (26, 34, 54)
    col = (246, 163, 83) if light else (37, 56, 82)
    surround = (137, 130, 131)
    for pad, color in [(3, surround), (1, base), (-2, col)]:
        polygon(
            color,
            p(u - w - pad, v),
            p(u + w + pad, v),
            *(p(x, y) for x, y in reversed(arc(u, v - h, w + pad, w + pad))),
        )
    if light:
        polygon(
            (255, 218, 134),
            p(u - w * 0.7, v - 2),
            p(u + w * 0.46, v - 2),
            p(u + w * 0.62, v - h),
            p(u - w * 0.27, v - h),
        )
    for k in (0, 0.5, 1):
        stroke(base, 1.8, p(u - w, v - h * k), p(u + w, v - h * k))
    for du in (-w * 0.6, 0, w * 0.6):
        stroke(base, 1, p(u, v - h), p(u + du, v - h - sqrt(w * w - du * du)))
    stroke(base, 2, p(u, v), p(u, v - h))
    if shutters:
        for side in (-1, 1):
            a, b = u + side * (w + 3), u + side * (1.85 * w + 3)
            polygon((20, 46, 59), p(a, v), p(b, v), p(b, v - h), p(a, v - h))
            for yy in range(3, int(h) - 2, 4):
                stroke((47, 69, 78), 1, p(a, v - yy), p(b, v - yy))
    stroke(base, 5, p(u - w - 6, v + 3), p(u + w + 6, v + 3))
    stroke((177, 160, 146), 3, p(u - w - 6, v), p(u + w + 6, v))


def house(a, b, top, colour, bays, floors, brick=False):
    mid = (a + b) / 2
    width = b - a
    floor = 350 + abs(mid - VP) * 0.185
    step = (floor - top) / floors

    def p(u, v):
        return u, 350 + (v - 350) * abs(u - VP) / abs(mid - VP)

    def strip(v, h, c, over=0):
        polygon(c, p(a - over, v), p(b + over, v), p(b + over, v + h), p(a - over, v + h))

    strip(top, floor - top, colour)
    if brick:
        for i in range(int((floor - top) / 9)):
            y = top + i * 9
            for u in range(a - (i % 2) * 13, b, 27):
                l, r = max(u, a), min(u + 26, b)
                col = tint(colour, rng.randint(-11, 10))
                polygon(col, p(l, y), p(r, y), p(r, y + 8), p(l, y + 8))
                stroke(tint(col, 22), 0.5, p(l, y), p(r, y))
                stroke(tint(col, -16), 0.5, p(l, y + 8), p(r, y + 8))
    # Receding cornices, roof tiles, gutters, shutters and little iron balconies.
    strip(top - 16, 20, (70, 50, 67))
    strip(top, 8, (32, 33, 54), 6)
    strip(top, 2, (148, 105, 94), 6)
    strip(top + 9, 3, tint(colour, 29))
    for u in range(a, b, 9):
        stroke((100, 74, 84), 1, p(u, top - 15), p(u + 1, top))
    chimney = a + 0.21 * width
    x, y = p(chimney, top - 13)
    box((53, 46, 68), x - 5, y - 21, 10, 24)
    box((93, 73, 85), x - 7, y - 21, 14, 3)
    for i in range(floors):
        y = floor - step * i - step * 0.16
        strip(y + step * 0.1, 4, tint(colour, -24))
        strip(y + step * 0.1, 1, tint(colour, 32))
        for j in range(bays):
            u = a + (j + 0.5) * width / bays
            w = width / bays * 0.19
            window(p, u, y, w, step * 0.48, rng.random() < 0.38, i > 0)
            if i and (i + j) % 3 == 1:
                rail = w * 1.4
                stroke(INK, 2, p(u - rail, y - 16), p(u + rail, y - 16))
                for k in range(-4, 5):
                    xx = u + k * rail / 4
                    stroke(INK, 1.2, p(xx, y - 16), p(xx, y))
                for _ in range(28):
                    x1, y1 = p(u + rng.uniform(-rail, rail), y - rng.uniform(13, 22))
                    oval(rng.choice([(20, 47, 58), (41, 76, 62), (161, 59, 76)]), x1, y1, 2, 2)
    stroke(INK, 4, p(a + 3, top), p(a + 3, floor))
    stroke(tint(colour, 46), 1, p(a + 2, top), p(a + 2, floor))


def inset():
    # The quay continues through the arch. Small lit windows mark the far bank.
    rr = Random(SEED + 11)
    for x in range(430, 770, 21):
        c = tint((71, 84, 120), rr.randrange(-7, 9))
        y = rr.randrange(322, 343)
        polygon(c, (x, y), (x + 10, y - 7), (x + 21, y), (x + 21, 365), (x, 365))
        stroke((40, 56, 90), 2, (x, y), (x + 10, y - 7), (x + 21, y))
        for u in range(x + 4, x + 19, 7):
            for v in range(y + 4, 361, 10):
                box(rr.choice([(47, 61, 93), (255, 195, 115)]), u, v, 2, 4)
    box((30, 50, 81), 450, 365, 270, 8)
    for d, k in [(-1, 0.56), (1, 0.30)]:

        def point(u, slope):
            return VP + d * u, 350 + slope * u

        polygon((40, 51, 79), point(18, 0.2), point(155, 0.2), point(155, k), point(18, k))
        stroke((104, 120, 144), 1.6, point(18, k), point(155, k))
        for i in [31, 44, 61, 80]:
            x, y = point(i, k - 0.06)
            stroke(INK, 2.3, (x, y), (x, y - 0.34 * i))
            oval(PEARL, x, y - 0.32 * i, 0.024 * i, 0.041 * i)
            lamps.append((x, y - 0.32 * i, 0.00098 * i))


def bridge():
    # Elliptical voussoirs, with enough separation to resolve at half size.
    def ring(r, theta):
        return 597 - cos(theta) * (173 + r), 400 - sin(theta) * (82 + r)

    def deck(x, rise):
        return x, 268 + rise + 63 * ((x - 597) / 248) ** 2

    positions = range(331, 866, 2)
    polygon(
        (56, 61, 85),
        *(deck(x, 12) for x in positions),
        (865, 402),
        (770, 402),
        *reversed(arc(597, 400, 173, 82, 60)),
        (331, 402),
    )
    stroke((30, 35, 57), 11, *arc(597, 400, 178, 87, 60))
    for i in range(35):
        a, b = i * pi / 35, (i + 1) * pi / 35 - 0.005
        col = tint((117, 118, 130), rng.randint(-15, 15))
        polygon(col, ring(11, a), ring(11, b), ring(28, b), ring(28, a))
        stroke((178, 160, 142), 0.8, ring(28, a), ring(28, b))
    for x in range(331, 866, 10):
        stroke((81, 80, 104), 4, deck(x, 1), deck(x, 19))
        stroke((145, 138, 146), 1.5, deck(x - 1, 1), deck(x - 1, 19))
    for v, w, c in [(20, 7, (39, 43, 69)), (16, 5, (143, 138, 146)), (2, 5, (46, 48, 71)), (0, 2, (211, 176, 142))]:
        stroke(c, w, *(deck(x, v) for x in positions))
    for s in (-1, 1):
        for i in range(4):
            x = 597 + s * (178 + i * 18)
            y = deck(x, 0)[1]
            for k in range(2):
                stroke((54, 51, 77), 2, (x - 7, y + 34 + 9 * k), (x + 7, y + 34 + 9 * k))
        for offset in (125, 196):
            x, y = deck(597 + s * offset, 1)
            box((73, 72, 94), x - 5, y - 7, 10, 23)
            box((166, 150, 143), x - 6, y - 7, 12, 4)
    polygon((159, 147, 142), (585, 287), (609, 287), (605, 313), (589, 313))
    oval((64, 59, 83), 597, 298, 7, 7)
    polygon(BRASS, (597, 291), (601, 298), (597, 305), (593, 298))
    for x in (506, 688):
        lantern(*deck(x, 5), 0.21)


def lantern(x, y, s):
    def p(i, j):
        return (x + s * i, y + s * j)

    def turned(profile, color):
        polygon(color, *(p(-w, h) for w, h in profile), *(p(w, h) for w, h in reversed(profile)))

    bronze = (50, 42, 52)
    turned(
        [
            (18, 0),
            (18, -6),
            (12, -9),
            (11, -21),
            (8, -27),
            (6, -45),
            (4, -144),
            (8, -153),
            (6, -160),
            (10, -165),
            (22, -175),
        ],
        INK,
    )
    for h, w in [(-6, 18), (-21, 12), (-46, 8), (-129, 6), (-146, 8), (-151, 9), (-174, 24)]:
        stroke(INK, 6 * s, p(-w, h), p(w, h))
        stroke(BRASS, 1.8 * s, p(-w * 0.8, h - 2), p(w * 0.4, h - 2))
    stroke(BRASS, 1.2 * s, p(-5, -46), p(-3, -146))
    stroke((99, 108, 121), 2 * s, p(4, -46), p(3, -126))
    for side in (-1, 1):
        curl = [p(side * (16 + cos(i * 0.18) * i * 0.3), -151 + sin(i * 0.18) * i * 0.3) for i in range(34)]
        stroke(INK, 3 * s, *curl, p(side * 24, -174))
    turned([(21, -174), (31, -232)], bronze)
    turned([(18, -178), (27, -229)], (255, 180, 62))
    turned([(11, -178), (16, -229)], PEARL)
    turned([(7, -179), (10, -228)], (255, 253, 219))
    stroke((255, 255, 249), 8 * s, p(-1, -185), p(-1, -225))
    for side in (-1, 1):
        stroke((93, 52, 33), 2.2 * s, p(side * 11, -176), p(side * 16, -231))
        stroke((252, 163, 63), 1.6 * s, p(side * 19, -174), p(side * 29, -231))
    turned([(34, -231), (34, -236), (28, -237), (10, -250), (8, -256), (3, -260)], INK)
    polygon((75, 88, 106), p(-25, -238), p(-10, -248), p(0, -248), p(11, -238))
    stroke(BRASS, 1.6 * s, p(-32, -233), p(30, -233))
    stroke(INK, 3 * s, p(0, -256), p(0, -271))
    oval(INK, *p(0, -263), 5 * s, 5 * s)
    oval(BRASS, *p(-1, -266), 1.8 * s, 1 * s)
    lamps.append((x, y - 203 * s, s))


def quay(side):
    # The long paving joints meet at VP. Transverse joints are horizontal.
    k = 0.56 if side < 0 else 0.30
    slope = k - 0.07
    final = 489 if side < 0 else 692
    origin = -10 if side < 0 else W + 10
    pavement = (85, 88, 110) if side < 0 else (76, 80, 101)

    def at(x, r):
        return x, 350 + abs(x - VP) * r

    def pave(f, y):
        return VP + side * f * y, 350 + y

    shades = Random(SEED + side)
    for i in range(9):
        f = 1 / slope + 0.44 * i
        y = abs(final - VP) / f
        while y < (VP + 25) / f:
            y2 = y * shades.uniform(1.09, 1.17)
            col = tint(pavement, shades.randint(-9, 10))
            a, b = pave(f, y), pave(f + 0.44, y)
            c, d = pave(f + 0.44, y2), pave(f, y2)
            polygon(col, a, b, c, d)
            stroke(tint(col, -25), 0.006 * y, a, b)
            stroke(tint(col, -18), 1.3, a, d)
            stroke(tint(col, 15), 0.8, (a[0], a[1] + 1.2), (b[0], b[1] + 1.2))
            y = y2
    for i in range(3):
        x = origin
        while abs(x - VP) > abs(final - VP):
            x2 = VP + (x - VP) * (0.82 if i % 2 == 0 and x == origin else 0.72)
            if abs(x2 - VP) < abs(final - VP):
                x2 = final
            r1, r2 = [(k - 0.07, k - 0.048), (k - 0.048, k - 0.016), (k - 0.016, k)][i]
            col = tint([(127, 131, 146), (64, 69, 86), (36, 45, 70)][i], shades.randint(-12, 12))
            polygon(col, at(x, r1), at(x2, r1), at(x2, r2), at(x, r2))
            stroke(tint(col, 42), 1, at(x, r1), at(x2, r1))
            stroke(tint(col, -26), 1.8, at(x2, r1), at(x2, r2))
            x = x2
    # Close the near towpath with a step down into the undercroft.
    edge = final + side * 2
    dark = (34, 41, 63)
    polygon(dark, at(edge, 0.135), at(edge, k), at(edge - 5 * side, k), (edge - 5 * side, 369))
    stroke((101, 105, 127), 1.4, at(edge, 0.135), at(edge, k))
    for x, scale in ([(372, 0.46), (222, 1.19)] if side < 0 else [(836, 0.54), (1012, 0.95)]):
        lantern(*at(x, k - 0.084), scale)


def dress():
    rr = Random(SEED + 12)
    # A scalloped canvas awning, a hanging medallion and trailing foliage.
    for j in range(10):
        x = j * 18 - 20
        y = 279 + 0.13 * x
        col = (141, 57, 77) if j % 2 else (193, 159, 134)
        polygon(col, (x, y), (x + 18, y + 2.34), (x + 45, y + 26.34), (x + 27, y + 24))
        oval(tint(col, -41), x + 36, y + 28, 9.1, 7.5)
        polygon(tint(col, -41), (x + 27, y + 24), (x + 45, y + 26.34), (x + 45, y + 30), (x + 27, y + 29))
    stroke(INK, 3.2, (873, 294), (922, 288), (922, 311))
    stroke(INK, 2, (882, 294), (882, 308))
    for r, col in [(18, INK), (16, BRASS), (14, (29, 47, 70))]:
        oval(col, 882, 321, r, r)
    polygon(BRASS, (882, 309), (884, 319), (893, 321), (884, 323), (882, 333), (880, 323), (872, 321), (880, 319))
    for x, y, length, size in [
        (8, 151, 196, 1),
        (1140, 130, 173, 1.15),
        (920, 203, 70, 0.44),
        (268, 180, 95, 0.63),
    ]:
        for i in range(15):
            u = x + rr.uniform(-68, 68) * size
            start = y + 0.5 * abs(u - VP) * (-1) + 0.5 * abs(x - VP)
            for k in range(rr.randrange(4, int(length / 4.0))):
                a, b = u + 6 * sin(k * 0.48 + i), start + k * 2.7
                col = rr.choice([(15, 41, 58), (30, 59, 70), (33, 72, 70), (63, 91, 80)])
                polygon(
                    col,
                    (a, b),
                    (a - 6 * size, b - 2 * size),
                    (a - 11 * size, b + 8 * size),
                    (a - 3 * size, b + 6 * size),
                )
                if rr.random() < 0.24:
                    oval(rr.choice([(143, 49, 74), (180, 65, 94), (217, 122, 114)]), a, b, 3 * size, 2.5 * size)
    # Small cast-iron posts and a low chain along the waterside.
    for u in (-78, 42):
        stroke(
            INK, 3, *((u + i, 350 + 0.476 * (VP - u - i) + 20 * sin(i * pi / 120) - 39) for i in range(0, 121, 3))
        )
    for u in (42, 162):
        y = 350 + 0.476 * (VP - u)
        box(INK, u - 7, y - 44, 14, 44)
        box(INK, u - 10, y - 6, 20, 6)
        oval(INK, u, y - 45, 10, 9)
        stroke(BRASS, 1.6, (u + 5, y - 40), (u + 5, y - 9))
        stroke(BRASS, 1.4, (u - 6, y - 44), (u + 9, y - 44))
        oval(BLUE, u - 3, y - 50, 3, 1)


def relief(rgb):
    # Pigment, plaster and stone variation. Keep the sky smooth and leave
    # already-bright panes and very dark outlines largely alone.
    y, x = np.ogrid[:H, :W]
    rr = np.random.default_rng(SEED + 1)
    warm = np.zeros((H, W))
    for u, v, s in lamps:
        if s > 0.4:
            warm += np.exp(-(((x - u) / (190 * s)) ** 2) - ((y - v) / (176 * s)) ** 2)
    mask = np.clip((abs(x - VP) - 183) * 0.013 + (y - 230) * 0.011, 0, 1)
    mask *= np.clip(np.minimum(196 - rgb[:, :, 1], rgb[:, :, 1] - 9) / 48, 0, 1)
    variation = rr.normal(size=(H, W)) * 2.2
    for step, amplitude in [(3, 2.7), (15, 4), (37, 5)]:
        # Linear interpolation of a sparse lattice of height samples.
        grid = rr.normal(size=(2 + H // step, 2 + W // step))
        i, j = y // step, x // step
        a, b = y / step - i, x / step - j
        row0 = (1 - b) * grid[i, j] + b * grid[i, j + 1]
        row1 = (1 - b) * grid[i + 1, j] + b * grid[i + 1, j + 1]
        variation += amplitude * ((1 - a) * row0 + a * row1)
    shade = 0.47 + 0.30 * warm + 0.14 * np.cos(2 * pi * (x - VP) / W)
    rgb += mask[:, :, None] * (variation[:, :, None] + rgb * (shade[:, :, None] - 1))
    # Matte stone takes ambient skylight, with a warmer penumbra at each lamp.
    rgb += mask[:, :, None] * ((9, 14, 25) + warm[:, :, None] * (19, 9, -1))


def lamplight(rgb):
    # Two distinct scales: local exitance at each fixture and reflected
    # tungsten light on the paving, leaving dark joints and the iron intact.
    y, x = np.ogrid[:H, :W]
    for u, v, s in lamps:
        reach = int(s * 321)
        x0, x1 = max(0, int(u) - reach), min(W, int(u) + reach)
        y0, y1 = max(0, int(v) - reach), min(H, int(v) + reach)
        delta = ((x[:, x0:x1] - u) ** 2 + (y[y0:y1] - v) ** 2) / s**2
        lamp = 0.46 * np.exp(-delta / 2410) + 0.37 * np.exp(-delta / 12500)
        rgb[y0:y1, x0:x1] += lamp[:, :, None] * (173, 76, 19)
        ground = np.exp(-(((x[:, x0:x1] - u) / (116 * s)) ** 2) - ((y - v - 203 * s) / (24 * s)) ** 2)
        rgb[:, x0:x1] += ground[:, :, None] * (141, 80, 19)


def water(rgb):
    # A perspective reflection field. Anisotropic noise and travelling
    # sine waves vary the normal; long crests carry specular highlights.
    wave = np.random.default_rng(SEED)
    y, x = np.ogrid[369:H, :W]
    coast = np.maximum(369, np.where(x < VP, 350 + 0.56 * (VP - x), 350 + 0.30 * (x - VP)))
    t = (y - 366) / 282
    p = 41 * np.log(t + 0.12)
    wind = wave.normal(size=(H - 369, 1))
    u = np.sin(p + x * 0.052 + wind * 0.4) + 0.44 * np.sin(x * 0.15 - p * 2)
    v = np.cos(p * 1.7 + x * 0.026) + 0.6 * np.cos(x * 0.113 + p * 3.4 + wind)
    ripple = 0.61 * u + 0.42 * v + 0.44 * wind + 0.075 * np.sin(x * 0.37 + p)
    sx = (x + (1 + 6 * t) * v).clip(0, W - 1).astype(int)
    sy = (coast * 2 - y - (3 + t * 32) * ripple).clip(0, np.minimum(coast, H) - 1).astype(int)
    # Blend adjacent rays to soften distant reflected edges.
    r = (rgb[sy, sx] + rgb[np.maximum(sy - 4, 0), sx] + rgb[np.maximum(sy - 8, 0), sx]) / 3
    r *= (0.70 - 0.28 * t[:, :, None]) * (0.70, 0.83, 1.0)
    r += (1.1 + 0.21 * u + 0.3 * v)[:, :, None] * (0, 19, 30)
    r += np.maximum(0, ripple - 1.1)[:, :, None] * (18, 45, 55)
    for cx, width, value in [
        (696, 32, (134, 154, 148)),
        (462, 10, (168, 94, 37)),
        *((u, 28 * s, (234, 133, 46)) for u, _, s in lamps if s > 0.15),
    ]:
        dx = (x - cx) / (width + 51 * t)
        bright = np.exp(-3.3 * dx**2) * np.clip(0.85 * u + 0.67 * v - 0.21 * wind - 0.53, 0, 1)
        r += bright[:, :, None] * value
    rgb[369:] = np.where((y >= coast)[:, :, None], r, rgb[369:])


def boat():
    # A moored skiff. Silver prow, lacquered gunwales and padded bench.
    for x, y, w in [(967, 491, 8), (1080, 545, 14)]:
        for k in range(24):
            shade = (46, 34, 52) if (k // 5) % 2 else (139, 86, 85)
            oval((*shade, 215 - k * 8), x + 3 * sin(k), y + k * 2, w * (1.1 + 0.4 * sin(k * 2)), 1.6)
        box((31, 26, 48), x - w, y - 12 * w, 2 * w, 12 * w)
        for k in range(5):
            z = y - (k * 2.15 + 0.12) * w
            polygon((131, 57, 65), (x - w, z - 1.11 * w), (x + w, z - 2.11 * w), (x + w, z - w), (x - w, z))
            polygon(
                (183, 166, 152),
                (x - w, z - 2.15 * w),
                (x + w, z - 3.15 * w),
                (x + w, z - 2.11 * w),
                (x - w, z - 1.11 * w),
            )
        oval(BRASS, x, y - 12 * w, w, 0.46 * w)
        stroke((97, 63, 68), w * 0.3, (x + w * 0.8, y - 11.65 * w), (x + w * 0.8, y - 0.12 * w))
        for k in range(5):
            z = y - (k * 2.15 + 0.12) * w
            stroke((146, 117, 114), w * 0.3, (x + w * 0.8, z - 3 * w), (x + w * 0.8, z - 2 * w))
        stroke(PEARL, 1, (x - w * 0.68, y - 11 * w), (x - w * 0.68, y - 2 * w))
    for k in range(40):
        oval(
            (7, 24 + k // 4, 39 + k // 5, 245 - 5 * k),
            866 + rng.uniform(-18, 18),
            517 + k * 2,
            149 - 1.6 * k + rng.uniform(-21, 21),
            rng.uniform(0.7, 4),
        )
    for offset in (0, 2):
        stroke((141, 103, 70), 1.3, *((1004 + i, 445 + offset + 17 * sin(i * pi / 76)) for i in range(77)))
    hull = [
        (683, 440),
        (696, 465),
        (718, 482),
        (760, 488),
        (840, 492),
        (904, 490),
        (968, 476),
        (996, 460),
        (1011, 434),
    ]
    polygon((19, 24, 43), *hull, (999, 482), (969, 510), (762, 521), (701, 489))
    stroke((172, 124, 81), 3, *hull)
    for x, y in [(869, 465), (827, 472)]:
        polygon(INK, (x - 23, y + 1), (x + 12, y - 3), (x + 5, y + 43), (x - 37, y + 48))
        stroke((151, 59, 69), 11, (x - 18, y + 13), (x + 5, y + 11))
        for j in [0, 1]:
            oval(BRASS, x - 22 + 34 * j, y, 3, 3)
    front = [
        (683, 440),
        (698, 475),
        (722, 500),
        (770, 512),
        (849, 515),
        (926, 505),
        (973, 482),
        (996, 461),
        (1011, 434),
    ]
    polygon(
        (10, 18, 35),
        *front,
        (1004, 474),
        (985, 499),
        (956, 522),
        (900, 537),
        (817, 546),
        (770, 545),
        (739, 534),
        (709, 510),
    )
    stroke(BRASS, 3, *front)
    stroke((117, 136, 161), 1.5, *((x, y + 6) for x, y in front))
    polygon(
        BLUE,
        (682, 453),
        (671, 441),
        (663, 435),
        (668, 428),
        (680, 426),
        (686, 429),
        (681, 431),
        (691, 463),
        (709, 501),
        (700, 497),
    )
    stroke((227, 233, 227), 1.4, (664, 435), (668, 428), (680, 426))
    for i in range(4):
        stroke((177, 201, 216), 2.5, (677 + 3 * i, 453 + 6 * i), (688 + 3 * i, 451 + 6 * i))
    stroke((139, 94, 70), 4, (936, 459), (788, 547), (750, 563))
    stroke((183, 125, 70), 8, (788, 547), (747, 565))
    stroke((245, 204, 148), 1.5, (936, 457), (753, 559))


def render():
    global rng, draw, lamps
    rng = Random(SEED)
    lamps = []
    canvas = sky()
    draw = ImageDraw.Draw(canvas)
    skyline()
    for args in [
        (388, 438, 225, (93, 85, 109), 3, 3),
        (309, 388, 183, (98, 79, 91), 3, 3),
        (184, 309, 106, (80, 82, 105), 3, 3),
        (-12, 184, 2, (79, 62, 79), 2, 3, True),
        (740, 798, 223, (93, 98, 117), 3, 3),
        (798, 866, 170, (124, 87, 96), 2, 3),
        (866, 984, 113, (137, 116, 117), 3, 3),
        (984, W + 11, 48, (97, 80, 94), 2, 3, True),
    ]:
        house(*args)
    inset()
    bridge()
    quay(-1)
    quay(1)
    dress()
    rgb = np.asarray(canvas.resize((W, H), Image.Resampling.LANCZOS)).astype(float)
    relief(rgb)
    lamplight(rgb)
    water(rgb)
    front = Image.new("RGBA", canvas.size)
    draw = ImageDraw.Draw(front)
    boat()
    fg = np.asarray(front.resize((W, H), Image.Resampling.LANCZOS))
    opacity = fg[:, :, 3:4] / 255.0
    rgb = opacity * fg[:, :, :3] + (1 - opacity) * rgb
    return Image.fromarray(rgb.clip(0, 255).astype("uint8"))


def main():
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument("paths", nargs="+", type=Path, help="PNG destinations")
    cli.add_argument("--check", action="store_true", help="Require byte-identical PNGs without writing")
    args = cli.parse_args()
    with io.BytesIO() as data:
        render().save(data, format="PNG", compress_level=7)
        png = data.getvalue()
    for path in args.paths:
        if path.suffix.lower() != ".png":
            cli.error(f"Expected a .png path, got {path}")
        if args.check:
            if path.read_bytes() != png:
                cli.error(f"Reference differs from this render at {path}")
        else:
            path.write_bytes(png)
        print(hashlib.sha256(png).hexdigest(), path)


if __name__ == "__main__":
    main()
