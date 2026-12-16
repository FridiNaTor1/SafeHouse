'''Build a real mod and verify all four writes in an isolated Sly 3 Test World.'''
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile


GUEST = r'''
#include <sly/movement.h>

#define STR_DETAIL(x) #x
#define STR(x) STR_DETAIL(x)
#define check(expr) do { if (!(expr)) { sly::log(SLY_LOG_ERROR,"Movement check failed on line " STR(__LINE__)); __builtin_trap(); } } while (0)

static bool near(float actual, float expected) {
    return __builtin_fabsf(actual - expected) < 2.f;
}

static sly::command::Ticket ticket;
static void done(int expected = SLY_OK) {
    int status=77;
    check(sly::command::getResult(ticket, status)==SLY_OK && status==expected);
}

int sly_mod_init() { return SLY_OK; }
void sly_mod_shutdown() {}
void sly_mod_update(float) {
    static unsigned frame;
    static sly_handle_t actor;
    static float z;
    ++frame;
    if (frame<55 || frame>75) return;
    if (!actor) check(sly::player::entity(actor)==SLY_OK);
    sly::entity::State state{};
    check(sly::entity::state(actor,state)==SLY_OK);
    const auto p=state.position;
    if (frame==55) {
        z=p.z;
        check(near(p.x,0.f) && near(p.y,0.f));
        ticket=999;
        constexpr sly_vec3_t bad{__builtin_nanf(""),0,0};
        check(sly::entity::setPosition(actor,bad,ticket)==(granted?SLY_E_INVALID_ARGUMENT:SLY_E_DENIED));
        check(sly::entity::setTransform(actor,{{0,0,z},99},ticket)==(granted?SLY_E_INVALID_ARGUMENT:SLY_E_DENIED));
        check(sly::player::teleport({bad,0},ticket)==(granted?SLY_E_INVALID_ARGUMENT:SLY_E_DENIED));
        check(sly::physics::applyImpulse(actor,{0,0,901},ticket)==(granted?SLY_E_INVALID_ARGUMENT:SLY_E_DENIED));
        check(sly::entity::setPosition(0,p,ticket)==(granted?SLY_E_STALE_HANDLE:SLY_E_DENIED));
        check(ticket==999);
        if (!granted) return;
        check(sly::entity::setPosition(actor,{250,0,z},ticket)==SLY_OK);
        int status=77;
        check(sly::command::getResult(ticket,status)==SLY_E_NOT_READY && status==77);
        check(sly::physics::applyImpulse(actor,{0,0,30},ticket)==SLY_E_BUSY);
    } else if (!granted) {
        check(near(p.x,0.f) && near(p.y,0.f) && near(p.z,z));
    } else if (frame==56) {
        done();
        check(near(p.x,250.f));
        check(sly::entity::setTransform(actor,{{150,250,z},1.57f},ticket)==SLY_OK);
    } else if (frame==57) {
        done();
        check(near(p.x,150.f) && near(p.y,250.f));
        check(sly::entity::setPosition(actor,{150,250,-120},ticket)==SLY_OK);
    } else if (frame==58) {
        done(SLY_E_CONFLICT);
        check(near(p.z,z));
        check(sly::player::teleport({{350,450,1000},0},ticket)==SLY_OK);
    } else if (frame==59) {
        done(SLY_E_CONFLICT);
        check(near(p.x,150.f) && near(p.y,250.f));
        check(sly::player::teleport({{650,300,10},0},ticket)==SLY_OK);
    } else if (frame==60) {
        done();
        check(near(p.x,650.f) && near(p.y,300.f) && near(p.z,z));
        check(sly::physics::applyImpulse(actor,{0,0,650},ticket)==SLY_OK);
    } else if (frame==61) {
        done();
        check(state.velocity.z>300.f);
    } else if (frame==66) {
        // The native actor controller returns to ground after a short hop.
        check(p.z>z+24.f && p.z<z+32.f);
    } else if (frame==75) {
        check(near(p.z,z));
    }
    if (frame==75) check(sly::log(SLY_LOG_INFO,"Movement verified")==SLY_OK);
}
'''


def replay(folder, granted, region):
    mods=folder/"Mods"
    mods.mkdir(parents=True)
    env={k:v for k,v in os.environ.items() if not k.upper().startswith(("SLY","SAFEHOUSE"))}
    env.update(dict.fromkeys(("USERPROFILE","APPDATA","LOCALAPPDATA","TMP","TEMP"),str(folder)))
    env.update(SDL_AUDIODRIVER="dummy", SLY3_DUMPOIDS=",24,", SLY2N_AUTOSAVEDIR=str(folder/"writes"))

    def run(label, *cmd, reject=False):
        result=subprocess.run(cmd,cwd=folder,env=env,stdout=subprocess.PIPE,stderr=subprocess.STDOUT,
                              timeout=150,creationflags=getattr(subprocess,"CREATE_NO_WINDOW",0))
        (folder/(label+".log")).write_bytes(result.stdout)
        text=result.stdout.decode(errors="replace")
        if (result.returncode!=0)!=reject:
            raise RuntimeError((label,folder,text[-750:]))
        return text

    src=folder/"project"
    project=src/"motion.slyn"
    run("new",cli,"new",project,"--region",region)
    manifest=src/"manifest.json"
    doc=json.loads(manifest.read_bytes())
    (src/"src/main.cpp").write_text(f"constexpr bool granted={int(granted)};\n"+GUEST,encoding="utf-8")
    if granted:
        bad=dict(doc,permissions=doc["permissions"]+["player.write"])
        manifest.write_text(json.dumps(bad))
        if "player.read" not in run("invalid",cli,"build",project,reject=True):
            raise RuntimeError("Missing permission dependency not diagnosed")
    doc["permissions"]+=["player.read","entity.read"]
    if granted:
        doc["permissions"]+=["entity.write","player.write","physics.write"]
    manifest.write_text(json.dumps(doc))
    run("build",cli,"build",project)
    archive,=(src/"dist").glob("*.sly3mod")
    info=json.loads(run("inspect",cli,"library","inspect",archive))
    if info["Permissions"]!=doc["permissions"]:
        raise RuntimeError(info)
    run("install",cli,"library","install",mods,archive,info["Digest"])
    run("enable",cli,"library","enable",mods,info["Id"],info["Digest"])
    log=run("game",game,"--data-dir",data,"--user-dir",folder,"--mods",mods,"--headless",
            "--fixed-dt","--mod-test-world","--no-mod-packages","--guest-library",mods,
            "--guest-required",info["Id"],"--frames","100","--frame-dump","frames.txt")
    if "quarantined" in log or "Movement verified" not in log or "sly-runtime: released motion" not in log:
        raise RuntimeError(f"Check {folder / 'game.log'}")
    print("PASS",region,folder.name,flush=True)


if __name__=="__main__":
    game,cli,data,scratch=(Path(arg).resolve(strict=True) for arg in sys.argv[1:])
    root=Path(tempfile.mkdtemp(prefix="movement-",dir=scratch))
    region=json.loads((data/"extraction_manifest.json").read_bytes())["region"]
    print(root,flush=True)
    for mode in ("granted","denied"):
        replay(root/mode,mode=="granted",region)
