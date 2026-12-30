"""Verify first-use language choice, title menu re-entry and cancellation on PAL."""

import argparse
import os
from pathlib import Path
import re
import subprocess
import tempfile


def play(exe, data, root, buttons, frames, language=None, settings=False):
    env = {k: v for k, v in os.environ.items() if not k.upper().startswith(("SLY", "SAFEHOUSE_"))}
    env.update(LANG="de_DE", LC_ALL="de_DE", SLY3_MENULOG="1", SLY2N_TEXTDUMP="1",
               SLY3_SCPTPRINT="1", SDL_AUDIODRIVER="dummy", SLY2N_AUTOSAVEDIR=str(root / "Saves"),
               SAFEHOUSE_CRASH_DIR=str(root / "crash"))
    if language:
        env["SLY2_LANGUAGE"] = language
    cmd = [exe, "--data-dir", data, "--user-dir", root, "--languages-dir", root / "Languages", "--frames", str(frames),
           "--fixed-dt", "--no-mod-packages", "--size", "640x480", "--press", buttons]
    if settings:
        # The desktop path reads and writes Settings.ini. Headless runs never do.
        env.update(SLY2N_HIDDENWINDOW="1", SLY2_NOMOVIE="1")
    else:
        cmd.append("--headless")
    return subprocess.run(cmd, check=True, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                          env=env, cwd=root, text=True, errors="replace", timeout=180).stdout


def ordered(log, *markers):
    pos = 0
    for marker in markers:
        index = log.find(marker, pos)
        if index < 0:
            raise ValueError(f"Missing event {marker!r}")
        pos = index + len(marker)


def test(exe, data, settings):
    with tempfile.TemporaryDirectory(prefix="sly3-language-") as temp:
        root = Path(temp)
        ini = root / "Settings.ini"
        if settings:
            ini.write_text("[Display]\nWindow Mode=Windowed\n[Language]\nLanguage=Auto\n"
                           "[Preserve]\nUnknown=kept\n")
        # Same rotation as the PAL first-use reference, from German to Dutch.
        choose = "START@80+4,DOWN@170+3,DOWN@205+3,DOWN@240+3,CROSS@285+3"
        log = play(exe, data, root, choose, 510, settings=settings)
        ordered(log, "title: shown", "0x69 0x6A 0x68 0x6B 0x6C 0x6D 0x6E 0x6F 0x70 0x66 0x67",
                "language: dutch chosen", "text 0xB: START-toets: nieuw spel", "title: shown")
        if log.count("language: title menu opened") != 1 or "exec 4271 " in log:
            raise ValueError("Confirming the language must return to the title without starting a game")
        if settings:
            saved = ini.read_text(encoding="utf-8-sig")
            for key, value in (("Language", "Dutch"), ("Unknown", "kept")):
                if not re.search(rf"^{key}\s*=\s*{value}\s*$", saved, re.M):
                    raise ValueError(f"Settings.ini did not preserve {key}={value}")

        # A preset skips the initial page. Triangle must still reopen it, and
        # leaving it without a choice must keep the original world and language.
        manual = "START@80+4,TRIANGLE@175+3,DOWN@230+3,TRIANGLE@270+3,START@345+3"
        log = play(exe, data, root, manual, 490, None if settings else "dutch", settings)
        if settings:
            ordered(log, "language: Dutch (Settings.ini)")
        ordered(log, "text 0xB: START-toets: nieuw spel", "title: shown",
                "title menu opened (11 languages, dutch selected)", "exec 4271 ")
        if log.count("language: title menu opened") != 1 or re.search(r"language: .* chosen", log) or log.count("title: shown") != 1:
            raise ValueError("Unexpected language change or extra menu")
        print("PAL language menu passed")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("exe", type=Path)
    parser.add_argument("data", type=Path)
    parser.add_argument("--settings", action="store_true", help="Exercise desktop persistence with a hidden window")
    args = parser.parse_args()
    test(args.exe.resolve(strict=True), args.data.resolve(strict=True), args.settings)
