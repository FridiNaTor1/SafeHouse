"""Exercise the actual Select menu in isolated profiles.

Run with the game exe, CLI exe, PAL/USA installation directory and evidence directory.
The game's test switches put Bentley on the native floor. Murray is available in
world 3, so that replay installs an approved package into its own disposable profile.
"""
import hashlib
import json
import os
from pathlib import Path
import re
import struct
import subprocess
import sys
import tempfile
from PIL import Image


def variant(mods):
    """A single weighted triangle exercises the normal player-variant loading path."""
    folder = mods / "PlayerModels"
    folder.mkdir()
    model = dict(schema=1, id="probe", name="Probe", model="probe.glb")
    (folder / "sly.json").write_text(json.dumps(model), encoding="utf-8")
    blocks = [
        ("VEC3", 3, struct.pack("<9f", -.2, 0, 0, .2, 0, 0, 0, .4, 0)),
        ("VEC3", 3, struct.pack("<3f", 0, 0, 1) * 3),
        ("VEC4", 3, bytes(12)),
        ("VEC4", 3, struct.pack("<4f", 1, 0, 0, 0) * 3),
        ("MAT4", 1, struct.pack("<16f", *(int(i % 5 == 0) for i in range(16)))),
    ]
    views, accessors, data = [], [], b""
    for i, (kind, count, block) in enumerate(blocks):
        views.append(dict(buffer=0, byteOffset=len(data), byteLength=len(block)))
        accessors.append(dict(bufferView=i, count=count, type=kind, componentType=5121 if i == 2 else 5126))
        data += block
    accessors[0].update(min=[-.2, 0, 0], max=[.2, .4, 0])
    attrs = dict(POSITION=0, NORMAL=1, JOINTS_0=2, WEIGHTS_0=3)
    gltf = dict(asset=dict(version="2.0"), scene=0, scenes=[dict(nodes=[0, 1])],
                nodes=[dict(name="Sly_XF_0"), dict(mesh=0, skin=0)],
                meshes=[dict(primitives=[dict(attributes=attrs)])],
                skins=[dict(joints=[0], inverseBindMatrices=4)], buffers=[dict(byteLength=len(data))],
                bufferViews=views, accessors=accessors)
    doc = json.dumps(gltf).encode()
    doc += b" " * (-len(doc) % 4)
    chunks = struct.pack("<I4s", len(doc), b"JSON") + doc + struct.pack("<I4s", len(data), b"BIN\0") + data
    (folder / "probe.glb").write_bytes(struct.pack("<4sII", b"glTF", 2, 12 + len(chunks)) + chunks)


def check(condition, message):
    if not condition:
        raise RuntimeError(message)


runtime, cli, data, out = (Path(arg).resolve() for arg in sys.argv[1:5])
caption_only = sys.argv[5:] == ["--caption-only"]
check(caption_only or len(sys.argv) == 5, "Expected game CLI installation output [--caption-only]")
out.mkdir(exist_ok=True, parents=True)
root = Path(tempfile.mkdtemp(prefix="native-menu-", dir=out))
print(root, flush=True)
disc = json.loads((data / "installation.json").read_text(encoding="utf-8-sig"))["disc"]
region = {"SCES_534.09": "PAL", "SCUS_974.64": "USA"}[disc]
sample = Path(__file__).resolve().parents[3] / f"downloads/slyforge-sdk/samples/jetpack/Survey Jetpack - {region}.sly3mod"
env = {k: v for k, v in os.environ.items() if not k.upper().startswith(("SLY2", "SLY3"))}
env.update(SDL_AUDIODRIVER="dummy", TEMP=str(root), TMP=str(root), SLY2N_GADGETPRINT="1",
           SLY3_GADGETSLOTS="25,35,33", SAFEHOUSE_CRASH_DIR=str(root / "crash"))
report = dict(disc=disc, runtime=hashlib.sha256(runtime.read_bytes()).hexdigest(), cases={})


def run(folder, label, cmd, **extra):
    log = folder / (label + ".log")
    with log.open("wb") as stream:
        proc = subprocess.run(cmd, cwd=folder, env={**env, **extra}, stdout=stream, stderr=subprocess.STDOUT,
                              timeout=180, creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0))
    check(proc.returncode == 0, f"{label} exited {proc.returncode}, see {log}")
    return log.read_text(encoding="utf-8", errors="replace")


project = root / "source" / "Native Flight.slyn"
run(root, "new", [cli, "new", "ability", sample, project])
definition, = (project.parent / "files/Gadgets/Definitions").glob("*/ability.json")
ability = json.loads(definition.read_text(encoding="utf-8-sig"))
source = project.parent / "src/main.cpp"
code = source.read_text(encoding="utf-8")
policy = "in.testWorld ? EquipL1 : AddToMenu"
check(code.count(policy) == 1, "Expected the starter's registration policy")
source.write_text(code.replace(policy, "AddToMenu"), encoding="utf-8")


def replay(stage, name, player, visible, use=False):
    folder = root / name
    mods = folder / "profile/Mods"
    mods.mkdir(parents=True)
    image = folder / "proof.png"
    buttons = "SELECT@76+3"
    if use:
        # Navigate into the stock row and back before toggling and moving the guest.
        buttons += ",LEFT@90+2,RIGHT@100+2,L1@110+2,L1@135+2,L2@160+2,R2@185+2,TRIANGLE@210+3,R2@240+38"
    cmd = [runtime, "--data-dir", data, "--user-dir", mods.parent, "--mods", mods,
           "--headless", "--fixed-dt", "--renderer", "opengl", "--size", "1280x720",
           "--screenshot", image, "--frames", "307" if use else "142", "--press", buttons]
    if player == "murray":
        archive, = (project.parent / "dist").glob("*.sly3mod")
        info = json.loads(run(folder, "inspect", [cli, "library", "inspect", archive]))
        run(folder, "install", [cli, "library", "install", mods, archive, info["Digest"]])
        run(folder, "enable", [cli, "library", "enable", mods, info["Id"], info["Digest"]])
        extra = dict(SLY3_START="8120,1600,180,-2.8", SLY3_STARTOID="26", SLY3_GADGETS="1",
                     SLY2N_POPRINT="1", SLY3_GADGETSLOTS="17,18,20")
        cmd += ["--world", "3:424"]
    else:
        extra = dict(SLY3_RUNTIME_TEST_BEHAVIOR=str(stage))
        cmd += ["--mod-test-world", "--no-mod-packages", "--mod-package", stage / "Overlay"]
    if player == "custom:probe":
        variant(mods)
        cmd += ["--sly-player-variant", "probe"]
    if player == "bentley":
        extra.update(SLY2N_SETPO="25@0.12", SLY2N_SETPOS="16:25=600 0 100", SLY3_GADGETSLOTS="6,7,8")
    log = run(folder, "game", cmd, **extra)
    check("ability guest initialized" in log and
          "quarantined" not in log and "guest rejected" not in log, folder)
    if player == "murray":
        check("po current: 26" in log and "sly-runtime: active native-flight " in log, folder)
    else:
        check("native test floor ready" in log, folder)
    if player == "bentley":
        check("setpo: 25 the player" in log and "setpos: frame 16 oid 25/0" in log, folder)
    check(("player variant: probe playing on Sly" in log) == (player == "custom:probe"), folder)
    cells = re.findall(r"gadget: key (\d+) at ([\d.]+) ([\d.]+) grf [4567]\b", log)
    stock = {"sly": 15, "custom:probe": 15, "bentley": 11, "murray": 8}[player]
    check(len(cells) == stock + visible and sum(int(k) >= 0x4000 for k, _, _ in cells) == visible, (folder, cells))
    check(all(0 <= float(x) < 600 and 0 <= float(y) < 408 for _, x, y in cells), cells)
    rise = None
    if use:
        check(re.findall(r"jetpack: assigned \S+ slot=(\d+)", log) == ["1", "2", "3"], folder)
        check(re.search(rf"gadget: unbound \S+ slot=1 restored={cells[0][0]}\b", log), folder)
        motion = re.findall(r"jetpack: (start|stop) [^\n]*? z=(-?[\d.]+)", log)
        check([event for event, _ in motion] == ["start", "stop"], folder)
        rise = round(float(motion[1][1]) - float(motion[0][1]), 2)
        check(rise > 150, (folder, rise))
    with Image.open(image) as capture:
        check(capture.size == (1280, 720), image)
        if visible and not use:
            rgb = capture.convert("RGB")
            # Captions on the native black strip must have a clear bottom margin.
            bounds = rgb.crop((0, 562, 1280, 720)).getbbox()
            check(bounds and bounds[0] > 160 and bounds[2] < 1120 and bounds[3] <= 156, (image, bounds))
    report["cases"][name] = dict(cells=len(cells), player=player, input=buttons, rise_cm=rise,
                                 screenshot=hashlib.sha256(image.read_bytes()).hexdigest())
    (root / "report.json").write_text(json.dumps(report, indent=2), encoding="utf-8")
    print("PASS", name, len(cells), flush=True)


characters = () if caption_only else ("sly", "bentley", "murray", "custom:probe")
for character in characters:
    name = character.replace(":", "-")
    definition.write_text(json.dumps({**ability, "character": character}), encoding="utf-8")
    stage = root / ("stage-" + name)
    run(root, "build-" + name, [cli, "build", project, "--stage-test", stage])
    replay(stage, name, character, True)
    replay(stage, name + "-buttons", character, True, True)
    replay(stage, "exclude-" + name, "custom:probe" if character == "sly" else "sly", False)

# The previous implementation cut off the entire assignment hint with this valid caption.
ability.pop("localized", None)
ability.update(character="sly", name="De originele zelfgemaakte rode precisiejetpack",
               description="Laat je opstijgen en gecontroleerd dalen terwijl je de energievoorraad en de temperatuur "
                           "in de gaten houdt. Laat de knop op tijd los om de motoren rustig te laten afkoelen.")
definition.write_text(json.dumps(ability), encoding="utf-8")
stage = root / "stage-caption"
run(root, "build-caption", [cli, "build", project, "--stage-test", stage])
replay(stage, "long-caption", "sly", True)
