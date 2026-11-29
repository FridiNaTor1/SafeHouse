#!/usr/bin/env python3
"""Bentley's Hackpack's optional PS3 key override (launcher/backend.h setHackpackKeyFile / hackpackOwnKeys,
File Extractor/hackpack/hp_crypto.h KeyFile::check), through the real launcher in a private HOME.

    test-hackpack-keyfile.py LAUNCHER [--builtin-keys]

--builtin-keys: the build has the public PS3 constants built in (CANE_HACKPACK_BUILTIN_KEYS): Install needs no key
file, a partial key file is laid over the built-in constants, and a removed invalid copy falls back to them.

A user picked the game's 1.95 GB .pkg as the "PS3 key file": the launcher copied it to config/keys/ps3-keys.txt and
the install failed with "bad hex digit in key file". Checks, with synthetic files only (no real keys, no game data):
--install-hackpack with a .pkg / .rap / bad-line --keys fails with what the file is (the line and constant, never the
value) and copies nothing; an invalid copy already in config/keys (an older launcher's) is removed and the install
asks for the key file again; a good file (hand-made variants: BOM, CRLF, 0x, quotes, lowercase) is saved, owner-only.
"""
import os
import random
import stat
import subprocess
import sys
import tempfile
from pathlib import Path

WINDOWS = os.name == "nt"
launcher = Path(sys.argv[1]).resolve()
BUILTIN = "--builtin-keys" in sys.argv[2:]
failures = []
NAMES = [("NP_KLIC_FREE", 16), ("NP_KLIC_KEY", 16), ("NP_OMAC_KEY_2", 16), ("RAP_KEY", 16), ("RAP_PBOX", 16), ("RAP_E1", 16),
         ("RAP_E2", 16), ("EDAT_KEY_0", 16), ("EDAT_KEY_1", 16), ("EDAT_IV", 16), ("PKG_AES_KEY", 16), ("PKG_AES_KEY2", 16),
         ("NPDRM_ERK_1C", 32), ("NPDRM_RIV_1C", 16)]


def check(ok, what):
    print(("PASS " if ok else "FAIL ") + what)
    if not ok:
        failures.append(what)


def synthetic_keys(variants=False):
    rng = random.Random(7)   # made-up values: the launcher checks the format, not the keys
    lines = ["﻿; hand-made" if variants else "# synthetic PS3 constants (not real keys)"]
    for i, (name, size) in enumerate(NAMES):
        value = bytes(rng.randrange(256) for _ in range(size)).hex()
        if variants and i % 3 == 0:
            name, value = name.lower(), "0x" + value
        elif variants and i % 3 == 1:
            value = '"' + value.upper() + '"'
        lines.append(f"{name} = {value}")
    return ("\r\n" if variants else "\n").join(lines) + "\n"


with tempfile.TemporaryDirectory(prefix="safehouse-hpkeys-") as t:
    root = Path(t)
    env = {k: v for k, v in os.environ.items() if k != "APPIMAGE"}
    env.update(HOME=str(root / "home"), XDG_CONFIG_HOME=str(root / "config"), XDG_DATA_HOME=str(root / "data"),
               XDG_STATE_HOME=str(root / "state"), XDG_CACHE_HOME=str(root / "cache"), LOCALAPPDATA=str(root / "Local"),
               SDL_AUDIODRIVER="dummy", LANG="C", LANGUAGE="", LC_ALL="")
    env.pop("DISPLAY", None), env.pop("WAYLAND_DISPLAY", None)
    (root / "home").mkdir()
    if WINDOWS:
        config = root / "Local/SafeHouse/config"
    elif sys.platform == "darwin":
        config = root / "home/Library/Application Support/SafeHouse/config"
    else:
        config = root / "config/SafeHouse"
    saved = config / "keys" / "ps3-keys.txt"
    picks = root / "picks"
    picks.mkdir()
    source = root / "no-game-here"   # (a source that does not exist: these checks end before the game files matter)

    def run(*args):
        r = subprocess.run([str(launcher), *map(str, args)], env=env, capture_output=True, timeout=120)
        return r.returncode, (r.stdout + r.stderr).decode("utf-8", "replace")

    def install(keys=None):
        return run("--install-hackpack", source, *(["--keys", keys] if keys else []))

    # the user's case: the game's package picked as the key file (a synthetic .pkg header, 1 MB)
    pkg = picks / "UP9000-NPUA80882_00-HACKPACK000000.pkg"
    pkg.write_bytes(b"\x7fPKG\x80\x00\x00\x01" + bytes(1 << 20))
    code, out = install(pkg)
    check(code != 0 and "is a game package (.pkg), not the PS3 key file" in out and pkg.name in out and "ps3-keys.txt" in out,
          "a .pkg as --keys: says it is the game package (%s)" % out.strip()[-300:])
    check("bad hex digit" not in out, "no 'bad hex digit'")
    check(not saved.exists(), "the .pkg was not copied into config/keys")
    # a .rap (16 binary bytes), an archive, an empty file, a text file that is not a key file
    rap = picks / "EP9000-NPUA80882_00-HACKPACKFULL0001.rap"
    rap.write_bytes(bytes([0x8A, 0x13, 0x01, 0xF2, 0x7C, 0x99, 0x05, 0xBE, 0x44, 0x02, 0xD1, 0x6E, 0x1F, 0xA0, 0x37, 0xC8]))   # (no NUL)
    code, out = install(rap)
    check(code != 0 and "is a license file (.rap)" in out and not saved.exists(), "a .rap as --keys (%s)" % out.strip()[-200:])
    zipped = picks / "keys.zip"
    zipped.write_bytes(b"PK\x03\x04" + bytes(64))
    code, out = install(zipped)
    check(code != 0 and "is an archive" in out and not saved.exists(), "a .zip as --keys")
    empty = picks / "empty.txt"
    empty.write_bytes(b"")
    code, out = install(empty)
    check(code != 0 and "is empty" in out and not saved.exists(), "an empty --keys")
    readme = picks / "readme.txt"
    readme.write_text("Install the .pkg and the .rap.\n")
    code, out = install(readme)
    check(code != 0 and "has no lines like RAP_KEY" in out and not saved.exists(), "a text file that is not a key file")
    # a bad line: its number and constant, never the value
    invalid_hex = "a1b2c3d4e5f60718293a4b5c6d7e8f9z"
    bad = picks / "bad-keys.txt"
    bad.write_text(synthetic_keys().replace("RAP_KEY = ", "RAP_KEY = " + invalid_hex + "#", 1))
    code, out = install(bad)
    line = next(i for i, l in enumerate(bad.read_text().splitlines(), 1) if l.startswith("RAP_KEY ="))
    check(code != 0 and f"line {line} (RAP_KEY)" in out and "hex digits" in out and invalid_hex[:12] not in out and not saved.exists(),
          "a bad line names its number and constant, not the value (%s)" % out.strip()[-200:])
    partial = picks / "partial.txt"
    partial.write_text("\n".join(synthetic_keys().splitlines()[:5]) + "\n")
    code, out = install(partial)
    if BUILTIN:
        check(saved.is_file() and "key file" not in out.lower(), "a partial key file: laid over the built-in constants (%s)" % out.strip()[-160:])
        saved.unlink(missing_ok=True)
        code, out = install()
        check(code != 0 and "key file" not in out.lower() and not saved.exists(), "no key file: the built-in constants (%s)" % out.strip()[-160:])
    else:
        check(code != 0 and "lacks these PS3 constants" in out and "PKG_AES_KEY" in out and not saved.exists(), "a partial key file")

    # an invalid copy an older launcher made (the 1.95 GB .pkg): removed, and the install asks for the key file again
    saved.parent.mkdir(parents=True, exist_ok=True)
    saved.write_bytes(pkg.read_bytes())
    code, out = install()
    check(code != 0 and "saved PS3 key file was not usable and was removed" in out and "game package" in out,
          "an invalid saved copy is reported (%s)" % out.strip()[-200:])
    check(not saved.exists(), "the invalid saved copy was removed")
    check(pkg.is_file() and pkg.stat().st_size == 8 + (1 << 20), "the picked file itself is untouched")
    code, out = install()
    if BUILTIN:
        check(code != 0 and "key file" not in out.lower(), "then: the built-in constants (%s)" % out.strip()[-200:])
    else:
        check(code != 0 and "--install-hackpack SOURCE --keys FILE" in out, "then: request a command-line key override (%s)" % out.strip()[-200:])

    # good files (plain, and hand-made: BOM, CRLF, 0x, quotes, lowercase names): saved; the install then fails only at
    # the (missing) game files, not at the key file
    for name, text in (("ps3-keys.txt", synthetic_keys()), ("hand-made keys.txt", synthetic_keys(True))):
        good = picks / name
        good.write_bytes(text.encode("utf-8"))
        if saved.exists():
            saved.unlink()
        code, out = install(good)
        check(saved.is_file() and saved.read_bytes() == good.read_bytes(), f"{name}: saved to config/keys")
        check(code != 0 and "key file" not in out.lower(), f"{name}: the install got past the key file ({out.strip()[-160:]})")
        if not WINDOWS:
            check(stat.S_IMODE(saved.stat().st_mode) == 0o600, f"{name}: owner-only")
    # a wrong pick later keeps the good saved one
    before = saved.read_bytes()
    code, out = install(pkg)
    check(code != 0 and saved.read_bytes() == before, "a wrong pick keeps the saved key file")
    check(not (saved.parent / "ps3-keys.txt.new").exists(), "no temporary copy left")

if failures:
    print(f"{len(failures)} check(s) failed")
    sys.exit(1)
print("hackpack key file: all checks passed")
