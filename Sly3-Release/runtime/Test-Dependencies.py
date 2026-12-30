"""Exercise the SDK dependency resolver against the opted-in PAL engine in new profiles."""
import argparse
import json
import os
from pathlib import Path
import subprocess
import tempfile
import zipfile

parser = argparse.ArgumentParser()
for key in ('runtime','cli','disc','jetpack','coupe','evidence'):
    parser.add_argument(key, type=lambda s: Path(s).resolve(strict=True))
args = parser.parse_args()
root = Path(tempfile.mkdtemp(prefix='providers-', dir=args.evidence))
print(root, flush=True)
mods = root/'Mods'
mods.mkdir()
env = {k:v for k,v in os.environ.items() if not k.startswith(('SLY3_', 'SLY2_','SLY2N_'))}
env['SDL_AUDIODRIVER'] = 'dummy'


def cli(*items):
    result = subprocess.run([args.cli,*items],cwd=root,env=env,capture_output=True,timeout=90)
    assert result.returncode == 0, (items,result.stdout,result.stderr)
    return result.stdout


def require(path, provider, version):
    target = root/path.name
    with zipfile.ZipFile(path) as src, zipfile.ZipFile(target,'x') as out:
        for name in src.namelist():
            data = src.read(name)
            if name == 'mod.json':
                manifest = json.loads(data)
                manifest['dependencies'] = [dict(id=provider,version=version)]
                data = json.dumps(manifest).encode()
            out.writestr(name,data)
    return target


def approve(path):
    info = json.loads(cli('library','inspect',path))
    cli('library','install',mods,path,info['Digest'])
    cli('library','enable',mods,info['Id'],info['Digest'])
    return info['Digest']


def play(name, options, expect, reject=(), code=0):
    profile = root/name
    profile.mkdir()
    cmd = [args.runtime,'--disc',args.disc,'--user-dir',profile,'--mods',mods,'--headless','--fixed-dt',
           '--renderer','opengl','--size','1280x720','--frames','60',*options]
    proc = subprocess.run(cmd,env=env,cwd=profile,timeout=140,stdout=subprocess.PIPE,stderr=subprocess.STDOUT)
    log = proc.stdout.decode(errors='replace')
    (profile/'game.log').write_text(log,encoding='utf-8')
    assert proc.returncode==code, (name,proc.returncode,log[-600:])
    cursor = 0
    for marker in expect:
        offset = log.find(marker,cursor)
        assert offset >= 0, (name,marker,log[-900:])
        cursor = offset + len(marker)
    for marker in reject:
        assert marker not in log, (name,marker)
    print('PASS', name, flush=True)


project = root/'project'/'hello.slyn'
cli('new',project)
source = project.parent/'src'/'main.cpp'
original = source.read_text(encoding='utf-8')


def build(text):
    source.write_text(text,encoding='utf-8')
    cli('build',project)
    return approve(project.parent/'dist'/'hello.sly3mod')


build(original)
jet = 'outback-survey-jetpack'
car = 'canal-coupe'
approve(require(args.jetpack,'hello','=1.0.0'))
coupe = require(args.coupe,jet,'>=1.0.0')
stamp = approve(coupe)
stage = root/'staged'
cli('library','stage-test',mods,coupe,stamp,'Europe',stage)
flags = ['--mod-test-world','--no-mod-packages']
required = ['--guest-required',car]
test = flags+['--guest-library',stage]+required
ids = ['hello',jet,car]
order = ['sly-runtime: active '+id+' 1.0.0' for id in ids]
reverse = ['sly-runtime: released '+id for id in reversed(ids)]
play('chain',test,order+reverse,['quarantined','failed to start'])
play('missing-library',flags+required,['--guest-required needs --guest-library'],code=2)
cli('library','disable',stage,jet)
play('denied',test,['required project missing or blocked'],['sly-runtime: active '],1)
assert 'return show_message();' in original and '(float seconds) {}' in original
build(original.replace('return show_message();','return show_message() == 0 ? 1 : 2;'))
ordinary = ['--world','4']
play('init-failure',ordinary,['unable to start hello']+['skipped '+id+': provider failed to start' for id in [jet,car]],
     ['sly-runtime: active ', 'vehicle spawn: L3+R3', 'mods: gadget '+jet+':'])
build(original.replace('(float seconds) {}','(float seconds) { __builtin_trap(); }'))
play('update-failure',ordinary,['quarantined guest:','quarantined '+jet+': dependency hello stopped',
     'quarantined '+car+': dependency '+jet+' stopped'])
failed = (root/'update-failure'/'game.log').read_text(encoding='utf-8')
for kind in ['vehicle', 'ability']:
    assert failed.count('sly-runtime: revoked '+kind+' ') == 1, (kind, failed[-600:])
build(original)
play('recovery',ordinary,order+reverse,['quarantined','failed to start'])

# A valid module with mismatched gameplay data must not start a legacy replacement.
bad = root/'bad-car.sly3mod'
with zipfile.ZipFile(coupe) as src, zipfile.ZipFile(bad,'x') as out:
    for name in src.namelist():
        payload = src.read(name)
        if name == 'files/vehicles.json':
            data = json.loads(payload)
            data['vehicles'][0]['spawn']['enabled'] = False
            payload = json.dumps(data).encode()
        out.writestr(name,payload)
approve(bad)
play('asset-denied',ordinary,order[:2]+['unable to start '+car]+reverse[1:],
     [order[2],'vehicle spawn: L3+R3'])
approve(coupe)
play('asset-restored',ordinary,order+reverse,['quarantined','failed to start'])
