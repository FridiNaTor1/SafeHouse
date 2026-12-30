"""Static checks for a SlyForge universal sample tree. No compiler, CLI, or game.

Usage: python -B verify_universal.py REPO [--overlay STAGE] [--rev REVISION]
The overlay can be omitted once the downloads have been committed.
"""
import argparse
import hashlib
import io
import json
from pathlib import Path
import posixpath
import re
import subprocess
from urllib.parse import unquote
import zipfile


SDK = "downloads/slyforge-sdk/"
UNIVERSAL = SDK + "universal/"
NATIVE = "tools/SlyForgeSDK/native/SlySdk.Native/"
ASTRA = SDK + "samples/astra-jetpack-pro/"
BOTH = ["Europe", "USA"]


def require(ok, name):
    if not ok:
        raise ValueError(name)


def digest(data):
    return hashlib.sha256(data).hexdigest()


def read_archive(data, name):
    files = {}
    seen = set()
    with zipfile.ZipFile(io.BytesIO(data)) as z:
        require(not z.comment and len(z.infolist()) <= 128 and
                sum(item.file_size for item in z.infolist()) <= 16 * 1024 * 1024, name)
        for item in z.infolist():
            part = item.filename
            require(item.orig_filename == part and part.isascii() and all(p and p == p.strip(" .") for p in part.split("/"))
                    and not re.search(r'[:\\<>|"?*\x00-\x1f]', part), name + " archive path")
            require(part.casefold() not in seen and not item.comment and not item.extra and
                    ((item.external_attr >> 16) & 0xf000) in (0, 0x8000) and item.flag_bits & 1 == 0,
                    name + " archive entry")
            require(item.compress_type == zipfile.ZIP_STORED or
                    (name.endswith(".slyn") and item.compress_type == zipfile.ZIP_DEFLATED),
                    name + " compression")
            seen.add(part.casefold())
            files[part] = z.read(item)
    return files


def validate_pair(folder, title, source, package):
    project = json.loads(source["mod.json"])
    mod = json.loads(package["mod.json"])
    guest = json.loads(source["manifest.json"])
    mid = "outback-survey-jetpack" if folder == "jetpack" else folder
    require(project["id"] == mod["id"] == guest["id"] == mid and
            project["workspace"] == "slyforge.guest/1" and project["changes"] == [] and
            mod["format"] == "safehouse-mod" and mod["format_version"] == 3 and
            mod["game"] == project["game"] == "sly3" and project["regions"] == mod["regions"] == BOTH,
            title + " dual-region guest")
    require("src/main.cpp" in source and "levelParts" not in mod and "atmospheres" not in mod and
            not ({"level.write", "world.read"} & set(mod["permissions"])), title + " scope")
    require(all(mod[k] == project[k] for k in ("author", "name", "description", "version")) and
            all(mod[k] == v for k, v in guest.items()), title + " guest manifest")
    assets = {k for k in source if k.startswith("files/")}
    require(guest["runtime"]["entrypoint"] == "binaries/main.wasm" and
            package["binaries/main.wasm"].startswith(b"\0asm\1\0\0\0"), title + " module")
    if folder == "pip-vs-cinder":
        permissions = set(guest["permissions"])
        require(guest["runtime"]["abi"] == "0.1" and
                {"ui.draw", "ui.input", "camera.write", "physics.read", "gameplay.write"} <= permissions and
                not permissions & {"save.read", "save.write", "player.write"} and
                assets == {"files/assets/mod/" + name + ".glb" for name in ("pip", "cinder", "sly-arena-v1")},
                title + " portable arena")
        headers = {"include/duel.h", "include/hud.h"}
    elif folder == "npc-arena":
        require(guest["runtime"]["abi"] == "0.1" and
                assets == {"files/assets/mod/pip.glb", "files/assets/mod/cinder.glb"}, title + " NPCs")
        headers = {"include/npc.h", "include/boss.h"}
    else:
        role = "vehicle" if folder.startswith("canal-") else "ability"
        require(project["guestBehavior"] == guest["runtime"]["behavior"] == role and
                project["policyVersion"] == 2 and guest["runtime"]["abi"] == "behavior.2", title + " role")
        headers = {"include/behavior.h"}
        if role == "vehicle":
            expected = {"files/vehicles.json", "files/assets/models/vehicles/body.glb"}
        else:
            expected = {"files/Gadgets/Definitions/" + mid + "/" + n for n in
                        ["Audio/limit.wav", "Audio/start.wav", "Audio/stop.wav", "Models/attachment.glb", "ability.json"]}
        require(assets == expected, title + " assets")
    require(all(source[n] == package[n] for n in assets), title + " matching assets")
    contents = assets | {"mod.json", "binaries/main.wasm"}
    expected_source = assets | headers | {"mod.json", "src/main.cpp", "manifest.json"}
    if folder == "astra-jetpack-pro":
        expected_source.update({"editor/jetpack/source.glb", "editor/jetpack/recipe.json", "include/jetpack_design.hpp"})
    if "cover" in project:
        contents.add("cover.png")
        cover = project["cover"]
        require(cover == "assets/project/cover-" + digest(package["cover.png"]) + ".png"
                and source[cover] == package["cover.png"], title + " cover")
        expected_source.update({cover, "editor/session.json"})
        session = json.loads(source["editor/session.json"])
        require(session["projectId"] == project["projectGuid"], title + " project identity")
        for item in session["files"]:
            require(item["sha256"].lower() == digest(source[item["path"]]), title + " revision " + item["path"])
    require(set(package) == contents and set(source) == expected_source, title + " archive allowlist")
    return project


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("repo", type=Path)
    parser.add_argument("--rev", default="HEAD")
    parser.add_argument("--overlay", type=Path)
    args = parser.parse_args()
    require(re.fullmatch(r"[a-zA-Z0-9][a-zA-Z0-9._/-]*", args.rev), "revision")

    def git(*params):
        return subprocess.check_output(["git", "-C", str(args.repo), *params])

    tracked = set(git("ls-tree", "-r", "--name-only", args.rev).decode().splitlines())
    staged = {}
    if args.overlay:
        for path in args.overlay.rglob("*"):
            require(not path.is_symlink() and path.resolve().is_relative_to(args.overlay.resolve()), "overlay path")
            if path.is_file():
                key = path.relative_to(args.overlay).as_posix()
                require(key.startswith(UNIVERSAL) and key not in tracked, key)
                staged[key] = path.read_bytes()
    names = tracked | set(staged)

    def read(key):
        require(key in names, key)
        return staged[key] if key in staged else git("show", args.rev + ":" + key)

    covered = set()
    checksums = UNIVERSAL + "SHA256SUMS.txt"
    for line in read(checksums).decode("utf8").splitlines():
        checksum, rel = line.split("  ", 1)
        key = SDK + rel
        require(key.startswith((UNIVERSAL, ASTRA)) and key not in covered and ".." not in rel.split("/") and
                digest(read(key)) == checksum, "SHA-256 " + key)
        covered.add(key)
    require({n for n in names if n.startswith(UNIVERSAL)} == {n for n in covered if n.startswith(UNIVERSAL)} |
            {checksums}, "exact file coverage")
    links = 0
    for f in covered:
        if not f.endswith(".md"):
            continue
        for href in re.findall(r"\]\(([^)]+)\)", read(f).decode("utf8")):
            if href.startswith("https://"):
                continue
            target = posixpath.normpath(posixpath.join(posixpath.dirname(f), unquote(href)))
            require(target in names or any(k.startswith(target + "/") for k in names), target)
            links += 1
    choices = re.findall(r'yield return \(new\("([^"]+)", "([^"]+)", edition\)', read(
        NATIVE + "MainWindow.GameSamples.cs").decode("utf8"))
    require(len(choices) == len(set(choices)) == 5, "Studio starter choices")
    for folder, title in choices + [("astra-jetpack-pro", "Astra Jetpack Pro")]:
        pro = folder == "astra-jetpack-pro"
        home = ASTRA if pro else UNIVERSAL + "Samples/" + folder + "/"
        sln = title + ".slyn"
        package = ("outback-survey-jetpack" if folder == "jetpack" else folder) + ".sly3mod"
        package_path = (ASTRA + "dist/" if pro else UNIVERSAL + "Packages/") + package
        require(home + sln in covered and package_path in covered, title + " coverage")
        source = read_archive(read(home + sln), sln)
        mod = read_archive(read(package_path), package)
        spec = validate_pair(folder, title, source, mod)
        marker = json.loads(read(home + "slyforge.project.json"))
        require(marker == {"schema": spec["workspace"], "projectGuid": spec["projectGuid"], "project": sln}, title)
        for filename, data in source.items():
            if filename == "mod.json" or filename.startswith("editor/"):
                continue
            loose = home + filename
            if filename == spec.get("cover") and loose not in names:
                loose = home + "cover.png"
            require(loose in covered and read(loose) == data, loose)
        # The duel has only ever shipped as one editable PAL + USA project.
        if folder == "pip-vs-cinder":
            for robot in ("pip", "cinder"):
                key = "files/assets/mod/" + robot + ".glb"
                require(source[key] == read(UNIVERSAL + "Samples/npc-arena/" + key), title + " original " + robot)
        elif not pro:
            for region, edition in zip(BOTH, ["PAL", "USA"]):
                legacy = SDK + "samples/" + folder + "/" + edition + "/"
                for name, content in ((sln, source), ("dist/" + package, mod)):
                    old = read_archive(read(legacy + name), name)
                    require(json.loads(old["mod.json"])["regions"] == [region], legacy + name)
                    for key, data in content.items():
                        if key in {"mod.json", "editor/session.json", "cover.png", spec.get("cover")}:
                            continue
                        require(old[key] == data, legacy + key)
        print("PASS", title, "Europe + USA")
    print("PASS", len(covered), "file hashes and", links, "repository links")


if __name__ == "__main__":
    main()
