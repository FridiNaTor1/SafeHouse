"""Replay the WPF HUD Designer smoke export on one unchanged game executable.

Pass the directory containing hud-designer-pass.json and MissionControl.
The first run uses the actual exported archive. The second changes just the
new Next callback in a private project copy, then recompiles with the SDK.
Python 3.10+ and Pillow. Use local extracted PAL or USA data.
"""
import argparse
import hashlib
import importlib.util
import json
import math
import os
from pathlib import Path
import re
import shutil
import tempfile
from zipfile import ZipFile

from PIL import Image

spec = importlib.util.spec_from_file_location('workshop', Path(__file__).with_name('Test-UiWorkshop.py'))
workshop = importlib.util.module_from_spec(spec)
spec.loader.exec_module(workshop)
play, require = workshop.play, workshop.require


def snapshot(project, package):
    report = json.loads((project / 'build/build-report.json').read_bytes())
    for name in ('src/main.cpp', 'src/hud_events.cpp', 'include/hud_design.hpp'):
        require(play.digest(project / name).upper() == report['sources'][name], f'Changed source {name}')
    with ZipFile(package) as archive:
        module = archive.read('binaries/main.wasm')
        manifest = archive.read('mod.json')
    require(play.digest(package).upper() == report['sha256']
            and hashlib.sha256(module).hexdigest().upper() == report['module']
            and hashlib.sha256(manifest).hexdigest().upper() == report['manifest'], 'Package and project differ')
    return report


def packages(args, root, env):
    smoke = json.loads((args.smoke / 'hud-designer-pass.json').read_bytes())
    project = args.smoke / 'MissionControl'
    original = project / 'dist/missioncontrol.sly3mod'
    report = snapshot(project, original)
    require(smoke['Sha256'] == report['sha256'] and smoke['IndependentUi'], 'Wrong Designer export')
    header = (project / 'include/hud_design.hpp').read_text(encoding='utf-8')
    design = json.loads(header.splitlines()[0].removeprefix('// SlyForge HUD 1 '))
    items = {item['Id']: item for item in design['Items']}
    linked = {item['Action']: item['Id'] for item in items.values() if item['HasScript']}
    require(design['Interactive'] and len(items) == smoke['items'] == 12 and linked.get('Confirm') == 'apply'
            and 'on_' + linked.get('Next', '') == smoke['handler'], 'Expected Confirm and designer-added Next')
    require(items['energy']['Value'] == 65 and items[linked['Next']]['Y'] + 20 <= items['energy']['Y'],
            'Unexpected energy value or new button overlaps the meter')

    shipped = root / 'designer'
    shipped.mkdir()
    exported = Path(shutil.copyfile(original, shipped / original.name))
    require(play.digest(exported) == play.digest(original), 'Changed export')
    control = root / 'control'
    copy = control / 'MissionControl'
    shutil.copytree(project, copy, ignore=shutil.ignore_patterns('build', 'dist'))
    events = copy / 'src/hud_events.cpp'
    code = events.read_bytes()
    marker = ('void hud::' + smoke['handler'] + '(').encode()
    if marker not in code:  # Older designer builds opened a namespace for each callback.
        marker = ('void ' + smoke['handler'] + '(').encode()
    before, found, callback = code.partition(marker)
    require(found and b'event.close = false;' in before and callback.count(b'event.close = true;') == 1,
            'Expected the edited Confirm and new Next handler')
    events.write_bytes(before + found + callback.replace(b'event.close = true;', b'event.close = false;'))
    play.execute([args.cli, 'build', copy / 'MissionControl.slyn'], control, 'build', env)
    rebuilt = copy / 'dist' / original.name
    changed = snapshot(copy, rebuilt)
    differences = [name for name, value in report['sources'].items() if changed['sources'].get(name) != value]
    require(differences == ['src/hud_events.cpp'] and report['manifest'] == changed['manifest']
            and report['inputs'] == changed['inputs'] and report['module'] != changed['module'],
            'Expected a callback-only change with identical tools and permissions')
    return items, {'designer': exported, 'control': rebuilt}


def capture(path, items, opened):
    with Image.open(path) as image:
        require(image.size == (1280, 720), f'Wrong resolution in {path}')
        rgb = image.convert('RGB')

    def pixels(x, y, w, h):
        return rgb.crop((round(160 + 1.5*x), round(y*720/448),
                         round(160 + 1.5*(x+w)), round((y+h)*720/448))).getdata()

    def ink(x, y, w, h):
        return sum(max(pixel) > 140 for pixel in pixels(x, y, w, h))

    stripe = sum(p == (86, 231, 215) for p in pixels(142, 132, 6, 184))
    require(stripe > 2200 if opened else stripe < 20, f'Wrong panel state in {path}: {stripe}')
    result = dict(file=path.name, sha256=play.digest(path), opened=opened)
    if opened:
        track = list(pixels(168, 224, 304, 5))
        percent = 100 * track.count((86, 231, 215)) / len(track)
        require(abs(percent - 65) < 1 and track.count((51, 64, 94)) > .33 * len(track), f'Bad meter in {path}')
        require(ink(168, 152, 300, 30) > 400 and ink(168, 195, 120, 24) > 100, 'Missing title or caption')
        prompts = {i['Action']: ink(i['X'], i['Y'], 36, 20) for i in items.values() if i['Kind'] == 'Button'}
        require(set(prompts) == {'Confirm', 'Next', 'Back'} and min(prompts.values()) > 60,
                f'Missing prompt in {path}: {prompts}')
        result.update(meterPercent=round(percent, 2), promptPixels=prompts)
    else:
        require(min(ink(x, 108, 36, 20) for x in (40, 100)) > 60 and ink(142, 110, 50, 20) > 60,
                f'Missing opener in {path}')
    return result


def replay(args, package, items, env, control):
    folder = package.parents[2] if control else package.parent
    profile = folder / 'profile'
    mods = profile / 'Mods'
    mods.mkdir(parents=True)

    def library(action, *params):
        return json.loads(play.execute([args.cli, 'library', action, *params], folder, action, env))

    info = library('inspect', package)
    key, digest = info['Id'], info['Digest']
    require(info['UiDraw'] and info['UiInput'] and info['IndependentUi'] and args.region in info['Regions'],
            f'Unsupported UI manifest: {info}')
    require(not library('install', mods, package, digest)['Enabled'], 'Implicit grant')
    require(args.region in library('enable', mods, key, digest)['ActiveRegions'], 'Approval missing')
    with ZipFile(package) as archive:
        require(archive.read('binaries/main.wasm') == (mods / 'Packages' / key / 'binaries/main.wasm').read_bytes(),
                'The installed module differs from the export')

    # Identical input up to and including Next. Only the original should close.
    # Return both to an open menu to verify Back and normal control afterward.
    buttons = 'L3@128+3,L1@128+3,LX=255@144+6,CROSS@160+7,L1@176+3,R1@192+7,'
    if not control:
        buttons += 'L3@216+3,L1@216+3,'
    buttons += 'CIRCLE@240+3,LX=255@264+24'
    shots = {84: ('hint', False), 136: ('open', True), 168: ('confirm', True), 184: ('previous', True),
             200: ('next', control), 224: ('ready', True), 248: ('back', False)}
    game_env = dict(env, SLY3_UI_TRACE='1', SLY2N_SHOTAT=','.join(map(str, shots)),
                    SLY3_DUMPOIDS=',24,', SLY2N_PCOPT=workshop.PROMPTS[args.prompt_style])
    command = [args.runtime, '--data-dir', args.data, '--user-dir', profile, '--mods', mods,
               '--mod-test-world', '--headless', '--fixed-dt', '--renderer', 'opengl', '--size', '1280x720',
               '--screenshot', 'final.png', '--frame-dump', 'frames.txt', '--frames', '300', '--press', buttons]
    (folder / 'command.json').write_text(json.dumps(list(map(str, command)), indent=2), encoding='utf-8')
    log = play.execute(command, folder, 'game', game_env)
    require('300 frames: update ' in log and 'native test floor ready' in log
            and ('disc: Europe' in log) == (args.region == 'Europe'), f'Incomplete replay in {folder}')
    require(not re.search(r'quarantined|rejected|revoked|guest shutdown failed|unable to start', log)
            and re.findall(r'sly-runtime: active (\S+) ', log) == re.findall(r'sly-runtime: released (\S+)', log) == [key]
            and log.count('guest stopped, HUD 0 bytes') == 1, f'Unexpected guest lifecycle in {folder}')
    trace = [(int(press), int(modal)) for modal, press in re.findall(r'guest ui: frame=\d+ modal=(\d+) pressed=(\d+)', log)]
    expected = [(256, 0), (8, 1), (16, 1), (64, 1), (128, 1)]
    if not control:
        expected.append((256, 0))
    require(trace == expected + [(32, 1), (8, 0)], f'Wrong menu response in {folder}: {trace}')
    captures = {}
    for frame, (label, opened) in shots.items():
        path, = folder.glob(f'frame_{frame:06d}_t*.png')
        captures[label] = capture(path, items, opened)
    positions = play.movement(folder / 'frames.txt', 24, 128)
    drift = max(math.dist(positions[128], positions[f]) for f in range(128, 263))
    travel = math.dist(positions[264][:2], positions[287][:2])
    require(drift < 1 and travel > 25, f'Menu movement leak or no control after close: {drift}, {travel}')
    return dict(package=play.digest(package), digest=digest, trace=trace, captures=captures, driftCm=drift, travelCm=travel)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    paths = ('runtime', 'cli', 'data', 'smoke', 'evidence')
    for name in paths:
        parser.add_argument(name, type=Path)
    parser.add_argument('--prompt-style', choices=workshop.PROMPTS, default='auto')
    args = parser.parse_args()
    for name in paths:
        setattr(args, name, getattr(args, name).resolve(strict=name != 'evidence'))
    require(not any(args.evidence.is_relative_to(p) for p in (args.data, args.smoke, args.runtime.parent, args.cli.parent)),
            'Use a separate evidence folder')
    edition = json.loads((args.data / 'extraction_manifest.json').read_bytes())
    args.region = edition['region']
    require(edition['game'] == 'sly3' and args.region in ('Europe', 'USA'), 'Use extracted PAL or USA data')
    args.evidence.mkdir(exist_ok=True, parents=True)
    root = Path(tempfile.mkdtemp(prefix=f'designer-{args.region}-', dir=args.evidence))
    print(root, flush=True)
    env = {k: v for k, v in os.environ.items() if not k.upper().startswith(('SLY2', 'SLY3', 'SLYFORGE', 'SAFEHOUSE'))}
    env.update(TEMP=str(root), TMP=str(root), SDL_AUDIODRIVER='dummy')
    before = play.digest(args.runtime)
    items, archives = packages(args, root, env)
    report = dict(region=args.region, promptStyle=args.prompt_style, smoke=str(args.smoke), runtime=before)
    for name, archive in archives.items():
        report[name] = replay(args, archive, items, env, name == 'control')
        require(play.digest(args.runtime) == before, 'Game executable changed')
        (root / 'report.json').write_text(json.dumps(report, indent=2), encoding='utf-8')
        print('PASS', args.region, name, flush=True)


if __name__ == '__main__':
    main()
