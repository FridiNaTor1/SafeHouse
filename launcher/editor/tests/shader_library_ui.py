"""Exercise the Windows mod library with a dual-region Shader Engine package.

python -B launcher/editor/tests/shader_library_ui.py safehouse.exe shader-engine.sly3mod screenshots

Only the launcher runs. All installs, grants, settings and changes live in a
temporary portable profile. No disc files, SDK or game executable are needed.
"""
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import zipfile

from mod_config_ui import click, read, write


def exercise(root, launcher, engine, shots):
    exe = root / "bin/safehouse.exe"
    exe.parent.mkdir()
    shots.mkdir(parents=True, exist_ok=True)
    shutil.copy2(launcher, exe)
    for dll in launcher.parent.glob("*.dll"):
        shutil.copy2(dll, exe.parent / dll.name)
    (root / "portable.txt").touch()
    archive = root / "renamed.sly3mod"
    shutil.copy2(engine, archive)
    mods = root / "data/user/sly3/Mods"
    package = mods / "Packages/shader-engine"
    grant = mods / ".slyforge/grants/shader-engine.json"
    settings = mods / ".slyforge/shader-engine.json"
    write(mods / ".samples/astra-jetpack-pro", {})
    write(settings, {"selected": "", "watch": False})
    loose = mods / "ShaderPacks/evening/post.frag"
    loose.parent.mkdir(parents=True)
    loose.write_text("// Local profile\n", encoding="utf-8")
    preserved = [settings, loose, mods.parent / "Saves/keep.dat"]
    write(preserved[-1], {"preserve": True})
    originals = [path.read_bytes() for path in preserved]

    def render(name, *actions, game=False, drop=False, region="europe", compact=False):
        language = "nl" if compact else "en"
        size = "960x600" if compact else "1280x800"
        write(root / "data/config/launcher.json", {"ui_scale": 1.5 if compact else 1, "language": language})
        write(root / "extraction_manifest.json", {"game": "sly3", "format_version": 3,
              "region": "USA" if region == "usa" else "Europe", "worlds": []})
        env = dict(os.environ, HOME=str(root), LOCALAPPDATA=str(root), APPDATA=str(root),
                   XDG_CONFIG_HOME=str(root / "config"), XDG_DATA_HOME=str(root / "data"),
                   XDG_STATE_HOME=str(root / "state"), SAFEHOUSE_EDITOR_DATA3=str(root),
                   SAFEHOUSE_LANGUAGE=language)
        layout = shots / (name + ".json")
        args = [exe, "--screenshot", shots / (name + ".png"), "--screen", "game" if game or drop else "mods",
                "--game", "sly3", "--size", size, "--language", language, "--dump-layout", layout]
        args.extend(["--sly3-installed-fixture", region] if game else ["--live"])
        if drop:
            args.extend(["--drop-mod", archive])
        if actions:
            # The native inventory and approval reviews run on a worker.
            settle = "w " * 32
            args.extend(["--pointer-mouse", settle + settle.join(actions)])
        subprocess.run(args, cwd=root, env=env, check=True, timeout=30)
        data = read(layout)
        assert data["view"] == ("game" if game and not actions else "mods"), (name, data)
        entries = data["entries"]
        assert sum(e["label"] == "Shader Engine" for e in entries) <= 1, (name, entries)
        return {r["label"]: r for r in entries}

    game = render("game", game=True)
    assert "Open Mods folder" not in game and "Import mod…" not in game, game
    seeded = render("bundled", click(game["Manage mods"]), game=True)
    assert {"Shader Engine", "Disabled", "Remove"} <= seeded.keys() and "Shaders" not in seeded, seeded
    assert package.is_dir() and not grant.exists() and read(settings)["selected"] == ""
    looks = mods / "ShaderPacks"
    for profile in ("venice-adaptive", "laguna-dorata", "laguna-storm"):
        assert (looks / profile / "post.frag").is_file()
    assert read(looks / "venice-weather/pipeline.json")["version"] == 2
    bundled_remove = click(seeded["Remove"])
    removal = render("remove-sample", bundled_remove)
    render("sample-removed", bundled_remove, click(removal["Remove"]))
    assert not package.exists() and not grant.exists()
    empty = render("library", click(game["Manage mods"]), game=True)
    assert {"Import mod…", "Open Mods folder", "Resource packs"} <= empty.keys(), empty
    assert not {"Shader Engine", "Shaders", "Import shader…"} & empty.keys(), empty
    review = render("review", drop=True)
    render("cancel-install", click(review["Cancel"]), drop=True)
    assert not package.exists() and not grant.exists()
    render("install", click(review["Install and turn on"]), drop=True)
    assert package.is_dir() and grant.is_file()
    active = render("approved")
    assert {"Enabled", "Mod details", "Remove", "Shaders", "Shader Engine"} <= active.keys(), active
    assert "Import shader…" not in active
    picker = render("picker", click(active["Shaders"]))
    assert "Import shader…" in picker, picker
    compact = render("usa-compact", region="usa", compact=True)
    for label in ("Shader Engine", "Shaders", "Importeer mod…", "Mods-map openen", "Texturepakketten"):
        r = compact[label]
        assert 0 <= r["x"] < r["x"] + r["w"] <= 960 and 0 <= r["y"] < r["y"] + r["h"] <= 534, r

    render("disable", click(active["Enabled"]))
    disabled = render("disabled")
    assert "Shader Engine" in disabled and "Shaders" not in disabled and not grant.exists(), disabled
    toggle = click(disabled["Disabled"])
    confirm = render("review-grant", toggle)
    render("cancel-grant", toggle, click(confirm["Cancel"]))
    assert not grant.exists()
    render("grant", toggle, click(confirm["Allow and turn on"]))
    assert grant.exists() and "Shaders" in render("reopened")

    # A manifest with the right permissions but no embedded section is not an engine.
    module = package / "binaries/main.wasm"
    original = module.read_bytes()
    assert b"slyforge.shaders.1" in original
    damaged = original.replace(b"slyforge.shaders.1", b"slyforge.shaders.x")
    with zipfile.ZipFile(engine) as source, zipfile.ZipFile(archive, "w", zipfile.ZIP_DEFLATED) as target:
        for item in source.infolist():
            target.writestr(item.filename, damaged if item.filename == "binaries/main.wasm" else source.read(item))
    rejected = render("reject-broken-upgrade", drop=True)
    assert "Install and turn on" not in rejected and "Shaders" in rejected, rejected
    assert module.read_bytes() == original and grant.exists()
    module.write_bytes(damaged)
    changed = render("changed-module")
    assert not {"Shader Engine", "Shaders"} & changed.keys(), changed
    module.write_bytes(original)
    restored = render("restored")
    assert "Shaders" in restored
    remove = click(restored["Remove"])
    confirm = render("review-removal", remove)
    render("cancel-removal", remove, click(confirm["Cancel"]))
    assert package.is_dir() and grant.exists()
    render("remove", remove, click(confirm["Remove"]))
    assert not package.exists() and not grant.exists()
    assert not {"Shaders", "Shader Engine"} & render("after-removal").keys()
    assert originals == [path.read_bytes() for path in preserved]
    print("PASS: game entry, import, approval, profiles, compact Dutch UI, disable, re-enable and removal")


if __name__ == "__main__":
    with tempfile.TemporaryDirectory(prefix="safehouse-shader-library-") as work:
        exercise(Path(work).resolve(), *(Path(p).resolve() for p in sys.argv[1:]))
