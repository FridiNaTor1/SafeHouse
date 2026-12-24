#!/usr/bin/env python3
"""Multi-game install and launch contract, through the real launcher and extractor.

    test-launcher-games.py LAUNCHER EXTRACTOR [--sly1-iso ISO] [--sly2-iso ISO]
                           [--sly3-iso ISO] [--sly3-pal-iso ISO] [--sly3-korea-iso ISO]
                           [--sly2-pal-iso ISO] [--sly3-runtime EXE] [--disc-checks-only] [--extract]

Without disc images it checks disc identification, wrong-game rejection and
the Sly 2 / Sly 3 launch command lines with synthetic images and a fake runtime.
With real disc images, --extract installs the games into a temporary portable
profile and verifies the installed files.
"""
import argparse
import hashlib
import json
import os
import pathlib
import shutil
import struct
import subprocess
import sys
import tempfile

SECTOR = 2048


def iso_image(boot, exe=b"\0" * 64, blocks=64):
    """A small ISO9660 image with SYSTEM.CNF and an executable in its root."""
    image = bytearray(32 * SECTOR)

    def both32(value):
        return struct.pack("<I", value) + struct.pack(">I", value)

    def record(sector, size, flags, name):
        length = 33 + len(name) + (0 if len(name) % 2 else 1)
        body = bytearray(length)
        body[0] = length
        body[2:10] = both32(sector)
        body[10:18] = both32(size)
        body[25] = flags
        body[32] = len(name)
        body[33:33 + len(name)] = name
        return bytes(body)

    cnf = f"BOOT2 = cdrom0:\\{boot};1\r\nVER = 1.00\r\nVMODE = NTSC\r\n".encode()
    pvd = bytearray(SECTOR)
    pvd[0:7] = b"\x01CD001\x01"
    pvd[80:88] = both32(blocks)
    pvd[156:156 + 34] = record(18, SECTOR, 2, b"\0")
    image[16 * SECTOR:17 * SECTOR] = pvd
    root = record(18, SECTOR, 2, b"\0") + record(18, SECTOR, 2, b"\1") + \
        record(20, len(cnf), 0, b"SYSTEM.CNF;1") + record(21, len(exe), 0, boot.encode() + b";1") + \
        record(22, 4, 0, b"IOPRP300.IMG;1")
    image[18 * SECTOR:18 * SECTOR + len(root)] = root
    image[20 * SECTOR:20 * SECTOR + len(cnf)] = cnf
    image[21 * SECTOR:21 * SECTOR + len(exe)] = exe
    image[22 * SECTOR:22 * SECTOR + 4] = b"IOP!"
    return bytes(image)


def run(command, **kwargs):
    return subprocess.run([str(c) for c in command], capture_output=True, timeout=kwargs.pop("timeout", 30), **kwargs)


def identify(extractor, iso):
    result = run([extractor, "--iso", iso, "--identify"])
    assert result.returncode == 0, result
    return json.loads(result.stdout.decode().strip().splitlines()[-1])


def real_runtime(launcher, bin_dir, name):
    """Before a real install: the extractor runs the game beside it as its converter,
    so the stand-in runtime of the --play checks is replaced by the real build beside the launcher, or removed."""
    target = bin_dir / name
    target.unlink(missing_ok=True)
    for suffix in ("", ".exe"):
        real = launcher.parent / (name + suffix)
        if real.is_file():
            shutil.copy2(real, bin_dir / real.name)
            return


def check_languages(launcher, env, data, bin_dir):
    """The shared languages folder (Settings > Games "Languages", Settings > Audio "Language"), for Sly 2 and Sly 3: what the
    launcher lists for the selected region, what it lets the player delete, and how it runs the import."""
    def languages(game, *args, expect=0):
        result = run([launcher, "--languages", game, *args], env=env)
        assert (result.returncode == 0) == (expect == 0), result
        rows = {"folder": [], "language": [], "not shared": [], "removable": []}
        for line in result.stdout.decode().splitlines():
            key, _, value = line.partition(": ")
            if key in rows:
                rows[key].append(value)
        return rows, result

    release = {"sly2": ("USA v2.01 (SCUS-97316)", "Europe (SCES-52529)"), "sly3": ("USA (SCUS-97464)", "Europe v1.00 (SCES-53409)")}
    for game, (usa, europe) in release.items():
        install = data / "installations" / game
        store = data / "installations" / f"{game}-languages"
        assert not store.exists(), store
        rows, _ = languages(game)
        assert rows["folder"] == [str(store)] and rows["removable"] == [], rows
        shutil.copy2(install / "installation.json", install / "installation.json.kept")
        manifest = install / "extraction_manifest.json"
        kept = manifest.read_bytes() if manifest.exists() else None
        manifest.write_text(json.dumps({"game": game, "disc": usa, "languages": ["English"],
                                        "dialog": [{"path": "@languages/English/Dialog/1.wav"}]}))

        def folder(name, source=None, font=False, voice=True, **more):
            (store / name).mkdir(parents=True)
            (store / name / "Text.json").write_text('{"strings": {}}')
            info = dict(more, **({"source": source} if source else {}))
            (store / name / "language.json").write_text(json.dumps(info))
            if voice:
                (store / name / "Dialog").mkdir()
            if font:
                (store / name / "Font.bin").write_bytes(b"font")
        folder("English", usa)
        folder("English (UK)", europe, voice=False)
        folder("French", europe, font=game == "sly3")
        folder("German", europe)
        folder("Korean", "Korea", font=True, script="korean")
        folder("Klingon")
        rows, _ = languages(game)
        # the disc's own, then the folder's in the game's order; the letters of one European language serve them all (Sly 3)
        latin = " font" if game == "sly3" else ""
        assert rows["language"] == ["English (disc) text voice movies", f"English (UK) text{latin}", f"French text voice{latin}",
                                    f"German text voice{latin}", "Korean text voice font", f"Klingon text voice{latin}"], rows
        # English is played by the installation, Klingon is the player's own work: neither can be deleted here
        assert rows["removable"] == ["English (UK)", "French", "German", "Korean"], rows
        for name in ("English", "Klingon", "Nothing", ".."):
            languages(game, "--remove", name, expect=1)
        rows, _ = languages(game, "--remove", "German")
        assert not (store / "German").exists() and "German" not in rows["removable"], rows
        assert sorted(p.name for p in store.iterdir()) == ["English", "English (UK)", "French", "Klingon", "Korean"]
        # an installation that still has its languages in its own folder is offered for sharing
        (install / "Dialog").mkdir()
        rows, _ = languages(game)
        assert rows["not shared"] == ["usa"], rows
        if os.name != "nt":
            # the game program does it (this one writes its arguments down)
            rows, _ = languages(game, "--share", "usa")
            program = {"sly2": "Sly2-Release", "sly3": "Sly3-Release"}[game]
            assert (bin_dir / program).exists()
            lines = (data / "user" / game / "runtime-args.txt").read_text().splitlines()
            assert lines == ["--data-dir", str(install), "--user-dir", str(data / "user" / game), "--languages-dir", str(store),
                             "--import-languages", str(store), "--move-languages", str(bin_dir)], lines
        (install / "Dialog").rmdir()
        shutil.rmtree(store)
        manifest.unlink()
        if kept is not None:
            manifest.write_bytes(kept)
        (install / "installation.json.kept").replace(install / "installation.json")
    _, result = languages("sly1", expect=1)
    assert b"sly2 and sly3" in result.stderr, result


def main():
    p = argparse.ArgumentParser()
    p.add_argument("launcher", type=pathlib.Path)
    p.add_argument("extractor", type=pathlib.Path)
    p.add_argument("--sly1-iso", type=pathlib.Path)
    p.add_argument("--sly2-iso", type=pathlib.Path)
    p.add_argument("--sly3-iso", type=pathlib.Path)
    p.add_argument("--sly3-pal-iso", type=pathlib.Path)
    p.add_argument("--sly3-korea-iso", type=pathlib.Path)
    p.add_argument("--sly2-pal-iso", type=pathlib.Path)
    p.add_argument("--sly3-runtime", type=pathlib.Path, help="Check real Sly 3 discs through the native reader")
    p.add_argument("--disc-checks-only", action="store_true", help="Skip the launcher process and install fixtures")
    p.add_argument("--extract", action="store_true")
    a = p.parse_args()
    launcher, extractor = a.launcher.resolve(), a.extractor.resolve()
    work = pathlib.Path(tempfile.mkdtemp(prefix="cane games ")).resolve()
    try:
        # ---- identification and wrong-game rejection (synthetic images)
        images = {}
        sly3_discs = {
            "SCUS_974.64": ("supported", "USA", "Retail"),
            "SCES_534.09": ("supported", "Europe", "Retail"),
            "SCKA_200.63": ("supported", "Korea", "Retail"),
            "SCKA_201.11": ("other-region", "Korea", "Retail"),
            "SCED_538.02": ("other-region", "Europe", "Demo"),
            "SCUS_974.84": ("other-region", "USA", "E3 Demo"),
            "SCUS_975.27": ("other-region", "USA", "Demo"),
        }
        expected = {"SCUS_971.98": ("supported", "sly1"), "SCUS_973.16": ("supported", "sly2"),
                    "SCES_509.17": ("supported", "sly1"), "SLUS_200.00": ("unknown", None)}
        expected.update({boot: (kind, "sly3") for boot, (kind, _, _) in sly3_discs.items()})
        for boot, (kind, game) in expected.items():
            images[boot] = work / f"unnamed disc {len(images)}.iso"
            images[boot].write_bytes(iso_image(boot, blocks=32))
            found = identify(extractor, images[boot])
            assert (found["kind"], found["game"], found["boot_file"]) == (kind, game, boot), (boot, found)
            if boot in sly3_discs:
                _, region, edition = sly3_discs[boot]
                assert found["label"] == f"Sly 3: Honor Among Thieves ({region} · {edition})", found
        out = work / "out"
        for boot in sly3_discs:
            result = run([extractor, "--iso", images[boot], "--validate-only"])
            assert result.returncode != 0 and not out.exists(), result
            if sly3_discs[boot][0] == "other-region":
                assert b"not supported yet" in result.stderr, result
        damaged = work / "damaged.iso"
        damaged.write_bytes(b"not an ISO")
        assert identify(extractor, damaged)["kind"] == "not-ps2"
        # A Sly 2 image whose executable is not the USA release.
        result = run([extractor, "--iso", images["SCUS_973.16"], "--output", out, "--game", "sly2", "--non-interactive"])
        assert result.returncode != 0 and b"Unsupported" in result.stderr and not out.exists(), result
        # Wrong game for the requested install.
        result = run([extractor, "--iso", images["SCUS_971.98"], "--output", out, "--game", "sly2", "--non-interactive"])
        assert result.returncode != 0 and b"not Sly 2: Band of Thieves" in result.stderr and not out.exists(), result
        # A Sly 3 image whose executable is not the USA release (routed to the Sly 3 installer by default).
        result = run([extractor, "--iso", images["SCUS_974.64"], "--output", out, "--non-interactive"])
        assert result.returncode != 0 and b"Unsupported" in result.stderr and b"SCUS-97464" in result.stderr \
            and not out.exists(), result
        # Sly 1 Europe is supported (the PCBRX merge): a European image whose executable is not the
        # real release's is refused as damaged, and the message lists Europe among the accepted discs.
        result = run([extractor, "--iso", images["SCES_509.17"], "--output", out, "--non-interactive"])
        assert result.returncode != 0 and b"Unsupported or damaged" in result.stderr \
            and b"Europe (SCES_509.17)" in result.stderr and not out.exists(), result
        result = run([extractor, "--iso", images["SCUS_973.16"], "--game", "sly3", "--non-interactive"])
        assert result.returncode != 0 and b"not Sly 3: Honor Among Thieves" in result.stderr, result
        result = run([extractor, "--iso", images["SCUS_973.16"], "--game", "sly4", "--non-interactive"])
        assert result.returncode != 0 and b"Unknown or unsupported game" in result.stderr, result

        for image, boot, game in ((a.sly3_pal_iso, "SCES_534.09", "sly3"),
                                  (a.sly3_iso, "SCUS_974.64", "sly3"),
                                  (a.sly3_korea_iso, "SCKA_200.63", "sly3"),
                                  (a.sly2_pal_iso, "SCES_525.29", "sly2")):
            if image is None:
                continue
            found = identify(extractor, image)
            assert (found["kind"], found["game"], found["boot_file"]) == ("supported", game, boot), found
            result = run([extractor, "--iso", image, "--validate-only"])
            assert result.returncode == 0, result
            if game == "sly3" and a.sly3_runtime:
                # The launcher accepts these images, and the native runtime can read every executable layout.
                base = [a.sly3_runtime.resolve(), "--disc", image, "--user-dir", work / boot]
                result = run([*base, "--list-keys"])
                assert result.returncode == 0, result
                worlds = [line for line in result.stdout.splitlines() if line.startswith(b"world ")]
                movies = [line for line in result.stdout.splitlines() if line.startswith(b"movie ")]
                assert len(worlds) == 40 and b"m_ext" in worlds[35], result
                assert len(movies) == {"SCES_534.09": 25, "SCKA_200.63": 26}.get(boot, 21), result
                result = run([*base, "--list-languages"])
                assert result.returncode == 0, result
                langs = [json.loads(line) for line in result.stdout.splitlines() if line.startswith(b"{")]
                assert len(langs) == (11 if boot == "SCES_534.09" else 1) and all(lang["disc"] for lang in langs), result
        if a.disc_checks_only:
            print("Disc identification and validation passed")
            return

        # ---- Sly 2 launch contract (portable profile, fake runtime)
        portable = work / "portable copy"
        bin_dir = portable / "bin"
        bin_dir.mkdir(parents=True)
        copied = bin_dir / launcher.name
        shutil.copy2(launcher, copied)
        for name in ("libc++.dll", "libunwind.dll", "libwinpthread-1.dll"):
            if (launcher.parent / name).is_file():
                shutil.copy2(launcher.parent / name, bin_dir / name)
        (portable / "portable.txt").write_text("ProjectCane portable mode\n")
        env = dict(os.environ)
        data = portable / "data"
        subprocess.run([str(copied), "--help"], env=env, check=True, capture_output=True, timeout=30)
        sly2 = data / "installations/sly2"
        sly2.mkdir(parents=True)
        # (asset version 4: the converted files with PC audio and the worlds as parts; an asset version 3 install, the
        # worlds as one file each, is outdated: the launcher offers the update)
        (sly2 / "extraction_manifest.json").write_bytes(b"{}")
        for version in (3, 4):
            (sly2 / "installation.json").write_text(json.dumps({
                "schema": 1, "game": "sly2", "asset_version": version, "layout": "files",
                "disc_sha1": "de2af92a54de71e33edc8a160c31c0337a95e6f5",
                "files": [{"path": "extraction_manifest.json", "size": 2,
                           "sha256": hashlib.sha256(b"{}").hexdigest()}]}))
            result = run([copied, "--installs"], env=env)
            assert result.returncode == 0, result
            line = next(l for l in result.stdout.decode().splitlines() if l.startswith("sly2 "))
            assert (" outdated " if version == 3 else " ready ") in line, (version, line)
        result = run([copied, "--play", "sly2"], env=env)
        assert result.returncode != 0 and b"in development" in result.stderr, result

        # ---- install folder (launcher.json "install_dir": the root, <chosen>/SafeHouse), remembered installations
        # elsewhere ("install_paths") and the disc images folder ("iso_library_dir"), on Windows and Linux.
        # The portable profile keeps the test data away from the user's real games.
        config = data / "config/launcher.json"
        config.parent.mkdir(parents=True, exist_ok=True)
        root_a = work / "Games A" / "SafeHouse"
        root_b = work / "Games B" / "SafeHouse"
        a_sly2, b_sly2 = root_a / "sly2", root_b / "sly2"
        shutil.copytree(sly2, a_sly2)
        shutil.copytree(sly2, b_sly2)
        iso_library = work / "Disc library"
        iso_library.mkdir()
        # (the default folder's installation is listed first when a region is in more than one place: set it aside)
        aside = work / "default sly2"
        sly2.rename(aside)
        config.write_text(json.dumps({
            "install_dir": str(root_b),
            "install_paths": {"sly2": [str(a_sly2)]},
            "iso_library_dir": str(iso_library),
        }))

        def sly2_usa():
            result = run([copied, "--installs"], env=env)
            assert result.returncode == 0, result
            return [line for line in result.stdout.decode().splitlines() if line.startswith("sly2 usa")]

        listed = sly2_usa()
        assert len(listed) == 1 and listed[0].endswith(str(b_sly2)), listed  # the install folder before remembered ones
        shutil.rmtree(b_sly2)
        listed = sly2_usa()
        assert len(listed) == 1 and listed[0].endswith(str(a_sly2)), listed  # a remembered installation elsewhere
        shutil.rmtree(a_sly2)
        assert sly2_usa() == [], "a missing remembered installation is not listed"
        aside.rename(sly2)
        shutil.copytree(sly2, b_sly2)
        listed = sly2_usa()
        assert len(listed) == 1 and listed[0].endswith(str(sly2)), listed  # the default folder's wins; nothing moved
        shutil.rmtree(b_sly2)
        assert json.loads(config.read_text())["iso_library_dir"] == str(iso_library)
        # --install-dir (Settings > Games "Install games to"): <chosen>/SafeHouse; a folder SafeHouse cannot write to
        # is refused and the setting stays as it was.
        config.write_text("{}")
        chosen = work / "Chosen drive"
        chosen.mkdir()
        result = run([copied, "--install-dir", chosen], env=env)
        assert result.returncode == 0 and result.stdout.decode().strip() == str(chosen / "SafeHouse"), result
        assert json.loads(config.read_text())["install_dir"] == str(chosen / "SafeHouse")
        assert not (chosen / "SafeHouse").exists() and not list(chosen.iterdir()), "the write test leaves nothing behind"
        if os.name != "nt" and os.geteuid() != 0:
            locked = work / "Read-only drive"
            locked.mkdir()
            locked.chmod(0o555)
            try:
                result = run([copied, "--install-dir", locked], env=env)
                assert result.returncode != 0 and b"cannot write" in result.stderr, result
                assert json.loads(config.read_text())["install_dir"] == str(chosen / "SafeHouse")
            finally:
                locked.chmod(0o755)
        result = run([copied, "--install-dir", "default"], env=env)
        assert result.returncode == 0 and "install_dir" not in json.loads(config.read_text()), result
        config.unlink()
        if os.name != "nt":
            runtime = bin_dir / "Sly2-Release"
            runtime.write_text('#!/bin/sh\nprintf "%s\\n" "$@" > "$4/runtime-args.txt"\npwd >> "$4/runtime-args.txt"\n')
            runtime.chmod(0o755)
            result = run([copied, "--play", "sly2"], env=env)
            assert result.returncode == 0, result
            lines = (data / "user/sly2/runtime-args.txt").read_text().splitlines()
            # (Sly 2 also gets its shared languages folder beside the installations: Sly2-Release/langstore.h)
            default_args = ["--data-dir", str(sly2), "--user-dir", str(data / "user/sly2"),
                            "--languages-dir", str(data / "installations/sly2-languages")]
            assert lines == default_args + [str(bin_dir)], lines
            # Sly 2 is the native port: the old emulated runtime's preview option adds
            # nothing, and neither does the removed "Widescreen backgrounds" toggle's
            # key (2026-11-05): an old launcher.json with it off still loads, the game
            # gets no --wide-backgrounds, and the launcher keeps the configuration as it is.
            config = data / "config/launcher.json"
            for selection, extra in (({"sly2_native_preview": True, "last_game": "sly1"}, []),
                                     ({"sly2_wide_backgrounds": False, "last_game": "sly1"}, [])):
                config.write_text(json.dumps(selection))
                for _ in range(2):
                    result = run([copied, "--play", "sly2"], env=env)
                    assert result.returncode == 0, result
                    lines = (data / "user/sly2/runtime-args.txt").read_text().splitlines()
                    assert lines == default_args + extra + [str(bin_dir)], lines
                    assert json.loads(config.read_text()) == selection
            selection = {"sly2_native_preview": True, "last_game": "sly1"}
            config.write_text(json.dumps(selection))
            assert not (data / "installations/sly1/installation.json").exists()
            sly1 = data / "installations/sly1"
            sly1.mkdir(parents=True)
            (sly1 / "installation.json").write_text(json.dumps({
                "schema": 1, "asset_version": 2,
                "disc_sha256": "d4ba3ce30047ffb2a825ef13d37a48c4df63aa57977157a194f66bd0b859796c"}))
            shutil.copy2(runtime, bin_dir / "Sly1-Release")
            result = run([copied, "--play", "sly1"], env=env)
            assert result.returncode == 0, result
            lines = (data / "user/runtime-args.txt").read_text().splitlines()
            assert lines == ["--data-dir", str(sly1), "--user-dir", str(data / "user"), str(bin_dir)], lines
            assert json.loads(config.read_text()) == selection
            # ---- regions side by side (installations/sly1 = the first region, sly1-<region> the others)
            pal_sha = "cfab20b47a0b9ae1c9eb47d278a48704ca8e272505594c6705de1525a7cccb91"
            sly1_eu = data / "installations/sly1-europe"
            sly1_eu.mkdir(parents=True)
            (sly1_eu / "installation.json").write_text(json.dumps({
                "schema": 1, "asset_version": 2, "region": "PAL", "disc_sha256": pal_sha}))
            result = run([copied, "--installs"], env=env)
            assert result.returncode == 0, result
            listed = result.stdout.decode().splitlines()
            assert any(l.startswith("sly1 usa * USA ready") for l in listed), listed
            assert any(l.startswith("sly1 europe   Europe ready") for l in listed), listed
            result = run([copied, "--play", "sly1", "--region", "europe"], env=env)
            assert result.returncode == 0, result
            lines = (data / "user/runtime-args.txt").read_text().splitlines()
            assert lines == ["--data-dir", str(sly1_eu), "--user-dir", str(data / "user"), str(bin_dir)], lines
            assert json.loads(config.read_text())["regions"] == {"sly1": "europe"}
            # the last region played is remembered: plain --play (the Steam shortcut) starts it
            result = run([copied, "--play", "sly1"], env=env)
            lines = (data / "user/runtime-args.txt").read_text().splitlines()
            assert result.returncode == 0 and lines[1] == str(sly1_eu), lines
            result = run([copied, "--play", "sly1", "--region", "korea"], env=env)
            assert result.returncode != 0 and b"no Korea installation" in result.stderr, result
            # an installation in an older asset format asks for a re-extract, and is never started
            (sly1 / "installation.json").write_text(json.dumps({
                "schema": 1, "asset_version": 1,
                "disc_sha256": "d4ba3ce30047ffb2a825ef13d37a48c4df63aa57977157a194f66bd0b859796c"}))
            result = run([copied, "--installs"], env=env)
            assert b"sly1 usa   USA outdated" in result.stdout, result
            result = run([copied, "--play", "sly1", "--region", "usa"], env=env)
            assert result.returncode != 0 and b"changed the format" in result.stderr, result
            (sly1 / "installation.json").write_text(json.dumps({
                "schema": 1, "asset_version": 2,
                "disc_sha256": "d4ba3ce30047ffb2a825ef13d37a48c4df63aa57977157a194f66bd0b859796c"}))
            shutil.rmtree(sly1_eu)
            result = run([copied, "--play", "sly1"], env=env)
            lines = (data / "user/runtime-args.txt").read_text().splitlines()
            assert result.returncode == 0 and lines[1] == str(sly1), lines
            selection = {"sly2_native_preview": True, "last_game": "sly1"}
            config.write_text(json.dumps(selection))
            # Turning the option off, or reading an invalid value from an
            # edited configuration, retains the original default command.
            for value in (False, "true", 1, None, [], {}):
                selection["sly2_native_preview"] = value
                config.write_text(json.dumps(selection))
                result = run([copied, "--play", "sly2"], env=env)
                assert result.returncode == 0, result
                lines = (data / "user/sly2/runtime-args.txt").read_text().splitlines()
                assert lines == default_args + [str(bin_dir)], (value, lines)
                assert json.loads(config.read_text()) == selection
        # ---- playing from the install folder; the default folder's installation stays and is used again
        if os.name != "nt":
            config = data / "config/launcher.json"
            custom = work / "Games on another drive" / "SafeHouse"
            custom_sly2 = custom / "sly2"
            shutil.copytree(sly2, custom_sly2)
            iso_library = work / "Disc library"
            iso_library.mkdir(exist_ok=True)
            selection = {"install_dir": str(custom), "iso_library_dir": str(iso_library)}
            config.write_text(json.dumps(selection))
            aside = work / "default sly2"
            sly2.rename(aside)
            result = run([copied, "--installs"], env=env)
            assert result.returncode == 0, result
            entries = result.stdout.decode().splitlines()
            assert any("sly2 usa" in line and line.endswith(str(custom_sly2)) for line in entries), entries
            assert any("sly1 usa" in line and line.endswith(str(sly1)) for line in entries), entries
            result = run([copied, "--play", "sly2"], env=env)
            assert result.returncode == 0, result
            lines = (data / "user/sly2/runtime-args.txt").read_text().splitlines()
            assert lines[:2] == ["--data-dir", str(custom_sly2)], lines
            # The original installation was never moved: back in place, it is the one listed and played.
            aside.rename(sly2)
            shutil.rmtree(custom_sly2)
            result = run([copied, "--installs"], env=env)
            assert result.returncode == 0 and str(sly2).encode() in result.stdout, result
            result = run([copied, "--play", "sly2"], env=env)
            assert result.returncode == 0, result
            lines = (data / "user/sly2/runtime-args.txt").read_text().splitlines()
            assert lines[:2] == ["--data-dir", str(sly2)], lines
            config.write_text("{}")

        result = run([copied, "--play", "sly3"], env=env)
        assert result.returncode != 0, result
        # ---- Sly 3 launch contract (the same as Sly 2's, its own folders)
        sly3 = data / "installations/sly3"
        sly3.mkdir(parents=True)
        (sly3 / "disc.iso").write_bytes(b"disc")
        legacy_sly3 = {
            "schema": 1, "game": "sly3", "asset_version": 1,
            "disc_sha1": "5941b7877e6bf5dfb8acb2d04a3c5059367f385b",
            "files": [{"path": "disc.iso", "size": 4,
                       "sha256": hashlib.sha256(b"disc").hexdigest()}]}
        for version in (2, 3):
            manifest = dict(legacy_sly3, asset_version=version, layout="files")
            (sly3 / "installation.json").write_text(json.dumps(manifest))
            result = run([copied, "--installs"], env=env)
            assert result.returncode == 0, result
            assert any(line.startswith("sly3 usa ") and " ready " in line
                       for line in result.stdout.decode().splitlines()), (version, result)
        # the folder names of the Sly 3 preview builds are still found
        aside = data / "sly3 aside"
        sly3.rename(aside)
        for name, region, sha1 in (("sly3-usa", "usa", legacy_sly3["disc_sha1"]),
                                   ("sly3-pal", "europe", "f0a74251b4c13f9fa040565db7bef0439ff3cb7e")):
            preview = data / "installations" / name
            preview.mkdir()
            (preview / "installation.json").write_text(json.dumps(
                dict(legacy_sly3, asset_version=3, layout="files", disc_sha1=sha1)))
            result = run([copied, "--installs"], env=env)
            assert any(line.startswith(f"sly3 {region} ") and " ready " in line and line.endswith(str(preview))
                       for line in result.stdout.decode().splitlines()), (name, result)
        for name in ("sly3-usa", "sly3-pal"):
            shutil.rmtree(data / "installations" / name)
        aside.rename(sly3)
        (sly3 / "installation.json").write_text(json.dumps(legacy_sly3))
        result = run([copied, "--play", "sly3"], env=env)
        assert result.returncode != 0 and b"in development" in result.stderr, result
        if os.name != "nt":
            shutil.copy2(runtime, bin_dir / "Sly3-Release")
            result = run([copied, "--play", "sly3"], env=env)
            assert result.returncode == 0, result
            lines = (data / "user/sly3/runtime-args.txt").read_text().splitlines()
            # (its shared languages folder beside the installations, as Sly 2's: Sly3-Release/langstore.h)
            assert lines == ["--data-dir", str(sly3), "--user-dir", str(data / "user/sly3"),
                             "--languages-dir", str(data / "installations/sly3-languages"), str(bin_dir)], lines
        check_languages(copied, env, data, bin_dir)

        # ---- real discs
        if a.sly1_iso:
            assert identify(extractor, a.sly1_iso)["game"] == "sly1"
            result = run([extractor, "--iso", a.sly1_iso, "--game", "sly2", "--validate-only"])
            assert result.returncode != 0 and b"not Sly 2" in result.stderr, result
        if a.sly3_iso:
            found = identify(extractor, a.sly3_iso)
            assert (found["kind"], found["game"], found["boot_file"]) == ("supported", "sly3", "SCUS_974.64"), found
            result = run([extractor, "--iso", a.sly3_iso, "--game", "sly3", "--validate-only", "--progress=jsonl"])
            assert result.returncode == 0, result.stderr
            result = run([extractor, "--iso", a.sly3_iso, "--validate-only"])
            assert result.returncode == 0, "Sly 3 disc not routed to its installer by default"
        if a.extract and (a.sly3_iso or a.sly3_pal_iso or a.sly3_korea_iso):
            shutil.copy2(extractor, bin_dir / extractor.name)
            real_runtime(launcher, bin_dir, "Sly3-Release")
            runtime = bin_dir / ("Sly3-Release.exe" if os.name == "nt" else "Sly3-Release")
            shutil.rmtree(sly3)
            pal_tracks = ("English", "French", "Italian", "German", "Spanish", "Portuguese",
                          "Dutch", "Danish", "Norwegian", "Swedish", "Finnish")
            for iso, boot in ((a.sly3_iso, "SCUS_974.64"), (a.sly3_pal_iso, "SCES_534.09"),
                              (a.sly3_korea_iso, "SCKA_200.63")):
                if iso is None:
                    continue
                # (the first region in <game>, a second one in <game>-<region>, as Sly 1 and 2)
                folder = "sly3" if not (data / "installations/sly3").exists() else \
                    "sly3-europe" if boot == "SCES_534.09" else "sly3-korea"
                # (11 languages of dialog and movie sound: FLAC)
                sound = ".flac" if boot == "SCES_534.09" else ".wav"
                installed = data / "installations" / folder
                result = run([copied, "--install", iso], env=env, timeout=3600)
                assert result.returncode == 0, result.stderr[-2000:]
                manifest = json.loads((installed / "installation.json").read_text())
                assert (manifest["game"], manifest["layout"], manifest["disc"], manifest["asset_version"]) == (
                    "sly3", "files", boot, 3)
                assert not (installed / "disc.iso").exists()
                export = json.loads((installed / "extraction_manifest.json").read_text())
                assert (export["game"], export["format"]) == ("sly3", "sly3-files")
                world_parts = {f["path"] for f in export["files"] if f.get("layout") == "parts"}
                assert sum(w.get("path") in world_parts for w in export["worlds"]) == 39
                assert {"world", "movie", "music", "dialog", "bank"} <= {f["kind"] for f in export["files"]}
                listed = {f["path"] for f in manifest["files"]}
                for name in ("SYSTEM.CNF", boot, "IOPRP300.IMG", "extraction_manifest.json"):
                    assert name in listed and (installed / name).is_file(), name
                # (the languages' files are shared beside the installations: "@languages/French/...", launcher/backend.h)
                shared = data / "installations/sly3-languages"

                def present(path):
                    return (shared / path[len("@languages/"):]).is_file() if path.startswith("@languages/") else path in listed

                for kind, suffix in (("music", ".wav"), ("dialog", sound), ("movie", ".m2v")):
                    for entry in (entry for entry in export["files"] if entry["kind"] == kind):
                        assert entry["path"].endswith(suffix) and present(entry["path"]), entry
                        for audio in entry.get("audio", []):
                            assert audio["path"].endswith(sound) and present(audio["path"]), audio
                            if audio["track"] > 0 and boot == "SCES_534.09":
                                language = pal_tracks[audio["track"] - 1]
                                assert audio["language"] == language, audio
                                assert language in pathlib.PurePosixPath(audio["path"]).parts, audio
                region = {"SCES_534.09": "europe", "SCKA_200.63": "korea"}.get(boot, "usa")
                result = run([copied, "--verify", "sly3", "--region", region], env=env, timeout=3600)
                assert result.returncode == 0 and b"Installation verified" in result.stdout, result
                result = run([runtime, "--data-dir", installed, "--user-dir", work / "sly3-direct-test", "--list-keys"], env=env)
                assert result.returncode == 0 and b"world 35 " in result.stdout, result
                print("Sly 3 extracted, verified, and opened:", boot)
        if a.sly2_iso:
            found = identify(extractor, a.sly2_iso)
            assert (found["kind"], found["game"], found["boot_file"]) == ("supported", "sly2", "SCUS_973.16"), found
            result = run([extractor, "--iso", a.sly2_iso, "--game", "sly2", "--validate-only", "--progress=jsonl"])
            assert result.returncode == 0, result.stderr
            assert b'"stage":"validate"' in result.stdout
            result = run([extractor, "--iso", a.sly2_iso, "--validate-only"])
            assert result.returncode == 0, "Sly 2 disc not routed to its installer by default"
            if a.extract:
                shutil.rmtree(sly2)
                shutil.copy2(extractor, bin_dir / extractor.name)
                real_runtime(launcher, bin_dir, "Sly2-Release")
                result = run([copied, "--install", a.sly2_iso], env=env, timeout=3600)
                assert result.returncode == 0, result.stderr[-2000:]
                manifest = json.loads((sly2 / "installation.json").read_text())
                # (Sly 2 installs the converter's files, no image copy: File Extractor converterTool)
                summary = {k: v for k, v in manifest.items() if k != "files"}
                assert (manifest["game"], manifest["layout"], manifest["disc"]) == ("sly2", "files", "SCUS_973.16"), summary
                listed = {f["path"] for f in manifest["files"]}
                for name in ("SYSTEM.CNF", "SCUS_973.16", "extraction_manifest.json"):
                    assert (sly2 / name).is_file() and name in listed, name
                assert (sly2 / "Worlds").is_dir() and not (sly2 / "disc.iso").exists(), summary
                assert b"de2af92a54de71e33edc8a160c31c0337a95e6f5" in (sly2 / "installation.json").read_bytes()
                result = run([copied, "--verify", "sly2"], env=env, timeout=3600)
                assert result.returncode == 0 and b"Installation verified" in result.stdout, result
                print("Sly 2 installed and verified:", sly2)
    finally:
        shutil.rmtree(work, ignore_errors=True)
    print("Launcher game contract tests passed")
    return 0


if __name__ == "__main__":
    sys.exit(main())
