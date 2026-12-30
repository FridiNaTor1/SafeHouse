"""Build trusted sample copies and check the optional lifecycle ABI in the PAL engine."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import shutil
import subprocess
import tempfile

parser = argparse.ArgumentParser()
for key in ('runtime', 'cli', 'data', 'samples', 'evidence'):
    parser.add_argument(key, type=lambda s: Path(s).resolve(strict=True))
args = parser.parse_args()
root = Path(tempfile.mkdtemp(prefix='events-', dir=args.evidence))
print(root, flush=True)
mods = root / 'Mods'
mods.mkdir()
env = {k:v for k,v in os.environ.items() if not k.startswith(('SLY3', 'SLY2'))}
env.update(SDL_AUDIODRIVER='dummy', SLY2N_GADGETPRINT='1', TMP=str(root), TEMP=str(root))
engine_hash = hashlib.sha256(args.runtime.read_bytes()).digest()


def cli(*items, reject=None):
    proc = subprocess.run([args.cli,*items], cwd=root, env=env, capture_output=True, timeout=100)
    output = (proc.stdout + proc.stderr).decode(errors='replace')
    if reject:
        assert proc.returncode and reject in output, output
        (root/'rejected.txt').write_text(output,encoding='utf-8')
    else:
        assert not proc.returncode, output
    return proc.stdout


def build(project, code):
    (project.parent/'src'/'main.cpp').write_text(code, encoding='utf-8')
    cli('build',project)
    archive, = (project.parent/'dist').glob('*.sly3mod')
    info = json.loads(cli('library','inspect',archive))
    cli('library','install',mods,archive,info['Digest'])
    cli('library','enable',mods,info['Id'],info['Digest'])
    return archive


def play(name, expected, absent=(), ordinary=False, resets=False):
    profile = root/name
    profile.mkdir()
    frames = 620 if resets else 110
    run_env = env.copy()
    if resets:
        run_env['SLY3_DEATHAT'] = '75,340'
    cmd = [args.runtime,'--data-dir',args.data,'--user-dir',profile,'--mods',mods,'--headless',
           '--fixed-dt','--renderer','opengl','--size','1280x720','--frames',str(frames),
           '--screenshot',profile/'proof.png']
    cmd += ['--world','4'] if ordinary else ['--mod-test-world','--no-mod-packages',
            '--guest-library',mods,'--press','L1@66+43']
    proc = subprocess.run(cmd,env=run_env,cwd=profile,timeout=140,stdout=subprocess.PIPE,stderr=subprocess.STDOUT)
    log = proc.stdout.decode(errors='replace')
    (profile/'game.log').write_text(log,encoding='utf-8')
    assert proc.returncode==0 and f'{frames} frames: update' in log, (name,proc.returncode,log[-600:])
    cursor = 0
    for marker in expected:
        offset = log.find(marker, cursor)
        assert offset >= 0, (name,marker,log[-1000:])
        cursor = offset + len(marker)
    for marker in ['guest shutdown failed','quarantined guest:',*absent]:
        assert marker not in log, (name, marker)
    assert hashlib.sha256(args.runtime.read_bytes()).digest() == engine_hash
    if name == 'unloading-trap':
        assert log.count('quarantined world_unloading') == 1
    print('PASS', name, flush=True)
    return log


hud = root/'hud'/'events.slyn'
cli('new',hud)
src = hud.parent/'src'/'main.cpp'
legacy = src.read_text(encoding='utf-8')
code = r'''#include <sly/sdk.h>
static int state;
int sly_mod_init() { state = 1; return SLY_OK; }
SLY_EVENT(unsigned type, unsigned offset, unsigned length) {
    if (offset || length) __builtin_trap();
    if (type == SLY_WORLD_LOADED && state == 1) {
        if (sly::hud::message("World ready") != SLY_OK) __builtin_trap();
        state = 2;
    } else if (type == SLY_WORLD_UNLOADING && state == 3) {
        if (sly::hud::message("Too late") != SLY_E_DENIED) __builtin_trap();
        state = 4;
    } else __builtin_trap();
}
void sly_mod_update(float) {
    if (state != 2 && state != 3) __builtin_trap();
    state = 3;
}
void sly_mod_shutdown() { if (state != 4) __builtin_trap(); }
'''
archive = build(hud,code)
before = archive.read_bytes()
src.write_text(legacy + '\nextern "C" __attribute__((export_name("sly_mod_event"))) void bad(float) {}\n',encoding='utf-8')
cli('build',hud,reject='bad guest lifecycle signature')
assert archive.read_bytes() == before
print('PASS invalid-signature-preserves-package',flush=True)
loaded = 'world_loaded hud'
unload = 'sly-runtime: world_unloading'
closed = 'released events'
forbidden = ['quarantined', 'rejected world_loaded']
sequence = [loaded, 'HUD 11 bytes', 'active events ', '110 frames:', unload, 'guest stopped, HUD 0 bytes', closed]
play('world-order',sequence,forbidden)
# Real in-place resets use the existing debug death broadcast in an isolated profile.
activate = [loaded,'HUD 11 bytes','active events ']
release = [unload,'guest stopped, HUD 0 bytes',closed]
reset = ['world 4 v_canal reset in place']
trace = play('repeat-world',activate+['death broadcast at frame 75']+release+reset+
             activate+['death broadcast at frame 340']+release+reset+activate+['620 frames:']+release,
             forbidden,ordinary=True,resets=True)
assert trace.count(loaded) == trace.count(unload) == trace.count(closed) == 3

jet = root/'jetpack'/'jetpack.slyn'
shutil.copytree(args.samples/'jetpack',jet.parent,ignore=shutil.ignore_patterns('build','dist'))
original = (jet.parent/'src'/'main.cpp').read_text(encoding='utf-8')
jet_code = original + '''
SLY_EVENT(unsigned type, unsigned, unsigned) {
    if (type != SLY_WORLD_LOADED && type != SLY_WORLD_UNLOADING) __builtin_trap();
}
'''
build(jet,jet_code)
build(hud,code.replace('state = 4;', '__builtin_trap();'))
play('unloading-trap',[loaded,'world_loaded ability','jetpack: start',unload,'released outback-survey-jetpack'],
     [closed,'rejected world_loaded'])
build(hud,code.replace('state = 2;', 'for (;;) __asm__ volatile("");'))
log = play('loaded-budget',['rejected world_loaded hud:', 'instruction limit', 'active outback-survey-jetpack',
                             '110 frames:',unload,'released outback-survey-jetpack'],
           ['active events ',closed],ordinary=True)
build(hud,code)
manifest = jet.parent/'manifest.json'
doc = json.loads(manifest.read_text(encoding='utf-8'))
doc['dependencies'] = [{'id':'events','version':'=1.0.0'}]
manifest.write_text(json.dumps(doc),encoding='utf-8')
build(jet,jet_code)
ordered = [loaded,'active events ','world_loaded ability','active outback-survey-jetpack','jetpack: start',
           'jetpack: stop',unload,'released outback-survey-jetpack',unload,closed]
play('dependent-order',ordered,forbidden)
build(hud,code.replace('state = 2;', '__builtin_trap();'))
play('skipped-dependent',['rejected world_loaded hud:','skipped outback-survey-jetpack: provider failed to start'],
     ['active events ','world_loaded ability','active outback-survey-jetpack',unload],ordinary=True)
build(hud,code)
build(jet,original + '\nSLY_EVENT(unsigned, unsigned, unsigned) { __builtin_trap(); }\n')
play('jet-revoked',['active events ', 'rejected world_loaded ability:', 'revoked ability ', unload,closed],
     ['active outback-survey-jetpack','jetpack: start'],ordinary=True)
build(jet,jet_code)
play('recovery',ordered,forbidden)
build(hud,legacy)
build(jet,original)
play('legacy',['active events ', 'jetpack: start', 'jetpack: stop','released outback-survey-jetpack',closed],
     [*forbidden,'world_loaded',unload])
