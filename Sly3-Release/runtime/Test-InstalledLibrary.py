"""Run with a PAL disc and a test library that grants HUD, Coupe and Jetpack.
Only temporary copies are modified. No saved game or original installation is used.
"""
from pathlib import Path
import argparse
import json
import os
import shutil
import subprocess
import tempfile

parser = argparse.ArgumentParser()
for name in ('runtime','disc','library','evidence'):
    parser.add_argument(name, type=lambda s: Path(s).resolve(strict=True))
args = parser.parse_args()
root = Path(tempfile.mkdtemp(prefix='mixed-', dir=args.evidence))
print(root, flush=True)
mods = root/'Mods'
packages = mods/'Packages'
grants = mods/'.slyforge'/'grants'
grants.mkdir(parents=True)
for mod in ['hello','canal-coupe','outback-survey-jetpack']:
    shutil.copytree(args.library/'Packages'/mod, packages/mod)
    shutil.copyfile(args.library/'.slyforge'/'grants'/(mod+'.json'),grants/(mod+'.json'))
for version, id in [(1,'old-asset'), (2,'old-lua')]:
    target = packages/id
    (target/'files').mkdir(parents=True)
    doc = dict(id=id, format='safehouse-mod', format_version=version, game='sly3', regions=['Europe'])
    if version == 2:
        doc['runtime'] = dict(api=1,entry='scripts/main.lua')
        (target/'scripts').mkdir()
        (target/'scripts'/'main.lua').write_text('return { on_world_ready = function(context) return "Lua ready" end }')
    (target/'mod.json').write_text(json.dumps(doc))
env = {k:v for k,v in os.environ.items() if not k.startswith(('SLY3_', 'SLY2_','SLY2N_'))}
env['SDL_AUDIODRIVER'] = 'dummy'

def play(name, options, expect, reject=(), code=0):
    profile = root/name
    profile.mkdir()
    cmd = [args.runtime,'--disc',args.disc,'--user-dir',profile,'--mods',mods,'--headless','--fixed-dt',
           '--renderer','opengl','--size','1280x720','--frames','60',*options]
    proc = subprocess.run(cmd,env=env,cwd=profile,timeout=140,capture_output=True)
    log = (proc.stdout+b'\n'+proc.stderr).decode(errors='replace')
    (profile/'game.log').write_text(log,encoding='utf-8')
    assert proc.returncode==code, (name,proc.returncode,log[-600:])
    for text in expect:
        assert text in log, (name,text,log[-900:])
    for text in ('quarantined','guest shutdown failed','mods with program code (format 3) do not run',*reject):
        assert text not in log, (name,text)
    print('PASS', name, flush=True)

legacy = ['mods: package old-asset','mods: Lua old-lua world.ready','Lua ready']
hud = 'guest initialized, world 4, HUD 19 bytes'
both = ['ability guest initialized','vehicle guest initialized']
test = ['--mod-test-world','--no-mod-packages','--guest-library',mods]
play('ordinary',['--world','4'],[*legacy,hud,*both],['equipped on L1'])
play('isolated',test,[hud,*both],legacy)
play('mixed-flags',test+['--mod-package',packages/'old-lua'],['requires an isolated'],code=2)
play('disabled',['--mod-test-world','--no-mod-packages'],[],[hud,*legacy,*both])
for id in ['canal-coupe','outback-survey-jetpack']:
    (grants/(id+'.json')).unlink()
with (packages/'hello'/'mod.json').open('a') as f:
    f.write(' ')
play('changed',test,['grant mismatch','no approved packages'],[hud,*both],code=1)
play('legacy-recovery',['--world','4'],[*legacy,'grant mismatch'],[hud,*both])
