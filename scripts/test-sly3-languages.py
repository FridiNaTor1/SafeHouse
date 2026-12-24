#!/usr/bin/env python3
"""Sly 3: a disc's languages on another region's disc (Sly3-Release/langstore.h), checked text by text and line by line.

  test-sly3-languages.py SLY3_RELEASE [--language French] [--reverse]

Needs the user's own game data, so it is skipped (exit code 77) where there is none:
  SLY3_TEST_USA     a USA installation folder or disc image
  SLY3_TEST_OTHER   the same for Europe (or Korea, with --language Korean): one of its languages is imported from it
                    into a temporary folder (about 450 MB while the test runs)

Checks, with the other disc's language chosen on the USA data (and, --reverse, the USA disc's English on the other):
- the import writes the text and its USA numbers, the fonts, the voice lines and the cutscenes' sound;
- --list-languages offers the language with its text shown;
- every world's strings and lines have the content, speaker and length they have on their own disc, and the lines
  play the folder's files;
- a second import changes nothing.
Everything runs in private HOME / XDG folders.
"""
import argparse
import importlib.util
import json
import os
import subprocess
import sys
import tempfile
from pathlib import Path

SKIP = 77
spec = importlib.util.spec_from_file_location("text_ids", Path(__file__).resolve().parent.parent / "tools/sly3-lang/text-ids.py")
text_ids = importlib.util.module_from_spec(spec)
spec.loader.exec_module(text_ids)


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("game"), parser.add_argument("--language", default="French"), parser.add_argument("--reverse", action="store_true")
    o = parser.parse_args()
    exe = str(Path(o.game).resolve())
    usa, other = os.environ.get("SLY3_TEST_USA"), os.environ.get("SLY3_TEST_OTHER")
    if not usa or not other or not Path(usa).exists() or not Path(other).exists():
        print("skipped: set SLY3_TEST_USA and SLY3_TEST_OTHER (the user's own game data)")
        return SKIP
    source, target, language = (usa, other, "English") if o.reverse else (other, usa, o.language)
    with tempfile.TemporaryDirectory(prefix="sly3-languages-") as tmp:
        tmp = Path(tmp)
        env = dict(os.environ, HOME=str(tmp / "home"), SDL_AUDIODRIVER="dummy")
        for name in ("CONFIG", "DATA", "CACHE", "STATE"):
            env[f"XDG_{name}_HOME"] = str(tmp / "home" / name.lower())
        for name in ("SLY2_LANGUAGE", "SLY2_LANGUAGES"):
            env.pop(name, None)

        def run(data, args, chosen=None):
            command = [exe, "--data-dir" if Path(data).is_dir() else "--disc", data, "--user-dir", str(tmp / "user"), "--no-mod-packages"] + args
            r = subprocess.run(command, capture_output=True, text=True, encoding="utf-8", errors="replace", stdin=subprocess.DEVNULL,
                               env=dict(env, **({"SLY2_LANGUAGE": chosen} if chosen else {})), timeout=1800)
            if r.returncode:
                sys.stdout.write(r.stdout[-3000:] + r.stderr[-3000:])
                raise SystemExit(f"FAIL: {' '.join(args)}: exit code {r.returncode}")
            return r.stdout

        store = tmp / "languages"
        importing = ["--languages-dir", str(store), "--import-languages", str(store), "--only-language", language]
        run(source, importing)
        folder = store / language
        text = json.loads((folder / "Text.json").read_text(encoding="utf-8"))
        if text.get("ids") != "USA" or (folder / "Font.bin").read_bytes()[:8] != b"S3FONT1\0":
            raise SystemExit("FAIL: the import's Text.json has no USA numbers or Font.bin is not a font")
        files = {p: (p.stat().st_size, p.stat().st_mtime_ns) for p in folder.rglob("*") if p.parent.name != language and p.name != "lengths.json"}
        out = run(source, importing)
        if " 0 files written" not in out or any((p.stat().st_size, p.stat().st_mtime_ns) != s for p, s in files.items()):
            raise SystemExit(f"FAIL: the second import wrote again: {out[-300:]}")

        rows = {j["key"]: j for j in map(json.loads, (l for l in run(target, ["--languages-dir", str(store), "--list-languages"]).splitlines() if l[:1] == "{"))}
        # (a disc with English of its own keeps it: the other disc's wording is a language of its own there)
        chosen = "English (USA)" if o.reverse and rows.get("English", {}).get("disc") else language
        if chosen not in rows or rows[chosen]["disc"] or rows[chosen].get("text_shown") is False:
            raise SystemExit(f"FAIL: {chosen} is not offered with its text: {rows}")
        dumps = tmp / "own.jsonl", tmp / "shared.jsonl"
        run(source, ["--languages-dir", str(tmp / "none"), "--dump-world-ids", str(dumps[0])], language.lower())
        run(target, ["--languages-dir", str(store), "--dump-world-ids", str(dumps[1])], chosen)
        if text_ids.main(["compare", str(dumps[0]), str(dumps[1])] + (["--text-only"] if o.reverse else [])):
            raise SystemExit("FAIL: the texts or lines are not the source disc's")
        if not o.reverse:
            # (the lines without words are one file for every language: another disc plays its own)
            lines = {l[1]: l for row in map(json.loads, open(dumps[1], encoding="utf-8")) for l in row["lines"]}
            own = [i for i, l in lines.items() if str(folder) not in l[4]]
            if len(own) > 130:
                raise SystemExit(f"FAIL: {len(own)} of {len(lines)} lines are not the folder's: {own[:20]}")
        print(f"{chosen} from {source} on {target}: PASS")
    return 0


if __name__ == "__main__":
    sys.exit(main())
