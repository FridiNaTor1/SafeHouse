"""Verify explicit garage commands, ownership and the driver interaction.

python -B Test-GarageControl.py GAME CLI DATA SAMPLES SCRATCH
Use one extracted PAL or USA installation and the corresponding shipped samples.
The only pad input walks the actor to the requested door. Placement, entry,
driving, exit and removal use commands from two isolated guest projects.
A separate Venice run checks blocked ground, cold loading and a second
write issued by a placement callback. No campaign save is loaded.
"""
import json
import math
import os
from pathlib import Path
import re
import shutil
import sys
import tempfile

from addon_independence import COUPE, TAXI, digest, execute, install, require


probe = r'''
namespace api = sly::vehicle;
static sly::command::Ticket ticket;
static const char* message;
static int expected;
static void check(bool passed, const char* stage) {
    if (passed) return;
    unsigned n = 0;
    while (stage[n]) ++n;
    sly_runtime_log(SLY_LOG_ERROR, stage, n);
    __builtin_trap();
}
static void expect(int result, int status, const char* stage) {
    int reply = 7;
    check(result == SLY_OK && ticket &&
          sly::command::getResult(ticket, reply) == SLY_E_NOT_READY && reply == 7, stage);
    message = stage;
    expected = status;
}
int sly_mod_init() { return sly::guest::onEvent(sly::guest::Tick); }
SLY_EVENT(unsigned topic, unsigned frame, unsigned) {
    if (topic != sly::guest::Tick || frame < 140) return;
    if (ticket) {
        int status = 7;
        check(sly::command::getResult(ticket, status) == SLY_OK, "Missing reply");
        if (status != expected) {
            if (status == SLY_E_NOT_READY) sly::log(SLY_LOG_ERROR, "Not ready");
            else if (status == SLY_E_CONFLICT) sly::log(SLY_LOG_ERROR, "Conflict");
            else if (status == SLY_E_STALE_HANDLE) sly::log(SLY_LOG_ERROR, "Expired reference");
            else if (status == SLY_OK) sly::log(SLY_LOG_ERROR, "Unexpected success");
            check(false, message);
        }
        ticket = 0;
    }
    api::Garage ref{};
    api::State state{};
    check(api::getGarage(ref) == SLY_OK && ref.model && api::getState(state) == SLY_OK, "Garage lookup");
    const api::Pose front{330, 0, 0, 0};
    constexpr auto driver = api::Seat::Driver;
    if (!OWNER) {
        if (frame == 385) {
            check(!ref.vehicle && ref.actor, "Foreign vehicle exposed");
            check(api::enter(ref.model, ref.actor, driver, ticket) == SLY_E_STALE_HANDLE, "Foreign entry");
            expect(api::spawn(ref.model, {0, 450, 0, 0}, {}, ticket), SLY_E_CONFLICT, "Other car already present");
        } else if (frame == 783) {
            check(!ref.actor && !ref.vehicle, "Foreign driver exposed");
        } else if (frame == 1080) {
            expect(api::spawn(ref.model, front, {}, ticket), SLY_E_CONFLICT, "Forbidden front placement");
        } else if (frame == 1090) {
            expect(api::spawn(ref.model, {0, 450, 0, 0}, {}, ticket), SLY_OK, "Left placement");
        } else if (frame == 1140) {
            check(ref.vehicle && (state.flags & api::InWorld), "Second vehicle missing");
            sly::log(SLY_LOG_INFO, "Second owner passed");
        }
        return;
    }
    static api::Handle oldCar, car, actor;
    if (frame == 150) {
        check(ref.actor && !ref.vehicle, "Missing actor");
        actor = ref.actor;
        check(api::spawn(actor, front, {}, ticket) == SLY_E_STALE_HANDLE, "Wrong model");
        check(api::spawn(ref.model, {1201, 0, 0, 0}, {}, ticket) == SLY_E_INVALID_ARGUMENT &&
              api::spawn(ref.model, {350, 0, 0, __builtin_nanf("")}, {}, ticket) == SLY_E_INVALID_ARGUMENT &&
              api::spawn(ref.model, front, {125, 36}, ticket) == SLY_E_INVALID_ARGUMENT &&
              api::spawn(ref.model, front, {-1, 35}, ticket) == SLY_E_INVALID_ARGUMENT && !ticket, "Pose bounds");
    } else if (frame == 250) {
        expect(api::spawn(ref.model, {0, 0, 0, 0}, {}, ticket), SLY_E_CONFLICT, "Overlap with driver");
    } else if (frame == 270) {
        expect(api::spawn(ref.model, {450, 80, 100, .45f}, {5, 35}, ticket), SLY_E_CONFLICT, "Snap limit");
    } else if (frame == 290) {
        check(!ref.vehicle, "Invalid placement changed world");
        expect(api::spawn(ref.model, {450, 80, 100, .45f}, {110, 35}, ticket), SLY_OK, "Rotated placement");
    } else if (frame == 350) {
        oldCar = ref.vehicle;
        check(oldCar && actor == ref.actor, "Missing placement");
        check(api::enter(oldCar, actor, api::Seat(1), ticket) == SLY_E_INVALID_ARGUMENT, "Passenger seat");
        check(api::enter(oldCar, ref.model, driver, ticket) == SLY_E_STALE_HANDLE, "Wrong actor");
        expect(api::enter(oldCar, actor, driver, ticket), SLY_E_CONFLICT, "Too far from door");
    } else if (frame == 370) {
        expect(api::exit(oldCar, actor, ticket), SLY_E_CONFLICT, "Exit while walking");
    } else if (frame == 400) {
        expect(api::despawn(ticket), SLY_OK, "Remove first car");
    } else if (frame == 430) {
        check(!ref.vehicle, "First car still present");
        expect(api::spawn(ref.model, front, {}, ticket), SLY_OK, "Second placement");
    } else if (frame == 480) {
        car = ref.vehicle;
        check(car && car != oldCar && actor == ref.actor, "Reused handle");
        check(api::enter(oldCar, actor, driver, ticket) == SLY_E_STALE_HANDLE, "Old placement");
    } else if (frame == 565) {
        expect(api::enter(car, actor, driver, ticket), SLY_OK, "Enter driver seat");
    } else if (frame == 580) {
        check(state.flags & api::Transition, "No door interaction");
        expect(api::enter(car, actor, driver, ticket), SLY_E_CONFLICT, "Already boarding");
    } else if (frame == 760) {
        check(car == ref.vehicle && ref.actor == actor && (state.flags & api::Driving) &&
              !(state.flags & api::Transition), "Driver changed");
        check(api::exit(car, ref.model, ticket) == SLY_E_STALE_HANDLE, "Wrong driver");
        expect(api::enter(car, actor, driver, ticket), SLY_E_CONFLICT, "Seat occupied");
    } else if (frame >= 770 && frame < 820) {
        expect(api::drive(.5f, 0, 0, ticket), SLY_OK, "Drive");
    } else if (frame >= 820 && frame < 850) {
        if (frame == 820) check(state.speedKmh > 18, "No acceleration");
        expect(api::drive(0, 1, 0, ticket), SLY_OK, "Stop");
    } else if (frame == 855) {
        check(state.speedKmh < 1, "Still moving");
        expect(api::exit(car, actor, ticket), SLY_OK, "Exit driver seat");
    } else if (frame == 865) {
        expect(api::exit(car, actor, ticket), SLY_E_CONFLICT, "Already leaving");
    } else if (frame == 1030) {
        check(car == ref.vehicle && ref.actor && ref.actor != actor &&
              (state.flags & api::InWorld) && !(state.flags & api::Driving), "Player not restored");
        check(api::exit(car, actor, ticket) == SLY_E_STALE_HANDLE, "Expired driver");
        expect(api::despawn(ticket), SLY_OK, "Remove second car");
    } else if (frame == 1140) {
        check(!ref.vehicle && ref.actor, "Garage ownership");
        sly::log(SLY_LOG_INFO, "Driver owner passed");
    }
}
'''


limited = r'''
int sly_mod_init() { return sly::guest::onEvent(sly::guest::Tick); }
SLY_EVENT(unsigned topic, unsigned frame, unsigned) {
    if (topic != sly::guest::Tick || frame != 140) return;
    namespace car = sly::vehicle;
    car::Garage g{1, 2, 3};
    sly::command::Ticket t = 4;
    const int rc = car::getGarage(g);
    if (OWNER) {
        if (rc != SLY_OK || !g.model || g.vehicle || !g.actor) __builtin_trap();
    } else if (rc != SLY_E_DENIED || g.model != 1 || g.vehicle != 2 || g.actor != 3) __builtin_trap();
    if (car::spawn(g.model, {450, 0, 0, 0}, {}, t) != SLY_E_DENIED ||
        car::enter(g.vehicle, g.actor, car::Seat::Driver, t) != SLY_E_DENIED ||
        car::exit(g.vehicle, g.actor, t) != SLY_E_DENIED || t != 4) __builtin_trap();
    sly::log(SLY_LOG_INFO, "Permission check passed");
}
'''


street = r'''
namespace car = sly::vehicle;
static sly::command::Ticket ticket;
static bool frontBlocked, loading, done;
int sly_mod_init() { return sly::guest::onEvent(sly::guest::Tick); }
SLY_EVENT(unsigned topic, unsigned frame, unsigned) {
    if (topic != sly::guest::Tick || frame < 60 || done) return;
    car::Garage g{};
    if (car::getGarage(g) != SLY_OK || !g.actor || !g.model) __builtin_trap();
    if (ticket) {
        int status = 7;
        if (sly::command::getResult(ticket, status) != SLY_OK) __builtin_trap();
        ticket = 0;
        if (!frontBlocked) {
            if (status != SLY_E_CONFLICT || g.vehicle) __builtin_trap();
            frontBlocked = true;
        } else if (status == SLY_E_NOT_READY && !g.vehicle) {
            loading = true;
        } else if (status == SLY_OK && loading && g.vehicle) {
            sly::log(SLY_LOG_INFO, "Venice placed after loading");
            done = true;
            return;
        } else __builtin_trap();
    }
    if (frame % 12) return;
    auto pose = frontBlocked ? car::Pose{0, 215, 0, 0} : car::Pose{308.5f, 0, 0, 0};
    if (g.vehicle || car::spawn(g.model, pose, {}, ticket) != SLY_OK) __builtin_trap();
}
'''


def replay(game, cli, data, samples, root, case):
    restricted, venice = case == "limited", case == "venice"
    guest = {"limited": limited, "venice": street, "garage": probe}[case]
    region = json.loads((data / "extraction_manifest.json").read_bytes())["region"]
    edition = {"Europe": "PAL", "USA": "USA"}[region]
    env = {k: v for k, v in os.environ.items() if not k.upper().startswith(("SLY", "SAFEHOUSE"))}
    env.update(dict.fromkeys(("USERPROFILE", "APPDATA", "LOCALAPPDATA", "TEMP", "TMP"), str(root)))
    env.update(SDL_AUDIODRIVER="dummy", SLY2N_AUTOSAVEDIR=str(root / "writes"),
               SAFEHOUSE_CRASH_DIR=str(root / "crash"), SLY3_VEHICLE_SPAWN_TRACE="1",
               SLY3_DUMPOIDS=",24,38546,")
    (root / "Mods").mkdir()
    report = dict(edition=edition, host=digest(game), mods={})
    for key in ((COUPE,) if venice else (COUPE, TAXI)):
        project = root / key
        shutil.copytree(samples / key / edition, project, ignore=shutil.ignore_patterns("dist"))
        path = project / "src/main.cpp"
        source = path.read_text(encoding="utf-8")
        hook = "int sly_mod_init() { return SLY_OK; }"
        require(source.count(hook) == 1, "Expected sample init")
        source = source.replace(hook, guest.replace("OWNER", str(key == COUPE).lower()))
        if venice:
            require(source.count("case Placement:") == 1, "Expected vehicle placement policy")
            source = source.replace("case Placement:", """case Placement: {
                sly::command::Ticket nested = 9;
                if (car::despawn(nested) != SLY_E_BUSY || nested != 9) __builtin_trap();
            }""")
        if key == TAXI:
            source = source.replace("vehicle::Sites::All", "vehicle::Sites::Left")
        path.write_text("#include <sly/garage_control.h>\n" + source, encoding="utf-8")
        path = project / "manifest.json"
        manifest = json.loads(path.read_bytes())
        permissions = ["events.subscribe"]
        if key == COUPE or not restricted:
            permissions.append("vehicle.read")
        if not restricted:
            permissions.append("vehicle.write")
        manifest["permissions"] += permissions
        path.write_text(json.dumps(manifest), encoding="utf-8")
        slyn, = project.glob("*.slyn")
        execute([cli, "build", slyn], root, key + "-build", env)
        archive, = (project / "dist").glob("*.sly3mod")
        report["mods"][key] = install(cli, root, archive, key, region, env)

    args = [game, "--data-dir", data, "--user-dir", root, "--mods", root / "Mods",
            "--headless", "--fixed-dt"]
    if venice:
        env.update(SLY3_START="8120,1600,180,-2.8", SLY3_START_SCRIPTS="1",
                   SLY2N_FASTDIALOG="1", SLY2N_RANDSEED="100")
        args += ["--world", "3:2268", "--frames", "720", "--frame-dump", "frames.txt"]
    else:
        args += ["--mod-test-world", "--frames", "160" if restricted else "1160"]
        if not restricted:
            args += ["--press", "LX=255@515+39,LY=201@515+24", "--frame-dump", "frames.txt"]
    (root / "command.json").write_text(json.dumps(list(map(str, args)), indent=2))
    log = execute(args, root, "game", env)
    require(("disc: Europe " in log) == (edition == "PAL"), root)
    if venice:
        require("world 3 v_ext loaded" in log and "quarantined" not in log and
                "vehicle request: refused (parking surface or footprint)" in log and
                "Venice placed after loading" in log and log.count("parked oid=") == 1 and
                " at 8120.0 1815.0 " in log, root)
        return report["mods"]
    require("native test floor ready" in log, root)
    if restricted:
        require("quarantined" not in log and log.count("Permission check passed") == 2 and
                "parked oid=" not in log, root)
        return report["mods"]
    require("quarantined" not in log and "Driver owner passed" in log and "Second owner passed" in log,
            [line for line in log.splitlines() if "sly-mod [" in line or "quarantined" in line])
    parked = re.findall(r"vehicle spawn: (\S+) parked .*? at (\S+) (\S+) (\S+),", log)
    require([row[0] for row in parked] == [COUPE, COUPE, TAXI], parked)
    positions = [tuple(map(float, row[1:3])) for row in parked]
    require(positions[:2] == [(450, 80), (330, 0)], positions)
    doors = re.findall(r"vehicle spawn: driver door (\S+) (\S+)", log)
    offset = [complex(*map(float, d)) - complex(*p) for d, p in zip(doors, positions)]
    delta = offset[0] / offset[1]
    yaw = math.atan2(delta.imag, delta.real)
    require(abs(yaw - .45) < .005, yaw)
    require(log.count("vehicle spawn: entered oid=38546, driver=24") == 1 and
            log.count("vehicle spawn: exited oid=38546, restored=24, parked=1") == 1, root)
    report.update(parked=parked, yawRadians=round(yaw, 4))
    return report


def main(game, cli, data, samples, scratch):
    root = Path(tempfile.mkdtemp(prefix="garage-", dir=scratch))
    print(root, flush=True)
    report = replay(game, cli, data, samples, root, "garage")
    for case in ("limited", "venice"):
        (root / case).mkdir()
        report[case] = replay(game, cli, data, samples, root / case, case)
    (root / "report.json").write_text(json.dumps(report, indent=2))
    print("PASS", report["edition"], report["parked"], "yaw", report["yawRadians"])


if __name__ == "__main__":
    main(*(Path(p).resolve(strict=True) for p in sys.argv[1:]))
