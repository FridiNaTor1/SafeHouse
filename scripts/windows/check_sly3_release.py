"""Keep the Sly 3 Windows, SDK and sample downloads on one release.

Run with --set-tag sly3-... for a new preview, then without options in CI.
Before publishing run with --artifacts DIR --commit SHA on the release folder.
"""
import argparse
import hashlib
import re
import zipfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
SDK = ROOT / "downloads/slyforge-sdk"
SAMPLES = SDK / "samples"
MODS = {"canal-coupe": "Canal-Coupe-Garage", "canal-taxi": "Canal-Taxi", "jetpack": "Survey-Jetpack"}
GUIDES = [ROOT / "README.md", ROOT / "docs/SLY3-MODS.md", SDK / "README.md", SAMPLES / "README.md"]
GUIDES += [SAMPLES / slug / "README.md" for slug in MODS]
URL = re.compile(r"https://github\.com/Mr-Shakos/SafeHouse/releases/(tag|download)/(sly3-[\w.-]+)(?:/([\w.-]+))?")
PORTABLE = "SafeHouse-Launcher-Windows-x86_64-Portable"
INSTALLER = "SafeHouse-Launcher-Windows-x86_64-Setup.exe"
KIT = "SlyForge-GuestKit-Windows-x86_64.zip"
EXAMPLES = "SlyForge-WASM-Samples.zip"


def require(ok, message):
    if not ok:
        raise SystemExit(message)


def links(new_tag):
    tags, assets = set(), set()
    if new_tag:
        require(re.fullmatch(r"sly3-[a-z0-9][a-z0-9.-]*", new_tag), "Invalid Sly 3 tag")
    for path in GUIDES:
        original = path.read_bytes().decode("utf-8")
        text = original
        if new_tag:
            text = URL.sub(lambda m: m[0].replace(m[2], new_tag, 1), original)
        matches = list(URL.finditer(text))
        require(matches, f"No Sly 3 download in {path}")
        for m in matches:
            tags.add(m[2])
            require(bool(m[3]) == (m[1] == "download"), f"Invalid link in {path}")
            if m[3]:
                assets.add(m[3])
        if text != original:
            path.write_bytes(text.encode("utf-8"))
    require(len(tags) == 1, f"Mixed Sly 3 release tags: {sorted(tags)}")
    expected = {INSTALLER, PORTABLE + ".zip", KIT, EXAMPLES}
    expected.update(f"{name}-{edition}.sly3mod" for name in MODS.values() for edition in ("PAL", "USA"))
    require(assets == expected, f"Unexpected or missing download links: {sorted(expected ^ assets)}")
    print(f"{tags.pop()} — {len(GUIDES)} guides, {len(assets)} downloads")
    return assets


def check_bundle(folder, commit, names):
    files = {p.name: p for p in folder.iterdir() if p.is_file() and p.name != "SHA256SUMS.txt"}
    require(names <= files.keys(), f"Missing packages: {sorted(names - files.keys())}")
    expected = []
    for name, path in sorted(files.items()):
        digest = hashlib.sha256()
        with path.open("rb") as stream:
            for chunk in iter(lambda: stream.read(1024 * 1024), b""):
                digest.update(chunk)
        expected.append(f"{digest.hexdigest()}  {name}")
    sums = (folder / "SHA256SUMS.txt").read_text(encoding="utf-8").splitlines()
    require(sorted(sums) == expected, "Missing, duplicate or stale SHA256SUMS entry")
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
        for name in ("Runtime-API.md", "API-CATALOG.json"):
            require(samples.read("Samples/sdk/" + name) == (SDK / "guide" / name).read_bytes(),
                    f"Stale API documentation: {name}")
        for slug, title in MODS.items():
            for edition in ("PAL", "USA"):
                package, = (SAMPLES / slug / edition / "dist").glob("*.sly3mod")
                name = f"{title}-{edition}.sly3mod"
                require(files[name].read_bytes() == package.read_bytes() ==
                        samples.read("Samples/" + package.relative_to(SAMPLES).as_posix()), f"Mismatch: {name}")
    print(f"Verified {len(files)} artifacts at {commit}")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--set-tag")
    parser.add_argument("--artifacts", type=Path)
    parser.add_argument("--commit")
    args = parser.parse_args()
    if bool(args.artifacts) != bool(args.commit) or (args.commit and not re.fullmatch("[0-9a-f]{40}", args.commit)):
        parser.error("Provide both --artifacts and --commit (full SHA) for release validation")
    downloads = links(args.set_tag)
    if args.artifacts:
        check_bundle(args.artifacts, args.commit, downloads)
