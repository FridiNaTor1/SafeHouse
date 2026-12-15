#!/usr/bin/env python3
"""Exercise the desktop launcher's Mods screen in an isolated portable copy.

python launcher/editor/tests/mod_config_ui.py PATH_TO_LAUNCHER [SCREENSHOT_DIR]
"""
import hashlib
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile


def write(path, data):
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(json.dumps(data), encoding="utf-8")


def read(path):
    return json.loads(path.read_text(encoding="utf-8"))


def click(rect, fraction=0.5):
    return "d%d,%d u w w" % (rect["x"] + rect["w"] * fraction, rect["y"] + rect["h"] / 2)


def exercise(launcher, root, shots):
    # Keep the application and its generated settings together in a fresh portable tree.
    exe = root / "bin" / launcher.name
    exe.parent.mkdir()
    shutil.copy2(launcher, exe)
    for dll in launcher.parent.glob("*.dll"):
        shutil.copy2(dll, exe.parent / dll.name)
    (root / "portable.txt").touch()
    env = dict(os.environ, HOME=str(root), LOCALAPPDATA=str(root), XDG_CONFIG_HOME=str(root / "config"),
               XDG_DATA_HOME=str(root / "data"), XDG_STATE_HOME=str(root / "state"), SAFEHOUSE_EDITOR_DATA3=str(root))
    # A fixture region outside Europe/USA keeps the SDK library worker out of this UI test.
    write(root / "extraction_manifest.json", dict(game="sly3", format_version=3, region="fixture", worlds=[]))
    mods = root / "data/user/sly3/Mods"
    package = mods / "Packages/test-flight"
    manifest = package / "mod.json"
    ability = package / "files/Gadgets/Definitions/test-flight/ability.json"
    profile = mods / ".slyforge/settings/test-flight.json"
    write(manifest, dict(format="safehouse-mod", format_version=3, game="sly3", id=package.name, name="Test Flight",
                         version="1", runtime=dict(abi="behavior.2", behavior="ability"),
                         settings={"levels": dict(type="integer", label="Levels", description="Number of power levels.",
                                                  default=4, min=1, max=10)}))
    write(ability, dict(fuelCapacity=100.5, showHeatMeter=True))
    originals = [p.read_bytes() for p in (manifest, ability)]
    shots.mkdir(parents=True, exist_ok=True)

    def render(name, *actions, language="nl", size="960x600", live=False):
        layout = root / "layout.json"
        args = [exe, "--screenshot", shots / (name + ".png"), "--screen", "mods", "--game", "sly3",
                "--size", size, "--language", language, "--dump-layout", layout]
        if actions:
            args.extend(["--pointer-mouse", " ".join(actions)])
        if live:
            args.append("--live")
        subprocess.run(args, cwd=root, env=env, check=True, timeout=30)
        data = read(layout)
        assert data["view"] == "mods", data
        return {r["label"]: r for r in data["entries"]}

    for language, size, details, edit, save in [
        ("en", "1280x800", "Mod details", "Edit config", "Save"),
        ("nl", "960x600", "Modgegevens", "Config bewerken", "Opslaan"),
    ]:
        width, height = map(int, size.split("x"))
        row = render(language + "-mods", language=language, size=size)
        a, b = row[details], row[edit]
        assert b["x"] >= a["x"] + a["w"] or b["y"] >= a["y"] + a["h"], row
        opening = click(b)
        dialog = render(language + "-config", opening, language=language, size=size)
        for r in (a, b, dialog[save], dialog["fuelCapacity"], dialog["levels"]):
            assert 0 <= r["x"] < r["x"] + r["w"] <= width and 0 <= r["y"] < r["y"] + r["h"] <= height, r

    edits = (opening, click(dialog["fuelCapacity"], .75), click(dialog["Hittemeter tonen"]), click(dialog["levels"], .9))
    render("edited", *edits)
    assert not profile.exists()
    render("cancel", *edits, click(dialog["Annuleren"]))
    assert not profile.exists()
    pending = profile.with_suffix(".json.new")
    write(pending, {})
    failed = render("save-blocked", *edits, click(dialog["Opslaan"]))
    assert "Opslaan" in failed and not profile.exists() and read(pending) == {}
    pending.unlink()
    render("save", *edits, click(dialog["Opslaan"]))
    values = read(profile)["values"]
    assert 500 < values["fuelCapacity"] <= 1000 and values["showHeatMeter"] is False, values
    assert type(values["custom.levels"]) is int and 4 < values["custom.levels"] <= 10, values
    render("reopened", opening)
    render("reset", opening, click(dialog["Standaardwaarden herstellen"]), click(dialog["Opslaan"]))
    assert read(profile)["values"] == {}
    write(root / "data/config/launcher.json", {"ui_scale": 1.5})
    zoomed = render("nl-large-mods", live=True)
    config = render("nl-large-config", click(zoomed["Config bewerken"]), live=True)
    for r in (zoomed["Config bewerken"], config["Annuleren"], config["Opslaan"], config["Standaardwaarden herstellen"]):
        # The controller prompts occupy the last 44 logical pixels, 66 at 150%.
        assert 0 <= r["x"] < r["x"] + r["w"] <= 960 and 0 <= r["y"] < r["y"] + r["h"] <= 534, r
    save = config["Opslaan"]
    x = int(save["x"] + save["w"] - 7)
    drag = "d%d,%d m%d,%d u w w" % (x, config["fuelCapacity"]["y"] - 20, x, save["y"] - 20)
    lower = render("nl-large-scrolled", click(zoomed["Config bewerken"]), drag, live=True)
    assert lower["levels"]["y"] + lower["levels"]["h"] <= save["y"] and lower["Opslaan"] == save
    write(profile, {"schema": 1, "id": package.name, "version": "1", "values": {"fuelCapacity": -1}})
    invalid = profile.read_bytes()
    error = render("invalid", opening)
    assert "Sluiten" in error and "Opslaan" not in error and profile.read_bytes() == invalid
    assert originals == [p.read_bytes() for p in (manifest, ability)]

    vehicle = mods / "Packages/test-vehicle"
    write(vehicle / "mod.json", dict(format="safehouse-mod", format_version=3, game="sly3", id=vehicle.name,
                                     name="Test Vehicle", version="1", runtime=dict(abi="behavior.2", behavior="vehicle")))
    definition = vehicle / "files/vehicles.json"
    write(definition, {"vehicles": [dict(drive=dict(speedKmh=85, brakeMps2=12.5), health=dict(maximum=100),
                                         headlights=dict(enabledAtSpawn=False, rangeMetres=18))]})
    original = definition.read_bytes()
    # The second package sorts last. The layout maps duplicate button names to the last row.
    vehicle_open = click(render("two-mods")["Config bewerken"])
    form = render("vehicle", vehicle_open)
    brake = click(form["drive.brakeMps2"], .55)
    render("vehicle-edited", vehicle_open, brake)
    render("brakes", vehicle_open, brake, click(form["Opslaan"]))
    changed = read(profile.with_name("test-vehicle.json"))["values"]
    assert set(changed) == {"drive.brakeMps2"} and 20 < changed["drive.brakeMps2"] < 45, changed
    assert definition.read_bytes() == original and profile.read_bytes() == invalid

    # Test World water and air objects carry an empty vehicle list. Their own
    # settings must still be editable without inventing car settings.
    write(definition, {"vehicles": [], "object": {"mode": "water"}})
    assert "Opslaan" not in render("empty-vehicle", vehicle_open)
    obj = read(vehicle / "mod.json")
    obj["settings"] = {"waves": dict(type="boolean", default=True)}
    write(vehicle / "mod.json", obj)
    water = render("object", vehicle_open)
    assert "Opslaan" in water and "drive.brakeMps2" not in water
    write(definition, json.loads(original))
    del obj["settings"]
    write(vehicle / "mod.json", obj)

    plain = mods / "Packages/test-visual"
    write(plain / "mod.json", dict(format="safehouse-mod", format_version=1, game="sly3", id=plain.name,
                                   name="Test Visual", version="1"))
    row = render("legacy")
    disabled = render("no-settings", click(row["Config bewerken"]))
    assert "Opslaan" not in disabled and "Sluiten" not in disabled
    details = render("legacy-details", click(row["Modgegevens"]))
    assert "Sluiten" in details and not profile.with_name("test-visual.json").exists()
    write(shots / "ui-results.json", {
        "launcher_sha256": hashlib.sha256(exe.read_bytes()).hexdigest(),
        "fixture": "Isolated portable profile with synthetic packages",
        "screens": ["en 1280x800", "nl 960x600", "nl 960x600 150%"],
        "saved_overrides": {"test-flight": values, "test-vehicle": changed},
        "checks_passed": ["cancel", "blocked save", "save", "restore defaults", "scroll at 150%", "invalid stored value",
                          "independent packages", "intact original files", "legacy mod details", "water object settings"],
    })


if __name__ == "__main__":
    with tempfile.TemporaryDirectory(prefix="safehouse-config-ui-") as work:
        root = Path(work).resolve()
        exercise(Path(sys.argv[1]).resolve(), root, Path(sys.argv[2]).resolve() if len(sys.argv) > 2 else root / "shots")
    print("Mod config UI passed (English, Dutch at 100% and 150%, cancel, blocked save, save, reset, invalid profile, brakes, legacy, intact packages).")
