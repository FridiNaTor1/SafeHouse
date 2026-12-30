"""End-to-end tests for the portable CLI. Only uses private temporary workspaces."""
import argparse
import hashlib
import json
from pathlib import Path
import subprocess
import tempfile
import zipfile


def run(cli, *args, failure=None):
    command = ["dotnet", cli] if cli.suffix == ".dll" else [cli]
    result = subprocess.run([*command, *args], text=True, capture_output=True, timeout=300)
    if failure:
        if result.returncode == 0 or failure not in result.stderr:
            raise AssertionError(f"Expected {failure!r} from {args!r}\n{result.stderr}")
        return
    if result.returncode:
        raise AssertionError(f"{args!r} failed\n{result.stderr}")
    return json.loads(result.stdout)


def main(cli, root):
    pal, usa = "Europe", "USA"
    project = root / "Dual guest" / "Lighthouse.slyn"
    package = root / "Lighthouse.sly3mod"
    creation = run(cli, "new", project, "--template", "c", "--author", "Portable test")
    assert creation["regions"] == [pal, usa]
    result = run(cli, "build", project, "--region", "both", "--target", "ubuntu", "-o", package)
    assert result["regions"] == [pal, usa] and result["runtimeTested"] is False
    assert hashlib.sha256(package.read_bytes()).hexdigest().upper() == result["sha256"]
    assert run(cli, "check", package, "--target", "steamdeck")["digest"] == result["digest"]
    run(cli, "check", package, "--family", "vehicle", failure="got standalone")
    targets = run(cli, "targets")
    known = {"windows-x64", "windows-arm64", "macos-x64", "macos-arm64", "linux-x64",
             "linux-arm64", "steamdeck", "android-arm64", "android-x64", "ios-arm64", "switch", "switch2"}
    assert {t["name"] for t in targets} == known
    gate = {"windows-x64", "linux-x64", "linux-arm64", "steamdeck"}
    assert {t["name"] for t in targets if t["baselineGuestHost"]} == gate
    assert {t["name"] for t in targets if t["baselineDefault"]} == gate - {"linux-arm64"}
    for t in targets:
        assert t["baselineRevision"] == "504bc81" and not t["deviceTested"]
        assert t["requiresUpdatedV3Host"] == (t["name"] not in gate)
    for target in ("windows-arm64", "macos-x86_64", "macos-arm64", "android", "switch", "switch2", "ios"):
        report = run(cli, "inspect", package, "--target", target)
        assert report["digest"] == result["digest"] and report["target"]["requiresUpdatedV3Host"]
        assert not report["runtimeTested"] and report["target"]["requirement"] in report["notes"]
        run(cli, "check", package, "--target", target, "--host", "504bc81", failure="guest host")
    assert run(cli, "check", package, "--target", "linux-arm64", "--host", "504bc81")["host"] == "504bc81"
    run(cli, "check", package, "--host", "504bc81", failure="one named")
    run(cli, "check", package, "--target", "windows", "--host", "unknown", failure="504bc81")
    run(cli, "check", package, "--target", "unknown", failure="Unknown target")
    for target in ("all", "win-arm64", "osx-x64", "osx-arm64"):
        out = root / (target + ".sly3mod")
        rebuilt = run(cli, "build", project, "--target", target, "-o", out)
        assert out.read_bytes() == package.read_bytes() and rebuilt["digest"] == result["digest"]
        if target == "all":
            assert rebuilt["targets"] == targets
    print("PASS architecture advice, explicit legacy host check and byte-identical exports", flush=True)
    with zipfile.ZipFile(package) as archive:
        assert set(archive.namelist()) == {"mod.json", "binaries/main.wasm"}
        info = json.loads(archive.read("mod.json"))
        assert info["game"] == "sly3" and info["format_version"] == 3
        assert archive.read("binaries/main.wasm").startswith(b"\x00asm")
    print("PASS dual-region C build and target/family checks", flush=True)

    copy = root / "Copy" / "Extracted.slyn"
    run(cli, "extract", project, copy)
    assert run(cli, "check", copy)["digest"] == result["digest"]
    run(cli, "extract", project, copy, failure="unused folder")
    src = copy.parent / "src" / "main.c"
    with src.open("a", encoding="utf-8") as file:
        file.write("\n// Sync test\n")
    run(cli, "sync", copy)
    with zipfile.ZipFile(copy) as archive:
        assert archive.read("src/main.c") == src.read_bytes()
    with src.open("a", encoding="utf-8") as file:
        file.write('\n#error PORTABLE_TEST_LOOSE_SOURCE\n')
    run(cli, "build", copy, "--replace", "-o", package, failure="PORTABLE_TEST_LOOSE_SOURCE")
    assert hashlib.sha256(package.read_bytes()).hexdigest().upper() == result["sha256"]
    assert run(cli, "check", copy, "--snapshot")["digest"] == result["digest"]
    print("PASS extraction, checkout, sync, snapshot and failed publication", flush=True)

    patched = root / "Patched.slyn"
    patched.write_bytes(project.read_bytes())
    # A minimal, synthetic object edit isolates the package region constraint.
    prefix = "editor/native-worlds/Europe/003/"
    with zipfile.ZipFile(patched, "a") as archive:
        archive.writestr(prefix + "mod.json", json.dumps({
            "format": "safehouse-mod", "format_version": 1, "game": "sly3", "files_format": 3,
            "regions": [pal], "worlds": [{"record": 3, "path": "Worlds/test/test.world.json",
                                          "fnv64": "0123456789abcdef"}]
        }))
        archive.writestr(prefix + "files/Worlds/test/World/001 Demo/Objects.bin", b"\x00\x00")
    out = root / "Patched.sly3mod"
    built = run(cli, "build", patched, "-o", out)
    assert built["regions"] == [pal] and built["levelParts"] == 1
    run(cli, "check", out, "--region", "both", failure="Effective package regions")
    print("PASS level edit constrains the effective region", flush=True)

    projects = []
    for edition in ("PAL", "USA"):
        path = root / edition / "One.slyn"
        run(cli, "new", path, "--region", edition, "--author", "Portable test")
        projects.append(path)
    combined = root / "One.sly3mod"
    merge = run(cli, "combine", *projects, "-o", combined)
    assert merge["merged"] and merge["regions"] == [pal, usa]
    # A changed release version also checks metadata equality without relying on optimization.
    manifest = projects[1].parent / "manifest.json"
    changed = json.loads(manifest.read_text())
    changed["version"] = "2.0.0"
    manifest.write_text(json.dumps(changed))
    run(cli, "combine", *projects, "-o", combined, "--replace", failure="Region payloads differ")
    assert hashlib.sha256(combined.read_bytes()).hexdigest().upper() == merge["sha256"]
    print("PASS C++ pair comparison and rejection of incompatible regions", flush=True)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("cli", type=Path, help="Path to SlyForge.Portable, .exe, or .dll")
    args = parser.parse_args()
    with tempfile.TemporaryDirectory(prefix="slyforge-portable-test-") as directory:
        main(args.cli.resolve(strict=True), Path(directory))
