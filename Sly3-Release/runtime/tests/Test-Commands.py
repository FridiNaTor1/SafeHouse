"""Run against the real WASM host in an isolated profile, using only shipped sample projects."""
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

game,cli,data,samples,scratch=map(lambda p:Path(p).resolve(strict=True),sys.argv[1:])
root=Path(tempfile.mkdtemp(prefix="commands-",dir=scratch))
region=json.loads((data/"extraction_manifest.json").read_bytes())["region"]
edition={"Europe":"PAL","USA":"USA"}[region]
print(root,flush=True)

def run(*args, reject=False):
    result=subprocess.run(args,cwd=root,env=env,stdout=subprocess.PIPE,stderr=subprocess.STDOUT,
                          timeout=180,creationflags=getattr(subprocess,"CREATE_NO_WINDOW",0))
    log=result.stdout.decode("utf-8",errors="replace")
    if (result.returncode!=0)!=reject:
        raise AssertionError((args,log[-1500:]))
    return log

common=r'''
#include <sly/commands.h>
static void check(bool accepted) {
    if (!accepted) __builtin_trap();
}
static unsigned ticks,changes;
static sly::command::Ticket ticket;
static void done() {
    int status=77;
    check(sly::command::getResult(ticket,status)==SLY_OK && status==SLY_OK);
}
static void pending() {
    int status=77;
    check(sly::command::getResult(ticket,status)==SLY_E_NOT_READY && status==77);
}
'''
hud=r'''
int sly_mod_init() { return sly::guest::onEvent(sly::guest::Tick); }
SLY_EVENT(unsigned topic,unsigned,unsigned) { if (topic==3) ++ticks; }
void sly_mod_shutdown() {}
void sly_mod_update(float) {
    static int step;
    static unsigned before;
    const auto key=sly::save::key("progress");
    unsigned data=42;
    if (++step==2) {
        double n=-1;
        check(ticks<=1);
        check(sly::settings::get("grip",n)==SLY_OK && n==1.25);
        check(sly::settings::get("enabled",n)==SLY_OK && n==1);
        check(sly::settings::get("attempts",n)==SLY_OK && n==4);
        check(sly::settings::get("absent",n)==SLY_E_STALE_HANDLE && n==4);
        sly::language::Locale lang{};
        check(sly::language::getCurrent(lang)==SLY_OK && lang.code[0]);
        sly::input::Value value{};
        sly::input::Glyph glyph{};
        check(sly::input::getAction(sly::input::Cross,value)==SLY_OK);
        check(sly::input::getGlyph(sly::input::Cross,glyph)==SLY_OK && glyph.label[0]);
        check(sly::save::write(sly::save::key("../bad"),&data,4,ticket)==SLY_E_INVALID_ARGUMENT);
        check(sly::save::write(key,&data,4,ticket)==SLY_OK);
        pending();
        check(sly::vehicle::spawn(ticket)==SLY_E_DENIED && sly::gadget::equip(sly::gadget::R2,ticket)==SLY_E_DENIED);
    } else if (step==3) {
        done();
        data=0;
        check(sly::save::read(key,&data,4)==SLY_OK && data==42);
        check(sly::save::remove(key,ticket)==SLY_E_LIMIT);
    } else if (step==35) {
        check(sly::save::remove(key,ticket)==SLY_OK);
    } else if (step==36) {
        done();
        check(sly::save::read(key,&data,4)==SLY_E_STALE_HANDLE && data==42);
        before=ticks;
        check(sly::guest::onEvent(sly::guest::Tick,false)==SLY_OK);
        check(sly::log(SLY_LOG_INFO,"Command probe passed")==SLY_OK);
    } else if (step==40) check(before>0 && ticks==before);
}
'''
ability=r'''
int sly_mod_init() {
    check(sly::guest::onEvent(sly::guest::GadgetChanged)==SLY_OK);
    return sly::guest::onEvent(sly::guest::Tick);
}
SLY_EVENT(unsigned topic,unsigned,unsigned) {
    if (topic==4) ++changes;
    if (topic!=3) return;
    sly::gadget::Inventory now{};
    check(sly::gadget::inventory(now)==SLY_OK);
    switch (++ticks) {
    case 3:
        check(now.available && sly::gadget::equip(sly::gadget::R2,ticket)==SLY_OK);
        pending(); break;
    case 5:
        done();
        check(now.slot==2 && sly::gadget::setEnabled(false,ticket)==SLY_OK); break;
    case 7:
        done();
        check(!now.available && !now.enabled && now.slot==-1 && sly::gadget::setEnabled(true,ticket)==SLY_OK); break;
    case 9:
        done();
        check(now.available && now.slot==2 && sly::gadget::unregisterItem(ticket)==SLY_OK); break;
    case 11:
        done();
        check(!now.registered && sly::gadget::registerItem(ticket)==SLY_OK); break;
    case 14:
        done();
        check(now.available && now.slot==-1 && changes>=4);
        check(sly::gadget::equip(sly::gadget::L1,ticket)==SLY_OK); break;
    case 16:
        done();
        check(now.slot==0);
        check(sly::log(SLY_LOG_INFO,"Command probe passed")==SLY_OK);
    }
}
'''
vehicle=r'''
int sly_mod_init() {
    check(sly::guest::onEvent(sly::guest::VehicleChanged)==SLY_OK);
    return sly::guest::onEvent(sly::guest::Tick);
}
SLY_EVENT(unsigned topic,unsigned,unsigned) {
    if (topic==5) ++changes;
    if (topic!=3) return;
    ++ticks;
    sly::vehicle::State state{};
    check(sly::vehicle::getState(state)==SLY_OK && (state.flags&1));
    switch(ticks) {
    case 290:
        check(sly::vehicle::spawn(ticket)==SLY_OK);
        pending(); break;
    case 291: done(); break;
    case 566:
        check((state.flags&4) && sly::vehicle::enter(ticket)==SLY_OK);
        pending(); break;
    case 567: done(); break;
    case 860:
        check((state.flags&8) && state.speedKmh>10 && sly::vehicle::exit(ticket)==SLY_OK);
        pending(); break;
    case 861: done(); break;
    case 1050:
        check((state.flags&4) && !(state.flags&8) && sly::vehicle::despawn(ticket)==SLY_OK);
        pending(); break;
    case 1052:
        done();
        check(!(state.flags&4) && changes>=4);
        check(sly::log(SLY_LOG_INFO,"Command probe passed")==SLY_OK);
    }
}
'''
for name,probe,permissions in [
        ("probe",hud,["input.read","localization.read","events.subscribe","save.read","save.write"]),
        ("jetpack",ability,["equipment.write","events.subscribe"]),
        ("canal-coupe",vehicle,["vehicle.read","vehicle.write","events.subscribe"])]:
    home=root/name
    mods=home/"Mods"
    mods.mkdir(parents=True)
    env={k:v for k,v in os.environ.items() if not k.upper().startswith(("SLY2","SLY3"))}
    env.update(TEMP=str(home),TMP=str(home),SDL_AUDIODRIVER="dummy")
    folder=home/"src-project"
    if name=="probe":
        project=folder/"probe.slyn"
        run(cli,"new",project,"--region",region)
        source=common+probe
    else:
        shutil.copytree(samples/name/edition,folder,ignore=shutil.ignore_patterns("dist"))
        project,=folder.glob("*.slyn")
        source=(folder/"src/main.cpp").read_text(encoding="utf-8")
        source=common+source.replace("int sly_mod_init() { return SLY_OK; }",probe)
        if name=="jetpack":
            source=source.replace("    AbilityResult out{",'''    if(in.header.phase==Reservoir && in.capacity==123.f) {
        static bool verified;
        if(!verified) { sly::log(SLY_LOG_INFO,"Local fuel applied"); verified=true; }
    }
    AbilityResult out{''')
    (folder/"src/main.cpp").write_text(source,encoding="utf-8")
    path=folder/"manifest.json"
    manifest=json.loads(path.read_bytes())
    manifest["permissions"]+=permissions
    if name=="probe":
        manifest["settings"]={"grip":{"type":"number","default":1,"min":.5,"max":2,"step":.05},
                              "enabled":{"type":"boolean","default":True},
                              "attempts":{"type":"integer","default":4,"min":1,"max":8}}
        bad=json.loads(json.dumps(manifest))
        bad["settings"]["grip"]["default"]=900
        path.write_text(json.dumps(bad))
        assert "Invalid range" in run(cli,"build",project,reject=True)
    path.write_text(json.dumps(manifest))
    run(cli,"build",project)
    archive,=(folder/"dist").glob("*.sly3mod")
    run(cli,"package.validate",mods,archive)
    info=json.loads(run(cli,"library","inspect",archive))
    mid=info["Id"]
    assert info["Permissions"]==manifest["permissions"]
    run(cli,"package.install",mods,archive,info["Digest"])
    run(cli,"package.enable",mods,mid,info["Digest"])
    settings=mods/".slyforge/settings"
    settings.mkdir(exist_ok=True)
    overrides={"custom.grip":1.25} if name=="probe" else {"fuelCapacity":123} if name=="jetpack" else {}
    (settings/(mid+".json")).write_text(json.dumps(dict(id=mid,schema=1,version=info["Version"],values=overrides)))
    press="LX=255@515+39,LY=201@515+24,CROSS@760+103" if name=="canal-coupe" else "L1@66+43"
    log=run(game,"--data-dir",data,"--user-dir",home,"--mods",mods,"--headless","--fixed-dt",
            "--renderer","opengl","--size","1280x720","--mod-test-world","--no-mod-packages",
            "--guest-library",mods,"--guest-required",mid,"--press",press,"--frames","1120" if name=="canal-coupe" else "132")
    (home/"game.log").write_text(log,encoding="utf-8")
    markers=["sly-runtime: active "+mid, "Command probe passed", "sly-runtime: released "+mid]
    if name=="jetpack": markers+=["Local fuel applied"]
    if name=="probe": assert json.loads((mods/".slyforge/progress"/mid/"v1.json").read_bytes())=={}
    assert all(m in log for m in markers) and "quarantined" not in log, (mid,home)
    print("PASS",region,mid,flush=True)
