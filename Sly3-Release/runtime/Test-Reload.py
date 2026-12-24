"""Replay approved, separately built code at deterministic PAL Test World frames."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import shutil
import subprocess
import tempfile

parser = argparse.ArgumentParser()
for key in ('runtime','cli','data','samples','evidence'):
    parser.add_argument(key, type=lambda s: Path(s).resolve(strict=True))
args = parser.parse_args()
root = Path(tempfile.mkdtemp(prefix='swap-',dir=args.evidence))
print(root,flush=True)
env = {k:v for k,v in os.environ.items() if not k.startswith(('SLY3','SLY2'))}
env.update(SDL_AUDIODRIVER='dummy', SLY2N_GADGETPRINT='1', TMP=str(root), TEMP=str(root))
engine_hash = hashlib.sha256(args.runtime.read_bytes()).digest()


def cli(*items):
    proc = subprocess.run([args.cli,*items], cwd=root, env=env, capture_output=True, timeout=100)
    assert not proc.returncode, proc.stderr + proc.stdout
    return proc.stdout


def stage(name, project, code):
    folder = root/name
    folder.mkdir()
    (project.parent/'src'/'main.cpp').write_text(code, encoding='utf-8')
    cli('build',project)
    archive, = (project.parent/'dist').glob('*.sly3mod')
    info = json.loads(cli('library','inspect',archive))
    cli('library','install',folder,archive,info['Digest'])
    cli('library','enable',folder,info['Id'],info['Digest'])
    return folder


def play(name,initial,swaps,expect,project='reload',exitcode=0,button='L1'):
    profile = root/name
    profile.mkdir()
    cmd = [args.runtime,'--data-dir',args.data,'--user-dir',profile,'--mods',profile/'Mods',
           '--headless','--fixed-dt','--renderer','opengl','--size','1280x720','--frames','110',
           '--screenshot',profile/'proof.png','--mod-test-world','--no-mod-packages',
           '--guest-library',initial,'--guest-required',project,'--press',button+'@66+43']
    for frame,folder in swaps:
        cmd.extend(['--guest-reload-at',str(frame),folder])
    proc = subprocess.run(cmd,env=env,cwd=profile,timeout=140,stdout=subprocess.PIPE,stderr=subprocess.STDOUT)
    log = proc.stdout.decode(errors='replace')
    (profile/'game.log').write_text(log,encoding='utf-8')
    assert proc.returncode==exitcode, (name,proc.returncode,log[-600:])
    if not exitcode:
        assert '110 frames: update' in log and log.count('sly-runtime: active '+project+' ') == 1
        assert 'quarantined' not in log and 'guest shutdown failed' not in log
        assert log.count('sly-runtime: reload '+project+' applied') == sum(' applied at ' in s for s in expect)
    for marker in expect:
        assert marker in log,(name,marker,log[-1000:])
    assert hashlib.sha256(args.runtime.read_bytes()).digest() == engine_hash
    print('PASS',name,flush=True)
    return log


hud = root/'hud'/'reload.slyn'
cli('new',hud)
src = '''#include <sly/sdk.h>
int sly_mod_init() { return sly::hud::message("Initial"); }
void sly_mod_update(float) {}
void sly_mod_shutdown() { sly::hud::clear(); }
'''
first = stage('initial',hud,src)
new = stage('second',hud,src.replace('Initial','Reloaded in Test World'))
reject = stage('invalid-init',hud,src.replace('return sly::hud::message("Initial");',
    'sly::hud::message("Must never appear"); return 17;'))
bad_event = stage('invalid-event',hud,src+'''
SLY_EVENT(unsigned, unsigned, unsigned) { __builtin_trap(); }
''')
broken = stage('changed',hud,src)
with (broken/'Packages'/'reload'/'mod.json').open('ab') as stream:
    stream.write(b' ')
manifest = hud.parent/'manifest.json'
doc = json.loads(manifest.read_text(encoding='utf-8'))
doc['permissions'].append('world.read')
manifest.write_text(json.dumps(doc),encoding='utf-8')
other = stage('extra-permission',hud,src)
play('bad-args',first,[(40,new),(39,new)],[],exitcode=2)
play('rollback',first,[(15,new),(30,reject),(45,bad_event),(60,first)],
     ['reload reload applied at 15, HUD 22 bytes','reload reload rejected at 30, HUD 22 bytes - sly_mod_init returned 17',
      'reload reload rejected at 45, HUD 22 bytes - Exception:', 'reload reload applied at 60, HUD 7 bytes'])
play('blocked',first,[(10,other),(15,broken),(30,new)],
     ['restart required for changed contract or dependencies at 10','invalid replacement package or grant at 15',
      'reload reload applied at 30, HUD 22 bytes'])
jet = root/'jetpack'/'jetpack.slyn'
shutil.copytree(args.samples/'jetpack',jet.parent,ignore=shutil.ignore_patterns('build','dist'))
original = (jet.parent/'src'/'main.cpp').read_text(encoding='utf-8')
base = stage('jet-original',jet,original)
assert original.count('in.burnRate * dt') == 1
tuned = stage('jet-tuned',jet,original.replace('in.burnRate * dt','in.burnRate * dt * 2.f'))
project = 'outback-survey-jetpack'
play('jet-control',base,[],['fuel=58.48','86 behavior frame responses'],project)
play('jet-in-flight',base,[(88,tuned)],['jetpack: start','reload '+project+' applied at 88, HUD 0 bytes',
     'jetpack: stop','86 behavior frame responses'],project)
import re
def fuel(case):
    text = (root/case/'game.log').read_text(encoding='utf-8')
    match = re.search(r'jetpack: stop .*?fuel=([\d.]+)',text)
    assert match
    return float(match[1])
a,b = fuel('jet-control'),fuel('jet-in-flight')
assert 9 < a-b < 13, (a,b)
print('Fuel',a,'->',b,flush=True)
if 'in.testWorld ? EquipL1' in original:
    if 'MotionProfile' in original:
        anchor = 'sly_mod_submit_frame(&motion, sizeof motion);'
        assert original.count(anchor) == 1
        fast = stage('fast-camera',jet,original.replace(anchor,
            'motion.lowerCm = 0.f; motion.upperCm = 0.f; motion.followSeconds = .04f; ' + anchor))
        invalid = stage('bad-camera',jet,original.replace(anchor,'motion.followSeconds = 0.f; ' + anchor))
        play('camera-after-swap',base,[(73,fast)],['reload '+project+' applied at 73','fuel=58.48'],project)
        play('camera-rollback',base,[(73,fast),(88,invalid)],['reload '+project+' applied at 73',
             'restart required for changed or invalid registration','fuel=58.48'],project)
        def screenshot(name):
            return (root/name/'proof.png').read_bytes()
        assert screenshot('jet-control') != screenshot('camera-after-swap')
        assert screenshot('camera-after-swap') == screenshot('camera-rollback')
        print('PASS camera changed and invalid replacement preserved last good frame', flush=True)
    r2 = stage('right-slot',jet,original.replace('in.testWorld ? EquipL1','in.testWorld ? EquipR2'))
    log = play('left-inactive',r2,[],['Ability equipped on R2'],project)
    assert 'jetpack: start' not in log
    play('right-active',r2,[],['Ability equipped on R2','jetpack: start','fuel=58.48'],project,button='R2')
    play('rebind-rejected',base,[(88,r2)],['restart required for changed or invalid registration',
         'fuel=58.48','86 behavior frame responses'],project)
    declined = stage('declined',jet,original.replace('in.testWorld ? EquipL1','in.testWorld ? 0u'))
    log = play('inactive',declined,[],['registration declined or invalid'],project,exitcode=1)
    assert 'equipped on' not in log and 'jetpack: start' not in log
