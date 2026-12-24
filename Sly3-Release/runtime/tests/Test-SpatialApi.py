"""Replay a C++ spatial probe with and without grants in the PAL or USA Test World."""
import argparse
import json
import os
from pathlib import Path
import subprocess
import tempfile


GUEST = r'''#include <sly/spatial.h>

static unsigned frame;
int sly_mod_init() { return SLY_OK; }
void sly_mod_shutdown() {}

static void check(bool result) {
    if (!result) __builtin_trap();
}
static bool near(float actual, float expected) {
    return __builtin_fabsf(actual - expected) < .02f;
}

void sly_mod_update(float) {
    ++frame;
    constexpr sly_vec3_t p{3000, 1000, 300}, q{3000, 1000, -300}, down{0, 0, -2};
    sly::spatial::Hit hit{91};
    sly::spatial::Contacts contacts{92};
    sly::spatial::Depth water{93};
    sly::spatial::Zone zone{94};
    sly::spatial::Path path{95};
    if (frame == 10) {
        int rc = sly::physics::raycast(p, down, 600, hit);
        if (granted) check(rc == SLY_OK && hit.hit == 1 && near(hit.distance, 300) &&
                           near(hit.position.z, 0) && near(hit.normal.z, 1));
        else check(rc == SLY_E_DENIED && hit.hit == 91);
    } else if (frame == 11) {
        int rc = sly::physics::overlap(25, {p.x, p.y, 10}, contacts);
        if (granted) check(rc == SLY_OK && contacts.count == 1 && !contacts.truncated &&
                           near(contacts.items[0].normal.z, 1));
        else check(rc == SLY_E_DENIED && contacts.count == 92);
    } else if (frame == 12) {
        int rc = sly::physics::sweep(25, p, q, hit);
        if (granted) check(rc == SLY_OK && hit.hit == 1 && near(hit.distance, 275) &&
                           near(hit.position.z, 25) && near(hit.normal.z, 1));
        else check(rc == SLY_E_DENIED && hit.hit == 91);
    } else if (frame == 13) {
        int rc = sly::water::getDepth(p, water);
        if (granted) check(rc == SLY_OK && !water.submerged && water.depth == 0);
        else check(rc == SLY_E_DENIED && water.submerged == 93);
    } else if (frame == 14) {
        sly_handle_t world{};
        if (granted) check(sly::currentWorld(world) == SLY_OK && world);
        int rc = sly::world::getZone(world, p, zone);
        if (granted) check(rc == SLY_OK && !zone.found);
        else check(rc == SLY_E_DENIED && zone.found == 94);
    } else if (frame == 15) {
        int rc = sly::navigation::findPath(p, q, sly::navigation::PointAgent, path);
        // The Test World removes the level's authored navigation mesh.
        if (granted) check(rc == SLY_OK && path.count == 0);
        else check(rc == SLY_E_DENIED && path.count == 95);
    } else if (frame == 16 && granted) {
        check(sly::world::getZone(~0ULL, p, zone) == SLY_E_STALE_HANDLE && zone.found == 94);
    } else if (frame == 17 && granted) {
        check(sly::physics::raycast(p, {}, 600, hit) == SLY_E_INVALID_ARGUMENT && hit.hit == 91);
        check(sly::physics::sweep(-1, p, q, hit) == SLY_E_INVALID_ARGUMENT && hit.hit == 91);
    } else if (frame == 18 && granted) {
        check(sly::physics::overlap(__builtin_nanf(""), p, contacts) == SLY_E_INVALID_ARGUMENT &&
              contacts.count == 92);
        check(sly::navigation::findPath(p, q, 9, path) == SLY_E_UNSUPPORTED && path.count == 95);
    } else if (frame == 19 && granted) {
        check(sly_mod_command(101, &p, sizeof(p), &hit, sizeof(hit)) == SLY_E_INVALID_ARGUMENT && hit.hit == 91);
        check(sly_mod_command(104, &p, sizeof(p), &water, 1) == SLY_E_INVALID_ARGUMENT && water.submerged == 93);
    } else if (frame == 20 && granted) {
        // The Test World floor ends at x=24000. The center line misses
        // the floor but the swept sphere hits its top edge (15-20-25).
        check(sly::physics::sweep(25, {24015, 0, 100}, {24015, 0, -100}, hit) == SLY_OK &&
              hit.hit == 1 && near(hit.distance, 80) && near(hit.normal.x, .6f) && near(hit.normal.z, .8f));
    } else if (frame == 21 && granted) {
        check(sly::physics::raycast(p, down, 50, hit) == SLY_OK && !hit.hit);
        check(sly::physics::overlap(25, p, contacts) == SLY_OK && !contacts.count);
    } else if (frame == 22) {
        check(sly::log(SLY_LOG_INFO, "Spatial probe passed") == SLY_OK);
    }
}
'''


def run(args, folder, granted):
    folder.mkdir()
    mods = folder / "Mods"
    mods.mkdir()
    env = {k: v for k, v in os.environ.items() if not k.upper().startswith(("SLY2", "SLY3"))}
    env.update(TEMP=str(folder), TMP=str(folder), SDL_AUDIODRIVER="dummy", SLY3_DUMPOIDS=",24,")

    def invoke(label, *cmd):
        log = folder / f"{label}.log"
        with log.open("wb") as stream:
            result = subprocess.run(cmd, cwd=folder, env=env, timeout=180, stdout=stream, stderr=subprocess.STDOUT,
                                    creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0))
        if result.returncode:
            raise RuntimeError(f"{label} exited {result.returncode}, see {log}")
        return log.read_text(encoding="utf-8", errors="replace")

    region = "USA" if args.usa else "Europe"
    project = folder / "source" / "spatial.slyn"
    invoke("new", args.cli, "new", project, "--region", region)
    manifest = project.parent / "manifest.json"
    doc = json.loads(manifest.read_text(encoding="utf-8"))
    doc["permissions"] = ["runtime.basic", "hud.write"]
    if granted:
        doc["permissions"] += ["world.read", "physics.read", "navigation.read"]
    manifest.write_text(json.dumps(doc, indent=2), encoding="utf-8")
    source = f"constexpr bool granted = {int(granted)};\n" + GUEST
    (project.parent / "src" / "main.cpp").write_text(source, encoding="utf-8")
    invoke("build", args.cli, "build", project)
    archive, = (project.parent / "dist").glob("*.sly3mod")
    info = json.loads(invoke("inspect", args.cli, "library", "inspect", archive))
    if info["Permissions"] != doc["permissions"] or info["Regions"] != [region]:
        raise RuntimeError(info)
    invoke("install", args.cli, "library", "install", mods, archive, info["Digest"])
    invoke("enable", args.cli, "library", "enable", mods, info["Id"], info["Digest"])
    log = invoke("game", args.runtime, "--data-dir", args.data, "--user-dir", folder, "--mods", mods,
                 "--headless", "--fixed-dt", "--renderer", "opengl", "--size", "1280x720",
                 "--mod-test-world", "--no-mod-packages", "--guest-library", mods, "--guest-required", "spatial",
                 "--press", "LX=255@8+24", "--frames", "48", "--frame-dump", "frames.txt")
    if ("disc: Europe" in log) == args.usa:
        raise RuntimeError("Unexpected game disc")
    for marker in ("mod test world: Sly 24 and native test floor ready", "sly-runtime: active spatial ",
                   "sly-mod [spatial] info: Spatial probe passed", "48 frames: update", "sly-runtime: released spatial"):
        if marker not in log:
            raise RuntimeError(f"Missing {marker!r}, see {folder / 'game.log'}")
    for marker in ("quarantined", "guest shutdown failed", "guest rejected"):
        if marker in log:
            raise RuntimeError(f"Unexpected {marker!r}, see {folder / 'game.log'}")
    samples = [line for line in (folder / "frames.txt").read_text(encoding="ascii").splitlines()
               if len(line.split()) == 6 and line.split()[1] == "24"]
    if len(samples) != 48 or len(set(tuple(line.split()[3:]) for line in samples)) < 2:
        raise RuntimeError(f"Missing moving player trace in {folder}")
    return samples


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for key in ("runtime", "cli", "data", "evidence"):
        parser.add_argument(key, type=lambda s: Path(s).resolve(strict=True))
    parser.add_argument("--usa", action="store_true")
    args = parser.parse_args()
    disc = json.loads((args.data / "extraction_manifest.json").read_bytes())
    if disc["game"] != "sly3" or disc["region"] != ("USA" if args.usa else "Europe"):
        raise RuntimeError("Unexpected extraction manifest")
    root = Path(tempfile.mkdtemp(prefix="spatial-", dir=args.evidence))
    print(root, flush=True)
    denied = run(args, root / "denied", False)
    if denied != run(args, root / "granted", True):
        raise RuntimeError("Read-only queries changed the player trace")
    print("PASS", disc["region"], "spatial grants, six commands, validation and 48 matching player positions")
