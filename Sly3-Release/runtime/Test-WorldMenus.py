"""Replay both original menus on the isolated native test floor."""
import importlib.util
import json
import os
from pathlib import Path
import re
import sys
import tempfile
from PIL import Image

spec = importlib.util.spec_from_file_location('play', Path(__file__).with_name('Test-BehaviorFailures.py'))
play = importlib.util.module_from_spec(spec)
spec.loader.exec_module(play)
runtime, data, stage, out = map(Path, sys.argv[1:])
root = Path(tempfile.mkdtemp(prefix='screens-', dir=out))
print(root, flush=True)
report = dict(disc=json.loads((data/'extraction_manifest.json').read_text(encoding='utf-8'))['disc'],
              host=play.digest(runtime), cases={})

tests = {
    'pause': (142,'START@76+3'),
    'grid': (142,'SELECT@76+3'),
    'stock': (142,'SELECT@76+3'),
    'resume': (330,'START@76+3,CROSS@145+2,SELECT@214+3,L1@245+2,R2@263+2,TRIANGLE@277+3,R2@300+27')
}
for case, (frames, buttons) in tests.items():
    folder = root/case
    mods = folder/'profile/Mods'
    mods.mkdir(parents=True)
    env = {k:v for k,v in os.environ.items() if not k.upper().startswith(('SLY2','SLY3'))}
    env.update(TEMP=str(folder), TMP=str(folder), SDL_AUDIODRIVER='dummy', SLY2N_GADGETPRINT='1',
               SLY3_SCREENWHY='1')
    png = folder/'menu.png'
    argv = [runtime,'--data-dir',data,'--user-dir',mods.parent,'--mods',mods,'--mod-test-world',
            '--no-mod-packages','--headless','--fixed-dt','--renderer','opengl','--size','1280x720',
            '--screenshot',png,'--frames',str(frames),'--press',buttons]
    if case != 'stock':
        env.update(SLY3_RUNTIME_TEST_BEHAVIOR=str(stage))
        argv += ['--mod-package',stage/'Overlay']
    log = play.execute(argv, folder,'game',env)
    assert 'native test floor ready' in log and 'quarantined' not in log
    assert ('ability guest initialized' in log) == (case != 'stock')
    assert not re.search(r'screen (1056|1062): .*in world 0 not drawn',log)
    with Image.open(png) as capture:
        pixels = capture.convert('RGB')
        blue = sum(b > 80 and b > 2*r and b > g for r,g,b in pixels.getdata())
        yellow = sum(r > 220 and g > 155 and b < 30 for r,g,b in pixels.getdata())
    n = len(re.findall(r'gadget: key \d+ at .*? grf [67]\b',log))
    if case in ('stock','grid'):
        assert n == (15 if case == 'stock' else 16) and blue > 250000, (case,n,blue)
    if case == 'pause':
        assert yellow > 1000 and blue > 50000, (case,yellow,blue)
    if case == 'resume':
        assert 'gadget: unbound' in log and 'slot=3' in log and 'jetpack: start' in log
        assert 'jetpack: stop' in log
    report['cases'][case] = dict(image=play.digest(png), blue=blue, yellow=yellow, grid=n)
    (root/'report.json').write_text(json.dumps(report,indent=2),encoding='utf-8')
    print('PASS',case,n,flush=True)
