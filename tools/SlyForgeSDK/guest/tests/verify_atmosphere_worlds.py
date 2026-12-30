"""Verify the shared level identity table against two privately extracted discs.

Run with Python 3.10+ and the Europe and USA extraction_manifest.json paths.
This reads only the two manifests and the editor's public digest. It does not
write data, read world files or require a compiler or game installation in CI.
"""
import argparse
import hashlib
import json
from pathlib import Path
import re


def records(path, region, executable):
    data = json.loads(path.read_bytes())
    if (data.get("game"), data.get("format"), data.get("region"), data.get("executable")) != (
            "sly3", "sly3-files", region, executable):
        raise ValueError(f"Expected {region} Sly 3 extraction metadata for {executable}")
    rows = data["worlds"]
    if (len(rows) != 40 or any(type(row.get("record")) is not int for row in rows) or
            sorted(row["record"] for row in rows) != list(range(40))):
        raise ValueError(f"Missing, duplicate or invalid {region} world record")
    table = {row["record"]: row["code"] for row in rows}
    if (table[0], table[1]) != ("dvd_menu", "sampler_menu"):
        raise ValueError(f"Unexpected {region} menu records")
    if len(set(table.values())) != 40 or any(not re.fullmatch(r"[a-z0-9_]{1,64}", code)
                                             for code in table.values()):
        raise ValueError(f"Ambiguous {region} world code")
    return "".join(f"{i}:{table[i]}\n" for i in range(2, 40)).encode("ascii")


def verify(europe, usa):
    source = Path(__file__).resolve().parents[2] / "native/SlySdk.Native/NativeWorldAtmosphere.cs"
    expected, = re.findall(r'const string SharedWorldDigest = "([0-9A-F]{64})";', source.read_text(encoding="utf-8"))
    first = records(europe, "Europe", "SCES_534.09")
    second = records(usa, "USA", "SCUS_974.64")
    if first != second or hashlib.sha256(first).hexdigest().upper() != expected:
        raise ValueError("Edition or editor mapping differs. Keep the environment region-specific.")
    return expected


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("europe", type=Path)
    parser.add_argument("usa", type=Path)
    args = parser.parse_args()
    print("PASS 38 matching non-menu record/code pairs", verify(args.europe, args.usa))
