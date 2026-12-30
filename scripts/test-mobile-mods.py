#!/usr/bin/env python3
"""The Sly 3 mods page of the Android and iOS launchers (launcher/ui/sly3_mod_page.h), in a desktop build of it.

test-mobile-mods.py LAUNCHER

A private profile with a made-up Sly 3 installation (no game data) gets the bundled Jetpack sample, which starts off.
By touch and by gamepad: its Review mod button opens the review, the review stays open, Cancel leaves the mod off, and "Allow
and turn on" turns it on; Turn off disables it again. Every step is a scripted offscreen run of the launcher.
Without a display (no DISPLAY / WAYLAND_DISPLAY) the test is skipped.
"""
import hashlib
import json
import os
import re
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
MOD = "astra-jetpack-pro"
ALLOW = "Allow and turn on"


def install(folder):
    """An installation the launcher takes as the USA disc's, with nothing in it but its list of files."""
    code = (ROOT / "platform" / "install.h").read_text(encoding="utf-8")
    version = int(re.search(r"\bsly3AssetVersion = (\d+)", code).group(1))
    folder.mkdir(parents=True)
    content = b"{}"
    (folder / "extraction_manifest.json").write_bytes(content)
    (folder / "installation.json").write_text(json.dumps({
        "schema": 1, "game": "sly3", "asset_version": version, "layout": "files", "region": "USA",
        "disc_sha1": "5941b7877e6bf5dfb8acb2d04a3c5059367f385b",
        "files": [{"path": "extraction_manifest.json", "size": len(content), "sha256": hashlib.sha256(content).hexdigest()}]}))


def main():
    launcher = Path(sys.argv[1]).resolve()
    if not (os.environ.get("DISPLAY") or os.environ.get("WAYLAND_DISPLAY")):
        print("no display: skipped")
        return 77
    with tempfile.TemporaryDirectory(prefix="mobile-mods-") as folder:
        home = Path(folder)
        env = dict(os.environ, HOME=folder, SDL_AUDIODRIVER="dummy", SAFEHOUSE_GIO="none", SAFEHOUSE_STEAM_ROOT=str(home / "steam"),
                   SAFEHOUSE_LANGUAGE="en", PROJECTCANE_TEST_PROMPT_FAMILY="xbox")
        for name in ("CONFIG", "DATA", "STATE", "CACHE"):
            env[f"XDG_{name}_HOME"] = str(home / name.lower())
        env.pop("SAFEHOUSE_LAUNCHER", None)
        install(home / "data" / "SafeHouse" / "installations" / "sly3")

        def page(*script):
            """Opens the page, replays the script and gives the labels on screen at the end with their places."""
            layout, picture = home / "page.json", home / "page.png"
            layout.unlink(missing_ok=True)
            r = subprocess.run([str(launcher), "--screenshot", str(picture), "--dump-layout", str(layout), "--live", "--game", "sly3",
                                "--screen", "mods", "--size", "1560x720", "--delay", "1", *script], env=env, capture_output=True, timeout=120)
            assert r.returncode == 0 and layout.is_file(), (r.returncode, r.stderr.decode(errors="replace")[-800:])
            data = json.loads(layout.read_text())
            assert data["view"] == "mods", data["view"]
            return {e["label"].split("##")[0]: e for e in data["entries"]}

        def grants():
            return sorted(p.name for p in home.rglob("grants/*.json"))

        def tap(entry):
            return f"d{entry['x'] + entry['w'] / 2:.0f},{entry['y'] + entry['h'] / 2:.0f} w u "

        rest = "w " * 60   # (the review is read by a worker; every token is two frames)
        shown = page()
        assert "Review mod" in shown and "Uninstall" in shown, sorted(shown)
        assert not grants()
        off, uninstall = shown["Review mod"], shown["Uninstall"]

        touch = page("--pointer", tap(off) + rest)
        assert ALLOW in touch, "touch: the review did not stay open: " + str(sorted(touch))
        cancelled = page("--pointer", tap(off) + rest + tap(touch["Cancel"]) + rest)
        assert ALLOW not in cancelled and "Review mod" in cancelled and not grants(), sorted(cancelled)
        # (after Cancel the page works on: the question before a removal opens, and Off opens the review again)
        again = page("--pointer", tap(off) + rest + tap(touch["Cancel"]) + rest + tap(off) + rest)
        assert ALLOW in again, sorted(again)
        asked = page("--pointer", tap(off) + rest + tap(touch["Cancel"]) + rest + tap(uninstall) + rest)
        assert "Uninstall" in asked and "Cancel" in asked and "Review mod" in page(), sorted(asked)
        on = page("--pointer", tap(off) + rest + tap(touch[ALLOW]) + rest)
        assert "Turn off" in on and ALLOW not in on and grants() == [MOD + ".json"], (sorted(on), grants())
        assert "Turn off" in page()
        assert "Review mod" in page("--pointer", tap(on["Turn off"]) + rest)

        # The same with a pad: the first mod's button has the focus when the page opens. In the review it is on Cancel or
        # Allow; Right goes to Allow. The nav is replayed before the pointer, whose waits let the review open.
        pad = page("--nav", "a", "--pointer", rest)
        assert ALLOW in pad, "gamepad: the review did not stay open: " + str(sorted(pad))
        assert "Review mod" in page() and not grants()
        cancelled = page("--nav", "a," + "w," * 80 + "b", "--pointer", rest)
        assert ALLOW not in cancelled and "Review mod" in cancelled and not grants()
        enabled = page("--nav", "a," + "w," * 130 + "right,a", "--pointer", rest)
        assert "Turn off" in enabled and ALLOW not in enabled and grants() == [MOD + ".json"]
        assert "Turn off" in page()
        disabled = page("--nav", "a", "--pointer", rest)
        assert "Review mod" in disabled and ALLOW not in disabled and not grants()
        assert "Review mod" in page()
    print("the review opens and stays by touch and by gamepad; Cancel, Allow and Off work")
    return 0


if __name__ == "__main__":
    sys.exit(main())
