"""Build two fresh identities, check the installed ABI 2 and a no-mod PAL control."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import subprocess
import tempfile
import zipfile

parser = argparse.ArgumentParser(description=__doc__)
for key in ('runtime','cli','data','assets','evidence'):
    parser.add_argument(key, type=lambda s: Path(s).resolve(strict=True))
parser.add_argument("--camera", action="store_true", help="Have the two mods compete for the same camera")
args = parser.parse_args()
root = Path(tempfile.mkdtemp(prefix='identity-',dir=args.evidence))
print(root,flush=True)
env = {k:v for k,v in os.environ.items() if not k.startswith(('SLY3','SLY2'))}
env.update(SDL_AUDIODRIVER='dummy', SLY2N_GADGETPRINT='1', TMP=str(root), TEMP=str(root))
if args.camera:
    env["SLY3_DRAWMATPRINT"]="24"
mods = root/'Mods'
mods.mkdir()
engine_digest = hashlib.sha256(args.runtime.read_bytes()).hexdigest()

def run(name,*cmd):
    proc = subprocess.run(cmd,env=env,cwd=root,timeout=180,stdout=subprocess.PIPE,stderr=subprocess.STDOUT)
    (root/(name+'.log')).write_bytes(proc.stdout)
    assert proc.returncode == 0, (name,proc.returncode,proc.stdout[-600:])
    return proc.stdout.decode('utf-8',errors='replace')

for role,title,asset in [('ability','Glider','jetpack/Survey Jetpack - PAL.sly3mod'),
                         ('vehicle','Taxi','canal-coupe/Canal Coupe - PAL.sly3mod')]:
    project = root/title/(title+'.slyn')
    run(title+'-new',args.cli,'new',role,args.assets/asset,project)
    if args.camera:
        manifest = project.parent/'manifest.json'
        doc = json.loads(manifest.read_bytes())
        doc['permissions'] += ['camera.read','camera.write']
        manifest.write_text(json.dumps(doc),encoding='utf-8')
        main = project.parent/'src/main.cpp'
        source = main.read_text(encoding="utf-8")
        check = """
static bool participated;
static void checkCamera() {
    sly::camera::View view{};
    if (sly::camera::state(view) != SLY_OK) return;
    sly_handle_t lease{};
    const int result = sly::camera::acquire(lease);
    if (result == SLY_OK) {
        if (sly::camera::setFov(lease, MINE)) __builtin_trap();
    } else if (result != SLY_E_CONFLICT || lease || view.fovY != OTHER) {
        __builtin_trap();
    }
    participated = true;
}
void sly_mod_shutdown() { if (!participated) __builtin_trap(); }
"""
        mine,other = ("78.f","92.f") if role=="ability" else ("92.f","78.f")
        source = source.replace("void sly_mod_shutdown() {}",check.replace("MINE",mine).replace("OTHER",other))
        source = source.replace("void sly_mod_update(float dt) {","void sly_mod_update(float dt) { checkCamera();")
        assert "checkCamera();" in source
        main.write_text(source,encoding="utf-8")
    run(title+'-build',args.cli,'build',project)
    archive, = (project.parent/'dist').glob('*.sly3mod')
    info = json.loads(run(title+'-inspect',args.cli,'library','inspect',archive))
    expected = ['runtime.basic', 'behavior.'+role, 'hud.panel']
    if role == 'vehicle':
        expected.append('ui.menu')
    if args.camera:
        expected += ['camera.read','camera.write']
    assert info['Id'] == title.lower() and info['Permissions'] == expected
    assert info['UsesPanel'] and info['UsesMenu'] == (role == 'vehicle')
    with zipfile.ZipFile(archive) as z:
        manifest = json.loads(z.read('mod.json'))
        assert manifest['runtime']['abi']=='behavior.2' and manifest['runtime']['behavior']==role
        assert z.read('binaries/main.wasm').startswith(b'\0asm')
        if role=='ability':
            assert json.loads(z.read('files/Gadgets/Definitions/glider/ability.json'))['name']==title
        else:
            assert json.loads(z.read('files/vehicles.json'))['vehicles'][0]['displayName']==title
    run(title+'-install',args.cli,'library','install',mods,archive,info['Digest'])
    run(title+'-enable',args.cli,'library','enable',mods,info['Id'],info['Digest'])

for case,enabled in [('without',False),('with',True)]:
    profile = root/case
    profile.mkdir()
    target = mods if enabled else profile/'Mods'
    log = run(case,args.runtime,'--data-dir',args.data,'--user-dir',profile,'--mods',target,
              '--headless','--fixed-dt','--renderer','opengl','--size','1280x720',
              '--screenshot',profile/'proof.png','--mod-test-world','--no-mod-packages',
              *(['--guest-library',mods] if enabled else []),
              '--frames','501','--press','L1@66+43,L3@460+3,R3@460+3,CROSS@470+2')
    assert '501 frames: update' in log and 'quarantined' not in log and 'guest rejected' not in log
    for marker in ('sly-runtime: active ','jetpack: start ','vehicle spawn: L3+R3',' parked oid='):
        assert (marker in log)==enabled, (case,marker)
    if enabled:
        for marker in ('active taxi 1.0.0','active glider 1.0.0','jetpack: start glider:ability',
                       'vehicle spawn: taxi parked oid=', 'released glider','released taxi'):
            assert marker in log,marker
        assert 'canal-coupe' not in log and 'outback-survey-jetpack' not in log
    if enabled and args.camera:
        assert 'guest shutdown failed' not in log and log.count("guest stopped, HUD 0 bytes")==2
        fov, = [float(line.split()[-1]) for line in log.splitlines() if line.startswith("drawcam ")]
        assert fov in (78,92), fov
        print("PASS one camera owner, other mod received conflict, drawn FOV",fov,flush=True)
    assert engine_digest == hashlib.sha256(args.runtime.read_bytes()).hexdigest()
    print('PASS',case,engine_digest,flush=True)
