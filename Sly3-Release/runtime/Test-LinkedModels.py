"""Replay local model edits from a trusted WPF --smoke-linked-models report.
Run next to the SDK's private test sessions. Never publish the local preview files.
"""
import argparse
import json
import math
from pathlib import Path
import re
import runpy
import tempfile
from zipfile import ZipFile

test = runpy.run_path(str(Path(__file__).with_name("Test-GuestObject.py")))
require, execute, digest = (test[k] for k in ("require", "execute", "digest"))


def replay(row, args, folder):
    name, kind, region = row["Id"], row["Kind"], row["Region"]
    mode = test["MODES"][kind]
    profile = (args.report.parent / name / "Profile").resolve(strict=True)
    require(profile.parent.parent == args.report.parent and profile.name == "Profile", "Unsafe session path")
    path = (profile / "object-preview.glb").resolve(strict=True)
    require(Path(row["preview"]) == path and path.parent == profile, "Outside the test profile")
    require(digest(path) == row["previewHash"] != row["packageHash"], "Wrong model")
    meta = json.loads(path.read_bytes()[20:20+int.from_bytes(path.read_bytes()[12:16], "little")])
    folder.mkdir()
    mods = folder / "Guest"
    mods.mkdir()
    package, grant, _, wasm = test["inspect_sample"](folder, args.cli, row)
    with ZipFile(package) as archive:
        body = archive.read("files/assets/models/vehicles/body.glb")
    glb = json.loads(body[20:20+int.from_bytes(body[12:16], "little")])
    link = glb["extras"]["slyforgeVehicle"]
    require(link["version"] == 1 and link["kind"] == kind and link["reference"]["region"] == region and
            link["reference"]["world"] == row["World"] and link["reference"]["oid"] == row["Oid"] and
            link["edits"]["Parts"][0]["Name"] == "fitted_part", "Missing edits in installed mod")
    execute(folder, "install", args.cli, "library", "install", mods, package, grant)
    execute(folder, "enable", args.cli, "library", "enable", mods, name, grant)
    data = args.data / test["REGIONS"][region]
    log = execute(folder, "test", args.runtime, "--data-dir", data, "--user-dir", profile, "--mods", mods,
                  "--mod-test-world", "--no-mod-packages", "--guest-library", mods, "--guest-required", name,
                  "--guest-object", mode, "--guest-object-preview", path, "--frames", 204,
                  "--fixed-dt", "--headless", "--renderer", "opengl", "--size", "960x540",
                  "--press", "CROSS@80+110,R2@98+45,LX=219@129+61", "--screenshot", "end.png", trace=True)
    marker = re.search(r"guest object preview (\S+) batches=(\d+) images=(\d+) size=(\S+) pose=off", log)
    require(marker and marker[1] == name, "No local model confirmation")
    require(int(marker[2]) == sum(len(m["primitives"]) for m in meta["meshes"]) and
            int(marker[3]) == len(meta.get("images", [])), "Wrong batches or materials")
    states = {int(t): tuple(map(float, pose)) for t, key, m, x, y, held, *pose in test["STATE"].findall(log)
              if key == name and m == mode}
    travel = math.dist(states[77][:3], states[200][:3])
    require(travel > 3 and abs(states[200][3]) > 5, "No motion or turn")
    require((states[200][1] == 0) == (kind == "ship"), "Wrong height")
    require("204 frames: update " in log and "quarantined" not in log and f"released {name}" in log,
            "Incomplete session")
    require(digest(path) == row["previewHash"], "Changed preview file")
    return dict(edition=region, model=row["Group"], batches=int(marker[2]), images=int(marker[3]),
                size=marker[4], travel=round(travel,3), turn=states[200][3], frames=204, wasm=wasm,
                screenshot=digest(folder/"end.png"))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("runtime", "cli", "data", "report", "output"):
        parser.add_argument(name, type=lambda s: Path(s).resolve(strict=True))
    parser.add_argument("--region", choices=test["REGIONS"])
    args = parser.parse_args()
    root = Path(tempfile.mkdtemp(prefix="link-play-",dir=args.output))
    print(root, flush=True)
    image = args.runtime.read_bytes()
    require(b"--guest-object-preview-support\0" in image and b"slyforge-guest-object-preview/1\0" in image,
            "Missing linked model support")
    rows = json.loads(args.report.read_bytes())
    summary = dict(runtime=digest(args.runtime), cases={})
    errors = []
    for region, rel in test["REGIONS"].items():
        if args.region and args.region != region:
            continue
        test["check_installation"](args.data / rel, region)
        games = [row for row in rows if row["Region"] == region and row["Kind"] in test["MODES"]]
        require(len(games)==6 and len({row["Id"] for row in games}) == 6 and
                sorted(row["Kind"] for row in games) == ["biplane"]*2+["rc-helicopter"]+["ship"]*3,
                "Expected three sailing and three flying models")
        for row in games:
            name = row["Id"]
            try:
                require(re.fullmatch(r"[a-z0-9-]+",name), "Invalid ID")
                summary["cases"][name] = replay(row, args, root/name)
                print("PASS",name, flush=True)
            except Exception as error:
                errors.append(name)
                summary["cases"][name] = dict(failure=str(error))
                print("FAIL",name,error,flush=True)
            (root/"result.json").write_text(json.dumps(summary,indent=2),encoding="utf-8")
    require(not errors, f"Failed {errors}")


if __name__ == "__main__":
    main()
