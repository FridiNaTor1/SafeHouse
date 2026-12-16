"""Run against a built Guest Kit and the editable samples tree, in temporary folders."""
import argparse
import hashlib
import json
from pathlib import Path
import subprocess
import tempfile
import zipfile


def check(cli, samples, root):
    def run(*args, reject=False):
        result = subprocess.run([cli, *args], capture_output=True, timeout=90, encoding="utf-8")
        if reject:
            if result.returncode != 1 or not result.stderr.strip():
                raise AssertionError(f"Expected rejection of {args}: {result}")
        elif result.returncode != 0:
            raise AssertionError(f"{args}: {result.stderr}")
        return result.stdout

    for folder, action, kind, wrong in [
        ("jetpack", "ability", "jetpack", "vehicle"),
        ("canal-coupe", "vehicle", "coupe", "ability"),
    ]:
        for edition, region in [("PAL", "Europe"), ("USA", "USA")]:
            original, = (samples / folder / edition / "dist").glob("*.sly3mod")
            before = hashlib.sha256(original.read_bytes()).digest()
            work = root / folder / edition
            project = work / "Sample Test.slyn"
            run("new", wrong, original, work / "wrong" / "Wrong.slyn", reject=True)
            assert not (work / "wrong" / "Wrong.slyn").exists()
            run("new", action, original, project)
            source = work / "src" / "main.cpp"
            assert source.is_file() and (work / "include" / "behavior.h").is_file()
            # Prove this is editable C++ rather than a copy of the input module.
            text = source.read_bytes()
            source.write_bytes(text + b"\n#error EDITABLE_SOURCE_CHECK\n")
            run("build", project, reject=True)
            source.write_bytes(text)
            run("build", project)
            package, = (work / "dist").glob("*.sly3mod")
            meta = json.loads(run("library", "inspect", package, root / "empty"))
            assert meta["Id"] == "sample-test" and meta["Kind"] == kind
            assert meta["Regions"] == [region] and meta["Abi"] == "behavior.2"
            assert not meta["Enabled"] and not meta["Diagnostics"]
            with zipfile.ZipFile(original) as src, zipfile.ZipFile(package) as dst:
                models = [src.read(p) for p in src.namelist() if p.endswith(".glb")]
                assert len(models) == 1
                assert models == [dst.read(p) for p in dst.namelist() if p.endswith(".glb")]
            assert hashlib.sha256(original.read_bytes()).digest() == before
            print(f"PASS {folder} {edition} role, source, compile, region and model")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("cli", type=Path)
    parser.add_argument("samples", type=Path)
    args = parser.parse_args()
    with tempfile.TemporaryDirectory(prefix="slyforge-templates-") as scratch:
        check(args.cli.resolve(), args.samples.resolve(), Path(scratch))
