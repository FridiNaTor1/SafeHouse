"""Isolate the three real texture functions for a renderer-free native test."""
from pathlib import Path
import sys

source = (Path(__file__).resolve().parents[2] / "Sly3-Release" / "shd.cpp").read_text(encoding="utf-8")
out = '#include "shd.h"\n#include <algorithm>\n#include <cstring>\n'
for decl in ("int CclutPass(", "TEXSEL TexselFromShd(", "bool FDecodeTexture("):
    start = source.index("\n" + decl)
    out += source[start:source.index("\n}", start) + 2] + "\n"
Path(sys.argv[1]).write_text(out, encoding="utf-8")
