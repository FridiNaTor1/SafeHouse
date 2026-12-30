"""Run local PAL/USA projects with alternative panel code on an unchanged host.
Python 3.10+ and Pillow. Use trusted local projects and your own game data.
"""
import argparse
import importlib.util
import json
import os
from pathlib import Path
import shutil
import tempfile

from PIL import Image

spec = importlib.util.spec_from_file_location('play', Path(__file__).with_name('Test-BehaviorFailures.py'))
play = importlib.util.module_from_spec(spec)
spec.loader.exec_module(play)


def require(condition, reason):
    if not condition:
        raise RuntimeError(reason)


def render(args, root, kind, scenario):
    folder = root / (kind + '-' + scenario)
    folder.mkdir()
    env = {k: v for k, v in os.environ.items() if not k.upper().startswith(('SLY2', 'SLY3'))}
    env.update(TEMP=str(folder), TMP=str(folder), SDL_AUDIODRIVER='dummy')
    project = folder / 'source'
    shutil.copytree(args.samples / kind, project, ignore=shutil.ignore_patterns('build', 'dist'))
    source = project / 'src/main.cpp'
    code = source.read_text(encoding='utf-8')
    anchor = 'sly_mod_submit_frame(&panel, sizeof panel);'
    require(code.count(anchor) == 1, 'Expected exactly one panel submission')
    if scenario != 'stock':
        changes = 'panel.count = 0;'
        if scenario != 'empty':
            changes += '\n        panel.bar(30, 302, 100, 14, 50, 0xff00ffff);'
        if scenario == 'invalid':
            changes += '\n        panel.rect(620, 420, 20, 12, 0xffffffff);'
        source.write_text(code.replace(anchor, changes + '\n        ' + anchor), encoding='utf-8')
    if scenario == 'no-grant':
        manifest = project / 'manifest.json'
        doc = json.loads(manifest.read_text(encoding='utf-8'))
        doc['permissions'].remove('hud.panel')
        manifest.write_text(json.dumps(doc, indent=2), encoding='utf-8')
    stage = folder / 'stage'
    play.execute([args.cli, 'build', project / (kind + '.slyn'), '--stage-test', stage], folder, 'build', env)
    granted = 'hud.panel' in json.loads((stage / 'mod.json').read_text(encoding='utf-8'))['permissions']
    require(granted == (scenario != 'no-grant'), 'Unexpected staged permissions')
    mods = folder / 'Profile/Mods'
    mods.mkdir(parents=True)
    env.update(SLY3_RUNTIME_TEST_BEHAVIOR=str(stage), SLY2N_GADGETPRINT='1')
    image = folder / 'screenshot.png'
    argv = [args.runtime, '--data-dir', args.data, '--user-dir', mods.parent, '--mods', mods,
            '--mod-test-world', '--no-mod-packages', '--mod-package', stage / 'Overlay',
            '--headless', '--fixed-dt', '--renderer', 'opengl', '--size', args.size,
            '--screenshot', image]
    if kind == 'jetpack':
        argv += ['--frames', '110', '--press', 'L1@66+43']
    else:
        env['SLY2N_RENDERALL'] = '1'
        argv += ['--vehicle-spawn-playtest', '--frames', '810', '--press',
                 'L3@460+3,R3@460+3,CROSS@470+2,LX=255@515+39,LY=201@515+24,TRIANGLE@571+2,CROSS@700+98']
    text = play.execute(argv, folder, 'game', env)
    # disc.cpp prints a disc line only for non-USA titles. Verify the
    # installation, both region-locked manifests and actual guest admission.
    for manifest in (stage / 'mod.json', stage / 'Overlay/mod.json'):
        require(json.loads(manifest.read_text(encoding='utf-8'))['regions'] == [args.region],
                'Unexpected staged game region')
    if args.region == 'USA':
        require('disc: Europe' not in text, 'PAL loaded for a USA test')
    else:
        require(args.disc in text, 'Unexpected game region')
    require('guest initialized, world 4' in text, 'No active guest')
    invalid = scenario == 'invalid'
    require(text.count('quarantined behavior: out-of-range behavior response') == int(invalid),
            'Wrong panel rejection result')
    if invalid:
        require('sly-runtime: revoked ' + play.ROLE[kind] in text, 'Invalid panel owner still live')
    else:
        require('guest stopped, HUD 0 bytes' in text and 'quarantined' not in text, 'Guest failed')
        require(('jetpack: start ' if kind == 'jetpack' else 'vehicle spawn: entered oid=') in text,
                'No gameplay alongside the panel')
    with Image.open(image) as capture:
        w, h = capture.size
        require(f'{w}x{h}' == args.size, 'Unexpected output resolution')
        rgb = capture.convert('RGB')
        # The HUD is fitted into a centred 640 x 448 canvas on widescreen.
        left = round((w - h * 640 / 448) / 2)
        def pixel(x, y):
            return rgb.getpixel((left + round(x * h/448), round(y * h/448)))
        def magenta(p):
            return p[0] > 170 and p[1] < 60 and p[2] > 170
        require(magenta(pixel(55, 309)) == (scenario == 'custom'), 'Unexpected guest pixels at 25%')
        require(not magenta(pixel(105, 309)), '50% fill overran the bar')
        points = [pixel(x, y) for x, y in ([(510, 411), (530, 411), (540, 411)]
                                          if kind == 'jetpack' else [(470, 422), (507, 422), (548, 422)])]
    return dict(wasm=play.digest(stage / 'binaries/main.wasm'), png=play.digest(image), meter=points)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ('runtime', 'cli', 'data', 'samples', 'evidence'):
        parser.add_argument(name, type=Path)
    parser.add_argument('--size', default='1280x720', choices=['1280x720', '1024x768', '1920x1080'])
    parser.add_argument('--cases', nargs='+', default=['jetpack', 'coupe'], choices=['jetpack', 'coupe'])
    args = parser.parse_args()
    for name in ('runtime', 'cli', 'data', 'samples', 'evidence'):
        setattr(args, name, getattr(args, name).resolve())
    require(not any(args.evidence.is_relative_to(p) for p in (args.data, args.samples)), 'Separate evidence required')
    game = json.loads((args.data / 'extraction_manifest.json').read_text(encoding='utf-8'))
    args.disc = {'Europe':'SCES-53409', 'USA':'SCUS-97464'}[game['region']]
    args.region = game['region']
    require(args.disc in game['disc'], 'Game serial and edition disagree')
    root = Path(tempfile.mkdtemp(prefix='panels-', dir=args.evidence))
    print(root, flush=True)
    report = dict(disc=args.disc, size=args.size, host=play.digest(args.runtime), cases={})
    for kind in args.cases:
        results = report['cases'][kind] = {}
        for case in ('stock', 'custom', 'empty', 'no-grant', 'invalid'):
            results[case] = render(args, root, kind, case)
            require(play.digest(args.runtime) == report['host'], 'Runtime changed')
            (root / 'report.json').write_text(json.dumps(report, indent=2), encoding='utf-8')
            print('PASS', kind, case, results[case]['meter'], flush=True)
        require(results['custom']['wasm'] == results['no-grant']['wasm'], 'Expected an identical code-only control')
        require(results['custom']['meter'] == results['empty']['meter'], 'Native instrument leaked through')
        require(results['stock']['meter'] != results['empty']['meter'], 'Missing sample instrument')
        if kind == 'jetpack':
            require(results['no-grant']['meter'] == results['empty']['meter'], 'Unexpected native gadget instrument')
        else:
            require(results['no-grant']['meter'] != results['empty']['meter'], 'Missing compatibility instrument')
        print('PASS', kind, 'instrument replacement and permission control', flush=True)


if __name__ == '__main__':
    main()
