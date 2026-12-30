"""Verify gadget.read against a real Sly 3 WAMR Test World in a disposable profile.

Run with RUNTIME_EXE CLI_EXE DATA_DIR EVIDENCE_FOLDER. SLY3_GADGETS and
SLY3_GADGETSLOTS are native test inputs, never permissions granted to a mod.
The probe cannot install an item, change controls or modify progress.
"""
import argparse
import hashlib
import json
import os
from pathlib import Path
import subprocess
import tempfile


GUEST = r'''#include <sly/sdk.h>
#include "case.hpp"

static unsigned frames;
static unsigned down, up, accepted;
static unsigned last[3];

static void check(bool valid) {
    if (!valid) __builtin_trap();
}

int sly_mod_init() { return SLY_OK; }

void sly_mod_update(float) {
    ++frames;
    if (frames < 12) return;
    if (frames == 12) {
        sly::gadget::State untouched{11, 12, 13, 14};
        check(sly::gadget::state(67, untouched) == SLY_E_INVALID_ARGUMENT);
        check(sly::gadget::state(0, untouched) == SLY_E_INVALID_ARGUMENT);
        check(sly_gadget_get_state(33, nullptr) == SLY_E_INVALID_ARGUMENT);
        check(untouched.owned == 11 && untouched.assignedMask == 12 &&
              untouched.heldMask == 13 && untouched.acceptedSerial == 14);
        sly_handle_t player = 99;
        check(sly_player_get_entity(&player) == SLY_E_DENIED && player == 99);
    }
    if (frames >= 12 && frames < 56) {
        unsigned id = frames - 6;
        sly::gadget::State item{};
        const int status = sly::gadget::state(id, item);
        if (!usa && id == 37) check(status == SLY_E_INVALID_ARGUMENT);
        else {
            check(status == SLY_OK && item.owned <= 1);
            if (grantAll) check(item.owned == 1);
            else if (id == 33) check(!item.owned);
            if (id == 11 || id == 19 || id == 27 || id == 28 || id >= 41)
                check(!item.assignedMask && !item.heldMask && !item.acceptedSerial);
        }
    }
    for (unsigned i = 0; i < 3; ++i) {
        const unsigned bit = 1u << i;
        sly::gadget::State s{};
        check(sly::gadget::state(items[i], s) == SLY_OK);
        check(s.assignedMask == bit && !(s.heldMask & ~bit));
        if (s.heldMask) down |= bit;
        else if (down & bit) up |= bit;
        if (s.acceptedSerial) accepted |= bit;
        check(s.acceptedSerial >= last[i] && s.acceptedSerial <= 1);
        last[i] = s.acceptedSerial;
    }
    if (frames == 185) {
        check(accepted == accepts && down == held && up == held);
        check(sly::hud::message("Gadget reads and slot actions verified") == SLY_OK);
    }
}

void sly_mod_shutdown() {
    check(frames >= 185 && accepted == accepts && down == held && up == held);
    sly::gadget::State untouched{55};
    check(sly::gadget::state(items[0], untouched) == SLY_E_DENIED && untouched.owned == 55);
}
'''


LIMIT = r'''#include <sly/sdk.h>
int sly_mod_init() { return SLY_OK; }
void sly_mod_update(float) {
    for (unsigned attempt = 0; attempt < 129; ++attempt)
        sly_gadget_get_state(33, nullptr);
}
void sly_mod_shutdown() {}
'''


def verify(condition, detail):
    if not condition:
        raise RuntimeError(detail)


def run(args, root, name, items, accepts, held, buttons, grant_all=True):
    folder = root / name
    folder.mkdir()
    mods = folder / "Mods"
    mods.mkdir()
    env = {k: v for k, v in os.environ.items() if not k.upper().startswith(("SLY2", "SLY3"))}
    env.update(TEMP=str(folder), TMP=str(folder), SDL_AUDIODRIVER="dummy", SLY2N_GADGETPRINT="1",
               SLY3_GADGETSLOTS=",".join(map(str, items)))
    if grant_all:
        env["SLY3_GADGETS"] = "1"

    def invoke(label, *cmd, reject=False):
        log = folder / f"{label}.log"
        with log.open("wb") as stream:
            result = subprocess.run(cmd, cwd=folder, env=env, timeout=180, stdout=stream,
                                    stderr=subprocess.STDOUT, creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0))
        verify((result.returncode != 0) == reject, f"{label} exited {result.returncode}, see {log}")
        return log.read_text(encoding="utf-8", errors="replace")

    frames = 205
    disc = json.loads((args.data / "installation.json").read_text(encoding="utf-8-sig"))["disc"]
    verify(disc in ("SCES_534.09", "SCUS_974.64"), f"Unexpected installation {disc}")
    usa = disc == "SCUS_974.64"
    project = folder / "source" / "watch.slyn"
    # Create a standalone sample with both regional targets, then replace its permissions and source.
    invoke("new", args.cli, "sample", "camera", project)
    manifest = project.parent / "manifest.json"
    doc = json.loads(manifest.read_text(encoding="utf-8"))
    (project.parent / "src" / "main.cpp").write_text(LIMIT if name == "limit" else GUEST, encoding="utf-8")
    (project.parent / "include" / "case.hpp").write_text(
        "constexpr unsigned items[] = {" + ", ".join(map(str,items)) + "};\n"
        f"constexpr unsigned accepts = {accepts}, held = {held};\n"
        f"constexpr bool grantAll = {int(grant_all)}, usa = {int(usa)};\n", encoding="utf-8")
    for label, perms in (("bad-grant", ["player.read"]), ("duplicate", ["gadget.read", "gadget.read"]),
                         ("misordered", ["gadget.read", "player.read"]), ("build", ["gadget.read"])):
        doc["permissions"] = ["runtime.basic", "hud.write", *perms]
        manifest.write_text(json.dumps(doc, indent=2), encoding="utf-8")
        log = invoke(label, args.cli, "build", project, reject=label != "build")
        if label != "build":
            verify("gadget.read" in log, log)
    archive, = (project.parent / "dist").glob("*.sly3mod")
    info = json.loads(invoke("inspect", args.cli, "library", "inspect", archive))
    verify(info["Kind"] == "hud" and info["Permissions"] == doc["permissions"], info)
    invoke("install", args.cli, "library", "install", mods, archive, info["Digest"])
    invoke("enable", args.cli, "library", "enable", mods, info["Id"], info["Digest"])
    image = folder / "proof.png"
    log = invoke("game", args.runtime, "--data-dir", args.data, "--user-dir", folder, "--mods", mods,
                 "--headless", "--fixed-dt", "--renderer", "opengl", "--size", "1280x720",
                 "--mod-test-world", "--no-mod-packages", "--guest-library", mods, "--guest-required", "watch",
                 "--press", buttons, "--frames", str(frames), "--screenshot", image)
    if name == "limit":
        verify("sly-runtime: active watch " in log and "quarantined guest" in log
               and "host call limit exceeded" in log and f"{frames} frames: update" in log,
               f"Expected a single quarantined observer with no game interruption, see {folder / 'game.log'}")
        print("PASS", name, disc, flush=True)
        return
    for marker in ("mod test world: Sly 24 and native test floor ready",
                   "guest initialized, world 4", "sly-runtime: active watch ", f"{frames} frames: update",
                   "guest stopped, HUD 0 bytes", "sly-runtime: released watch"):
        verify(marker in log, f"Missing {marker!r}, see {folder / 'game.log'}")
    for marker in ("quarantined", "guest shutdown failed", "guest rejected"):
        verify(marker not in log, f"Unexpected {marker!r}, see {folder / 'game.log'}")
    verify(image.read_bytes().startswith(b"\x89PNG\r\n\x1a\n"), f"Invalid screenshot {image}")
    result = dict(disc=disc, package_sha256=hashlib.sha256(archive.read_bytes()).hexdigest(),
                  runtime_sha256=hashlib.sha256(args.runtime.read_bytes()).hexdigest(),
                  permissions=info["Permissions"], frames=frames, presses=buttons, grant_all=grant_all,
                  slots=items,accepted_mask=accepts,held_and_released=held)
    (folder / "result.json").write_text(json.dumps(result, indent=2), encoding="utf-8")
    print("PASS", name, result, flush=True)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--case", choices=["held","mixed","outfits","empty","limit","all"], default="all")
    for key in ("runtime", "cli", "data", "evidence"):
        parser.add_argument(key, type=lambda s: Path(s).resolve(strict=True))
    args = parser.parse_args()
    root = Path(tempfile.mkdtemp(prefix="gadget-", dir=args.evidence))
    print(root, flush=True)
    buttons = "L1@65+20,L2@110+20,R2@155+20"
    if args.case in ("held", "all"):
        run(args, root, "held", [33,32,34], 7, 7, buttons)
    if args.case in ("mixed", "all"):
        # The Test World has no treasure map. A real press there must be rejected.
        run(args, root, "mixed", [35,36,38], 5, 1, buttons)
    if args.case in ("outfits", "all"):
        run(args, root, "outfits", [38,39,40], 7, 0, buttons)
    if args.case in ("empty", "all"):
        run(args, root, "empty", [33,32,34], 0, 0, "LX=255@60+40", False)
    if args.case in ("limit", "all"):
        run(args, root, "limit", [33,32,34], 0, 0, "LX=255@60+40", False)
