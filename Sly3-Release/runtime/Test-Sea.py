"""Replay a native sea trial with and without a patrol, using an extracted PAL or USA installation."""
import argparse
import hashlib
import json
import math
import os
from pathlib import Path
import re
import subprocess
import tempfile


def require(ok, reason):
    if not ok:
        raise RuntimeError(reason)


def run(args, folder, *options, status=0, shots=""):
    folder.mkdir()
    env = {k: v for k, v in os.environ.items() if not k.upper().startswith(("SLY2", "SLY3"))}
    env.update(TEMP=str(folder), TMP=str(folder), SDL_AUDIODRIVER="dummy",
               SLY3_SHIPPRINT="2", SLY3_CMTICK="30", SLY3_SHIPSPAWNPRINT="1")
    if shots:
        env["SLY2N_SHOTAT"] = shots
    command = [str(args.host), *map(str, options)]
    (folder / "command.json").write_text(json.dumps(command, indent=2), encoding="utf-8")
    log = folder / "game.log"
    with log.open("wb") as stream:
        result = subprocess.run(command, cwd=folder, env=env, timeout=180, stdout=stream,
                                stderr=subprocess.STDOUT, creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0))
    require(result.returncode == status, f"Unexpected exit {result.returncode} in {log}")
    return log.read_text(encoding="utf-8", errors="replace")


def observations(text, oid, phase):
    pattern = (rf"^ship3: {oid} t ([\d.]+) mode 2 phase {phase} sub -?\d+ pos ([-\d]+) ([-\d]+) "
               r".+ yaw ([-\d.]+) .+ rudder ([-\d.]+)")
    return [tuple(map(float, match)) for match in re.findall(pattern, text, re.M)]


def trial(args, root, traffic, actor=0):
    folder = root / (f"on-{actor}" if actor else traffic)
    selection = ("--sea-ai-actor", actor) if actor else ()
    profile = folder / "Profile"
    frames = 450 if traffic == "off" else 300
    controls = "L2@90+80,R2@200+70,CROSS@280+2,CROSS@315+2" if traffic == "off" else "CIRCLE@42+2,L2@90+80,R2@200+70"
    shots = "160,300,420" if traffic == "off" else "30,90,160"
    text = run(args, folder, "--data-dir", args.data, "--user-dir", profile,
               "--mods", profile / "Mods", "--no-mod-packages", "--headless", "--fixed-dt",
               "--renderer", "opengl", "--size", "1280x720", "--frames", frames,
               "--mod-sea-test", "--sea-actor", 44092, "--sea-ai", traffic, *selection, "--press", controls,
               "--screenshot", "final.png", shots=shots)
    require(f"{frames} frames: update" in text and "flow: world 32 p_at_sea loaded" in text,
            f"Missing complete native replay in {folder}")
    require(f"mod sea: p_at_sea ship=44092 owner=24 mode=2 ai={traffic}" in text, "Wrong sea actor or mode")
    require("save:" not in text and not list(profile.rglob("save[0-9]*")), "Trial accessed a save slot")
    require(all(list(folder.glob(f"frame_{int(n):06d}_*.png")) for n in shots.split(",")), "Missing captures")
    focus = re.findall(r"^cmtick f \d+ t [\d.]+ cm .+ po (\d+) pos ", text, re.M)
    require(len(focus) >= frames // 30 and set(focus) == {"44092"} and "44092 mode 2 -> 4" not in text,
            "The player must stay at the helm, including when a patrol comes close")
    player = observations(text, 44092, 0)
    require(len(player) >= 2 and math.dist(player[0][1:3], player[1][1:3]) > 500, "Ship did not sail")
    require(any(row[4] > .2 for row in player) and any(row[4] < -.2 for row in player), "Both rudder signs required")
    require(len({row[3] for row in player}) >= 3, "Steering did not change heading")
    if traffic == "off":
        require("mod sea: ai ship=" not in text and " phase 2 sub " not in text, "Traffic leaked into solo trial")
        chart = re.search(r"ship3: 44092 map (\d+) .+ \(visible 1\)", text)
        require(chart and "44092 mode 2 -> 3" in text[:chart.start()] and "44092 mode 3 -> 2" in text[chart.end():],
                "Chart must open and close on separate presses")
        view = re.findall(r"^cmtick f \d+ t ([\d.]+) cm .+ po 44092 pos ([-\d.]+) ([-\d.]+)", text[chart.end():], re.M)
        require(len(view) > 2 and math.dist(tuple(map(float, view[0][1:])), tuple(map(float, view[-1][1:]))) > 500,
                "Sailing did not resume after closing the chart")
        return {"chart": int(chart[1]), "samples": player}
    ai = re.search(r"mod sea: ai ship=(\d+) path=(\d+) phase=2 mode=2", text)
    require(ai and ai[1] != "44092" and ai[2] != "0", "Missing patrol")
    require(not actor or int(ai[1]) == actor, "The patrol substituted a different ship")
    patrol = observations(text, int(ai[1]), 2)
    require(len(patrol) >= 2 and math.dist(patrol[0][1:3], patrol[1][1:3]) > 100, "Patrol did not move")
    return {"ship": int(ai[1]), "path": int(ai[2]), "samples": patrol, "player": player}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("host", "data", "out"):
        parser.add_argument("--" + name, type=lambda s: Path(s).resolve(), required=True)
    args = parser.parse_args()
    args.out.mkdir(parents=True, exist_ok=True)
    root = Path(tempfile.mkdtemp(prefix="sea-", dir=args.out))
    print(root, flush=True)
    require(run(args, root / "probe", "--mod-sea-test-support").strip() == "slyforge-mod-sea-test/1",
            "The host lacks the native sea trial")
    for idx, bad in enumerate((("--mod-sea-test",), ("--sea-actor", "44092"), ("--sea-ai", "on"),
                               ("--mod-sea-test", "--sea-actor", "44092x"),
                               ("--mod-sea-test", "--sea-ai", "maybe"),
                               ("--mod-sea-test", "--sea-ai-actor", "44989"),
                               ("--mod-sea-test", "--sea-ai", "off", "--sea-ai-actor", "44989"),
                               ("--mod-sea-test", "--sea-ai", "on", "--sea-ai-actor", "0"),
                               ("--mod-sea-test", "--sea-ai", "on", "--sea-ai-actor", "44989", "--sea-ai-actor", "44989"),
                               ("--mod-sea-test", "--user-dir", root / "conflict", "--mod-test-world"),
                               ("--mod-sea-test", "--user-dir", root / "conflict", "--save", "save1"),
                               ("--mod-sea-test", "--user-dir", root / "conflict", "--world", "32:4121"))):
        run(args, root / f"invalid-{idx}", *bad, status=2)
    report = {"sha256": hashlib.sha256(args.host.read_bytes()).hexdigest(),
              "disc": json.loads((args.data / "installation.json").read_text(encoding="utf-8"))["disc"]}
    small = {"SCES_534.09": 56998, "SCUS_974.64": 56995}[report["disc"]]
    for actor in (small, 44989):
        report[f"on-{actor}"] = trial(args, root, "on", actor)
    for traffic in ("off", "on"):
        report[traffic] = trial(args, root, traffic)
    for actor in (44092, 56995 if small == 56998 else 56998):
        folder = root / f"rejected-{actor}"
        text = run(args, folder, "--data-dir", args.data, "--user-dir", folder / "Profile",
                   "--mods", folder / "Mods", "--no-mod-packages", "--headless", "--frames", 1,
                   "--mod-sea-test", "--sea-ai", "on", "--sea-ai-actor", actor, status=1)
        require(f"cannot start native patrol for requested ship {actor}" in text and "mod sea: ai ship=" not in text,
                "The hero or another region's ship must never be accepted as a patrol")
    (root / "verified.json").write_text(json.dumps(report, indent=2), encoding="utf-8")
    print(f"Verified sailing, rudder, chart and native patrol on {report['disc']}")


if __name__ == "__main__":
    main()
