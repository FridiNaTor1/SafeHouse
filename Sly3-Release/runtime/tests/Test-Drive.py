"""Replay vehicle.drive on the Test World floor in an isolated profile.

python -B Test-Drive.py GAME CLI DATA SAMPLES SCRATCH
SAMPLES contains the shipped canal-coupe and canal-taxi projects for both regions.
"""
import json
import math
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile


probe = r'''
template<unsigned N> static void check(bool accepted, const char (&stage)[N]) {
    if (!accepted) {
        sly::log(SLY_LOG_ERROR, stage);
        __builtin_trap();
    }
}
int sly_mod_init() { return sly::guest::onEvent(sly::guest::Tick); }
SLY_EVENT(unsigned topic, unsigned frame, unsigned) {
    if (topic != sly::guest::Tick) return;
    using namespace sly::vehicle;
    static sly::command::Ticket ticket;
    static int expected;
    static unsigned successes, conflicts;
    int status = 77;
    if (ticket) {
        check(sly::command::getResult(ticket, status) == SLY_OK, "Missing drive result");
        if (expected == SLY_OK) check(status == expected, "Owner blocked");
        else check(status == expected, "Unexpected drive grant");
        if (expected == SLY_OK) ++successes;
        else ++conflicts;
        ticket = 0;
    }
    if (frame == 150) {
        check(drive(1.01f, 0, 0, ticket) == SLY_E_INVALID_ARGUMENT &&
              drive(-1.01f, 0, 0, ticket) == SLY_E_INVALID_ARGUMENT &&
              drive(0, -.01f, 0, ticket) == SLY_E_INVALID_ARGUMENT &&
              drive(0, 1.01f, 0, ticket) == SLY_E_INVALID_ARGUMENT &&
              drive(0, 0, -1.01f, ticket) == SLY_E_INVALID_ARGUMENT &&
              drive(0, 0, 1.01f, ticket) == SLY_E_INVALID_ARGUMENT &&
              drive(0, __builtin_nanf(""), 0, ticket) == SLY_E_INVALID_ARGUMENT &&
              !ticket, "Bad range check");
    }
    auto request = [&](float throttle, float brake, float steer, int result) {
        expected = result;
        check(drive(throttle, brake, steer, ticket) == SLY_OK, "Request rejected");
        status = 77;
        check(sly::command::getResult(ticket, status) == SLY_E_NOT_READY && status == 77,
              "Not pending");
        sly::command::Ticket second{};
        check(drive(0, 0, 0, second) == SLY_E_BUSY && !second, "Duplicate accepted");
    };
    State now{};
    check(getState(now) == SLY_OK && (now.flags & Registered), "Missing garage entry");
    if (frame == 150 || frame == 440 || frame == 640 || frame == 1440) {
        if (OWNER && frame == 440)
            check((now.flags & InWorld) && !(now.flags & sly::vehicle::Driving), "Not parked");
        if (OWNER && frame == 640) check(now.flags & Transition, "Not boarding");
        if (OWNER && frame == 1440) check(!(now.flags & sly::vehicle::Driving), "Still driving");
        request(1, 0, -1, SLY_E_CONFLICT);
    } else if (frame >= 760 && frame < 1115) {
        if (!OWNER) {
            // This module has vehicle.write too, but the other car is occupied.
            check(!(now.flags & sly::vehicle::Driving), "Wrong driver");
            request(-1, 1, -1, SLY_E_CONFLICT);
        } else {
            check((now.flags & sly::vehicle::Driving) && !(now.flags & Transition), "No driver");
            if (frame < 830) {
                request(.5f, 0, 0, SLY_OK);
                if (frame == 760) sly::log(SLY_LOG_INFO, "First drive request queued");
            }
            else if (frame < 864) request(1, .5f, 0, SLY_OK);
            else if (frame < 910) request(-.5f, 0, 0, SLY_OK);
            else if (frame < 923) request(-1, 1, 0, SLY_OK);
            // A modal opening on the next step must discard this accepted input.
            else if (frame == 923) request(1, 0, 0, SLY_OK);
            else if (frame <= 934) request(1, 0, 0, SLY_E_CONFLICT);
            else if (frame < 938) return;
            else if (frame < 998) request(1, 0, .8f, SLY_OK);
            else if (frame < 1036) request(1, 1, 0, SLY_OK);
            // Ordinary pad input takes over as soon as the requests stop.
        }
    } else if (OWNER && frame >= 1115 && frame < 1150) {
        request(0, 1, 0, SLY_OK);
    } else if (OWNER && frame == 1159) {
        // The next step opens the native pause menu.
        request(1, 0, 0, SLY_OK);
    } else if (frame == 1450) {
        check(successes == (OWNER ? 298 : 0) && conflicts == (OWNER ? 15 : 359), "Missed results");
        sly::log(SLY_LOG_INFO, OWNER ? "Driver probe passed" : "Other owner blocked");
    }
}
'''


menu = r'''
#include <sly/commands.h>
#include <sly/ui.h>
int sly_mod_init() { return SLY_OK; }
void sly_mod_shutdown() {}
void sly_mod_update(float) {
    using namespace slyforge::ui;
    Input pad{};
    if (input(pad) != SLY_OK || !pad.available) return;
    if (pad.pressed & Toggle) {
        sly::command::Ticket ticket{};
        if (sly::vehicle::drive(1, 0, 0, ticket) != SLY_E_DENIED) __builtin_trap();
        sly::log(SLY_LOG_INFO, "Menu opened without drive permission");
    }
    if (pad.pressed & Back) {
        sly::log(SLY_LOG_INFO, "Menu closed");
        return;
    }
    static Canvas canvas;
    canvas.reset(true);
    if (!canvas.label(72, 72, 256, 20, "Drive probe") || submit(canvas) != SLY_OK) __builtin_trap();
}
'''


def trace(path):
    times, points = {}, {}
    for line in path.read_text().splitlines():
        row = line.split()
        if row[0] == "F":
            tick = int(row[1])
            times[tick] = float(row[2])
        elif row[:3] == ["85", "38546", "00000000"]:
            points[tick] = tuple(map(float, row[3:5]))
    return times, points


def measure(path):
    times, points = trace(path)

    def speed(i, j):
        return .036 * math.dist(points[i], points[j]) / (times[j] - times[i])

    def heading(i, j):
        return math.atan2(points[j][1] - points[i][1], points[j][0] - points[i][0])

    cruise = speed(810, 828)
    braking = speed(840, 844)
    reverse = speed(891, 908)
    turn = math.degrees(math.remainder(heading(988, 997) - heading(810, 828), math.tau))
    rest = max(speed(857, 863), speed(922, 936), speed(1026, 1035))
    menu_drift = max(math.dist(points[923], points[i]) for i in range(924, 938))
    pause_drift = max(math.dist(points[1159], points[i]) for i in range(1160, 1290))
    manual = speed(1105, 1114)
    values = dict(cruiseKmh=cruise, halfBrakeKmh=braking, reverseKmh=reverse,
                  turnDegrees=turn, atRestKmh=rest, manualKmh=manual,
                  modalDriftCm=menu_drift, pauseDriftCm=pause_drift)
    assert abs(cruise - 20) < .5 and 7 < braking < 13 and rest < .2, values
    assert abs(reverse - 9) < .5 and points[908][0] < points[891][0], values
    assert -90 < turn < -10 and abs(manual - 40) < .5, values
    assert menu_drift < .1 and pause_drift < .1 and times[1220] == times[1190], values
    return {key: round(value, 3) for key, value in values.items()}


def main(game, cli, data, samples, scratch):
    home = Path(tempfile.mkdtemp(prefix="drive-", dir=scratch))
    print(home, flush=True)
    region = json.loads((data / "extraction_manifest.json").read_bytes())["region"]
    edition = {"Europe": "PAL", "USA": "USA"}[region]
    mods = home / "Mods"
    mods.mkdir()
    env = {k: v for k, v in os.environ.items() if not k.upper().startswith(("SLY", "SAFEHOUSE"))}
    env.update(dict.fromkeys(("USERPROFILE", "APPDATA", "LOCALAPPDATA", "TMP", "TEMP"), str(home)))
    env.update(SDL_AUDIODRIVER="dummy", SLY2N_AUTOSAVEDIR=str(home / "writes"),
               SAFEHOUSE_CRASH_DIR=str(home / "crash"), SLY3_DUMPOIDS=",24,38546,", SLY3_UI_TRACE="1")

    def run(*args, log_name="game.log"):
        result = subprocess.run(args, cwd=home, env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                                timeout=420, creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0))
        log = result.stdout.decode("utf-8", errors="replace")
        if args[0] == game:
            (home / log_name).write_text(log, encoding="utf-8")
        if result.returncode:
            raise RuntimeError(args, log[-1800:])
        return log

    def install(project, source, permissions, library=mods):
        folder = project.parent
        (folder / "src/main.cpp").write_text(source, encoding="utf-8")
        path = folder / "manifest.json"
        manifest = json.loads(path.read_bytes())
        manifest["permissions"] += permissions
        path.write_text(json.dumps(manifest), encoding="utf-8")
        run(cli, "build", project)
        archive, = (folder / "dist").glob("*.sly3mod")
        info = json.loads(run(cli, "library", "inspect", archive))
        run(cli, "package.install", library, archive, info["Digest"])
        run(cli, "package.enable", library, info["Id"], info["Digest"])

    names = ("canal-coupe", "canal-taxi")
    permissions = ["vehicle.read", "vehicle.write", "events.subscribe"]
    for name in names:
        folder = home / name
        shutil.copytree(samples / name / edition, folder, ignore=shutil.ignore_patterns("dist"))
        project, = folder.glob("*.slyn")
        source = (folder / "src/main.cpp").read_text(encoding="utf-8")
        hook = "int sly_mod_init() { return SLY_OK; }"
        assert source.count(hook) == 1
        source = source.replace(hook, probe.replace("OWNER", str(name == names[0]).lower()))
        install(project, "#include <sly/commands.h>\n" + source, permissions)
    project = home / "ui-probe/ui-probe.slyn"
    run(cli, "new", project, "--region", region)
    install(project, menu, ["ui.draw", "ui.input", "events.subscribe"])

    enter = "L3@280+3,R3@280+3,CROSS@290+2,LX=255@515+39,LY=201@515+24,TRIANGLE@565+2"
    press = (enter + ",L3@924+3,L1@924+3,CIRCLE@934+2,CROSS@1036+79,"
             "START@1160+3,CROSS@1229+2,TRIANGLE@1300+2")
    log = run(game, "--data-dir", data, "--user-dir", home, "--mods", mods, "--headless",
              "--fixed-dt", "--mod-test-world", "--frames", "1460", "--press", press,
              "--frame-dump", "frames.txt")
    markers = ["Driver probe passed", "Other owner blocked", "vehicle spawn: exited",
               "Menu opened without drive permission", "Menu closed"]
    markers += [f"sly-runtime: released {name}" for name in names]
    assert all(m in log for m in markers) and "quarantined" not in log, home
    values = measure(home / "frames.txt")

    # Replace the owner between its first queued request and the first physics
    # step. The fresh module keeps the approved permissions and uses the pad.
    swap = home / "swap"
    library = swap / "Replacement"
    library.mkdir(parents=True)
    folder = swap / names[0]
    shutil.copytree(samples / names[0] / edition, folder, ignore=shutil.ignore_patterns("dist"))
    project, = folder.glob("*.slyn")
    install(project, (folder / "src/main.cpp").read_text(encoding="utf-8"), permissions, library)
    log = run(game, "--data-dir", data, "--user-dir", swap, "--mods", swap / "Mods", "--headless",
              "--fixed-dt", "--mod-test-world", "--frames", "810", "--press", enter + ",CROSS@785+20",
              "--no-mod-packages", "--guest-library", mods, "--guest-required", names[0],
              "--guest-reload-at", "761", library, "--frame-dump", swap / "frames.txt", log_name="swap/game.log")
    assert "First drive request queued" in log and "quarantined" not in log, swap
    assert f"reload {names[0]} applied at 761" in log, swap
    _, points = trace(swap / "frames.txt")
    drift = max(math.dist(points[760], points[i]) for i in range(761, 784))
    values["reloadDriftCm"] = round(drift, 3)
    assert drift < .1 and math.dist(points[784], points[804]) > 10, values
    (home / "report.json").write_text(json.dumps(values, indent=2))
    print("PASS", edition, values)


if __name__ == "__main__":
    main(*(Path(p).resolve(strict=True) for p in sys.argv[1:]))
