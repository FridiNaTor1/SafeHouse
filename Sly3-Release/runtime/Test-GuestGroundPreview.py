"""Replay a private road preview, then optionally compare the same unaltered mod.

Pass runtime, CLI, installation root, a trusted WPF game-samples.json (original
test meshes) or linked.json (local previews), and a private evidence directory.
"""
import argparse
import hashlib
import json
import math
from pathlib import Path
import re
import runpy
import tempfile
from zipfile import ZipFile

fixture = runpy.run_path(str(Path(__file__).with_name("Test-GuestObjectPreview.py")))
base = fixture["base"]
execute, require, digest = (base[k] for k in ("execute", "require", "digest"))
OPTION, NAME = fixture["OPTION"], fixture["NAME"]
FRAMES = 1140
SHOTS = [480, 570, 660, 780, 870, 1010, 1070, 1120]
STEPS = {"rc-car": "LX=255@515+39,LY=201@515+24",
         "dump-truck": "LX=255@515+56,LY=220@515+19,LY=0@555+23"}
ROAD = re.compile(r"vehicle appearance: (\S+) frame (\d+) xyz (\S+) (\S+) (\S+) "
                  r"steering (\S+) roll (\S+) controlled ([01])")
GEOMETRY = re.compile(r"guest ground preview (\S+) meshes=(\d+) batches=(\d+) images=(\d+) "
                      r"triangles=(\d+) source=(\S+) size=(\S+) ground=(\S+) scale=(\S+) pose=off")
DRAW = re.compile(r"guest ground draw: frame=(\d+) key=(\S+) batches=(\d+) stock=hidden")


def verify(folder, log, row, region, preview):
    owner = row["Id"]
    require(("disc: Europe " in log) == (region == "Europe") and "native test floor ready" in log
            and log.count("vehicle guest initialized") == 1 and f"released {owner}" in log
            and f"{FRAMES} frames: update" in log and "guest stopped, HUD 0 bytes" in log
            and not any(s in log for s in ("quarantined", "guest rejected", "shutdown failed", "mod sea:")),
            f"{folder} incomplete replay or wrong region")
    parked = re.findall(r"vehicle spawn: (\S+) parked oid=(\d+)", log)
    entered = re.findall(r"vehicle spawn: entered oid=(\d+), driver=(\d+)", log)
    exited = re.findall(r"vehicle spawn: exited oid=(\d+), restored=(\d+), parked=1", log)
    gone = re.findall(r"vehicle spawn: (\S+) despawned oid=(\d+)", log)
    require(len(entered) == 1 and entered == exited and parked == gone == [(owner, entered[0][0])],
            "Unexpected vehicle lifecycle")
    oid, driver = entered[0]
    parts, = re.findall(rf"vehicle driver: matched actor={driver} .* render parts=(\d+)", log)
    require((int(parts) == 0) == preview, "Driver visibility did not match the preview mode")
    player = {int(t): tuple(map(float, xyz)) for t, *xyz in
              re.findall(rf"drawmat (\d+) oid {driver}: (\S+) (\S+) (\S+) x ", log)}
    walked = math.dist(player[1070], player[1120])
    require(walked > 50, "No walking after exit")
    records = ROAD.findall(log)
    frames = [int(p[1]) for p in records]
    require(frames == list(range(480, FRAMES, 30)) and all(p[0] == owner for p in records),
            "Expected one appearance per sampled frame")
    states = {int(p[1]): tuple(map(float, p[2:])) for p in records}
    cameras = {int(t): tuple(map(float, xyz)) for t, *xyz in base["CAMERA"].findall(log)}
    require(all(math.isfinite(v) for record in [*states.values(), *cameras.values()] for v in record),
            "Invalid transform")
    require(len(cameras) == FRAMES and states[480][-1] == states[1050][-1] == 0
            and all(states[t][-1] == 1 for t in (690, 720, 750, 780, 810, 900)),
            "Incomplete camera trace or control did not transfer")
    distance = math.dist(states[690][:3], states[810][:3])
    camera = math.dist(cameras[690][:3], cameras[810][:3])
    require(distance > 100 and camera > 100 and abs(states[750][3]) > .03 and states[690][3] == 0,
            "Expected throttle, camera travel and steering")
    images = {p.name: digest(p) for p in folder.glob("*.png")}
    require("end.png" in images and len(images) == len(SHOTS)+1 and len(set(images.values())) >= len(SHOTS),
            "Missing driving screenshots")
    result = dict(oid=int(oid), parked=len(parked), entered=len(entered), exited=len(exited), despawned=len(gone),
                  driver=int(driver), driverRenderParts=int(parts), walkedAfterExitCm=round(walked, 2),
                  sampledFrames=frames, steering=states[750][3], travelCm=round(distance, 2),
                  cameraTravelCm=round(camera, 2), screenshots=images)
    poses = base["PART"].findall(log)
    if preview:
        (key, meshes, batches, textures, triangles, raw, size, ground, scale), = GEOMETRY.findall(log)
        source = list(map(float, raw.split(",")))
        fitted = list(map(float, size.split(",")))
        require(key == owner and int(meshes) == int(batches) > 0 and int(triangles) > 0 and not poses
                and len(source) == len(fitted) == 3 and all(s > 0 for s in source + fitted)
                and all(math.isclose(x*float(scale), y, abs_tol=.001) for x, y in zip(source, fitted))
                and math.isfinite(float(ground)), "Bad static model size, pose or ownership")
        require(DRAW.findall(log) == [(str(t), owner, batches) for t in frames]
                and log.count("bound ") >= 1 and "with static ground preview" in log
                and "and wheel XFs" not in log, "Expected only the private rigid model")
        if not row.get("preview"):
            require((int(meshes), int(textures), int(triangles)) == (160, 12, 1920)
                    and (float(scale) > 1) == (row["Kind"] == "rc-car"), "Unexpected original fixture")
        result.update(meshes=int(meshes), batches=int(batches), images=int(textures), triangles=int(triangles),
                      sourceMeters=source, fittedMeters=fitted, groundMeters=float(ground), scale=float(scale),
                      stockHiddenSamples=len(frames), poseSamples=0)
    else:
        require("guest ground" not in log and "and wheel XFs" in log and poses
                and all(p[1] == owner and int(p[4]) and abs(float(p[5])) < .02 for p in poses)
                and max(float(p[6]) for p in poses) > .1, "Missing original actuator or wheels")
        result.update(poseSamples=len(poses))
    return result, states, cameras


def replay(args, root, row, region, negative):
    owner, kind = row["Id"], row["Kind"]
    package = Path(row["Package"]).resolve(strict=True)
    require(digest(package) == row["Sha256"].upper(), "WPF package changed")
    info = json.loads(execute(root, "inspect", args.cli, "library", "inspect", package))
    require(info["Id"] == owner and info["Abi"] == "behavior.2"
            and info["Permissions"] == ["runtime.basic", "behavior.vehicle", "hud.panel", "ui.menu"],
            "Unexpected vehicle package or permissions")
    asset = "files/assets/models/vehicles/body.glb"
    with ZipFile(package) as archive:
        embedded = archive.read(asset)
        body = hashlib.sha256(embedded).hexdigest().upper()
        wasm = hashlib.sha256(archive.read("binaries/main.wasm")).hexdigest().upper()
    if row.get("preview"):
        local = Path(row["preview"]).resolve(strict=True)
        # A linked package adds reference metadata to the JSON chunk. Its
        # binary chunk must still be exactly the original SDK fallback.
        fallback = package.parent.parent / asset
        def binary(glb):
            start = 20 + int.from_bytes(glb[12:16], "little")
            require(glb[start+4:start+8] == b"BIN\0", "Missing GLB binary chunk")
            return glb[start:]
        require(digest(local) == row["previewHash"].upper() and digest(fallback) == row["packageHash"].upper()
                and body != digest(local) and binary(embedded) == binary(fallback.read_bytes()),
                "Unexpected WPF preview or package")
        model = local.read_bytes()
    else:
        model = fixture["model"](12, 32, .05 if kind == "rc-car" else .65)
    signature = hashlib.sha256(model).hexdigest().upper()
    keys = (f"L3@460+3,R3@460+3,CROSS@470+2,{STEPS[kind]},TRIANGLE@583+2,"
            "CROSS@720+83,LX=210@743+29,SQUARE@820+104,TRIANGLE@928+2,LX=255@1050+35")
    evidence = dict(owner=owner, packageSha256=digest(package), bodySha256=body, wasmSha256=wasm,
                    previewSha256=signature, input=keys, rejectedCases=0)
    for mode in (["preview", "baseline"] if args.baseline else ["preview"]):
        folder = root / mode
        guest, profile = folder / "Guest", folder / "Profile"
        guest.mkdir(parents=True)
        (profile / "Mods").mkdir(parents=True)
        execute(folder, "install", args.cli, "library", "install", guest, package, info["Digest"])
        execute(folder, "enable", args.cli, "library", "enable", guest, owner, info["Digest"])
        command = [args.runtime, "--data-dir", args.data / base["REGIONS"][region], "--user-dir", profile,
                   "--mods", profile / "Mods", "--no-mod-packages", "--mod-test-world",
                   "--guest-library", guest, "--guest-required", owner, "--headless", "--fixed-dt",
                   "--renderer", "opengl", "--size", "960x540"]
        if negative and mode == "preview":
            fixture["negatives"](folder, command, "ground")
            log = execute(folder, "without-preview", *command, "--guest-object", "ground", "--frames", 3, expected=2)
            require("ground requires --guest-object-preview" in log, "Missing mesh was not rejected")
            evidence["rejectedCases"] = 12
        path = profile / NAME
        if mode == "preview":
            command.extend(["--guest-object", "ground", OPTION, path])
            path.write_bytes(model)
        try:
            log = execute(folder, "game", *command, "--frames", FRAMES, "--press", keys, "--screenshot", "end.png",
                          extra_env=dict(SLY3_VEHICLE_SPAWN_TRACE="1", SLY3_VEHICLE_APPEARANCE_TRACE="1",
                                         SLY3_PART_POSE_TRACE="1", SLY3_DRAWMATPRINT="24",
                                         SLY2N_SHOTAT=",".join(map(str, SHOTS)), SLY2N_RENDERALL="1"))
            require(mode != "preview" or digest(path) == signature, "Preview changed")
        finally:
            if mode == "preview" and row.get("preview"):
                path.unlink(missing_ok=True)
        require(digest(package) == row["Sha256"].upper()
                and not any(digest(p) == signature for p in guest.rglob("*.glb")), "Preview entered mod library")
        result, states, cameras = verify(folder, log, row, region, mode == "preview")
        evidence[mode] = result
        if mode == "preview":
            original_states, original_cameras = states, cameras
        else:
            require(states == original_states and cameras == original_cameras,
                    "Preview changed driving or the camera")
            changed = [p for p, value in evidence["preview"]["screenshots"].items()
                       if result["screenshots"][p] != value]
            require(all(any(p.startswith(f"frame_{t:06d}_") for p in changed) for t in SHOTS[:5]),
                    "Unchanged parked or driving images")
            evidence.update(identicalDrivingSamples=len(states), identicalCameraSamples=len(cameras),
                            changedScreenshots=changed)
    return evidence


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("runtime", "cli", "data", "samples", "output"):
        parser.add_argument(name, type=lambda s: Path(s).resolve(strict=True))
    parser.add_argument("--regions", nargs="+", choices=base["REGIONS"], default=["USA", "Europe"])
    parser.add_argument("--kinds", nargs="+", choices=STEPS, default=list(STEPS))
    parser.add_argument("--positive-only", action="store_true")
    parser.add_argument("--baseline", action="store_true")
    args = parser.parse_args()
    root = Path(tempfile.mkdtemp(prefix="ground-preview-", dir=args.output))
    print(root, flush=True)
    version = "slyforge-guest-ground-preview/1"
    host = args.runtime.read_bytes()
    require(b"--guest-ground-preview-support\0" in host and (version + "\0").encode() in host,
            "Ground preview absent. The runtime has not been started.")
    del host
    require(execute(root, "probe", args.runtime, "--guest-ground-preview-support").strip() == version,
            "Unsupported runtime")
    summary = dict(runtimeSha256=digest(args.runtime), cliSha256=digest(args.cli),
                   samples=str(args.samples), installations={}, cases={})
    rows = json.loads(args.samples.read_bytes())
    for region in args.regions:
        summary["installations"][region] = base["check_installation"](args.data / base["REGIONS"][region], region)
        for kind in args.kinds:
            matches = [r for r in rows if r.get("Kind") == kind and r.get("Region", region) == region]
            require(matches, f"No sample for {kind} {region}")
            for i, row in enumerate(matches):
                label = f"{kind}-{region}-{i}"
                folder = root / label
                folder.mkdir()
                print("RUN", label, flush=True)
                result = replay(args, folder, row, region, not args.positive_only and not summary["cases"])
                summary["cases"][label] = result
                (root / "results.json").write_text(json.dumps(summary, indent=2))
                print("PASS", label, flush=True)
    require(summary["runtimeSha256"] == digest(args.runtime), "Runtime changed during replay")


if __name__ == "__main__":
    main()
