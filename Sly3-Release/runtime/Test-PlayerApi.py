"""Verify the C++ player, entity and diagnostics imports with a real PAL or USA Test World input replay.

Usage: python Test-PlayerApi.py RUNTIME_EXE CLI_EXE PAL_DATA_DIR EVIDENCE_DIR
Each case uses a new project, installed .sly3mod and disposable user directory.
The first replay supplies the engine's frame dump as the independent reference.
"""
import argparse
import hashlib
import json
import math
import os
from pathlib import Path
import subprocess
import tempfile


FRAMES = 200
INPUT = "LX=255@60+40,RX=255@140+40"
GUEST = r'''#include <sly/sdk.h>
#include "reference.hpp"

static unsigned updates;
int sly_mod_init() { return SLY_OK; }

void sly_mod_update(float) {
    ++updates;
    if (updates == 1) {
        if (sly::log(9, "bad level") != SLY_E_INVALID_ARGUMENT ||
            sly::log(SLY_LOG_INFO, "bad\nline") != SLY_E_INVALID_ARGUMENT ||
            sly_runtime_log(SLY_LOG_INFO, nullptr, 3) != SLY_E_INVALID_ARGUMENT ||
            sly_runtime_log(SLY_LOG_INFO, "OK", 161) != SLY_E_INVALID_ARGUMENT)
            __builtin_trap();
        for (int i = 0; i < 4; ++i)
            if (sly::log(SLY_LOG_INFO, "checking 100%") != SLY_OK) __builtin_trap();
        if (sly::log(SLY_LOG_ERROR, "over quota") != SLY_E_LIMIT) __builtin_trap();
    }
    if (updates == 2 && sly::log(SLY_LOG_INFO, "over quota") != SLY_E_LIMIT) __builtin_trap();
    if (updates == 61 && sly::log(SLY_LOG_WARNING, "window renewed") != SLY_OK) __builtin_trap();
    constexpr sly_handle_t sentinel = 0x12345678abcdef01ULL;
    sly_handle_t actor = sentinel;
    int status = sly_player_get_entity(&actor);
    if (playerRead) {
        if (status != SLY_OK || !actor || actor == sentinel) __builtin_trap();
    } else if (status != SLY_E_DENIED || actor != sentinel) __builtin_trap();

    sly_vec3_t p = {-10.f, 42.f, -77.f};
    status = sly_entity_get_position(actor, &p);
    if (!entityRead) {
        if (status != SLY_E_DENIED || p.x != -10.f || p.y != 42.f || p.z != -77.f)
            __builtin_trap();
    } else {
        if (status != SLY_OK || !__builtin_isfinite(p.x) ||
            !__builtin_isfinite(p.y) || !__builtin_isfinite(p.z)) __builtin_trap();
        // The game dumps frame n before stepping it. Update n reads the result
        // of that step, which appears in the dump at the start of frame n+1.
        if (updates < frames) {
            const auto& want = reference[updates];
            if (__builtin_fabsf(p.x - want.x) > .01f ||
                __builtin_fabsf(p.y - want.y) > .01f ||
                __builtin_fabsf(p.z - want.z) > .01f) __builtin_trap();
        }
    }
    sly::entity::State state{};
    state.oid = -15;
    state.velocity.x = -17.f;
    if (entityRead) {
        if (sly::entity::state(sentinel, state) != SLY_E_STALE_HANDLE ||
            state.oid != -15 || state.velocity.x != -17.f) __builtin_trap();
        if (sly::entity::state(actor, state) != SLY_OK || state.oid != 24 ||
            !(state.flags & SLY_ENTITY_CONTROLLED) || (state.flags & SLY_ENTITY_DRIVEN_VEHICLE) ||
            !(state.flags & SLY_ENTITY_HAS_VELOCITY) ||
            !__builtin_isfinite(state.velocity.x) || !__builtin_isfinite(state.velocity.y) ||
            !__builtin_isfinite(state.velocity.z) || state.position.x != p.x ||
            state.position.y != p.y || state.position.z != p.z) __builtin_trap();
    } else if (sly::entity::state(actor, state) != SLY_E_DENIED ||
               state.oid != -15 || state.velocity.x != -17.f) __builtin_trap();
    if (updates == frames - 1) {
        int result = entityRead ? sly::hud::message("Player position verified")
                                : sly::hud::message("Read permission checks passed");
        if (result != SLY_OK) __builtin_trap();
    }
}

void sly_mod_shutdown() {
    // Teardown revokes host calls before entering the callback and then
    // releases the owner's HUD automatically.
    if (updates != frames || sly::hud::clear() != SLY_E_DENIED) __builtin_trap();
}
'''


def verify(ok, reason):
    if not ok:
        raise RuntimeError(reason)


def replay(path):
    frame = -1
    player, camera = {}, {}
    for line in path.read_text(encoding="ascii").splitlines():
        fields = line.split()
        if fields[0] == "F":
            frame = int(fields[1])
        elif fields[0] == "C":
            camera[frame] = tuple(map(float, fields[1:4]))
        elif len(fields) == 6 and fields[1] == "24":
            verify(frame not in player, f"Ambiguous player on frame {frame}")
            player[frame] = tuple(map(float, fields[3:]))
    for trace in (player, camera):
        verify(trace.keys() == set(range(FRAMES)), f"Missing frames in {path}")
        verify(all(math.isfinite(x) for pos in trace.values() for x in pos), f"Invalid data in {path}")
    travel = math.dist(player[50][:2], player[140][:2])
    orbit = math.dist(camera[140], camera[180])
    drift = max(math.dist(player[140], player[i]) for i in range(140, FRAMES))
    verify(travel > 200 and orbit > 400 and drift < 1,
           f"Expected movement then camera rotation with player stationary: {travel=} {orbit=} {drift=}")
    return player, dict(player_cm=travel, camera_cm=orbit, stationary_drift_cm=drift)


def run(args, folder, permissions, baseline):
    folder.mkdir()
    mods = folder / "Mods"
    mods.mkdir()
    env = {k: v for k, v in os.environ.items() if not k.upper().startswith(("SLY2", "SLY3"))}
    env.update(TEMP=str(folder), TMP=str(folder), SDL_AUDIODRIVER="dummy", SLY3_DUMPOIDS=",24,")

    def invoke(label, *cmd):
        log = folder / f"{label}.log"
        with log.open("wb") as stream:
            result = subprocess.run(cmd, cwd=folder, env=env, timeout=180, stdout=stream,
                                    stderr=subprocess.STDOUT, creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0))
        verify(result.returncode == 0, f"{label} exited {result.returncode}, see {log}")
        return log.read_text(encoding="utf-8", errors="replace")

    project = folder / "source" / "position.slyn"
    invoke("new", args.cli, "new", project, "--region", "USA" if args.usa else "Europe")
    manifest = project.parent / "manifest.json"
    doc = json.loads(manifest.read_text(encoding="utf-8"))
    doc["permissions"] = ["runtime.basic", "hud.write", *permissions]
    manifest.write_text(json.dumps(doc, indent=2), encoding="utf-8")
    (project.parent / "src" / "main.cpp").write_text(GUEST, encoding="utf-8")
    header = (f"constexpr unsigned frames = {FRAMES};\n"
              f"constexpr bool playerRead = {int('player.read' in permissions)};\n"
              f"constexpr bool entityRead = {int('entity.read' in permissions)};\n")
    if "entity.read" in permissions:
        header += "constexpr sly_vec3_t reference[frames] = {\n"
        for i in range(FRAMES):
            header += "    {%0.3ff, %0.3ff, %0.3ff},\n" % baseline[i]
        header += "};\n"
    else:
        header += "extern const sly_vec3_t reference[frames];\n"
    (project.parent / "include" / "reference.hpp").write_text(header, encoding="utf-8")
    invoke("build", args.cli, "build", project)
    archive, = (project.parent / "dist").glob("*.sly3mod")
    info = json.loads(invoke("inspect", args.cli, "library", "inspect", archive))
    verify(info["Kind"] == "hud" and info["Permissions"] == doc["permissions"], info)
    invoke("install", args.cli, "library", "install", mods, archive, info["Digest"])
    invoke("enable", args.cli, "library", "enable", mods, info["Id"], info["Digest"])
    image = folder / "proof.png"
    log = invoke("game", args.runtime, "--data-dir", args.data, "--user-dir", folder, "--mods", mods,
                 "--headless", "--fixed-dt", "--renderer", "opengl", "--size", "1280x720",
                 "--mod-test-world", "--no-mod-packages", "--guest-library", mods, "--guest-required", "position",
                 "--press", INPUT, "--frames", str(FRAMES), "--frame-dump", "frames.txt", "--screenshot", image)
    # Only the PAL build prints the disc banner. Verify both the real game
    # installation and the package target on either edition.
    disc = json.loads((args.data / "extraction_manifest.json").read_bytes())
    region = "USA" if args.usa else "Europe"
    verify(disc["game"] == "sly3" and disc["region"] == region and (args.data / disc["executable"]).is_file(), disc)
    verify(info["Regions"] == [region] and ("disc: Europe" in log) != args.usa, "Wrong disc or package region")
    edition = () if args.usa else ("SCES-53409",)
    verify(log.count("sly-mod [position] info: checking 100%") == 4, "Missing or duplicate guest logs")
    verify("over quota" not in log and "bad level" not in log, "Invalid diagnostic was printed")
    for marker in (*edition, "sly-mod [position] warning: window renewed", "mod test world: Sly 24 and native test floor ready",
                   "guest initialized, world 4", "sly-runtime: active position ", f"{FRAMES} frames: update",
                   "guest stopped, HUD 0 bytes", "sly-runtime: released position"):
        verify(marker in log, f"Missing {marker!r}, see {folder / 'game.log'}")
    for marker in ("quarantined", "guest shutdown failed", "guest rejected"):
        verify(marker not in log, f"Unexpected {marker!r}, see {folder / 'game.log'}")
    verify(image.read_bytes().startswith(b"\x89PNG\r\n\x1a\n"), f"Invalid screenshot {image}")
    player, result = replay(folder / "frames.txt")
    if baseline is not None:
        verify(player == baseline, f"Read-only guest changed player trace, see {folder}")
    result.update(package_sha256=hashlib.sha256(archive.read_bytes()).hexdigest(),
                  permissions=info["Permissions"], frames=FRAMES, presses=INPUT)
    (folder / "result.json").write_text(json.dumps(result, indent=2), encoding="utf-8")
    print("PASS", folder.name, result, flush=True)
    return player


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for key in ("runtime", "cli", "data", "evidence"):
        parser.add_argument(key, type=lambda s: Path(s).resolve(strict=True))
    parser.add_argument("--usa", action="store_true", help="Build and test the USA edition")
    args = parser.parse_args()
    root = Path(tempfile.mkdtemp(prefix="player-", dir=args.evidence))
    print(root, flush=True)
    trace = run(args, root / "no-read", [], None)
    run(args, root / "player-only", ["player.read"], trace)
    run(args, root / "position", ["player.read", "entity.read"], trace)
