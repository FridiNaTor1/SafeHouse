#!/usr/bin/env python3
"""Exercise the actual game page, file drop, preview and confirm/cancel controls.

python -B launcher/tests/test_save_import.py path/to/safehouse.exe new-folder
All fixtures, including both region metadata sets, are synthetic.
"""
from pathlib import Path
import argparse
import json
import os
import shutil
import struct
import subprocess
import tempfile
from save_fixtures import _psu, generate, sly1_slot

ASSET_VERSION = 2  # Sly 1's (platform/install.h)


def write_json(path, obj):
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(json.dumps(obj), encoding="utf-8")


class Launcher:
    def __init__(self, path, source, lang="en"):
        self.root, self.lang = path, lang
        path.mkdir(parents=True, exist_ok=False)
        (path / "portable.txt").touch()
        self.exe = path / "bin" / source.name
        self.exe.parent.mkdir()
        shutil.copy(source, self.exe)
        for lib in source.parent.glob("*.dll"):
            shutil.copyfile(lib, self.exe.parent / lib.name)
        self.strings = json.loads((Path(__file__).resolve().parents[1] / "lang" / (lang + ".json")).read_text("utf-8"))["strings"]
        self.env = {k: v for k, v in os.environ.items() if not k.startswith(("SLY", "SAFEHOUSE_", "PROJECTCANE"))}
        for key in ("HOME", "USERPROFILE", "APPDATA", "LOCALAPPDATA", "XDG_DATA_HOME", "XDG_CONFIG_HOME",
                    "XDG_CACHE_HOME", "XDG_STATE_HOME", "TEMP", "TMP"):
            self.env[key] = str(path)
        self.env["SAFEHOUSE_LANGUAGE"] = lang
        self.env["PROJECTCANE_TEST_PROMPT_FAMILY"] = "xbox"

    def prepare(self, game, region="europe", scale=1):
        self.game = "sly%d" % game
        self.user = self.root / "data/user" / self.game
        self.saves = self.user / "Saves"
        self.saves.mkdir(exist_ok=True, parents=True)
        self.config = self.root / "data/config/launcher.json"
        write_json(self.config, dict(check_updates=False, ui_scale=scale, language=self.lang, regions={self.game: region}))
        # Only the slot schema is needed. There are no game files in the fixture.
        if game == 1:
            # One record layout on every disc: the importer only needs an installed game.
            self.user = self.root / "data/user"
            self.saves = self.user / "Saves"
            self.saves.mkdir(exist_ok=True)
            for key, serial, sha in (
                    ("europe", "SCES_509.17", "cfab20b47a0b9ae1c9eb47d278a48704ca8e272505594c6705de1525a7cccb91"),
                    ("usa", "SCUS_971.98", "d4ba3ce30047ffb2a825ef13d37a48c4df63aa57977157a194f66bd0b859796c")):
                directory = self.root / "data/installations" / ("sly1-" + key)
                write_json(directory / "installation.json", dict(schema=1, disc=serial, disc_sha256=sha,
                           asset_version=ASSET_VERSION))
                write_json(directory / "extraction_manifest.json", dict(schemaVersion=1))
            return
        two = game == 2
        world, length, total = ("Front End", 20632, 2582452) if two else ("dvd_menu", 21764, 2978085)
        records = bytearray(12000)
        struct.pack_into("<H", records, len(records) - 6, length)
        n, tail = divmod(total - sum(records), 255)
        records[:n] = b"\xff" * n
        records[n] = tail
        table = struct.pack("<HH", 0, len(records) // 10) + records
        for key, name, sha in (
                ("europe", "Europe v1.00", "329e5df6e6d9524cac8391a900fa96703fc9a8be" if two else "f0a74251b4c13f9fa040565db7bef0439ff3cb7e"),
                ("usa", "USA", "de2af92a54de71e33edc8a160c31c0337a95e6f5" if two else "5941b7877e6bf5dfb8acb2d04a3c5059367f385b")):
            directory = self.root / "data/installations" / (self.game + "-" + key)
            write_json(directory / "installation.json", dict(schema=1, game=self.game, layout="files",
                       asset_version=4 if two else 3, disc_sha1=sha, region=name))
            write_json(directory / "extraction_manifest.json", dict(game=self.game, format_version=3, region=name, worlds=[]))
            progress = directory / "Worlds" / world / "World/Progress.bin"
            progress.parent.mkdir(parents=True, exist_ok=True)
            progress.write_bytes(table)

    def shot(self, name, source=None, click=None, size="960x600"):
        screen = self.root / (name + ".png")
        layout = screen.with_suffix(".json")
        cmd = [self.exe, "--screenshot", screen, "--dump-layout", layout, "--live", "--screen", "game",
               "--game", self.game, "--language", self.lang, "--size", size, "--delay", "0.35"]
        if source:
            cmd.extend(["--drop-save", source])
        if click:
            cmd.extend(["--pointer-mouse", "w " * 22 + "d%d,%d u " % click + "w " * 16])
        proc = subprocess.run(cmd, cwd=self.root, env=self.env, stdout=subprocess.PIPE,
                              stderr=subprocess.STDOUT, timeout=100, creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0))
        assert not proc.returncode, (name, proc.returncode, proc.stdout[-600:])
        data = json.loads(layout.read_text("utf-8-sig"))
        assert data["view"] == "game", (name, data["view"])
        return data["entries"]

    def point(self, entries, key):
        btn = next(x for x in reversed(entries) if x["label"] == self.strings.get(key, key))
        return int(btn["x"] + btn["w"] / 2), int(btn["y"] + btn["h"] / 2)

    def preview(self, entries):
        labels = [x["label"] for x in entries]
        return self.strings["Cancel"] in labels and self.strings["Import save"] in labels


def run(r, game, path, other):
    r.prepare(game)
    files = generate(path, game)
    one = game == 1
    name = "slot%d.sav" if one else "save%d"
    slot = r.saves / (name % 3)
    occupied = {r.saves / (name % 1): b"private", r.saves / "save2.mods.json": b"{}"}
    for f, b in occupied.items():
        f.write_bytes(b)
    prefix = r.game + "-"
    sample = raw = files["raw"].read_bytes()
    if one:  # the runtime's own header in front; such a file is taken too
        sample = sly1_slot(raw)
        (path / "slot9.sav").write_bytes(sample)
        assert r.preview(r.shot(prefix + "slot-file", path / "slot9.sav"))
        (path / "slot8.sav").write_bytes(sample[:-9] + bytes([sample[-9] ^ 1]) + sample[-8:])
        assert not r.preview(r.shot(prefix + "slot-damaged", path / "slot8.sav"))
        for serial in ("BESCES-50917", "BISCPS-15036", "BKSCKA-20004"):  # the other discs' folders
            other_disc = path / (serial + ".psu")
            other_disc.write_bytes(_psu(serial + "YAOTWTD!", raw))
            assert r.preview(r.shot(prefix + serial, other_disc)), serial
    for key in ("raw", "folder", "ps2", "ps2_no_spare", "card", "beside", "psu", "psv", "zip"):
        rows = r.shot(prefix + key, files[key])
        assert r.preview(rows) and not slot.exists(), key
    r.shot(prefix + "cancel", files["zip"], r.point(rows, "Cancel"))
    assert not slot.exists()
    button = r.point(rows, "Import save")
    for case in ("confirm", "duplicate"):
        if case == "duplicate":
            # Use the other installation and exercise its own layout lookup.
            config = json.loads(r.config.read_text("utf-8"))
            config["regions"][r.game] = "usa"
            write_json(r.config, config)
            preview = r.shot(prefix + "usa", files["zip"])
            assert r.preview(preview)
            button = r.point(preview, "Import save")
        r.shot(prefix + case, files["zip"], button)
        assert slot.read_bytes() == sample and not (r.saves / (name % 4)).exists(), case
    single = path / (prefix + "slot2")
    single.mkdir()
    (single / "save2").write_bytes(raw)
    assert r.preview(r.shot(prefix + "folder-slot2", single))
    snapshot = path / (prefix + "invalid.p2s.backup")
    snapshot.write_bytes(raw)
    assert not r.preview(r.shot(prefix + "snapshot", snapshot))
    for case in ("bad_crc", "traversal", "cycle", "bad_fat"):
        assert not r.preview(r.shot(prefix + case, files[case])), case
    empty = raw[:8] + bytes(len(raw) - 8) if one else bytes(len(raw) - 8) + raw[-8:]
    for case, bad in (("layout", raw[:-1] + bytes([raw[-1] ^ 1])), ("empty", empty), ("wrong", other),
                      ("truncated", raw[:-1])):
        p = path / (case + ".sav")
        p.write_bytes(bad)
        assert not r.preview(r.shot(prefix + case, p)), case
    assert all(f.read_bytes() == b for f, b in occupied.items())
    assert slot.read_bytes() == sample and not (r.saves / (name % 4)).exists()
    assert not (path / "save1").exists() and not (r.root / "save1").exists()
    print(prefix, "OK", flush=True)


if __name__ == "__main__":
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("launcher", type=Path)
    ap.add_argument("output", type=Path)
    ap.add_argument("--language", default="en")
    ap.add_argument("--games", type=int, nargs="+", choices=(1, 2, 3), default=(1, 2, 3))
    args = ap.parse_args()
    launcher = Launcher(args.output.resolve(), args.launcher.resolve(strict=True), args.language)
    with tempfile.TemporaryDirectory(dir=launcher.root) as tmp:
        for i in args.games:
            run(launcher, i, Path(tmp), bytes(0x6808 if i == 2 else 0x5408))
