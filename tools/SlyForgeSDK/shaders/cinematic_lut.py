"""Original 9³ SDR grade for the optional Cinematic look.

Print a portable .cube table or its compact v2 representation. No images,
installed packs or dependencies are needed. Red moves fastest on all hosts.
"""
import argparse
import json
from pathlib import Path


def clamp(x):
    return min(1., max(0., x))


def smooth(lo, hi, x):
    t = clamp((x-lo)/(hi-lo))
    return t*t*(3.-2.*t)


def grade(r, g, b):
    # Input and output use sRGB code values, after the display curve, before
    # dithering. Put a gentle toe under the dark stone and open upper midtones.
    y = .2126*r + .7152*g + .0722*b
    toe = .018*smooth(0., .14, y)*(1.-smooth(.14, .42, y))
    t = clamp(y + toe + .115*smooth(.16, .78, y)*(1.-smooth(.78, 1., y)))
    # Separate warm reflected light on near-neutral plaster from painted
    # saturated surfaces. Retain the colder deep blue of the water.
    spread = max(r,g,b)-min(r,g,b)
    neutral = 1.-smooth(.055, .39, spread)
    blue = smooth(.05, .32, b-max(r,g))
    copper = (.033+.039*neutral)*(1.-.73*blue)
    copper *= smooth(.0, .15, y)*(1.-smooth(.33, .85, y))
    # High cloud values are almost neutral. Roll the chroma into gamut by
    # scaling its vector toward the grey axis rather than clipping channels.
    saturation = (.69+.23*(1.-neutral))*(1.-.43*smooth(.63, .93, y))
    offsets = [(v-y)*saturation + copper*w for v,w in zip((r,g,b),(.98,-.145,-.93))]
    limit = min(1., (1.-t)/max(1e-10,max(offsets)), t/max(1e-10,-min(offsets)))
    return tuple(int(255.*clamp(t+c*limit)+.5) for c in offsets)


def samples():
    for b in range(9):
        for g in range(9):
            for r in range(9):
                yield grade(r/8.,g/8.,b/8.)


def encoded():
    return bytes(x for triple in samples() for x in triple).hex()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    action = parser.add_mutually_exclusive_group()
    action.add_argument("--cube", type=Path, help="Save a new table for the grade inspector.")
    action.add_argument("--check", action="store_true", help="Compare to cinematic.json.")
    args = parser.parse_args()
    if args.cube:
        with args.cube.open("x", encoding="ascii", newline="\n") as out:
            print('TITLE "Quay light"\nLUT_3D_SIZE 9',file=out)
            for triple in samples():
                print(*(f"{v/255.:.9f}" for v in triple),file=out)
    elif args.check:
        spec = json.loads(Path(__file__).with_name("cinematic.json").read_bytes())
        if spec["pipeline"].get("lut") != encoded():
            raise SystemExit("Cinematic colour table differs from the original recipe")
        print("Verified 729 RGB entries")
    else:
        print(encoded())


if __name__ == "__main__":
    main()
