"""Build public behavior.2 examples with arbitrary rigid part movement and replay them in Test World."""
from pathlib import Path
import argparse
import hashlib
import json
import os
import re
import shutil
import subprocess
import tempfile
import zipfile


def check(ok, text):
    if not ok:
        raise RuntimeError(text)


def sha(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


parser = argparse.ArgumentParser(description=__doc__)
for name in ("host", "cli", "data", "projects", "output"):
    parser.add_argument(name, type=lambda s: Path(s).resolve(strict=True))
args = parser.parse_args()
root = Path(tempfile.mkdtemp(prefix="part-pose-", dir=args.output))
print(root, flush=True)
env = {k: v for k, v in os.environ.items() if not k.startswith(("SLY2", "SLY3"))}
env.update(SDL_AUDIODRIVER="dummy", SLY3_PART_POSE_TRACE="1", SLY2N_GADGETPRINT="1", TMP=str(root), TEMP=str(root))
initial = sha(args.host)
results = {"host": initial, "cli": sha(args.cli)}
projects = {}


def run(folder, name, *cmd, expected=0):
    p = subprocess.run(cmd, env=env, cwd=folder, stdout=subprocess.PIPE,
                       stderr=subprocess.STDOUT, timeout=180)
    (folder / (name + ".log")).write_bytes(p.stdout)
    check(p.returncode == expected, (folder, name, p.returncode, p.stdout[-800:]))
    return p.stdout.decode("utf-8-sig", errors="replace")


def build(folder, project, name):
    run(folder, "build-" + name, args.cli, "build", project)
    source, = (project.parent / "dist").glob("*.sly3mod")
    dest = folder / (name + ".sly3mod")
    shutil.copyfile(source, dest)
    return dest


def replay(label, archives, required=None, should_start=True):
    folder = root / label
    lib = folder / "Mods"
    lib.mkdir(parents=True)
    for index, archive in enumerate(archives):
        info = json.loads(run(folder, "inspect" + str(index), args.cli, "library", "inspect", archive))
        run(folder, "install" + str(index), args.cli, "library", "install", lib, archive, info["Digest"])
        run(folder, "enable" + str(index), args.cli, "library", "enable", lib, info["Id"], info["Digest"])
    # Headless renders only requested frames. Sample the whole motion, including intermediate angles.
    env["SLY2N_SHOTAT"] = ",".join(str(i) for i in range(475, 550, 5)) if label == "together" else ""
    log = run(folder, "game", args.host, "--data-dir", args.data, "--user-dir", folder, "--mods", lib,
              "--headless", "--fixed-dt", "--renderer", "opengl", "--size", "1280x720",
              "--screenshot", folder / "scene.png", "--mod-test-world", "--no-mod-packages",
              "--guest-library", lib, "--frames", "550", "--press", "L1@66+43,L3@460+3,R3@460+3,CROSS@470+2",
              *(["--guest-required", required] if required else []), expected=0 if should_start else 1)
    check(sha(args.host) == initial and ("550 frames: update" in log) == should_start, label)
    if not should_start:
        check("no active mod for the requested Test World run" in log, label)
    return log


for role, alias, node, sibling, member, pivot, axis in [
        ("coupe", "body", "rear_deck", "rear_bumper", "action", "{0.f, 0.8f, -1.02f}", "{1.f, 0.f, 0.f}"),
        ("jetpack", "pack", "jetpack_caps", "jetpack_tanks", "actions", "{0.f, 0.f, 0.f}", "{1.f, 1.f, 0.f}")]:
    folder = root / role
    project = folder / "src-copy" / (role + ".slyn")
    shutil.copytree(args.projects / role, project.parent, ignore=shutil.ignore_patterns("build", "dist"))
    model, = json.loads(run(folder, "list", args.cli, "model-header", project))
    command = [args.cli, "model-header", project, model, alias, "--include"]
    src = project.parent / "src/main.cpp"
    header = project.parent / "include" / ("model_" + alias + ".hpp")
    meta = json.loads(run(folder, "generate", *command))
    original = src.read_text(encoding="utf-8")
    run(folder, "repeat", *command)
    check(original == src.read_text(encoding="utf-8") and original.count(header.name) == 1, "Duplicate include")
    generated = header.read_bytes()
    header.write_bytes(generated + b"\n// keep me\n")
    changed = sha(header)
    run(folder, "conflict", *command, expected=1)
    check(sha(header) == changed, "Generation overwrote a local edit")
    header.write_bytes(generated)
    needle = "out.action = AddToMenu;" if role == "coupe" else "out.actions = in.testWorld ? EquipL1 : AddToMenu;"
    check(needle in original and '#include "behavior.h"' in original, "Use the original behavior.2 samples")
    text = original.replace('#include "behavior.h"', '#include "behavior.h"\n#include <sly/pose.h>')
    text = text.replace(needle, needle + f"\n        if (supportsParts(in)) out.{member} |= DefineParts;")
    start = text.index("    " + ("Vehicle" if role == "coupe" else "Ability") + "Result out")
    callback = f"""    // These are actual GLB nodes. Choose other parts with Ctrl+Space.
    namespace model = model_{alias};
    constexpr auto& moving = model::node_{node};
    constexpr auto& sliding = model::node_{sibling};
    if (in.header.phase == ModelLayout) {{
        PartLayout layout{{in.header}};
        layout.add(moving.index);
        layout.add(sliding.index);
        sly_mod_submit_frame(&layout, sizeof layout);
        return;
    }}
    if (in.header.phase == ModelPose) {{
        // A self-contained hinge cycle. The host samples only while the model is present.
        static float time;
        time += dt;
        if (time >= 3.f) time -= 3.f;
        const float amount = time < 1.f ? time : time < 2.f ? 1.f : 3.f - time;
        PoseResult pose{{in.header}};
        pose.add(moving.index, {pivot}, {axis}, 56.f * amount);
        pose.move(sliding.index, {{0.f, 0.12f * amount, 0.f}});
        sly_mod_submit_frame(&pose, sizeof pose);
        return;
    }}
"""
    text = text[:start] + callback + text[start:]
    src.write_text(text, encoding="utf-8")
    run(folder, "sync", *command)
    packed = build(folder, project, "moving")
    with zipfile.ZipFile(project) as z:
        check(z.read("src/main.cpp") == src.read_bytes(), "The saved .slyn does not contain the live sample")
    projects[role] = (project, text, packed)
    results[role] = {"metadata": meta, "package": sha(packed)}
    print("BUILT", role, meta, flush=True)

log = replay("together", [p[2] for p in projects.values()])
check("quarantined" not in log and "guest rejected" not in log, "Unexpected rejection")
pattern = (r"part pose: frame=(\d+) key=(\S+) node=(\d+) degrees=(\S+) batches=(\d+) "
           r"pivotErrorCm=(\S+) movementCm=(\S+)")
for role, key in [("coupe", "canal-coupe"), ("jetpack", "outback-survey-jetpack:ability")]:
    rows = [r for r in re.findall(pattern, log) if r[1] == key]
    check(rows and len(set(r[2] for r in rows)) == 2, (role, "Expected two posed nodes"))
    check(all(int(r[4]) and float(r[5]) < .02 for r in rows), "Moved hinge or missing draw batch")
    for mode in ("rotation", "offset"):
        moved = [r for r in rows if (float(r[3]) > 0) == (mode == "rotation")]
        check(len({r[0] for r in moved}) > 5 and max(float(r[6]) for r in moved) > .5, (role, mode))
    check(len({r[3] for r in rows}) > 5, "Expected a changing angle")
    results[role]["samples"] = len(rows)
    results[role]["maxPivotErrorCm"] = max(float(r[5]) for r in rows)
    print("PASS", role, results[role], flush=True)

project, text, good = projects["coupe"]
good_ability = projects["jetpack"][2]
for label, find, replacement, expected in [
        ("wrong-node", "layout.add(moving.index)", "layout.add(900001u)", "no drawable GLB mesh"),
        ("undeclared", "pose.move(sliding.index,", "pose.move(900001u,", "out-of-range behavior response")]:
    bad_project = root / ("source-" + label) / project.name
    shutil.copytree(project.parent, bad_project.parent, ignore=shutil.ignore_patterns("build", "dist"))
    (bad_project.parent / "src/main.cpp").write_text(text.replace(find, replacement), encoding="utf-8")
    bad = build(bad_project.parent, bad_project, label)
    with zipfile.ZipFile(good) as a, zipfile.ZipFile(bad) as b:
        check([n for n in a.namelist() if a.read(n) != b.read(n)] == ["binaries/main.wasm"], label)
    if label == "wrong-node":
        replay("broken-alone", [bad], should_start=False)
        replay("broken-required", [bad, good_ability], "canal-coupe", should_start=False)
        allowed = replay("healthy-required", [bad, good_ability], "outback-survey-jetpack")
        check("key=outback-survey-jetpack:ability node=" in allowed, "F5 blocked the valid project")
        results["startup"] = ["reject-empty", "reject-broken-required", "allow-healthy-required"]
    rejected = replay(label, [bad, good_ability])
    check(expected in rejected and "key=canal-coupe node=" not in rejected, label)
    check("key=outback-survey-jetpack:ability node=" in rejected, "Healthy mod stopped")
    print("PASS", label, flush=True)
    results[label] = expected
(root / "verified.json").write_text(json.dumps(results, indent=2), encoding="utf-8")
