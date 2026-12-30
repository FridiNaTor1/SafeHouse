"""Verify guest appearance with real game captures. Run against trusted local projects."""
import importlib.util
import json
import os
from pathlib import Path
import shutil
import sys
import tempfile
from PIL import Image

spec = importlib.util.spec_from_file_location('play', Path(__file__).with_name('Test-BehaviorFailures.py'))
play = importlib.util.module_from_spec(spec)
spec.loader.exec_module(play)

runtime, cli, data, projects, out = map(Path, sys.argv[1:])
root = Path(tempfile.mkdtemp(prefix='appearance-', dir=out))
print(root, flush=True)
report = dict(disc=json.loads((data/'extraction_manifest.json').read_text(encoding='utf-8'))['disc'],
              host=play.digest(runtime), cases={})
for case in ('sample', 'custom', 'unstyled', 'invalid'):
    work = root/case
    source = work/'source'
    shutil.copytree(projects/'jetpack', source, ignore=shutil.ignore_patterns('build','dist'))
    main = source/'src/main.cpp'
    code = main.read_text(encoding='utf-8')
    anchor = '    return style;'
    assert code.count(anchor) == 1
    if case == 'custom':
        code = code.replace(anchor, '''    style.count = 0;
    style.polygon(0xff00ffff, P{-32,-32}, P{32,-32}, P{32,32}, P{-32,32});
    style.trail.lifeSeconds = 0;
''' + anchor)
    elif case == 'unstyled':
        code = code.replace('out.actions |= DefineStyle;', '(void)0;')
    elif case == 'invalid':
        code = code.replace(anchor, '    style.count = 21;\n' + anchor)
    main.write_text(code, encoding='utf-8')
    stage = work/'stage'
    env = {k:v for k,v in os.environ.items() if not k.upper().startswith(('SLY2','SLY3'))}
    env.update(TEMP=str(work), TMP=str(work), SDL_AUDIODRIVER='dummy')
    play.execute([cli, 'build', source/'jetpack.slyn', '--stage-test', stage], work, 'build', env)
    env.update(SLY3_RUNTIME_TEST_BEHAVIOR=str(stage), SLY2N_GADGETPRINT='1')
    r = report['cases'][case] = dict(wasm=play.digest(stage/'binaries/main.wasm'))
    for mode, count, buttons in [('icon', 142, 'SELECT@76+3'), ('flight', 110, 'L1@66+43')]:
        mods = work/mode/'Mods'
        mods.mkdir(parents=True)
        png = work/(mode+'.png')
        argv = [runtime,'--data-dir',data,'--user-dir',mods.parent,'--mods',mods,
                '--mod-test-world','--no-mod-packages','--mod-package',stage/'Overlay','--headless',
                '--fixed-dt','--renderer','opengl','--size','1280x720','--screenshot',png,
                '--frames',str(count),'--press',buttons]
        if case == 'invalid':
            try:
                play.execute(argv, work, mode, env)
            except RuntimeError as err:
                assert 'exited 1,' in str(err)
            else:
                raise RuntimeError('invalid appearance accepted')
            log = (work/(mode+'.log')).read_text(encoding='utf-8', errors='replace')
            assert 'registration declined or invalid' in log and 'equipped on' not in log
            break
        log = play.execute(argv, work, mode, env)
        assert 'ability guest initialized' in log and 'quarantined' not in log
        if mode == 'flight':
            assert 'jetpack: start' in log
        with Image.open(png) as capture:
            pixels = capture.convert('RGB')
            r[mode] = play.digest(png)
            if mode == 'icon':
                r['magenta'] = sum(red > 220 and green < 25 and blue > 220 for red,green,blue in pixels.getdata())
    assert play.digest(runtime) == report['host']
    (root/'report.json').write_text(json.dumps(report,indent=2),encoding='utf-8')
    print(case, r, flush=True)

a,b,c,d = report['cases'].values()
assert len({r['wasm'] for r in (a,b,c,d)}) == 4
assert b['magenta'] > a['magenta'] + 1000 and len({r['icon'] for r in (a,b,c)}) == 3
# An unstyled guest gets a neutral cell and no particles. A custom icon
# with a zero-lifetime emitter produces exactly the same in-flight pixels.
assert a['flight'] != c['flight'] and c['flight'] == b['flight']
print('PASS guest icon, trail, unstyled guest and invalid registration')
