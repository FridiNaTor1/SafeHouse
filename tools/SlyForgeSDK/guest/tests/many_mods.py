"""Verify Windows package import, approvals and independent canvases across CLI restarts.

python -B many_mods.py SlyForge.Cli.exe SCRATCH [--large]
Creates only a fresh directory beneath SCRATCH. Its staged Mods library contains
17 approved, independent UI modules for a follow-up native Test World replay.
Use --large for a second profile with 129 individually validated test packages.
"""
import argparse
from concurrent.futures import ThreadPoolExecutor
import json
import os
from pathlib import Path
import shutil
import subprocess
import tempfile
import zipfile


CANVAS = r"""
#include <sly/sdk.h>
#include <sly/ui.h>
int sly_mod_init() { return SLY_OK; }
void sly_mod_shutdown() {}
void sly_mod_update(float) {
    using namespace slyforge::ui;
    static Canvas canvas;
    canvas.reset(false);
    if (!canvas.label(72, 72, 256, 20, "Canvas") || submit(canvas) != SLY_OK) __builtin_trap();
}
"""


def main(cli, scratch, large):
    root = Path(tempfile.mkdtemp(prefix="many-mods-", dir=scratch))
    print(root, flush=True)
    env = {k: v for k, v in os.environ.items() if not k.startswith(("SLY", "SAFEHOUSE"))}
    env.update(dict.fromkeys(("USERPROFILE", "APPDATA", "LOCALAPPDATA", "TEMP", "TMP"), str(root)))

    def run(*args, reject=False):
        process = subprocess.run([cli, *args], cwd=root, env=env, capture_output=True, timeout=180,
                                 creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0))
        assert process.returncode == int(reject), (args, process.stderr[-1000:], process.stdout[-1000:])
        if reject:
            assert process.stderr and not process.stdout
            return process.stderr.decode("utf-8", errors="replace")
        return process.stdout

    def call(*args):
        return json.loads(run(*args))

    def build(name, canvas):
        project = root / name / (name + ".slyn")
        run("new", project, "--region", "Europe")
        if canvas:
            (project.parent / "src/main.cpp").write_text(CANVAS, encoding="utf-8")
            manifest = project.parent / "manifest.json"
            doc = json.loads(manifest.read_bytes())
            doc["permissions"].append("ui.draw")
            manifest.write_text(json.dumps(doc), encoding="utf-8")
        run("build", project)
        archive, = (project.parent / "dist").glob("*.sly3mod")
        with zipfile.ZipFile(archive) as source:
            return {key: source.read(key) for key in source.namelist()}

    def package(template, name, **updates):
        manifest = json.loads(template["mod.json"])
        manifest.update(id=name, name=name, **updates)
        path = root / (name + ".sly3mod")
        with zipfile.ZipFile(path, "w", zipfile.ZIP_DEFLATED) as archive:
            for key, data in template.items():
                archive.writestr(key, json.dumps(manifest).encode() if key == "mod.json" else data)
        return path

    def install(path, library):
        stamp = call("library", "inspect", path)["Digest"]
        row = call("package.install", library, path, stamp)
        assert not row["Enabled"] and row["Digest"] == stamp
        return row

    def enable(row, library):
        active = call("package.enable", library, row["Id"], row["Digest"])
        assert active["ActiveRegions"] == ["Europe"] and not active["Diagnostics"], active

    def listed(library):
        rows = call("library", "list", library)
        return {r["Id"]: r["Digest"] for r in rows if r["ActiveRegions"] == ["Europe"]
                and r["Enabled"] and not r["Diagnostics"]}

    canvas = build("canvas", True)
    library = root / "library"
    if large:
        # Stage each test package with its exact reviewed digest. Combining
        # disjoint stages avoids rescanning every previous mod for each import.
        assets = root / "approved"
        (assets / "Packages").mkdir(parents=True)
        (assets / ".slyforge/grants").mkdir(parents=True)

        def stage(number):
            name = f"canvas-{number:03d}"
            path = package(canvas, name)
            info = call("library", "inspect", path)
            assert info["IndependentUi"] and info["Id"] == name
            folder = root / "single" / name
            call("library", "stage-test", library, path, info["Digest"], "Europe", folder)
            shutil.copytree(folder / "Packages" / name, assets / "Packages" / name)
            grant = Path(".slyforge/grants") / (name + ".json")
            shutil.copyfile(folder / grant, assets / grant)
            return name, info["Digest"]

        with ThreadPoolExecutor(max_workers=4) as pool:
            expected = dict(pool.map(stage, range(1, 130)))
        assert len(expected) == 129 and listed(assets) == expected
        staged = root / "staged/Mods"
        active = call("library", "stage-enabled", assets, "Europe", staged)
        assert {r["Id"]: r["Digest"] for r in active} == expected == listed(staged)
        (root / "approved.json").write_text(json.dumps(expected, indent=2))
        print("PASS 129 independent packages after restart", staged, flush=True)
        return
    approved = {}
    for number in range(1, 18):
        name = f"canvas-{number:02d}"
        row = install(package(canvas, name), library)
        assert row["IndependentUi"] and not row["Diagnostics"], row
        enable(row, library)
        approved[name] = row["Digest"]
        if number in (8, 9, 16, 17):
            assert listed(library) == approved
            print("PASS", number, "independent packages after restart", flush=True)
    staged = root / "staged/Mods"
    active = call("library", "stage-enabled", library, "Europe", staged)
    assert {r["Id"]: r["Digest"] for r in active} == approved == listed(staged)
    (root / "approved.json").write_text(json.dumps(approved, indent=2))
    print("PASS staged library", staged, flush=True)

    # Also cross the former folder limit without manufacturing local grants.
    for number in range(50):
        directory = library / "Packages" / f"legacy-{number:02d}"
        directory.mkdir()
        (directory / "mod.json").write_text(json.dumps(
            dict(format="safehouse-mod", format_version=1, id=directory.name, game="sly3")))
    name = "canvas-09"
    call("package.disable", library, name)
    assert listed(library) == {k: v for k, v in approved.items() if k != name}
    enable(dict(Id=name, Digest=approved[name]), library)
    assert listed(library) == approved
    print("PASS revocation and reapproval with 67 package directories", flush=True)

    shared = build("shared", False)
    one = install(package(shared, "text-one"), library)
    enable(one, library)
    two = install(package(shared, "text-two"), library)
    issue, = two["Diagnostics"]
    assert issue["Code"] == "conflict" and issue["Detail"] == one["Id"], issue
    error = run("package.enable", library, two["Id"], two["Digest"], reject=True)
    assert one["Id"] in error and listed(library) == {**approved, one["Id"]: one["Digest"]}
    call("package.disable", library, one["Id"])
    enable(two, library)
    assert listed(library) == {**approved, two["Id"]: two["Digest"]}
    print("PASS shared HUD conflict, owner transfer and unaffected independent canvases", flush=True)

    # The catalog has a byte budget. Crossing it must fail before publication.
    large = root / "metadata"
    for number in range(256):
        directory = large / "Packages" / f"legacy-{number}"
        directory.mkdir(parents=True)
        text = json.dumps(dict(format="safehouse-mod", format_version=1, id=directory.name))
        (directory / "mod.json").write_bytes(text.encode().ljust(65536))
    assert call("library", "list", large) == []
    path = package(canvas, "overflow")
    stamp = call("library", "inspect", path)["Digest"]
    assert "16 MiB" in run("package.install", large, path, stamp, reject=True)
    assert not (large / "Packages/overflow").exists()
    print("PASS aggregate metadata boundary and atomic rejection", flush=True)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("cli", type=Path)
    parser.add_argument("scratch", type=Path)
    parser.add_argument("--large", action="store_true")
    args = parser.parse_args()
    main(args.cli.resolve(strict=True), args.scratch.resolve(strict=True), args.large)
