"""Exercise the Sly 3 debug menu in fresh, isolated PAL and USA profiles.

Pass the executable and the two *extracted* installation roots. --out keeps
the logs and screenshots. No installation, active profile or mod is changed.
"""
import argparse
import json
import os
from pathlib import Path
import re
import subprocess
import tempfile


# Text.json stores raw disc language IDs under these keys. Verified against
# --dump-text on SCES-53409. SCUS-97464 has English in its first column.
PAL = {
    "English": "French", "French": "Italian", "Italian": "German",
    "German": "Spanish", "Spanish": "Dutch", "Dutch": "Danish",
    "Portuguese": "Portuguese", "Danish": "Finnish", "Finnish": "Japanese",
    "Norwegian": "Norwegian", "Swedish": "Swedish",
}
KEYS = {"M": ("R1", "SELECT"), "D": ("DOWN",), "U": ("UP",),
        "R": ("RIGHT",), "L": ("LEFT",), "X": ("CROSS",), "O": ("CIRCLE",)}


def require(condition, detail):
    if not condition:
        raise RuntimeError(detail)


def play(args, tag, region, language, world, steps, frames, f9="", shots=""):
    dest = args.out / tag
    dest.mkdir()
    env = {k: v for k, v in os.environ.items() if not k.startswith(("SLY", "SAFEHOUSE_"))}
    for path in ("TEMP", "TMP", "APPDATA", "LOCALAPPDATA", "HOME", "USERPROFILE"):
        env[path] = str(dest)
    env.update(SLY3_TASKPRINT="1", SLY3_JOBENDPRINT="1", SLY2N_DEBUGMENUPRINT="1",
               SLY2N_PCOPT="debugkeys=1", SLY2N_TRANSLOG="1", SLY2N_EXITPRINT="1",
               SLY2_LANGUAGE=language.lower(), SLY2N_RANDSEED="100", SLY2N_AUTOLOAD="0",
               SLY2N_FASTDIALOG="1", SLY2N_AUTOSAVEDIR=str(dest / "saves"),
               SAFEHOUSE_CRASH_DIR=str(dest / "crash"), SDL_AUDIODRIVER="dummy")
    if f9:
        env["SLY2N_COMPLETEJOBAT"] = f9
    if args.screens and shots:
        env["SLY2N_SHOTAT"] = shots
    press = ",".join(f"{key}@{180 + 2*i}" for i, c in enumerate(steps) for key in KEYS[c])
    command = [args.exe, "--headless", "--fixed-dt", "--renderer", args.renderer,
               "--world", world, "--frames", str(frames), "--size", args.size,
               "--no-mod-packages", "--mods", dest / "Mods", "--user-dir", dest / "profile",
               "--data-dir", getattr(args, region)]
    if press:
        command.extend(["--press", press])
    log = dest / "run.txt"
    with log.open("wb") as stream:
        result = subprocess.run(command, cwd=dest, env=env, stdout=stream, stderr=subprocess.STDOUT, timeout=360)
    text = log.read_text(encoding="utf-8", errors="replace")
    require(result.returncode == 0 and f"{frames} frames:" in text, f"{tag} did not finish, see {log}")
    # InitLanguage only prints a language when more than one is installed.
    # USA has one on disc. Its labels are compared with the English table.
    if region == "pal" or re.search("^language: ", text, re.M):
        require(f"language: {language.lower()} " in text, f"Unexpected language in {log}")
    return text


def labels(args):
    # Back restores the Jobs row. Page down to Close and go up twice to Cheat Codes.
    # This route works with and without the optional shader browser.
    steps = "MDDDDDXDDX" + "XOD" * 6 + "OORUUXRROO"
    for region, languages in (("pal", PAL), ("usa", {"English": "English"})):
        if args.region not in ("both", region):
            continue
        root = getattr(args, region)
        source = root / "Worlds" / "dvd_menu" / "World" / "Text.json"
        table = json.loads(source.read_text(encoding="utf-8"))["strings"]
        for language, key in languages.items():
            tag = f"labels-{region}-{language}"
            text = play(args, tag, region, language, "35:4326", steps, 295,
                        shots="181,201,207,213,219,225,231,247,249,251")
            rows = {r["id"]: r[key] for r in table}
            first = 4690 if region == "pal" else 4693
            # No named MISSION points to PAL 4708 or USA 4711.
            expected = {rows[n] for n in range(first, first + 107, 2) if n != first + 18}
            require(len(expected) == 53, f"Check the name table in {source}, got {len(expected)}")
            lists = re.findall(r"^debug3: page Start a Job .+? \((\d+)\)$", text, re.M)
            require(lists == ["9", "9", "9", "9", "8", "9"], f"{tag} wrong lists {lists}")
            seen = set(re.findall(r"^debug3: row (.+?) \|", text.split("debug3: page Cheat Codes")[0], re.M))
            require(not (expected - seen), f"{tag} missing {len(expected - seen)} titles")
            cheats = text.split("debug3: page Cheat Codes", 1)
            require(len(cheats) == 2, f"{tag} failed to return from job lists")
            replay = re.findall(r"^debug3: row (.+?) \|", cheats[1].split("debug3: page", 1)[0], re.M)
            require(len(replay) == 34 and not any(re.match(r"Job \d+", x) for x in replay), f"{tag} invalid replay labels")
            require(len(set(replay[10:26])) == 16, f"{tag} duplicate briefings")
            require(set(replay[26:]).issubset(expected) and len(set(replay[26:])) == 8,
                    f"{tag} missing named checkpoint replays")
            first_episode = 161 if region == "pal" else 164
            for i, count in enumerate([3, 3, 3, 4, 3]):
                require(sum(x.startswith(rows[first_episode + i] + "  /  ") for x in replay[10:26]) == count,
                        f"{tag} wrong episode for briefing")
            print(f"{tag} OK, 53 jobs and 24 replays", flush=True)


def routes(args):
    for region, language in (("pal", "Dutch"), ("usa", "English")):
        tag = "skip-" + region
        text = play(args, tag, region, language, "3:2086", "MDDDDDXX", 790,
                    f9="196,197", shots="181,193,403,680")
        for marker in ("debug3: current 2085 active 2086", "F9 complete job: skipped job 2085",
                       "task3: state 2134 -> 2", "task3: state 2134 -> 3 (state 2)",
                       "task3: state 2134 -> 3 (state -1)"):
            require(marker in text, f"{tag} missing {marker}")
        require(text.count("job 2085: complete") == 1 and text.count("Job already ending") == 2,
                f"{tag} repeated skip was not rejected")
        print(tag, "OK", flush=True)
    text = play(args, "no-job", "usa", "English", "35:4326", "MDDDDDXXOO", 265, f9="215")
    require("Skip Current Job | No active job" in text and "F9 complete job: No active job" in text
            and not re.search(r"^job \d+: complete", text, re.M), "Free roam incorrectly completed a job")
    text = play(args, "prologue", "usa", "English", "35:1798", "", 420, f9="180,181")
    require(text.count("job 1797: complete") == 1 and "world record 0 loaded" in text,
            "Prologue did not return to the episode menu")
    text = play(args, "holland", "pal", "Dutch", "35:4326", "MDDDDDXDDXDDXX", 730, f9="450")
    for marker in ("task 2985, world 16", "task3: 2985 activated", "last task 3016, live 0",
                   "jobend3: job 2983 state 8", "transition to world 15 requested"):
        require(marker in text, f"Holland missing {marker}")
    require(text.count("job 2983: complete") == 1, "Holland completion was repeated")
    print("Free roam, prologue and cross-world skip OK", flush=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("exe", "pal", "usa", "out"):
        parser.add_argument("--" + name, type=lambda s: Path(s).resolve(), required=True)
    parser.add_argument("--renderer", choices=("opengl", "vulkan"), default="opengl")
    parser.add_argument("--size", default="800x600")
    parser.add_argument("--screens", action="store_true")
    parser.add_argument("--mode", choices=("all", "labels", "routes"), default="all")
    parser.add_argument("--region", choices=("both", "pal", "usa"), default="both",
                        help="Restrict the label checks. Routes exercise both discs.")
    args = parser.parse_args()
    args.out.mkdir(parents=True, exist_ok=True)
    args.out = Path(tempfile.mkdtemp(prefix="debug-jobs-", dir=args.out))
    print("Evidence in", args.out, flush=True)
    if args.mode != "labels":
        routes(args)
    if args.mode != "routes":
        labels(args)


if __name__ == "__main__":
    main()
