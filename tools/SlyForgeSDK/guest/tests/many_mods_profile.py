"""Replay a many_mods.py output in the development build using its own process ID.

python -B many_mods_profile.py GAME CLI PAL_DATA MANY_MODS_OUTPUT
"""
import hashlib
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import time


def main(game, cli, data, library):
    root = Path(tempfile.mkdtemp(prefix="profile-", dir=library))
    print(root, flush=True)
    mods = library / "staged/Mods"
    expected = json.loads((library / "approved.json").read_bytes())
    assert len(expected) in (17, 129) and (data / "SCES_534.09").is_file()
    env = {k: v for k, v in os.environ.items() if not k.startswith(("SLY", "SAFEHOUSE"))}
    # SHGetKnownFolderPath resolves the discovery file under USERPROFILE.
    # Keep both the game's session and the client's read in this test tree.
    local, roaming = root / "AppData/Local", root / "AppData/Roaming"
    local.mkdir(parents=True)
    roaming.mkdir()
    env.update(USERPROFILE=str(root), APPDATA=str(roaming), LOCALAPPDATA=str(local),
               TEMP=str(root), TMP=str(root))
    env.update(SDL_AUDIODRIVER="dummy", SLY2N_AUTOSAVEDIR=str(root / "writes"),
               SAFEHOUSE_CRASH_DIR=str(root / "crash"))
    args = [game, "--data-dir", data, "--user-dir", root, "--mods", mods, "--no-mod-packages",
            "--mod-test-world", "--headless", "--fixed-dt", "--frames", "3600", "--dev-inspect",
            "--guest-library", mods, "--guest-required", min(expected)]
    options = dict(cwd=root, env=env, creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0))
    (root / "command.json").write_text(json.dumps(list(map(str, args)), indent=2))
    with (root / "game.log").open("wb") as stream, subprocess.Popen(
            args, stdout=stream, stderr=subprocess.STDOUT, **options) as process:
        deadline = time.monotonic() + 90
        last_error = b""
        while process.poll() is None and time.monotonic() < deadline:
            time.sleep(.25)
            reply = subprocess.run([cli, "profile", str(process.pid)], capture_output=True,
                                   timeout=15, **options)
            if reply.returncode != 0:
                last_error = reply.stderr[-500:]
                continue
            result = json.loads(reply.stdout)
            if result["ticks"] >= 20 and all(row["callbacks"] for row in result["mods"]):
                break
        else:
            raise RuntimeError(f"No live profile for the test process in {root}: {last_error!r}")
        (root / "profile.json").write_bytes(reply.stdout)
        assert result["pid"] == process.pid and result["worldSerial"]
        assert result["budgetNs"] == 2_000_000 and result["updateInstructionLimit"] == 100_000
        assert result["hostCallLimit"] == 128 and result["serviceCallLimit"] == 8
        rows = result["mods"]
        assert len(rows) == len(expected) and {row["modId"] for row in rows} == set(expected)
        assert all(row["active"] and not row["reason"] and row["kind"] == "hud"
                   and row["hostCalls"] and 0 < row["memoryBytes"] <= 16 * 1024 * 1024 for row in rows)
        assert sum(row["elapsedNs"] for row in rows) == result["elapsedNs"]
        assert process.wait(timeout=180) == 0
    log = (root / "game.log").read_text(errors="replace")
    assert "disc: Europe " in log and "native test floor ready" in log and "quarantined" not in log
    summary = dict(exeSha256=hashlib.sha256(game.read_bytes()).hexdigest(),
                   cliAssemblySha256=hashlib.sha256(cli.with_suffix(".dll").read_bytes()).hexdigest(),
                   active=len(rows), ticks=result["ticks"])
    (root / "report.json").write_text(json.dumps(summary, indent=2))
    print("PASS", len(rows), "independent mods profiled at tick", result["ticks"])


if __name__ == "__main__":
    main(*(Path(p).resolve(strict=True) for p in sys.argv[1:]))
