#!/usr/bin/env python3
"""Makes the trophy sets of Sly 1, 2 and 3 (assets/trophies, docs/TROPHIES.md) from The Sly Collection's trophy folders.

  make-trophy-assets.py TROPHIES [--own TEXTS] [--fonts NOTO_DIR NOTO_CJK_DIR]

TROPHIES holds the unpacked sets NPWR01435_00 (Sly 1), NPWR01433_00 (Sly 2) and NPWR01490_00 (Sly 3): TROP.SFM,
TROP_nn.SFM (a language each) and TROPnnn.PNG. Written per game:

  assets/trophies/slyN.json   the names and texts by language; "own": the languages that the original sets do not have
                              and that are ours (native speakers are welcome to correct them)
  assets/trophies/slyN.png    the 36 pictures, 128 x 128 each, six in a row, by number

--own TEXTS: a folder with own1.txt .. own3.txt, a line per trophy "id|name pl|text pl|name ru|text ru". Without it
the own languages already in assets/trophies/slyN.json are kept.
--fonts: also assets/trophies/names-latin.ttf and names-cjk.otf, the letters that the names, the texts and our own words
(ape-common/trophies/trophy_words.h, trophy_text.cpp) need, out of NotoSans-Bold.ttf and NotoSansCJK-Bold.ttc (SIL Open
Font License 1.1).
Needs Pillow, and fontTools for --fonts.
"""
import argparse
import json
import re
import xml.etree.ElementTree as ET
from pathlib import Path

from PIL import Image

ROOT = Path(__file__).resolve().parent.parent
OUT = ROOT / "assets" / "trophies"
SETS = {1: "NPWR01435_00", 2: "NPWR01433_00", 3: "NPWR01490_00"}
LANGUAGES = {"00": "ja", "02": "fr", "03": "es", "04": "de", "05": "it", "06": "nl", "07": "pt", "09": "ko",
             "12": "fi", "13": "sv", "14": "da", "15": "nb"}
OWN = ("pl", "ru")
GRADES = {"P": "platinum", "G": "gold", "S": "silver", "B": "bronze"}
CELL, ROW, COUNT = 128, 6, 36


def read(path):
    text = re.sub(r"<!--Sce-Np-Trophy-Signature.*?-->", "", path.read_text(encoding="utf-8"), flags=re.S)
    out = {}
    for t in ET.fromstring(text.strip()).findall("trophy"):
        out[int(t.get("id"))] = (GRADES[t.get("ttype")], t.get("hidden") == "yes",
                                 (t.findtext("name") or "").strip(), (t.findtext("detail") or "").strip())
    assert sorted(out) == list(range(COUNT)), path
    return out


def own_texts(folder, number):
    if folder:
        out = {}
        for line in (Path(folder) / f"own{number}.txt").read_text(encoding="utf-8").splitlines():
            part = line.split("|")
            assert len(part) == 1 + 2 * len(OWN), line
            out[int(part[0])] = {code: (part[1 + 2 * i], part[2 + 2 * i]) for i, code in enumerate(OWN)}
        assert len(out) == COUNT
        return out
    old = json.loads((OUT / f"sly{number}.json").read_text(encoding="utf-8"))
    return {t["id"]: {code: (t["name"][code], t["detail"][code]) for code in OWN} for t in old["trophies"]}


def make_set(source, number, own):
    folder = source / SETS[number]
    english = read(folder / "TROP.SFM")
    other = {code: read(folder / f"TROP_{nn}.SFM") for nn, code in LANGUAGES.items()}
    trophies = []
    sheet = Image.new("RGBA", (CELL * ROW, CELL * (COUNT // ROW)))
    for i in range(COUNT):
        grade, hidden, name, detail = english[i]
        names, details = {"en": name}, {"en": detail}
        for code, texts in other.items():
            names[code], details[code] = texts[i][2], texts[i][3]
        for code in OWN:
            names[code], details[code] = own[i][code]
        assert all(names.values()) and all(details.values()), i
        trophies.append({"id": i, "grade": grade, "hidden": hidden, "pid": -1 if grade == "platinum" else 0,
                         "name": dict(sorted(names.items())), "detail": dict(sorted(details.items()))})
        with Image.open(folder / f"TROP{i:03}.PNG") as picture:
            cell = picture.convert("RGBa").resize((CELL, CELL), Image.LANCZOS).convert("RGBA")
        sheet.paste(cell, (i % ROW * CELL, i // ROW * CELL))
    data = {"npcommid": SETS[number], "own": list(OWN), "title": {"default": f"Sly {number}"}, "trophies": trophies}
    OUT.mkdir(parents=True, exist_ok=True)
    (OUT / f"sly{number}.json").write_text(json.dumps(data, ensure_ascii=False, indent=1) + "\n", encoding="utf-8")
    target = OUT / f"sly{number}.png"
    sheet.save(target, optimize=True)
    print(target.relative_to(ROOT), target.stat().st_size // 1024, "KiB")


def make_fonts(noto, cjk):
    from fontTools import subset
    from fontTools.ttLib import TTCollection, TTFont
    chars = set(range(0x20, 0x7F))
    for number in SETS:
        data = json.loads((OUT / f"sly{number}.json").read_text(encoding="utf-8"))
        for texts in [data["title"], *(t[k] for t in data["trophies"] for k in ("name", "detail"))]:
            for text in texts.values():
                chars.update(ord(c) for c in text if ord(c) > 0x1F)
    for source in ("trophy_words.h", "trophy_text.cpp"):
        words = (ROOT / "ape-common" / "trophies" / source).read_text(encoding="utf-8")
        chars.update(ord(c) for c in words if ord(c) > 0x7E)
    latin = TTFont(Path(noto) / "NotoSans-Bold.ttf")
    have = set(latin.getBestCmap())
    faces = TTCollection(Path(cjk) / "NotoSansCJK-Bold.ttc")
    face = next(f for f in faces.fonts if f["name"].getDebugName(1).startswith("Noto Sans CJK JP"))
    rest = {c for c in chars if c not in have}
    missing = rest - set(face.getBestCmap())
    assert not missing, [hex(c) for c in missing]
    for font, unicodes, name in ((latin, chars & have, "names-latin.ttf"), (face, rest, "names-cjk.otf")):
        options = subset.Options()
        options.hinting = False
        options.layout_features = []
        options.notdef_outline = True
        sub = subset.Subsetter(options)
        sub.populate(unicodes=sorted(unicodes))
        sub.subset(font)
        font.save(OUT / name)
        print(name, len(unicodes), "letters", (OUT / name).stat().st_size // 1024, "KiB")


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("trophies", type=Path)
    parser.add_argument("--own")
    parser.add_argument("--fonts", nargs=2)
    args = parser.parse_args()
    for number in SETS:
        make_set(args.trophies, number, own_texts(args.own, number))
    if args.fonts:
        make_fonts(*args.fonts)


if __name__ == "__main__":
    main()
