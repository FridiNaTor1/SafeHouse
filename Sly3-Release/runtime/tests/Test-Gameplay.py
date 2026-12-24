"""Gameplay73. Run with GAME CLI DATA SCRATCH, all profiles and saves stay in SCRATCH."""
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile

CASES = ("denied", "test", "Venice", "floor")

GUEST = r'''
#include <sly/gameplay.h>
using namespace sly;
namespace m = sly::mission;
#define LINE_(x) #x
#define LINE(x) LINE_(x)
#define CHECK(x) do { if (!(x)) { sly::log(SLY_LOG_WARNING,"Gameplay failed " LINE(__LINE__)); __builtin_trap(); } } while (0)
static command::Ticket actor, prompt, second, job, ticket;
static unsigned frame;
static void done(command::Ticket t, int expected=SLY_OK) {
    int status=99;
    CHECK(command::getResult(t,status)==SLY_OK && status==expected);
}
int sly_mod_init() { return SLY_OK; }
void sly_mod_shutdown() {}
static m::Definition definition{73,2,3,0,"Harbour inspection",
    {{0,m::Interact,0,"Inspect the lock"}, {0,m::Defeat,1,"Break the lock"}}};
static spatial::Path path;
static void navigate() {
    // The test floor has no navigation mesh. Find a short reversible native
    // segment near the Venice start, then check actual scene translations.
    static unsigned phase;
    if (frame<25 || phase==6) return;
    if (!phase) {
        const int i=int(frame-25);
        const sly_vec3_t a{8120.f+float(i%11-5)*80.f,1600.f+float(i/11-5)*80.f,180};
        const sly_vec3_t b{a.x+60,a.y,a.z};
        if (navigation::findPath(a,b,0,path)!=SLY_OK || path.count!=2 ||
            __builtin_fabsf(path.points[1].x-path.points[0].x)<45) return;
        CHECK(entity::spawn(0,{path.points[0],{}},actor)==SLY_OK);
        phase=1;
    } else if (phase==1) {
        done(actor);
        m::Definition race{75,1,1,0,"Delivery",{{actor,m::Arrive,0,"Reach the marker"}}};
        CHECK(m::start(race,job)==SLY_OK);
        phase=2;
    } else if (phase==2) {
        done(job);
        CHECK(m::setTask(job,0,m::Active,ticket)==SLY_OK);
        phase=3;
    } else if (phase==3) {
        done(ticket);
        CHECK(ai::followPath(actor,path,120,ticket)==SLY_OK);
        phase=4;
    } else {
        static bool checked, moved;
        if (!checked) { done(ticket); checked=true; }
        ai::Progress p{};
        scene::Pose actual{};
        CHECK(ai::getProgress(actor,p)==SLY_OK && entity::getPose(actor,actual)==SLY_OK);
        if (p.state==ai::Moving) {
            if (actual.position.x>path.points[0].x && actual.position.x<path.points[1].x) moved=true;
            return;
        }
        CHECK(p.state==ai::Arrived && moved && p.next==p.count);
        CHECK(__builtin_fabsf(actual.position.x-path.points[phase==4?1:0].x)<1.f);
        if (phase==4) {
            m::State state{};
            CHECK(m::getState(job,state)==SLY_OK && state.completed==1);
            CHECK(ai::setGoal(actor,path.points[0],120,ticket)==SLY_OK);
            checked=moved=false;
            phase=5;
        } else {
            CHECK(sly::log(SLY_LOG_INFO,"Gameplay Venice passed")==SLY_OK);
            phase=6;
        }
    }
}

static void navigateFloor() {
    static unsigned phase;
    static bool straight, firstLeg, secondLeg;
    if (frame<39 || phase==7) return;
    if (frame==39) {
        sly_handle_t player{};
        CHECK(sly::player::entity(player)==SLY_OK);
        CHECK(ai::setGoal(player,{},180,ticket)==SLY_E_STALE_HANDLE);
        CHECK(entity::spawn(0,{{650,250,42},{}},actor)==SLY_OK);
        return;
    }
    if (frame==40) {
        done(actor);
        path={3,{{650,250,0},{650,24001,0},{695,250,0}}};
        CHECK(ai::followPath(actor,path,180,ticket)==SLY_OK);
        return;
    }
    ai::Progress p{};
    scene::Pose actual{};
    CHECK(ai::getProgress(actor,p)==SLY_OK && entity::getPose(actor,actual)==SLY_OK);
    auto pos=actual.position;
    CHECK(pos.z==42);
    if (frame==41) {
        done(ticket,SLY_E_CONFLICT);
        CHECK(p.state==ai::Idle && pos.x==650 && pos.y==250);
        CHECK(ai::setGoal(actor,{695,250,42},180,ticket)==SLY_OK);
        return;
    }
    if (!phase) {
        done(ticket);
        // A rejected replacement must leave the accepted order running.
        CHECK(ai::setGoal(actor,{-24001,250,42},180,ticket)==SLY_OK);
        phase=1;
    } else if (phase==1) {
        done(ticket,SLY_E_CONFLICT);
        phase=2;
    } else if (phase==2) {
        CHECK(p.count==2 && pos.y==250);
        if (p.state==ai::Moving) {
            if (pos.x>650 && pos.x<695) straight=true;
            return;
        }
        CHECK(straight && p.state==ai::Arrived && p.next==2 && pos.x==695);
        path={3,{{695,250,0},{695,295,0},{650,295,0}}};
        CHECK(ai::followPath(actor,path,180,ticket)==SLY_OK);
        phase=3;
    } else if (phase==3) {
        done(ticket);
        phase=4;
    } else if (phase==4) {
        CHECK(p.count==3);
        if (p.state==ai::Moving) {
            if (p.next==1 && pos.x==695 && pos.y>250 && pos.y<295) firstLeg=true;
            if (p.next==2 && pos.y==295 && pos.x<695 && pos.x>650) secondLeg=true;
            return;
        }
        CHECK(firstLeg && secondLeg && p.state==ai::Arrived && p.next==3 && pos.x==650 && pos.y==295);
        CHECK(ai::setGoal(actor,{650,450,0},180,ticket)==SLY_OK);
        phase=5;
    } else if (phase==5) {
        done(ticket);
        CHECK(entity::setPose(actor,{{24001,295,42},{}},ticket)==SLY_OK);
        phase=6;
    } else {
        done(ticket);
        CHECK(pos.x==24001 && pos.y==295);
        if (p.state==ai::Moving) return;
        CHECK(p.state==ai::Blocked && p.status==SLY_E_CONFLICT);
        CHECK(sly::log(SLY_LOG_INFO,"Gameplay floor passed")==SLY_OK);
        phase=7;
    }
}

void sly_mod_update(float) {
    ++frame;
    if (mode==2) { navigate(); return; }
    if (mode==3) { navigateFloor(); return; }
    interaction::Anchor anchor{{},300,"Inspect"};
    interaction::State info{};
    m::State status{};
    damage::Health hp{};
    command::Ticket other=123;
    if (mode==0) {
        if (frame!=39) return;
        CHECK(interaction::registerPrompt(1,anchor,slyforge::ui::Next,other)==SLY_E_DENIED);
        CHECK(interaction::remove(1,other)==SLY_E_DENIED);
        CHECK(damage::apply(1,40,damage::Impact,other)==SLY_E_DENIED);
        CHECK(ai::setGoal(1,{},80,other)==SLY_E_DENIED);
        CHECK(ai::followPath(1,path,80,other)==SLY_E_DENIED);
        CHECK(m::start(definition,other)==SLY_E_DENIED);
        CHECK(m::setTask(1,0,m::Active,other)==SLY_E_DENIED);
        CHECK(m::complete(1,m::Success,other)==SLY_E_DENIED);
        CHECK(m::abort(1,other)==SLY_E_DENIED && other==123);
        CHECK(m::getState(1,status)==SLY_E_DENIED);
        CHECK(sly::log(SLY_LOG_INFO,"Gameplay denied passed")==SLY_OK);
        return;
    }
    switch (frame) {
    case 39: {
        sly_handle_t player{};
        sly_vec3_t pos{};
        CHECK(sly::player::entity(player)==SLY_OK && entity::position(player,pos)==SLY_OK);
        CHECK(damage::apply(player,10,damage::Impact,other)==SLY_E_STALE_HANDLE);
        CHECK(entity::spawn(0,{pos,{}},actor)==SLY_OK);
        break;
    }
    case 40:
        done(actor);
        CHECK(interaction::registerPrompt(actor,anchor,slyforge::ui::Toggle,other)==SLY_E_INVALID_ARGUMENT);
        anchor.radius=__builtin_nanf("");
        CHECK(interaction::registerPrompt(actor,anchor,slyforge::ui::Next,other)==SLY_E_INVALID_ARGUMENT);
        anchor.radius=300;
        CHECK(interaction::registerPrompt(actor,anchor,slyforge::ui::Next,prompt)==SLY_OK);
        break;
    case 41:
        done(prompt);
        anchor.local.x=200;
        CHECK(interaction::registerPrompt(actor,anchor,slyforge::ui::Next,second)==SLY_OK);
        break;
    case 42:
        done(second);
        definition.tasks[0].subject=prompt;
        definition.tasks[1].subject=actor;
        definition.tasks[0].after=1;
        CHECK(m::start(definition,other)==SLY_E_INVALID_ARGUMENT);
        definition.tasks[0].after=0;
        CHECK(m::start(definition,job)==SLY_OK);
        break;
    case 43:
        done(job);
        CHECK(m::setTask(job,1,m::Active,other)==SLY_E_CONFLICT);
        CHECK(m::complete(job,m::Success,other)==SLY_E_CONFLICT);
        CHECK(m::setTask(job,0,m::Active,ticket)==SLY_OK);
        break;
    case 44:
        done(ticket);
        CHECK(m::setTask(job,0,m::Succeeded,other)==SLY_E_CONFLICT);
        CHECK(damage::apply(actor,100,damage::Impact,other)==SLY_E_CONFLICT);
        CHECK(ai::setGoal(actor,{},0,other)==SLY_E_INVALID_ARGUMENT);
        path.count=65;
        CHECK(ai::followPath(actor,path,120,other)==SLY_E_INVALID_ARGUMENT);
        CHECK(other==123);
        break;
    case 60:
        CHECK(interaction::getState(prompt,info)==SLY_OK && info.focused && !info.activations);
        CHECK(interaction::getState(second,info)==SLY_OK && !info.focused && !info.activations);
        break;
    case 91:
        CHECK(interaction::getState(prompt,info)==SLY_OK && info.activations==1);
        CHECK(interaction::getState(second,info)==SLY_OK && !info.activations);
        CHECK(m::getState(job,status)==SLY_OK && status.completed==1);
        CHECK(interaction::remove(prompt,ticket)==SLY_OK);
        break;
    case 92:
        done(ticket);
        CHECK(interaction::getState(prompt,info)==SLY_E_STALE_HANDLE);
        CHECK(m::setTask(job,1,m::Active,ticket)==SLY_OK);
        break;
    case 93:
        done(ticket);
        CHECK(damage::getHealth(actor,hp)==SLY_OK && hp.remaining==100);
        CHECK(damage::apply(actor,0,damage::Impact,other)==SLY_E_INVALID_ARGUMENT);
        CHECK(damage::apply(actor,35,damage::Impact,ticket)==SLY_OK);
        break;
    case 94:
        done(ticket);
        CHECK(damage::getHealth(actor,hp)==SLY_OK && hp.remaining==65 && hp.lastCategory==damage::Impact);
        CHECK(damage::apply(actor,65,damage::Hazard,ticket)==SLY_OK);
        break;
    case 95: {
        done(ticket);
        scene::Pose old{};
        CHECK(entity::getPose(actor,old)==SLY_E_STALE_HANDLE);
        CHECK(damage::getHealth(actor,hp)==SLY_E_STALE_HANDLE);
        CHECK(interaction::getState(second,info)==SLY_E_STALE_HANDLE);
        CHECK(m::getState(job,status)==SLY_OK && status.completed==3);
        CHECK(m::complete(job,m::Success,ticket)==SLY_OK);
        break;
    }
    case 96:
        done(ticket);
        CHECK(m::getState(job,status)==SLY_OK && status.outcome==m::Success);
        CHECK(m::abort(job,other)==SLY_E_CONFLICT);
        definition.restored=2;
        CHECK(m::start(definition,other)==SLY_E_INVALID_ARGUMENT);
        definition.restored=3;
        CHECK(m::start(definition,ticket)==SLY_OK);
        break;
    case 97:
        done(ticket);
        CHECK(m::getState(job,status)==SLY_E_STALE_HANDLE);
        job=ticket;
        CHECK(m::getState(job,status)==SLY_OK && status.completed==3);
        CHECK(m::abort(job,ticket)==SLY_OK);
        break;
    case 98:
        done(ticket);
        CHECK(m::getState(job,status)==SLY_OK && status.outcome==m::Aborted);
        CHECK(sly::log(SLY_LOG_INFO,"Gameplay test passed")==SLY_OK);
        break;
    }
}
'''


def replay(game, cli, data, root, case):
    mode = CASES.index(case)
    folder = root / case
    mods = folder / "Mods"
    mods.mkdir(parents=True)
    env = {k: v for k, v in os.environ.items() if not k.upper().startswith(("SLY", "SAFEHOUSE"))}
    env.update(dict.fromkeys(("USERPROFILE", "APPDATA", "LOCALAPPDATA", "TEMP", "TMP"), str(folder)))
    env.update(SDL_AUDIODRIVER="dummy", SLY2N_AUTOSAVEDIR=str(folder / "writes"),
               SAFEHOUSE_CRASH_DIR=str(folder / "crash"), SLY2N_SHOTAT="28,68,124")
    region = json.loads((data / "extraction_manifest.json").read_bytes())["region"]

    def run(label, *cmd):
        result = subprocess.run(cmd, cwd=folder, env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                                timeout=180, creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0))
        (folder / (label + ".log")).write_bytes(result.stdout)
        if result.returncode:
            raise RuntimeError(f"Check {folder / (label + '.log')}")
        return result.stdout.decode("utf-8", errors="replace")

    project = folder / "project/gameplay.slyn"
    run("new", cli, "new", project, "--region", region)
    manifest = project.parent / "manifest.json"
    doc = json.loads(manifest.read_bytes())
    doc["permissions"] += ["player.read", "entity.read", "entity.write", "navigation.read"]
    if mode:
        doc["permissions"] += ["interaction.write", "gameplay.write", "ai.write", "mission.write"]
    manifest.write_text(json.dumps(doc), encoding="utf-8")
    (project.parent / "src/main.cpp").write_text(f"constexpr unsigned mode={mode};\n" + GUEST, encoding="utf-8")
    run("build", cli, "build", project)
    archive, = (project.parent / "dist").glob("*.sly3mod")
    info = json.loads(run("inspect", cli, "library", "inspect", archive))
    assert info["Permissions"] == doc["permissions"]
    run("install", cli, "package.install", mods, archive, info["Digest"])
    run("enable", cli, "package.enable", mods, info["Id"], info["Digest"])
    args = [game, "--data-dir", data, "--user-dir", folder, "--mods", mods, "--headless",
            "--fixed-dt", "--renderer", "opengl", "--size", "1280x720"]
    if mode == 2:
        env.update(SLY3_START="8120,1600,180,-2.8", SLY2N_RANDSEED="100")
        args += ["--world", "3:424", "--frames", "280"]
    else:
        args += ["--mod-test-world", "--no-mod-packages", "--guest-library", mods,
                 "--guest-required", info["Id"], "--press", "R1@75+3", "--frames", "135"]
    log = run("game", *args)
    assert "quarantined" not in log and "Gameplay failed" not in log, folder
    for marker in ("sly-runtime: active " + info["Id"], f"Gameplay {case} passed", "sly-runtime: released " + info["Id"]):
        assert marker in log, (folder, marker)
    print("PASS", region, case, flush=True)


if __name__ == "__main__":
    game, cli, data, scratch = (Path(arg).resolve(strict=True) for arg in sys.argv[1:5])
    root = Path(tempfile.mkdtemp(prefix="gameplay-", dir=scratch))
    print(root, flush=True)
    for case in sys.argv[5:] or CASES:
        replay(game, cli, data, root, case)
    if (root / "test").exists() and (root / "denied").exists():
        for num in (28, 68, 124):
            before, after = (next((root / case).glob(f"frame_*{num:06}_t*.png")).read_bytes()
                             for case in ("denied", "test"))
            assert (before != after) == (num == 68), (num, root)
        print("PASS HUD shown only during the mission and prompt")
