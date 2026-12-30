"""Replay the native gadget grid with one, two and three pages.

python -B Test-GadgetPages.py GAME CLI DATA SCRATCH
Reuse the clean profiles with --prepared PREVIOUS_RUN for later builds.
"""
import argparse
from colorsys import hsv_to_rgb
from concurrent.futures import ThreadPoolExecutor
from hashlib import sha256
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import tempfile

from PIL import Image


parser = argparse.ArgumentParser(description=__doc__)
for arg in ("game", "cli", "data", "scratch"):
    parser.add_argument(arg, type=lambda s: Path(s).resolve(strict=True))
parser.add_argument("--prepared", type=lambda s: Path(s).resolve(strict=True))
parser.add_argument("--counts", type=int, nargs="+", choices=(3, 13, 22), default=(3, 13, 22))
args = parser.parse_args()
root = Path(tempfile.mkdtemp(prefix="gadget-pages-", dir=args.scratch))
print(root, flush=True)
sdk = Path(__file__).resolve().parents[3] / "downloads/slyforge-sdk"
guide = (sdk / "guide/Gadget-registration.md").read_text(encoding="utf-8")
region = json.loads((args.data / "extraction_manifest.json").read_bytes())["region"]
edition = {"Europe": "PAL", "USA": "USA"}[region]
report = dict(edition=edition, game=sha256(args.game.read_bytes()).hexdigest(),
              cli=sha256(args.cli.read_bytes()).hexdigest(), cases={})


def run(folder, label, *cmd, **extra):
    private = folder / "private"
    private.mkdir(exist_ok=True)
    env = {k: v for k, v in os.environ.items() if not k.upper().startswith(("SLY", "SAFEHOUSE"))}
    env.update(dict.fromkeys(("USERPROFILE", "APPDATA", "LOCALAPPDATA", "HOME", "TEMP", "TMP"), str(private)))
    env.update(SDL_AUDIODRIVER="dummy", SLY2N_AUTOSAVEDIR=str(private / "writes"),
               SAFEHOUSE_CRASH_DIR=str(private / "crash"), SLY2N_GADGETPRINT="1", SLY3_GADGETSLOTS="25,35,33",
               SLY2_LANGUAGE="5" if edition == "PAL" else "0", **extra)
    log = folder / (label + ".log")
    with log.open("wb") as stream:
        result = subprocess.run(cmd, cwd=folder, env=env, stdout=stream, stderr=subprocess.STDOUT,
                                timeout=300, creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0))
    if result.returncode:
        raise RuntimeError(f"{label} exited {result.returncode}, see {log}")
    return log.read_text(encoding="utf-8", errors="replace")


def build(i):
    folder = root / f"mod-{i:02d}"
    folder.mkdir()
    project = folder / "source" / f"Sky Lift {i:02d}.slyn"
    seed = sdk / "samples/jetpack" / f"Survey Jetpack - {edition}.sly3mod"
    run(folder, "new", args.cli, "new", "ability", seed, project)
    manifest = project.parent / "manifest.json"
    m = json.loads(manifest.read_bytes())
    m["permissions"].extend(["equipment.write", "events.subscribe"])
    manifest.write_text(json.dumps(m), encoding="utf-8")
    definition, = project.parent.glob("files/Gadgets/Definitions/*/ability.json")
    data = json.loads(definition.read_bytes())
    data.update(json.loads(guide.split("```json\n", 1)[1].split("```", 1)[0]))
    color = "".join(f"{round(c*255):02X}" for c in hsv_to_rgb(i * .61803398875 % 1, .65, 1))
    for layer in data["menu"]["icons"]["bolt"][2:]:
        layer["rgba"] = color + "FF"
    text = data["menu"]["texts"]["lift"]
    text["name"] = f"Sky Lift {i:02d}"
    text["localized"]["nl"]["name"] = f"Luchtlift {i:02d}"
    definition.write_text(json.dumps(data), encoding="utf-8")
    code = project.parent / "src/main.cpp"
    template = guide.split("```cpp\n", 1)[1].split("```", 1)[0].replace("sky-lift:ability", m["runtime"]["key"])
    source = code.read_text(encoding="utf-8").replace("in.testWorld ? EquipL1 : AddToMenu", "AddToMenu")
    code.write_text(source.replace("int sly_mod_init() { return SLY_OK; }", template), encoding="utf-8")
    run(folder, "build", args.cli, "build", project)
    archive, = (project.parent / "dist").glob("*.sly3mod")
    return folder, archive


def prepare():
    library = root / "library" / "Mods"
    library.mkdir(parents=True)
    # Compilation is independent. Keep library reviews and grants sequential.
    with ThreadPoolExecutor(max_workers=3) as pool:
        for i, (folder, archive) in enumerate(pool.map(build, range(1, max(args.counts) + 1)), 1):
            info = json.loads(run(folder, "validate", args.cli, "package.validate", library, archive))
            assert info["Id"] == f"sky-lift-{i:02d}" and "equipment.write" in info["Permissions"], info
            run(folder, "install", args.cli, "package.install", library, archive, info["Digest"])
            run(folder, "enable", args.cli, "package.enable", library, info["Id"], info["Digest"])
            if i in args.counts:
                shutil.copytree(library, root / f"profile-{i}" / "Mods")
                print("Prepared", i, flush=True)


def replay(count):
    folder = root / f"case-{count}"
    home = folder / "user"
    mods = home / "Mods"
    shutil.copytree((args.prepared or root) / f"profile-{count}" / "Mods", mods)
    entries = json.loads(run(folder, "library", args.cli, "library", "list", mods))
    expected = [f"sky-lift-{i:02d}" for i in range(1, count + 1)]
    assert sorted(e["Id"] for e in entries if region in e["ActiveRegions"]) == expected, folder
    controls = "SELECT@76+3"
    extra = {}
    if count == 3:
        controls += ",DOWN@118+3,DOWN@134+3,L1@150+3,TRIANGLE@171+3,L1@191+36"
        frames = [108, 163, 215]
        visits = []
    elif count == 13:
        # A hidden GLFW window exercises the real mouse targets on both arrows.
        extra.update(SLY2N_HIDDENWINDOW="1", SLY2N_TESTKEYS="2000@118+3,2000@138+3",
                     SLY2N_TESTCURSOR="403:80@113+12,327:80@133+12")
        controls += ",RIGHT@154+3,RIGHT@170+3,RIGHT@186+3,RIGHT@202+3,L1@218+3,TRIANGLE@236+3,L1@256+34"
        frames = [108, 126, 146, 224, 276]
        visits = [(1, 2, 1), (2, 2, 4), (1, 2, 1), (2, 2, 4)]
    else:
        # Page 2 fills all fifteen cells. Page 3 has one complete column and one extra cell.
        # Move the last item through every slot, wrap around both ends, step back to page 2,
        # return, close, reopen and use R2 in the running simulation.
        controls += (",RIGHT@118+3,RIGHT@138+3,RIGHT@150+3,RIGHT@162+3,RIGHT@174+3,RIGHT@186+3,RIGHT@200+3"
                     ",L1@218+3,L2@232+3,R2@246+3,RIGHT@262+3,LEFT@282+3,LEFT@302+3,LEFT@322+3"
                     ",RIGHT@342+3,RIGHT@362+3,TRIANGLE@380+3,SELECT@405+3,TRIANGLE@448+3,R2@474+36")
        frames = [108, 130, 195, 210, 256, 273, 293, 333, 435, 498]
        visits = [(1, 3, 1), (2, 3, 4), (3, 3, 19), (1, 3, 0), (3, 3, 22),
                  (2, 3, 16), (3, 3, 19), (3, 3, 22)]
    cmd = [args.game, "--data-dir", args.data, "--user-dir", home, "--mods", mods, "--languages-dir", home / "languages",
           "--headless", "--fixed-dt", "--renderer", "opengl", "--size", "1280x720", "--mod-test-world",
           "--no-mod-packages", "--guest-library", mods, "--guest-required", expected[-1], "--press", controls,
           "--frames", str(frames[-1] + 47), "--screenshot", "final.png"]
    if "SLY2N_HIDDENWINDOW" in extra:
        cmd.remove("--headless")
    extra["SLY2N_SHOTAT"] = ",".join(map(str, frames))
    (folder / "command.json").write_text(json.dumps(dict(args=list(map(str, cmd)), env=extra), indent=2), encoding="utf-8")
    log = run(folder, "game", *cmd, **extra)
    assert not re.search(r"quarantined|guest shutdown failed|sly-runtime: (revoked|rejected|skipped)", log), folder
    assert sorted(re.findall(r"sly-runtime: active (\S+)", log)) == expected, folder
    assert sorted(re.findall(r"\[([^\]]+)\] info: Gadget ready in Select menu", log)) == expected, folder
    key = expected[-1] + ":ability"
    assign = re.findall(r"jetpack: assigned (\S+) slot=(\d+)", log)
    assert assign == [(key, slot) for slot in ("123" if count == 22 else "1")], assign
    actions = re.findall(r"jetpack: (start|stop) (\S+).*? z=([-\d.]+)", log)
    assert [a[:2] for a in actions] == [("start", key), ("stop", key)], actions
    assert float(actions[1][2]) > float(actions[0][2]) + 100, actions
    pages = []
    for page, total, selected in re.findall(r"gadget: page (\d+)/(\d+) selected (\d+)", log):
        pages.append((int(page), int(total), max(0, int(selected) - 0x4000 + 1)))
    assert pages == visits, (folder, pages)
    cells = re.findall(r"gadget: key (\d+) at ([\d.]+) ([\d.]+) grf (\d+)", log)
    assert {int(k) - 0x4000 for k, x, y, flags in cells if int(k) >= 0x4000 and flags == "7"} == set(range(count)), folder
    for frame in frames[:-1]:
        shot, = folder.glob(f"frame_{frame:06d}_t*.png")
        with Image.open(shot) as image:
            assert image.size == (1280, 720)
            rgb = image.convert("RGB")
            bounds = rgb.crop((0, 562, 1280, 720)).getbbox()
            assert bounds and bounds[0] > 160 and bounds[2] < 1120 and bounds[3] <= 156, (shot, bounds)
            for x in (650, 764):
                arrow = rgb.crop((x - 14, 115, x + 14, 142))
                gold = sum(n for n, (r, g, b) in arrow.getcolors(1000) if r > 230 and g > 140 and b < 20)
                assert (gold > 45) == bool(visits), (shot, x, gold)
    return dict(active=len(expected), pages=pages, slots=assign, actions=actions,
                captures=[p.name for p in sorted(folder.glob("frame_*.png"))])


if not args.prepared:
    prepare()
for count in args.counts:
    report["cases"][count] = replay(count)
    (root / "report.json").write_text(json.dumps(report, indent=2), encoding="utf-8")
    print("PASS", edition, count, flush=True)
