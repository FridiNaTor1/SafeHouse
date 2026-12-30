"""Replay a behavior.2 registration through the ordinary Select menu.

python -B Test-GadgetRegistration.py GAME CLI DATA SCRATCH [--cases sly bentley murray ...]
Pass --legacy-cli PATH to also replay a malformed package approved in a disposable
profile by a CLI from before the menu icon preflight.
"""
import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import subprocess
import tempfile
import zipfile

from PIL import Image

from gadget_variant import variant

PROBE = r"""
#include <sly/equipment.h>
namespace gear = sly::gadget;
static gear::Handle item, old;
static sly::command::Ticket ticket;
static void check(bool valid) { if (!valid) __builtin_trap(); }
int sly_mod_init() { return sly::guest::onEvent(sly::guest::Tick); }
SLY_EVENT(unsigned topic, unsigned, unsigned) {
    if (topic != sly::guest::Tick) return;
    static unsigned ticks;
    const char* id="sky-lift:ability";
    gear::Inventory entry{99,99,99,99};
    int status=77;
    switch (++ticks) {
    case 22:
        if (EXPECTED_FAILURE) {
            item.value=129;
            check(gear::registerGadget(id,"bolt","lift",item)==EXPECTED_FAILURE && item.value==129);
            check(sly::log(SLY_LOG_INFO,"Registration rejected as expected")==SLY_OK);
            return;
        }
        check(gear::inventory(entry)==SLY_OK && !entry.registered && !entry.available);
        check(gear::registerGadget("other:ability","bolt","lift",item)==SLY_E_DENIED);
        check(gear::registerGadget(id,"unknown","lift",item)==SLY_E_INVALID_ARGUMENT);
        check(gear::registerGadget(id,"bolt","missing",item)==SLY_E_INVALID_ARGUMENT);
        check(gear::registerGadget(id,"../bolt","lift",item)==SLY_E_INVALID_ARGUMENT);
        check(gear::registerGadget(id,nullptr,"lift",item)==SLY_E_INVALID_ARGUMENT);
        check(gear::registerGadget(id,"bolt","12345678901234567890123456789012",item)==SLY_E_INVALID_ARGUMENT);
        {
            gear::Registration raw{"sky-lift:ability","bolt","lift"};
            raw.icon[7]='x';
            check(sly_mod_command(15,&raw,sizeof raw,&item,sizeof item)==SLY_E_INVALID_ARGUMENT);
            check(sly_mod_command(15,&raw,1,&item,sizeof item)==SLY_E_INVALID_ARGUMENT);
            check(sly_mod_command(16,&item,sizeof item,&entry,1)==SLY_E_INVALID_ARGUMENT);
        }
        check(!item.value && gear::registerItem(ticket)==SLY_OK);
        break;
    case 24:
        if (EXPECTED_FAILURE) return;
        check(sly::command::getResult(ticket,status)==SLY_OK && status==SLY_E_STALE_HANDLE);
        check(gear::inventory(entry)==SLY_OK && !entry.registered);
        check(gear::registerGadget(id,"bolt","lift",item)==SLY_OK && item.value);
        status=77;
        check(gear::result(item,status)==SLY_E_NOT_READY && status==77);
        check(gear::registerGadget(id,"marker","survey",old)==SLY_E_BUSY && !old.value);
        break;
    case 26:
        if (EXPECTED_FAILURE) return;
        check(gear::result(item,status)==SLY_OK && status==SLY_OK);
        check(gear::inventory(item,entry)==SLY_OK && entry.available && entry.slot==-1);
        old=item;
        check(gear::registerGadget(id,"marker","survey",item)==SLY_OK);
        break;
    case 28:
        if (EXPECTED_FAILURE) return;
        check(gear::inventory(old,entry)==SLY_E_STALE_HANDLE && entry.slot==99);
        check(gear::inventory(item,entry)==SLY_OK && entry.available);
        check(gear::unregisterItem(ticket)==SLY_OK);
        break;
    case 30:
        if (EXPECTED_FAILURE) return;
        check(gear::inventory(item,entry)==SLY_E_STALE_HANDLE && entry.slot==99);
        check(gear::registerItem(ticket)==SLY_OK);
        break;
    case 32:
        if (EXPECTED_FAILURE) return;
        check(sly::command::getResult(ticket,status)==SLY_OK && status==SLY_E_STALE_HANDLE);
        check(gear::inventory(item,entry)==SLY_E_STALE_HANDLE);
        old=item;
        check(gear::registerGadget(id,"marker","survey",item)==SLY_OK);
        break;
    case 34:
        if (EXPECTED_FAILURE) return;
        check(gear::inventory(old,entry)==SLY_E_STALE_HANDLE);
        check(gear::setEnabled(false,ticket)==SLY_OK);
        break;
    case 36:
        if (EXPECTED_FAILURE) return;
        check(gear::inventory(item,entry)==SLY_OK && entry.registered && !entry.enabled && !entry.available);
        check(gear::setEnabled(true,ticket)==SLY_OK);
        break;
    case 38:
        if (EXPECTED_FAILURE) return;
        check(gear::inventory(item,entry)==SLY_OK && entry.available);
        check(sly::log(SLY_LOG_INFO,"Gadget registration checks passed")==SLY_OK);
    }
}
"""


def digest(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


parser = argparse.ArgumentParser(description=__doc__)
for arg in ("game", "cli", "data", "scratch"):
    parser.add_argument(arg, type=lambda s: Path(s).resolve(strict=True))
cases = ("sly", "bentley", "murray", "custom", "wrong", "denied", "reload", "malformed", "lifecycle")
parser.add_argument("--cases", nargs="+", choices=cases, default=cases)
parser.add_argument("--legacy-cli", type=lambda s: Path(s).resolve(strict=True))
args = parser.parse_args()
root = Path(tempfile.mkdtemp(prefix="registered-", dir=args.scratch))
print(root, flush=True)
sdk = Path(__file__).resolve().parents[3] / "downloads/slyforge-sdk"
guide = (sdk / "guide/Gadget-registration.md").read_text(encoding="utf-8")
edition = {"Europe": "PAL", "USA": "USA"}[json.loads((args.data / "extraction_manifest.json").read_bytes())["region"]]
report = dict(edition=edition, game=digest(args.game), cli=digest(args.cli), cases={})


def replay(name):
    folder = root / name
    home = folder / "profile"
    mods = home / "Mods"
    mods.mkdir(parents=True)
    env = {k: v for k, v in os.environ.items() if not k.upper().startswith(("SLY", "SAFEHOUSE"))}
    env.update(dict.fromkeys(("USERPROFILE", "APPDATA", "LOCALAPPDATA", "HOME", "TMP", "TEMP"), str(home)))
    env.update(SDL_AUDIODRIVER="dummy", SLY2N_AUTOSAVEDIR=str(home / "writes"),
               SAFEHOUSE_CRASH_DIR=str(home / "crash"), SLY2N_GADGETPRINT="1", SLY3_GADGETSLOTS="25,35,33",
               SLY2_LANGUAGE="5" if edition == "PAL" else "0")

    def run(label, *cmd, reject=False):
        log = folder / (label + ".log")
        with log.open("wb") as stream:
            result = subprocess.run(cmd, cwd=folder, env=env, stdout=stream, stderr=subprocess.STDOUT,
                                    timeout=240, creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0))
        if (result.returncode != 0) != reject:
            raise RuntimeError(f"{label} exited {result.returncode}, see {log}")
        return log.read_text(encoding="utf-8", errors="replace")

    source = folder / "source"
    project = source / "Sky Lift.slyn"
    seed = sdk / "samples/jetpack" / f"Survey Jetpack - {edition}.sly3mod"
    run("new", args.cli, "new", "ability", seed, project)
    definition, = source.glob("files/Gadgets/Definitions/*/ability.json")
    data = json.loads(definition.read_bytes())
    data.update(json.loads(guide.split("```json\n", 1)[1].split("```", 1)[0]))
    player = {"bentley": "bentley", "murray": "murray", "custom": "custom:probe"}.get(name, "sly")
    data["character"] = "bentley" if name == "wrong" else player
    definition.write_text(json.dumps(data), encoding="utf-8")
    manifest = source / "manifest.json"
    model = json.loads(manifest.read_bytes())
    assert model["runtime"]["key"] == "sky-lift:ability"
    if name != "denied":
        model["permissions"].append("equipment.write")
    model["permissions"].append("events.subscribe")
    manifest.write_text(json.dumps(model), encoding="utf-8")
    code = source / "src/main.cpp"
    starter = code.read_text(encoding="utf-8").replace("in.testWorld ? EquipL1 : AddToMenu", "AddToMenu")
    sample = guide.split("```cpp\n", 1)[1].split("```", 1)[0]
    expected_error = {"wrong": "SLY_E_CONFLICT", "denied": "SLY_E_DENIED"}
    if name in expected_error or name == "lifecycle":
        sample = PROBE.replace("EXPECTED_FAILURE", expected_error.get(name, "0"))
    assert starter.count("int sly_mod_init() { return SLY_OK; }") == 1
    code.write_text(starter.replace("int sly_mod_init() { return SLY_OK; }", sample), encoding="utf-8")

    def stage(label, library, cli=args.cli):
        library.mkdir(exist_ok=True)
        run(label + "-build", cli, "build", project)
        archive, = (source / "dist").glob("*.sly3mod")
        info = json.loads(run(label + "-review", cli, "package.validate", library, archive))
        assert info["Permissions"] == model["permissions"] and info["Id"] == model["id"]
        run(label + "-install", cli, "package.install", library, archive, info["Digest"])
        run(label + "-enable", cli, "package.enable", library, info["Id"], info["Digest"])
        return digest(archive)

    if name == "malformed":
        run("seed", args.cli, "build", project)
        seed, = (source / "dist").glob("*.sly3mod")
        seed_hash = digest(seed)
        valid = data["menu"]["icons"]["marker"][0]
        invalid = {
            "transparent": [dict(valid, rgba="AB12CD00")],
            "hex": [dict(valid, rgba="ZZ12CDFF")],
            "empty": [],
            "layers": [valid] * 21,
            "line": [dict(valid, points=[[0, 0], [1, 1], [2, 2]])],
            "vertices": [dict(valid, points=valid["points"] * 2)],
            "fraction": [dict(valid, points=[[0, 0], [1, 1.5], [2, 0]])],
            "y": [dict(valid, points=[[0, 0], [1, -35], [2, 0]])],
            "x": [dict(valid, points=[[0, 0], [37, 1], [2, 0]])],
        }
        broken = folder / "malformed.sly3mod"
        for case, layers in invalid.items():
            data["menu"]["icons"]["bolt"] = layers
            definition.write_text(json.dumps(data), encoding="utf-8")
            failure = run(case + "-build", args.cli, "build", project, reject=True)
            assert "menu icon" in failure.lower() and digest(seed) == seed_hash, failure
            # Review also checks imported archives, independently of project builds.
            with zipfile.ZipFile(seed) as original, zipfile.ZipFile(broken, "w") as archive:
                for path in original.namelist():
                    payload = definition.read_bytes() if path.endswith("/ability.json") else original.read(path)
                    archive.writestr(path, payload)
            review = run(case + "-review", args.cli, "package.validate", mods, broken, reject=True)
            assert "menu icon" in review.lower(), review
        if not args.legacy_cli:
            return dict(rejected_at_build_and_review=list(invalid), native_fixture=False)
        package = stage("legacy", mods, args.legacy_cli)
    else:
        package = stage("mod", mods)
    controls = "SELECT@76+3"
    visible = name in ("sly", "bentley", "murray", "custom", "lifecycle")
    if visible:
        controls += ",L1@123+3,TRIANGLE@155+3,L1@178+33"
    command = [args.game, "--data-dir", args.data, "--user-dir", home, "--mods", mods, "--languages-dir", home / "languages",
               "--headless", "--fixed-dt", "--renderer", "opengl", "--size", "1280x720",
               "--screenshot", "final.png", "--frames", "245" if visible else "135", "--press", controls]
    if player == "murray":
        command += ["--world", "3:424"]
        env.update(SLY3_START="8120,1600,180,-2.8", SLY3_STARTOID="26", SLY3_GADGETS="1",
                   SLY2N_POPRINT="1", SLY3_GADGETSLOTS="17,18,20")
    elif player == "custom:probe":
        # A private guest library intentionally disables PlayerModels. Use the
        # ordinary installed package in this test's own disposable mods folder.
        variant(mods)
        command += ["--mod-test-world", "--sly-player-variant", "probe"]
    else:
        command += ["--mod-test-world", "--no-mod-packages", "--guest-library", mods, "--guest-required", model["id"]]
    if player == "bentley":
        env.update(SLY2N_SETPO="25@0.12", SLY2N_SETPOS="16:25=600 0 100", SLY3_GADGETSLOTS="6,7,8")
    if name == "reload":
        code.write_text(starter, encoding="utf-8")
        stage("fresh", folder / "replacement")
        command += ["--guest-reload-at", "61", folder / "replacement"]
    env["SLY2N_SHOTAT"] = "111,144,200" if visible else "111"
    (folder / "command.json").write_text(json.dumps(list(map(str, command)), indent=2), encoding="utf-8")
    log = run("game", *command, reject=name == "malformed")
    if name == "malformed":
        assert "invalid icon point" in log and "native test floor ready" in log, folder
        return dict(package=package, rejected_at_build_and_review=list(invalid), native_fixture=True,
                    legacy_cli=digest(args.legacy_cli), invalid_icon_rejected=True)
    assert all(t in log for t in (f"sly-runtime: active {model['id']} ", f"sly-runtime: released {model['id']}")), folder
    assert not re.search(r"quarantined|guest shutdown failed|sly-runtime: (revoked|rejected|skipped)", log), folder
    if player == "murray":
        assert "po current: 26" in log, folder
    if player == "bentley":
        assert "setpo: 25 the player" in log, folder
    assert ("player variant: probe playing on Sly" in log) == (player == "custom:probe"), folder
    if name == "reload":
        assert f"reload {model['id']} applied at 61" in log, folder
    if name in expected_error:
        assert "Registration rejected as expected" in log, folder
    elif name == "lifecycle":
        assert "Gadget registration checks passed" in log, folder
    else:
        assert "Gadget ready in Select menu" in log, folder
    cells = re.findall(r"gadget: key (\d+) at ([\d.]+) ([\d.]+) grf (\d+)", log)
    custom = [row for row in cells if int(row[0]) >= 0x4000]
    count = {"sly": 15, "custom:probe": 15, "bentley": 11, "murray": 8}[player]
    assert len(cells) == count + int(visible) and len(custom) == int(visible), (folder, cells)
    if visible:
        assert custom[0][3] == "7", custom
        assert re.search(r"jetpack: assigned \S+ slot=1", log), folder
        assert re.findall(r"jetpack: (start|stop) ", log) == ["start", "stop"], folder
    picture, = folder.glob("frame_000111_t*.png")
    with Image.open(picture) as image:
        assert image.size == (1280, 720)
        if visible:
            rgb = image.convert("RGB")
            bounds = rgb.crop((0, 562, 1280, 720)).getbbox()
            assert bounds and bounds[0] > 160 and bounds[2] < 1120 and bounds[3] <= 156, (picture, bounds)
            # The selected menu cell uses the game's 640 by 448 coordinate space.
            columns = (count + 2) // 3
            x = round(160 + (float(custom[0][1]) + 37.5 * columns / (columns + 1)) * 1.5)
            y = round((float(custom[0][2]) - 8) / 1.1 * 720 / 448)
            color = (236, 86, 155) if name == "lifecycle" else (57, 230, 209)
            colors = rgb.crop((x-46, y-46, x+46, y+46)).getcolors(10000)
            assert sum(n for n, c in colors if max(abs(a - b) for a, b in zip(c, color)) <= 2) > 200, picture
    return dict(package=package, character=player, cells=len(cells), custom=custom,
                buttons=controls, captures={p.name: digest(p) for p in folder.glob("frame_*.png")})


for case in args.cases:
    report["cases"][case] = replay(case)
    (root / "report.json").write_text(json.dumps(report, indent=2), encoding="utf-8")
    print("PASS", edition, case, flush=True)
