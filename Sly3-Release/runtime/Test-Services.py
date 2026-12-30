"""Build two SDK projects and check cross-package C++ calls on the opt-in PAL runtime."""
import argparse
import json
import os
from pathlib import Path
import subprocess
import tempfile

parser = argparse.ArgumentParser()
for key in ('runtime','cli','disc','original_jetpack','evidence'):
    parser.add_argument(key, type=lambda s: Path(s).resolve(strict=True))
args = parser.parse_args()
root = Path(tempfile.mkdtemp(prefix='services-', dir=args.evidence))
print(root, flush=True)
mods = root/'Mods'
mods.mkdir()
env = {k:v for k,v in os.environ.items() if not k.startswith(('SLY3_', 'SLY2_','SLY2N_'))}
env['SDL_AUDIODRIVER'] = 'dummy'


def cli(*items):
    result = subprocess.run([args.cli,*items],cwd=root,env=env,capture_output=True,timeout=90)
    assert result.returncode == 0, (items,result.stdout,result.stderr)
    return result.stdout


def manifest(project):
    return json.loads((project.parent/'manifest.json').read_text(encoding='utf-8'))


def build(project,doc,code):
    folder = project.parent
    (folder/'manifest.json').write_text(json.dumps(doc,indent=2),encoding='utf-8')
    (folder/'src'/'main.cpp').write_text(code,encoding='utf-8')
    cli('build',project)
    archive = folder/'dist'/(doc['id']+'.sly3mod')
    info = json.loads(cli('library','inspect',archive))
    cli('library','install',mods,archive,info['Digest'])
    cli('library','enable',mods,info['Id'],info['Digest'])
    return info['Digest']


def play(name,expect,code=0):
    profile = root/name
    profile.mkdir()
    cmd = [args.runtime,'--disc',args.disc,'--user-dir',profile,'--mods',mods,'--headless','--fixed-dt',
           '--renderer','opengl','--size','1280x720','--frames','60','--mod-test-world','--no-mod-packages',
           '--guest-library',mods,'--guest-required','dashboard','--screenshot',profile/'proof.png']
    proc = subprocess.run(cmd,env=env,cwd=profile,timeout=140,stdout=subprocess.PIPE,stderr=subprocess.STDOUT)
    log = proc.stdout.decode(errors='replace')
    (profile/'game.log').write_text(log,encoding='utf-8')
    assert proc.returncode==code and all(marker in log for marker in expect), (name,proc.returncode,log[-1000:])
    if not code:
        assert 'quarantined' not in log and 'sly-runtime: active dashboard' in log
    print('PASS', name, flush=True)


provider = root/'Provider'/'Engine.slyn'
consumer = root/'Consumer'/'Dashboard.slyn'
cli('sample','jetpack',args.original_jetpack,provider)
cli('new',consumer)
p = manifest(provider)
c = manifest(consumer)
p['permissions'].append('services.provide')
c['permissions'].append('services.call.'+p['id'])
c['dependencies'] = [dict(id=p['id'],version='>=1.0.0')]
body = (provider.parent/'src'/'main.cpp').read_text(encoding='utf-8')
service = body + '''
SLY_SERVICE(unsigned method, int value) {
    return method == 1 ? value + 21 : -1;
}
'''
caller = '''#include <sly/sdk.h>

int sly_mod_init() {
    int result = -17;
    if (sly::call("other", 1, 21, result) != SLY_E_DENIED || result != -17) return 1;
    if (sly::call("PROVIDER", 1, 21, result) != SLY_OK) return 2;
    if (result != 42) return 3;
    return sly::hud::message("Jetpack service returned 42");
}

void sly_mod_update(float) {
    int result = 0;
    for (int i = 0; i < 8; ++i)
        if (sly::call("PROVIDER", 1, i, result) || result != i + 21) __builtin_trap();
    if (sly::call("PROVIDER", 1, 10, result) != SLY_E_LIMIT || result != 28) __builtin_trap();
}

void sly_mod_shutdown() { sly::hud::clear(); }
'''.replace('PROVIDER',p['id'])
build(provider,p,service)
digest = build(consumer,c,caller)
play('success',['HUD 27 bytes','released dashboard','released '+p['id']])
build(provider,p,service.replace('value + 21','value + 20'))
play('changed-result',['sly_mod_init returned 3','unable to start dashboard'],1)
build(provider,p,service.replace('return method == 1 ? value + 21 : -1;', 'for (;;) {}'))
play('budget',['sly_mod_init returned 2','unable to start dashboard','instruction limit exceeded'],1)
build(provider,p,service)
assert json.loads(cli('library','inspect',consumer.parent/'dist'/'dashboard.sly3mod'))['Digest']==digest
play('recovery',['HUD 27 bytes','released dashboard'])
