"""Replay a water guest's optional deck actions through a private Test World profile."""
import argparse
import json
from pathlib import Path
import re
import runpy
import shutil
import tempfile

base = runpy.run_path(str(Path(__file__).with_name("Test-GuestObject.py")))
require, execute, digest = (base[k] for k in ("require", "execute", "digest"))
DECK = re.compile(r"guest deck: frame=(\d+) key=\S+ state=(\w+) xyz=(\S+) flags=(\d+) "
                  r"action=(\d+) cooldown=([\d.]+) uses=(\d+)")
SHOTS = [90, 138, 197, 207, 222, 243, 308, 393, 415, 494]
INPUT = ("CROSS@58+49,LX=218@68+40,L1@111+5,LX=0@143+55,CROSS@202+9,CROSS@218+2,"
         "L1@234+2,L1@312+2,LX=255@337+55,CROSS@401+3,L1@424+2,CROSS@484+15")


def check(args):
    folder = Path(tempfile.mkdtemp(prefix="ship-deck-", dir=args.output))
    print(folder, flush=True)
    data = args.data / base["REGIONS"][args.region]
    base["check_installation"](data, args.region)
    records = json.loads(args.report.read_bytes())
    row, = [r for r in records if r.get("Kind") == "ship" and r.get("Region", args.region) == args.region
            and r.get("Group", "starter") == args.group]
    owner = row["Id"]
    package, grant, _, wasm = base["inspect_sample"](folder, args.cli, row)
    mods = folder / "Profile" / "Mods"
    mods.mkdir(parents=True)
    execute(folder, "install", args.cli, "library", "install", mods, package, grant)
    execute(folder, "enable", args.cli, "library", "enable", mods, owner, grant)
    local = []
    if args.group != "starter":
        src = (args.report.parent / owner / "Profile/object-preview.glb").resolve(strict=True)
        require(src.parent.parent.parent == args.report.parent and digest(src) == row["previewHash"],
                "Unexpected preview")
        local = ["--guest-object-preview", shutil.copyfile(src, mods.parent / src.name)]
    log = execute(folder, "game", args.runtime, "--data-dir", data, "--user-dir", mods.parent,
                  "--mods", mods, "--no-mod-packages", "--mod-test-world", "--guest-library", mods,
                  "--guest-required", owner, "--headless", "--fixed-dt", "--renderer", args.renderer,
                  "--size", "960x540", "--guest-object", "water", *local, "--frames", 503,
                  "--press", INPUT, "--screenshot", "end.png", trace=True,
                  extra_env={"SLY2N_SHOTAT": ",".join(map(str, SHOTS))})
    require("503 frames: update " in log and "quarantined" not in log and f"released {owner}" in log
            and "guest deck ready:" in log and "mod sea:" not in log, "Incomplete water test")
    entries = {int(i): dict(state=state, xyz=list(map(float, pos.split(","))), flags=int(flags),
                            action=int(action), cooldown=float(delay), uses=int(uses))
               for i, state, pos, flags, action, delay, uses in DECK.findall(log)}
    actions = [(i, s["action"]) for i, s in entries.items() if s["action"]]
    require([a for _, a in actions] == [1, 3, 2, 1, 3, 2], f"Wrong action sequence {actions}")
    for i, state in ((90, "helm"), (138, "walk"), (243, "return"), (308, "helm"),
                     (393, "walk"), (431, "return"), (494, "helm")):
        require(entries[i]["state"] == state, f"Frame {i} did not reach {state}")
    for i, side in ((197, 1 << 17), (393, 1 << 18)):
        require(entries[i]["flags"] & side and entries[i]["flags"] & (1 << 19), f"Station not ready at {i}")
        require(abs(entries[i]["xyz"][1] - entries[90]["xyz"][1]) > 12, "Actor did not walk")
    require(entries[222]["uses"] == 1 and entries[222]["cooldown"] > 0 and entries[494]["uses"] == 2,
            "Repeated held button or invalid station cooldown")
    require(entries[90]["xyz"] == entries[494]["xyz"], "Not back at the helm")
    for frame in (138, 197, 393):
        require(re.search(rf"guest deck draw: frame={frame} key={re.escape(owner)} actor=\d+ parts=[1-9]", log),
                "Missing visible player geometry")
    shots = sorted(folder.glob("frame_*.png"))
    require(len(shots) == len(SHOTS), "Missing images")
    report = dict(edition=args.region, runtime=digest(args.runtime), wasm=wasm, model=owner,
                  actions=actions, frames={i: entries[i] for i in SHOTS}, images={p.name:digest(p) for p in shots})
    (folder / "result.json").write_text(json.dumps(report, indent=2), encoding="utf-8")
    print("PASS", owner, actions)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("runtime", "cli", "data", "report", "output"):
        parser.add_argument(name, type=lambda s: Path(s).resolve(strict=True))
    parser.add_argument("--region", choices=base["REGIONS"], default="Europe")
    parser.add_argument("--renderer", choices=("opengl", "vulkan"), default="opengl")
    parser.add_argument("--group", default="p_boat_hero")
    check(parser.parse_args())
