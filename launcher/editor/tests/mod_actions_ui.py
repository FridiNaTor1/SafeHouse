"""Windows launcher tests with a private portable library and an argument recorder.

Pass safehouse.exe, SlyForge.Cli.exe with its runtime, a v3 standalone HUD
sample without private assets, a MinGW C compiler and a screenshot directory.
The real game is never started.
"""
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import zipfile

from mod_config_ui import click, read, write


def exercise(root, launcher, cli, hud, compiler, shots):
    exe = root / "bin/safehouse.exe"
    exe.parent.mkdir()
    shots.mkdir(parents=True, exist_ok=True)
    (root / "portable.txt").touch()
    shutil.copy2(launcher, exe)
    for dll in launcher.parent.glob("*.dll"):
        shutil.copy2(dll, exe.parent / dll.name)
    sdk = exe.parent / "SlyForge"
    shutil.copytree(cli.parent, sdk, ignore=shutil.ignore_patterns("Toolchain"))
    # findSdk checks for both programs. This fixture uses only CLI calls.
    if not (sdk / "SlySdk.exe").exists():
        shutil.copy2(cli, sdk / "SlySdk.exe")
    recorder = root / "probe.c"
    recorder.write_text('#include <stdio.h>\nint main(int argc, char **argv) {'
                        'FILE *f=fopen("probe-args.txt","a"); if (!f) return 1;'
                        'for (int i=1;i<argc;++i) fprintf(f,"%s\\n",argv[i]); return fclose(f); }')
    subprocess.run([compiler, "-static", recorder, "-o", exe.parent / "Sly3-Release.exe"], check=True)
    env = dict(os.environ, HOME=str(root), LOCALAPPDATA=str(root), APPDATA=str(root),
               XDG_CONFIG_HOME=str(root / "config"), XDG_DATA_HOME=str(root / "data"),
               XDG_STATE_HOME=str(root / "state"), PROJECTCANE_TEST_PROMPT_FAMILY="xbox")
    for key in ("SAFEHOUSE_EDITOR_DATA", "SAFEHOUSE_EDITOR_DATA3"):
        env.pop(key, None)
    mods = root / "data/user/sly3/Mods"
    settings = root / "data/config/launcher.json"
    old = mods / "Packages/test-visual.disabled"
    legacy = dict(format="safehouse-mod", format_version=1, game="sly3", id="test-visual",
                  name="Test Visual", version="1.0")
    write(old / "mod.json", legacy)
    write(old / "private.json", {"foreign": True})
    for key, name, sha1 in (("pal", "Europe", "f0a74251b4c13f9fa040565db7bef0439ff3cb7e"),
                            ("usa", "USA", "5941b7877e6bf5dfb8acb2d04a3c5059367f385b")):
        data = root / ("data/installations/sly3-" + key)
        write(data / "installation.json", dict(schema=1, game="sly3", layout="files", asset_version=3,
                                               disc_sha1=sha1, region=name))
        write(data / "extraction_manifest.json", dict(game="sly3", format_version=3, region=name, worlds=[]))

    def render(name, *actions, lang="en", size="960x600", pad="", focus=None, sdk_wait=False):
        layout = shots / (name + ".json")
        args = [exe, "--screenshot", shots / (name + ".png"), "--screen", "mods", "--game", "sly3",
                "--size", size, "--language", lang, "--dump-layout", layout, "--live"]
        if sdk_wait:
            # Includes startup time. Allow a cold .NET SDK on a busy build host.
            args.extend(["--delay", "5"])
        if actions:
            # The SDK reads the library on a worker. Wait before clicking and
            # let the game job or removal report back before the screenshot.
            settle = "w " * 3400 if sdk_wait else ""
            args.extend(["--pointer-mouse", settle + " ".join(actions) + " " + settle])
        if pad:
            args.extend(["--nav", ("w," * 1700 if sdk_wait else "") + pad])
        subprocess.run(args, cwd=root, env=dict(env, SAFEHOUSE_LANGUAGE=lang), check=True, timeout=30)
        layout = read(layout)
        assert layout["view"] == "mods", layout
        entries = {r["label"]: r for r in layout["entries"]}
        if focus:
            assert all(abs(layout["focus"][axis] - entries[focus][axis]) < 1 for axis in ("x", "y")), layout
        return entries

    def library(*args):
        return json.loads(subprocess.run([cli, "library", *args], cwd=root, env=env, check=True,
                                         capture_output=True, timeout=30).stdout)

    for scale, language, remove, cancel, confirm in (
        (1.5, "nl", "Verwijderen", "Annuleren", "Verwijderen"),
        (1, "en", "Remove", "Cancel", "Uninstall"),
    ):
        write(settings, dict(ui_scale=scale, regions={"sly3": "europe"}))
        row = render(language + "-legacy", lang=language)
        opening = click(row[remove])
        dialog = render(language + "-remove", opening, lang=language)
        for rect in (row[remove], dialog[cancel], dialog[confirm]):
            assert 0 <= rect["x"] < rect["x"] + rect["w"] <= 960, rect
            assert 0 <= rect["y"] < rect["y"] + rect["h"] <= 600 - 44 * scale, rect
        render(language + "-cancel", opening, click(dialog[cancel]), lang=language)
        assert read(old / "mod.json") == legacy
    render("pad-confirm", pad="down,down,a", focus="Cancel")
    render("pad-back", pad="down,down,a,b", focus="Remove")
    assert read(old / "mod.json") == legacy
    render("legacy-removed", opening, click(dialog[confirm]))
    assert not old.exists()
    archived, = (mods / "Removed").glob("*/test-visual.disabled")
    assert read(archived / "mod.json") == legacy and read(archived / "private.json") == {"foreign": True}
    print("PASS English and Dutch confirmation, cancellation, retained legacy files", flush=True)

    source = root / "sea.sly3mod"
    with zipfile.ZipFile(hud) as src, zipfile.ZipFile(source, "w", zipfile.ZIP_DEFLATED) as dst:
        manifest = json.loads(src.read("mod.json"))
        manifest.update(name="Open Seas · Test", id="trial", regions=["Europe", "USA"], launch="sea")
        dst.writestr("mod.json", json.dumps(manifest).encode())
        dst.writestr("binaries/main.wasm", src.read("binaries/main.wasm"))
    digest = library("inspect", source)["Digest"]
    library("install", mods, source, digest)
    assert "Play" not in render("sdk-disabled", sdk_wait=True)
    library("enable", mods, "trial", digest)
    target = mods / "Packages/trial"
    preserved = [mods / ".slyforge/settings/trial.json", mods / ".slyforge/progress/trial/save.json",
                 mods.parent / "save.dat"]
    for path in preserved:
        write(path, {"keep": True})
    probe = exe.parent / "probe-args.txt"
    ini = mods.parent / "Settings.ini"
    languages = root / "data/installations/sly3-languages"
    write(languages / "Custom/language.json", {"code": "pt-BR"})
    for region, install, language, play, preference, expected in (
        ("Europe", "pal", "nl", "Spelen", "French", "fr"),
        ("USA", "usa", "nl", "Spelen", "Auto", "nl"),
        ("Europe", "pal", "en", "Play", "Norwegian", "nb"),
        ("Europe", "pal", "en", "Play", "no", "nb"),
        ("Europe", "pal", "en", "Play", "Custom", "pt"),
        ("Europe", "pal", "en", "Play", "Unknown", "en"),
    ):
        ini.write_text("[Language]\nLanguage = " + preference + "\n; Keep me\n")
        original = ini.read_bytes()
        scale = 1.5 if preference == "French" else 1
        write(settings, dict(ui_scale=scale, regions={"sly3": region.lower()}))
        row = render(region + "-" + preference + "-approved", lang=language, sdk_wait=True)
        assert row[play]["y"] + row[play]["h"] <= 600 - 44 * scale
        remove = row["Verwijderen" if language == "nl" else "Remove"]
        assert 0 < remove["x"] < remove["x"] + remove["w"] <= 960
        assert 0 < remove["y"] < remove["y"] + remove["h"] <= 600 - 44 * scale
        opening = click(row[play])
        run = [opening]
        if region == "USA":
            notice = render("usa-notice", opening, lang=language, sdk_wait=True)
            assert not probe.exists()
            run.append(click(notice["Toch spelen"]))
        render(region + "-" + preference + "-play", *run, lang=language, sdk_wait=True)
        assert ini.read_bytes() == original
        args = probe.read_text().splitlines()
        assert args == ["--data-dir", str(root / ("data/installations/sly3-" + install)),
                        "--user-dir", str(mods.parent / "Playtests/trial" / region),
                        "--languages-dir", str(languages),
                        "--mods", str(mods), "--guest-library", str(mods), "--no-mod-packages",
                        "--guest-required", "trial", "--mod-sea-test", "--sea-actor", "44092",
                        "--sea-ai", "off", "--sea-language", expected], args
        probe.unlink()
        print("PASS", region, preference, "->", expected, "with isolated profile and original settings", flush=True)
    render("sdk-pad-play", pad="right,down,down,left", focus="Play", sdk_wait=True)
    render("sdk-pad-confirm", pad="right,down,down,down,a", focus="Cancel", sdk_wait=True)
    render("sdk-pad-back", pad="right,down,down,down,a,b", focus="Remove", sdk_wait=True)
    assert target.is_dir() and not probe.exists()
    print("PASS gamepad focus for Play, removal and safe cancellation", flush=True)
    opening = click(row["Remove"])
    dialog = render("sdk-dialog", opening, sdk_wait=True)
    render("sdk-cancel", opening, click(dialog["Cancel"]), sdk_wait=True)
    assert target.is_dir() and library("list", mods)[0]["Enabled"]
    render("sdk-removed", opening, click(dialog["Uninstall"]), sdk_wait=True)
    assert not target.exists() and not (mods / ".slyforge/grants/trial.json").exists()
    assert library("list", mods) == [] and all(read(path) == {"keep": True} for path in preserved)
    print("PASS approved removal, retained profile, settings and progress", flush=True)


if __name__ == "__main__":
    with tempfile.TemporaryDirectory(prefix="safehouse-mod-actions-") as work:
        exercise(Path(work).resolve(), *(Path(p).resolve() for p in sys.argv[1:]))
