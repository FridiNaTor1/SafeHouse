"""Launch a private SlyForge Test World. Usage: GAME CLI DATA SCRATCH.
All projects, PCM captures, profiles and frame grabs stay below SCRATCH.
"""
import hashlib
import json
import math
import os
from pathlib import Path
import re
import runpy
import struct
import subprocess
import sys
import tempfile
import wave

from PIL import Image

game, cli, data, scratch = [Path(arg).resolve(strict=True) for arg in sys.argv[1:]]
region = json.loads((data / "extraction_manifest.json").read_bytes())["region"]
home = Path(tempfile.mkdtemp(prefix="story-live-", dir=scratch))
print(home, flush=True)
mods = home / "Mods"
mods.mkdir()
audio = home / "pcm"
audio.mkdir()
shots = [18, 54, 72, 98, 119, 158]
env = {k: v for k, v in os.environ.items() if not k.upper().startswith(("SLY2", "SLY3"))}
env.update(TEMP=str(home), TMP=str(home), SDL_AUDIODRIVER="dummy", SLY2N_PCMTAP=str(audio),
           SLY2N_SHOTAT=",".join(map(str, shots)), SLY3_DRAWMATPRINT="24", SLY2N_RENDERALL="1")


def run(step, *args):
    log = home / (step + ".log")
    with log.open("wb") as stream:
        p = subprocess.run(args, cwd=home, env=env, stdout=stream, stderr=subprocess.STDOUT,
                           timeout=180, creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0))
    text = log.read_text(encoding="utf-8", errors="replace")
    if p.returncode:
        raise AssertionError((step, p.returncode, log, text[-1200:]))
    return text


guest = r'''
#include <sly/animation.h>
#include <sly/scene.h>
#include <sly/story.h>
#define LINE0(x) #x
#define LINE(x) LINE0(x)
#define VERIFY(x) do { if (!(x)) { sly::log(SLY_LOG_WARNING,"Story assertion " LINE(__LINE__)); __builtin_trap(); } } while (0)
namespace a = sly::audio;
namespace d = sly::dialogue;
namespace t = sly::timeline;
namespace asset = sly::assets;
using sly::command::Ticket;
static Ticket ticket, voice, conversation, sequence;
static asset::Handle chime;
static unsigned frame;
static Ticket model, entity, binding, joint, rise, instance;
static float saved;
namespace anim = sly::animation;
static d::Script conversationData{1,2,{
    {0,"Harbor guide","Are you ready to leave?","",2,{{"Take the ferry",1},{"Stay here",d::End}}},
    {0,"Harbor guide","The boat is waiting.","Follow the blue lamps.",0,{}}
}};
static t::Track track{1,2,4,2,{
    {0,{35,-500,160},90,0,62,t::Cut,"The waterfront",1},
    {2,{90,-440,190},90,0,73,t::Cut,"Next stop",2}
},{}};
static void result(Ticket value) {
    int status = 987;
    VERIFY(sly::command::getResult(value,status) == SLY_OK && status == SLY_OK);
}
int sly_mod_init() { return SLY_OK; }
void sly_mod_shutdown() {}
void sly_mod_update(float) {
    anim::Pose pose{};
    a::State sound{};
    d::State dialog{};
    t::State scene{};
    switch (++frame) {
    case 20:
        VERIFY(asset::resolve("chime",asset::Audio,chime) == SLY_OK);
        VERIFY(asset::request(chime,ticket) == SLY_OK);
        break;
    case 21:
        result(ticket);
        VERIFY(a::play(chime,a::Effects,true,voice) == SLY_OK);
        break;
    case 22:
        result(voice);
        VERIFY(a::setEmitter(voice,{0,0,0},2000,ticket) == SLY_OK);
        break;
    case 23:
        result(ticket);
        VERIFY(a::setGain(a::Effects,.35f,ticket) == SLY_OK);
        break;
    case 24:
        result(ticket);
        VERIFY(a::getState(voice,sound) == SLY_OK && sound.looping && sound.left<=.35f && sound.right<=.35f);
        VERIFY(a::stop(voice,.1f,ticket) == SLY_OK);
        break;
    case 25:
        result(ticket);
        break;
    case 28:
        VERIFY(asset::resolve("lift",asset::Model,model) == SLY_OK);
        VERIFY(asset::request(model,ticket) == SLY_OK);
        break;
    case 29: {
        result(ticket);
        anim::Page page{};
        VERIFY(anim::listClips(model,0,page) == SLY_OK && page.count);
        rise = page.clips[0].handle;
        VERIFY(sly::entity::spawn(model,{{500,0,300},{}},entity) == SLY_OK);
        break;
    }
    case 30:
        result(entity);
        VERIFY(anim::bindRig(entity,model,binding) == SLY_OK);
        break;
    case 31:
        result(binding);
        VERIFY(anim::getJoint(binding,"tip",joint) == SLY_OK);
        break;
    case 42:
        VERIFY(a::getState(voice,sound) == SLY_E_STALE_HANDLE);
        conversationData.nodes[0].speech = chime;
        VERIFY(d::start(conversationData,conversation) == SLY_OK);
        break;
    case 43:
        result(conversation);
        VERIFY(d::getState(conversation,dialog) == SLY_OK && dialog.active && !dialog.node);
        break;
    case 62:
        VERIFY(d::choose(conversation,0,ticket) == SLY_OK);
        break;
    case 63:
        result(ticket);
        VERIFY(d::getState(conversation,dialog) == SLY_OK && dialog.node == 1 && dialog.chosen == 0);
        break;
    case 78:
        VERIFY(anim::play(entity,rise,0,instance) == SLY_OK);
        break;
    case 79: result(instance); break;
    case 80:
        VERIFY(d::close(conversation,ticket) == SLY_OK);
        break;
    case 81:
        result(ticket);
        VERIFY(d::getState(conversation,dialog) == SLY_OK && !dialog.active);
        break;
    case 86:
        VERIFY(anim::getPose(joint,pose)==SLY_OK && pose.seconds>0);
        saved=pose.seconds;
        track.bindings.animation = instance;
        track.bindings.music = chime;
        VERIFY(t::play(track,sequence) == SLY_OK);
        break;
    case 87:
        result(sequence);
        VERIFY(anim::getPose(joint,pose)==SLY_OK && pose.seconds==0);
        break;
    case 106:
        VERIFY(t::getState(sequence,scene) == SLY_OK && scene.key == 0 && scene.events == 1);
        VERIFY(t::seek(sequence,2.1f,ticket) == SLY_OK);
        break;
    case 107:
        result(ticket);
        VERIFY(t::getState(sequence,scene) == SLY_OK && scene.key == 1 && scene.events == 3);
        VERIFY(anim::getPose(joint,pose)==SLY_OK && __builtin_fabsf(pose.seconds-.1f)<.001f);
        VERIFY(__builtin_fabsf(pose.world[14]-420.f)<.01f);
        break;
    case 128:
        VERIFY(t::skip(sequence,ticket) == SLY_OK);
        break;
    case 129:
        result(ticket);
        VERIFY(t::getState(sequence,scene) == SLY_OK && scene.outcome == t::Skipped);
        VERIFY(anim::getPose(joint,pose)==SLY_OK && __builtin_fabsf(pose.seconds-saved)<.04f);
        break;
    case 134: VERIFY(t::play(track,sequence) == SLY_OK); break;
    case 135: result(sequence); break;
    case 140: VERIFY(t::stop(sequence,ticket) == SLY_OK); break;
    case 141:
        result(ticket);
        VERIFY(t::getState(sequence,scene)==SLY_OK && scene.outcome==t::Stopped && scene.events==1);
        VERIFY(asset::release(chime) == SLY_OK);
        VERIFY(asset::release(model) == SLY_OK);
        VERIFY(sly::entity::despawn(entity,ticket) == SLY_OK);
        break;
    case 142:
        result(ticket);
        conversationData.nodes[0].speech = 0;
        VERIFY(d::start(conversationData,conversation) == SLY_OK);
        break;
    case 143: result(conversation); break;
    case 162:
        VERIFY(d::getState(conversation,dialog)==SLY_OK && !dialog.active && dialog.chosen==1);
        VERIFY(sly::log(SLY_LOG_INFO,"Story probe passed") == SLY_OK);
        break;
    }
}
'''
project = home / "source/story.slyn"
run("new", cli, "new", project, "--region", region)
manifest = project.parent / "manifest.json"
doc = json.loads(manifest.read_bytes())
doc["permissions"] = ["runtime.basic", "hud.write", "player.read", "entity.read", "camera.read", "camera.write", "assets.read",
                      "assets.write", "entity.write", "mesh.write", "animation.read", "animation.write",
                      "audio.write", "dialogue.write", "cinematic.write"]
doc["assets"] = {"chime": "wav", "lift": "glb"}
manifest.write_text(json.dumps(doc), encoding="utf-8")
(project.parent / "src/main.cpp").write_text(guest, encoding="utf-8")
wav = project.parent / "files/assets/mod/chime.wav"
wav.parent.mkdir(parents=True, exist_ok=True)
fixture = runpy.run_path(str(Path(__file__).with_name("Test-Animation.py")))["fixture"]
(wav.parent / "lift.glb").write_bytes(fixture())
pcm = b"".join(struct.pack("<h", round(2800*math.sin(2*math.pi*i*440/11025))) for i in range(11025*4))
with wave.open(str(wav), "wb") as stream:
    stream.setparams((1, 2, 11025, 0, "NONE", "NONE"))
    stream.writeframes(pcm)
run("build", cli, "build", project)
archive, = (project.parent / "dist").glob("*.sly3mod")
info = json.loads(run("inspect", cli, "library", "inspect", archive))
assert info["Permissions"] == doc["permissions"]
run("install", cli, "package.install", mods, archive, info["Digest"])
run("enable", cli, "package.enable", mods, info["Id"], info["Digest"])
log = run("game", game, "--data-dir", data, "--user-dir", home, "--mods", mods, "--headless", "--fixed-dt",
          "--renderer", "opengl", "--size", "1280x720", "--mod-test-world", "--no-mod-packages",
          "--press", "DOWN@148+2,CROSS@154+2", "--guest-library", mods, "--guest-required", info["Id"], "--frames", "166")
assert "quarantined" not in log and "Story assertion" not in log, home
for marker in ("sly-runtime: active "+info["Id"], "Story probe passed", "sly-runtime: released "+info["Id"]):
    assert marker in log, (home, marker)
frames = [tuple(map(float, m)) for m in re.findall(
    r"drawcam \d+: (\S+) (\S+) (\S+) dir \S+ \S+ \S+ fovy (\S+)", log)]
assert len(frames) == 166 and frames[97] == (35,-500,160,62) and frames[118] == (90,-440,190,73)
assert frames[157] != frames[97] and frames[157] != frames[118]
# Protect the stock HUD from clipping, verify the selected choice, the
# transition to the final node and visible subtitles on both camera shots.
metrics = {}
for frame in shots:
    path, = home.glob(f"frame_*{frame:06}_t*.png")
    with Image.open(path) as image:
        assert image.size == (1280, 720)
        rgb = image.convert("RGB")
        def count(box, accept):
            return sum(accept(*pixel) for pixel in rgb.crop(box).getdata())
        metrics[frame] = dict(
            emblem=count((150,5,430,48), lambda r,g,b: b>135 and g>80 and r<110),
            selected=count((235,520,880,618), lambda r,g,b: r>228 and g>181 and 90<b<150),
            subtitles=count((230,642,900,685), lambda r,g,b: min(r,g,b)>210))
assert metrics[54]["selected"] > 15000 and metrics[72]["selected"] < 100
assert min(metrics[i]["subtitles"] for i in [98,119]) > 200
assert min(m["emblem"] for m in metrics.values()) > 3000, metrics
streams = [path.read_bytes() for path in audio.glob("stream-*-1ch-11025.raw")]
assert sum(s.startswith(pcm[:512]) for s in streams) >= 4
# A seek rebuilds the music from its new sample offset.
offset = int(struct.unpack("f", struct.pack("f", 2.1))[0] * 11025)
assert any(s.startswith(pcm[i*2:i*2+512]) for s in streams for i in (offset, offset+1))
summary = dict(region=region, gameSHA256=hashlib.sha256(game.read_bytes()).hexdigest(), metrics=metrics,
               digest=info["Digest"], samples=[len(s)//2 for s in streams],
               camera=[frames[i-1] for i in shots], screenshots=shots)
(home / "verified.json").write_text(json.dumps(summary, indent=2))
print("PASS", summary)
