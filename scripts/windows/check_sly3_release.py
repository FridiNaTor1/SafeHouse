"""Check the game-only Windows release separately from the Studio bundle.

Run with --set-tag sly3-... for a new Studio bundle, then without options in CI.
Before publishing run with --artifacts DIR --commit SHA --assemble to build
the all-in-one ZIP and SHA256SUMS. Omit --assemble for read-only validation.
"""
import argparse
import hashlib
import re
import shutil
import zipfile
from pathlib import Path, PurePosixPath

ROOT = Path(__file__).resolve().parents[2]
SDK = ROOT / "downloads/slyforge-sdk"
SAMPLES = SDK / "samples"
MODS = {"canal-coupe": "Canal-Coupe-Garage", "canal-taxi": "Canal-Taxi",
        "jetpack": "Survey-Jetpack", "npc-arena": "NPC-Arena"}
GUIDES = [ROOT / "README.md", ROOT / "docs/SLY3-MODS.md", SDK / "README.md", SAMPLES / "README.md"]
GUIDES += [SAMPLES / slug / "README.md" for slug in MODS]
GUIDES.append(SDK / "Studio.md")
SDK_DOCS = ("NPCs.md", "Runtime-API.md", "API-CATALOG.json", "Headers.md", "Movement.md", "Lighting.md",
            "Garage-control.md", "Gadget-registration.md", "Hud-documents.md", "Mod-assets.md", "Mod-settings.md",
            "Levels.md", "Scene-objects.md", "Animation.md", "Materials.md", "Environment.md",
            "Gameplay.md", "Story.md", "Debugging.md", "Shaders.md", "Shader-preview.py")
URL = re.compile(r"https://github\.com/Mr-Shakos/SafeHouse/releases/(tag|download)/(sly3-[\w.-]+)(?:/([\w.-]+))?")
PORTABLE = "SafeHouse-Launcher-Windows-x86_64-Portable"
STUDIO = "SlyForge-Studio-1.0.0-Setup.exe"
INSTALLER = "SafeHouse-Launcher-Windows-x86_64-Setup.exe"
COMBINED = "SafeHouse-SlyForge-Windows-x86_64.zip"
KIT = "SlyForge-GuestKit-Windows-x86_64.zip"
EXAMPLES = "SlyForge-WASM-Samples.zip"


def require(ok, message):
    if not ok:
        raise SystemExit(message)


def campaign_tag(readme, progress):
    """Keep the game buttons and progress page on the same pair of binaries."""
    tags = set()
    for text in (readme, progress):
        downloads = set()
        for kind, tag, asset in URL.findall(text):
            if not tag.startswith("sly3-pal-usa-"):
                continue
            require(re.fullmatch(r"sly3-pal-usa-[0-9a-f]{7,40}", tag), f"Invalid campaign tag: {tag}")
            tags.add(tag)
            downloads.add((kind, asset))
        require(downloads == {("tag", ""), ("download", INSTALLER), ("download", PORTABLE + ".zip")},
                "Expected campaign release notes, installer and portable ZIP in README.md and progress.md")
    require(len(tags) == 1, f"Mixed campaign tags: {sorted(tags)}")
    return tags.pop()


def links(new_tag):
    campaign = campaign_tag((ROOT / "README.md").read_text(encoding="utf-8"),
                            (ROOT / "progress.md").read_text(encoding="utf-8"))
    for name in SDK_DOCS:
        # Git can check out the guide with CRLF while samples pin JSON to LF.
        require((SDK / "guide" / name).read_text(encoding="utf-8") ==
                (SAMPLES / "sdk" / name).read_text(encoding="utf-8"),
                f"SDK docs differ in samples/sdk and guide: {name}")
    tags, assets = set(), set()
    if new_tag:
        require(re.fullmatch(r"sly3-[a-z0-9][a-z0-9.-]*", new_tag) and
                not new_tag.startswith("sly3-pal-usa-"), "Invalid Sly 3 bundle tag")
    for path in GUIDES:
        original = path.read_bytes().decode("utf-8")
        text = original
        if new_tag:
            text = URL.sub(lambda m: m[0] if m[2] == campaign else m[0].replace(m[2], new_tag, 1), original)
        matches = [m for m in URL.finditer(text) if m[2] != campaign]
        require(matches, f"No Sly 3 download in {path}")
        for m in matches:
            tags.add(m[2])
            require(bool(m[3]) == (m[1] == "download"), f"Invalid link in {path}")
            if m[3]:
                assets.add(m[3])
        if text != original:
            path.write_bytes(text.encode("utf-8"))
    require(len(tags) == 1, f"Mixed Sly 3 release tags: {sorted(tags)}")
    expected = {INSTALLER, STUDIO, PORTABLE + ".zip", KIT, EXAMPLES, COMBINED}
    expected.update(f"{name}-{edition}.sly3mod" for name in MODS.values() for edition in ("PAL", "USA"))
    require(assets == expected, f"Unexpected or missing download links: {sorted(expected ^ assets)}")
    print(f"{tags.pop()} — {len(GUIDES)} guides, {len(assets)} downloads")
    return assets


def package_path(name):
    region = name.removesuffix(".sly3mod").rsplit("-", 1)[1]
    return f"Packages/{region}/{name}"


def assemble(folder, names):
    # Source archives keep distinct root folders, so extraction produces a
    # runnable app plus the same GuestKit and Samples layout as the small ZIPs.
    top = "SafeHouse-SlyForge/"
    seen = set()
    target = folder / COMBINED
    temp = target.with_suffix(".partial")
    with zipfile.ZipFile(temp, "w", zipfile.ZIP_DEFLATED, compresslevel=3) as bundle:
        for name in (PORTABLE + ".zip", KIT, EXAMPLES):
            with zipfile.ZipFile(folder / name) as source:
                for entry in source.infolist():
                    if entry.is_dir():
                        continue
                    path = PurePosixPath(entry.filename)
                    require(not path.is_absolute() and ".." not in path.parts and ":" not in entry.filename
                            and chr(92) not in entry.filename and str(path).casefold() not in seen,
                            f"Unsafe or duplicate path: {entry.filename}")
                    seen.add(str(path).casefold())
                    with source.open(entry) as src, bundle.open(top + str(path), "w") as dst:
                        shutil.copyfileobj(src, dst, 1024 * 1024)
        for name in sorted(names):
            if name.endswith(".sly3mod"):
                bundle.write(folder / name, top + package_path(name))
        bundle.write(folder / "SlyForge-124-API.csv", top + "SlyForge-124-API.csv")
        bundle.write(ROOT / "scripts/windows/START-HERE.md", top + "START-HERE.md")
    temp.replace(target)


def verify_checksums(files, manifest, write=False):
    expected = []
    for name, path in sorted(files.items()):
        digest = hashlib.sha256()
        with path.open("rb") as stream:
            for chunk in iter(lambda: stream.read(1024 * 1024), b""):
                digest.update(chunk)
        expected.append(f"{digest.hexdigest()}  {name}")
    if write:
        manifest.write_bytes(("\n".join(expected) + "\n").encode())
    sums = manifest.read_text(encoding="utf-8").splitlines()
    require(sorted(sums) == sorted(expected), "Missing, duplicate or stale SHA256SUMS entry")


def check_bundle(folder, commit, names, write=False, runtime_only=False):
    if runtime_only:
        names = names - {STUDIO}
    else:
        with (folder / STUDIO).open("rb") as setup:
            require(setup.read(2) == b"MZ", "Missing Studio installer executable")
    if write:
        assemble(folder, names)
    files = {p.name: p for p in folder.iterdir() if p.is_file() and p.name != "SHA256SUMS.txt"}
    names = names | {"SlyForge-124-API.csv"}
    require(names == files.keys(), f"Missing or unexpected packages: {sorted(names ^ files.keys())}")
    verify_checksums(files, folder / "SHA256SUMS.txt", write)
    with zipfile.ZipFile(files[PORTABLE + ".zip"]) as z:
        require(commit in z.read(PORTABLE + "/BUILD.txt").decode(), "Wrong portable build")
        for path in ("bin/Sly3-Release.exe", "bin/safehouse.exe", "bin/SlyForge/SlyForge.Cli.dll"):
            require(z.getinfo(PORTABLE + "/" + path).file_size > 0, f"Missing {path}")
        for path in GUIDES[:2]:
            require(z.read(PORTABLE + "/" + path.name) == path.read_bytes(), f"Stale {path.name}")
    with zipfile.ZipFile(files[KIT]) as kit, zipfile.ZipFile(files[EXAMPLES]) as samples:
        headers = ROOT / "tools/SlyForgeSDK/guest/include"
        for header in headers.rglob("*.h"):
            name = header.relative_to(headers).as_posix()
            require(kit.read("GuestKit/GuestSDK/include/" + name) == header.read_bytes() ==
                    samples.read("Samples/sdk/include/" + name), f"Header mismatch: {name}")
        for name in SDK_DOCS:
            require(samples.read("Samples/sdk/" + name) == (SAMPLES / "sdk" / name).read_bytes(),
                    f"Stale API documentation: {name}")
        for edition in ("PAL", "USA"):
            starter = f"jetpack/Survey Jetpack - {edition}.sly3mod"
            require(samples.read("Samples/" + starter) == (SAMPLES / starter).read_bytes(),
                    f"Missing or outdated ability starter for {edition}")
        for slug, title in MODS.items():
            for edition in ("PAL", "USA"):
                package, = (SAMPLES / slug / edition / "dist").glob("*.sly3mod")
                name = f"{title}-{edition}.sly3mod"
                require(files[name].read_bytes() == package.read_bytes() ==
                        samples.read("Samples/" + package.relative_to(SAMPLES).as_posix()), f"Mismatch: {name}")
    with zipfile.ZipFile(files[COMBINED]) as full:
        top = "SafeHouse-SlyForge/"
        members = {top + "START-HERE.md": (ROOT / "scripts/windows/START-HERE.md").read_bytes(),
                   top + "SlyForge-124-API.csv": files["SlyForge-124-API.csv"].read_bytes()}
        for name in names:
            if name.endswith(".sly3mod"):
                members[top + package_path(name)] = files[name].read_bytes()
        for path, data in members.items():
            require(full.read(path) == data, f"Stale combined file: {path}")
        expected_paths = set(members)
        for name in (PORTABLE + ".zip", KIT, EXAMPLES):
            with zipfile.ZipFile(files[name]) as part:
                for entry in part.infolist():
                    if not entry.is_dir():
                        path = top + entry.filename
                        expected_paths.add(path)
                        require(full.read(path) == part.read(entry), f"Combined archive differs at {path}")
        require(len(expected_paths) == len(full.namelist()) and expected_paths == set(full.namelist()),
                "Unexpected files in combined archive")
    print(f"Verified {len(files)} artifacts at {commit}")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--set-tag")
    parser.add_argument("--artifacts", type=Path)
    parser.add_argument("--commit")
    parser.add_argument("--assemble", action="store_true")
    parser.add_argument("--runtime-only", action="store_true",
                        help="Check the game and CLI staging directory before the Studio installer is added.")
    args = parser.parse_args()
    if bool(args.artifacts) != bool(args.commit) or (args.commit and not re.fullmatch("[0-9a-f]{40}", args.commit)):
        parser.error("Provide both --artifacts and --commit (full SHA) for release validation")
    if args.assemble and not args.artifacts:
        parser.error("--assemble needs --artifacts and --commit")
    downloads = links(args.set_tag)
    if args.artifacts:
        check_bundle(args.artifacts, args.commit, downloads, args.assemble, args.runtime_only)
